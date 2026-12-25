#include "world/collision.h"

#include <cmath>
#include <limits>

namespace sb {

bool ray_aabb(const Aabb& box, Vec3 origin, Vec3 direction, float max_distance, float& distance, Vec3& point,
              Vec3& normal) {
    if (max_distance < 0.0f) return false;
    const float dir_len = vec3_length(direction);
    if (dir_len < 1e-8f) return false;
    const Vec3 d{direction.x / dir_len, direction.y / dir_len, direction.z / dir_len};
    const float o[3] = {origin.x, origin.y, origin.z};
    const float dv[3] = {d.x, d.y, d.z};

    float tmin = -std::numeric_limits<float>::infinity();
    float tmax = std::numeric_limits<float>::infinity();
    int entry_axis = -1;
    float entry_sign = 0.0f;
    int exit_axis = -1;
    float exit_sign = 0.0f;

    for (int axis = 0; axis < 3; ++axis) {
        const float lo = box.min[axis];
        const float hi = box.max[axis];
        if (std::fabs(dv[axis]) < 1e-8f) {
            if (o[axis] < lo || o[axis] > hi) return false;
            continue;
        }
        const float inv = 1.0f / dv[axis];
        float t1 = (lo - o[axis]) * inv;
        float t2 = (hi - o[axis]) * inv;
        float n1 = -1.0f;
        float n2 = 1.0f;
        if (t1 > t2) {
            const float tmp = t1;
            t1 = t2;
            t2 = tmp;
            const float tmpn = n1;
            n1 = n2;
            n2 = tmpn;
        }
        if (t1 > tmin) {
            tmin = t1;
            entry_axis = axis;
            entry_sign = n1;
        }
        if (t2 < tmax) {
            tmax = t2;
            exit_axis = axis;
            exit_sign = n2;
        }
        if (tmin > tmax) return false;
    }
    if (tmax < 0.0f || tmin > max_distance) return false;

    float t = 0.0f;
    int axis = -1;
    float sign = 0.0f;
    if (tmin >= 0.0f) {
        t = tmin;
        axis = entry_axis;
        sign = entry_sign;
    } else {
        // Origin is inside the box: return the exit surface.
        if (tmax > max_distance) return false;
        t = tmax;
        axis = exit_axis;
        sign = exit_sign;
    }
    if (axis < 0) return false;

    distance = t;
    point = Vec3{origin.x + d.x * t, origin.y + d.y * t, origin.z + d.z * t};
    normal = Vec3{0.0f, 0.0f, 0.0f};
    if (axis == 0) {
        normal.x = sign;
    } else if (axis == 1) {
        normal.y = sign;
    } else {
        normal.z = sign;
    }
    return true;
}

bool aabb_overlap(const Aabb& a, const Aabb& b) {
    for (int axis = 0; axis < 3; ++axis) {
        if (a.max[axis] <= b.min[axis] || a.min[axis] >= b.max[axis]) return false;
    }
    return true;
}

}  // namespace sb
