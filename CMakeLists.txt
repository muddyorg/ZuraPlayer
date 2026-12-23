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

# IWindow backend. win32 is the native Windows shell; sdl is the portable one
# (Linux, and a compile/run check for the abstraction on Windows).
set(ZURA_WINDOW_BACKEND "win32" CACHE STRING "Window backend: win32 or sdl")
set_property(CACHE ZURA_WINDOW_BACKEND PROPERTY STRINGS win32 sdl)
if(NOT WIN32 AND ZURA_WINDOW_BACKEND STREQUAL "win32")
    set(ZURA_WINDOW_BACKEND "sdl")
endif()
message(STATUS "ZuraPlayer: window backend = ${ZURA_WINDOW_BACKEND}")

# libmpv is the real playback backend; NullPlayer alone cannot play anything
# (it only simulates a timeline). Require it on every platform so a fresh
# checkout fails with an actionable message instead of silently building a UI
# that cannot decode video, and keep the cache value truthful.
set(ZURA_MPV_LOCAL_INCLUDE "${CMAKE_SOURCE_DIR}/third_party/mpv/include")
if(EXISTS "${ZURA_MPV_LOCAL_INCLUDE}/mpv/client.h")
    set(ZURA_WITH_MPV ON CACHE BOOL "Build with the libmpv backend (requires third_party/mpv)" FORCE)
elseif(WIN32)
    set(ZURA_WITH_MPV OFF CACHE BOOL "Build with the libmpv backend (requires third_party/mpv)" FORCE)
    message(FATAL_ERROR
        "未找到 third_party/mpv/include/mpv/client.h。请先运行 "
        "powershell -NoProfile -ExecutionPolicy Bypass -File scripts/fetch-mpv.ps1 "
        "下载 libmpv 头文件和运行时，再重新配置。")
else()
    # Unix: use the system libmpv discovered through pkg-config.
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(MPV QUIET IMPORTED_TARGET mpv)
    endif()
    if(TARGET PkgConfig::MPV)
        set(ZURA_WITH_MPV ON CACHE BOOL "Build with the libmpv backend (requires third_party/mpv)" FORCE)
    else()
        set(ZURA_WITH_MPV OFF CACHE BOOL "Build with the libmpv backend (requires third_party/mpv)" FORCE)
        message(FATAL_ERROR
            "未找到 libmpv（pkg-config mpv 失败）。Ubuntu/Debian 请安装 libmpv-dev，"
            "Fedora 请安装 mpv-libs-devel，再重新配置。")
    endif()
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

# ------------------------------------------------------------- SDL3 lookup --
# Preferred: a local SDK dropped in by scripts/fetch-sdl3.ps1 (Windows), then an
# installed SDL3 package, then pkg-config (typical on Linux).
if(ZURA_WINDOW_BACKEND STREQUAL "sdl")
    if(EXISTS "${CMAKE_SOURCE_DIR}/third_party/sdl3/cmake/SDL3Config.cmake")
        set(SDL3_DIR "${CMAKE_SOURCE_DIR}/third_party/sdl3/cmake" CACHE PATH "" FORCE)
    endif()
    find_package(SDL3 CONFIG QUIET)
    if(NOT SDL3_FOUND)
        find_package(PkgConfig QUIET)
        if(PkgConfig_FOUND)
            pkg_check_modules(SDL3 IMPORTED_TARGET sdl3)
        endif()
    endif()
    if(NOT SDL3_FOUND AND NOT TARGET PkgConfig::SDL3)
        message(FATAL_ERROR
            "SDL3 未找到。Windows 上先运行 scripts/fetch-sdl3.ps1 再配置；"
            "Linux 上安装 libsdl3-dev（或 pkg-config 能找到的 sdl3）。")
    endif()
endif()

if(WIN32)
    list(APPEND ZURA_SHELL_SOURCES
        src/main.cpp
        src/app/App.cpp
        src/gfx/Renderer.h
        src/gfx/RendererWin32.cpp
        src/gfx/RendererWin32.h
        src/gfx/PainterD2D.cpp
        src/gfx/PainterD2D.h
        src/gfx/Painter.h
        src/ui/Ui.cpp
        src/core/DragSource.cpp
    )
    list(APPEND ZURA_PLATFORM_SOURCES
        src/platform/PalWin32.cpp
        src/platform/Window.h
        src/platform/Pal.h
        src/platform/MediaSession.h
        src/platform/MediaSessionStub.cpp
        src/core/FileAssoc.cpp
    )
    if(ZURA_WINDOW_BACKEND STREQUAL "sdl")
        list(APPEND ZURA_PLATFORM_SOURCES
            src/platform/WindowSDL.cpp
            src/platform/WindowSDL.h
        )
    else()
        list(APPEND ZURA_PLATFORM_SOURCES
            src/platform/WindowWin32.cpp
            src/platform/WindowWin32.h
        )
    endif()
