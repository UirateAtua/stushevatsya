#pragma once

#include "core/math.h"

namespace sb {

// Basis for a right-handed camera: +Y up, yaw 0 looks down -Z, positive yaw
// turns toward +X, positive pitch looks up.
struct CameraBasis {
    Vec3 forward;
    Vec3 right;
    Vec3 up;
};

CameraBasis camera_basis(float yaw_degrees, float pitch_degrees);

// Camera pose produced by the game (or a fixed map view) and consumed by the renderer.
struct FrameCamera {
    Vec3 pos;
    float yaw_degrees = 0.0f;
    float pitch_degrees = 0.0f;
    bool flashlight = false;
};

// Retained as a small, raylib-free camera-math test utility. Runtime noclip
// movement is owned by game.cpp and does not use this helper.
struct FreeCam {
    Vec3 pos;
    float yaw_degrees = 0.0f;
    float pitch_degrees = 0.0f;
};

// Mouse look is clamped just short of straight up and down.
void freecam_look(FreeCam& cam, float mouse_dx, float mouse_dy, float degrees_per_pixel, bool invert_y);

// Movement in metres per second along the camera basis. `lift` is world up.
void freecam_move(FreeCam& cam, float forward, float right, float lift, float dt, float speed);

}  // namespace sb
