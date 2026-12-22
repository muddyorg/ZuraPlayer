cmake_minimum_required(VERSION 3.28)
project(ZuraPlayer LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

# The C/C++ runtime is linked statically on MSVC so the Release folder does not
# need the VC++ 2015-2022 redistributable on the target machine.
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

option(ZURA_WITH_MPV "Build with the libmpv backend (requires third_party/mpv)" OFF)

# Auto-enable the mpv backend once the headers are present.
if(EXISTS "${CMAKE_SOURCE_DIR}/third_party/mpv/include/mpv/client.h")
    set(ZURA_WITH_MPV ON)
endif()

# ---------------------------------------------------------------------------
# Sources
#
# ZURA_CORE_SOURCES      pure player logic; reaches the OS only through
#                        platform/Pal.h and IPlayer, so it is already portable.
# ZURA_PLATFORM_SOURCES  one implementation per OS (paths, files, shell, probe).
# ZURA_SHELL_SOURCES     the Windows shell: entry point, window proc, D3D11/D2D
#                        renderer, Win32 drag source. See docs/跨平台移植方案.md.
# ---------------------------------------------------------------------------
set(ZURA_CORE_SOURCES
    src/core/Config.cpp
    src/core/MediaProbe.cpp
    src/core/Series.cpp
    src/core/Strings.cpp
    src/core/Strings.h
    src/core/Strings.zh.def
    src/core/Strings.en.def
    src/core/Strings.ja.def
    src/player/NullPlayer.cpp
)

if(ZURA_WITH_MPV)
    # MpvPlayer still owns the D3D11 zero-copy path (M4 moves it behind
    # IPlayer::videoFrame with a per-OS render API).
    list(APPEND ZURA_CORE_SOURCES src/player/MpvPlayer.cpp)
endif()

set(ZURA_PLATFORM_SOURCES)
set(ZURA_SHELL_SOURCES)

if(WIN32)
    list(APPEND ZURA_SHELL_SOURCES
        src/main.cpp
        src/app/App.cpp
        src/gfx/Renderer.cpp
        src/gfx/PainterD2D.cpp
        src/gfx/PainterD2D.h
        src/gfx/Painter.h
        src/ui/Ui.cpp
        src/core/DragSource.cpp
    )
    list(APPEND ZURA_PLATFORM_SOURCES
        src/platform/PalWin32.cpp
        src/platform/WindowWin32.cpp
        src/platform/WindowWin32.h
        src/platform/Window.h
        src/platform/Pal.h
        src/core/FileAssoc.cpp
    )
elseif(APPLE)
    message(FATAL_ERROR
        "macOS 后端尚未实现。已完成：PAL 抽象层 + core 层去 Windows 化。"
        "剩余工作见 docs/跨平台移植方案.md（M2 窗口层 / M3 Painter / M4 视频输出）。")
else()
    # Linux: the PAL implementation and the pure C++ core are already portable,
    # but the shell (Win32 window proc, D3D11/D2D renderer, Segoe icon font) is
    # not ported yet. Doing so is M2..M4 in docs/跨平台移植方案.md.
    list(APPEND ZURA_PLATFORM_SOURCES
        src/platform/PalLinux.cpp
        src/platform/Window.h
    )
    message(FATAL_ERROR
        "Linux 后端尚未实现（当前仅 Windows 可完整构建）。"
        "已完成：PAL 抽象层 + core 层去 Windows 化；剩余 M2 窗口层 / M3 Painter(Skia) / "
        "M4 视频输出(mpv OpenGL) / M5 打包。详见 docs/跨平台移植方案.md。")
endif()

if(WIN32)
    add_executable(ZuraPlayer WIN32
        ${ZURA_CORE_SOURCES} ${ZURA_PLATFORM_SOURCES} ${ZURA_SHELL_SOURCES})
else()
    add_executable(ZuraPlayer
        ${ZURA_CORE_SOURCES} ${ZURA_PLATFORM_SOURCES} ${ZURA_SHELL_SOURCES})
endif()

target_include_directories(ZuraPlayer PRIVATE src)

target_compile_definitions(ZuraPlayer PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    $<$<BOOL:${ZURA_WITH_MPV}>:ZURA_WITH_MPV>
)

if(MSVC)
    target_compile_options(ZuraPlayer PRIVATE /utf-8 /W4 /permissive-)
else()
    target_compile_options(ZuraPlayer PRIVATE -Wall -Wextra)
endif()

if(WIN32)
    # Embedded .ico so Explorer/taskbar pick it up.
    if(MSVC)
        target_sources(ZuraPlayer PRIVATE assets/zuraplayer.rc)
    endif()

    target_link_libraries(ZuraPlayer PRIVATE
        d3d11
        dxgi
        d2d1
        dwrite
        dcomp
        dwmapi
        ole32
        shell32
        advapi32
        shlwapi
        user32
        gdi32
    )
endif()

if(ZURA_WITH_MPV)
    target_include_directories(ZuraPlayer PRIVATE "${CMAKE_SOURCE_DIR}/third_party/mpv/include")

    if(WIN32)
        # libmpv is loaded at runtime with LoadLibrary, so no import library is
        # required. Its Vulkan import needs a loader >= 1.1 on older systems;
        # when scripts/fetch-mpv.ps1 provided one, ship it next to the exe.
        set(ZURA_MPV_RUNTIME "${CMAKE_SOURCE_DIR}/third_party/mpv/bin/libmpv-2.dll")
        set(ZURA_VULKAN_RUNTIME "${CMAKE_SOURCE_DIR}/third_party/mpv/bin/vulkan-1.dll")

        if(EXISTS "${ZURA_MPV_RUNTIME}")
            add_custom_command(TARGET ZuraPlayer POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        "${ZURA_MPV_RUNTIME}"
                        "$<TARGET_FILE_DIR:ZuraPlayer>"
                VERBATIM
            )
        endif()

        if(EXISTS "${ZURA_VULKAN_RUNTIME}")
            add_custom_command(TARGET ZuraPlayer POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        "${ZURA_VULKAN_RUNTIME}"
                        "$<TARGET_FILE_DIR:ZuraPlayer>"
                VERBATIM
            )
        endif()
    else()
        # Unix resolves libmpv at link time through pkg-config (M4).
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(MPV IMPORTED_TARGET mpv)
        if(MPV_FOUND)
            target_link_libraries(ZuraPlayer PRIVATE PkgConfig::MPV)
        endif()
    endif()
endif()

set_property(DIRECTORY "${CMAKE_SOURCE_DIR}" PROPERTY VS_STARTUP_PROJECT ZuraPlayer)

message(STATUS "ZuraPlayer: libmpv backend = ${ZURA_WITH_MPV}")
message(STATUS "ZuraPlayer: PLATFORM sources = ${ZURA_PLATFORM_SOURCES}")