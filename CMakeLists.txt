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

# Vendored cJSON, behind our own loader in src/assets/json.*.
add_library(cjson STATIC third_party/cjson/cJSON.c)
target_include_directories(cjson PUBLIC third_party/cjson)

# Everything here must build without raylib.
add_library(game_core STATIC
    src/core/launch_options.cpp
    src/core/math.cpp
    src/core/camera.cpp
    src/core/fixed_step.cpp
    src/core/rng.cpp
    src/assets/json.cpp
    src/assets/cmesh.cpp
    src/assets/map.cpp
    src/world/collision.cpp
    src/world/navigation.cpp
    src/world/world.cpp
    src/game/input.cpp
    src/game/plan.cpp
    src/game/game.cpp
    src/game/enemy.cpp
    src/game/smoke.cpp
    src/game/settings.cpp
    src/game/save_game.cpp
    src/game/sound.cpp
    src/ui/menu.cpp
    src/platform/atomic_file.cpp
    src/platform/user_data.cpp)
target_include_directories(game_core PUBLIC src)
target_link_libraries(game_core PUBLIC sb_flags PRIVATE cjson)

# `cmake --build ... --target cook` regenerates textures and cooked maps.
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    execute_process(
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/gen_asset_library.py"
                --spec "${CMAKE_SOURCE_DIR}/level_assets/blender/asset_library.spec.json"
                --output "${CMAKE_SOURCE_DIR}/level_assets/blender/asset_library.sbmesh.json"
        RESULT_VARIABLE SB_ASSET_LIBRARY_RESULT)
    if(NOT SB_ASSET_LIBRARY_RESULT EQUAL 0)
        message(FATAL_ERROR "Could not generate procedural SBMESH asset library")
    endif()
    file(GLOB SB_LEVEL_SOURCES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/levels_src/*.json")
    set(SB_COOK_COMMANDS
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/gen_asset_library.py"
                --spec "${CMAKE_SOURCE_DIR}/level_assets/blender/asset_library.spec.json"
                --output "${CMAKE_SOURCE_DIR}/level_assets/blender/asset_library.sbmesh.json"
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/check_blender_assets.py"
                --project-root "${CMAKE_SOURCE_DIR}"
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/gen_textures.py"
                --out "${CMAKE_SOURCE_DIR}/assets/textures"
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/gen_audio.py"
                --out "${CMAKE_SOURCE_DIR}/assets/audio")
    foreach(level IN LISTS SB_LEVEL_SOURCES)
        list(APPEND SB_COOK_COMMANDS
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/cook_level.py"
                    --level "${level}" --out "${CMAKE_SOURCE_DIR}/assets")
    endforeach()
    add_custom_target(cook ${SB_COOK_COMMANDS}
        COMMENT "Cooking textures, audio and levels into assets/"
        VERBATIM)
else()
    message(STATUS "Python 3 not found: the 'cook' target is not available")
endif()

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
        src/platform/input.cpp
        src/platform/paths.cpp
        src/assets/gpu_scene.cpp
        src/audio/audio.cpp
        src/render/world_renderer.cpp
        src/ui/draw.cpp)
    target_link_libraries(signal_below PRIVATE game_core raylib)
    sb_use_utf8(signal_below)
endif()

enable_testing()

# The Python checkers test their own ability to fail, when Python is present.
if(Python3_Interpreter_FOUND)
    add_test(NAME check_assets_self_test
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/check_assets.py" --self-test)
    add_test(NAME check_views_self_test
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/check_views.py" --self-test)
    add_test(NAME blender_source_validation
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/check_blender_assets.py"
                --project-root "${CMAKE_SOURCE_DIR}")
    add_test(NAME blender_source_self_test
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/check_blender_assets.py"
                --self-test)
    add_test(NAME asset_library_self_test
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/gen_asset_library.py"
                --spec "${CMAKE_SOURCE_DIR}/level_assets/blender/asset_library.spec.json"
                --self-test)
    add_test(NAME cooker_safety_self_test
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/cook_level.py" --self-test)
    add_test(NAME puzzle_checker_self_test
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/check_puzzles.py" --self-test --project-root "${CMAKE_SOURCE_DIR}")
    if(SB_BUILD_GAME)
        add_test(NAME smoke_test
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/check_smoke.py"
                    --binary "$<TARGET_FILE:signal_below>"
                    --map "${CMAKE_SOURCE_DIR}/assets/maps/relay/map.json"
                    --ticks 900
                    --skip-if-missing)
        add_test(NAME prologue_smoke_test
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/check_smoke.py"
                    --binary "$<TARGET_FILE:signal_below>"
                    --map "${CMAKE_SOURCE_DIR}/assets/maps/prologue/map.json"
                    --ticks 900
                    --skip-if-missing)
        set_tests_properties(smoke_test prologue_smoke_test PROPERTIES SKIP_RETURN_CODE 77)
    endif()
endif()

find_package(Threads REQUIRED)
add_executable(unit_tests
    tests/test_main.cpp)
target_link_libraries(unit_tests PRIVATE game_core Threads::Threads)
sb_use_utf8(unit_tests)
add_test(NAME unit COMMAND unit_tests WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
