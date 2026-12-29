#pragma once

#include <string>

#include "game/game.h"

namespace sb {

constexpr int kSaveGameVersion = 13;

// A single-slot versioned save. Loading is transactional: `out` is unchanged if
// the file is corrupt, incompatible with the current map, or unsafe to resume.
bool game_save_to_json(const GameState& game, std::string& output, std::string& error,
                       bool include_checkpoint = true);
bool game_load_from_json(const std::string& text, const RuntimeMap& map, const GameConfig& config,
                         GameState& out, std::string& error, bool allow_checkpointless = false);

bool game_save_file(const std::string& path, const GameState& game, std::string& error);
bool game_load_file(const std::string& path, const RuntimeMap& map, const GameConfig& config,
                    GameState& out, std::string& error);
bool game_save_file_exists(const std::string& path);
bool game_save_file_map_name(const std::string& path, std::string& map_name, std::string& error);

}  // namespace sb
