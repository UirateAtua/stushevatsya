#pragma once

#include <cstdint>
#include <vector>

#include "assets/map.h"

namespace sb {

struct GameState;
struct GameConfig;

enum class PlanResult : uint8_t {
    None = 0,
    Drawn,
    Erased,
    NotVisited,
    NoLines,
    Occupied,
    NotEditable,
    Smudged,
};

struct PlanState {
    bool open = false;
    int cursor = -1;
    int lines_in_hand = 0;
    uint32_t visited_rooms = 0;
    std::vector<uint8_t> order;  // oldest editable pencil line first
    int unreachable_ticks = 0;  // elapsed ticks while all active enemies lack a route
    PlanResult last_result = PlanResult::None;  // transient UI feedback, not saved
};

void plan_initialize(PlanState& plan, const RuntimeMap& map);
void plan_mark_player_room(GameState& game);
void plan_move_cursor(GameState& game, int step_x, int step_north);
PlanResult plan_toggle_wall(GameState& game, int wall_index, const GameConfig& config);
void plan_tick_walls(GameState& game, float dt);
void plan_tick_smudge(GameState& game, const GameConfig& config);
const char* plan_result_key(PlanResult result);

}  // namespace sb
