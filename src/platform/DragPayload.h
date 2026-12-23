#pragma once

#include <string>
#include <vector>

#include "platform/Pal.h"

// Shared payload builders for the Linux drag sources (X11 XDND and Wayland
// DnD). Both advertise text/uri-list (CRLF-separated file URIs) and plain
// UTF-8 paths (newline-separated).
namespace platform {

inline std::string encodeFileUri(const std::string& utf8Path) {
    static const char* kHex = "0123456789ABCDEF";
    std::string out = "file://";
    for (unsigned char c : utf8Path) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            c == '/' || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(char(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[c >> 4]);
            out.push_back(kHex[c & 0x0F]);
        }
    }
    return out;
}

// Builds both payloads from the given paths. Returns false when nothing could
// be encoded.
inline bool buildDragPayload(const std::vector<std::wstring>& paths, std::string& uriList,
                             std::string& plainText) {
    uriList.clear();
    plainText.clear();
    for (const std::wstring& path : paths) {
        const std::string utf8 = pal::toUtf8(path);
        if (utf8.empty()) continue;
        uriList += encodeFileUri(utf8);
        uriList += "\r\n";
        if (!plainText.empty()) plainText += '\n';
        plainText += utf8;
    }
    return !uriList.empty();
}

}  // namespace platform
