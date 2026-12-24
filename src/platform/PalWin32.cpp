// Windows implementation of the platform abstraction layer.

#include "platform/Pal.h"

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shobjidl.h>

#include <algorithm>

#include "core/FileAssoc.h"

namespace {

// COM apartment for background workers (playlist probing). Initialised on
// first use of the calling thread and released when the thread exits; a thread
// that already brought up COM itself simply keeps its own model.
struct ApartmentInit {
    bool owned = false;

    ApartmentInit() {
        const HRESULT hr = CoInitializeEx(nullptr,
                                          COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        owned = SUCCEEDED(hr);
    }

    ~ApartmentInit() {
        if (owned) CoUninitialize();
    }
};

ApartmentInit& apartment() {
    static thread_local ApartmentInit instance;
    return instance;
}

wchar_t lowerAscii(wchar_t ch) {
    return (ch >= L'A' && ch <= L'Z') ? wchar_t(ch - L'A' + L'a') : ch;
}

}  // namespace

namespace pal {

std::string toUtf8(const std::wstring& text) {
    if (text.empty()) return {};
    const int length = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), int(text.size()),
                                           nullptr, 0, nullptr, nullptr);
    if (length <= 0) return {};
    std::string out(size_t(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), int(text.size()), out.data(), length,
                        nullptr, nullptr);
    return out;
}

std::wstring fromUtf8(const std::string& text) {
    if (text.empty()) return {};
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0);
    if (length <= 0) return {};
    std::wstring out(size_t(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), out.data(), length);
    return out;
}

std::wstring uiLanguage() {
    wchar_t buffer[LOCALE_NAME_MAX_LENGTH]{};
    const int length = GetUserDefaultLocaleName(buffer, LOCALE_NAME_MAX_LENGTH);
    if (length > 0) return std::wstring(buffer, size_t(length - 1));
    return L"en-US";
}

std::wstring uiFontFamilyForLanguage(const std::wstring& languageTag) {
    if (languageTag == L"ja-JP") return L"Yu Gothic UI";
    if (languageTag == L"en-US") return L"Segoe UI";
    return L"Microsoft YaHei UI";
}

std::vector<std::wstring> subtitleFontFamilies() {
    return {L"Microsoft YaHei UI", L"Segoe UI", L"SimHei", L"KaiTi", L"DengXian"};
}

std::wstring configDirectory() {
    wchar_t buffer[MAX_PATH]{};
    const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", buffer, MAX_PATH);
    if (length > 0 && length < MAX_PATH) {
        return std::wstring(buffer) + L"\\ZuraPlayer";
    }
    return L".\\ZuraPlayer";
}

std::wstring joinPath(const std::wstring& left, const std::wstring& right) {
    if (left.empty()) return right;
    if (right.empty()) return left;
    std::wstring out = left;
    if (out.back() != L'\\' && out.back() != L'/') out.push_back(L'\\');
    out += right;
    return out;
}

bool ensureDirectory(const std::wstring& path) {
    if (path.empty()) return false;
    if (CreateDirectoryW(path.c_str(), nullptr)) return true;
    const DWORD error = GetLastError();
    if (error == ERROR_ALREADY_EXISTS) return true;
    // Create the chain one level at a time so a fresh profile still works.
    const size_t slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos || slash == 0) return false;
    if (!ensureDirectory(path.substr(0, slash))) return false;
    return CreateDirectoryW(path.c_str(), nullptr) != 0 || GetLastError() == ERROR_ALREADY_EXISTS;
}

bool fileExists(const std::wstring& path) {
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES;
}

std::wstring fileName(const std::wstring& path) {
    const size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

std::wstring extension(const std::wstring& path) {
    const std::wstring name = fileName(path);
    const size_t dot = name.find_last_of(L'.');
    if (dot == std::wstring::npos || dot + 1 >= name.size()) return {};
    std::wstring out = name.substr(dot);
    std::transform(out.begin(), out.end(), out.begin(), lowerAscii);
    return out;
}

std::filesystem::path pathFromString(const std::wstring& path) {
    return std::filesystem::path(path);
}

std::wstring pathToString(const std::filesystem::path& path) {
    return path.wstring();
}

std::wstring parentPath(const std::wstring& path) {
    const size_t slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return {};
    if (slash == 0) return path.substr(0, 1);
    return path.substr(0, slash);
}

std::wstring executablePath() {
    std::wstring buffer(MAX_PATH, L'\0');
    while (true) {
        const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), DWORD(buffer.size()));
        if (length == 0) return {};
        if (length < buffer.size()) {
            buffer.resize(length);
            return buffer;
        }
        buffer.resize(buffer.size() * 2);
    }
}

bool equalsIgnoreCase(const std::wstring& left, const std::wstring& right) {
    return lstrcmpiW(left.c_str(), right.c_str()) == 0;
}

int naturalCompare(const std::wstring& left, const std::wstring& right) {
    return StrCmpLogicalW(left.c_str(), right.c_str());
}

std::wstring localTimeStamp() {
    SYSTEMTIME time{};
    GetLocalTime(&time);
    wchar_t buffer[32]{};
    swprintf_s(buffer, 32, L"%04d%02d%02d_%02d%02d%02d", time.wYear, time.wMonth,
               time.wDay, time.wHour, time.wMinute, time.wSecond);
    return buffer;
}

