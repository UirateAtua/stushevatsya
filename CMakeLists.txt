cmake_minimum_required(VERSION 3.25)
project(SignalBelow LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

# Windows builds need no redistributable runtime.
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

option(SB_BUILD_GAME "Build the game window (needs X11/OpenGL headers on Linux)" ON)
option(SB_SANITIZE "Instrument our code with AddressSanitizer and UBSan" OFF)
set(SB_GAME_TITLE "SIGNAL BELOW" CACHE STRING "Window title")

# Flags for our code only. third_party is never compiled with these.
add_library(sb_flags INTERFACE)
if(MSVC)
    target_compile_options(sb_flags INTERFACE /W4 /WX /permissive- /utf-8)
else()
    target_compile_options(sb_flags INTERFACE -Wall -Wextra -Wpedantic -Werror)
endif()

if(SB_SANITIZE)
    if(MSVC)
        message(FATAL_ERROR "SB_SANITIZE is only set up for GCC and Clang")
    endif()
    target_compile_options(sb_flags INTERFACE
        -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
    target_link_options(sb_flags INTERFACE -fsanitize=address,undefined)
endif()

# Everything here must build without raylib.
add_library(game_core STATIC
    src/core/launch_options.cpp)
target_include_directories(game_core PUBLIC src)
target_link_libraries(game_core PUBLIC sb_flags)

# Makes the process use UTF-8 for narrow file paths on Windows.
function(sb_use_utf8 target)
    if(MSVC)
        target_sources(${target} PRIVATE "${CMAKE_SOURCE_DIR}/cmake/utf8.manifest")
    endif()
endfunction()

if(SB_BUILD_GAME)
    set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    add_subdirectory(third_party/raylib EXCLUDE_FROM_ALL SYSTEM)

    add_executable(signal_below
        src/main.cpp
        src/platform/window.cpp
        src/render/frame.cpp)
    target_link_libraries(signal_below PRIVATE game_core raylib)
    target_compile_definitions(signal_below PRIVATE SB_GAME_TITLE="${SB_GAME_TITLE}")
    sb_use_utf8(signal_below)
endif()

enable_testing()
add_executable(unit_tests
    tests/test_main.cpp)
target_link_libraries(unit_tests PRIVATE game_core)
sb_use_utf8(unit_tests)
add_test(NAME unit COMMAND unit_tests WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
