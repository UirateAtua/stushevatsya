#include "game/smoke.h"

#include "game/save_game.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>

#include "assets/map.h"
#include "core/fixed_step.h"

namespace sb {
namespace {

Vec3 exit_center(const MapExit& exit) {
    return Vec3{(exit.min[0] + exit.max[0]) * 0.5f, 0.0f,
                (exit.min[2] + exit.max[2]) * 0.5f};
}

bool finite_position(Vec3 pos) {
    return std::isfinite(pos.x) && std::isfinite(pos.y) && std::isfinite(pos.z);
}

void disable_enemies(GameState& game) {
    game.enemy.active = false;
    for (EnemyState& enemy : game.additional_enemies) enemy.active = false;
}

bool reset_enemies(GameState& game, const GameConfig& config, std::string& error) {
    if (!enemy_init(game.map, game.world, config.enemy, game.enemy, error)) return false;
    if (game.additional_enemies.size() != (game.map.enemies.empty() ? 0u : game.map.enemies.size() - 1u)) {
        error = "smoke enemy group size does not match the authored map";
        return false;
    }
    for (std::size_t i = 0; i < game.additional_enemies.size(); ++i) {
        EnemyConfig enemy_config = config.enemy;
        const MapEnemy& authored = game.map.enemies[i + 1u];
        for (const auto& entry : authored.tuning) enemy_set_tuning(enemy_config, entry.first, entry.second);
        if (!enemy_init(game.map, authored, game.world, enemy_config, game.additional_enemies[i], error)) {
            return false;
        }
    }
    return true;
}

const MapExit* find_exit_to(const RuntimeMap& map, const std::string& destination) {
    for (const MapExit& exit : map.exits) {
        if (exit.destination == destination) return &exit;
    }
    return nullptr;
}

void seed_campaign_fixture(GameState& game, std::size_t& item_index, int& door_index,
                           float& door_progress) {
    item_index = game.map.pickups.size();
    for (std::size_t i = 0; i < game.map.pickups.size(); ++i) {
        const MapPickup& pickup = game.map.pickups[i];
        if (pickup.kind != "key" && pickup.kind != "flashlight") continue;
        item_index = i;
        game.pickup_taken[i] = 1u;
        game.inventory.push_back(pickup.id);
        if (pickup.kind == "flashlight") {
            game.flashlight_owned = true;
            game.player.battery = 1.0f;
        }
        if (!pickup.sets_flag.empty() &&
            std::find(game.campaign_flags.begin(), game.campaign_flags.end(), pickup.sets_flag) ==
                game.campaign_flags.end()) {
            game.campaign_flags.push_back(pickup.sets_flag);
        }
        break;
    }
    if (std::find(game.campaign_flags.begin(), game.campaign_flags.end(), "smoke_campaign_flag") ==
        game.campaign_flags.end()) {
        game.campaign_flags.push_back("smoke_campaign_flag");
    }

    door_index = -1;
    door_progress = 0.0f;
    for (std::size_t i = 0; i < game.map.doors.size(); ++i) {
        const MapDoor& door = game.map.doors[i];
        const bool item_available = door.required_item.empty() || game_has_item(game, door.required_item);
        if (item_available && game_has_flag(game, door.required_flag)) {
            door_index = static_cast<int>(i);
            door_progress = 0.37f;
            game.world.doors[i].open_target = true;
            game.world.doors[i].progress = door_progress;
            game.world.doors[i].prev_progress = door_progress;
            if (!door.required_item.empty()) world_unlock_door(game.world, door_index);
            break;
        }
    }
}

}  // namespace

bool smoke_test_run(const std::string& map_path, int ticks, uint64_t seed, const GameConfig& config,
                    int& collider_count, std::string& error) {
    error.clear();
    collider_count = 0;
    if (ticks <= 0 || ticks > 100000) {
        error = "smoke tick count must be between 1 and 100000";
        return false;
    }

    RuntimeMap source_map;
    if (!load_runtime_map(map_path, source_map, error)) return false;
    collider_count = static_cast<int>(source_map.colliders.size());
    const int wall_count = static_cast<int>(std::count_if(
        source_map.colliders.begin(), source_map.colliders.end(),
        [](const MapCollider& collider) { return collider.kind == "wall"; }));
    if (wall_count <= 0) {
        error = "smoke map has no wall colliders";
        return false;
    }

    GameState source;
    if (!game_start(source, source_map, seed, config, error)) return false;
    if (world_player_overlaps(source.world, source.player.pos, config.player.half_extent)) {
        error = "smoke spawn overlaps a collider";
        return false;
    }

    // Maps without exits still get a deterministic fixed-tick simulation.
    if (source.map.exits.empty()) {
        disable_enemies(source);
        for (int tick = 0; tick < ticks; ++tick) {
            PlayerInput idle;
            game_tick(source, idle, config);
            if (source.failed || !finite_position(source.player.pos) ||
                world_player_overlaps(source.world, source.player.pos, config.player.half_extent)) {
                error = "smoke simulation left the player in an invalid state";
                return false;
            }
        }
        return true;
    }

    const MapExit source_exit = source.map.exits.front();
    const std::filesystem::path maps_root =
        std::filesystem::path(map_path).parent_path().parent_path();
    const std::filesystem::path destination_path =
        maps_root / source_exit.destination / "map.json";
    RuntimeMap destination_map;
    if (!load_runtime_map(destination_path.string(), destination_map, error)) {
        error = "smoke destination " + destination_map.name + ": " + error;
        return false;
    }
    const MapExit* return_exit = find_exit_to(destination_map, source.map.name);
    if (return_exit == nullptr) {
        error = "smoke destination has no authored exit back to the source map";
        return false;
    }
    const MapExit return_exit_copy = *return_exit;

    std::size_t source_item_index = source.map.pickups.size();
    int source_door_index = -1;
    float source_door_progress = 0.0f;
    seed_campaign_fixture(source, source_item_index, source_door_index, source_door_progress);

    source.enemy.active = false;
    source.player.pos = exit_center(source_exit);
    source.player.prev_pos = source.player.pos;
    PlayerInput idle;
    game_tick(source, idle, config);
    if (source.requested_level != source_exit.destination) {
        error = "entering the authored map exit did not request its destination";
        return false;
    }
    // The trigger tick may advance a door by one fixed step. Compare the
    // restored door to the exact state that is checkpointed at departure.
    if (source_door_index >= 0) {
        source_door_progress = source.world.doors[static_cast<std::size_t>(source_door_index)].progress;
    }

    GameState destination;
    if (!game_enter_level(source, destination_map, config, destination, error)) return false;
    if (destination.map.name != source_exit.destination ||
        destination.inventory != source.inventory ||
        !game_has_flag(destination, "smoke_campaign_flag")) {
        error = "campaign inventory or flags did not carry to the destination map";
        return false;
    }
    if (source_item_index < source.pickup_taken.size() && source.pickup_taken[source_item_index] != 0u) {
        const CampaignMapState* departed = find_campaign_state(destination.level_states, source.map.name);
        if (departed == nullptr || source_item_index >= departed->pickup_taken.size() ||
            departed->pickup_taken[source_item_index] == 0u) {
            error = "source pickup progress was not checkpointed on level exit";
            return false;
        }
    }

    disable_enemies(destination);
    for (int tick = 0; tick < ticks; ++tick) {
        PlayerInput tick_input;
        game_tick(destination, tick_input, config);
        if (destination.failed || !finite_position(destination.player.pos) ||
            world_player_overlaps(destination.world, destination.player.pos, config.player.half_extent)) {
            error = "destination smoke simulation left the player in an invalid state";
            return false;
        }
    }
    if (!reset_enemies(destination, config, error)) {
        error = "could not restore destination enemy state for saving: " + error;
        return false;
    }

    std::string saved_text;
    if (!game_save_to_json(destination, saved_text, error)) {
        error = "could not save on the destination map: " + error;
        return false;
    }
    GameState loaded_destination;
    if (!game_load_from_json(saved_text, destination.map, config, loaded_destination, error)) {
        error = "could not reload the destination map save: " + error;
        return false;
    }
    if (loaded_destination.map.name != destination.map.name ||
        loaded_destination.level_states.empty() ||
        !game_has_flag(loaded_destination, "smoke_campaign_flag") ||
        loaded_destination.inventory != destination.inventory) {
        error = "destination save did not preserve the active level and campaign state";
        return false;
    }

    disable_enemies(loaded_destination);
    loaded_destination.player.pos = exit_center(return_exit_copy);
    loaded_destination.player.prev_pos = loaded_destination.player.pos;
    game_tick(loaded_destination, idle, config);
    if (loaded_destination.requested_level != source.map.name) {
        error = "destination return exit did not request the source map";
        return false;
    }

    GameState returned;
    if (!game_enter_level(loaded_destination, source.map, config, returned, error)) return false;
    if (returned.map.name != source.map.name ||
        returned.inventory != source.inventory ||
        !game_has_flag(returned, "smoke_campaign_flag")) {
        error = "returning to the source map lost shared campaign progress";
        return false;
    }
    if (source_item_index < source.pickup_taken.size() &&
        source_item_index < returned.pickup_taken.size() &&
        source.pickup_taken[source_item_index] != returned.pickup_taken[source_item_index]) {
        error = "returning to the source map did not restore pickup progress";
        return false;
    }
    if (source_door_index >= 0) {
        const std::size_t index = static_cast<std::size_t>(source_door_index);
        if (index >= returned.world.doors.size() || !returned.world.doors[index].open_target ||
            std::fabs(returned.world.doors[index].progress - source_door_progress) > 1e-4f) {
            error = "returning to the source map did not restore door progress";
            return false;
        }
    }
    if (find_campaign_state(returned.level_states, returned.map.name) != nullptr) {
        error = "active source map remains duplicated in the campaign snapshot list";
        return false;
    }
    return true;
}

}  // namespace sb
