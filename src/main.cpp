#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

#include <string>
#include <vector>

#include "app/App.h"
#include "core/FileAssoc.h"
#include "platform/Pal.h"

namespace {

int runApplication(const std::vector<std::wstring>& arguments) {
    // Headless maintenance switches (used by the installer and scripts).
    if (!arguments.empty() && (arguments[0] == L"--register" || arguments[0] == L"--unregister")) {
        const std::wstring exePath = pal::executablePath();
        const bool ok = arguments[0] == L"--register" ? registerFileAssociations(exePath)
                                                      : unregisterFileAssociations();
        return ok ? 0 : 1;
    }

    std::vector<std::wstring> initialFiles;
    for (const auto& argument : arguments) {
        if (argument.rfind(L"--", 0) != 0) {
            initialFiles.push_back(argument);
        }
    }

    App app;
    if (!app.init(initialFiles)) {
        const std::wstring error = app.startupError();
        pal::fatalError(error.empty() ? L"ZuraPlayer 启动失败。" : error);
        return 1;
    }

    const int code = app.run();
    app.shutdown();
    return code;
}

}  // namespace

#ifdef _WIN32
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    std::vector<std::wstring> arguments;

    int argc = 0;
    if (LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc)) {
        for (int i = 1; i < argc; ++i) {
            if (argv[i] && argv[i][0]) {
                arguments.emplace_back(argv[i]);
            }
        }
        LocalFree(argv);
    }
    return runApplication(arguments);
}
#else
int main(int argc, char** argv) {
    std::vector<std::wstring> arguments;
    for (int i = 1; i < argc; ++i) {
        if (argv[i] && argv[i][0]) {
            arguments.push_back(pal::fromUtf8(argv[i]));
        }
    }
    return runApplication(arguments);
}
#endif
