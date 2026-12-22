// Windows implementation of the platform abstraction layer.

#include "platform/Pal.h"

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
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

}  // namespace pal