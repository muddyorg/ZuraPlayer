#pragma once

#include <filesystem>
#include <string>
#include <vector>

// Platform abstraction layer (PAL).
//
// Everything the rest of the player needs from the operating system that is
// *not* windowing, painting or video output lives here, so those three big
// subsystems keep their own interfaces (IWindow / Painter / IPlayer). Nothing
// in this header may include windows.h; the implementation files are the only
// place that knows the platform.
//
// String convention: the whole app keeps using std::wstring (UTF-16 on
// Windows, UTF-32 on Linux/macOS). Conversion happens here, at the boundary
// with the OS and with UTF-8 APIs such as libmpv.
namespace pal {

// ---------------------------------------------------------------- text ----
std::string toUtf8(const std::wstring& text);
std::wstring fromUtf8(const std::string& text);
// OS UI language tag such as "zh-CN" / "en-US". Falls back to "en-US".
std::wstring uiLanguage();
// Lead UI font family for a language tag; the returned family is guaranteed to
// exist on the platform or be a sane default (Windows: Segoe/YaHei/Yu Gothic;
// Linux: fontconfig match with CJK coverage).
std::wstring uiFontFamilyForLanguage(const std::wstring& languageTag);
// Selectable subtitle font families available on this platform.
std::vector<std::wstring> subtitleFontFamilies();

// ----------------------------------------------------------- filesystem ----
// Per-user directory for config.ini, created on first call.
std::wstring configDirectory();
std::wstring joinPath(const std::wstring& left, const std::wstring& right);
bool ensureDirectory(const std::wstring& path);
bool fileExists(const std::wstring& path);
std::wstring fileName(const std::wstring& path);
// Lower-case extension including the dot, or empty.
std::wstring extension(const std::wstring& path);
std::wstring parentPath(const std::wstring& path);
// Locale-independent wstring <-> std::filesystem::path conversion. On Windows
// the wide string is native UTF-16; on POSIX it is UTF-8 (std::filesystem's
// implicit wchar_t conversion uses the C++ global locale and throws on any
// non-ASCII path when that locale is "C").
std::filesystem::path pathFromString(const std::wstring& path);
std::wstring pathToString(const std::filesystem::path& path);
// Case-insensitive comparison, matching how the OS treats file names.
bool equalsIgnoreCase(const std::wstring& left, const std::wstring& right);
// Explorer-style ordering ("ep 2" before "ep 10").
int naturalCompare(const std::wstring& left, const std::wstring& right);
// Local time as "YYYYMMDD_HHMMSS", for generated file names.
std::wstring localTimeStamp();

// ------------------------------------------------------------- process ----
std::wstring executablePath();
// Seconds from an arbitrary origin, monotonic. Replaces QPC/clock_gettime.
double monotonicSeconds();
// Blocking error dialog (MessageBox on Windows, stderr elsewhere).
void fatalError(const std::wstring& message);

// --------------------------------------------------------------- shell ----
// Opens a folder in the file manager, selecting the file when possible.
bool revealInFileManager(const std::wstring& path);
// Opens any path or URL with the user's default handler.
bool openExternally(const std::wstring& path);
// Per-user pictures folder, used for screenshots. Never empty.
std::wstring picturesDirectory();

// -------------------------------------------------------------- runtime ----
// One-time process setup that must happen before any window exists: COM/OLE
// apartment and per-monitor DPI awareness. Safe to call more than once.
void initRuntime();

// -------------------------------------------------------------- dialogs ----
struct FileFilter {
    std::wstring label;    // shown in the dialog, already translated
    std::wstring pattern;  // e.g. "*.mp4;*.mkv"
};

// Native multi-select open dialog. Empty result means "cancelled".
std::vector<std::wstring> openFilesDialog(void* owner, const std::wstring& title,
                                          const std::vector<FileFilter>& filters);
// Native folder picker. Empty result means "cancelled".
std::wstring pickFolderDialog(void* owner, const std::wstring& title);

// --------------------------------------------------------------- media ----
// Container duration in seconds, 0 when unknown. Best-effort fallback used by
// the playlist for files that have never been played.
double probeMediaDuration(const std::wstring& path);

// ---------------------------------------------------------- integration ----
bool supportsFileAssociation();
bool registerFileAssociations(const std::wstring& executablePath);
bool unregisterFileAssociations();
bool areFileAssociationsRegistered();

}  // namespace pal