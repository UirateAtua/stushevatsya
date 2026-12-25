#pragma once

namespace sb {

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

Vec3 vec3_add(Vec3 a, Vec3 b);
Vec3 vec3_scale(Vec3 v, float s);

// Basis for a right-handed camera: +Y up, yaw 0 looks down -Z, positive yaw
// turns toward +X, positive pitch looks up.
struct CameraBasis {
    Vec3 forward;
    Vec3 right;
    Vec3 up;
};

CameraBasis camera_basis(float yaw_degrees, float pitch_degrees);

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
