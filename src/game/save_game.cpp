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

bool safe_identifier(const std::string& value) {
    if (value.empty() || value.size() > 64u) return false;
    return std::all_of(value.begin(), value.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '_' || c == '-';
    });
}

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
        hash_byte(hash, trigger.checkpoint ? 1u : 0u);
        hash_string(hash, trigger.sound);
        hash_float(hash, trigger.line_seconds);
        for (const std::string& line : trigger.lines) hash_string(hash, line);
    }
    hash_byte(hash, 0xebu);
    for (const MapPhone& phone : map.phones) {
        hash_string(hash, phone.id);
        hash_vec3(hash, phone.pos);
        hash_string(hash, phone.ring_flag);
        hash_string(hash, phone.answer_flag);
        hash_byte(hash, phone.lure ? 1u : 0u);
    }
    hash_byte(hash, 0xeau);
    for (const MapPlanNote& note : map.plan_notes) {
        hash_string(hash, note.flag);
        hash_string(hash, note.text_key);
    }
    hash_byte(hash, 0xf8u);
    for (const MapObjective& objective : map.objectives) {
        hash_string(hash, objective.text_key);
        hash_string(hash, objective.done_flag);
    }
    hash_byte(hash, 0xf7u);
    for (const MapExit& exit : map.exits) {
        hash_string(hash, exit.id);
        hash_string(hash, exit.destination);
        hash_vec3(hash, exit.min);
        hash_vec3(hash, exit.max);
    }
    hash_byte(hash, 0xf5u);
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
        hash_string(hash, map.enemy.wake_flag);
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
        for (std::size_t i = 1; i < map.enemies.size(); ++i) {
            hash_string(hash, map.enemies[i].id);
            hash_string(hash, map.enemies[i].wake_flag);
            hash_string(hash, map.enemies[i].archetype);
        }
    }
    hash_byte(hash, 0xf3u);
    for (const MapFootstepZone& zone : map.footstep_zones) {
        hash_string(hash, zone.id);
        hash_string(hash, zone.surface);
        hash_byte(hash, 0xfeu);
        const float zone_min[3] = {zone.min[0], 0.0f, zone.min[1]};
        const float zone_max[3] = {zone.max[0], 0.0f, zone.max[1]};
        hash_vec3(hash, zone_min);
        hash_vec3(hash, zone_max);
        hash_float(hash, zone.walk_radius);
        hash_float(hash, zone.sprint_radius);
        hash_float(hash, zone.crouch_radius);
    }
    hash_byte(hash, 0xf2u);
    for (const MapAmbientZone& zone : map.ambient_zones) {
        hash_string(hash, zone.id);
        hash_string(hash, zone.loop);
        hash_vec3(hash, zone.min);
        hash_vec3(hash, zone.max);
        hash_float(hash, zone.volume);
        hash_float(hash, zone.fade_distance);
    }
    hash_byte(hash, 0xf1u);
    hash_float(hash, static_cast<float>(map.line_stock));
    hash_float(hash, map.smudge_seconds);
    for (const MapPlanRoom& room : map.plan_rooms) {
        hash_string(hash, room.id);
        for (float coordinate : room.rect) hash_float(hash, coordinate);
    }
    hash_byte(hash, 0xf0u);
    for (const MapDraftWall& wall : map.draft_walls) {
        hash_string(hash, wall.id);
        hash_string(hash, wall.kind);
        hash_string(hash, wall.pair);
        hash_string(hash, wall.requires_flag);
        hash_string(hash, wall.drawn_flag);
        hash_string(hash, wall.erased_flag);
        hash_vec3(hash, wall.box_min);
        hash_vec3(hash, wall.box_max);
        hash_vec3(hash, wall.tint);
        for (const std::string& room_id : wall.rooms) hash_string(hash, room_id);
        hash_byte(hash, 0xefu);
        for (const MapPart& part : wall.parts) {
            hash_string(hash, part.texture);
            hash_string(hash, part.mesh);
        }
        hash_byte(hash, 0xeeu);
    }
    hash_byte(hash, 0xf4u);
    const std::size_t enemy_count = map.enemies.empty() ? (map.has_enemy ? 1u : 0u) : map.enemies.size();
    hash_byte(hash, static_cast<uint8_t>(enemy_count));
    for (std::size_t i = 0; i < enemy_count; ++i) {
        const MapEnemy& definition = map.enemies.empty() ? map.enemy : map.enemies[i];
        hash_string(hash, definition.id);
        hash_string(hash, definition.archetype);
        hash_vec3(hash, definition.spawn_pos);
        hash_float(hash, definition.spawn_yaw_degrees);
        for (const MapEnemyPoint& point : definition.patrol) {
            hash_float(hash, point.pos[0]);
            hash_float(hash, point.pos[1]);
            hash_float(hash, point.wait);
        }
        for (const auto& tuning : definition.tuning) {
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



bool append_enemy_json(const EnemyState& enemy, std::string& out, std::string& error,
                        bool array_entry = false) {
    if (!finite_vec3(enemy.pos) || !finite_vec3(enemy.target) || !finite_vec3(enemy.last_known) ||
        !finite_vec3(enemy.last_noise_pos) || static_cast<int>(enemy.mode) > 3 ||
        !std::isfinite(enemy.yaw_degrees) || !std::isfinite(enemy.repath_timer) ||
        !std::isfinite(enemy.pause_timer) || !std::isfinite(enemy.search_timer) ||
        !std::isfinite(enemy.lose_sight_timer) || !std::isfinite(enemy.sight_memory_timer) ||
        !std::isfinite(enemy.noise_memory_timer) || !std::isfinite(enemy.noise_confidence) ||
        !std::isfinite(enemy.step_distance) || !std::isfinite(enemy.awareness) ||
        !std::isfinite(enemy.alert_timer) || !std::isfinite(enemy.quiet_timer) ||
        !finite_vec3(enemy.last_seen_velocity) || enemy.path.size() > kMaxSavedPathPoints ||
        enemy.search_visited.size() > kMaxSavedSearchPoints || enemy.hide_target < -1 ||
        enemy.hide_target >= static_cast<int>(enemy.hides.size()) || enemy.path_index > enemy.path.size() ||
        std::any_of(enemy.path.begin(), enemy.path.end(), [](Vec3 p) { return !finite_vec3(p); }) ||
        std::any_of(enemy.search_visited.begin(), enemy.search_visited.end(),
                    [](Vec3 p) { return !finite_vec3(p); }) ||
        (enemy.hides_considered & ~(enemy.hides.size() >= 32u ? std::numeric_limits<uint32_t>::max() :
            enemy.hides.empty() ? 0u : (uint32_t{1} << enemy.hides.size()) - 1u)) != 0u) {
        return fail(error, "enemy state is not safe to save");
    }

    const std::string indent = array_entry ? "      " : "    ";
    out += array_entry ? "    {\n" : "  \"enemy\": {\n";
    out += indent + "\"id\": " + json_string(enemy.id) + ",\n";
    out += indent + "\"active\": " + std::string(enemy.active ? "true" : "false") + ",\n";
    out += indent + "\"mode\": " + std::to_string(static_cast<int>(enemy.mode)) + ",\n";
    out += indent + "\"pos\": "; append_vec3(out, enemy.pos); out += ",\n";
    out += indent + "\"yaw_degrees\": " + float_text(enemy.yaw_degrees) + ",\n";
    out += indent + "\"patrol_index\": " + std::to_string(enemy.patrol_index) + ",\n";
    out += indent + "\"target\": "; append_vec3(out, enemy.target); out += ",\n";
    out += indent + "\"target_active\": " + std::string(enemy.target_active ? "true" : "false") + ",\n";
    out += indent + "\"path_index\": " + std::to_string(enemy.path_index) + ",\n";
    out += indent + "\"path\": [";
    for (std::size_t i = 0; i < enemy.path.size(); ++i) {
        if (i != 0u) out += ",";
        append_vec3(out, enemy.path[i]);
    }
    out += "],\n";
    out += indent + "\"repath_timer\": " + float_text(enemy.repath_timer) + ",\n";
    out += indent + "\"pause_timer\": " + float_text(enemy.pause_timer) + ",\n";
    out += indent + "\"search_timer\": " + float_text(enemy.search_timer) + ",\n";
    out += indent + "\"lose_sight_timer\": " + float_text(enemy.lose_sight_timer) + ",\n";
    out += indent + "\"sight_memory_timer\": " + float_text(enemy.sight_memory_timer) + ",\n";
    out += indent + "\"noise_memory_timer\": " + float_text(enemy.noise_memory_timer) + ",\n";
    out += indent + "\"noise_confidence\": " + float_text(enemy.noise_confidence) + ",\n";
    out += indent + "\"last_noise_kind\": " + std::to_string(static_cast<int>(enemy.last_noise_kind)) + ",\n";
    out += indent + "\"last_noise_pos\": "; append_vec3(out, enemy.last_noise_pos); out += ",\n";
    out += indent + "\"has_last_noise\": " + std::string(enemy.has_last_noise ? "true" : "false") + ",\n";
    out += indent + "\"step_distance\": " + float_text(enemy.step_distance) + ",\n";
    out += indent + "\"awareness\": " + float_text(enemy.awareness) + ",\n";
    out += indent + "\"alert_timer\": " + float_text(enemy.alert_timer) + ",\n";
    out += indent + "\"quiet_timer\": " + float_text(enemy.quiet_timer) + ",\n";
    out += indent + "\"was_seen\": " + std::string(enemy.was_seen ? "true" : "false") + ",\n";
    out += indent + "\"last_seen_velocity\": "; append_vec3(out, enemy.last_seen_velocity); out += ",\n";
    out += indent + "\"last_known\": "; append_vec3(out, enemy.last_known); out += ",\n";
    out += indent + "\"hide_target\": " + std::to_string(enemy.hide_target) + ",\n";
    out += indent + "\"hides_considered\": " + std::to_string(enemy.hides_considered) + ",\n";
    out += indent + "\"search_visited\": [";
    for (std::size_t i = 0; i < enemy.search_visited.size(); ++i) {
        if (i != 0u) out += ",";
        append_vec3(out, enemy.search_visited[i]);
    }
    out += "]\n";
    out += array_entry ? "    }" : "  },\n";
    return true;
}

bool read_enemy(const JsonValue& root, EnemyState& enemy, std::string& error) {
    std::string stored_id;
    bool active = false;
    int64_t mode = 0;
    int64_t patrol_index = 0;
    int64_t path_index = 0;
    int64_t last_noise_kind = 0;
    if (!read_string(root, "id", stored_id, error) ||
        !read_bool(root, "active", active, error) ||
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
        !read_integer(root, "last_noise_kind", 0, static_cast<int>(NoiseKind::Phone), last_noise_kind, error) ||
        !read_vec3(root, "last_noise_pos", enemy.last_noise_pos, error) ||
        !read_bool(root, "has_last_noise", enemy.has_last_noise, error) ||
        !read_number(root, "quiet_timer", enemy.quiet_timer, error) ||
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
    if (stored_id != enemy.id || (active && !enemy.active) || enemy.path_index > enemy.path.size() ||
        patrol_index >= static_cast<int64_t>(std::max<std::size_t>(1u, enemy.patrol.size())) ||
        enemy.yaw_degrees < -3600.0f || enemy.yaw_degrees > 3600.0f ||
        enemy.repath_timer < 0.0f || enemy.repath_timer > 120.0f || enemy.pause_timer < 0.0f ||
        enemy.pause_timer > 120.0f || enemy.search_timer < 0.0f || enemy.search_timer > 120.0f ||
        enemy.lose_sight_timer < 0.0f || enemy.lose_sight_timer > 120.0f ||
        enemy.sight_memory_timer < 0.0f || enemy.sight_memory_timer > 120.0f ||
        enemy.noise_memory_timer < 0.0f || enemy.noise_memory_timer > 120.0f ||
        enemy.noise_confidence < 0.0f || enemy.noise_confidence > 2.0f ||
        enemy.step_distance < 0.0f || enemy.step_distance > 100.0f || enemy.quiet_timer < 0.0f ||
        enemy.quiet_timer > 10000.0f || enemy.awareness < 0.0f ||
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
    for (const CampaignMapState& state : game.level_states) {
        for (std::size_t i = 0; i < state.pickup_kinds.size() && i < state.pickup_taken.size(); ++i) {
            if (state.pickup_kinds[i] == kind && state.pickup_taken[i] != 0u) ++count;
        }
    }
    return count;
}

bool campaign_item_collected(const GameState& game, const std::string& id) {
    for (std::size_t i = 0; i < game.map.pickups.size() && i < game.pickup_taken.size(); ++i) {
        if (game.map.pickups[i].id == id && game.pickup_taken[i] != 0u &&
            (game.map.pickups[i].kind == "key" || game.map.pickups[i].kind == "flashlight")) return true;
    }
    for (const CampaignMapState& state : game.level_states) {
        for (std::size_t i = 0; i < state.pickup_ids.size() && i < state.pickup_taken.size() &&
                                i < state.pickup_kinds.size(); ++i) {
            if (state.pickup_ids[i] == id && state.pickup_taken[i] != 0u &&
                (state.pickup_kinds[i] == "key" || state.pickup_kinds[i] == "flashlight")) return true;
        }
    }
    return false;
}

bool valid_campaign_state(const CampaignMapState& state) {
    if (!safe_identifier(state.map_name) ||
        state.door_ids.size() != state.door_open_target.size() ||
        state.door_ids.size() != state.door_progress.size() ||
        state.pickup_ids.size() != state.pickup_kinds.size() ||
        state.pickup_ids.size() != state.pickup_taken.size() ||
        state.pickup_ids.size() != state.note_read.size() ||
        state.trigger_ids.size() != state.trigger_fired.size() ||
        state.scare_ids.size() != state.scare_triggered.size() ||
        state.scare_ids.size() != state.scare_pending.size() ||
        state.draft_wall_ids.size() != state.draft_wall_drawn.size() ||
        state.draft_wall_ids.size() != state.draft_wall_set.size() ||
        state.draft_wall_ids.size() != state.draft_wall_progress.size() ||
        state.door_ids.size() > 256u || state.pickup_ids.size() > 512u ||
        state.trigger_ids.size() > 512u || state.scare_ids.size() > 256u ||
        state.draft_wall_ids.size() > 32u || state.plan_order.size() > 32u ||
        state.plan_lines_in_hand < 0 || state.plan_lines_in_hand > 64 ||
        state.plan_unreachable_ticks < 0 || state.plan_unreachable_ticks > 7200 ||
        (state.plan_order.empty() && state.plan_unreachable_ticks != 0)) return false;
    const auto unique_safe = [](const std::vector<std::string>& values) {
        std::set<std::string> seen;
        for (const std::string& value : values) {
            if (!safe_identifier(value) || !seen.insert(value).second) return false;
        }
        return true;
    };
    if (!unique_safe(state.door_ids) || !unique_safe(state.pickup_ids) ||
        !unique_safe(state.trigger_ids) || !unique_safe(state.scare_ids) ||
        !unique_safe(state.draft_wall_ids)) return false;
    for (std::size_t i = 0; i < state.door_ids.size(); ++i) {
        if (state.door_open_target[i] > 1u || !std::isfinite(state.door_progress[i]) ||
            state.door_progress[i] < 0.0f || state.door_progress[i] > 1.0f) return false;
    }
    for (std::size_t i = 0; i < state.pickup_ids.size(); ++i) {
        const std::string& kind = state.pickup_kinds[i];
        if (kind != "key" && kind != "battery" && kind != "throwable" &&
            kind != "flashlight" && kind != "note" && kind != "switch") return false;
        if (state.pickup_taken[i] > 1u || state.note_read[i] > 1u ||
            (state.note_read[i] != 0u && kind != "note")) return false;
    }
    for (uint8_t fired : state.trigger_fired) if (fired > 1u) return false;
    for (std::size_t i = 0; i < state.scare_ids.size(); ++i) {
        if (state.scare_triggered[i] > 1u || state.scare_pending[i] > 1u ||
            (state.scare_triggered[i] != 0u && state.scare_pending[i] != 0u)) return false;
    }
    for (std::size_t i = 0; i < state.draft_wall_ids.size(); ++i) {
        if (state.draft_wall_drawn[i] > 1u || state.draft_wall_set[i] > 1u ||
            !std::isfinite(state.draft_wall_progress[i]) || state.draft_wall_progress[i] < 0.0f ||
            state.draft_wall_progress[i] > 1.0f ||
            (state.draft_wall_set[i] != 0u && state.draft_wall_drawn[i] == 0u)) return false;
    }
    std::set<uint8_t> seen_order;
    for (uint8_t slot : state.plan_order) {
        if (static_cast<std::size_t>(slot) >= state.draft_wall_ids.size() ||
            !seen_order.insert(slot).second || state.draft_wall_drawn[slot] == 0u ||
            state.draft_wall_set[slot] != 0u) return false;
    }
    return true;
}

}  // namespace

bool game_save_to_json(const GameState& game, std::string& output, std::string& error, bool include_checkpoint) {
    error.clear();
    if (game.failed) return fail(error, "cannot save after the player has been caught");
    if (game.noclip) return fail(error, "disable noclip before saving");
    if (game.plan.open) return fail(error, "close the plan before saving");
    if (game.pickup_taken.size() != game.map.pickups.size() ||
        game.note_read.size() != game.map.pickups.size() ||
        game.trigger_fired.size() != game.map.triggers.size() ||
        game.scare_triggered.size() != game.map.scares.size() ||
        game.scare_pending.size() != game.map.scares.size() ||
        game.world.doors.size() != game.map.doors.size() ||
        game.world.drafts.size() != game.map.draft_walls.size()) {
        return fail(error, "game state does not match its map");
    }
    if (!game.requested_level.empty()) return fail(error, "cannot save while a level transition is pending");
    if (game.plan.lines_in_hand < 0 ||
        game.plan.lines_in_hand > game.map.line_stock + static_cast<int>(game.map.draft_walls.size()) ||
        game.map.draft_walls.size() > 32u || game.map.plan_rooms.size() > 32u) {
        return fail(error, "plan stock or map dimensions are outside safe limits");
    }
    const uint32_t valid_rooms = game.map.plan_rooms.size() >= 32u ? 0xffffffffu :
        (game.map.plan_rooms.empty() ? 0u : (uint32_t{1} << game.map.plan_rooms.size()) - 1u);
    if ((game.plan.visited_rooms & ~valid_rooms) != 0u) {
        return fail(error, "plan visitation references a missing room");
    }
    std::set<uint8_t> plan_order;
    for (uint8_t slot : game.plan.order) {
        if (static_cast<std::size_t>(slot) >= game.map.draft_walls.size() ||
            !plan_order.insert(slot).second ||
            game.map.draft_walls[slot].kind != "pencil" ||
            !game.world.drafts[slot].drawn || game.world.drafts[slot].set) {
            return fail(error, "plan order references an invalid editable line");
        }
        const std::string& pair_id = game.map.draft_walls[slot].pair;
        if (!pair_id.empty()) {
            for (uint8_t previous : plan_order) {
                if (previous != slot && game.map.draft_walls[previous].id == pair_id) {
                    return fail(error, "plan order contains both halves of a paired line");
                }
            }
        }
    }
    if (game.plan.lines_in_hand + static_cast<int>(game.plan.order.size()) != game.map.line_stock) {
        return fail(error, "plan line stock does not match the editable drawn lines");
    }
    for (std::size_t i = 0; i < game.map.draft_walls.size(); ++i) {
        const DraftWallState& state = game.world.drafts[i];
        if (!std::isfinite(state.progress) || state.progress < 0.0f || state.progress > 1.0f ||
            state.drawn != game.map.draft_walls[i].drawn || state.set != game.map.draft_walls[i].set ||
            (state.set && (!state.drawn || game.map.draft_walls[i].kind != "pencil"))) {
            return fail(error, "draft-wall runtime state does not match the map");
        }
    }
    if (game.inventory.size() > 1024u || game.level_states.size() > 32u || game.campaign_flags.size() > 1024u) {
        return fail(error, "campaign contains too many saved levels or progress flags");
    }
    std::set<std::string> saved_level_names;
    for (const CampaignMapState& state : game.level_states) {
        if (!valid_campaign_state(state) || state.map_name == game.map.name ||
            !saved_level_names.insert(state.map_name).second) {
            return fail(error, "campaign map state is invalid or duplicated");
        }
    }
    std::set<std::string> progress_flags;
    for (const std::string& flag : game.campaign_flags) {
        if (!safe_identifier(flag) || !progress_flags.insert(flag).second) {
            return fail(error, "campaign flags contain an invalid or duplicate identifier");
        }
    }
    if (game.story_queue.size() > 64u ||
        (game.message == GameMessage::StoryLine &&
         (game.story_queue.empty() || game.message_ticks <= 0 ||
          game.message_ticks > game.story_queue.front().duration_ticks))) {
        return fail(error, "story queue or active line timer is outside safe limits");
    }
    for (const QueuedStoryLine& line : game.story_queue) {
        const int start_cue = static_cast<int>(line.cue_on_start);
        const int finish_cue = static_cast<int>(line.cue_on_finish);
        if (line.text_key.empty() || game.map.strings.find(line.text_key) == game.map.strings.end() ||
            line.duration_ticks < 30 || line.duration_ticks > 720 ||
            (!line.sets_flag_after.empty() && !safe_identifier(line.sets_flag_after)) ||
            start_cue < 0 || start_cue > static_cast<int>(SoundCue::Count) ||
            finish_cue < 0 || finish_cue > static_cast<int>(SoundCue::Count)) {
            return fail(error, "story queue contains an invalid line, flag or audio cue");
        }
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
        game.noise_cursor > game.noise_log.written || game.plan.unreachable_ticks < 0 ||
        game.plan.unreachable_ticks > static_cast<int>(std::ceil(game.map.smudge_seconds * 60.0f)) ||
        (game.enemy.active && !game.map.has_enemy) ||
        game.additional_enemies.size() != (game.map.enemies.empty() ? 0u : game.map.enemies.size() - 1u) ||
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
    for (std::size_t i = 0; i < game.additional_enemies.size(); ++i) {
        const EnemyState& enemy = game.additional_enemies[i];
        const std::size_t definition_index = i + 1u;
        const bool may_be_dormant = definition_index < game.map.enemies.size() &&
            !game.map.enemies[definition_index].wake_flag.empty() &&
            !game_has_flag(game, game.map.enemies[definition_index].wake_flag);
        if ((!enemy.active && !may_be_dormant) ||
            (enemy.active && world_player_overlaps(game.world, enemy.pos, kNavAgentHalfExtent))) {
            return fail(error, "additional enemy is inactive without a wake flag or overlaps a collider");
        }
    }
    std::set<std::string> owned_items;
    for (const std::string& item : game.inventory) {
        if (item.empty() || !owned_items.insert(item).second) {
            return fail(error, "inventory contains an invalid or duplicate item");
        }
        if (!campaign_item_collected(game, item)) {
            return fail(error, "inventory references an unknown or uncollected campaign item");
        }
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
    bool flashlight_in_campaign = false;
    for (std::size_t i = 0; i < game.map.pickups.size(); ++i) {
        flashlight_in_campaign = flashlight_in_campaign ||
            (game.map.pickups[i].kind == "flashlight" && game.pickup_taken[i] != 0u &&
             owned_items.find(game.map.pickups[i].id) != owned_items.end());
    }
    for (const CampaignMapState& state : game.level_states) {
        for (std::size_t i = 0; i < state.pickup_ids.size(); ++i) {
            flashlight_in_campaign = flashlight_in_campaign ||
                (state.pickup_kinds[i] == "flashlight" && state.pickup_taken[i] != 0u &&
                 owned_items.find(state.pickup_ids[i]) != owned_items.end());
        }
    }
    if (game.flashlight_owned != flashlight_in_campaign) {
        return fail(error, "flashlight ownership does not match the collected campaign item");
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
    out += "  \"checkpoint\": ";
    if (include_checkpoint && game.checkpoint.has_value()) {
        const std::string& snapshot = game.checkpoint->snapshot_json;
        JsonValue checkpoint_root;
        std::string checkpoint_error;
        if (snapshot.empty() || snapshot.size() > kMaxSaveBytes ||
            !json_parse(snapshot, checkpoint_root, checkpoint_error) || !checkpoint_root.is_object()) {
            return fail(error, "checkpoint snapshot is missing or invalid");
        }
        const JsonValue* checkpoint_version = checkpoint_root.member("version");
        const JsonValue* checkpoint_map = checkpoint_root.member("map_name");
        const JsonValue* checkpoint_signature = checkpoint_root.member("map_signature");
        const JsonValue* nested_checkpoint = checkpoint_root.member("checkpoint");
        if (checkpoint_version == nullptr || !checkpoint_version->is_number() ||
            checkpoint_version->number != static_cast<double>(kSaveGameVersion) ||
            checkpoint_map == nullptr || !checkpoint_map->is_string() || checkpoint_map->text != game.map.name ||
            checkpoint_signature == nullptr || !checkpoint_signature->is_number() ||
            checkpoint_signature->number != static_cast<double>(map_signature(game.map)) ||
            nested_checkpoint == nullptr || !nested_checkpoint->is_null()) {
            return fail(error, "checkpoint snapshot does not match the current map or save version");
        }
        out += json_string(snapshot);
    } else {
        out += "null";
    }
    out += ",\n";
    out += std::string("  \"flashlight_owned\": ") + (game.flashlight_owned ? "true" : "false") + ",\n";
    out += "  \"campaign_flags\": [";
    for (std::size_t i = 0; i < game.campaign_flags.size(); ++i) {
        if (i != 0u) out += ",";
        out += json_string(game.campaign_flags[i]);
    }
    out += "],\n  \"story_queue\": [";
    for (std::size_t i = 0; i < game.story_queue.size(); ++i) {
        if (i != 0u) out += ",";
        const QueuedStoryLine& line = game.story_queue[i];
        out += "{\"text_key\":" + json_string(line.text_key) +
               ",\"duration_ticks\":" + std::to_string(line.duration_ticks) +
               ",\"sets_flag_after\":" + json_string(line.sets_flag_after) +
               ",\"cue_on_start\":" + std::to_string(static_cast<int>(line.cue_on_start)) +
               ",\"cue_on_finish\":" + std::to_string(static_cast<int>(line.cue_on_finish)) + "}";
    }
    out += "],\n  \"story_message_ticks\": " +
           std::to_string(game.message == GameMessage::StoryLine ? game.message_ticks : 0) +
           ",\n  \"level_states\": [";
    for (std::size_t i = 0; i < game.level_states.size(); ++i) {
        if (i != 0u) out += ",";
        const CampaignMapState& state = game.level_states[i];
        out += "{\"map_name\":" + json_string(state.map_name) + ",\"doors\":[";
        for (std::size_t j = 0; j < state.door_ids.size(); ++j) {
            if (j != 0u) out += ",";
            out += "{\"id\":" + json_string(state.door_ids[j]) +
                   ",\"open_target\":" + std::string(state.door_open_target[j] != 0u ? "true" : "false") +
                   ",\"progress\":" + float_text(state.door_progress[j]) + "}";
        }
        out += "],\"pickups\":[";
        for (std::size_t j = 0; j < state.pickup_ids.size(); ++j) {
            if (j != 0u) out += ",";
            out += "{\"id\":" + json_string(state.pickup_ids[j]) +
                   ",\"kind\":" + json_string(state.pickup_kinds[j]) +
                   ",\"taken\":" + std::string(state.pickup_taken[j] != 0u ? "true" : "false") +
                   ",\"read\":" + std::string(state.note_read[j] != 0u ? "true" : "false") + "}";
        }
        out += "],\"triggers\":[";
        for (std::size_t j = 0; j < state.trigger_ids.size(); ++j) {
            if (j != 0u) out += ",";
            out += "{\"id\":" + json_string(state.trigger_ids[j]) +
                   ",\"fired\":" + std::string(state.trigger_fired[j] != 0u ? "true" : "false") + "}";
        }
        out += "],\"scares\":[";
        for (std::size_t j = 0; j < state.scare_ids.size(); ++j) {
            if (j != 0u) out += ",";
            out += "{\"id\":" + json_string(state.scare_ids[j]) +
                   ",\"triggered\":" + std::string(state.scare_triggered[j] != 0u ? "true" : "false") +
                   ",\"pending\":" + std::string(state.scare_pending[j] != 0u ? "true" : "false") + "}";
        }
        out += "],\"draft_walls\":[";
        for (std::size_t j = 0; j < state.draft_wall_ids.size(); ++j) {
            if (j != 0u) out += ",";
            out += "{\"id\":" + json_string(state.draft_wall_ids[j]) +
                   ",\"drawn\":" + std::string(state.draft_wall_drawn[j] != 0u ? "true" : "false") +
                   ",\"set\":" + std::string(state.draft_wall_set[j] != 0u ? "true" : "false") +
                   ",\"progress\":" + float_text(state.draft_wall_progress[j]) + "}";
        }
        out += "],\"plan_lines_in_hand\":" + std::to_string(state.plan_lines_in_hand) +
               ",\"plan_visited_rooms\":" + std::to_string(state.plan_visited_rooms) +
               ",\"plan_unreachable_ticks\":" + std::to_string(state.plan_unreachable_ticks) +
               ",\"plan_order\":[";
        for (std::size_t j = 0; j < state.plan_order.size(); ++j) {
            if (j != 0u) out += ",";
            out += std::to_string(state.plan_order[j]);
        }
        out += "]}";
    }
    out += "],\n";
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

    out += "  \"draft_walls\": [";
    for (std::size_t i = 0; i < game.map.draft_walls.size(); ++i) {
        if (i != 0u) out += ",";
        const MapDraftWall& authored = game.map.draft_walls[i];
        const DraftWallState& state = game.world.drafts[i];
        out += "{\"id\":" + json_string(authored.id) +
               ",\"drawn\":" + std::string(state.drawn ? "true" : "false") +
               ",\"set\":" + std::string(state.set ? "true" : "false") +
               ",\"progress\":" + float_text(state.progress) + "}";
    }
    out += "],\n";
    out += "  \"plan\": {\"lines_in_hand\":" + std::to_string(game.plan.lines_in_hand) +
           ",\"visited_rooms\":" + std::to_string(game.plan.visited_rooms) +
           ",\"unreachable_ticks\":" + std::to_string(game.plan.unreachable_ticks) + ",\"order\":[";
    for (std::size_t i = 0; i < game.plan.order.size(); ++i) {
        if (i != 0u) out += ",";
        out += std::to_string(game.plan.order[i]);
    }
    out += "]},\n";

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
    out += "  \"additional_enemies\": [";
    for (std::size_t i = 0; i < game.additional_enemies.size(); ++i) {
        if (i != 0u) out += ",";
        if (!append_enemy_json(game.additional_enemies[i], out, error, true)) return false;
    }
    out += "],\n";
    out += "  \"noise_cursor\": " + std::to_string(game.noise_cursor) + ",\n";
    out += "  \"noise_log\": {\"written\":" + std::to_string(game.noise_log.written) + ",\"events\":[";
    for (uint32_t i = 0; i < kNoiseLogCapacity; ++i) {
        if (i != 0u) out += ",";
        const NoiseEvent& event = game.noise_log.events[i];
        const int kind = static_cast<int>(event.kind);
        if (kind < 0 || kind > static_cast<int>(NoiseKind::Pencil) || !std::isfinite(event.pos.x) || !std::isfinite(event.pos.y) ||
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
                         GameState& out, std::string& error, bool allow_checkpointless) {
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

    if (!read_bool(root, "flashlight_owned", restored.flashlight_owned, error)) return false;
    const JsonValue* campaign_flags = member(root, "campaign_flags", error);
    if (campaign_flags == nullptr || !campaign_flags->is_array() || campaign_flags->items.size() > 1024u) {
        return fail(error, "campaign_flags must be an array of at most 1024 entries");
    }
    std::set<std::string> loaded_flags;
    for (const JsonValue& item : campaign_flags->items) {
        if (!item.is_string() || !safe_identifier(item.text) || !loaded_flags.insert(item.text).second) {
            return fail(error, "campaign_flags contains an invalid or duplicate identifier");
        }
        restored.campaign_flags.push_back(item.text);
    }

    int64_t story_message_ticks = 0;
    const JsonValue* story_queue = member(root, "story_queue", error);
    if (story_queue == nullptr || !story_queue->is_array() || story_queue->items.size() > 64u ||
        !read_integer(root, "story_message_ticks", 0, 720, story_message_ticks, error)) {
        return fail(error, "story_queue or story_message_ticks is invalid");
    }
    for (const JsonValue& item : story_queue->items) {
        if (!item.is_object()) return fail(error, "story queue entries must be objects");
        QueuedStoryLine line;
        int64_t duration = 0, cue_start = 0, cue_finish = 0;
        if (!read_string(item, "text_key", line.text_key, error) ||
            !read_string(item, "sets_flag_after", line.sets_flag_after, error) ||
            !read_integer(item, "duration_ticks", 30, 720, duration, error) ||
            !read_integer(item, "cue_on_start", 0, static_cast<int64_t>(SoundCue::Count), cue_start, error) ||
            !read_integer(item, "cue_on_finish", 0, static_cast<int64_t>(SoundCue::Count), cue_finish, error)) {
            return false;
        }
        if (map.strings.find(line.text_key) == map.strings.end() ||
            (!line.sets_flag_after.empty() && !safe_identifier(line.sets_flag_after))) {
            return fail(error, "story queue references a missing text key or invalid flag");
        }
        line.duration_ticks = static_cast<int>(duration);
        line.cue_on_start = static_cast<SoundCue>(cue_start);
        line.cue_on_finish = static_cast<SoundCue>(cue_finish);
        restored.story_queue.push_back(std::move(line));
    }
    if ((restored.story_queue.empty() && story_message_ticks != 0) ||
        (!restored.story_queue.empty() && story_message_ticks > restored.story_queue.front().duration_ticks)) {
        return fail(error, "active story timer does not match the queued line");
    }

    const JsonValue* level_states = member(root, "level_states", error);
    if (level_states == nullptr || !level_states->is_array() || level_states->items.size() > 32u) {
        return fail(error, "level_states must be an array of at most 32 entries");
    }
    std::set<std::string> loaded_level_names;
    for (const JsonValue& item : level_states->items) {
        if (!item.is_object()) return fail(error, "campaign level state must be an object");
        CampaignMapState state;
        if (!read_string(item, "map_name", state.map_name, error) ||
            !safe_identifier(state.map_name) || state.map_name == map.name ||
            !loaded_level_names.insert(state.map_name).second) {
            return fail(error, "campaign level name is invalid, duplicated or matches the current map");
        }
        const JsonValue* state_doors = member(item, "doors", error);
        const JsonValue* state_pickups = member(item, "pickups", error);
        const JsonValue* state_triggers = member(item, "triggers", error);
        const JsonValue* state_scares = member(item, "scares", error);
        const JsonValue* state_draft_walls = member(item, "draft_walls", error);
        int64_t plan_lines_in_hand = 0;
        int64_t plan_visited_rooms = 0;
        int64_t plan_unreachable_ticks = 0;
        if (!read_integer(item, "plan_lines_in_hand", 0, 64, plan_lines_in_hand, error) ||
            !read_integer(item, "plan_visited_rooms", 0, std::numeric_limits<uint32_t>::max(),
                          plan_visited_rooms, error) ||
            !read_integer(item, "plan_unreachable_ticks", 0, 7200, plan_unreachable_ticks, error)) return false;
        const JsonValue* state_plan_order = member(item, "plan_order", error);
        if (state_doors == nullptr || !state_doors->is_array() || state_doors->items.size() > 256u ||
            state_pickups == nullptr || !state_pickups->is_array() || state_pickups->items.size() > 512u ||
            state_triggers == nullptr || !state_triggers->is_array() || state_triggers->items.size() > 512u ||
            state_scares == nullptr || !state_scares->is_array() || state_scares->items.size() > 256u ||
            state_draft_walls == nullptr || !state_draft_walls->is_array() ||
            state_draft_walls->items.size() > 32u ||
            state_plan_order == nullptr || !state_plan_order->is_array() ||
            state_plan_order->items.size() > 32u) {
            return fail(error, "campaign level state contains an invalid collection size");
        }
        for (const JsonValue& entry : state_doors->items) {
            std::string id;
            bool open = false;
            float progress = 0.0f;
            if (!entry.is_object() || !read_string(entry, "id", id, error) ||
                !read_bool(entry, "open_target", open, error) || !read_number(entry, "progress", progress, error)) {
                return false;
            }
            state.door_ids.push_back(id);
            state.door_open_target.push_back(open ? 1u : 0u);
            state.door_progress.push_back(progress);
        }
        for (const JsonValue& entry : state_pickups->items) {
            std::string id;
            std::string kind;
            bool taken = false;
            bool read = false;
            if (!entry.is_object() || !read_string(entry, "id", id, error) ||
                !read_string(entry, "kind", kind, error) || !read_bool(entry, "taken", taken, error) ||
                !read_bool(entry, "read", read, error)) {
                return false;
            }
            state.pickup_ids.push_back(id);
            state.pickup_kinds.push_back(kind);
            state.pickup_taken.push_back(taken ? 1u : 0u);
            state.note_read.push_back(read ? 1u : 0u);
        }
        for (const JsonValue& entry : state_triggers->items) {
            std::string id;
            bool fired = false;
            if (!entry.is_object() || !read_string(entry, "id", id, error) ||
                !read_bool(entry, "fired", fired, error)) {
                return false;
            }
            state.trigger_ids.push_back(id);
            state.trigger_fired.push_back(fired ? 1u : 0u);
        }
        for (const JsonValue& entry : state_scares->items) {
            std::string id;
            bool triggered = false;
            bool pending = false;
            if (!entry.is_object() || !read_string(entry, "id", id, error) ||
                !read_bool(entry, "triggered", triggered, error) ||
                !read_bool(entry, "pending", pending, error)) {
                return false;
            }
            state.scare_ids.push_back(id);
            state.scare_triggered.push_back(triggered ? 1u : 0u);
            state.scare_pending.push_back(pending ? 1u : 0u);
        }
        for (const JsonValue& entry : state_draft_walls->items) {
            std::string id;
            bool drawn = false;
            bool set = false;
            float progress = 0.0f;
            if (!entry.is_object() || !read_string(entry, "id", id, error) ||
                !read_bool(entry, "drawn", drawn, error) ||
                !read_bool(entry, "set", set, error) ||
                !read_number(entry, "progress", progress, error)) return false;
            state.draft_wall_ids.push_back(id);
            state.draft_wall_drawn.push_back(drawn ? 1u : 0u);
            state.draft_wall_set.push_back(set ? 1u : 0u);
            state.draft_wall_progress.push_back(progress);
        }
        state.plan_lines_in_hand = static_cast<int>(plan_lines_in_hand);
        state.plan_visited_rooms = static_cast<uint32_t>(plan_visited_rooms);
        state.plan_unreachable_ticks = static_cast<int>(plan_unreachable_ticks);
        for (const JsonValue& entry : state_plan_order->items) {
            if (!entry.is_number() || !std::isfinite(entry.number) ||
                std::floor(entry.number) != entry.number || entry.number < 0.0 || entry.number > 31.0) {
                return fail(error, "campaign plan order entries must be slot indices");
            }
            state.plan_order.push_back(static_cast<uint8_t>(entry.number));
        }
        if (!valid_campaign_state(state)) {
            return fail(error, "campaign level state contains invalid or incompatible values");
        }
        restored.level_states.push_back(std::move(state));
    }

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

    const JsonValue* draft_walls = member(root, "draft_walls", error);
    if (draft_walls == nullptr || !draft_walls->is_array() ||
        draft_walls->items.size() != map.draft_walls.size()) {
        return fail(error, "saved draft-wall list does not match the current map");
    }
    for (std::size_t i = 0; i < draft_walls->items.size(); ++i) {
        const JsonValue& item = draft_walls->items[i];
        std::string id;
        bool drawn = false;
        bool set = false;
        float progress = 0.0f;
        const MapDraftWall& authored_base = map.draft_walls[i];
        if (!item.is_object() || !read_string(item, "id", id, error) ||
            !read_bool(item, "drawn", drawn, error) || !read_bool(item, "set", set, error) ||
            !read_number(item, "progress", progress, error)) return false;
        if (id != authored_base.id || progress < 0.0f || progress > 1.0f ||
            (set && (!authored_base.set || authored_base.kind != "pencil" || !drawn))) {
            return fail(error, "saved draft-wall state is incompatible with the current map");
        }
        MapDraftWall& restored_authored = restored.map.draft_walls[i];
        DraftWallState& state = restored.world.drafts[i];
        restored_authored.drawn = drawn;
        restored_authored.set = set;
        state.drawn = drawn;
        state.set = set;
        state.progress = progress;
        state.prev_progress = progress;
    }

    const JsonValue* plan = member(root, "plan", error);
    if (plan == nullptr || !plan->is_object()) return fail(error, "plan state must be an object");
    int64_t lines_in_hand = 0;
    int64_t visited_rooms = 0;
    int64_t unreachable_ticks = 0;
    if (!read_integer(*plan, "unreachable_ticks", 0,
                      std::max<int64_t>(30, static_cast<int64_t>(std::ceil(map.smudge_seconds * 60.0f))),
                      unreachable_ticks, error) ||
        !read_integer(*plan, "lines_in_hand", 0,
                      map.line_stock + static_cast<int64_t>(map.draft_walls.size()),
                      lines_in_hand, error) ||
        !read_integer(*plan, "visited_rooms", 0, std::numeric_limits<uint32_t>::max(),
                      visited_rooms, error)) return false;
    const JsonValue* order = member(*plan, "order", error);
    if (order == nullptr || !order->is_array() || order->items.size() > map.draft_walls.size()) {
        return fail(error, "plan order does not match draft-wall slots");
    }
    // game_start already listed the authored pencil walls; the save replaces that list.
    restored.plan.order.clear();
    std::set<uint8_t> plan_order_seen;
    for (const JsonValue& item : order->items) {
        if (!item.is_number() || !std::isfinite(item.number) ||
            std::floor(item.number) != item.number || item.number < 0.0 ||
            item.number >= static_cast<double>(map.draft_walls.size())) {
            return fail(error, "plan order contains an invalid draft-wall index");
        }
        const uint8_t slot = static_cast<uint8_t>(item.number);
        const std::string& pair_id = map.draft_walls[slot].pair;
        bool paired_ordered = false;
        if (!pair_id.empty()) {
            for (uint8_t previous : plan_order_seen) {
                if (map.draft_walls[previous].id == pair_id) paired_ordered = true;
            }
        }
        if (!plan_order_seen.insert(slot).second || paired_ordered ||
            map.draft_walls[slot].kind != "pencil" ||
            !restored.world.drafts[slot].drawn || restored.world.drafts[slot].set) {
            return fail(error, "plan order references a duplicate, paired duplicate or non-editable draft wall");
        }
        restored.plan.order.push_back(slot);
    }
    const uint32_t valid_rooms = map.plan_rooms.size() >= 32u ? 0xffffffffu :
        (map.plan_rooms.empty() ? 0u : (uint32_t{1} << map.plan_rooms.size()) - 1u);
    if ((static_cast<uint32_t>(visited_rooms) & ~valid_rooms) != 0u ||
        lines_in_hand + static_cast<int64_t>(restored.plan.order.size()) != map.line_stock) {
        return fail(error, "saved plan stock or visitation does not match the current map");
    }
    restored.plan.lines_in_hand = static_cast<int>(lines_in_hand);
    restored.plan.visited_rooms = static_cast<uint32_t>(visited_rooms);
    restored.plan.unreachable_ticks = static_cast<int>(unreachable_ticks);
    restored.plan.open = false;
    restored.plan.cursor = -1;
    restored.plan.last_result = PlanResult::None;
    world_rebuild_nav(restored.world);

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
    if (inventory == nullptr || !inventory->is_array() || inventory->items.size() > 1024u) {
        return fail(error, "inventory has an invalid array size");
    }
    std::set<std::string> items;
    for (const JsonValue& item : inventory->items) {
        if (!item.is_string() || item.text.empty() || !items.insert(item.text).second) {
            return fail(error, "inventory contains an invalid or duplicate item");
        }
        if (!campaign_item_collected(restored, item.text)) {
            return fail(error, "inventory references an unknown or uncollected campaign item");
        }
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
    bool flashlight_in_campaign = false;
    for (std::size_t i = 0; i < map.pickups.size(); ++i) {
        flashlight_in_campaign = flashlight_in_campaign ||
            (map.pickups[i].kind == "flashlight" && restored.pickup_taken[i] != 0u &&
             game_has_item(restored, map.pickups[i].id));
    }
    for (const CampaignMapState& state : restored.level_states) {
        for (std::size_t i = 0; i < state.pickup_ids.size(); ++i) {
            flashlight_in_campaign = flashlight_in_campaign ||
                (state.pickup_kinds[i] == "flashlight" && state.pickup_taken[i] != 0u &&
                 game_has_item(restored, state.pickup_ids[i]));
        }
    }
    if (restored.flashlight_owned != flashlight_in_campaign) {
        return fail(error, "flashlight ownership does not match the collected campaign item");
    }

    std::set<std::string> reachable_flags(restored.campaign_flags.begin(), restored.campaign_flags.end());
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
            // Multi-line story triggers complete only after their queued dialogue.
            // The final line records sets_flag in campaign_flags when it actually ends.
            if (trigger.lines.empty() && !trigger.sets_flag.empty()) reachable_flags.insert(trigger.sets_flag);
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
    world_rebuild_nav(restored.world);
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

    // game_start left wake-flag enemies dormant; apply the restored flags first.
    game_sync_enemy_wake(restored, config);
    const JsonValue* enemy = member(root, "enemy", error);
    if (enemy == nullptr || !enemy->is_object() || !read_enemy(*enemy, restored.enemy, error)) return false;
    const JsonValue* additional_enemies = member(root, "additional_enemies", error);
    if (additional_enemies == nullptr || !additional_enemies->is_array() ||
        additional_enemies->items.size() != restored.additional_enemies.size()) {
        return fail(error, "saved additional enemy list does not match the current map");
    }
    for (std::size_t i = 0; i < additional_enemies->items.size(); ++i) {
        if (!additional_enemies->items[i].is_object() ||
            !read_enemy(additional_enemies->items[i], restored.additional_enemies[i], error)) return false;
    }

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
        if (!item.is_object() || !read_integer(item, "kind", 0, static_cast<int>(NoiseKind::Pencil), kind, error) ||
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
    restored.message = story_message_ticks > 0 ? GameMessage::StoryLine : GameMessage::None;
    restored.message_ticks = static_cast<int>(story_message_ticks);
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

    const JsonValue* checkpoint_value = root.member("checkpoint");
    if (checkpoint_value == nullptr || checkpoint_value->is_null()) {
        if (!allow_checkpointless) return fail(error, "save is missing its death checkpoint");
        restored.checkpoint.reset();
    } else if (checkpoint_value->is_string() && checkpoint_value->text.size() <= kMaxSaveBytes) {
        if (allow_checkpointless) return fail(error, "checkpoint snapshot must not contain a nested checkpoint");
        GameState checkpoint_state;
        std::string checkpoint_error;
        if (!game_load_from_json(checkpoint_value->text, map, config, checkpoint_state,
                                 checkpoint_error, true)) {
            return fail(error, "saved checkpoint is invalid: " + checkpoint_error);
        }
        GameCheckpoint checkpoint;
        checkpoint.floor = campaign_capture_map(checkpoint_state);
        checkpoint.others = checkpoint_state.level_states;
        checkpoint.inventory = checkpoint_state.inventory;
        checkpoint.flags = checkpoint_state.campaign_flags;
        checkpoint.batteries = checkpoint_state.batteries;
        checkpoint.throwables = checkpoint_state.throwables;
        checkpoint.flashlight_owned = checkpoint_state.flashlight_owned;
        checkpoint.battery = checkpoint_state.player.battery;
        checkpoint.pos = checkpoint_state.player.pos;
        checkpoint.yaw = checkpoint_state.player.yaw_degrees;
        checkpoint.snapshot_json = checkpoint_value->text;
        restored.checkpoint = std::move(checkpoint);
    } else {
        return fail(error, "save checkpoint must be a JSON string or null");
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
