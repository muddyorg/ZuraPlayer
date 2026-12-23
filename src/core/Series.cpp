#include "Series.h"

#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <regex>
#include <string>
#include <vector>

#include "platform/Pal.h"

namespace {

std::wstring toLower(std::wstring text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](wchar_t c) { return wchar_t(std::towlower(c)); });
    return text;
}

const std::vector<std::wregex>& patterns() {
    static const std::vector<std::wregex> list = {
        // S01E02 / S1E2
        std::wregex(L"[Ss]\\d{1,2}[Ee]\\d{1,3}"),
        // 1x02
        std::wregex(L"\\d{1,2}[xX]\\d{1,3}"),
        // 第01集 / 第1话
        std::wregex(L"第\\s*\\d+\\s*[集话話]"),
        // EP01 / E01
        std::wregex(L"\\b[Ee][Pp]?\\s*\\d{1,3}\\b"),
        // [01] / (01) / （01） / 【01】
        std::wregex(L"[\\[\\(（【]\\s*\\d{1,4}\\s*[\\]\\)）】]"),
        // trailing - 01 / _01 / .01 (with optional version)
        std::wregex(L"[-_. ]\\d{1,4}(?:[vV]\\d)?(?=\\s|$)"),
        // resolution
        std::wregex(L"\\b(?:2160p|1080p|720p|576p|480p|4k|8k)\\b",
                    std::regex_constants::icase),
        // codec / source
        std::wregex(L"\\b(?:x264|x265|h264|h265|hevc|avc|aac|ac3|dts|web-?dl|bluray|"
                    L"bdrip|webrip|hdr|hdr10|dv)\\b",
                    std::regex_constants::icase),
    };
    return list;
}

std::wstring normalize(const std::wstring& text) {
    std::wstring out;
    out.reserve(text.size());
    bool pendingSpace = false;

    for (wchar_t c : text) {
        if (c >= 0x80 || std::iswalnum(c)) {
            out.push_back(wchar_t(std::towlower(c)));
            pendingSpace = false;
        } else if (!pendingSpace && !out.empty()) {
            out.push_back(L' ');
            pendingSpace = true;
        }
    }

    while (!out.empty() && out.back() == L' ') out.pop_back();
    return out;
}

std::wstring seriesKey(const std::wstring& stem) {
    std::wstring key = stem;
    for (const auto& pattern : patterns()) {
        key = std::regex_replace(key, pattern, L" ");
    }
    return normalize(key);
}

}  // namespace

std::vector<std::wstring> findSeriesFiles(const std::wstring& path) {
    std::vector<std::wstring> result;
    std::error_code ec;

    const std::filesystem::path target = pal::pathFromString(path);
    const std::filesystem::path folder = target.parent_path();

    if (folder.empty() || !std::filesystem::is_directory(folder, ec)) {
        result.push_back(path);
        return result;
    }

    const std::wstring extension = toLower(pal::pathToString(target.extension()));
    const std::wstring key = seriesKey(pal::pathToString(target.stem()));
    const bool groupByFolder = key.empty();

    for (const auto& entry : std::filesystem::directory_iterator(folder, ec)) {
        if (ec) break;
        if (!entry.is_regular_file(ec)) continue;

        const std::filesystem::path& candidate = entry.path();
        if (toLower(pal::pathToString(candidate.extension())) != extension) continue;

        if (!groupByFolder && seriesKey(pal::pathToString(candidate.stem())) != key) {
            continue;
        }

        result.push_back(pal::pathToString(candidate));
    }

    std::sort(result.begin(), result.end(),
              [](const std::wstring& a, const std::wstring& b) {
                  return pal::naturalCompare(a, b) < 0;
              });

    if (result.empty()) {
        result.push_back(path);
    }
    return result;
}
