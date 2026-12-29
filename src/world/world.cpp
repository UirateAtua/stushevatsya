#include "world/world.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace sb {
namespace {

bool overlaps_xz(Vec3 pos, float half, const float box_min[3], const float box_max[3], float margin) {
    const float ext = half + margin;
    return pos.x + ext > box_min[0] && pos.x - ext < box_max[0] && pos.z + ext > box_min[2] &&
           pos.z - ext < box_max[2];
}

bool overlaps_xz_box(Vec3 pos, float half, const Aabb& box, float margin) {
    return overlaps_xz(pos, half, box.min, box.max, margin);
}

void resolve_axis(const World& world, Vec3& pos, float half, float skin, float delta, bool x_axis) {
    if (delta == 0.0f) return;
    float& coord = x_axis ? pos.x : pos.z;
    const float other = x_axis ? pos.z : pos.x;
    float candidate = coord + delta;

    auto resolve_one = [&](const float box_min[3], const float box_max[3]) {
        const float b_x0 = box_min[0];
        const float b_x1 = box_max[0];
        const float b_z0 = box_min[2];
        const float b_z1 = box_max[2];
        if (x_axis) {
            if (!(other - half < b_z1 && other + half > b_z0)) return;
            if (delta > 0.0f) {
                if (coord + half <= b_x0 + 1e-5f && candidate + half + skin > b_x0) {
                    candidate = std::min(candidate, b_x0 - half - skin);
                }
            } else {
                if (coord - half >= b_x1 - 1e-5f && candidate - half - skin < b_x1) {
                    candidate = std::max(candidate, b_x1 + half + skin);
                }
            }
        } else {
            if (!(other - half < b_x1 && other + half > b_x0)) return;
            if (delta > 0.0f) {
                if (coord + half <= b_z0 + 1e-5f && candidate + half + skin > b_z0) {
                    candidate = std::min(candidate, b_z0 - half - skin);
                }
            } else {
                if (coord - half >= b_z1 - 1e-5f && candidate - half - skin < b_z1) {
                    candidate = std::max(candidate, b_z1 + half + skin);
                }
            }
        }
    };

    for (const ColliderBox& box : world.static_boxes) {
        resolve_one(box.bounds.min, box.bounds.max);
    }
    for (const DoorState& door : world.doors) {
        const Aabb box = world_door_box(door, door.progress);
        resolve_one(box.min, box.max);
    }
    for (const DraftWallState& draft : world.drafts) {
        if (world_draft_solid(draft)) resolve_one(draft.box.min, draft.box.max);
    }
    coord = candidate;
}

}  // namespace

