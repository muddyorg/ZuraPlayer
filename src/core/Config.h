#pragma once

#include <string>
#include <vector>

// Tiny INI-ish store in %LOCALAPPDATA%\ZuraPlayer\config.ini.
//
// Format:
//   sub_font_size=44
//   ...
//   resume|<path>|<seconds>
//   playlist_index=3
//   playlist|<path>
class Config {
public:
    void load();
    void save();
    // Restores preference defaults (keeps the saved playlist).
    void resetDefaults();

    [[nodiscard]] double resumePosition(const std::wstring& path) const;
    void setResumePosition(const std::wstring& path, double seconds);
    void clearResume(const std::wstring& path);

    // Media facts used by the playlist (duration + last watched position).
    // Kept separate from resume so a finished episode still shows 100% while
    // not resuming at the very end.
    [[nodiscard]] double fileDuration(const std::wstring& path) const;
    void setFileDuration(const std::wstring& path, double seconds);
    [[nodiscard]] double fileProgress(const std::wstring& path) const;
    void setFileProgress(const std::wstring& path, double seconds);

    // Preferences (everything except the saved playlist).
    int subtitleFontSize = 44;
    bool subtitleBackground = true;
    bool subtitleBorder = true;
    std::wstring subtitleFont = L"Microsoft YaHei UI";
    unsigned subtitleColor = 0xFFFFFF;
    bool resumeEnabled = true;
    bool associationRegistered = false;
    bool hdrEnabled = false;
    bool playlistOpen = false;
    int dockWidth = 320;
    bool showControlBar = true;
    bool showTitleBar = true;
    bool alwaysOnTop = false;
    int accent = 0;
    // 0 = auto (hardware first), 1 = force D3D11VA, 2 = software.
    int hardwareDecoding = 0;
    // UI language tag: "auto" (follow the OS) or a pack tag ("zh-CN"/"en-US"/"ja-JP").
    std::wstring language = L"auto";
    // mpv audio-device handle; empty means the backend default.
    std::wstring audioDevice;

    // Playlist, favorites and recent files. `playlistIndex` selects the item to
    // restore on the next parameter-less start.
    std::vector<std::wstring> playlist;
    int playlistIndex = -1;
    std::vector<std::wstring> favorites;
    std::vector<std::wstring> recent;

    [[nodiscard]] const std::wstring& filePath() const { return m_path; }
    static std::wstring defaultDirectory();

private:
    void ensureLoaded();

    std::wstring m_path;
    std::vector<std::pair<std::wstring, double>> m_resume;
    std::vector<std::pair<std::wstring, double>> m_durations;
    std::vector<std::pair<std::wstring, double>> m_progress;
    bool m_loaded = false;
};
