#include "platform/window.h"

#include "raylib.h"

namespace sb {

bool window_open(int width, int height, const char* title) {
    InitWindow(width, height, title);
    if (!IsWindowReady()) return false;
    SetExitKey(KEY_NULL);  // Esc will open the pause menu, not quit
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
