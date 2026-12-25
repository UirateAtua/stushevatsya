#pragma once

namespace sb {

// Raw input sampled once per rendered frame. Gate 1 only drives the free-fly
// debug camera; the PlayerInput seam replaces this in Gate 2.
struct FreeFlyInput {
    float look_dx = 0.0f;
    float look_dy = 0.0f;
    float forward = 0.0f;
    float right = 0.0f;
    float lift = 0.0f;
    bool faster = false;
};

FreeFlyInput poll_freefly_input();
void freefly_capture_mouse(bool capture);

}  // namespace sb
