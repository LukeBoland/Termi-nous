cmake_minimum_required(VERSION 3.20)
project(Termi-nous VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(TERMINOUS_TESTS_ONLY "Build only portable core unit tests" OFF)

# Portable core library (VT emulator, JSONC parser, Config, Workspace layout).
add_library(terminous_core STATIC
    src/Json.cpp
    src/Terminal.cpp
    src/Config.cpp
    src/Session.cpp
    src/Elevated.cpp
    src/Telnet.cpp
    src/Tunnels.cpp
    src/Sftp.cpp
    src/SftpDrag.cpp
    src/Tftp.cpp
    src/Workspace.cpp
)
target_include_directories(terminous_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)

if(MSVC)
    target_compile_options(terminous_core PRIVATE /W4 /utf-8 /permissive-)
    target_compile_definitions(terminous_core PUBLIC UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00)
else()
    target_compile_options(terminous_core PRIVATE -Wall -Wextra)
endif()

# Native Win32 + Direct2D/DirectWrite GUI executable (Windows only).
if(WIN32 AND NOT TERMINOUS_TESTS_ONLY)
    add_executable(Termi-nous WIN32
        src/main.cpp
        src/AppWindow.cpp
        src/FileSidebar.cpp
        src/TftpWindow.cpp
        src/KeyHook.cpp
        src/SerialPorts.cpp
        src/SettingsDialog.cpp
        src/TabBar.cpp
        src/Renderer.cpp
    )
    target_link_libraries(Termi-nous PRIVATE
        terminous_core
        d2d1
        dwrite
        dwmapi
        uxtheme
        shlwapi
        shell32
        comctl32
        comdlg32
        ole32
        advapi32
        user32
        gdi32
    )
    if(MSVC)
        target_compile_options(Termi-nous PRIVATE /W4 /utf-8 /permissive-)
    endif()
endif()

# Unit test suite.
enable_testing()
add_executable(core_tests tests/core_tests.cpp)
target_link_libraries(core_tests PRIVATE terminous_core)
if(MSVC)
    target_compile_options(core_tests PRIVATE /W4 /utf-8 /permissive-)
endif()
add_test(NAME core_tests COMMAND core_tests)
