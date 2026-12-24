#pragma once

// Semantic icon table. UI code asks for ui::Icon::Play instead of hard-coding
// a private-use glyph, so each platform can pick its own icon font:
//   Windows: Segoe MDL2 Assets (ships with the OS)
//   Linux:   Material Icons (assets/fonts/MaterialIcons-Regular.ttf, Apache-2.0)
// The codepoint list for the bundled font lives in
// assets/fonts/MaterialIcons-Regular.codepoints.

namespace ui {

enum class Icon {
    Play,
    Pause,
    Minimize,
    Maximize,
    Restore,
    Close,
    ChevronDown,
    ChevronRight,
    Previous,
    Rewind,
    Forward,
    Next,
    Stop,
    VolumeOff,
    VolumeUp,
    Settings,
    Playlist,
    Fullscreen,
    Check,
};

#if defined(_WIN32)
inline constexpr const wchar_t* kIconFontFamily = L"Segoe MDL2 Assets";
inline constexpr bool kCompactRestoreIcon = false;

inline constexpr const wchar_t* iconGlyph(Icon icon) {
    switch (icon) {
        case Icon::Play: return L"\uE768";
        case Icon::Pause: return L"\uE769";
        case Icon::Minimize: return L"\uE921";
        case Icon::Maximize: return L"\uE922";
        case Icon::Restore: return L"\uE923";
        case Icon::Close: return L"\uE8BB";
        case Icon::ChevronDown: return L"\uE70D";
        case Icon::ChevronRight: return L"\uE76C";
        case Icon::Previous: return L"\uE892";
        case Icon::Rewind: return L"\uE72B";
        case Icon::Forward: return L"\uE72A";
        case Icon::Next: return L"\uE893";
        case Icon::Stop: return L"\uE71A";
        case Icon::VolumeOff: return L"\uE74F";
        case Icon::VolumeUp: return L"\uE767";
        case Icon::Settings: return L"\uE713";
        case Icon::Playlist: return L"\uE8FD";
        case Icon::Fullscreen: return L"\uE740";
        case Icon::Check: return L"\uE73E";
    }
    return L"";
}
#else
inline constexpr const wchar_t* kIconFontFamily = L"Material Icons";
// Material's filter_none glyph is optically larger than the other caption
// icons, so draw it one size down.
inline constexpr bool kCompactRestoreIcon = true;

inline constexpr const wchar_t* iconGlyph(Icon icon) {
    switch (icon) {
        case Icon::Play: return L"\uE037";          // play_arrow
        case Icon::Pause: return L"\uE034";         // pause
        case Icon::Minimize: return L"\uF108";      // horizontal_rule
        case Icon::Maximize: return L"\uE3C6";      // crop_square
        case Icon::Restore: return L"\uE3E0";       // filter_none
        case Icon::Close: return L"\uE5CD";         // close
        case Icon::ChevronDown: return L"\uE5CF";   // expand_more
        case Icon::ChevronRight: return L"\uE5CC";  // chevron_right
        case Icon::Previous: return L"\uE045";      // skip_previous
        case Icon::Rewind: return L"\uE020";        // fast_rewind
        case Icon::Forward: return L"\uE01F";       // fast_forward
        case Icon::Next: return L"\uE044";          // skip_next
        case Icon::Stop: return L"\uE047";          // stop
        case Icon::VolumeOff: return L"\uE04F";     // volume_off
        case Icon::VolumeUp: return L"\uE050";      // volume_up
        case Icon::Settings: return L"\uE8B8";      // settings
        case Icon::Playlist: return L"\uE05F";      // playlist_play
        case Icon::Fullscreen: return L"\uE5D0";    // fullscreen
        case Icon::Check: return L"\uE5CA";         // check
    }
    return L"";
}
#endif

}  // namespace ui
