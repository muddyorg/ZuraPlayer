#include "FileAssoc.h"

#include <windows.h>
#include <shlobj.h>

#include <string>
#include <vector>

namespace {

constexpr wchar_t kProgId[] = L"ZuraPlayer.Video";
constexpr wchar_t kAppKey[] = L"Applications\\ZuraPlayer.exe";

const wchar_t* const kExtensions[] = {
    L".mp4", L".mkv", L".avi", L".mov", L".webm", L".flv",
    L".ts",  L".m4v", L".mpg", L".wmv", L".m2ts", L".rmvb",
};

bool setDefault(const std::wstring& subKey, const std::wstring& value) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, subKey.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr,
                        &key, nullptr) != ERROR_SUCCESS) {
        return false;
    }
    const LSTATUS status =
        RegSetValueExW(key, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                       DWORD((value.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
    return status == ERROR_SUCCESS;
}

bool readDefault(const std::wstring& subKey, std::wstring& value) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, subKey.c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS) {
        return false;
    }

    wchar_t buffer[512]{};
    DWORD size = sizeof(buffer);
    DWORD type = 0;
    const LSTATUS status = RegQueryValueExW(key, nullptr, nullptr, &type,
                                            reinterpret_cast<BYTE*>(buffer), &size);
    RegCloseKey(key);

    if (status != ERROR_SUCCESS || type != REG_SZ) return false;
    value = buffer;
    return true;
}

bool deleteKeyTree(const std::wstring& subKey) {
    return RegDeleteTreeW(HKEY_CURRENT_USER, subKey.c_str()) == ERROR_SUCCESS ||
           GetLastError() == ERROR_FILE_NOT_FOUND;
}

bool setString(const std::wstring& subKey, const wchar_t* name, const std::wstring& value) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, subKey.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr,
                        &key, nullptr) != ERROR_SUCCESS) {
        return false;
    }
    const LSTATUS status =
        RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                       DWORD((value.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
    return status == ERROR_SUCCESS;
}

}  // namespace

bool registerFileAssociations(const std::wstring& exePath) {
    const std::wstring classes = L"Software\\Classes\\";

    // ProgID
    if (!setDefault(classes + kProgId, L"ZuraPlayer 视频")) return false;
    if (!setString(classes + kProgId + L"\\DefaultIcon", nullptr, L"\"" + exePath + L"\",0")) {
        return false;
    }
    if (!setDefault(classes + kProgId + L"\\shell\\open\\command",
                    L"\"" + exePath + L"\" \"%1\"")) {
        return false;
    }

    // Extensions
    for (const wchar_t* extension : kExtensions) {
        if (!setDefault(classes + extension, kProgId)) return false;
    }

    // Applications entry (used by "Open with")
    if (!setDefault(classes + kAppKey + L"\\shell\\open\\command",
                    L"\"" + exePath + L"\" \"%1\"")) {
        return false;
    }
    if (!setString(classes + kAppKey, L"FriendlyAppName", L"ZuraPlayer")) return false;

    for (const wchar_t* extension : kExtensions) {
        if (!setString(classes + kAppKey + L"\\SupportedTypes", extension, L"")) return false;
    }

    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return true;
}

bool unregisterFileAssociations() {
    const std::wstring classes = L"Software\\Classes\\";

    for (const wchar_t* extension : kExtensions) {
        std::wstring current;
        if (readDefault(classes + extension, current) && current == kProgId) {
            deleteKeyTree(classes + extension);
        }
    }

    deleteKeyTree(classes + kProgId);
    deleteKeyTree(classes + kAppKey);
    deleteKeyTree(classes + L"ZuraPlayer.Video");

    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return true;
}

bool areFileAssociationsRegistered() {
    std::wstring current;
    if (!readDefault(L"Software\\Classes\\.mp4", current)) return false;
    return current == kProgId;
}
