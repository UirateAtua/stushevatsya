#include "platform/input.h"

#include "raylib.h"

namespace sb {

PlayerInput poll_player_input() {
    PlayerInput input;
    const Vector2 delta = GetMouseDelta();
    input.look_dx = delta.x;
    input.look_dy = delta.y;
    if (IsKeyDown(KEY_W)) input.move_forward += 1.0f;
    if (IsKeyDown(KEY_S)) input.move_forward -= 1.0f;
    if (IsKeyDown(KEY_D)) input.move_right += 1.0f;
    if (IsKeyDown(KEY_A)) input.move_right -= 1.0f;
    input.faster = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
    input.interact = IsKeyPressed(KEY_E);
    input.flashlight = IsKeyPressed(KEY_F) || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT);
    return input;
}

void capture_mouse(bool capture) {
    if (capture) {
        DisableCursor();
    } else {
        EnableCursor();
    }
}

DebugKeys poll_debug_keys() {
    DebugKeys keys;
    keys.toggle_colliders = IsKeyPressed(KEY_F2);
    return keys;
}

}  // namespace sb
