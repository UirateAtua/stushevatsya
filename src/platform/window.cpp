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

bool window_open(int width, int height, const char* title, bool fullscreen) {
    SetTraceLogLevel(LOG_WARNING);
    SetTraceLogCallback(stderr_trace_log);
    SetConfigFlags(FLAG_VSYNC_HINT);
    if (fullscreen) SetConfigFlags(FLAG_FULLSCREEN_MODE);
    InitWindow(width, height, title);
    if (!IsWindowReady()) return false;
    SetExitKey(KEY_NULL);  // Esc is reserved for the pause menu, not window close
    // Leave the frame rate to vsync so the fixed 60 Hz accumulator and render
    // interpolation matter on displays faster than 60 Hz.
    return true;
}

bool window_close_requested() {
    return WindowShouldClose();
}

void window_set_title(const char* title) {
    if (IsWindowReady() && title != nullptr) SetWindowTitle(title);
}

void window_close() {void window_close() {
    CloseWindow();
}

void window_set_vsync(bool enabled) {
    if (!IsWindowReady()) return;
    if (enabled) {
        SetWindowState(FLAG_VSYNC_HINT);
    } else {
        ClearWindowState(FLAG_VSYNC_HINT);
    }
}

void window_set_fullscreen(bool fullscreen) {
    if (!IsWindowReady()) return;
    if (IsWindowFullscreen() != fullscreen) ToggleFullscreen();
}

void window_set_frame_limit(int frames_per_second) {
    if (!IsWindowReady()) return;
    SetTargetFPS(frames_per_second);
}

void window_set_windowed_size(int width, int height) {
    if (!IsWindowReady() || IsWindowFullscreen()) return;
    if (GetScreenWidth() == width && GetScreenHeight() == height) return;
    SetWindowSize(width, height);
    const int monitor = GetCurrentMonitor();
    const int x = (GetMonitorWidth(monitor) - width) / 2;
    const int y = (GetMonitorHeight(monitor) - height) / 2;
    if (x >= 0 && y >= 0) SetWindowPosition(x, y);
}

void window_get_size(int& width, int& height) {
    width = IsWindowReady() ? GetScreenWidth() : 0;
    height = IsWindowReady() ? GetScreenHeight() : 0;
}

}  // namespace sb
