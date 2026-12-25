#include "core/launch_options.h"

#include <climits>
#include <cstring>

namespace sb {
namespace {

bool parse_positive_int(const char* text, int& out) {
    if (text[0] == '\0') return false;
    long long value = 0;
    for (const char* c = text; *c != '\0'; ++c) {
        if (*c < '0' || *c > '9') return false;
        value = value * 10 + (*c - '0');
        if (value > INT_MAX) return false;
    }
    if (value == 0) return false;
    out = static_cast<int>(value);
    return true;
}

bool ends_with_png(const std::string& path) {
    return path.size() > 4 && path.compare(path.size() - 4, 4, ".png") == 0;
}

}  // namespace

bool parse_launch_options(int argc, const char* const* argv, LaunchOptions& out, std::string& error) {
    out = LaunchOptions{};
    error.clear();
    bool frame_given = false;

    for (int i = 1; i < argc; ++i) {
        const char* arg = argv[i];
        if (std::strcmp(arg, "--help") == 0) {
            out.help = true;
            continue;
        }

        const bool is_screenshot = std::strcmp(arg, "--screenshot") == 0;
        const bool is_frame = std::strcmp(arg, "--screenshot-frame") == 0;
        const bool is_exit = std::strcmp(arg, "--exit-after") == 0;
        if (!is_screenshot && !is_frame && !is_exit) {
            error = std::string("unknown argument: ") + arg;
            return false;
        }
        if (i + 1 >= argc) {
            error = std::string("missing value for ") + arg;
            return false;
        }
        const char* value = argv[++i];

        if (is_screenshot) {
            out.screenshot_path = value;
            if (!ends_with_png(out.screenshot_path)) {
                error = "--screenshot needs a path ending in .png";
                return false;
            }
        } else {
            int& target = is_frame ? out.screenshot_frame : out.exit_after;
            if (!parse_positive_int(value, target)) {
                error = std::string(arg) + " needs a positive whole number";
                return false;
            }
            frame_given = frame_given || is_frame;
        }
    }

    if (frame_given && out.screenshot_path.empty()) {
        error = "--screenshot-frame needs --screenshot";
        return false;
    }
    if (!out.screenshot_path.empty() && out.exit_after != 0 && out.exit_after < out.screenshot_frame) {
        error = "--exit-after would exit before the screenshot frame";
        return false;
    }
    return true;
}

bool should_capture(const LaunchOptions& options, int frame) {
    return !options.screenshot_path.empty() && frame == options.screenshot_frame;
}

bool should_exit(const LaunchOptions& options, int frame) {
    return options.exit_after != 0 && frame >= options.exit_after;
}

const char* launch_usage() {
    return "usage: signal_below [options]\n"
           "  --screenshot <file.png>   save one frame as a PNG\n"
           "  --screenshot-frame <n>    frame to save (default 5)\n"
           "  --exit-after <n>          quit after n frames\n"
           "  --help                    show this text\n";
}

}  // namespace sb
