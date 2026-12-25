#pragma once

#include <string>

namespace sb {

struct LaunchOptions {
    std::string map_path;         // empty: default runtime map
    std::string view_name;        // empty: free-fly camera
    bool stats = false;           // print one JSON stats line when the run ends
    std::string screenshot_path;  // empty: no screenshot
    int screenshot_frame = 5;     // 1-based rendered frame to capture
    int exit_after = 0;           // 0: run until the window is closed
    bool help = false;
};

// Returns false and fills `error` on any unknown or malformed argument.
bool parse_launch_options(int argc, const char* const* argv, LaunchOptions& out, std::string& error);

// `frame` counts rendered frames from 1.
bool should_capture(const LaunchOptions& options, int frame);
bool should_exit(const LaunchOptions& options, int frame);

const char* launch_usage();

}  // namespace sb
