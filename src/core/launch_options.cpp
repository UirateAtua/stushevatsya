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

bool parse_uint64(const char* text, uint64_t& out) {
    if (text[0] == '\0') return false;
    uint64_t value = 0;
    for (const char* c = text; *c != '\0'; ++c) {
        if (*c < '0' || *c > '9') return false;
        const uint64_t digit = static_cast<uint64_t>(*c - '0');
        if (value > (UINT64_MAX - digit) / 10u) return false;
        value = value * 10u + digit;
    }
    out = value;
    return true;
}

bool ends_with_png(const std::string& path) {
    return path.size() > 4 && path.compare(path.size() - 4, 4, ".png") == 0;
}

bool takes_value(const char* arg) {
    return std::strcmp(arg, "--screenshot") == 0 || std::strcmp(arg, "--screenshot-frame") == 0 ||
           std::strcmp(arg, "--exit-after") == 0 || std::strcmp(arg, "--map") == 0 ||
           std::strcmp(arg, "--view") == 0 || std::strcmp(arg, "--seed") == 0 ||
           std::strcmp(arg, "--smoke-test") == 0;
}

}  // namespace

bool parse_launch_options(int argc, const char* const* argv, LaunchOptions& out, std::string& error) {
    out = LaunchOptions{};
    error.clear();
    if (argc < 0 || (argc > 0 && argv == nullptr)) {
        error = "argument vector is invalid";
        return false;
    }
    bool frame_given = false;

    for (int i = 1; i < argc; ++i) {
        const char* arg = argv[i];
        if (arg == nullptr) {
            error = "argument at index " + std::to_string(i) + " is null";
            return false;
        }
        if (std::strcmp(arg, "--help") == 0) {
            out.help = true;
            continue;
        }
        if (std::strcmp(arg, "--stats") == 0) {
            out.stats = true;
            continue;
        }
        if (std::strcmp(arg, "--noaudio") == 0) {
            out.noaudio = true;
            continue;
        }
        if (std::strcmp(arg, "--headless") == 0) {
            out.headless = true;
            continue;
        }
        if (!takes_value(arg)) {
            error = "unknown argument: ";
            error += arg;
            return false;
        }
        if (i + 1 >= argc) {
            error = "missing value for ";
            error += arg;
            return false;
        }
        const char* value = argv[++i];
        if (value == nullptr) {
            error = "missing value for ";
            error += arg;
            return false;
        }

        if (std::strcmp(arg, "--screenshot") == 0) {
            out.screenshot_path = value;
            if (!ends_with_png(out.screenshot_path)) {
                error = "--screenshot needs a path ending in .png";
                return false;
            }
        } else if (std::strcmp(arg, "--map") == 0) {
            out.map_path = value;
            if (out.map_path.empty()) {
                error = "--map needs a non-empty path";
                return false;
            }
        } else if (std::strcmp(arg, "--view") == 0) {
            out.view_name = value;
            if (out.view_name.empty()) {
                error = "--view needs a non-empty name";
                return false;
            }
        } else if (std::strcmp(arg, "--screenshot-frame") == 0) {
            if (!parse_positive_int(value, out.screenshot_frame)) {
                error = "--screenshot-frame needs a positive whole number";
                return false;
            }
            frame_given = true;
        } else if (std::strcmp(arg, "--exit-after") == 0) {
            if (!parse_positive_int(value, out.exit_after)) {
                error = "--exit-after needs a positive whole number";
                return false;
            }
        } else if (std::strcmp(arg, "--seed") == 0) {
            if (!parse_uint64(value, out.seed)) {
                error = "--seed needs an unsigned whole number";
                return false;
            }
        } else if (std::strcmp(arg, "--smoke-test") == 0) {
            if (!parse_positive_int(value, out.smoke_test_ticks)) {
                error = "--smoke-test needs a positive whole number of ticks";
                return false;
            }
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
    if (out.headless && out.smoke_test_ticks == 0 && out.exit_after == 0) {
        error = "--headless needs --smoke-test or --exit-after";
        return false;
    }
    if ((out.headless || out.smoke_test_ticks > 0) && !out.screenshot_path.empty()) {
        error = "--screenshot is not available in headless mode";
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
           "  --map <path>              runtime map JSON (default assets/maps/relay/map.json)\n"
           "  --view <name>             fixed camera from the map's views\n"
           "  --stats                   print one JSON stats line when the run ends\n"
           "  --screenshot <file.png>   save one frame as a PNG\n"
           "  --screenshot-frame <n>    frame to save (default 5)\n"
           "  --exit-after <n>          quit after n frames (or ticks in headless mode)\n"
           "  --seed <uint>             gameplay PRNG seed (default 1)\n"
           "  --noaudio                 never open an audio device\n"
           "  --headless                no window, GL or audio; simulation only\n"
           "  --smoke-test <ticks>      scripted headless smoke test, exactly N ticks\n"
           "  --help                    show this text\n";
}

}  // namespace sb