double monotonicSeconds() {
    static const double period = [] {
        LARGE_INTEGER frequency{};
        QueryPerformanceFrequency(&frequency);
        return frequency.QuadPart > 0 ? 1.0 / double(frequency.QuadPart) : 0.0;
    }();
    LARGE_INTEGER counter{};
    QueryPerformanceCounter(&counter);
    return double(counter.QuadPart) * period;
}

void fatalError(const std::wstring& message) {
    MessageBoxW(nullptr, message.c_str(), L"ZuraPlayer", MB_ICONERROR | MB_OK);
}

bool revealInFileManager(const std::wstring& path) {
    if (path.empty()) return false;
    const DWORD attributes = GetFileAttributesW(path.c_str());
    const bool directory = attributes != INVALID_FILE_ATTRIBUTES &&
                           (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    if (directory) {
        return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", path.c_str(), nullptr,
                                                       nullptr, SW_SHOWNORMAL)) > 32;
    }
    const std::wstring arguments = L"/select,\"" + path + L"\"";
    return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", L"explorer.exe",
                                                   arguments.c_str(), nullptr,
                                                   SW_SHOWNORMAL)) > 32;
}

bool openExternally(const std::wstring& path) {
    if (path.empty()) return false;
    return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", path.c_str(), nullptr,
                                                   nullptr, SW_SHOWNORMAL)) > 32;
}

double probeMediaDuration(const std::wstring& path) {
    if (path.empty()) return 0.0;
    apartment();

    // {64440490-4C8B-11D1-8B70-080036B11A03}, PID 3 = System.Media.Duration,
    // stored as a 100 ns tick count. Declared locally so the file does not have
    // to pull in propkey.h.
    const PROPERTYKEY pkey = {
        {0x64440490, 0x4C8B, 0x11D1, {0x8B, 0x70, 0x08, 0x00, 0x36, 0xB1, 0x1A, 0x03}},
        3};

    IShellItem2* item = nullptr;
    if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item))) ||
        item == nullptr) {
        return 0.0;
    }
    ULONGLONG ticks = 0;
    const HRESULT hr = item->GetUInt64(pkey, &ticks);
    item->Release();
    if (FAILED(hr) || ticks == 0) return 0.0;
    return double(ticks) / 1.0e7;
}

bool supportsFileAssociation() { return true; }

bool registerFileAssociations(const std::wstring& executablePath) {
    return ::registerFileAssociations(executablePath);
}

bool unregisterFileAssociations() { return ::unregisterFileAssociations(); }

bool areFileAssociationsRegistered() { return ::areFileAssociationsRegistered(); }

std::wstring picturesDirectory() {
    PWSTR path = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Pictures, 0, nullptr, &path)) && path) {
        std::wstring out(path);
        CoTaskMemFree(path);
        return out;
    }
    return configDirectory();
}

void initRuntime() {
    apartment();
    OleInitialize(nullptr);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
}

std::vector<std::wstring> openFilesDialog(void* owner, const std::wstring& title,
                                          const std::vector<FileFilter>& filters) {
    std::vector<std::wstring> out;
    IFileOpenDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&dialog)))) {
        return out;
    }

    std::vector<COMDLG_FILTERSPEC> specs;
    specs.reserve(filters.size());
    for (const auto& filter : filters) {
        specs.push_back(COMDLG_FILTERSPEC{filter.label.c_str(), filter.pattern.c_str()});
    }
    if (!specs.empty()) dialog->SetFileTypes(UINT(specs.size()), specs.data());
    if (!title.empty()) dialog->SetTitle(title.c_str());

    DWORD options = 0;
    if (SUCCEEDED(dialog->GetOptions(&options))) {
        dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST |
                           FOS_ALLOWMULTISELECT);
    }

    if (SUCCEEDED(dialog->Show(static_cast<HWND>(owner)))) {
        IShellItemArray* results = nullptr;
        if (SUCCEEDED(dialog->GetResults(&results))) {
            DWORD count = 0;
            if (SUCCEEDED(results->GetCount(&count))) {
                out.reserve(count);
                for (DWORD i = 0; i < count; ++i) {
                    IShellItem* item = nullptr;
                    if (FAILED(results->GetItemAt(i, &item))) continue;
                    PWSTR path = nullptr;
                    if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                        out.emplace_back(path);
                        CoTaskMemFree(path);
                    }
                    item->Release();
                }
            }
            results->Release();
        }
    }

    dialog->Release();
    return out;
}

std::wstring pickFolderDialog(void* owner, const std::wstring& title) {
    IFileOpenDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&dialog)))) {
        return {};
    }

    DWORD options = 0;
    if (SUCCEEDED(dialog->GetOptions(&options))) {
        dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM |
                           FOS_PATHMUSTEXIST);
    }
    if (!title.empty()) dialog->SetTitle(title.c_str());

    std::wstring out;
    if (SUCCEEDED(dialog->Show(static_cast<HWND>(owner)))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dialog->GetResult(&item))) {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                out = path;
                CoTaskMemFree(path);
            }
            item->Release();
        }
    }

    dialog->Release();
    return out;
}

}  // namespace pal