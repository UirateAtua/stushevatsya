#include "platform/input.h"

#include "raylib.h"

namespace sb {

FreeFlyInput poll_freefly_input() {
    FreeFlyInput input;
    const Vector2 delta = GetMouseDelta();
    input.look_dx = delta.x;
    input.look_dy = delta.y;
    if (IsKeyDown(KEY_W)) input.forward += 1.0f;
    if (IsKeyDown(KEY_S)) input.forward -= 1.0f;
    if (IsKeyDown(KEY_D)) input.right += 1.0f;
    if (IsKeyDown(KEY_A)) input.right -= 1.0f;
    if (IsKeyDown(KEY_SPACE)) input.lift += 1.0f;
    if (IsKeyDown(KEY_LEFT_CONTROL)) input.lift -= 1.0f;
    input.faster = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
    return input;
}

void freefly_capture_mouse(bool capture) {
    if (capture) {
        DisableCursor();
    } else {
        EnableCursor();
    }
}

}  // namespace sb
