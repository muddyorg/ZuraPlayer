cmake_minimum_required(VERSION 3.28)
project(ZuraPlayer LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# Link the C/C++ runtime statically so the Release folder does not need the
# VC++ 2015-2022 redistributable installed on the target machine.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

option(ZURA_WITH_MPV "Build with the libmpv backend (requires third_party/mpv)" OFF)

# Auto-enable the mpv backend once the headers are present.
if(EXISTS "${CMAKE_SOURCE_DIR}/third_party/mpv/include/mpv/client.h")
    set(ZURA_WITH_MPV ON)
endif()

set(ZURA_SOURCES
    src/main.cpp
    src/app/App.cpp
    src/gfx/Renderer.cpp
    src/ui/Ui.cpp
    src/player/NullPlayer.cpp
    src/core/Config.cpp
    src/core/FileAssoc.cpp
    src/core/Thumbnail.cpp
    src/core/MediaProbe.cpp
    src/core/DragSource.cpp
    src/core/Series.cpp
    src/ui/LibraryWindow.cpp
)

if(ZURA_WITH_MPV)
    list(APPEND ZURA_SOURCES src/player/MpvPlayer.cpp)
endif()

if(MSVC)
    # Embeds the .ico into the executable so Explorer/taskbar pick it up.
    list(APPEND ZURA_SOURCES assets/zuraplayer.rc)
endif()

add_executable(ZuraPlayer WIN32 ${ZURA_SOURCES})

target_include_directories(ZuraPlayer PRIVATE src)

target_compile_definitions(ZuraPlayer PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    $<$<BOOL:${ZURA_WITH_MPV}>:ZURA_WITH_MPV>
)

target_compile_options(ZuraPlayer PRIVATE /utf-8 /W4 /permissive-)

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

if(ZURA_WITH_MPV)
    target_include_directories(ZuraPlayer PRIVATE "${CMAKE_SOURCE_DIR}/third_party/mpv/include")

    # libmpv is loaded at runtime with LoadLibrary, so no import library is
    # required. Its Vulkan import needs a loader >= 1.1 on older systems; when
    # scripts/fetch-mpv.ps1 provided one, ship it next to the executable.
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
endif()

set_property(DIRECTORY "${CMAKE_SOURCE_DIR}" PROPERTY VS_STARTUP_PROJECT ZuraPlayer)

message(STATUS "ZuraPlayer: libmpv backend = ${ZURA_WITH_MPV}")
