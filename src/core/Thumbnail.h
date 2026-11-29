#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct Thumbnail {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> bgra;
};

// Loads file thumbnails on a background thread via the Windows Shell thumbnail
// provider (IShellItemImageFactory), so the UI never blocks on decoding.
class ThumbnailLoader {
public:
    ThumbnailLoader();
    ~ThumbnailLoader();

    ThumbnailLoader(const ThumbnailLoader&) = delete;
    ThumbnailLoader& operator=(const ThumbnailLoader&) = delete;

    void request(const std::wstring& path, int width, int height);
    bool take(const std::wstring& path, Thumbnail& out);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};
