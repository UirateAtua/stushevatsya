#include "core/camera.h"

#include <cmath>

namespace sb {
namespace {

constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
constexpr float kMaxPitch = 89.0f;

}  // namespace

CameraBasis camera_basis(float yaw_degrees, float pitch_degrees) {
    const float yaw = yaw_degrees * kDegToRad;
    const float pitch = pitch_degrees * kDegToRad;
    const float cos_pitch = std::cos(pitch);
    const Vec3 forward{std::sin(yaw) * cos_pitch, std::sin(pitch), -std::cos(yaw) * cos_pitch};
    const Vec3 right = vec3_normalize(vec3_cross(forward, Vec3{0.0f, 1.0f, 0.0f}));
    const Vec3 up = vec3_normalize(vec3_cross(right, forward));
    return CameraBasis{forward, right, up};
}

void freecam_look(FreeCam& cam, float mouse_dx, float mouse_dy, float degrees_per_pixel, bool invert_y) {
    cam.yaw_degrees += mouse_dx * degrees_per_pixel;
    const float pitch_delta = mouse_dy * degrees_per_pixel * (invert_y ? 1.0f : -1.0f);
    cam.pitch_degrees += pitch_delta;
    if (cam.pitch_degrees > kMaxPitch) cam.pitch_degrees = kMaxPitch;
    if (cam.pitch_degrees < -kMaxPitch) cam.pitch_degrees = -kMaxPitch;
    if (cam.yaw_degrees > 360.0f || cam.yaw_degrees < -360.0f) cam.yaw_degrees = std::fmod(cam.yaw_degrees, 360.0f);
}

void freecam_move(FreeCam& cam, float forward, float right, float lift, float dt, float speed) {
    const CameraBasis basis = camera_basis(cam.yaw_degrees, cam.pitch_degrees);
    Vec3 delta{0.0f, 0.0f, 0.0f};
    delta = vec3_add(delta, vec3_scale(basis.forward, forward));
    delta = vec3_add(delta, vec3_scale(basis.right, right));
    delta.y += lift;
    cam.pos = vec3_add(cam.pos, vec3_scale(delta, dt * speed));
}

}  // namespace sb
