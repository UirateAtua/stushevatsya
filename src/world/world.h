#pragma once

#include <string>
#include <vector>

#include "assets/map.h"
#include "core/math.h"
#include "world/collision.h"

namespace sb {

struct ColliderBox {
    Aabb bounds;
    int collider_id = -1;
};

// Per-door runtime state. Progress is 0 at closed_pos and 1 at open_pos.
struct DoorState {
    int collider_id = -1;
    float closed_pos[3] = {0.0f, 0.0f, 0.0f};
    float open_pos[3] = {0.0f, 0.0f, 0.0f};
    Aabb local_box;
    float speed = 0.0f;
    bool open_target = false;
    float progress = 0.0f;
    float prev_progress = 0.0f;
};

struct World {
    int static_collider_count = 0;
    std::vector<ColliderBox> static_boxes;
    std::vector<DoorState> doors;
};

struct RayHit {
    bool hit = false;
    float distance = 0.0f;
    Vec3 point{};
    Vec3 normal{};
    int collider_id = -1;
    int door_index = -1;
};

bool world_init(const RuntimeMap& map, World& out, std::string& error);

// Smallest horizontal (X or Z) thickness of any static or door collider.
float world_min_collider_thickness(const World& world);

Vec3 world_door_position(const DoorState& door, float progress);
Aabb world_door_box(const DoorState& door, float progress);
// Writes one interpolated position per door (same order as map.doors).
void world_door_render_positions(const World& world, float alpha, Vec3* out_positions);

bool world_player_overlaps(const World& world, Vec3 pos, float half_extent);
bool world_player_overlaps_with_margin(const World& world, Vec3 pos, float half_extent, float margin);

// Resolves X, then Z, against all static and current door boxes using 2D XZ collision.
void world_move_player(const World& world, Vec3& pos, float half_extent, float skin_width, Vec3 delta);

void world_raycast(const World& world, Vec3 origin, Vec3 direction, float max_distance, RayHit& out_hit);

void world_set_door_target(World& world, int door_index, bool open);

// Advances doors one tick. A closing door that would overlap the player stops
// and flips back to opening.
void world_tick_doors(World& world, Vec3 player_pos, float half_extent, float dt);

}  // namespace sb