elseif(APPLE)
    message(FATAL_ERROR
        "macOS 后端尚未实现。已完成：PAL 抽象层 + core 层去 Windows 化。"
        "剩余工作见 docs/跨平台移植方案.md（M3 Painter / M4 视频输出）。")
else()
    # Linux: PAL + SDL3 window backend + Skia painter + RendererSkia (mpv OpenGL
    # video layer composited with a Skia-raster UI layer) + portable main().
    find_package(unofficial-skia CONFIG REQUIRED)
    list(APPEND ZURA_PLATFORM_SOURCES
        src/platform/PalLinux.cpp
        src/platform/Window.h
        src/platform/WindowSDL.cpp
        src/platform/WindowSDL.h
        src/platform/DragSourceX11.cpp
        src/platform/DragSourceX11.h
        src/platform/DragSourceWayland.cpp
        src/platform/DragSourceWayland.h
        src/platform/DragPayload.h
        src/platform/MediaSession.h
        src/platform/MediaSessionStub.cpp
        src/platform/MediaSessionMpris.cpp
        src/gfx/PainterSkia.cpp
        src/gfx/PainterSkia.h
        src/gfx/GLContext.h
    )
    list(APPEND ZURA_SHELL_SOURCES
        src/main.cpp
        src/app/App.cpp
        src/gfx/Renderer.h
        src/gfx/RendererSkia.cpp
        src/gfx/RendererSkia.h
        src/gfx/Painter.h
        src/ui/Ui.cpp
    )
endif()

if(WIN32)
    add_executable(ZuraPlayer WIN32
        ${ZURA_CORE_SOURCES} ${ZURA_PLATFORM_SOURCES} ${ZURA_SHELL_SOURCES})
else()
    add_executable(ZuraPlayer
        ${ZURA_CORE_SOURCES} ${ZURA_PLATFORM_SOURCES} ${ZURA_SHELL_SOURCES})
    # Linux packages use the conventional lower-case executable name.
    set_target_properties(ZuraPlayer PROPERTIES OUTPUT_NAME "zuraplayer")
endif()

target_include_directories(ZuraPlayer PRIVATE src)

target_compile_definitions(ZuraPlayer PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    $<$<STREQUAL:${ZURA_WINDOW_BACKEND},sdl>:SDL_MAIN_HANDLED>
    $<$<BOOL:${ZURA_WITH_MPV}>:ZURA_WITH_MPV>
)

if(ZURA_WINDOW_BACKEND STREQUAL "sdl")
    if(TARGET SDL3::SDL3)
        target_link_libraries(ZuraPlayer PRIVATE SDL3::SDL3)
    else()
        target_link_libraries(ZuraPlayer PRIVATE PkgConfig::SDL3)
    endif()

    if(WIN32)
        # Ship the DLL next to the exe; it comes from third_party/sdl3.
        set(ZURA_SDL_RUNTIME "${CMAKE_SOURCE_DIR}/third_party/sdl3/lib/x64/SDL3.dll")
        if(EXISTS "${ZURA_SDL_RUNTIME}")
            add_custom_command(TARGET ZuraPlayer POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        "${ZURA_SDL_RUNTIME}"
                        "$<TARGET_FILE_DIR:ZuraPlayer>"
                VERBATIM
            )
        endif()
    endif()
endif()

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
else()
    target_link_libraries(ZuraPlayer PRIVATE unofficial::skia::skia)
    find_package(X11 QUIET)
    if(X11_FOUND)
        target_compile_definitions(ZuraPlayer PRIVATE ZURA_HAVE_X11)
        target_link_libraries(ZuraPlayer PRIVATE X11::X11)
    else()
        message(WARNING "X11 未找到：Linux 拖出（XDND）将不可用")
    endif()

    # Wayland native drag-out (wl_data_device.start_drag + wl_data_source).
    # Optional like X11: without wayland-client the app still builds and runs
    # on X11 (or Wayland without drag-out).
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(WAYLAND_CLIENT QUIET IMPORTED_TARGET wayland-client)
    endif()
    if(TARGET PkgConfig::WAYLAND_CLIENT)
        target_compile_definitions(ZuraPlayer PRIVATE ZURA_HAVE_WAYLAND)
        target_link_libraries(ZuraPlayer PRIVATE PkgConfig::WAYLAND_CLIENT)
    else()
        message(WARNING "wayland-client 未找到：Wayland 原生拖出将不可用")
    endif()
endif()

