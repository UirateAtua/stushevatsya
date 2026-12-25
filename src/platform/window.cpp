#include "platform/window.h"

#include <cstdarg>
#include <cstdio>

#include "raylib.h"

namespace sb {
namespace {

// Keep raylib's diagnostics off stdout so `--stats` prints exactly one JSON line.
void stderr_trace_log(int log_level, const char* text, va_list args) {
    const char* label = "log";
    switch (log_level) {
        case LOG_TRACE: label = "trace"; break;
        case LOG_DEBUG: label = "debug"; break;
        case LOG_INFO: label = "info"; break;
        case LOG_WARNING: label = "warning"; break;
        case LOG_ERROR: label = "error"; break;
        case LOG_FATAL: label = "fatal"; break;
        default: break;
    }
    std::fprintf(stderr, "raylib %s: ", label);
    std::vfprintf(stderr, text, args);
    std::fputc('\n', stderr);
}

}  // namespace

bool window_open(int width, int height, const char* title) {
    SetTraceLogLevel(LOG_WARNING);
    SetTraceLogCallback(stderr_trace_log);
    InitWindow(width, height, title);
    if (!IsWindowReady()) return false;
    SetExitKey(KEY_NULL);  // Esc is reserved for the pause menu, not window close
    SetTargetFPS(60);
    return true;
}

bool window_close_requested() {
    return WindowShouldClose();
}

void window_close() {
    CloseWindow();
}

}  // namespace sb
