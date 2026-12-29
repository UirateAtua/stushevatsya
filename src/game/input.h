#pragma once

namespace sb {

// Platform-independent input seam. The platform layer (or a scripted test)
// fills this; the game only reads this struct.
struct PlayerInput {
    float move_forward = 0.0f;  // -1 back .. +1 forward, relative to yaw
    float move_right = 0.0f;    // -1 left .. +1 right, relative to yaw
    float look_dx = 0.0f;       // mouse delta in pixels, applied every rendered frame
    float look_dy = 0.0f;
    bool faster = false;        // Shift
    bool interact = false;      // E press event, latched until a tick consumes it
    bool flashlight = false;    // F or right mouse press event, latched until a tick consumes it
    bool move_up = false;       // Space, used only in noclip
    bool move_down = false;     // Ctrl/C, used only in noclip
    bool retry = false;         // R/Enter press event on the fail screen
    bool crouch = false;        // Ctrl/C held (or toggled, per settings)
    bool use_battery = false;   // R press event
    bool throw_item = false;    // G press event
    bool plan = false;          // bound plan key press event
    bool plan_close = false;    // Escape while the plan is open
    int plan_step_x = 0;        // one-cell cursor step, -1 west .. +1 east
    int plan_step_north = 0;    // one-cell cursor step, -1 south .. +1 north
};

// Button edge presses are held until a simulation tick consumes them, so frames
// with no tick (144 Hz output) never drop a press.
struct ButtonLatch {
    bool interact = false;
    bool flashlight = false;
    bool retry = false;
    bool use_battery = false;
    bool throw_item = false;
    bool plan = false;
    bool plan_close = false;
    int plan_step_x = 0;
    int plan_step_north = 0;
};

void latch_buttons(ButtonLatch& latch, const PlayerInput& frame_input);
void consume_buttons(ButtonLatch& latch, PlayerInput& tick_input);

}  // namespace sb