if(ZURA_WITH_MPV)
    if(EXISTS "${ZURA_MPV_LOCAL_INCLUDE}/mpv/client.h")
        target_include_directories(ZuraPlayer PRIVATE "${ZURA_MPV_LOCAL_INCLUDE}")
    endif()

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
        # Unix resolves libmpv at link time through pkg-config.
        if(NOT TARGET PkgConfig::MPV)
            find_package(PkgConfig REQUIRED)
            pkg_check_modules(MPV REQUIRED IMPORTED_TARGET mpv)
        endif()
        target_link_libraries(ZuraPlayer PRIVATE PkgConfig::MPV)
    endif()
endif()

set_property(DIRECTORY "${CMAKE_SOURCE_DIR}" PROPERTY VS_STARTUP_PROJECT ZuraPlayer)

if(NOT WIN32)
    # Optional: container duration probing in PalLinux uses libavformat when the
    # headers are present (the same ffmpeg libmpv ships with).
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(AVFORMAT IMPORTED_TARGET libavformat)
        if(AVFORMAT_FOUND)
            target_link_libraries(ZuraPlayer PRIVATE PkgConfig::AVFORMAT)
        endif()
    endif()

    # Optional: MPRIS desktop integration + single-instance hand-off over
    # sd-bus (libsystemd). Without the headers the stub keeps the app portable.
    if(PkgConfig_FOUND)
        pkg_check_modules(LIBSYSTEMD QUIET IMPORTED_TARGET libsystemd)
    endif()
    if(TARGET PkgConfig::LIBSYSTEMD)
        target_compile_definitions(ZuraPlayer PRIVATE ZURA_HAVE_MPRIS)
        target_link_libraries(ZuraPlayer PRIVATE PkgConfig::LIBSYSTEMD)
    else()
        message(STATUS "libsystemd 未找到：跳过 MPRIS / 单实例桌面集成")
    endif()

    # Bundled Material Icons font for ui::kIconFontFamily (RendererSkia loads it
    # from <exe dir>/fonts at runtime).
    add_custom_command(TARGET ZuraPlayer POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${CMAKE_SOURCE_DIR}/assets/fonts"
                "$<TARGET_FILE_DIR:ZuraPlayer>/fonts"
        VERBATIM
    )

    # ---------------------------------------------------------------------
    # Linux install layout + CPack (deb / rpm)
    #   /usr/bin/zuraplayer
    #   /usr/share/zuraplayer/fonts/MaterialIcons-Regular.ttf
    #   /usr/share/applications/zuraplayer.desktop
    #   /usr/share/icons/hicolor/256x256/apps/zuraplayer.png
    # Runtime libmpv / libavformat stay system dependencies: CPack DEB uses
    # dpkg-shlibdeps, RPM uses automatic requires (mpv-libs / ffmpeg-libs).
    # ---------------------------------------------------------------------
    include(GNUInstallDirs)
    install(TARGETS ZuraPlayer RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
    install(DIRECTORY "${CMAKE_SOURCE_DIR}/assets/fonts"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/zuraplayer")
    install(FILES "${CMAKE_SOURCE_DIR}/assets/linux/zuraplayer.desktop"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
    install(FILES "${CMAKE_SOURCE_DIR}/assets/zuraplayer.png"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/256x256/apps")
    install(FILES "${CMAKE_SOURCE_DIR}/LICENSE"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/zuraplayer")

    set(CPACK_PACKAGE_NAME "zuraplayer")
    set(CPACK_PACKAGE_VENDOR "ZuraPlayer")
    set(CPACK_PACKAGE_VERSION "0.5.0")
    set(CPACK_PACKAGE_CONTACT "ZuraPlayer")
    set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_SOURCE_DIR}/LICENSE")
    set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Fast local video player")
    set(CPACK_PACKAGE_DESCRIPTION
        "ZuraPlayer is a lightweight local video player with a Skia-rendered UI and libmpv playback.")

    set(CPACK_DEBIAN_PACKAGE_SECTION "video")
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
    set(CPACK_DEBIAN_PACKAGE_DEPENDS "fonts-noto-cjk, xdg-utils")
    set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)

    set(CPACK_RPM_PACKAGE_LICENSE "Proprietary")
    set(CPACK_RPM_PACKAGE_DESCRIPTION "${CPACK_PACKAGE_DESCRIPTION}")
    set(CPACK_RPM_PACKAGE_SECTION "Applications/Multimedia")
    set(CPACK_RPM_PACKAGE_REQUIRES "google-noto-sans-cjk-fonts, xdg-utils")
    set(CPACK_RPM_FILE_NAME RPM-DEFAULT)

    set(CPACK_GENERATOR "DEB;RPM")
    include(CPack)
endif()

message(STATUS "ZuraPlayer: libmpv backend = ${ZURA_WITH_MPV}")
message(STATUS "ZuraPlayer: PLATFORM sources = ${ZURA_PLATFORM_SOURCES}")