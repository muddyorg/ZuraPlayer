#include "Thumbnail.h"

#include <windows.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <thread>

using Microsoft::WRL::ComPtr;

namespace {

Thumbnail loadThumbnail(const std::wstring& path, int width, int height) {
    Thumbnail result;

    ComPtr<IShellItemImageFactory> factory;
    if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr,
                                           IID_PPV_ARGS(&factory)))) {
        return result;
    }

    HBITMAP bitmap = nullptr;
    const SIZE size{width, height};
    if (FAILED(factory->GetImage(size, SIIGBF_THUMBNAILONLY | SIIGBF_BIGGERSIZEOK,
                                 &bitmap)) ||
        !bitmap) {
        return result;
    }

    BITMAP info{};
    if (!GetObjectW(bitmap, sizeof(info), &info) || info.bmWidth <= 0 || info.bmHeight <= 0) {
        DeleteObject(bitmap);
        return result;
    }

    BITMAPINFO bitmapInfo{};
    bitmapInfo.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bitmapInfo.bmiHeader.biWidth = info.bmWidth;
    bitmapInfo.bmiHeader.biHeight = -info.bmHeight;  // top-down
    bitmapInfo.bmiHeader.biPlanes = 1;
    bitmapInfo.bmiHeader.biBitCount = 32;
    bitmapInfo.bmiHeader.biCompression = BI_RGB;

    result.width = info.bmWidth;
    result.height = info.bmHeight;
    result.bgra.resize(size_t(info.bmWidth) * size_t(info.bmHeight) * 4);

    HDC dc = CreateCompatibleDC(nullptr);
    HGDIOBJ previous = SelectObject(dc, bitmap);
    GetDIBits(dc, bitmap, 0, UINT(info.bmHeight), result.bgra.data(), &bitmapInfo,
              DIB_RGB_COLORS);
    SelectObject(dc, previous);
    DeleteDC(dc);
    DeleteObject(bitmap);

    // Shell thumbnails are premultiplied with possibly missing alpha; force
    // opaque so the renderer can treat them as plain BGRA.
    for (size_t i = 3; i < result.bgra.size(); i += 4) {
        result.bgra[i] = 255;
    }

    return result;
}

}  // namespace

struct ThumbnailLoader::Impl {
    struct Request {
        std::wstring path;
        int width;
        int height;
    };

    std::thread worker;
    std::mutex mutex;
    std::condition_variable condition;
    std::deque<Request> queue;
    std::set<std::wstring> requested;
    std::map<std::wstring, Thumbnail> results;
    bool stopping = false;

    void run() {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

        while (true) {
            Request request;
            {
                std::unique_lock<std::mutex> lock(mutex);
                condition.wait(lock, [this] { return stopping || !queue.empty(); });
                if (stopping && queue.empty()) break;
                request = std::move(queue.front());
                queue.pop_front();
            }

            Thumbnail thumbnail = loadThumbnail(request.path, request.width, request.height);

            {
                std::lock_guard<std::mutex> lock(mutex);
                results[request.path] = std::move(thumbnail);
            }
        }

        CoUninitialize();
    }
};

ThumbnailLoader::ThumbnailLoader() : m_impl(std::make_unique<Impl>()) {
    m_impl->worker = std::thread([this] { m_impl->run(); });
}

ThumbnailLoader::~ThumbnailLoader() {
    {
        std::lock_guard<std::mutex> lock(m_impl->mutex);
        m_impl->stopping = true;
    }
    m_impl->condition.notify_all();
    if (m_impl->worker.joinable()) {
        m_impl->worker.join();
    }
}

void ThumbnailLoader::request(const std::wstring& path, int width, int height) {
    {
        std::lock_guard<std::mutex> lock(m_impl->mutex);
        if (m_impl->requested.count(path) != 0) return;
        m_impl->requested.insert(path);
        m_impl->queue.push_back(Impl::Request{path, width, height});
    }
    m_impl->condition.notify_one();
}

bool ThumbnailLoader::take(const std::wstring& path, Thumbnail& out) {
    std::lock_guard<std::mutex> lock(m_impl->mutex);
    const auto it = m_impl->results.find(path);
    if (it == m_impl->results.end()) return false;

    out = std::move(it->second);
    m_impl->results.erase(it);
    return true;
}
