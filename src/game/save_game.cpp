#include "game/save_game.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <set>
#include <sstream>
#include <system_error>
#include <utility>

#include "assets/json.h"
#include "platform/atomic_file.h"

namespace sb {
namespace {

constexpr std::size_t kMaxSaveBytes = 1024u * 1024u;
constexpr std::size_t kMaxSavedPathPoints = 2048u;
constexpr std::size_t kMaxSavedSearchPoints = 256u;
constexpr std::size_t kMaxSavedProjectiles = 8u;
// Saved projectile position/speed bounds; a released bottle cannot legitimately
// exceed these in any shipped map.
constexpr float kMaxSavedProjectileExtent = 1000.0f;
constexpr float kMaxSavedProjectileHeight = 100.0f;
constexpr float kMaxSavedProjectileSpeed = 100.0f;

bool finite_vec3(Vec3 value) {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

bool projectile_safe_to_save(const ProjectileState& projectile) {
    return finite_vec3(projectile.pos) && finite_vec3(projectile.velocity) &&
           std::fabs(projectile.pos.x) <= kMaxSavedProjectileExtent &&
           std::fabs(projectile.pos.z) <= kMaxSavedProjectileExtent &&
           projectile.pos.y >= -0.01f && projectile.pos.y <= kMaxSavedProjectileHeight &&
           vec3_length(projectile.velocity) <= kMaxSavedProjectileSpeed &&
           projectile.age_ticks >= 0;
}

bool fail(std::string& error, const std::string& message) {
    error = message;
    return false;
}

std::string json_string(const std::string& value) {
    std::string out;
    out.reserve(value.size() + 8u);
    out.push_back('"');
    for (const unsigned char c : value) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20u) {
                    char buffer[8];
                    std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned int>(c));
                    out += buffer;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    out.push_back('"');
    return out;
}

std::string number_text(double value) {
    char buffer[48];
    std::snprintf(buffer, sizeof(buffer), "%.9g", value);
    return buffer;
}

std::string float_text(float value) {
    return number_text(static_cast<double>(value));
}

void append_vec3(std::string& out, Vec3 value) {
    out += "[" + float_text(value.x) + "," + float_text(value.y) + "," + float_text(value.z) + "]";
}

Vec3 read_vec3_value(const JsonValue& value, bool& ok) {
    Vec3 result{};
    ok = value.is_array() && value.items.size() == 3u;
    if (!ok) return result;
    float* fields[] = {&result.x, &result.y, &result.z};
    for (std::size_t i = 0; i < 3u; ++i) {
        if (!value.items[i].is_number() || !std::isfinite(value.items[i].number) ||
            std::fabs(value.items[i].number) > static_cast<double>(std::numeric_limits<float>::max())) {
            ok = false;
            return Vec3{};
        }
        *fields[i] = static_cast<float>(value.items[i].number);
    }
    return result;
}

void hash_byte(uint32_t& hash, uint8_t value) {
    hash ^= value;
    hash *= 16777619u;
}

void hash_string(uint32_t& hash, const std::string& value) {
    for (const unsigned char c : value) hash_byte(hash, c);
    hash_byte(hash, 0xffu);
}

void hash_float(uint32_t& hash, float value) {
    const int64_t quantized = static_cast<int64_t>(std::llround(static_cast<double>(value) * 100000.0));
    uint64_t bits = static_cast<uint64_t>(quantized);
    for (int i = 0; i < 8; ++i) {
        hash_byte(hash, static_cast<uint8_t>(bits & 0xffu));
        bits >>= 8u;
    }
}

void hash_vec3(uint32_t& hash, const float value[3]) {
    hash_float(hash, value[0]);
    hash_float(hash, value[1]);
    hash_float(hash, value[2]);
}

uint32_t map_signature(const RuntimeMap& map) {
    uint32_t hash = 2166136261u;
    hash_string(hash, map.name);
    hash_byte(hash, map.has_enemy ? 1u : 0u);
    for (const MapCollider& collider : map.colliders) {
        hash_string(hash, collider.id);
        hash_string(hash, collider.kind);
        hash_vec3(hash, collider.min);
        hash_vec3(hash, collider.max);
    }
    hash_byte(hash, 0xfeu);
    for (const MapDoor& door : map.doors) {
        hash_string(hash, door.id);
        hash_string(hash, door.required_item);
        hash_string(hash, door.required_flag);
        hash_vec3(hash, door.closed_pos);
        hash_vec3(hash, door.open_pos);
        hash_vec3(hash, door.box_min);
        hash_vec3(hash, door.box_max);
        hash_float(hash, door.speed);
    }
    hash_byte(hash, 0xfdu);
    for (const MapPickup& pickup : map.pickups) {
        hash_string(hash, pickup.id);
        hash_vec3(hash, pickup.pos);
        hash_vec3(hash, pickup.bounds_min);
        hash_vec3(hash, pickup.bounds_max);
        hash_string(hash, pickup.kind);
        hash_string(hash, pickup.sets_flag);
    }
    hash_byte(hash, 0xfcu);
    for (const MapScare& scare : map.scares) {
        hash_string(hash, scare.id);
        hash_string(hash, scare.required_item);
        hash_string(hash, scare.after_scare);
        hash_string(hash, scare.sound);
        hash_vec3(hash, scare.trigger_min);
        hash_vec3(hash, scare.trigger_max);
        hash_vec3(hash, scare.source_pos);
        hash_float(hash, scare.noise_radius);
        hash_float(hash, scare.volume);
        hash_byte(hash, static_cast<uint8_t>(scare.duration_ticks & 0xff));
        hash_byte(hash, static_cast<uint8_t>((scare.duration_ticks >> 8) & 0xff));
        hash_float(hash, scare.flicker_strength);
    }
    hash_byte(hash, 0xf9u);
    for (const MapTrigger& trigger : map.triggers) {
        hash_string(hash, trigger.id);
        hash_string(hash, trigger.requires_item);
        hash_string(hash, trigger.requires_flag);
        hash_string(hash, trigger.sets_flag);
        hash_vec3(hash, trigger.min);
        hash_vec3(hash, trigger.max);
        hash_float(hash, trigger.noise_radius);
    }
    hash_byte(hash, 0xf8u);
    for (const MapObjective& objective : map.objectives) {
        hash_string(hash, objective.text_key);
        hash_string(hash, objective.done_flag);
    }
    hash_byte(hash, 0xf7u);
    for (const MapHidingSpot& spot : map.hiding_spots) {
        hash_string(hash, spot.id);
        hash_vec3(hash, spot.pos);
        hash_vec3(hash, spot.hide_pos);
        hash_float(hash, spot.hide_yaw_degrees);
        hash_float(hash, spot.eye_height);
        hash_float(hash, spot.yaw_limit_degrees);
        hash_float(hash, spot.pitch_limit_degrees);
        hash_vec3(hash, spot.bounds_min);
        hash_vec3(hash, spot.bounds_max);
    }
    hash_byte(hash, 0xfbu);
    if (map.has_enemy) {
        // Preserve the historic signature for the default stalker; alternate rigs also change pace.
        if (map.enemy.archetype != "stalker") {
            hash_byte(hash, 0xfau);
            hash_string(hash, map.enemy.archetype);
        }
        hash_vec3(hash, map.enemy.spawn_pos);
        hash_float(hash, map.enemy.spawn_yaw_degrees);
        for (const MapEnemyPoint& point : map.enemy.patrol) {
            hash_float(hash, point.pos[0]);
            hash_float(hash, point.pos[1]);
            hash_float(hash, point.wait);
        }
        hash_byte(hash, 0xf6u);
        for (const auto& tuning : map.enemy.tuning) {
            hash_string(hash, tuning.first);
            hash_float(hash, tuning.second);
        }
    }
    return hash;
}

const JsonValue* member(const JsonValue& root, const char* key, std::string& error) {
    const JsonValue* value = root.member(key);
    if (value == nullptr) fail(error, std::string("missing save field: ") + key);
    return value;
}

bool read_number(const JsonValue& root, const char* key, float& out, std::string& error) {
    const JsonValue* value = member(root, key, error);
    if (value == nullptr) return false;
    if (!value->is_number() || !std::isfinite(value->number) ||
        std::fabs(value->number) > static_cast<double>(std::numeric_limits<float>::max())) {
        return fail(error, std::string(key) + " must be a finite float");
    }
    out = static_cast<float>(value->number);
    return true;
}

bool read_integer(const JsonValue& root, const char* key, int64_t min_value, int64_t max_value,
                  int64_t& out, std::string& error) {
    const JsonValue* value = member(root, key, error);
    if (value == nullptr) return false;
    if (!value->is_number() || !std::isfinite(value->number) ||
        std::floor(value->number) != value->number || value->number < static_cast<double>(min_value) ||
        value->number > static_cast<double>(max_value)) {
        return fail(error, std::string(key) + " is outside its allowed integer range");
    }
    out = static_cast<int64_t>(value->number);
    return true;
}

bool read_bool(const JsonValue& root, const char* key, bool& out, std::string& error) {
    const JsonValue* value = member(root, key, error);
    if (value == nullptr) return false;
    if (!value->is_bool()) return fail(error, std::string(key) + " must be true or false");
    out = value->boolean;
    return true;
}

bool read_string(const JsonValue& root, const char* key, std::string& out, std::string& error) {
    const JsonValue* value = member(root, key, error);
    if (value == nullptr) return false;
    if (!value->is_string()) return fail(error, std::string(key) + " must be a string");
    out = value->text;
    return true;
}

bool read_vec3(const JsonValue& root, const char* key, Vec3& out, std::string& error) {
    const JsonValue* value = member(root, key, error);
    if (value == nullptr) return false;
    bool ok = false;
    out = read_vec3_value(*value, ok);
    return ok || fail(error, std::string(key) + " must contain three finite numbers");
}

bool read_vec3_array(const JsonValue& root, const char* key, std::vector<Vec3>& out,
                     std::size_t maximum, std::string& error) {
    const JsonValue* value = member(root, key, error);
    if (value == nullptr) return false;
    if (!value->is_array() || value->items.size() > maximum) {
        return fail(error, std::string(key) + " has an invalid array size");
    }
    std::vector<Vec3> parsed;
    parsed.reserve(value->items.size());
    for (const JsonValue& item : value->items) {
        bool ok = false;
        const Vec3 point = read_vec3_value(item, ok);
        if (!ok) return fail(error, std::string(key) + " contains an invalid vector");
        parsed.push_back(point);
    }
    out = std::move(parsed);
    return true;
}

bool parse_u64(const std::string& text, uint64_t& out) {
    if (text.empty()) return false;
    for (const unsigned char c : text) {
        if (c < '0' || c > '9') return false;
    }
    errno = 0;
    char* end = nullptr;
    const unsigned long long parsed = std::strtoull(text.c_str(), &end, 10);
    if (errno == ERANGE || end == nullptr || *end != '\0') return false;
    out = static_cast<uint64_t>(parsed);
    return true;
}

bool read_u64_string(const JsonValue& root, const char* key, uint64_t& out, std::string& error) {
    std::string value;
    if (!read_string(root, key, value, error)) return false;
    return parse_u64(value, out) || fail(error, std::string(key) + " must be an unsigned 64-bit decimal string");
}



bool append_enemy_json(const EnemyState& enemy, std::string& out, std::string& error) {
    if (!finite_vec3(enemy.pos) || !finite_vec3(enemy.target) || !finite_vec3(enemy.last_known) ||
        static_cast<int>(enemy.mode) > 3 ||
        !std::isfinite(enemy.yaw_degrees) || !std::isfinite(enemy.repath_timer) ||
        !std::isfinite(enemy.pause_timer) || !std::isfinite(enemy.search_timer) ||
        !std::isfinite(enemy.lose_sight_timer) || !std::isfinite(enemy.sight_memory_timer) ||
        !std::isfinite(enemy.noise_memory_timer) || !std::isfinite(enemy.noise_confidence) ||
        !std::isfinite(enemy.step_distance) || !std::isfinite(enemy.awareness) ||
        !std::isfinite(enemy.alert_timer) || !finite_vec3(enemy.last_seen_velocity) ||
        enemy.path.size() > kMaxSavedPathPoints ||
        enemy.search_visited.size() > kMaxSavedSearchPoints || enemy.hide_target < -1 ||
        enemy.hide_target >= static_cast<int>(enemy.hides.size()) || enemy.path_index > enemy.path.size() ||
        std::any_of(enemy.path.begin(), enemy.path.end(), [](Vec3 p) { return !finite_vec3(p); }) ||
        std::any_of(enemy.search_visited.begin(), enemy.search_visited.end(),
                    [](Vec3 p) { return !finite_vec3(p); }) ||
        (enemy.hides_considered & ~(enemy.hides.size() >= 32u ? std::numeric_limits<uint32_t>::max() :
            enemy.hides.empty() ? 0u : (uint32_t{1} << enemy.hides.size()) - 1u)) != 0u) {
        return fail(error, "enemy state is not safe to save");
    }
    out += "  \"enemy\": {\n";
    out += std::string("    \"active\": ") + (enemy.active ? "true" : "false") + ",\n";
    out += "    \"mode\": " + std::to_string(static_cast<int>(enemy.mode)) + ",\n";
    out += "    \"pos\": "; append_vec3(out, enemy.pos); out += ",\n";
    out += "    \"yaw_degrees\": " + float_text(enemy.yaw_degrees) + ",\n";
    out += "    \"patrol_index\": " + std::to_string(enemy.patrol_index) + ",\n";
    out += "    \"target\": "; append_vec3(out, enemy.target); out += ",\n";
    out += std::string("    \"target_active\": ") + (enemy.target_active ? "true" : "false") + ",\n";
    out += "    \"path_index\": " + std::to_string(enemy.path_index) + ",\n";
    out += "    \"path\": [";
    for (std::size_t i = 0; i < enemy.path.size(); ++i) {
        if (i != 0u) out += ",";
        append_vec3(out, enemy.path[i]);
    }
    out += "],\n";
    out += "    \"repath_timer\": " + float_text(enemy.repath_timer) + ",\n";
    out += "    \"pause_timer\": " + float_text(enemy.pause_timer) + ",\n";
    out += "    \"search_timer\": " + float_text(enemy.search_timer) + ",\n";
    out += "    \"lose_sight_timer\": " + float_text(enemy.lose_sight_timer) + ",\n";
    out += "    \"sight_memory_timer\": " + float_text(enemy.sight_memory_timer) + ",\n";
    out += "    \"noise_memory_timer\": " + float_text(enemy.noise_memory_timer) + ",\n";
    out += "    \"noise_confidence\": " + float_text(enemy.noise_confidence) + ",\n";
    out += "    \"last_noise_kind\": " + std::to_string(static_cast<int>(enemy.last_noise_kind)) + ",\n";
    out += "    \"step_distance\": " + float_text(enemy.step_distance) + ",\n";
    out += "    \"awareness\": " + float_text(enemy.awareness) + ",\n";
    out += "    \"alert_timer\": " + float_text(enemy.alert_timer) + ",\n";
    out += std::string("    \"was_seen\": ") + (enemy.was_seen ? "true" : "false") + ",\n";
    out += "    \"last_seen_velocity\": "; append_vec3(out, enemy.last_seen_velocity); out += ",\n";
    out += "    \"last_known\": "; append_vec3(out, enemy.last_known); out += ",\n";
    out += "    \"hide_target\": " + std::to_string(enemy.hide_target) + ",\n";
    out += "    \"hides_considered\": " + std::to_string(enemy.hides_considered) + ",\n";
    out += "    \"search_visited\": [";
    for (std::size_t i = 0; i < enemy.search_visited.size(); ++i) {
        if (i != 0u) out += ",";
        append_vec3(out, enemy.search_visited[i]);
    }
    out += "]\n  },\n";
    return true;
}

bool read_enemy(const JsonValue& root, EnemyState& enemy, const RuntimeMap& map, std::string& error) {
    bool active = false;
    int64_t mode = 0;
    int64_t patrol_index = 0;
    int64_t path_index = 0;
    int64_t last_noise_kind = 0;
    if (!read_bool(root, "active", active, error) ||
        !read_integer(root, "mode", 0, 3, mode, error) ||
        !read_vec3(root, "pos", enemy.pos, error) ||
        !read_number(root, "yaw_degrees", enemy.yaw_degrees, error) ||
        !read_integer(root, "patrol_index", 0, static_cast<int64_t>(std::max<std::size_t>(1u, enemy.patrol.size()) - 1u),
                      patrol_index, error) ||
        !read_vec3(root, "target", enemy.target, error) ||
        !read_bool(root, "target_active", enemy.target_active, error) ||
        !read_integer(root, "path_index", 0, static_cast<int64_t>(kMaxSavedPathPoints), path_index, error) ||
        !read_vec3_array(root, "path", enemy.path, kMaxSavedPathPoints, error) ||
        !read_number(root, "repath_timer", enemy.repath_timer, error) ||
        !read_number(root, "pause_timer", enemy.pause_timer, error) ||
        !read_number(root, "search_timer", enemy.search_timer, error) ||
        !read_number(root, "lose_sight_timer", enemy.lose_sight_timer, error) ||
        !read_number(root, "sight_memory_timer", enemy.sight_memory_timer, error) ||
        !read_number(root, "noise_memory_timer", enemy.noise_memory_timer, error) ||
        !read_number(root, "noise_confidence", enemy.noise_confidence, error) ||
        !read_integer(root, "last_noise_kind", 0, static_cast<int>(NoiseKind::Impact), last_noise_kind, error) ||
        !read_number(root, "step_distance", enemy.step_distance, error) ||
        !read_vec3(root, "last_known", enemy.last_known, error) ||
        !read_number(root, "awareness", enemy.awareness, error) ||
        !read_number(root, "alert_timer", enemy.alert_timer, error) ||
        !read_bool(root, "was_seen", enemy.was_seen, error) ||
        !read_vec3(root, "last_seen_velocity", enemy.last_seen_velocity, error) ||
        !read_vec3_array(root, "search_visited", enemy.search_visited, kMaxSavedSearchPoints, error)) {
        return false;
    }
    int64_t hide_target = -1;
    int64_t hides_considered = 0;
    if (!read_integer(root, "hide_target", -1, static_cast<int64_t>(enemy.hides.size()) - 1, hide_target, error) ||
        !read_integer(root, "hides_considered", 0, std::numeric_limits<uint32_t>::max(), hides_considered, error)) {
        return false;
    }
    enemy.hide_target = static_cast<int>(hide_target);
    enemy.hides_considered = static_cast<uint32_t>(hides_considered);
    const uint32_t valid_hide_mask = enemy.hides.size() >= 32u ? std::numeric_limits<uint32_t>::max() :
        enemy.hides.empty() ? 0u : (uint32_t{1} << enemy.hides.size()) - 1u;
    if ((enemy.hides_considered & ~valid_hide_mask) != 0u) {
        return fail(error, "saved hiding-spot search mask references a missing nook");
    }
    if (active != map.has_enemy || enemy.path_index > enemy.path.size() ||
        patrol_index >= static_cast<int64_t>(std::max<std::size_t>(1u, enemy.patrol.size())) ||
        enemy.yaw_degrees < -3600.0f || enemy.yaw_degrees > 3600.0f ||
        enemy.repath_timer < 0.0f || enemy.repath_timer > 120.0f || enemy.pause_timer < 0.0f ||
        enemy.pause_timer > 120.0f || enemy.search_timer < 0.0f || enemy.search_timer > 120.0f ||
        enemy.lose_sight_timer < 0.0f || enemy.lose_sight_timer > 120.0f ||
        enemy.sight_memory_timer < 0.0f || enemy.sight_memory_timer > 120.0f ||
        enemy.noise_memory_timer < 0.0f || enemy.noise_memory_timer > 120.0f ||
        enemy.noise_confidence < 0.0f || enemy.noise_confidence > 2.0f ||
        enemy.step_distance < 0.0f || enemy.step_distance > 100.0f || enemy.awareness < 0.0f ||
        enemy.awareness > 1.0f || enemy.alert_timer < 0.0f || enemy.alert_timer > 1000.0f ||
        std::fabs(enemy.last_seen_velocity.x) > 100.0f || std::fabs(enemy.last_seen_velocity.z) > 100.0f) {
        return fail(error, "enemy state is incompatible with the current map or outside safe limits");
    }
    enemy.active = active;
    enemy.mode = static_cast<EnemyMode>(mode);
    enemy.patrol_index = static_cast<int>(patrol_index);
    enemy.path_index = static_cast<std::size_t>(path_index);
    enemy.last_noise_kind = static_cast<NoiseKind>(last_noise_kind);
    enemy.prev_pos = enemy.pos;
    enemy.prev_yaw_degrees = enemy.yaw_degrees;
    return true;
}

int collected_count(const GameState& game, const char* kind) {
    int count = 0;
    for (std::size_t i = 0; i < game.map.pickups.size() && i < game.pickup_taken.size(); ++i) {
        if (game.map.pickups[i].kind == kind && game.pickup_taken[i] != 0u) ++count;
    }
    return count;
}

}  // namespace

bool game_save_to_json(const GameState& game, std::string& output, std::string& error) {
    error.clear();
    if (game.failed) return fail(error, "cannot save after the player has been caught");
    if (game.noclip) return fail(error, "disable noclip before saving");
    if (game.pickup_taken.size() != game.map.pickups.size() ||
        game.scare_triggered.size() != game.map.scares.size() ||
        game.scare_pending.size() != game.map.scares.size() ||
        game.world.doors.size() != game.map.doors.size()) {
        return fail(error, "game state does not match its map");
    }
    if (!finite_vec3(game.player.pos) || !std::isfinite(game.player.yaw_degrees) ||
        !std::isfinite(game.player.pitch_degrees) || !std::isfinite(game.player.bob_phase) ||
        !std::isfinite(game.player.bob_weight) || !std::isfinite(game.step_distance) ||
        game.player.pos.y < -0.001f || game.player.pos.y > 0.001f ||
        game.player.yaw_degrees < -3600.0f || game.player.yaw_degrees > 3600.0f ||
        game.player.pitch_degrees < -89.0f || game.player.pitch_degrees > 89.0f ||
        game.player.bob_weight < 0.0f || game.player.bob_weight > 1.0f ||
        !std::isfinite(game.player.battery) || game.player.battery < 0.0f || game.player.battery > 1.0f ||
        (!game_has_flashlight(game) && (game.player.flashlight || game.player.battery > 0.0001f)) ||
        game.step_distance < 0.0f || game.step_distance > 100.0f ||
        game.tick_count < 0 || game.reload_count < 0 || game.fail_count < 0 ||
        game.noise_cursor > game.noise_log.written || game.enemy.active != game.map.has_enemy ||
        game.active_scare < -1 || game.active_scare >= static_cast<int>(game.map.scares.size()) ||
        game.scare_elapsed_ticks < 0 ||
        (game.active_scare < 0 && game.scare_elapsed_ticks != 0) ||
        (game.active_scare >= 0 &&
         (game.scare_elapsed_ticks >= game.map.scares[static_cast<std::size_t>(game.active_scare)].duration_ticks ||
          game.scare_triggered[static_cast<std::size_t>(game.active_scare)] == 0u))) {
        return fail(error, "player state is not safe to save");
    }
    if (world_player_overlaps(game.world, game.player.pos, 0.3f) && game.hiding_spot < 0) {
        return fail(error, "cannot save while the player overlaps a collider");
    }
    // Hiding and note-reading state is gameplay, so it is saved and restored.
    if (game.hiding_spot < -1 || game.hiding_spot >= static_cast<int>(game.map.hiding_spots.size())) {
        return fail(error, "hiding spot index is outside the current map");
    }
    if (game.hiding_spot >= 0) {
        const MapHidingSpot& spot = game.map.hiding_spots[static_cast<std::size_t>(game.hiding_spot)];
        const Vec3 hide_pos{spot.hide_pos[0], spot.hide_pos[1], spot.hide_pos[2]};
        if (game.player.pos.x != hide_pos.x || game.player.pos.y != hide_pos.y ||
            game.player.pos.z != hide_pos.z) {
            return fail(error, "hiding player position does not match the nook");
        }
        if (game.player.flashlight) {
            return fail(error, "the flashlight must be off while hiding");
        }
    }
    if (game.reading_note < -1 || game.reading_note >= static_cast<int>(game.map.pickups.size()) ||
        (game.reading_note >= 0 && game.map.pickups[static_cast<std::size_t>(game.reading_note)].kind != "note")) {
        return fail(error, "reading note index is not a note pickup of this map");
    }
    if (game.note_read.size() != game.map.pickups.size()) {
        return fail(error, "note reading state does not match the map pickups");
    }
    if (game.enemy.active && world_player_overlaps(game.world, game.enemy.pos, kNavAgentHalfExtent)) {
        return fail(error, "enemy position overlaps a collider");
    }
    std::set<std::string> owned_items;
    for (const std::string& item : game.inventory) {
        if (item.empty() || !owned_items.insert(item).second) {
            return fail(error, "inventory contains an invalid or duplicate item");
        }
        bool known = false;
        for (std::size_t i = 0; i < game.map.pickups.size(); ++i) {
            if (game.map.pickups[i].id == item && game.pickup_taken[i] != 0u) known = true;
        }
        if (!known) return fail(error, "inventory references an unknown or uncollected item");
    }
    for (std::size_t i = 0; i < game.map.pickups.size(); ++i) {
        const bool taken = game.pickup_taken[i] != 0u;
        const bool owned = owned_items.find(game.map.pickups[i].id) != owned_items.end();
        if (owned && game.map.pickups[i].kind != "key" && game.map.pickups[i].kind != "flashlight") {
            return fail(error, "only key items and the flashlight belong in the inventory");
        }
        if ((game.map.pickups[i].kind == "key" || game.map.pickups[i].kind == "flashlight") && taken != owned) {
            return fail(error, "pickup visibility and inventory contents disagree");
        }
    }

    if (game.batteries < 0 || game.batteries > collected_count(game, "battery") || game.throwables < 0 ||
        game.throwables > collected_count(game, "throwable") ||
        game.projectiles.size() > kMaxSavedProjectiles ||
        static_cast<int>(game.projectiles.size()) + game.throwables > collected_count(game, "throwable") ||
        std::any_of(game.projectiles.begin(), game.projectiles.end(),
                    [](const ProjectileState& p) { return !projectile_safe_to_save(p); })) {
        return fail(error, "carried item counts exceed the collected pickups");
    }

    for (std::size_t i = 0; i < game.map.scares.size(); ++i) {
        if (game.scare_triggered[i] > 1u || game.scare_pending[i] > 1u ||
            (game.scare_triggered[i] != 0u && game.scare_pending[i] != 0u)) {
            return fail(error, "scare trigger state is invalid");
        }
    }

    std::string out;
    out += "{\n  \"version\": " + std::to_string(kSaveGameVersion) + ",\n";
    out += "  \"map_name\": " + json_string(game.map.name) + ",\n";
    out += "  \"map_signature\": " + std::to_string(map_signature(game.map)) + ",\n";
    out += "  \"seed\": " + json_string(std::to_string(game.seed)) + ",\n";
    out += "  \"rng_state\": " + json_string(std::to_string(game.rng.state)) + ",\n";
    out += "  \"tick_count\": " + std::to_string(game.tick_count) + ",\n";
    out += "  \"reload_count\": " + std::to_string(game.reload_count) + ",\n";
    out += "  \"fail_count\": " + std::to_string(game.fail_count) + ",\n";
    out += "  \"step_distance\": " + float_text(game.step_distance) + ",\n";
    out += "  \"player\": {\n";
    out += "    \"pos\": "; append_vec3(out, game.player.pos); out += ",\n";
    out += "    \"yaw_degrees\": " + float_text(game.player.yaw_degrees) + ",\n";
    out += "    \"pitch_degrees\": " + float_text(game.player.pitch_degrees) + ",\n";
    out += std::string("    \"flashlight\": ") + (game.player.flashlight ? "true" : "false") + ",\n";
    out += "    \"battery\": " + float_text(game.player.battery) + ",\n";
    out += std::string("    \"crouched\": ") + (game.player.crouched ? "true" : "false") + ",\n";
    out += "    \"batteries\": " + std::to_string(game.batteries) + ",\n";
    out += "    \"throwables\": " + std::to_string(game.throwables) + ",\n";
    out += "    \"bob_phase\": " + float_text(game.player.bob_phase) + ",\n";
    out += "    \"bob_weight\": " + float_text(game.player.bob_weight) + "\n  },\n";
    out += "  \"hiding_spot\": " + std::to_string(game.hiding_spot) + ",\n";
    // Quantized on save: only the settled hidden state survives a round trip.
    out += "  \"hide_blend\": " + float_text(game.hiding_spot >= 0 ? 1.0f : 0.0f) + ",\n";
    out += "  \"reading_note\": " + std::to_string(game.reading_note) + ",\n";

    out += "  \"doors\": [";
    for (std::size_t i = 0; i < game.map.doors.size(); ++i) {
        if (i != 0u) out += ",";
        const DoorState& door = game.world.doors[i];
        if (!game.map.doors[i].required_item.empty() &&
            std::find(game.inventory.begin(), game.inventory.end(), game.map.doors[i].required_item) ==
                game.inventory.end() && (door.open_target || door.progress > 0.0001f)) {
            return fail(error, "cannot save a locked door that is open or partially open without its required item");
        }
        if (!std::isfinite(door.progress) || door.progress < 0.0f || door.progress > 1.0f) {
            return fail(error, "door progress is outside 0..1");
        }
        out += "{\"id\":" + json_string(game.map.doors[i].id) + ",\"open_target\":";
        out += door.open_target ? "true" : "false";
        out += ",\"progress\":" + float_text(door.progress) + "}";
    }
    out += "],\n";

    out += "  \"pickups\": [";
    for (std::size_t i = 0; i < game.map.pickups.size(); ++i) {
        if (i != 0u) out += ",";
        out += "{\"id\":" + json_string(game.map.pickups[i].id) + ",\"taken\":";
        out += game.pickup_taken[i] != 0u ? "true" : "false";
        out += "}";
    }
    out += "],\n";

    if (game.trigger_fired.size() != game.map.triggers.size()) {
        return fail(error, "trigger state does not match the map");
    }
    out += "  \"triggers\": [";
    for (std::size_t i = 0; i < game.trigger_fired.size(); ++i) {
        if (i != 0u) out += ",";
        out += game.trigger_fired[i] != 0u ? "true" : "false";
    }
    out += "],\n";

    out += "  \"notes\": [";
    bool first_note = true;
    for (std::size_t i = 0; i < game.map.pickups.size(); ++i) {
        if (game.map.pickups[i].kind != "note") continue;
        if (!first_note) out += ",";
        first_note = false;
        out += "{\"id\":" + json_string(game.map.pickups[i].id) + ",\"read\":";
        out += game.note_read[i] != 0u ? "true" : "false";
        out += "}";
    }
    out += "],\n";

    out += "  \"scares\": [";
    for (std::size_t i = 0; i < game.map.scares.size(); ++i) {
        if (i != 0u) out += ",";
        out += "{\"id\":" + json_string(game.map.scares[i].id) + ",\"triggered\":";
        out += game.scare_triggered[i] != 0u ? "true" : "false";
        out += ",\"pending\":";
        out += game.scare_pending[i] != 0u ? "true" : "false";
        out += "}";
    }
    out += "],\n";
    out += "  \"active_scare\": " + std::to_string(game.active_scare) + ",\n";
    out += "  \"scare_elapsed_ticks\": " + std::to_string(game.scare_elapsed_ticks) + ",\n";

    out += "  \"inventory\": [";
    for (std::size_t i = 0; i < game.inventory.size(); ++i) {
        if (i != 0u) out += ",";
        out += json_string(game.inventory[i]);
    }
    out += "],\n";

    out += "  \"projectiles\": [";
    for (std::size_t i = 0; i < game.projectiles.size(); ++i) {
        if (i != 0u) out += ",";
        const ProjectileState& projectile = game.projectiles[i];
        out += "{\"pos\":";
        append_vec3(out, projectile.pos);
        out += ",\"velocity\":";
        append_vec3(out, projectile.velocity);
        out += ",\"age_ticks\":" + std::to_string(projectile.age_ticks) + "}";
    }
    out += "],\n";

    if (!append_enemy_json(game.enemy, out, error)) return false;
    out += "  \"noise_cursor\": " + std::to_string(game.noise_cursor) + ",\n";
    out += "  \"noise_log\": {\"written\":" + std::to_string(game.noise_log.written) + ",\"events\":[";
    for (uint32_t i = 0; i < kNoiseLogCapacity; ++i) {
        if (i != 0u) out += ",";
        const NoiseEvent& event = game.noise_log.events[i];
        const int kind = static_cast<int>(event.kind);
        if (kind < 0 || kind > static_cast<int>(NoiseKind::Impact) || !std::isfinite(event.pos.x) || !std::isfinite(event.pos.y) ||
            !std::isfinite(event.pos.z) || !std::isfinite(event.radius) || event.radius < 0.0f ||
            event.radius > 1000.0f) {
            return fail(error, "noise log contains an invalid event");
        }
        out += "{\"kind\":" + std::to_string(kind) + ",\"pos\":";
        append_vec3(out, event.pos);
        out += ",\"radius\":" + float_text(event.radius) + ",\"tick\":" +
               std::to_string(event.tick) + "}";
    }
    out += "]}\n}\n";
    if (out.size() > kMaxSaveBytes) return fail(error, "save data exceeds the size limit");
    output = std::move(out);
    return true;
}

bool game_load_from_json(const std::string& text, const RuntimeMap& map, const GameConfig& config,
                         GameState& out, std::string& error) {
    error.clear();
    if (text.size() > kMaxSaveBytes) return fail(error, "save file is too large");
    JsonValue root;
    if (!json_parse(text, root, error)) return false;
    if (!root.is_object()) return fail(error, "save root must be an object");

    int64_t version = 0;
    std::string map_name;
    int64_t signature = 0;
    uint64_t seed = 0;
    uint64_t rng_state = 0;
    int64_t tick_count = 0;
    int64_t reload_count = 0;
    int64_t fail_count = 0;
    float step_distance = 0.0f;
    if (!read_integer(root, "version", 0, std::numeric_limits<int>::max(), version, error) ||
        !read_string(root, "map_name", map_name, error) ||
        !read_integer(root, "map_signature", 0, std::numeric_limits<uint32_t>::max(), signature, error) ||
        !read_u64_string(root, "seed", seed, error) || !read_u64_string(root, "rng_state", rng_state, error) ||
        !read_integer(root, "tick_count", 0, std::numeric_limits<int>::max(), tick_count, error) ||
        !read_integer(root, "reload_count", 0, std::numeric_limits<int>::max(), reload_count, error) ||
        !read_integer(root, "fail_count", 0, std::numeric_limits<int>::max(), fail_count, error) ||
        !read_number(root, "step_distance", step_distance, error)) {
        return false;
    }
    if (version != kSaveGameVersion) return fail(error, "unsupported save version");
    if (map_name != map.name || static_cast<uint32_t>(signature) != map_signature(map)) {
        return fail(error, "save belongs to a different or changed map");
    }
    if (step_distance < 0.0f || step_distance > 100.0f) return fail(error, "step_distance is outside safe limits");

    GameState restored;
    if (!game_start(restored, map, seed, config, error)) return false;
    restored.rng.state = rng_state;
    restored.tick_count = static_cast<int>(tick_count);
    restored.reload_count = static_cast<int>(reload_count);
    restored.fail_count = static_cast<int>(fail_count);
    restored.step_distance = step_distance;

    const JsonValue* player = member(root, "player", error);
    if (player == nullptr || !player->is_object()) return fail(error, "player must be an object");
    if (!read_vec3(*player, "pos", restored.player.pos, error) ||
        !read_number(*player, "yaw_degrees", restored.player.yaw_degrees, error) ||
        !read_number(*player, "pitch_degrees", restored.player.pitch_degrees, error) ||
        !read_bool(*player, "flashlight", restored.player.flashlight, error) ||
        !read_number(*player, "battery", restored.player.battery, error) ||
        !read_bool(*player, "crouched", restored.player.crouched, error) ||
        !read_number(*player, "bob_phase", restored.player.bob_phase, error) ||
        !read_number(*player, "bob_weight", restored.player.bob_weight, error)) {
        return false;
    }
    if (std::fabs(restored.player.pos.y) > 0.001f || restored.player.pitch_degrees < -89.0f ||
        restored.player.pitch_degrees > 89.0f || restored.player.yaw_degrees < -3600.0f ||
        restored.player.yaw_degrees > 3600.0f || restored.player.bob_weight < 0.0f ||
        restored.player.bob_weight > 1.0f || std::fabs(restored.player.bob_phase) > 100000.0f) {
        return fail(error, "player state is outside safe limits");
    }

    const JsonValue* doors = member(root, "doors", error);
    if (doors == nullptr || !doors->is_array() || doors->items.size() != map.doors.size()) {
        return fail(error, "saved door list does not match the current map");
    }
    for (std::size_t i = 0; i < doors->items.size(); ++i) {
        const JsonValue& item = doors->items[i];
        std::string id;
        bool open_target = false;
        float progress = 0.0f;
        if (!item.is_object() || !read_string(item, "id", id, error) ||
            !read_bool(item, "open_target", open_target, error) ||
            !read_number(item, "progress", progress, error)) return false;
        if (id != map.doors[i].id || progress < 0.0f || progress > 1.0f) {
            return fail(error, "saved door state is incompatible with the current map");
        }
        restored.world.doors[i].open_target = open_target;
        restored.world.doors[i].progress = progress;
        restored.world.doors[i].prev_progress = progress;
    }

    const JsonValue* pickups = member(root, "pickups", error);
    if (pickups == nullptr || !pickups->is_array() || pickups->items.size() != map.pickups.size()) {
        return fail(error, "saved pickup list does not match the current map");
    }
    for (std::size_t i = 0; i < pickups->items.size(); ++i) {
        std::string id;
        bool taken = false;
        if (!pickups->items[i].is_object() || !read_string(pickups->items[i], "id", id, error) ||
            !read_bool(pickups->items[i], "taken", taken, error)) return false;
        if (id != map.pickups[i].id) return fail(error, "saved pickup ids do not match the current map");
        restored.pickup_taken[i] = taken ? 1u : 0u;
        if (map.pickups[i].kind == "note" && taken) {
            return fail(error, "notes stay in the world and can never be collected");
        }
    }

    const JsonValue* triggers = member(root, "triggers", error);
    if (triggers == nullptr || !triggers->is_array() || triggers->items.size() != map.triggers.size()) {
        return fail(error, "saved trigger list does not match the current map");
    }
    for (std::size_t i = 0; i < triggers->items.size(); ++i) {
        if (!triggers->items[i].is_bool()) return fail(error, "saved trigger state must be true or false");
        restored.trigger_fired[i] = triggers->items[i].boolean ? 1u : 0u;
    }

    // Note reading state: every note pickup appears exactly once.
    const JsonValue* notes = member(root, "notes", error);
    if (notes == nullptr || !notes->is_array()) return fail(error, "notes must be an array");
    {
        std::size_t note_count = 0;
        for (std::size_t i = 0; i < map.pickups.size(); ++i) {
            if (map.pickups[i].kind == "note") ++note_count;
        }
        if (notes->items.size() != note_count) {
            return fail(error, "saved note list does not match the current map");
        }
        std::size_t note_index = 0;
        for (std::size_t i = 0; i < map.pickups.size(); ++i) {
            if (map.pickups[i].kind != "note") continue;
            const JsonValue& item = notes->items[note_index++];
            std::string id;
            bool read = false;
            if (!item.is_object() || !read_string(item, "id", id, error) ||
                !read_bool(item, "read", read, error)) {
                return false;
            }
            if (id != map.pickups[i].id) {
                return fail(error, "saved note ids do not match the current map");
            }
            restored.note_read[i] = read ? 1u : 0u;
        }
    }

    int64_t hiding_spot = -1;
    float hide_blend = 0.0f;
    int64_t reading_note = -1;
    if (!read_integer(root, "hiding_spot", -1, static_cast<int64_t>(map.hiding_spots.size()) - 1,
                      hiding_spot, error) ||
        !read_number(root, "hide_blend", hide_blend, error) ||
        !read_integer(root, "reading_note", -1, static_cast<int64_t>(map.pickups.size()) - 1,
                      reading_note, error)) {
        return false;
    }
    if (hide_blend < 0.0f || hide_blend > 1.0f) {
        return fail(error, "saved hide blend is outside 0..1");
    }
    const float expected_blend = hiding_spot >= 0 ? 1.0f : 0.0f;
    if (std::fabs(hide_blend - expected_blend) > 1e-6f) {
        return fail(error, "saved hide blend does not match the hiding state");
    }
    if (hiding_spot >= 0) {
        // The hidden position, blend and eye height are derived from the nook.
        const MapHidingSpot& spot = map.hiding_spots[static_cast<std::size_t>(hiding_spot)];
        restored.player.pos = Vec3{spot.hide_pos[0], spot.hide_pos[1], spot.hide_pos[2]};
        restored.player.prev_pos = restored.player.pos;
        restored.player.crouched = false;
        restored.player.crouch_blend = 0.0f;
        restored.player.hide_blend = 1.0f;
        restored.player.prev_hide_blend = 1.0f;
        restored.hide_eye_height = spot.eye_height;
    } else {
        restored.player.hide_blend = 0.0f;
        restored.player.prev_hide_blend = 0.0f;
        restored.hide_eye_height = 0.0f;
    }
    restored.hiding_spot = static_cast<int>(hiding_spot);
    if (reading_note >= 0) {
        if (map.pickups[static_cast<std::size_t>(reading_note)].kind != "note") {
            return fail(error, "saved reading note is not a note pickup");
        }
        if (hiding_spot >= 0) {
            return fail(error, "cannot read a note while hiding");
        }
    }
    restored.reading_note = static_cast<int>(reading_note);

    const JsonValue* scares = member(root, "scares", error);
    if (scares == nullptr || !scares->is_array() || scares->items.size() != map.scares.size()) {
        return fail(error, "saved scare list does not match the current map");
    }
    for (std::size_t i = 0; i < scares->items.size(); ++i) {
        std::string id;
        bool triggered = false;
        bool pending = false;
        if (!scares->items[i].is_object() || !read_string(scares->items[i], "id", id, error) ||
            !read_bool(scares->items[i], "triggered", triggered, error) ||
            !read_bool(scares->items[i], "pending", pending, error)) return false;
        if (id != map.scares[i].id) return fail(error, "saved scare ids do not match the current map");
        if (triggered && pending) return fail(error, "saved scare cannot be both triggered and pending");
        restored.scare_triggered[i] = triggered ? 1u : 0u;
        restored.scare_pending[i] = pending ? 1u : 0u;
    }
    int64_t active_scare = -1;
    int64_t scare_elapsed_ticks = 0;
    if (!read_integer(root, "active_scare", -1, static_cast<int64_t>(map.scares.size()) - 1,
                      active_scare, error)) {
        return false;
    }
    const int64_t max_scare_elapsed = active_scare >= 0
        ? static_cast<int64_t>(map.scares[static_cast<std::size_t>(active_scare)].duration_ticks - 1)
        : 0;
    if (!read_integer(root, "scare_elapsed_ticks", 0, max_scare_elapsed, scare_elapsed_ticks, error)) {
        return false;
    }
    restored.active_scare = static_cast<int>(active_scare);
    restored.scare_elapsed_ticks = static_cast<int>(scare_elapsed_ticks);
    if ((restored.active_scare < 0 && restored.scare_elapsed_ticks != 0) ||
        (restored.active_scare >= 0 &&
         restored.scare_triggered[static_cast<std::size_t>(restored.active_scare)] == 0u)) {
        return fail(error, "saved active scare state is inconsistent");
    }

    const JsonValue* inventory = member(root, "inventory", error);
    if (inventory == nullptr || !inventory->is_array() || inventory->items.size() > map.pickups.size()) {
        return fail(error, "inventory has an invalid array size");
    }
    std::set<std::string> items;
    for (const JsonValue& item : inventory->items) {
        if (!item.is_string() || item.text.empty() || !items.insert(item.text).second) {
            return fail(error, "inventory contains an invalid or duplicate item");
        }
        bool known = false;
        for (std::size_t i = 0; i < map.pickups.size(); ++i) {
            if (map.pickups[i].id == item.text && restored.pickup_taken[i] != 0u) known = true;
        }
        if (!known) return fail(error, "inventory references an unknown or uncollected item");
        restored.inventory.push_back(item.text);
    }
    for (std::size_t i = 0; i < map.pickups.size(); ++i) {
        const bool taken = restored.pickup_taken[i] != 0u;
        const bool owned = std::find(restored.inventory.begin(), restored.inventory.end(), map.pickups[i].id) !=
                           restored.inventory.end();
        if (owned && map.pickups[i].kind != "key" && map.pickups[i].kind != "flashlight") {
            return fail(error, "only key items and the flashlight belong in the inventory");
        }
        if ((map.pickups[i].kind == "key" || map.pickups[i].kind == "flashlight") && taken != owned) {
            return fail(error, "pickup visibility and inventory contents disagree");
        }
    }

    std::set<std::string> reachable_flags;
    for (std::size_t i = 0; i < map.pickups.size(); ++i) {
        const bool used = restored.pickup_taken[i] != 0u ||
                          (i < restored.note_read.size() && restored.note_read[i] != 0u);
        if (used && !map.pickups[i].sets_flag.empty()) reachable_flags.insert(map.pickups[i].sets_flag);
    }
    std::vector<uint8_t> verified_triggers(map.triggers.size(), 0u);
    bool progression_changed = false;
    do {
        progression_changed = false;
        for (std::size_t i = 0; i < map.triggers.size(); ++i) {
            if (restored.trigger_fired[i] == 0u || verified_triggers[i] != 0u) continue;
            const MapTrigger& trigger = map.triggers[i];
            if ((!trigger.requires_flag.empty() && reachable_flags.find(trigger.requires_flag) == reachable_flags.end()) ||
                (!trigger.requires_item.empty() && !game_has_item(restored, trigger.requires_item))) continue;
            verified_triggers[i] = 1u;
            progression_changed = true;
            if (!trigger.sets_flag.empty()) reachable_flags.insert(trigger.sets_flag);
        }
    } while (progression_changed);
    for (std::size_t i = 0; i < restored.trigger_fired.size(); ++i) {
        if (restored.trigger_fired[i] != 0u && verified_triggers[i] == 0u) {
            return fail(error, "saved trigger state violates its item or flag prerequisites");
        }
    }

    int64_t batteries = 0;
    int64_t throwables = 0;
    if (!read_integer(*player, "batteries", 0, collected_count(restored, "battery"), batteries, error) ||
        !read_integer(*player, "throwables", 0, collected_count(restored, "throwable"), throwables, error)) {
        return false;
    }
    restored.batteries = static_cast<int>(batteries);
    restored.throwables = static_cast<int>(throwables);

    const JsonValue* projectiles = member(root, "projectiles", error);
    if (projectiles == nullptr || !projectiles->is_array() || projectiles->items.size() > kMaxSavedProjectiles) {
        return fail(error, "saved projectile list has an invalid size");
    }
    for (const JsonValue& item : projectiles->items) {
        ProjectileState projectile;
        int64_t age_ticks = 0;
        if (!item.is_object() || !read_vec3(item, "pos", projectile.pos, error) ||
            !read_vec3(item, "velocity", projectile.velocity, error) ||
            !read_integer(item, "age_ticks", 0, std::numeric_limits<int>::max(), age_ticks, error)) {
            return false;
        }
        if (!projectile_safe_to_save(projectile) || age_ticks > config.items.throw_max_flight_ticks) {
            return fail(error, "saved projectile state is outside safe limits");
        }
        projectile.age_ticks = static_cast<int>(age_ticks);
        projectile.prev_pos = projectile.pos;
        restored.projectiles.push_back(projectile);
    }
    if (static_cast<int>(restored.projectiles.size()) + restored.throwables >
        collected_count(restored, "throwable")) {
        return fail(error, "saved projectile count exceeds the collected throwables");
    }
    if (restored.player.battery < 0.0f || restored.player.battery > 1.0f) {
        return fail(error, "saved battery charge is outside 0..1");
    }
    if (!game_has_flashlight(restored) && (restored.player.flashlight || restored.player.battery > 0.0001f)) {
        return fail(error, "saved flashlight state requires the flashlight pickup");
    }

    for (std::size_t i = 0; i < map.doors.size(); ++i) {
        const bool has_required_item = !map.doors[i].required_item.empty() &&
            std::find(restored.inventory.begin(), restored.inventory.end(), map.doors[i].required_item) !=
                restored.inventory.end();
        const DoorState& door = restored.world.doors[i];
        if (!map.doors[i].required_item.empty() && !has_required_item &&
            (door.open_target || door.progress > 0.0001f)) {
            return fail(error, "saved locked door is open or partially open without its required item");
        }
        if (!game_has_flag(restored, map.doors[i].required_flag) &&
            (door.open_target || door.progress > 0.0001f)) {
            return fail(error, "saved sealed door is open without its flag");
        }
        if (has_required_item && game_has_flag(restored, map.doors[i].required_flag)) {
            world_unlock_door(restored.world, static_cast<int>(i));
        }
    }
    game_update_doors(restored);
    for (std::size_t i = 0; i < map.scares.size(); ++i) {
        if (restored.scare_pending[i] == 0u) continue;
        const MapScare& pending_scare = map.scares[i];
        if (!pending_scare.required_item.empty() &&
            std::find(restored.inventory.begin(), restored.inventory.end(), pending_scare.required_item) ==
                restored.inventory.end()) {
            return fail(error, "pending scare is missing its required item");
        }
        if (!pending_scare.after_scare.empty()) {
            bool dependency_triggered = false;
            for (std::size_t previous = 0; previous < i; ++previous) {
                if (map.scares[previous].id == pending_scare.after_scare &&
                    restored.scare_triggered[previous] != 0u) dependency_triggered = true;
            }
            if (!dependency_triggered) return fail(error, "pending scare dependency is not complete");
        }
    }

    const JsonValue* enemy = member(root, "enemy", error);
    if (enemy == nullptr || !enemy->is_object() || !read_enemy(*enemy, restored.enemy, map, error)) return false;

    int64_t noise_cursor = 0;
    if (!read_integer(root, "noise_cursor", 0, std::numeric_limits<uint32_t>::max(), noise_cursor, error)) {
        return false;
    }
    const JsonValue* noise_log = member(root, "noise_log", error);
    if (noise_log == nullptr || !noise_log->is_object()) return fail(error, "noise_log must be an object");
    int64_t noise_written = 0;
    if (!read_integer(*noise_log, "written", 0, std::numeric_limits<uint32_t>::max(), noise_written, error)) {
        return false;
    }
    const JsonValue* events = member(*noise_log, "events", error);
    if (events == nullptr || !events->is_array() || events->items.size() != kNoiseLogCapacity ||
        noise_cursor > noise_written) {
        return fail(error, "saved noise log has an invalid size or cursor");
    }
    restored.noise_log.written = static_cast<uint32_t>(noise_written);
    restored.noise_cursor = static_cast<uint32_t>(noise_cursor);
    for (std::size_t i = 0; i < events->items.size(); ++i) {
        const JsonValue& item = events->items[i];
        int64_t kind = 0;
        int64_t tick = 0;
        Vec3 pos{};
        float radius = 0.0f;
        if (!item.is_object() || !read_integer(item, "kind", 0, static_cast<int>(NoiseKind::Impact), kind, error) ||
            !read_vec3(item, "pos", pos, error) || !read_number(item, "radius", radius, error) ||
            !read_integer(item, "tick", 0, std::numeric_limits<uint32_t>::max(), tick, error)) return false;
        if (radius < 0.0f || radius > 1000.0f) return fail(error, "saved noise radius is outside safe limits");
        NoiseEvent& event = restored.noise_log.events[i];
        event.kind = static_cast<NoiseKind>(kind);
        event.pos = pos;
        event.radius = radius;
        event.tick = static_cast<uint32_t>(tick);
    }

    // Derived/interpolation-only values are reconstructed from the authoritative
    // saved state so loading never renders a frame interpolating from map spawn.
    restored.player.prev_pos = restored.player.pos;
    restored.player.prev_bob_phase = restored.player.bob_phase;
    restored.player.prev_bob_weight = restored.player.bob_weight;
    restored.player.crouch_blend = restored.player.crouched ? 1.0f : 0.0f;
    restored.player.prev_crouch_blend = restored.player.crouch_blend;
    restored.player.prev_hide_blend = restored.player.hide_blend;
    restored.failed = false;
    restored.noclip = false;
    restored.message = GameMessage::None;
    restored.message_ticks = 0;
    restored.sounds = SoundEventQueue{};
    restored.door_target_before.resize(restored.world.doors.size());
    restored.door_progress_before.resize(restored.world.doors.size());
    for (std::size_t i = 0; i < restored.world.doors.size(); ++i) {
        restored.door_target_before[i] = restored.world.doors[i].open_target ? 1u : 0u;
        restored.door_progress_before[i] = restored.world.doors[i].progress;
    }
    if (restored.hiding_spot < 0 &&
        world_player_overlaps(restored.world, restored.player.pos, config.player.half_extent)) {
        return fail(error, "saved player position is blocked by the current world or door state");
    }
    if (restored.enemy.active && world_player_overlaps(restored.world, restored.enemy.pos, config.enemy.half_extent)) {
        return fail(error, "saved enemy position is blocked by the current world or door state");
    }
    out = std::move(restored);
    return true;
}

bool game_save_file(const std::string& path, const GameState& game, std::string& error) {
    if (path.empty()) return fail(error, "save path is empty");
    std::string text;
    if (!game_save_to_json(game, text, error)) return false;
    const std::filesystem::path target = std::filesystem::u8path(path);
    const std::filesystem::path parent = target.parent_path();
    if (!parent.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(parent, ec);
        if (ec) return fail(error, "could not create save directory " + parent.u8string());
    }
    return atomic_write_file(path, text, error);
}

bool game_load_file(const std::string& path, const RuntimeMap& map, const GameConfig& config,
                    GameState& out, std::string& error) {
    error.clear();
    if (path.empty()) return fail(error, "save path is empty");
    const std::filesystem::path file_path = std::filesystem::u8path(path);
    std::error_code ec;
    if (!std::filesystem::exists(file_path, ec)) {
        if (ec) return fail(error, "could not inspect save file " + path);
        return fail(error, "no saved game exists");
    }
    const uintmax_t size = std::filesystem::file_size(file_path, ec);
    if (ec) return fail(error, "could not inspect save file size");
    if (size > kMaxSaveBytes) return fail(error, "save file is too large");
    std::ifstream file(file_path, std::ios::binary);
    if (!file) return fail(error, "could not open save file " + path);
    std::ostringstream buffer;
    buffer << file.rdbuf();
    if (file.bad()) return fail(error, "could not read save file " + path);
    return game_load_from_json(buffer.str(), map, config, out, error);
}

bool game_save_file_map_name(const std::string& path, std::string& map_name, std::string& error) {
    error.clear();
    map_name.clear();
    if (path.empty()) return fail(error, "save path is empty");
    const std::filesystem::path file_path = std::filesystem::u8path(path);
    std::error_code ec;
    if (!std::filesystem::exists(file_path, ec)) {
        if (ec) return fail(error, "could not inspect save file " + path);
        return fail(error, "no saved game exists");
    }
    const uintmax_t size = std::filesystem::file_size(file_path, ec);
    if (ec) return fail(error, "could not inspect save file size");
    if (size > kMaxSaveBytes) return fail(error, "save file is too large");
    std::ifstream file(file_path, std::ios::binary);
    if (!file) return fail(error, "could not open save file " + path);
    std::ostringstream buffer;
    buffer << file.rdbuf();
    if (file.bad()) return fail(error, "could not read save file " + path);
    JsonValue root;
    if (!json_parse(buffer.str(), root, error) || !root.is_object()) {
        if (error.empty()) error = "save root must be an object";
        return false;
    }
    int64_t version = 0;
    if (!read_integer(root, "version", 0, std::numeric_limits<int>::max(), version, error) ||
        !read_string(root, "map_name", map_name, error)) return false;
    if (version != kSaveGameVersion) return fail(error, "unsupported save version");
    if (!safe_identifier(map_name)) return fail(error, "save map name is not a safe level identifier");
    return true;
}

bool game_save_file_exists(const std::string& path) {
    if (path.empty()) return false;
    std::error_code ec;
    return std::filesystem::is_regular_file(std::filesystem::u8path(path), ec) && !ec;
}

}  // namespace sb