bool world_init(const RuntimeMap& map, World& out, std::string& error) {
    out = World{};
    error.clear();
    out.static_boxes.reserve(map.colliders.size());
    out.doors.reserve(map.doors.size());
    for (const MapCollider& collider : map.colliders) {
        ColliderBox box;
        for (int axis = 0; axis < 3; ++axis) {
            box.bounds.min[axis] = collider.min[axis];
            box.bounds.max[axis] = collider.max[axis];
            if (!std::isfinite(box.bounds.min[axis]) || !std::isfinite(box.bounds.max[axis]) ||
                box.bounds.min[axis] > box.bounds.max[axis]) {
                error = "collider " + collider.id + " has invalid bounds";
                return false;
            }
        }
        box.collider_id = static_cast<int>(out.static_boxes.size());
        out.static_boxes.push_back(box);
    }
    out.static_collider_count = static_cast<int>(out.static_boxes.size());
    out.static_obstacles.reserve(out.static_boxes.size());
    for (const ColliderBox& box : out.static_boxes) {
        NavObstacle obstacle;
        obstacle.min_x = box.bounds.min[0];
        obstacle.min_z = box.bounds.min[2];
        obstacle.max_x = box.bounds.max[0];
        obstacle.max_z = box.bounds.max[2];
        out.static_obstacles.push_back(obstacle);
    }

    for (std::size_t i = 0; i < map.doors.size(); ++i) {
        const MapDoor& source = map.doors[i];
        DoorState door;
        door.collider_id = out.static_collider_count + static_cast<int>(i);
        for (int axis = 0; axis < 3; ++axis) {
            door.closed_pos[axis] = source.closed_pos[axis];
            door.open_pos[axis] = source.open_pos[axis];
            door.local_box.min[axis] = source.box_min[axis];
            door.local_box.max[axis] = source.box_max[axis];
            if (!std::isfinite(door.closed_pos[axis]) || !std::isfinite(door.open_pos[axis]) ||
                !std::isfinite(door.local_box.min[axis]) || !std::isfinite(door.local_box.max[axis]) ||
                door.local_box.min[axis] > door.local_box.max[axis]) {
                error = "door " + source.id + " has invalid box or position";
                return false;
            }
        }
        door.speed = source.speed;
        door.open_target = false;
        door.locked = !source.required_item.empty() || !source.required_flag.empty();
        door.progress = 0.0f;
        door.prev_progress = 0.0f;
        out.doors.push_back(door);
    }

    out.drafts.reserve(map.draft_walls.size());
    for (std::size_t i = 0; i < map.draft_walls.size(); ++i) {
        const MapDraftWall& source = map.draft_walls[i];
        DraftWallState draft;
        draft.collider_id = out.static_collider_count + static_cast<int>(out.doors.size()) +
                            static_cast<int>(i);
        for (int axis = 0; axis < 3; ++axis) {
            draft.box.min[axis] = source.box_min[axis];
            draft.box.max[axis] = source.box_max[axis];
        }
        draft.drawn = source.drawn;
        draft.set = source.set;
        draft.collides = source.kind != "record";
        draft.progress = draft.drawn ? 1.0f : 0.0f;
        draft.prev_progress = draft.progress;
        out.drafts.push_back(draft);
    }
    world_rebuild_nav(out);
    return true;
}

bool world_draft_solid(const DraftWallState& draft) {
    return draft.collides && (draft.drawn || draft.progress > 0.0f);
}

void world_rebuild_nav(World& world) {
    std::vector<NavObstacle> obstacles = world.static_obstacles;
    obstacles.reserve(obstacles.size() + world.doors.size() + world.drafts.size());
    for (const DoorState& door : world.doors) {
        if (!door.locked) continue;
        const Aabb box = world_door_box(door, door.progress);
        obstacles.push_back(NavObstacle{box.min[0], box.min[2], box.max[0], box.max[2]});
    }
    for (const DraftWallState& draft : world.drafts) {
        if (!world_draft_solid(draft)) continue;
        obstacles.push_back(NavObstacle{draft.box.min[0], draft.box.min[2],
                                        draft.box.max[0], draft.box.max[2]});
    }
    nav_build(world.nav, obstacles, kNavAgentHalfExtent);
}

float world_min_collider_thickness(const World& world) {
    float thinnest = std::numeric_limits<float>::infinity();
    auto consider = [&](const Aabb& box) {
        const float dx = box.max[0] - box.min[0];
        const float dz = box.max[2] - box.min[2];
        if (dx > 0.0f) thinnest = std::min(thinnest, dx);
        if (dz > 0.0f) thinnest = std::min(thinnest, dz);
    };
    for (const ColliderBox& box : world.static_boxes) consider(box.bounds);
    for (const DoorState& door : world.doors) consider(door.local_box);
    for (const DraftWallState& draft : world.drafts) {
        if (draft.collides) consider(draft.box);
    }
    return std::isfinite(thinnest) ? thinnest : 0.0f;
}

Vec3 world_door_position(const DoorState& door, float progress) {
    return Vec3{door.closed_pos[0] + (door.open_pos[0] - door.closed_pos[0]) * progress,
                door.closed_pos[1] + (door.open_pos[1] - door.closed_pos[1]) * progress,
                door.closed_pos[2] + (door.open_pos[2] - door.closed_pos[2]) * progress};
}

Aabb world_door_box(const DoorState& door, float progress) {
    const Vec3 pos = world_door_position(door, progress);
    Aabb box;
    const float offset[3] = {pos.x, pos.y, pos.z};
    for (int axis = 0; axis < 3; ++axis) {
        box.min[axis] = door.local_box.min[axis] + offset[axis];
        box.max[axis] = door.local_box.max[axis] + offset[axis];
    }
    return box;
}

