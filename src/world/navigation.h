#pragma once

#include <cstdint>
#include <vector>

#include "core/math.h"

namespace sb {

constexpr float kNavCellSize = 0.5f;
constexpr float kNavAgentHalfExtent = 0.22f;

struct NavObstacle {
    float min_x = 0.0f;
    float min_z = 0.0f;
    float max_x = 0.0f;
    float max_z = 0.0f;
};

// Axis-aligned walkability grid built from static colliders. Doors are not
// baked in; the enemy opens them as it reaches a doorway.
struct NavGrid {
    float origin_x = 0.0f;
    float origin_z = 0.0f;
    float cell_size = kNavCellSize;
    int width = 0;
    int height = 0;
    std::vector<uint8_t> walkable;

    bool in_bounds(int cx, int cz) const;
    bool cell_of(Vec3 pos, int& cx, int& cz) const;
    Vec3 cell_center(int cx, int cz) const;
    bool walkable_cell(int cx, int cz) const;
};

void nav_build(NavGrid& nav, const std::vector<NavObstacle>& obstacles, float agent_half_extent);

// Finds an 8-neighbour A* path over walkable cell centres. Start and goal snap
// to the nearest walkable cell. Output is collinearity-simplified and always
// begins near the start cell and ends near the goal cell.
bool nav_find_path(const NavGrid& nav, Vec3 start, Vec3 goal, std::vector<Vec3>& out_path);

}  // namespace sb
