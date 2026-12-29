#pragma once

#include <string>
#include <vector>

#include "assets/map.h"
#include "core/math.h"
#include "world/collision.h"
#include "world/navigation.h"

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
    bool locked = false;  // A required-item door is locked until the player unlocks it.
    float progress = 0.0f;
    float prev_progress = 0.0f;
};

struct DraftWallState {
    int collider_id = -1;
    Aabb box;
    float progress = 0.0f;       // 0 sunk .. 1 raised
    float prev_progress = 0.0f;
    bool drawn = false;
    bool collides = true;        // record strokes are visual only
    bool set = false;
};

struct World {
    int static_collider_count = 0;
    std::vector<ColliderBox> static_boxes;
    std::vector<DoorState> doors;
    std::vector<DraftWallState> drafts;
    std::vector<NavObstacle> static_obstacles;
    NavGrid nav;
};

struct RayHit {
    bool hit = false;
    float distance = 0.0f;
    Vec3 point{};
    Vec3 normal{};
    int collider_id = -1;
    int door_index = -1;
    int draft_index = -1;
};

bool world_init(const RuntimeMap& map, World& out, std::string& error);
bool world_draft_solid(const DraftWallState& draft);
void world_rebuild_nav(World& world);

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

// Grid A* over the static walkability grid (doors are opened dynamically by
// the enemy instead of blocking the grid).
bool world_find_path(const World& world, Vec3 start, Vec3 goal, std::vector<Vec3>& out_path);

// True when the straight segment from `from` to `to` touches no static box or
// current door box.
bool world_line_clear(const World& world, Vec3 from, Vec3 to);

// Gain multiplier for sound travelling `from` -> `to`. Each crossed static
// collider or closed door multiplies transmission; 1.0 means clear line.
float world_sound_transmission(const World& world, Vec3 from, Vec3 to);

void world_unlock_door(World& world, int door_index);
void world_set_door_target(World& world, int door_index, bool open);

// Advances doors one tick. A closing door that would overlap the player (or
// the optional enemy body) stops and flips back to opening.
void world_tick_doors_with_enemies(World& world, Vec3 player_pos, float player_half_extent,
                                  const Vec3* enemy_positions, std::size_t enemy_count,
                                  float enemy_half_extent, float dt);
void world_tick_doors_with_enemy(World& world, Vec3 player_pos, float player_half_extent, Vec3 enemy_pos,
                                 float enemy_half_extent, bool has_enemy, float dt);

}  // namespace sb
