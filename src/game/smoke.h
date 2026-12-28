#pragma once

#include <cstdint>
#include <string>

#include "game/game.h"

namespace sb {

// Map-agnostic headless validation. It checks wall collision metadata and,
// when authored exits exist, exercises A-to-B travel, save/load in B and return
// to A while validating persistent inventory and per-level progress.
bool smoke_test_run(const std::string& map_path, int ticks, uint64_t seed, const GameConfig& config,
                    int& collider_count, std::string& error);

}  // namespace sb
