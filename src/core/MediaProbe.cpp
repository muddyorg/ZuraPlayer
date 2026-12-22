#include "MediaProbe.h"

#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <thread>

#include "platform/Pal.h"

struct MediaProbe::Impl {
    std::thread worker;
    std::mutex mutex;
    std::condition_variable condition;
    std::deque<std::wstring> queue;
    std::set<std::wstring> requested;
    std::map<std::wstring, double> results;
    bool stopping = false;

    void run() {
        while (true) {
            std::wstring path;
            {
                std::unique_lock<std::mutex> lock(mutex);
                condition.wait(lock, [this] { return stopping || !queue.empty(); });
                if (stopping && queue.empty()) break;
                path = std::move(queue.front());
                queue.pop_front();
            }

            // Windows: Shell property store (System.Media.Duration).
            // Linux/macOS: container probe implemented behind the same call.
            const double seconds = pal::probeMediaDuration(path);

            {
                std::lock_guard<std::mutex> lock(mutex);
                results[path] = seconds;
            }
        }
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