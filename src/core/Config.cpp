#include "Config.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <locale>
#include <string>
#include <utility>

#include "platform/Pal.h"

namespace {

std::string toUtf8(const std::wstring& text) { return pal::toUtf8(text); }

std::wstring fromUtf8(const std::string& text) { return pal::fromUtf8(text); }

// Paths stay std::wstring across the app; stream constructors need the native
// narrow form on POSIX (UTF-8) and the wide form on Windows (UTF-16).
std::filesystem::path streamPath(const std::wstring& path) {
    return pal::pathFromString(path);
}

std::vector<std::string> split(const std::string& text, char separator) {
    std::vector<std::string> parts;
    size_t start = 0;
    while (true) {
        const size_t pos = text.find(separator, start);
        if (pos == std::string::npos) {
            parts.push_back(text.substr(start));
            break;
        }
        parts.push_back(text.substr(start, pos - start));
        start = pos + 1;
    }
    return parts;
}

}  // namespace

std::wstring Config::defaultDirectory() {
    // Windows: %LOCALAPPDATA%\ZuraPlayer. Linux/macOS: XDG config home.
    return pal::configDirectory();
}

void Config::ensureLoaded() {
    if (m_loaded) return;
    load();
}

void Config::load() {
    if (m_loaded) return;
    m_loaded = true;

    const std::wstring directory = defaultDirectory();
    pal::ensureDirectory(directory);
    m_path = pal::joinPath(directory, L"config.ini");

    std::ifstream input(streamPath(m_path), std::ios::binary);
    if (!input) return;
    input.imbue(std::locale::classic());

    std::string line;
    while (std::getline(input, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;

        if (line.rfind("resume|", 0) == 0) {
            const std::vector<std::string> parts = split(line, '|');
            if (parts.size() >= 3) {
                const std::wstring path = fromUtf8(parts[1]);
                const double seconds = std::strtod(parts[2].c_str(), nullptr);
                if (!path.empty()) {
                    auto it = std::find_if(m_resume.begin(), m_resume.end(),
                                           [&](const auto& entry) { return entry.first == path; });
                    if (it != m_resume.end()) {
                        it->second = seconds;
                    } else {
                        m_resume.emplace_back(path, seconds);
                    }
                }
            }
            continue;
        }

        // Playlist metadata: total duration and last watched position.
        if (line.rfind("duration|", 0) == 0 || line.rfind("progress|", 0) == 0) {
            const bool isDuration = line.rfind("duration|", 0) == 0;
            const std::vector<std::string> parts = split(line, '|');
            if (parts.size() >= 3) {
                const std::wstring path = fromUtf8(parts[1]);
                const double seconds = std::strtod(parts[2].c_str(), nullptr);
                if (!path.empty() && seconds > 0.0) {
                    auto& list = isDuration ? m_durations : m_progress;
                    auto it = std::find_if(list.begin(), list.end(),
                                           [&](const auto& entry) { return entry.first == path; });
                    if (it != list.end()) {
                        it->second = seconds;
                    } else {
                        list.emplace_back(path, seconds);
                    }
                }
            }
            continue;
        }

        if (line.rfind("playlist|", 0) == 0) {
            const std::wstring path = fromUtf8(line.substr(9));
            if (!path.empty()) playlist.push_back(path);
            continue;
        }

        if (line.rfind("favorite|", 0) == 0) {
            const std::wstring path = fromUtf8(line.substr(9));
            if (!path.empty()) favorites.push_back(path);
            continue;
        }

        if (line.rfind("recent|", 0) == 0) {
            const std::wstring path = fromUtf8(line.substr(7));
            if (!path.empty()) recent.push_back(path);
            continue;
        }

        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = line.substr(0, eq);
        const std::string value = line.substr(eq + 1);

        if (key == "sub_font_size") {
            subtitleFontSize = std::clamp(std::atoi(value.c_str()), 20, 96);
        } else if (key == "sub_background") {
            subtitleBackground = value != "0";
        } else if (key == "sub_border") {
            subtitleBorder = value != "0";
        } else if (key == "resume_enabled") {
            resumeEnabled = value != "0";
        } else if (key == "association") {
            associationRegistered = value != "0";
        } else if (key == "playlist_index") {
            playlistIndex = std::atoi(value.c_str());
        } else if (key == "sub_font") {
            const std::wstring font = fromUtf8(value);
            if (!font.empty()) subtitleFont = font;
        } else if (key == "sub_color") {
            subtitleColor = unsigned(std::strtoul(value.c_str(), nullptr, 16)) & 0xFFFFFFu;
            // Older Linux builds wrote this through the locale-aware stream,
            // whose digit grouping truncated e.g. ffffff to fff. Recover the
            // five built-in palette colours if such a truncated value is seen.
            switch (subtitleColor) {
                case 0xFFF: subtitleColor = 0xFFFFFF; break;
                case 0xFFD: subtitleColor = 0xFFD84D; break;
                case 0x7CF: subtitleColor = 0x7CFFB2; break;
                case 0x6FE: subtitleColor = 0x6FE3FF; break;
                case 0xFF9: subtitleColor = 0xFF9BD2; break;
                default: break;
            }
        } else if (key == "hdr") {
            hdrEnabled = value != "0";
        } else if (key == "playlist_open") {
            playlistOpen = value != "0";
        } else if (key == "dock_width") {
            dockWidth = std::clamp(std::atoi(value.c_str()), 220, 560);
        } else if (key == "show_controls") {
            showControlBar = value != "0";
        } else if (key == "show_title") {
            showTitleBar = value != "0";
        } else if (key == "always_on_top") {
            alwaysOnTop = value != "0";
        } else if (key == "accent") {
            accent = std::clamp(std::atoi(value.c_str()), 0, 7);
        } else if (key == "hwdec") {
            hardwareDecoding = std::clamp(std::atoi(value.c_str()), 0, 2);
        } else if (key == "language") {
            // Tags only ("auto"/"zh-CN"/"en-US"/"ja-JP"). Validation happens in
            // App::run, where an unknown or legacy value (an early dev build
            // wrote 0/1/2) falls back to "auto", so no mapping table is needed
            // here -- and adding a language never means touching this file.
            const std::wstring tag = fromUtf8(value);
            language = tag.empty() ? L"auto" : tag;
        } else if (key == "audio_device") {
            audioDevice = fromUtf8(value);
        }
    }
}

void Config::save() {
    ensureLoaded();

    const std::wstring directory = defaultDirectory();
    pal::ensureDirectory(directory);
    if (m_path.empty()) m_path = pal::joinPath(directory, L"config.ini");

    std::ofstream output(streamPath(m_path), std::ios::binary | std::ios::trunc);
    if (!output) return;
    // Keep config syntax locale-independent (no thousands separators in
    // numbers, and '.' as the decimal mark for resume/duration/progress).
    output.imbue(std::locale::classic());

    output << "sub_font_size=" << subtitleFontSize << "\n";
    output << "sub_background=" << (subtitleBackground ? 1 : 0) << "\n";
    output << "sub_border=" << (subtitleBorder ? 1 : 0) << "\n";
    output << "sub_font=" << toUtf8(subtitleFont) << "\n";
    output << "sub_color=" << std::hex << std::setw(6) << std::setfill('0')
           << (subtitleColor & 0xFFFFFFu) << std::dec << std::setfill(' ') << "\n";
    output << "resume_enabled=" << (resumeEnabled ? 1 : 0) << "\n";
    output << "association=" << (associationRegistered ? 1 : 0) << "\n";
    output << "hdr=" << (hdrEnabled ? 1 : 0) << "\n";
    output << "playlist_open=" << (playlistOpen ? 1 : 0) << "\n";
    output << "dock_width=" << dockWidth << "\n";
    output << "show_controls=" << (showControlBar ? 1 : 0) << "\n";
    output << "show_title=" << (showTitleBar ? 1 : 0) << "\n";
    output << "always_on_top=" << (alwaysOnTop ? 1 : 0) << "\n";
    output << "accent=" << accent << "\n";
    output << "hwdec=" << hardwareDecoding << "\n";
    output << "language=" << toUtf8(language) << "\n";
    output << "audio_device=" << toUtf8(audioDevice) << "\n";

    // Keep the store bounded.
    if (m_resume.size() > 300) {
        m_resume.erase(m_resume.begin(), m_resume.begin() + (m_resume.size() - 300));
    }

    for (const auto& [path, seconds] : m_resume) {
        if (seconds <= 0.0) continue;
        output << "resume|" << toUtf8(path) << "|" << seconds << "\n";
    }

    // Playlist metadata, bounded the same way as resume points.
    if (m_durations.size() > 400) {
        m_durations.erase(m_durations.begin(), m_durations.begin() + (m_durations.size() - 400));
    }
    if (m_progress.size() > 400) {
        m_progress.erase(m_progress.begin(), m_progress.begin() + (m_progress.size() - 400));
    }
    for (const auto& [path, seconds] : m_durations) {
        if (seconds <= 0.0) continue;
        output << "duration|" << toUtf8(path) << "|" << seconds << "\n";
    }
    for (const auto& [path, seconds] : m_progress) {
        if (seconds <= 0.0) continue;
        output << "progress|" << toUtf8(path) << "|" << seconds << "\n";
    }

    output << "playlist_index=" << playlistIndex << "\n";
    for (const auto& path : playlist) {
        output << "playlist|" << toUtf8(path) << "\n";
    }

    for (const auto& path : favorites) {
        output << "favorite|" << toUtf8(path) << "\n";
    }
    for (const auto& path : recent) {
        output << "recent|" << toUtf8(path) << "\n";
    }
}

// Restores preference defaults (favorites, recent files and resume points are
// dropped; the saved playlist is intentionally kept).
void Config::resetDefaults() {
    ensureLoaded();

    subtitleFontSize = 44;
    subtitleBackground = true;
    subtitleBorder = true;
    subtitleFont = L"Microsoft YaHei UI";
    subtitleColor = 0xFFFFFF;
    resumeEnabled = true;
    hdrEnabled = false;
    dockWidth = 320;
    showControlBar = true;
    showTitleBar = true;
    alwaysOnTop = false;
    accent = 0;
    hardwareDecoding = 0;
    language = L"auto";
    audioDevice.clear();

    m_resume.clear();
    m_durations.clear();
    m_progress.clear();
    favorites.clear();
    recent.clear();
}

double Config::resumePosition(const std::wstring& path) const {
    const auto it = std::find_if(m_resume.begin(), m_resume.end(),
                                 [&](const auto& entry) { return entry.first == path; });
    return it == m_resume.end() ? 0.0 : it->second;
}

void Config::setResumePosition(const std::wstring& path, double seconds) {
    ensureLoaded();
    auto it = std::find_if(m_resume.begin(), m_resume.end(),
                           [&](const auto& entry) { return entry.first == path; });
    if (it == m_resume.end()) {
        m_resume.emplace_back(path, seconds);
    } else {
        it->second = seconds;
    }
}

void Config::clearResume(const std::wstring& path) {
    const auto it = std::find_if(m_resume.begin(), m_resume.end(),
                                 [&](const auto& entry) { return entry.first == path; });
    if (it != m_resume.end()) m_resume.erase(it);
}

double Config::fileDuration(const std::wstring& path) const {
    const auto it = std::find_if(m_durations.begin(), m_durations.end(),
                                 [&](const auto& entry) { return entry.first == path; });
    return it == m_durations.end() ? 0.0 : it->second;
}

void Config::setFileDuration(const std::wstring& path, double seconds) {
    if (path.empty() || seconds <= 0.0) return;
    ensureLoaded();

    auto it = std::find_if(m_durations.begin(), m_durations.end(),
                           [&](const auto& entry) { return entry.first == path; });
    if (it == m_durations.end()) {
        m_durations.emplace_back(path, seconds);
    } else {
        it->second = seconds;
    }
}

double Config::fileProgress(const std::wstring& path) const {
    const auto it = std::find_if(m_progress.begin(), m_progress.end(),
                                 [&](const auto& entry) { return entry.first == path; });
    return it == m_progress.end() ? 0.0 : it->second;
}

void Config::setFileProgress(const std::wstring& path, double seconds) {
    if (path.empty() || seconds < 0.0) return;
    ensureLoaded();

    auto it = std::find_if(m_progress.begin(), m_progress.end(),
                           [&](const auto& entry) { return entry.first == path; });
    if (it == m_progress.end()) {
        m_progress.emplace_back(path, seconds);
    } else {
        it->second = seconds;
    }
}
