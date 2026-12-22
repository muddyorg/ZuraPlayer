#pragma once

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