void world_door_render_positions(const World& world, float alpha, Vec3* out_positions) {
    if (out_positions == nullptr) return;
    const float a = std::min(1.0f, std::max(0.0f, alpha));
    for (std::size_t i = 0; i < world.doors.size(); ++i) {
        const DoorState& door = world.doors[i];
        const float progress = door.prev_progress + (door.progress - door.prev_progress) * a;
        out_positions[i] = world_door_position(door, progress);
    }
}

bool world_player_overlaps_with_margin(const World& world, Vec3 pos, float half_extent, float margin) {
    for (const ColliderBox& box : world.static_boxes) {
        if (overlaps_xz_box(pos, half_extent, box.bounds, margin)) return true;
    }
    for (const DoorState& door : world.doors) {
        if (overlaps_xz_box(pos, half_extent, world_door_box(door, door.progress), margin)) return true;
    }
    for (const DraftWallState& draft : world.drafts) {
        if (world_draft_solid(draft) && overlaps_xz_box(pos, half_extent, draft.box, margin)) return true;
    }
    return false;
}

bool world_player_overlaps(const World& world, Vec3 pos, float half_extent) {
    return world_player_overlaps_with_margin(world, pos, half_extent, 0.0f);
}

void world_move_player(const World& world, Vec3& pos, float half_extent, float skin_width, Vec3 delta) {
    resolve_axis(world, pos, half_extent, skin_width, delta.x, true);
    resolve_axis(world, pos, half_extent, skin_width, delta.z, false);
}

void world_raycast(const World& world, Vec3 origin, Vec3 direction, float max_distance, RayHit& out_hit) {
    out_hit = RayHit{};
    const float dir_len = vec3_length(direction);
    if (dir_len < 1e-8f || max_distance < 0.0f) return;
    const Vec3 dir{direction.x / dir_len, direction.y / dir_len, direction.z / dir_len};
    constexpr float kTie = 1e-4f;
    float best_t = 0.0f;
    bool found = false;
    bool best_is_door = false;

    auto consider = [&](const Aabb& box, int collider_id, int door_index, int draft_index) {
        float t = 0.0f;
        Vec3 point{};
        Vec3 normal{};
        if (!ray_aabb(box, origin, dir, max_distance, t, point, normal)) return;
        const bool is_door = door_index >= 0;
        const bool closer = !found || t < best_t - kTie;
        const bool tie_prefers_door = found && is_door && !best_is_door && std::fabs(t - best_t) <= kTie;
        if (!closer && !tie_prefers_door) return;
        found = true;
        best_t = t;
        best_is_door = is_door;
        out_hit.hit = true;
        out_hit.distance = t;
        out_hit.point = point;
        out_hit.normal = normal;
        out_hit.collider_id = collider_id;
        out_hit.door_index = door_index;
        out_hit.draft_index = draft_index;
    };

    for (const ColliderBox& box : world.static_boxes) {
        consider(box.bounds, box.collider_id, -1, -1);
    }
    for (std::size_t i = 0; i < world.doors.size(); ++i) {
        const DoorState& door = world.doors[i];
        consider(world_door_box(door, door.progress), door.collider_id, static_cast<int>(i), -1);
    }
    for (std::size_t i = 0; i < world.drafts.size(); ++i) {
        const DraftWallState& draft = world.drafts[i];
        if (world_draft_solid(draft)) consider(draft.box, draft.collider_id, -1, static_cast<int>(i));
    }
}

void world_unlock_door(World& world, int door_index) {
    if (door_index < 0 || static_cast<std::size_t>(door_index) >= world.doors.size()) return;
    DoorState& door = world.doors[static_cast<std::size_t>(door_index)];
    if (door.locked) {
        door.locked = false;
        world_rebuild_nav(world);
    }
}

void world_set_door_target(World& world, int door_index, bool open) {
    if (door_index < 0 || static_cast<std::size_t>(door_index) >= world.doors.size()) return;
    DoorState& door = world.doors[static_cast<std::size_t>(door_index)];
    if (open && door.locked) return;
    door.open_target = open;
}

bool world_find_path(const World& world, Vec3 start, Vec3 goal, std::vector<Vec3>& out_path) {
    return nav_find_path(world.nav, start, goal, out_path);
}

