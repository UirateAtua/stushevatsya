#include "game/plan.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

#include "game/game.h"

namespace sb {
namespace {

bool overlaps_volume(const Aabb& box, Vec3 feet, float half_extent, float height) {
    return feet.x + half_extent > box.min[0] && feet.x - half_extent < box.max[0] &&
           feet.z + half_extent > box.min[2] && feet.z - half_extent < box.max[2] &&
           feet.y < box.max[1] && feet.y + height > box.min[1];
}

bool room_was_visited(const PlanState& plan, const RuntimeMap& map, const MapDraftWall& wall) {
    for (const std::string& id : wall.rooms) {
        const auto room = std::find_if(map.plan_rooms.begin(), map.plan_rooms.end(),
                                       [&](const MapPlanRoom& candidate) { return candidate.id == id; });
        if (room == map.plan_rooms.end()) continue;
        const std::size_t index = static_cast<std::size_t>(room - map.plan_rooms.begin());
        if (index < 32u && (plan.visited_rooms & (uint32_t{1} << index)) != 0u) return true;
    }
    return false;
}

void add_flag(GameState& game, const std::string& flag) {
    if (flag.empty() || game_has_flag(game, flag)) return;
    game.campaign_flags.push_back(flag);
}

void clear_enemy_paths(GameState& game) {
    const auto clear = [](EnemyState& enemy) {
        enemy.path.clear();
        enemy.path_index = 0u;
    };
    if (game.enemy.active) clear(game.enemy);
    for (EnemyState& enemy : game.additional_enemies) {
        if (enemy.active) clear(enemy);
    }
}

std::vector<std::size_t> paired_indices(const RuntimeMap& map, std::size_t index) {
    std::vector<std::size_t> indices{index};
    const std::string& pair_id = map.draft_walls[index].pair;
    if (pair_id.empty()) return indices;
    for (std::size_t i = 0; i < map.draft_walls.size(); ++i) {
        if (i != index && map.draft_walls[i].id == pair_id) {
            indices.push_back(i);
            break;
        }
    }
    return indices;
}

Vec3 pencil_sound_position(const GameState& game, const MapDraftWall& wall) {
    const float center_x = (wall.box_min[0] + wall.box_max[0]) * 0.5f;
    const float center_y = (wall.box_min[1] + wall.box_max[1]) * 0.5f;
    const float center_z = (wall.box_min[2] + wall.box_max[2]) * 0.5f;
    const float thickness_x = wall.box_max[0] - wall.box_min[0];
    const float thickness_z = wall.box_max[2] - wall.box_min[2];
    Vec3 source{center_x, center_y, center_z};
    if (thickness_x <= thickness_z) {
        source.x = game.player.pos.x >= center_x ? wall.box_max[0] + 0.1f : wall.box_min[0] - 0.1f;
    } else {
        source.z = game.player.pos.z >= center_z ? wall.box_max[2] + 0.1f : wall.box_min[2] - 0.1f;
    }
    return source;
}

void emit_pencil_edit(GameState& game, const MapDraftWall& wall, bool drawing) {
    const Vec3 source = pencil_sound_position(game, wall);
    SoundEvent scratch;
    scratch.cue = drawing ? SoundCue::PencilDraw : SoundCue::PencilErase;
    scratch.spatial = true;
    scratch.pos[0] = source.x;
    scratch.pos[1] = source.y;
    scratch.pos[2] = source.z;
    scratch.volume = 0.78f;
    sound_push(game.sounds, scratch);

    SoundEvent grind;
    grind.cue = SoundCue::WallGrind;
    grind.spatial = true;
    grind.pos[0] = source.x;
    grind.pos[1] = source.y;
    grind.pos[2] = source.z;
    grind.volume = 0.58f;
    sound_push(game.sounds, grind);

    NoiseEvent noise;
    noise.kind = NoiseKind::Pencil;
    noise.pos = source;
    noise.radius = 14.0f;
    noise.tick = static_cast<uint32_t>(game.tick_count);
    noise_log_push(game.noise_log, noise);
}

}  // namespace

void plan_initialize(PlanState& plan, const RuntimeMap& map) {
    plan = PlanState{};
    int initially_used = 0;
    std::vector<uint8_t> counted(map.draft_walls.size(), 0u);
    for (std::size_t i = 0; i < map.draft_walls.size(); ++i) {
        const MapDraftWall& wall = map.draft_walls[i];
        if (!wall.drawn || wall.kind != "pencil" || wall.set || counted[i] != 0u) continue;
        ++initially_used;
        counted[i] = 1u;
        if (!wall.pair.empty()) {
            for (std::size_t j = 0; j < map.draft_walls.size(); ++j) {
                if (map.draft_walls[j].id == wall.pair) counted[j] = 1u;
            }
        }
        plan.order.push_back(static_cast<uint8_t>(i));
    }
    plan.lines_in_hand = std::max(0, map.line_stock - initially_used);
}

void plan_mark_player_room(GameState& game) {
    for (std::size_t i = 0; i < game.map.plan_rooms.size() && i < 32u; ++i) {
        const float* rect = game.map.plan_rooms[i].rect;
        if (game.player.pos.x >= rect[0] && game.player.pos.x < rect[2] &&
            game.player.pos.z >= rect[1] && game.player.pos.z < rect[3]) {
            game.plan.visited_rooms |= (uint32_t{1} << i);
        }
    }
}

void plan_move_cursor(GameState& game, int step_x, int step_north) {
    if (game.map.draft_walls.empty()) {
        game.plan.cursor = -1;
        return;
    }
    const bool directional = step_x != 0 || step_north != 0;
    Vec3 origin = game.player.pos;
    if (game.plan.cursor >= 0 &&
        static_cast<std::size_t>(game.plan.cursor) < game.map.draft_walls.size()) {
        const MapDraftWall& current = game.map.draft_walls[static_cast<std::size_t>(game.plan.cursor)];
        origin = Vec3{(current.box_min[0] + current.box_max[0]) * 0.5f,
                      0.0f,
                      (current.box_min[2] + current.box_max[2]) * 0.5f};
    }

    int best_index = -1;
    float best_score = std::numeric_limits<float>::infinity();
    for (std::size_t i = 0; i < game.map.draft_walls.size(); ++i) {
        const MapDraftWall& wall = game.map.draft_walls[i];
        if (!room_was_visited(game.plan, game.map, wall)) continue;
        const float x = (wall.box_min[0] + wall.box_max[0]) * 0.5f;
        const float z = (wall.box_min[2] + wall.box_max[2]) * 0.5f;
        const float dx = x - origin.x;
        const float dz = origin.z - z;  // positive is north on the plan
        if (!directional) {
            const float score = dx * dx + dz * dz;
            if (score < best_score) {
                best_score = score;
                best_index = static_cast<int>(i);
            }
            continue;
        }
        const float forward = static_cast<float>(step_x) * dx +
                              static_cast<float>(step_north) * dz;
        if (forward <= 0.05f) continue;
        const float lateral = std::fabs(static_cast<float>(step_x) * dz -
                                        static_cast<float>(step_north) * dx);
        const float score = forward + 1.75f * lateral;
        if (score < best_score) {
            best_score = score;
            best_index = static_cast<int>(i);
        }
    }
    if (best_index >= 0) game.plan.cursor = best_index;
}

PlanResult plan_toggle_wall(GameState& game, int wall_index, const GameConfig& config) {
    if (!game.plan.open || wall_index < 0 ||
        static_cast<std::size_t>(wall_index) >= game.map.draft_walls.size() ||
        static_cast<std::size_t>(wall_index) >= game.world.drafts.size()) {
        return game.plan.last_result = PlanResult::NotEditable;
    }
    const std::size_t index = static_cast<std::size_t>(wall_index);
    const MapDraftWall& selected = game.map.draft_walls[index];
    if (selected.kind != "pencil" || selected.set ||
        (!selected.requires_flag.empty() && !game_has_flag(game, selected.requires_flag))) {
        return game.plan.last_result = PlanResult::NotEditable;
    }
    if (!room_was_visited(game.plan, game.map, selected)) {
        return game.plan.last_result = PlanResult::NotVisited;
    }

    const std::vector<std::size_t> indices = paired_indices(game.map, index);
    if (indices.empty()) return game.plan.last_result = PlanResult::NotEditable;
    const bool drawing = !game.world.drafts[index].drawn;
    if (drawing && game.plan.lines_in_hand <= 0) {
        return game.plan.last_result = PlanResult::NoLines;
    }
    for (const std::size_t slot : indices) {
        if (slot >= game.world.drafts.size()) return game.plan.last_result = PlanResult::NotEditable;
        const Aabb& box = game.world.drafts[slot].box;
        if (overlaps_volume(box, game.player.pos, config.player.half_extent, config.player.height)) {
            return game.plan.last_result = PlanResult::Occupied;
        }
        if (game.enemy.active &&
            overlaps_volume(box, game.enemy.pos, config.enemy.half_extent, 1.75f)) {
            return game.plan.last_result = PlanResult::Occupied;
        }
        for (const EnemyState& enemy : game.additional_enemies) {
            if (enemy.active &&
                overlaps_volume(box, enemy.pos, config.enemy.half_extent, 1.75f)) {
                return game.plan.last_result = PlanResult::Occupied;
            }
        }
    }

    if (drawing) {
        --game.plan.lines_in_hand;
        bool order_already_contains = false;
        for (const std::size_t slot : indices) {
            MapDraftWall& wall = game.map.draft_walls[slot];
            DraftWallState& state = game.world.drafts[slot];
            order_already_contains = order_already_contains ||
                std::find(game.plan.order.begin(), game.plan.order.end(), static_cast<uint8_t>(slot)) !=
                    game.plan.order.end();
            wall.drawn = true;
            wall.set = false;
            state.drawn = true;
            state.set = false;
            state.prev_progress = state.progress;
            add_flag(game, wall.drawn_flag);
        }
        if (!order_already_contains && selected.kind == "pencil") {
            game.plan.order.push_back(static_cast<uint8_t>(index));
        }
        game.plan.last_result = PlanResult::Drawn;
    } else {
        ++game.plan.lines_in_hand;
        for (const std::size_t slot : indices) {
            MapDraftWall& wall = game.map.draft_walls[slot];
            DraftWallState& state = game.world.drafts[slot];
            wall.drawn = false;
            wall.set = false;
            state.drawn = false;
            state.set = false;
            state.prev_progress = state.progress;
            add_flag(game, wall.erased_flag);
            game.plan.order.erase(std::remove(game.plan.order.begin(), game.plan.order.end(),
                                               static_cast<uint8_t>(slot)),
                                  game.plan.order.end());
        }
        game.plan.last_result = PlanResult::Erased;
    }

    world_rebuild_nav(game.world);
    clear_enemy_paths(game);
    game_update_doors(game);
    game.plan.unreachable_ticks = 0;
    emit_pencil_edit(game, selected, drawing);
    return game.plan.last_result;
}

void plan_tick_smudge(GameState& game, const GameConfig& config) {
    if (game.failed || game.plan.order.empty() || game.map.smudge_seconds <= 0.0f) {
        game.plan.unreachable_ticks = 0;
        return;
    }
    // Evaluate routes twice a second. Only fixed simulation ticks contribute,
    // keeping the smudge timing deterministic across frame rates and save/load.
    if ((game.tick_count + 1) % 30 != 0) return;

    bool has_active_enemy = false;
    bool an_enemy_can_reach = false;
    const auto test_enemy_route = [&](const EnemyState& enemy) {
        if (!enemy.active) return;
        has_active_enemy = true;
        std::vector<Vec3> path;
        if (!world_find_path(game.world, enemy.pos, game.player.pos, path)) return;
        const Vec3 reached = path.empty() ? enemy.pos : path.back();
        const float dx = reached.x - game.player.pos.x;
        const float dz = reached.z - game.player.pos.z;
        if (std::sqrt(dx * dx + dz * dz) <= 1.0f) an_enemy_can_reach = true;
    };
    test_enemy_route(game.enemy);
    for (const EnemyState& enemy : game.additional_enemies) test_enemy_route(enemy);

    if (!has_active_enemy || an_enemy_can_reach) {
        game.plan.unreachable_ticks = 0;
        return;
    }

    const int threshold = std::max(30, static_cast<int>(std::ceil(game.map.smudge_seconds * 60.0f)));
    game.plan.unreachable_ticks = std::min(threshold, game.plan.unreachable_ticks + 30);
    if (game.plan.unreachable_ticks < threshold) return;

    // Run the same occupancy, stock, paired-wall, nav and audio logic as a manual
    // erase. The temporary modal flag never opens the screen or consumes input.
    const bool was_open = game.plan.open;
    const PlanResult previous_result = game.plan.last_result;
    game.plan.open = true;
    const uint8_t newest = game.plan.order.back();
    const PlanResult result = plan_toggle_wall(game, static_cast<int>(newest), config);
    game.plan.open = was_open;
    if (result == PlanResult::Erased) {
        game.plan.unreachable_ticks = 0;
        game.plan.last_result = PlanResult::Smudged;
        game.message = GameMessage::PlanSmudged;
        game.message_ticks = 180;
    } else if (!was_open) {
        game.plan.last_result = previous_result;
    }
}

void plan_tick_walls(GameState& game, float dt) {
    bool nav_changed = false;
    constexpr float kWallTravelSeconds = 1.5f;
    for (std::size_t i = 0; i < game.map.draft_walls.size() && i < game.world.drafts.size(); ++i) {
        MapDraftWall& authored = game.map.draft_walls[i];
        DraftWallState& wall = game.world.drafts[i];
        if (authored.kind == "ink" && !wall.drawn &&
            !authored.requires_flag.empty() && game_has_flag(game, authored.requires_flag)) {
            authored.drawn = true;
            wall.drawn = true;
            wall.set = authored.set;
            nav_changed = true;
        }
        wall.prev_progress = wall.progress;
        if (wall.drawn) {
            wall.progress = std::min(1.0f, wall.progress + dt / kWallTravelSeconds);
        } else {
            const float previous = wall.progress;
            wall.progress = std::max(0.0f, wall.progress - dt / kWallTravelSeconds);
            if (previous > 0.0f && wall.progress <= 0.0f) nav_changed = true;
        }
    }
    if (nav_changed) {
        world_rebuild_nav(game.world);
        clear_enemy_paths(game);
    }
}

const char* plan_result_key(PlanResult result) {
    switch (result) {
        case PlanResult::Drawn: return "plan_result_drawn";
        case PlanResult::Erased: return "plan_result_erased";
        case PlanResult::NotVisited: return "plan_result_not_visited";
        case PlanResult::NoLines: return "plan_result_no_lines";
        case PlanResult::Occupied: return "plan_result_occupied";
        case PlanResult::NotEditable: return "plan_result_not_editable";
        case PlanResult::Smudged: return "plan_result_smudged";
        case PlanResult::None: return nullptr;
    }
    return nullptr;
}

}  // namespace sb
