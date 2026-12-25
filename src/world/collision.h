#pragma once

#include "core/math.h"

namespace sb {

struct Aabb {
    float min[3] = {0.0f, 0.0f, 0.0f};
    float max[3] = {0.0f, 0.0f, 0.0f};
};

// Ray/AABB slab test. Direction may be any non-zero vector; distance and
// max_distance are in metres along that direction. If the origin is inside the
// box, the exit surface is returned.
bool ray_aabb(const Aabb& box, Vec3 origin, Vec3 direction, float max_distance, float& distance, Vec3& point,
              Vec3& normal);

// Strict overlap (touching faces do not count).
bool aabb_overlap(const Aabb& a, const Aabb& b);

}  // namespace sb
