#include "game/plan.h"

#include <algorithm>
#include <cmath>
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
    if ((selected.kind != "pencil" && selected.kind != "record") ||
        (!selected.requires_flag.empty() && !game_has_flag(game, selected.requires_flag))) {
        return game.plan.last_result = PlanResult::NotEditable;
    }
    if (!room_was_visited(game.plan, game.map, selected)) {
        return game.plan.last_result = PlanResult::NotVisited;
    }

    const std::vector<std::size_t> indices = paired_indices(game.map, index);
    if (indices.empty()) return game.plan.last_result = PlanResult::NotEditable;
    const bool drawing = !game.world.drafts[index].drawn;
    if (selected.kind == "record" && !drawing) {
        return game.plan.last_result = PlanResult::NotEditable;
    }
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
            overlaps_volume(box, game.enemy.pos, config.enemy.half_extent, config.enemy.height)) {
            return game.plan.last_result = PlanResult::Occupied;
        }
        for (const EnemyState& enemy : game.additional_enemies) {
            if (enemy.active &&
                overlaps_volume(box, enemy.pos, config.enemy.half_extent, config.enemy.height)) {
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
    return game.plan.last_result;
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
        case PlanResult::None: return nullptr;
    }
    return nullptr;
}

}  // namespace sb
