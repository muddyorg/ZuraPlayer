#pragma once

#include <memory>
#include <string>

// Resolves media duration on a background thread through the Windows Shell
// property store (System.Media.Duration). Playlist rows use it to show the
// length of files that have never been played, so the UI never has to open
// them. Lookups are best-effort: formats without a property handler simply
// report 0 and the row stays empty.
class MediaProbe {
public:
    MediaProbe();
    ~MediaProbe();

    MediaProbe(const MediaProbe&) = delete;
    MediaProbe& operator=(const MediaProbe&) = delete;

    // Queue a probe unless the same path was already requested.
    void request(const std::wstring& path);
    // Consume a finished probe. Returns false while it is still pending.
    bool take(const std::wstring& path, double& seconds);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};
