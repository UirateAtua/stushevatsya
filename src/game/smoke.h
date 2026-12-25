#pragma once

#include <cstdint>
#include <string>

#include "game/game.h"

namespace sb {

// Scripted headless smoke test: walks into a wall, is stopped by the closed
// door, opens it with E, walks through, tries to close it while standing in the
// doorway, toggles the flashlight and reloads the map. Runs exactly `ticks`
// fixed simulation ticks with no wall-clock sleeps.
bool smoke_test_run(const std::string& map_path, int ticks, uint64_t seed, const GameConfig& config,
                    int& collider_count, std::string& error);

}  // namespace sb
