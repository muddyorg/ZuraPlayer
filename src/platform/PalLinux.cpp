// Linux implementation of the platform abstraction layer.
//
// Nothing here depends on a GUI toolkit: paths, files, xdg-open, and the
// .desktop entry that stands in for Windows registry file associations.

#include "platform/Pal.h"

#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <unistd.h>

#include <fontconfig/fontconfig.h>

#include <algorithm>
#include <cerrno>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <cwchar>
#include <cwctype>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#if __has_include(<libavformat/avformat.h>)
#define ZURA_HAVE_LIBAVFORMAT 1
extern "C" {
#include <libavformat/avformat.h>
}
#endif

namespace {

// std::wstring is UTF-32 on Linux, so the conversions are plain code point
// walks rather than a library call.
std::string encodeUtf8(const std::wstring& text) {
    std::string out;
    out.reserve(text.size() * 3);
    for (const wchar_t wc : text) {
        const unsigned cp = unsigned(wc);
        if (cp < 0x80) {
            out.push_back(char(cp));
        } else if (cp < 0x800) {
            out.push_back(char(0xC0 | (cp >> 6)));
            out.push_back(char(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            out.push_back(char(0xE0 | (cp >> 12)));
            out.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(char(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(char(0xF0 | (cp >> 18)));
            out.push_back(char(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(char(0x80 | (cp & 0x3F)));
        }
    }
    return out;
}

std::wstring decodeUtf8(const std::string& text) {
    std::wstring out;
    out.reserve(text.size());
    size_t i = 0;
    while (i < text.size()) {
        const unsigned char lead = static_cast<unsigned char>(text[i]);
        unsigned cp = lead;
        int extra = 0;
        if (lead < 0x80) {
            cp = lead;
        } else if ((lead & 0xE0) == 0xC0) {
            cp = lead & 0x1Fu;
            extra = 1;
        } else if ((lead & 0xF0) == 0xE0) {
            cp = lead & 0x0Fu;
            extra = 2;
        } else if ((lead & 0xF8) == 0xF0) {
            cp = lead & 0x07u;
            extra = 3;
        } else {
            ++i;  // stray continuation byte, skip it
            continue;
        }
        if (i + size_t(extra) >= text.size()) break;
        for (int k = 1; k <= extra; ++k) {
            cp = (cp << 6) | (static_cast<unsigned char>(text[i + size_t(k)]) & 0x3Fu);
        }
        out.push_back(wchar_t(cp));
        i += size_t(extra) + 1;
    }
    return out;
}

std::wstring fromBytes(const char* bytes) {
    return bytes ? decodeUtf8(std::string(bytes)) : std::wstring();
}

std::wstring envPath(const char* name) {
    const char* value = std::getenv(name);
    if (!value || !*value) return {};
    return fromBytes(value);
}

std::wstring homeDirectory() {
    std::wstring home = envPath("HOME");
    if (!home.empty()) return home;
    return L"/tmp";
}

bool directoryExists(const std::wstring& path) {
    if (path.empty()) return false;
    struct stat info {};
    if (::stat(encodeUtf8(path).c_str(), &info) != 0) return false;
    return S_ISDIR(info.st_mode);
}

bool makeDirectories(const std::wstring& path) {
    if (path.empty()) return false;
    if (directoryExists(path)) return true;
    const size_t slash = path.find_last_of(L'/');
    if (slash != std::wstring::npos && slash > 0) {
        if (!makeDirectories(path.substr(0, slash))) return false;
    }
    if (::mkdir(encodeUtf8(path).c_str(), 0755) == 0) return true;
    return errno == EEXIST;
}

// Launches a detached helper process; the player keeps running if it fails.
bool spawn(const std::vector<std::string>& argv) {
    if (argv.empty()) return false;
    std::vector<char*> raw;
    raw.reserve(argv.size() + 1);
    for (const auto& arg : argv) raw.push_back(const_cast<char*>(arg.c_str()));
    raw.push_back(nullptr);

    const pid_t pid = ::fork();
    if (pid < 0) return false;
    if (pid == 0) {
        ::setsid();
        ::execvp(raw[0], raw.data());
        ::_exit(127);
    }
    return true;
}

const wchar_t* const kDesktopEntry =
    L"[Desktop Entry]\n"
    L"Type=Application\n"
    L"Name=ZuraPlayer\n"
    L"Comment=Fast local video player\n"
    L"Exec=\"%ls\" %%f\n"
    L"Terminal=false\n"
    L"Categories=AudioVideo;Player;Video;\n"
    L"MimeType=video/mp4;video/x-matroska;video/webm;video/x-msvideo;"
    L"video/quicktime;video/mpeg;video/ogg;video/x-flv;video/mp2t;\n";

std::wstring dataHome() {
    const std::wstring data = envPath("XDG_DATA_HOME");
    return data.empty() ? homeDirectory() + L"/.local/share" : data;
}

std::wstring desktopEntryPath() { return dataHome() + L"/applications/zuraplayer.desktop"; }

// Runs a helper synchronously and captures its stdout. Used for the desktop
// dialogs (zenity / kdialog), which print the chosen paths and exit.
bool runCapture(const std::vector<std::string>& argv, std::string& out) {
    if (argv.empty()) return false;

    std::vector<char*> raw;
    raw.reserve(argv.size() + 1);
    for (const auto& arg : argv) raw.push_back(const_cast<char*>(arg.c_str()));
    raw.push_back(nullptr);

    int fds[2] = {-1, -1};
    if (::pipe(fds) != 0) return false;

    const pid_t pid = ::fork();
    if (pid < 0) {
        ::close(fds[0]);
        ::close(fds[1]);
        return false;
    }
    if (pid == 0) {
        ::dup2(fds[1], STDOUT_FILENO);
        ::close(fds[0]);
        ::close(fds[1]);
        // Dialog helpers like to print warnings on stderr; keep them out of the
        // player's own log.
        const int devNull = ::open("/dev/null", O_WRONLY);
        if (devNull >= 0) {
            ::dup2(devNull, STDERR_FILENO);
            ::close(devNull);
        }
        ::execvp(raw[0], raw.data());
        ::_exit(127);
    }

    ::close(fds[1]);
    char buffer[4096];
    ssize_t count = 0;
    while ((count = ::read(fds[0], buffer, sizeof(buffer))) > 0) {
        out.append(buffer, size_t(count));
    }
    ::close(fds[0]);

    int status = 0;
    if (::waitpid(pid, &status, 0) < 0) return false;
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

// Whether a helper is on PATH; avoids forking a process per keystroke.
bool commandExists(const char* name) {
    const char* path = std::getenv("PATH");
    if (!path) return false;
    const std::string list(path);
    size_t start = 0;
    while (start <= list.size()) {
        const size_t colon = list.find(':', start);
        const std::string dir = list.substr(start, colon == std::string::npos ? std::string::npos
                                                                             : colon - start);
        if (!dir.empty()) {
            const std::string candidate = dir + "/" + name;
            if (::access(candidate.c_str(), X_OK) == 0) return true;
        }
        if (colon == std::string::npos) break;
        start = colon + 1;
    }
    return false;
}

// "*.mp4;*.mkv" (the Windows-style filter the app uses) -> "*.mp4 *.mkv"
std::string dialogPattern(const std::wstring& pattern) {
    std::string out = encodeUtf8(pattern);
    for (char& ch : out) {
        if (ch == ';' || ch == ',') ch = ' ';
    }
    return out;
}

std::vector<std::wstring> splitLines(const std::string& text) {
    std::vector<std::wstring> out;
    size_t start = 0;
    while (start < text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(start, end - start);
        start = end + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (!line.empty()) out.push_back(decodeUtf8(line));
    }
    return out;
}

}  // namespace

namespace pal {

std::string toUtf8(const std::wstring& text) { return encodeUtf8(text); }
std::wstring fromUtf8(const std::string& text) { return decodeUtf8(text); }

std::wstring uiLanguage() {
    // LC_ALL > LC_MESSAGES > LANG, per POSIX precedence.
    for (const char* name : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
        const char* value = std::getenv(name);
        if (!value || !*value) continue;
        std::string tag(value);
        // "zh_CN.UTF-8@euro" -> "zh-CN"
        const size_t dot = tag.find('.');
        if (dot != std::string::npos) tag.erase(dot);
        const size_t at = tag.find('@');
        if (at != std::string::npos) tag.erase(at);
        std::replace(tag.begin(), tag.end(), '_', '-');
        if (!tag.empty() && tag != "C" && tag != "POSIX") return decodeUtf8(tag);
    }
    return L"en-US";
}

std::wstring uiFontFamilyForLanguage(const std::wstring& languageTag) {
    // Linux has no Segoe/YaHei/Yu Gothic. Ask fontconfig for a sans-serif
    // family for this language that also covers CJK glyphs (U+4E2D 中 and
    // U+3042 あ); with fonts-noto-cjk installed this yields Noto Sans CJK
    // SC/JP, so Skia drawString does not need per-glyph fallback.
    std::string lang = encodeUtf8(languageTag);
    for (char& ch : lang) ch = char(std::tolower(static_cast<unsigned char>(ch)));

    FcPattern* pattern = FcPatternCreate();
    if (!pattern) return L"sans-serif";
    FcPatternAddString(pattern, FC_FAMILY,
                       reinterpret_cast<const FcChar8*>("sans-serif"));
    if (!lang.empty() && lang != "auto") {
        FcPatternAddString(pattern, FC_LANG, reinterpret_cast<const FcChar8*>(lang.c_str()));
    }
    FcCharSet* coverage = FcCharSetCreate();
    FcCharSetAddChar(coverage, 0x4E2D);  // 中
    FcCharSetAddChar(coverage, 0x3042);  // あ
    FcPatternAddCharSet(pattern, FC_CHARSET, coverage);
    FcConfigSubstitute(nullptr, pattern, FcMatchPattern);
    FcDefaultSubstitute(pattern);

    FcResult result = FcResultNoMatch;
    FcPattern* match = FcFontMatch(nullptr, pattern, &result);
    std::wstring family = L"sans-serif";
    if (match) {
        FcChar8* value = nullptr;
        if (FcPatternGetString(match, FC_FAMILY, 0, &value) == FcResultMatch && value) {
            family = decodeUtf8(reinterpret_cast<const char*>(value));
        }
        FcPatternDestroy(match);
    }
    FcPatternDestroy(pattern);
    FcCharSetDestroy(coverage);
    return family;
}

std::vector<std::wstring> subtitleFontFamilies() {
    std::vector<std::wstring> families;
    auto add = [&](const char* generic, const char* lang) {
        FcPattern* pattern = FcPatternCreate();
        if (!pattern) return;
        FcPatternAddString(pattern, FC_FAMILY,
                           reinterpret_cast<const FcChar8*>(generic));
        if (lang && *lang) {
            FcPatternAddString(pattern, FC_LANG, reinterpret_cast<const FcChar8*>(lang));
        }
        FcConfigSubstitute(nullptr, pattern, FcMatchPattern);
        FcDefaultSubstitute(pattern);
        FcResult result = FcResultNoMatch;
        FcPattern* match = FcFontMatch(nullptr, pattern, &result);
        if (match) {
            FcChar8* value = nullptr;
            if (FcPatternGetString(match, FC_FAMILY, 0, &value) == FcResultMatch && value) {
                std::wstring family = decodeUtf8(reinterpret_cast<const char*>(value));
                if (!family.empty() &&
                    std::find(families.begin(), families.end(), family) == families.end()) {
                    families.push_back(std::move(family));
                }
            }
            FcPatternDestroy(match);
        }
        FcPatternDestroy(pattern);
    };
    add("sans-serif", "zh-cn");
    add("serif", "zh-cn");
    add("sans-serif", "ja");
    if (families.empty()) families.push_back(L"sans-serif");
    return families;
}

std::wstring configDirectory() {
    const std::wstring base = envPath("XDG_CONFIG_HOME");
    const std::wstring root = base.empty() ? homeDirectory() + L"/.config" : base;
    const std::wstring directory = root + L"/ZuraPlayer";
    makeDirectories(directory);
    return directory;
}

std::wstring joinPath(const std::wstring& left, const std::wstring& right) {
    if (left.empty()) return right;
    if (right.empty()) return left;
    std::wstring out = left;
    if (out.back() != L'/') out.push_back(L'/');
    out += right;
    return out;
}

bool ensureDirectory(const std::wstring& path) { return makeDirectories(path); }

bool fileExists(const std::wstring& path) {
    if (path.empty()) return false;
    struct stat info {};
    return ::stat(encodeUtf8(path).c_str(), &info) == 0;
}

std::wstring fileName(const std::wstring& path) {
    const size_t slash = path.find_last_of(L'/');
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

std::wstring extension(const std::wstring& path) {
    const std::wstring name = fileName(path);
    const size_t dot = name.find_last_of(L'.');
    if (dot == std::wstring::npos || dot + 1 >= name.size()) return {};
    std::wstring out = name.substr(dot);
    for (wchar_t& ch : out) ch = wchar_t(std::tolower(int(ch)));
    return out;
}

std::filesystem::path pathFromString(const std::wstring& path) {
    return std::filesystem::path(encodeUtf8(path));
}

std::wstring pathToString(const std::filesystem::path& path) {
    return decodeUtf8(path.native());
}

std::wstring parentPath(const std::wstring& path) {
    const size_t slash = path.find_last_of(L'/');
    if (slash == std::wstring::npos) return {};
    if (slash == 0) return L"/";
    return path.substr(0, slash);
}

bool equalsIgnoreCase(const std::wstring& left, const std::wstring& right) {
    if (left.size() != right.size()) return false;
    for (size_t i = 0; i < left.size(); ++i) {
        if (std::towlower(left[i]) != std::towlower(right[i])) return false;
    }
    return true;
}

int naturalCompare(const std::wstring& left, const std::wstring& right) {
    size_t i = 0;
    size_t j = 0;
    while (i < left.size() && j < right.size()) {
        const wchar_t a = std::towlower(left[i]);
        const wchar_t b = std::towlower(right[j]);
        const bool aDigit = a >= L'0' && a <= L'9';
        const bool bDigit = b >= L'0' && b <= L'9';
        if (aDigit && bDigit) {
            size_t iEnd = i;
            size_t jEnd = j;
            while (iEnd < left.size() && left[iEnd] >= L'0' && left[iEnd] <= L'9') ++iEnd;
            while (jEnd < right.size() && right[jEnd] >= L'0' && right[jEnd] <= L'9') ++jEnd;
            const long long va = std::stoll(left.substr(i, iEnd - i));
            const long long vb = std::stoll(right.substr(j, jEnd - j));
            if (va != vb) return va < vb ? -1 : 1;
            i = iEnd;
            j = jEnd;
            continue;
        }
        if (a != b) return a < b ? -1 : 1;
        ++i;
        ++j;
    }
    if (i < left.size()) return 1;
    if (j < right.size()) return -1;
    return 0;
}

std::wstring localTimeStamp() {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    localtime_r(&now, &local);
    char buffer[32]{};
    std::strftime(buffer, sizeof(buffer), "%Y%m%d_%H%M%S", &local);
    std::wstring out;
    for (const char* p = buffer; *p; ++p) out.push_back(wchar_t(*p));
    return out;
}

std::wstring executablePath() {
    std::vector<char> buffer(4096);
    const ssize_t length = ::readlink("/proc/self/exe", buffer.data(), buffer.size() - 1);
    if (length <= 0) return {};
    buffer[size_t(length)] = '\0';
    return fromBytes(buffer.data());
}

double monotonicSeconds() {
    struct timespec ts {};
    ::clock_gettime(CLOCK_MONOTONIC, &ts);
    return double(ts.tv_sec) + double(ts.tv_nsec) / 1.0e9;
}

void fatalError(const std::wstring& message) {
    const std::string text = encodeUtf8(message);
    std::fprintf(stderr, "ZuraPlayer: %s\n", text.c_str());

    // A desktop-launched app has no terminal, so show the error in a native
    // dialog when one of the helpers is available.
    std::string ignored;
    if (commandExists("zenity")) {
        runCapture({"zenity", "--error", "--no-wrap", "--title=ZuraPlayer",
                    "--text=" + text},
                   ignored);
    } else if (commandExists("kdialog")) {
        runCapture({"kdialog", "--title", "ZuraPlayer", "--error", text}, ignored);
    }
}

bool revealInFileManager(const std::wstring& path) {
    if (path.empty()) return false;
    const bool directory = directoryExists(path);
    const std::wstring target = directory ? path : parentPath(path);
    if (target.empty()) return false;
    return spawn({"xdg-open", encodeUtf8(target)});
}

bool openExternally(const std::wstring& path) {
    if (path.empty()) return false;
    return spawn({"xdg-open", encodeUtf8(path)});
}

double probeMediaDuration(const std::wstring& path) {
#if ZURA_HAVE_LIBAVFORMAT
    if (path.empty()) return 0.0;
    AVFormatContext* context = nullptr;
    const std::string utf8 = encodeUtf8(path);
    if (avformat_open_input(&context, utf8.c_str(), nullptr, nullptr) != 0) return 0.0;

    double seconds = 0.0;
    if (avformat_find_stream_info(context, nullptr) >= 0 && context->duration > 0) {
        seconds = double(context->duration) / double(AV_TIME_BASE);
    }
    avformat_close_input(&context);
    return seconds;
#else
    // Built without libavformat headers: the playlist simply shows no length
    // for files that have never been played.
    (void)path;
    return 0.0;
#endif
}

bool supportsFileAssociation() { return true; }

bool registerFileAssociations(const std::wstring& executablePath) {
    if (executablePath.empty()) return false;

    const std::wstring applicationDirectory = dataHome() + L"/applications";
    if (!makeDirectories(applicationDirectory)) return false;

    wchar_t entry[1024]{};
    std::swprintf(entry, std::size(entry), kDesktopEntry, executablePath.c_str());

    const std::wstring desktopPath = applicationDirectory + L"/zuraplayer.desktop";
    std::FILE* file = std::fopen(encodeUtf8(desktopPath).c_str(), "wb");
    if (!file) return false;
    const std::string body = encodeUtf8(entry);
    std::fwrite(body.data(), 1, body.size(), file);
    std::fclose(file);
    ::chmod(encodeUtf8(desktopPath).c_str(), 0755);

    // Best effort: point every declared video MIME type at us, then refresh
    // the user desktop database when the helper is installed.
    static const char* const kVideoMimeTypes[] = {
        "video/mp4",       "video/x-matroska", "video/webm",    "video/x-msvideo",
        "video/quicktime", "video/mpeg",        "video/ogg",     "video/x-flv",
        "video/mp2t",
    };
    // xdg-mime rewrites mimeapps.list in $XDG_CONFIG_HOME; run it serially so
    // concurrent writers cannot clobber each other's entries.
    (void)configDirectory();
    std::string ignored;
    for (const char* mime : kVideoMimeTypes) {
        runCapture({"xdg-mime", "default", "zuraplayer.desktop", mime}, ignored);
    }
    runCapture({"update-desktop-database", encodeUtf8(applicationDirectory)}, ignored);
    return true;
}

bool unregisterFileAssociations() {
    const std::wstring desktopPath = desktopEntryPath();
    if (desktopPath.empty()) return false;
    return std::remove(encodeUtf8(desktopPath).c_str()) == 0;
}

bool areFileAssociationsRegistered() { return fileExists(desktopEntryPath()); }

std::wstring picturesDirectory() {
    // Follow XDG user-dirs (localised folders like ~/图片) when configured.
    std::wstring dir;
    const std::wstring configHome = envPath("XDG_CONFIG_HOME").empty()
                                        ? homeDirectory() + L"/.config"
                                        : envPath("XDG_CONFIG_HOME");
    std::ifstream input(encodeUtf8(configHome + L"/user-dirs.dirs"));
    std::string line;
    while (std::getline(input, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string prefix = "XDG_PICTURES_DIR=";
        if (line.rfind(prefix, 0) != 0) continue;
        std::string value = line.substr(prefix.size());
        if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
            value = value.substr(1, value.size() - 2);
        }
        std::string expanded;
        for (size_t i = 0; i < value.size(); ++i) {
            if (value[i] == '\\' && i + 1 < value.size()) {
                expanded.push_back(value[++i]);
            } else if (value.compare(i, 5, "$HOME") == 0) {
                expanded += encodeUtf8(homeDirectory());
                i += 4;
            } else {
                expanded.push_back(value[i]);
            }
        }
        if (!expanded.empty()) {
            dir = decodeUtf8(expanded);
            break;
        }
    }
    if (dir.empty()) dir = homeDirectory() + L"/Pictures";
    ensureDirectory(dir);
    return dir;
}

void initRuntime() {
    // No COM, no DPI awareness: the compositor handles scaling.
}

std::vector<std::wstring> openFilesDialog(void*, const std::wstring& title,
                                          const std::vector<FileFilter>& filters) {
    // zenity (GTK) is the common denominator on GNOME/XFCE/Cinnamon; kdialog
    // covers KDE. A portal dialog would need the whole org.freedesktop.portal
    // D-Bus dance, which is not worth it for a file picker.
    const std::string titleUtf8 = encodeUtf8(title);

    if (commandExists("zenity")) {
        std::vector<std::string> argv{"zenity", "--file-selection", "--multiple",
                                      "--separator=\n", "--title=" + titleUtf8};
        for (const auto& filter : filters) {
            argv.push_back("--file-filter=" + encodeUtf8(filter.label) + " | " +
                           dialogPattern(filter.pattern));
        }
        std::string out;
        if (!runCapture(argv, out)) return {};
        return splitLines(out);
    }

    if (commandExists("kdialog")) {
        std::vector<std::string> argv{"kdialog", "--title", titleUtf8, "--multiple",
                                      "--separate-output", "--getopenfilename",
                                      encodeUtf8(homeDirectory())};
        for (const auto& filter : filters) {
            argv.push_back(encodeUtf8(filter.label) + " (" + dialogPattern(filter.pattern) + ")");
        }
        std::string out;
        if (!runCapture(argv, out)) return {};
        return splitLines(out);
    }

    return {};
}

std::wstring pickFolderDialog(void*, const std::wstring& title) {
    const std::string titleUtf8 = encodeUtf8(title);

    if (commandExists("zenity")) {
        std::string out;
        if (runCapture({"zenity", "--file-selection", "--directory", "--title=" + titleUtf8}, out)) {
            const std::vector<std::wstring> lines = splitLines(out);
            if (!lines.empty()) return lines.front();
        }
        return {};
    }

    if (commandExists("kdialog")) {
        std::string out;
        if (runCapture({"kdialog", "--title", titleUtf8, "--getexistingdirectory",
                        encodeUtf8(homeDirectory())}, out)) {
            const std::vector<std::wstring> lines = splitLines(out);
            if (!lines.empty()) return lines.front();
        }
        return {};
    }

    return {};
}

}  // namespace pal