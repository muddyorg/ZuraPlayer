#include "MediaProbe.h"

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

// {64440490-4C8B-11D1-8B70-080036B11A03}, PID 3 = System.Media.Duration.
// Declared locally so this file does not have to pull in propkey.h (which
// requires initguid.h and clashes when included from several translation
// units).
const PROPERTYKEY kPkeyMediaDuration = {
    {0x64440490, 0x4C8B, 0x11D1, {0x8B, 0x70, 0x08, 0x00, 0x36, 0xB1, 0x1A, 0x03}},
    3};

// System.Media.Duration is stored as a 100 ns tick count.
double queryDuration(const std::wstring& path) {
    ComPtr<IShellItem2> item;
    if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr,
                                           IID_PPV_ARGS(&item)))) {
        return 0.0;
    }

    ULONGLONG ticks = 0;
    if (FAILED(item->GetUInt64(kPkeyMediaDuration, &ticks)) || ticks == 0) {
        return 0.0;
    }
    return double(ticks) / 1.0e7;
}

}  // namespace

struct MediaProbe::Impl {
    std::thread worker;
    std::mutex mutex;
    std::condition_variable condition;
    std::deque<std::wstring> queue;
    std::set<std::wstring> requested;
    std::map<std::wstring, double> results;
    bool stopping = false;

    void run() {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

        while (true) {
            std::wstring path;
            {
                std::unique_lock<std::mutex> lock(mutex);
                condition.wait(lock, [this] { return stopping || !queue.empty(); });
                if (stopping && queue.empty()) break;
                path = std::move(queue.front());
                queue.pop_front();
            }

            const double seconds = queryDuration(path);

            {
                std::lock_guard<std::mutex> lock(mutex);
                results[path] = seconds;
            }
        }

        CoUninitialize();
    }
};

MediaProbe::MediaProbe() : m_impl(std::make_unique<Impl>()) {
    m_impl->worker = std::thread([this] { m_impl->run(); });
}

MediaProbe::~MediaProbe() {
    {
        std::lock_guard<std::mutex> lock(m_impl->mutex);
        m_impl->stopping = true;
    }
    m_impl->condition.notify_all();
    if (m_impl->worker.joinable()) {
        m_impl->worker.join();
    }
}

void MediaProbe::request(const std::wstring& path) {
    if (path.empty()) return;

    {
        std::lock_guard<std::mutex> lock(m_impl->mutex);
        if (m_impl->requested.count(path) != 0) return;
        m_impl->requested.insert(path);
        m_impl->queue.push_back(path);
    }
    m_impl->condition.notify_one();
}

bool MediaProbe::take(const std::wstring& path, double& seconds) {
    std::lock_guard<std::mutex> lock(m_impl->mutex);
    const auto it = m_impl->results.find(path);
    if (it == m_impl->results.end()) return false;

    seconds = it->second;
    m_impl->results.erase(it);
    return true;
}
