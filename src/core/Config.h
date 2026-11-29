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
    int accent = 0;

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
    bool m_loaded = false;
};
