#include "core/camera.h"

#include <cmath>

namespace sb {
namespace {

constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
constexpr float kMaxPitch = 89.0f;

Vec3 cross(Vec3 a, Vec3 b) {
    return Vec3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

Vec3 normalize(Vec3 v) {
    const float length = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    return length > 1e-6f ? Vec3{v.x / length, v.y / length, v.z / length} : Vec3{0.0f, 0.0f, 0.0f};
}

}  // namespace

Vec3 vec3_add(Vec3 a, Vec3 b) {
    return Vec3{a.x + b.x, a.y + b.y, a.z + b.z};
}

Vec3 vec3_scale(Vec3 v, float s) {
    return Vec3{v.x * s, v.y * s, v.z * s};
}

CameraBasis camera_basis(float yaw_degrees, float pitch_degrees) {
    const float yaw = yaw_degrees * kDegToRad;
    const float pitch = pitch_degrees * kDegToRad;
    const float cos_pitch = std::cos(pitch);
    const Vec3 forward{std::sin(yaw) * cos_pitch, std::sin(pitch), -std::cos(yaw) * cos_pitch};
    const Vec3 right = normalize(cross(forward, Vec3{0.0f, 1.0f, 0.0f}));
    const Vec3 up = normalize(cross(right, forward));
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
