#pragma once

#include <cstdint>
#include <string>

namespace sb {

struct LaunchOptions {
    std::string map_path;         // empty: default runtime map
    std::string view_name;        // empty: player camera
    bool stats = false;           // print one JSON stats line when the run ends
    std::string screenshot_path;  // empty: no screenshot
    int screenshot_frame = 5;     // 1-based rendered frame to capture
    int exit_after = 0;           // 0: run until the window is closed
    bool help = false;
    uint64_t seed = 1;            // gameplay PRNG seed
    bool noaudio = false;         // never open an audio device
    bool headless = false;        // no window, GL or audio; simulation only
    int smoke_test_ticks = 0;     // >0: run the scripted headless smoke test for N ticks
};

// Returns false and fills `error` on any unknown or malformed argument.
bool parse_launch_options(int argc, const char* const* argv, LaunchOptions& out, std::string& error);

// `frame` counts rendered frames from 1.
bool should_capture(const LaunchOptions& options, int frame);
bool should_exit(const LaunchOptions& options, int frame);

const char* launch_usage();

}  // namespace sb
