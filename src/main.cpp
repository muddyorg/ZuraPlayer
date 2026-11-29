#include <windows.h>
#include <shellapi.h>

#include <string>
#include <vector>

#include "app/App.h"
#include "core/FileAssoc.h"

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand) {
    std::vector<std::wstring> arguments;
    std::vector<std::wstring> initialFiles;

    int argc = 0;
    if (LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc)) {
        for (int i = 1; i < argc; ++i) {
            if (argv[i] && argv[i][0]) {
                arguments.emplace_back(argv[i]);
            }
        }
        LocalFree(argv);
    }

    // Headless maintenance switches (used by the installer and scripts).
    if (!arguments.empty() && (arguments[0] == L"--register" || arguments[0] == L"--unregister")) {
        wchar_t path[MAX_PATH]{};
        GetModuleFileNameW(nullptr, path, MAX_PATH);
        const bool ok = arguments[0] == L"--register" ? registerFileAssociations(path)
                                                      : unregisterFileAssociations();
        return ok ? 0 : 1;
    }

    for (const auto& argument : arguments) {
        if (argument.rfind(L"--", 0) != 0) {
            initialFiles.push_back(argument);
        }
    }

    App app;
    if (!app.init(instance, showCommand, initialFiles)) {
        MessageBoxW(nullptr, L"ZuraPlayer 启动失败。", L"ZuraPlayer", MB_ICONERROR | MB_OK);
        return 1;
    }

    const int code = app.run();
    app.shutdown();
    return code;
}
