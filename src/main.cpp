#include <cstdio>
#include <string>

#include "core/launch_options.h"
#include "platform/window.h"
#include "render/frame.h"

int main(int argc, char** argv) {
    sb::LaunchOptions options;
    std::string error;
    if (!sb::parse_launch_options(argc, argv, options, error)) {
        std::fprintf(stderr, "error: %s\n%s", error.c_str(), sb::launch_usage());
        return 2;
    }
    if (options.help) {
        std::fputs(sb::launch_usage(), stdout);
        return 0;
    }

    if (!sb::window_open(1280, 720, SB_GAME_TITLE)) {
        std::fputs("error: could not open a window with an OpenGL context\n", stderr);
        return 1;
    }

    int exit_code = 0;
    bool screenshot_taken = false;
    for (int frame = 1; !sb::window_close_requested(); ++frame) {
        const bool capture = sb::should_capture(options, frame);
        const char* path = capture ? options.screenshot_path.c_str() : nullptr;
        if (!sb::render_frame(path)) {
            std::fprintf(stderr, "error: could not write %s\n", path);
            exit_code = 1;
            break;
        }
        screenshot_taken = screenshot_taken || capture;
        if (sb::should_exit(options, frame)) break;
    }

    if (exit_code == 0 && !options.screenshot_path.empty() && !screenshot_taken) {
        std::fputs("error: window closed before the screenshot frame\n", stderr);
        exit_code = 1;
    }

    sb::window_close();
    return exit_code;
}
