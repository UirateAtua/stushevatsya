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
    input.move_up = IsKeyDown(KEY_SPACE);
    input.move_down = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL) || IsKeyDown(KEY_C);
    input.crouch = input.move_down;
    input.use_battery = IsKeyPressed(KEY_R);
    input.throw_item = IsKeyPressed(KEY_G);
    input.retry = IsKeyPressed(KEY_R) || IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER);
    return input;
}

void capture_mouse(bool capture) {
    if (capture) {
        DisableCursor();
    } else {
        EnableCursor();
    }
}

bool inventory_key_pressed() {
    return IsKeyPressed(KEY_TAB) || IsKeyPressed(KEY_I);
}

DebugKeys poll_debug_keys() {
    DebugKeys keys;
    keys.toggle_overlay = IsKeyPressed(KEY_F1);
    keys.toggle_colliders = IsKeyPressed(KEY_F2);
    keys.toggle_noclip = IsKeyPressed(KEY_F3);
    keys.cycle_post = IsKeyPressed(KEY_F4);
    keys.reload_assets = IsKeyPressed(KEY_F5);
    keys.pause = IsKeyPressed(KEY_ESCAPE);
    return keys;
}

MenuInput poll_menu_input(float delta_seconds) {
    MenuInput input;
    input.up = IsKeyPressed(KEY_W) || IsKeyPressed(KEY_UP);
    input.down = IsKeyPressed(KEY_S) || IsKeyPressed(KEY_DOWN);
    input.left = IsKeyPressed(KEY_A) || IsKeyPressed(KEY_LEFT);
    input.right = IsKeyPressed(KEY_D) || IsKeyPressed(KEY_RIGHT);
    input.confirm = IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER) || IsKeyPressed(KEY_SPACE);
    input.back = IsKeyPressed(KEY_ESCAPE) || IsKeyPressed(KEY_BACKSPACE);
    input.left_held = IsKeyDown(KEY_A) || IsKeyDown(KEY_LEFT);
    input.right_held = IsKeyDown(KEY_D) || IsKeyDown(KEY_RIGHT);
    input.delta_seconds = delta_seconds;
    return input;
}

}  // namespace sb
