#include "platform/input.h"

#include "raylib.h"

namespace sb {

PlayerInput poll_player_input(const Settings& settings) {
    PlayerInput input;
    const Vector2 delta = GetMouseDelta();
    input.look_dx = delta.x;
    input.look_dy = delta.y;
    input.move_forward = IsKeyDown(settings_key_binding(settings, ControlAction::MoveForward)) ? 1.0f : 0.0f;
    input.move_forward -= IsKeyDown(settings_key_binding(settings, ControlAction::MoveBackward)) ? 1.0f : 0.0f;
    input.move_right = IsKeyDown(settings_key_binding(settings, ControlAction::MoveRight)) ? 1.0f : 0.0f;
    input.move_right -= IsKeyDown(settings_key_binding(settings, ControlAction::MoveLeft)) ? 1.0f : 0.0f;
    input.faster = IsKeyDown(settings_key_binding(settings, ControlAction::Sprint));
    input.interact = IsKeyPressed(settings_key_binding(settings, ControlAction::Interact));
    input.flashlight = IsKeyPressed(settings_key_binding(settings, ControlAction::Flashlight)) ||
                       IsMouseButtonPressed(MOUSE_BUTTON_RIGHT);
    input.move_up = IsKeyDown(KEY_SPACE);
    input.move_down = IsKeyDown(settings_key_binding(settings, ControlAction::Crouch));
    input.crouch = input.move_down;
    input.use_battery = IsKeyPressed(settings_key_binding(settings, ControlAction::UseBattery));
    input.throw_item = IsKeyPressed(settings_key_binding(settings, ControlAction::ThrowItem));
    input.plan = IsKeyPressed(settings_key_binding(settings, ControlAction::Plan));
    input.plan_close = IsKeyPressed(KEY_ESCAPE);
    input.plan_step_x =
        (IsKeyPressed(settings_key_binding(settings, ControlAction::MoveRight)) ? 1 : 0) -
        (IsKeyPressed(settings_key_binding(settings, ControlAction::MoveLeft)) ? 1 : 0);
    input.plan_step_north =
        (IsKeyPressed(settings_key_binding(settings, ControlAction::MoveForward)) ? 1 : 0) -
        (IsKeyPressed(settings_key_binding(settings, ControlAction::MoveBackward)) ? 1 : 0);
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

bool inventory_key_pressed(const Settings& settings) {
    return IsKeyPressed(settings_key_binding(settings, ControlAction::Inventory));
}

DebugKeys poll_debug_keys() {
    DebugKeys keys;
    keys.toggle_overlay = IsKeyPressed(KEY_F1);
    keys.toggle_colliders = IsKeyPressed(KEY_F2);
    keys.toggle_noclip = IsKeyPressed(KEY_F3);
    keys.cycle_post = IsKeyPressed(KEY_F4);
    keys.reload_assets = IsKeyPressed(KEY_F5);
    keys.toggle_draft_walls = IsKeyPressed(KEY_F6);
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
    input.key_pressed = GetKeyPressed();
    input.delta_seconds = delta_seconds;
    return input;
}

}  // namespace sb