namespace {

// True when the open segment (from, to) passes through the interior of box.
bool segment_crosses_box(const Aabb& box, Vec3 from, Vec3 to) {
    const float a[3] = {from.x, from.y, from.z};
    const float b[3] = {to.x, to.y, to.z};
    float tmin = 0.0f;
    float tmax = 1.0f;
    for (int axis = 0; axis < 3; ++axis) {
        const float d = b[axis] - a[axis];
        if (std::fabs(d) < 1e-9f) {
            if (a[axis] < box.min[axis] || a[axis] > box.max[axis]) return false;
            continue;
        }
        const float inv = 1.0f / d;
        float t1 = (box.min[axis] - a[axis]) * inv;
        float t2 = (box.max[axis] - a[axis]) * inv;
        if (t1 > t2) std::swap(t1, t2);
        tmin = std::max(tmin, t1);
        tmax = std::min(tmax, t2);
        if (tmin > tmax) return false;
    }
    constexpr float kEdge = 1e-4f;
    return tmax - tmin > kEdge && tmax > kEdge && tmin < 1.0f - kEdge;
}

}  // namespace

bool world_line_clear(const World& world, Vec3 from, Vec3 to) {
    for (const ColliderBox& box : world.static_boxes) {
        if (segment_crosses_box(box.bounds, from, to)) return false;
    }
    for (const DoorState& door : world.doors) {
        if (segment_crosses_box(world_door_box(door, door.progress), from, to)) return false;
    }
    for (const DraftWallState& draft : world.drafts) {
        if (world_draft_solid(draft) && segment_crosses_box(draft.box, from, to)) return false;
    }
    return true;
}

float world_sound_transmission(const World& world, Vec3 from, Vec3 to) {
    int crossed = 0;
    for (const ColliderBox& box : world.static_boxes) {
        if (segment_crosses_box(box.bounds, from, to)) ++crossed;
    }
    for (const DoorState& door : world.doors) {
        if (segment_crosses_box(world_door_box(door, door.progress), from, to)) ++crossed;
    }
    for (const DraftWallState& draft : world.drafts) {
        if (world_draft_solid(draft) && segment_crosses_box(draft.box, from, to)) ++crossed;
    }
    if (crossed <= 0) return 1.0f;
    float transmission = 1.0f;
    for (int i = 0; i < crossed; ++i) transmission *= 0.45f;
    return std::max(0.10f, transmission);
}


void world_tick_doors_with_enemies(World& world, Vec3 player_pos, float player_half_extent,
                                  const Vec3* enemy_positions, std::size_t enemy_count,
                                  float enemy_half_extent, float dt) {
    for (DoorState& door : world.doors) {
        door.prev_progress = door.progress;
        const float dx = door.open_pos[0] - door.closed_pos[0];
        const float dy = door.open_pos[1] - door.closed_pos[1];
        const float dz = door.open_pos[2] - door.closed_pos[2];
        const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (distance < 1e-6f || dt <= 0.0f) continue;
        const float step = (door.speed / distance) * dt;
        if (door.open_target) {
            if (door.progress < 1.0f) {
                door.progress = std::min(1.0f, door.progress + step);
            }
        } else if (door.progress > 0.0f) {
            const float candidate = std::max(0.0f, door.progress - step);
            const Aabb box = world_door_box(door, candidate);
            const bool hits_player = overlaps_xz_box(player_pos, player_half_extent, box, 0.0f);
            bool hits_enemy = false;
            for (std::size_t i = 0; enemy_positions != nullptr && i < enemy_count; ++i) {
                if (overlaps_xz_box(enemy_positions[i], enemy_half_extent, box, 0.0f)) {
                    hits_enemy = true;
                    break;
                }
            }
            if (hits_player || hits_enemy) {
                // Stop closing and reopen instead of crushing a body.
                door.open_target = true;
            } else {
                door.progress = candidate;
            }
        }
    }
}

void world_tick_doors_with_enemy(World& world, Vec3 player_pos, float player_half_extent, Vec3 enemy_pos,
                                 float enemy_half_extent, bool has_enemy, float dt) {
    world_tick_doors_with_enemies(world, player_pos, player_half_extent,
                                  has_enemy ? &enemy_pos : nullptr, has_enemy ? 1u : 0u,
                                  enemy_half_extent, dt);
}

}  // namespace sb
