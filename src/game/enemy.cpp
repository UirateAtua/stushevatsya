#include "game/enemy.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>

namespace sb {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kRadToDeg = 180.0f / kPi;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kTickSeconds = 1.0f / 60.0f;

float wrap_yaw(float yaw) {
    yaw = std::fmod(yaw, 360.0f);
    if (yaw < 0.0f) yaw += 360.0f;
    return yaw;
}

float angle_delta_degrees(float target, float current) {
    float d = std::fmod(target - current + 540.0f, 360.0f) - 180.0f;
    if (d < -180.0f) d += 360.0f;
    return d;
}

float distance_xz(Vec3 a, Vec3 b) {
    const float dx = a.x - b.x;
    const float dz = a.z - b.z;
    return std::sqrt(dx * dx + dz * dz);
}

float distance_to_box_xz(Vec3 pos, const Aabb& box) {
    const float dx = std::max(box.min[0] - pos.x, std::max(0.0f, pos.x - box.max[0]));
    const float dz = std::max(box.min[2] - pos.z, std::max(0.0f, pos.z - box.max[2]));
    return std::sqrt(dx * dx + dz * dz);
}

float current_sight_range(const EnemyState& enemy, const EnemyConfig& config,
                          const PlayerVisibility& visibility) {
    float range = config.sight_range;
    if (enemy.alert_timer > 0.0f) range *= config.alert_sight_multiplier;
    if (!visibility.light_on) range *= config.dark_visibility;
    return range;
}

bool can_see_player(const World& world, const EnemyState& enemy, Vec3 player_pos, const EnemyConfig& config,
                    const PlayerVisibility& visibility) {
    // A hidden player is invisible even at arm's length: the nook's geometry
    // covers them. Only the chase-mode find rule below can still reach them.
    if (visibility.hidden) return false;
    const Vec3 eye{enemy.pos.x, enemy.pos.y + 1.35f, enemy.pos.z};
    const Vec3 target{player_pos.x, player_pos.y + (visibility.crouched ? 0.75f : 1.10f), player_pos.z};
    const Vec3 delta{target.x - eye.x, target.y - eye.y, target.z - eye.z};
    const float distance = vec3_length(delta);
    if (!(distance > 1e-4f) || distance > current_sight_range(enemy, config, visibility)) return false;
    const float flat = std::sqrt(delta.x * delta.x + delta.z * delta.z);
    const float yaw_rad = enemy.yaw_degrees * kDegToRad;
    const float forward_x = std::sin(yaw_rad);
    const float forward_z = -std::cos(yaw_rad);
    const float dot = flat > 1e-4f ? (delta.x * forward_x + delta.z * forward_z) / flat : 1.0f;
    const float cos_half = std::cos(config.sight_half_angle_degrees * kDegToRad);
    if (flat > config.close_sense_distance && dot < cos_half) return false;
    RayHit hit;
    world_raycast(world, eye, delta, distance, hit);
    if (hit.hit && hit.distance < distance - 0.05f) return false;
    return true;
}

void clear_path(EnemyState& enemy) {
    enemy.path.clear();
    enemy.path_index = 0;
    enemy.repath_timer = 0.0f;
}

void enter_investigate(EnemyState& enemy, Vec3 pos) {
    enemy.hide_target = -1;
    enemy.mode = EnemyMode::Investigate;
    enemy.target = Vec3{pos.x, 0.0f, pos.z};
    enemy.last_known = enemy.target;
    enemy.target_active = true;
    enemy.pause_timer = 0.0f;
    enemy.search_timer = 0.0f;
    enemy.lose_sight_timer = 0.0f;
    clear_path(enemy);
}

void enter_search(EnemyState& enemy, const EnemyConfig& config) {
    enemy.hide_target = -1;
    enemy.hides_considered = 0;
    enemy.mode = EnemyMode::Search;
    enemy.search_timer = config.search_duration;
    enemy.target_active = false;
    enemy.pause_timer = 0.0f;
    enemy.lose_sight_timer = 0.0f;
    enemy.search_visited.clear();
    enemy.search_visited.push_back(enemy.last_known);
    clear_path(enemy);
}

void enter_patrol(EnemyState& enemy) {
    enemy.hide_target = -1;
    enemy.mode = EnemyMode::Patrol;
    enemy.target_active = false;
    enemy.pause_timer = 0.0f;
    enemy.search_timer = 0.0f;
    enemy.lose_sight_timer = 0.0f;
    enemy.sight_memory_timer = 0.0f;
    enemy.noise_memory_timer = 0.0f;
    enemy.noise_confidence = 0.0f;
    enemy.search_visited.clear();
    clear_path(enemy);
}

void enter_chase(EnemyState& enemy, Vec3 player_pos) {
    enemy.hide_target = -1;
    enemy.mode = EnemyMode::Chase;
    enemy.target = Vec3{player_pos.x, 0.0f, player_pos.z};
    enemy.last_known = enemy.target;
    enemy.target_active = true;
    enemy.pause_timer = 0.0f;
    enemy.search_timer = 0.0f;
    enemy.lose_sight_timer = 0.0f;
    enemy.noise_memory_timer = 0.0f;
    enemy.noise_confidence = 0.0f;
    clear_path(enemy);
}

void patrol_away_from_last_known(EnemyState& enemy, const World& world) {
    if (enemy.patrol.empty()) return;
    const int count = static_cast<int>(enemy.patrol.size());
    int best = -1;
    float best_distance = -1.0f;
    std::vector<Vec3> path;
    for (int i = 0; i < count; ++i) {
        const MapEnemyPoint& point = enemy.patrol[static_cast<std::size_t>(i)];
        const Vec3 candidate{point.pos[0], 0.0f, point.pos[1]};
        if (!world_find_path(world, enemy.pos, candidate, path)) continue;
        const float distance = distance_xz(candidate, enemy.last_known);
        if (distance > best_distance) { best_distance = distance; best = i; }
    }
    if (best >= 0) enemy.patrol_index = (best + count - 1) % count;
    enemy.target_active = false;
    clear_path(enemy);
    enemy.quiet_timer = 0.0f;
}

void patrol_near_player(EnemyState& enemy, const World& world, Vec3 player_pos) {
    if (enemy.patrol.empty()) return;
    const int count = static_cast<int>(enemy.patrol.size());
    int best = -1;
    float best_distance = std::numeric_limits<float>::infinity();
    std::vector<Vec3> path;
    for (int i = 0; i < count; ++i) {
        const MapEnemyPoint& point = enemy.patrol[static_cast<std::size_t>(i)];
        const Vec3 candidate{point.pos[0], 0.0f, point.pos[1]};
        if (!world_find_path(world, enemy.pos, candidate, path)) continue;
        const float distance = distance_xz(candidate, player_pos);
        if (distance < best_distance) { best_distance = distance; best = i; }
    }
    if (best >= 0) {
        enemy.patrol_index = (best + count - 1) % count;
        enemy.target_active = false;
        clear_path(enemy);
    }
    enemy.quiet_timer = 0.0f;
}

// Extrapolate the player's escape, falling back to where they were last seen.
Vec3 predict_escape(const EnemyState& enemy, const World& world, const EnemyConfig& config) {
    const Vec3 guess{enemy.last_known.x + enemy.last_seen_velocity.x * config.prediction_seconds, 0.0f,
                     enemy.last_known.z + enemy.last_seen_velocity.z * config.prediction_seconds};
    std::vector<Vec3> path;
    if (world_find_path(world, enemy.pos, guess, path) && !path.empty() && distance_xz(path.back(), guess) < 0.75f) {
        return path.back();
    }
    return enemy.last_known;
}

void choose_next_patrol(EnemyState& enemy) {
    if (enemy.patrol.empty()) return;
    const int count = static_cast<int>(enemy.patrol.size());
    enemy.patrol_index = (enemy.patrol_index + 1) % count;
    const MapEnemyPoint& point = enemy.patrol[static_cast<std::size_t>(enemy.patrol_index)];
    enemy.target = Vec3{point.pos[0], 0.0f, point.pos[1]};
    enemy.target_active = true;
    enemy.repath_timer = 0.0f;
    enemy.path.clear();
    enemy.path_index = 0;
}

float noise_weight(NoiseKind kind) {
    switch (kind) {
        case NoiseKind::Footstep: return 0.82f;
        case NoiseKind::Sprint: return 1.25f;
        case NoiseKind::DoorSlide: return 1.0f;
        case NoiseKind::DoorClunk: return 1.18f;
        case NoiseKind::Flashlight: return 0.58f;
        case NoiseKind::Scare: return 1.42f;
        case NoiseKind::Impact: return 1.3f;
        case NoiseKind::Pencil: return 1.35f;
        case NoiseKind::Phone: return 1.4f;
    }
    return 0.75f;
}

float clamp_unit(float value) {
    return std::max(0.0f, std::min(1.0f, value));
}

void choose_search_point(EnemyState& enemy, const World& world, Rng& rng, const EnemyConfig& config) {
    float best_score = -1.0f;
    Vec3 best_target{};
    std::vector<Vec3> best_path;
    for (int attempt = 0; attempt < 20; ++attempt) {
        const float angle = rng_next_float(rng) * kTwoPi;
        const float radius = config.search_radius * (0.3f + 0.7f * rng_next_float(rng));
        const Vec3 candidate{enemy.last_known.x + std::cos(angle) * radius, 0.0f,
                             enemy.last_known.z + std::sin(angle) * radius};
        std::vector<Vec3> path;
        if (!world_find_path(world, enemy.pos, candidate, path) || path.empty()) continue;
        const Vec3 point = path.back();
        if (distance_xz(point, enemy.pos) < 0.85f) continue;

        float nearest_visited = std::numeric_limits<float>::infinity();
        for (const Vec3& visited : enemy.search_visited) {
            nearest_visited = std::min(nearest_visited, distance_xz(point, visited));
        }
        if (nearest_visited < config.search_revisit_distance) continue;

        // Prefer useful coverage, while keeping the sweep local to the last
        // known position instead of repeatedly selecting distant dead ends.
        const float from_origin = distance_xz(point, enemy.last_known);
        const float score = nearest_visited - std::max(0.0f, from_origin - config.search_radius) * 0.8f;
        if (score > best_score) {
            best_score = score;
            best_target = point;
            best_path = std::move(path);
        }
    }

    if (best_score >= 0.0f) {
        enemy.target = best_target;
        enemy.target_active = true;
        enemy.repath_timer = 0.0f;
        enemy.path = std::move(best_path);
        enemy.path_index = 0;
    } else {
        enemy.target_active = false;
        enemy.pause_timer = config.search_point_pause;
    }
}

// While searching, maybe open a hiding spot near the last contact. The enemy
// does not know whether it is occupied.
bool choose_hide_to_check(EnemyState& enemy, const World& world, Rng& rng, const EnemyConfig& config) {
    for (std::size_t i = 0; i < enemy.hides.size() && i < 32u; ++i) {
        const uint32_t bit = 1u << i;
        if ((enemy.hides_considered & bit) != 0u ||
            distance_xz(enemy.hides[i], enemy.last_known) > config.search_radius) {
            continue;
        }
        enemy.hides_considered |= bit;
        if (rng_next_float(rng) >= config.hide_check_chance) continue;
        std::vector<Vec3> path;
        if (!world_find_path(world, enemy.pos, enemy.hides[i], path) || path.empty() ||
            distance_xz(path.back(), enemy.hides[i]) > config.catch_distance) {
            continue;
        }
        enemy.hide_target = static_cast<int>(i);
        enemy.target = enemy.hides[i];
        enemy.target_active = true;
        enemy.repath_timer = 0.0f;
        enemy.path = std::move(path);
        enemy.path_index = 0;
        return true;
    }
    return false;
}

void open_nearby_doors(World& world, Vec3 pos) {
    for (std::size_t i = 0; i < world.doors.size(); ++i) {
        DoorState& door = world.doors[i];
        if (door.locked || (door.open_target && door.progress >= 0.95f)) continue;
        const Aabb box = world_door_box(door, door.progress);
        if (distance_to_box_xz(pos, box) <= 0.85f) {
            world_set_door_target(world, static_cast<int>(i), true);
        }
    }
}

float speed_for_mode(EnemyMode mode, EnemyArchetype archetype, const EnemyConfig& config) {
    float speed = 0.0f;
    switch (mode) {
        case EnemyMode::Patrol: speed = config.patrol_speed; break;
        case EnemyMode::Investigate: speed = config.investigate_speed; break;
        case EnemyMode::Search: speed = config.search_speed; break;
        case EnemyMode::Chase: speed = config.chase_speed; break;
    }
    // Crawler movement is quick and low; the heavy variant deliberately lumbers.
    // Even the crawler's default chase speed stays below the player's 2.8 m/s sprint.
    if (archetype == EnemyArchetype::Crawler) speed *= config.crawler_speed_scale;
    else if (archetype == EnemyArchetype::Heavy) speed *= config.heavy_speed_scale;
    return speed;
}

bool position_free(const World& world, Vec3 pos, float half_extent) {
    return !world_player_overlaps(world, pos, half_extent);
}

}  // namespace

void noise_log_push(NoiseLog& log, const NoiseEvent& event) {
    log.events[log.written % kNoiseLogCapacity] = event;
    ++log.written;
}

const NoiseEvent* noise_log_at(const NoiseLog& log, uint32_t sequence) {
    if (sequence >= log.written) return nullptr;
    if (log.written - sequence > kNoiseLogCapacity) return nullptr;
    return &log.events[sequence % kNoiseLogCapacity];
}

void noise_log_clear(NoiseLog& log) {
    log = NoiseLog{};
}

bool enemy_init(const RuntimeMap& map, const World& world, const EnemyConfig& config, EnemyState& out,
                std::string& error) {
    if (!map.has_enemy) {
        out = EnemyState{};
        error.clear();
        return true;
    }
    const MapEnemy& data = map.enemies.empty() ? map.enemy : map.enemies.front();
    return enemy_init(map, data, world, config, out, error);
}

bool enemy_init(const RuntimeMap& map, const MapEnemy& data, const World& world, const EnemyConfig& config,
                EnemyState& out, std::string& error) {
    error.clear();
    out = EnemyState{};
    if (!(config.half_extent > 0.0f) || !(config.patrol_speed > 0.0f) ||
        !(config.investigate_speed > 0.0f) || !(config.search_speed > 0.0f) ||
        !(config.chase_speed > 0.0f) || !(config.catch_distance > 0.0f) ||
        !(config.sight_range > 0.0f) || !(config.sight_memory_duration > 0.0f) ||
        !(config.noise_memory_duration > 0.0f) || !(config.noise_min_confidence >= 0.0f) ||
        !(config.noise_replace_ratio >= 0.0f && config.noise_replace_ratio <= 1.0f) ||
        !(config.search_revisit_distance > 0.0f) || !(config.patrol_near_quiet_seconds > 0.0f) ||
        !std::isfinite(config.sight_range) || !std::isfinite(config.patrol_near_quiet_seconds) ||
        !std::isfinite(config.sight_memory_duration) || !std::isfinite(config.noise_memory_duration) ||
        !std::isfinite(config.noise_min_confidence) || !std::isfinite(config.noise_replace_ratio) ||
        !std::isfinite(config.search_revisit_distance)) {
        error = "enemy config has invalid dimensions or speeds";
        return false;
    }
    if (data.patrol.empty()) {
        error = "map enemy has no patrol points";
        return false;
    }
    const Vec3 spawn{data.spawn_pos[0], 0.0f, data.spawn_pos[2]};
    if (!position_free(world, spawn, config.half_extent)) {
        error = "enemy spawn overlaps a collider";
        return false;
    }
    std::vector<Vec3> path;
    for (std::size_t i = 0; i < data.patrol.size(); ++i) {
        const Vec3 point{data.patrol[i].pos[0], 0.0f, data.patrol[i].pos[1]};
        if (!position_free(world, point, config.half_extent)) {
            error = "enemy patrol point " + std::to_string(i) + " overlaps a collider";
            return false;
        }
        if (!world_find_path(world, spawn, point, path)) {
            error = "enemy spawn cannot reach patrol point " + std::to_string(i);
            return false;
        }
    }
    enemy_reset_from_map(data, config, out);
    for (const MapHidingSpot& spot : map.hiding_spots) out.hides.push_back(Vec3{spot.pos[0], 0.0f, spot.pos[2]});
    out.active = true;
    return true;
}

void enemy_reset_from_map(const MapEnemy& data, const EnemyConfig& config, EnemyState& out) {
    out = EnemyState{};
    if (data.patrol.empty()) return;
    out.id = data.id;
    out.active = true;
    out.mode = EnemyMode::Patrol;
    if (data.archetype == "crawler") out.archetype = EnemyArchetype::Crawler;
    else if (data.archetype == "heavy") out.archetype = EnemyArchetype::Heavy;
    else out.archetype = EnemyArchetype::Stalker;
    out.pos = Vec3{data.spawn_pos[0], 0.0f, data.spawn_pos[2]};
    out.prev_pos = out.pos;
    out.yaw_degrees = wrap_yaw(data.spawn_yaw_degrees);
    out.prev_yaw_degrees = out.yaw_degrees;
    out.patrol = data.patrol;
    // Start by walking to patrol point 0 from the spawn position.
    out.patrol_index = static_cast<int>(data.patrol.size()) - 1;
    out.pause_timer = 0.0f;
    out.target = Vec3{data.patrol[0].pos[0], 0.0f, data.patrol[0].pos[1]};
    out.target_active = false;
    out.last_known = out.pos;
    out.step_distance = 0.0f;
    out.sight_range = config.sight_range;
    out.sight_half_angle_degrees = config.sight_half_angle_degrees;
}

void enemy_hear_noise(EnemyState& enemy, const World& world, const NoiseEvent& noise, const EnemyConfig& config) {
    if (!enemy.active || !(noise.radius > 0.0f)) return;
    const float dx = noise.pos.x - enemy.pos.x;
    const float dz = noise.pos.z - enemy.pos.z;
    const float distance = std::sqrt(dx * dx + dz * dz);
    const Vec3 ear{enemy.pos.x, enemy.pos.y + 1.20f, enemy.pos.z};
    const Vec3 source{noise.pos.x, enemy.pos.y + 1.20f, noise.pos.z};
    const float transmission = world_sound_transmission(world, ear, source);
    const float effective_radius = noise.radius * transmission;
    if (!(effective_radius > 0.0f) || distance >= effective_radius) return;
    const float proximity = clamp_unit(1.0f - distance / effective_radius);
    const float confidence = noise_weight(noise.kind) * proximity;
    if (confidence < config.noise_min_confidence) return;

    // Sight is stronger evidence than sound. Do not let a nearby footstep or
    // flashlight click pull the enemy away while it is still acting on a fresh
    // visual contact. Once visual memory expires, strong sounds can redirect it.
    if (enemy.mode == EnemyMode::Chase && enemy.sight_memory_timer > 0.2f) return;

    // A weak new sound should not erase a stronger recent lead. Confidence
    // decays in enemy_tick, so this is a short memory rather than a hard lock.
    if (enemy.noise_memory_timer > 0.0f &&
        confidence < enemy.noise_confidence * config.noise_replace_ratio) {
        return;
    }

    enemy.noise_confidence = confidence;
    enemy.noise_memory_timer = config.noise_memory_duration;
    enemy.last_noise_kind = noise.kind;
    enemy.last_noise_pos = Vec3{noise.pos.x, 0.0f, noise.pos.z};
    enemy.has_last_noise = true;
    if (enemy.mode == EnemyMode::Chase) {
        enemy.last_known = Vec3{noise.pos.x, 0.0f, noise.pos.z};
        enemy.target = enemy.last_known;
        enemy.target_active = true;
        clear_path(enemy);
        return;
    }

    if (enemy.mode == EnemyMode::Investigate && enemy.target_active &&
        distance_xz(enemy.target, noise.pos) < 0.7f) {
        // Repeated footsteps around the current investigation point refresh the
        // lead without needlessly throwing away a valid path every footstep.
        return;
    }
    enter_investigate(enemy, noise.pos);
}

void enemy_tick(EnemyState& enemy, World& world, Vec3 player_pos, Rng& rng, const EnemyConfig& config,
                EnemyTickResult& result, const PlayerVisibility& visibility) {
    result = EnemyTickResult{};
    if (!enemy.active) return;
    enemy.prev_pos = enemy.pos;
    enemy.prev_yaw_degrees = enemy.yaw_degrees;
    enemy.prev_gait_phase = enemy.gait_phase;
    const float dt = kTickSeconds;

    enemy.noise_memory_timer = std::max(0.0f, enemy.noise_memory_timer - dt);
    if (enemy.noise_memory_timer <= 0.0f) {
        enemy.noise_confidence = 0.0f;
    } else {
        enemy.noise_confidence = std::max(0.0f, enemy.noise_confidence - 0.45f * dt);
    }

    enemy.alert_timer = std::max(0.0f, enemy.alert_timer - dt);
    const bool sees = can_see_player(world, enemy, player_pos, config, visibility);
    result.sees_player = sees;
    if (enemy.mode == EnemyMode::Patrol && !sees && enemy.noise_memory_timer <= 0.0f) {
        enemy.quiet_timer += dt;
        if (enemy.quiet_timer >= config.patrol_near_quiet_seconds) {
            patrol_near_player(enemy, world, player_pos);
        }
    } else {
        enemy.quiet_timer = 0.0f;
    }
    if (sees) {
        const Vec3 seen{player_pos.x, 0.0f, player_pos.z};
        if (enemy.was_seen) {
            // Smoothed so that one strafe does not swing the prediction.
            const float vx = (seen.x - enemy.last_known.x) / dt;
            const float vz = (seen.z - enemy.last_known.z) / dt;
            enemy.last_seen_velocity.x += (vx - enemy.last_seen_velocity.x) * 0.15f;
            enemy.last_seen_velocity.z += (vz - enemy.last_seen_velocity.z) * 0.15f;
        } else {
            enemy.last_seen_velocity = Vec3{};
        }
        enemy.last_known = seen;
        enemy.lose_sight_timer = 0.0f;

        const float distance = distance_xz(enemy.pos, player_pos);
        if (enemy.mode == EnemyMode::Chase || distance <= config.instant_detect_distance) {
            enemy.awareness = 1.0f;
        } else {
            const float t = clamp_unit(distance / current_sight_range(enemy, config, visibility));
            const float seconds =
                config.detect_seconds_near + (config.detect_seconds_far - config.detect_seconds_near) * t;
            float rate = 1.0f / std::max(seconds, dt);
            if (visibility.crouched) rate *= config.crouch_visibility;
            if (!visibility.light_on) rate *= config.dark_visibility;
            if (enemy.alert_timer > 0.0f) rate *= config.alert_sight_multiplier;
            enemy.awareness = clamp_unit(enemy.awareness + rate * dt);
        }

        if (enemy.awareness >= 1.0f) {
            if (enemy.mode != EnemyMode::Chase) {
                enter_chase(enemy, player_pos);
                result.entered_chase = true;
            }
            enemy.sight_memory_timer = config.sight_memory_duration;
            enemy.alert_timer = config.alert_duration;
        } else if (enemy.awareness >= config.suspicious_awareness &&
                   (enemy.mode != EnemyMode::Investigate || distance_xz(enemy.target, seen) > 1.0f)) {
            enter_investigate(enemy, seen);
        }
    } else {
        enemy.awareness = clamp_unit(enemy.awareness - config.awareness_decay * dt);
        enemy.sight_memory_timer = std::max(0.0f, enemy.sight_memory_timer - dt);
        if (enemy.mode == EnemyMode::Chase) {
            enemy.lose_sight_timer += dt;
            if (enemy.lose_sight_timer >= config.lose_sight_delay) {
                enter_investigate(enemy, predict_escape(enemy, world, config));
            }
        }
    }
    enemy.was_seen = sees;

    if (enemy.mode == EnemyMode::Chase) {
        // While line of sight is lost during the grace delay, keep running to
        // the last place the player was actually seen.
        enemy.target = sees ? Vec3{player_pos.x, 0.0f, player_pos.z} : enemy.last_known;
        enemy.target_active = true;
    }

    bool skip_move = false;
    if (enemy.mode == EnemyMode::Search) {
        enemy.search_timer -= dt;
        if (enemy.search_timer <= 0.0f) {
            enter_patrol(enemy);
            patrol_away_from_last_known(enemy, world);
        }
    }

    if (enemy.pause_timer > 0.0f) {
        enemy.pause_timer = std::max(0.0f, enemy.pause_timer - dt);
        if (enemy.pause_timer > 0.0f) {
            const float scan_rate = enemy.mode == EnemyMode::Patrol ? 28.0f : 95.0f;
            enemy.yaw_degrees = wrap_yaw(enemy.yaw_degrees + scan_rate * dt);
            skip_move = true;
        } else if (enemy.mode == EnemyMode::Investigate) {
            enter_search(enemy, config);
        }
    }

    if (!skip_move) {
        if (enemy.mode == EnemyMode::Patrol && !enemy.target_active) choose_next_patrol(enemy);
        if (enemy.mode == EnemyMode::Search && !enemy.target_active &&
            !choose_hide_to_check(enemy, world, rng, config)) {
            choose_search_point(enemy, world, rng, config);
        }
        if (enemy.target_active) {
            open_nearby_doors(world, enemy.pos);
            enemy.repath_timer -= dt;
            const bool need_repath = enemy.path.empty() || enemy.path_index >= enemy.path.size() ||
                                     enemy.repath_timer <= 0.0f;
            if (need_repath) {
                enemy.path.clear();
                enemy.path_index = 0;
                if (world_find_path(world, enemy.pos, enemy.target, enemy.path) && !enemy.path.empty()) {
                    enemy.repath_timer = enemy.mode == EnemyMode::Chase ? config.chase_repath_interval
                                                                         : config.repath_interval;
                } else {
                    enemy.repath_timer = config.repath_interval;
                    if (enemy.mode != EnemyMode::Chase) enemy.target_active = false;
                }
            }

            const Vec3 move_start = enemy.pos;
            float speed = speed_for_mode(enemy.mode, enemy.archetype, config);
            // Chase speed is left alone so that running away stays possible.
            if (enemy.alert_timer > 0.0f && enemy.mode != EnemyMode::Chase) speed *= config.alert_speed_multiplier;
            float remaining = speed * dt;
            float move_yaw = enemy.yaw_degrees;
            bool moved = false;
            int guard = 0;
            while (remaining > 1e-5f && enemy.path_index < enemy.path.size() && guard < 4) {
                ++guard;
                const Vec3 waypoint = enemy.path[enemy.path_index];
                const float dx = waypoint.x - enemy.pos.x;
                const float dz = waypoint.z - enemy.pos.z;
                const float dist = std::sqrt(dx * dx + dz * dz);
                if (dist <= 0.07f) {
                    ++enemy.path_index;
                    continue;
                }
                const float step = std::min(dist, remaining);
                const float ux = dx / dist;
                const float uz = dz / dist;
                const Vec3 before = enemy.pos;
                world_move_player(world, enemy.pos, config.half_extent, config.skin_width,
                                  Vec3{ux * step, 0.0f, uz * step});
                const float adx = enemy.pos.x - before.x;
                const float adz = enemy.pos.z - before.z;
                const float moved_dist = std::sqrt(adx * adx + adz * adz);
                if (moved_dist > 1e-4f) {
                    moved = true;
                    move_yaw = std::atan2(adx, -adz) * kRadToDeg;
                }
                remaining -= moved_dist;
                if (moved_dist < step * 0.35f) {
                    enemy.repath_timer = std::min(enemy.repath_timer, 0.1f);
                    break;
                }
                if (dist - moved_dist <= 0.07f) {
                    ++enemy.path_index;
                } else {
                    break;
                }
            }

            if (enemy.path_index >= enemy.path.size() && !enemy.path.empty()) {
                if (enemy.mode == EnemyMode::Chase) {
                    enemy.repath_timer = std::min(enemy.repath_timer, 0.05f);
                } else {
                    enemy.target_active = false;
                    enemy.path.clear();
                    enemy.path_index = 0;
                    enemy.repath_timer = 0.0f;
                    if (enemy.mode == EnemyMode::Patrol) {
                        if (!enemy.patrol.empty()) {
                            enemy.pause_timer =
                                enemy.patrol[static_cast<std::size_t>(enemy.patrol_index)].wait;
                        }
                    } else if (enemy.mode == EnemyMode::Investigate) {
                        enemy.pause_timer = config.investigate_pause;
                    } else if (enemy.mode == EnemyMode::Search) {
                        if (enemy.search_visited.empty() ||
                            distance_xz(enemy.search_visited.back(), enemy.target) >= 0.6f) {
                            enemy.search_visited.push_back(enemy.target);
                        }
                        enemy.pause_timer = config.search_point_pause;
                    }
                }
            }

            if (moved) {
                const float turn = angle_delta_degrees(move_yaw, enemy.yaw_degrees);
                const float max_turn = 540.0f * dt;
                enemy.yaw_degrees = wrap_yaw(enemy.yaw_degrees + std::clamp(turn, -max_turn, max_turn));
                const float moved_total = distance_xz(move_start, enemy.pos);
                const float stride_length = enemy.archetype == EnemyArchetype::Crawler ? 0.88f :
                                            (enemy.archetype == EnemyArchetype::Heavy ? 1.85f : 1.4f);
                enemy.gait_phase += moved_total * (kTwoPi / stride_length);
                enemy.step_distance += moved_total;
                if (enemy.step_distance >= config.step_length) {
                    enemy.step_distance -= config.step_length;
                    result.emit_step = true;
                    result.step_volume = enemy.mode == EnemyMode::Chase ? 0.85f : 0.55f;
                }
            }
        }
    }

    if (enemy.hide_target >= 0 && enemy.mode == EnemyMode::Search &&
        distance_xz(enemy.pos, enemy.hides[static_cast<std::size_t>(enemy.hide_target)]) <= config.catch_distance) {
        if (visibility.hidden_spot == enemy.hide_target) {
            result.caught_player = true;
        } else {
            enemy.hide_target = -1;
            enemy.target_active = false;
            enemy.pause_timer = config.search_point_pause;
            clear_path(enemy);
        }
    }

    const float flat_distance = distance_xz(enemy.pos, player_pos);
    if (visibility.hidden) {
        // A chasing enemy that reaches the nook still finds the hidden player.
        // Everything else - patrol, investigate, search - walks straight past.
        if (enemy.mode == EnemyMode::Chase && flat_distance <= config.hide_find_distance) {
            result.caught_player = true;
        }
        return;
    }
    if (flat_distance <= config.catch_distance) {
        const Vec3 eye{enemy.pos.x, enemy.pos.y + 1.35f, enemy.pos.z};
        const Vec3 target{player_pos.x, player_pos.y + 1.00f, player_pos.z};
        if (world_line_clear(world, eye, target)) {
            result.caught_player = true;
        }
    }
}

bool enemy_set_tuning(EnemyConfig& config, const std::string& name, float value) {
    struct Field {
        const char* name;
        float EnemyConfig::* member;
    };
    static const Field kFields[] = {
        {"patrol_speed", &EnemyConfig::patrol_speed},
        {"investigate_speed", &EnemyConfig::investigate_speed},
        {"search_speed", &EnemyConfig::search_speed},
        {"chase_speed", &EnemyConfig::chase_speed},
        {"sight_range", &EnemyConfig::sight_range},
        {"sight_half_angle_degrees", &EnemyConfig::sight_half_angle_degrees},
        {"search_radius", &EnemyConfig::search_radius},
        {"search_duration", &EnemyConfig::search_duration},
        {"detect_seconds_near", &EnemyConfig::detect_seconds_near},
        {"detect_seconds_far", &EnemyConfig::detect_seconds_far},
        {"alert_duration", &EnemyConfig::alert_duration},
        {"prediction_seconds", &EnemyConfig::prediction_seconds},
        {"hide_find_distance", &EnemyConfig::hide_find_distance},
        {"hide_check_chance", &EnemyConfig::hide_check_chance},
        {"patrol_near_quiet_seconds", &EnemyConfig::patrol_near_quiet_seconds},
        {"crawler_speed_scale", &EnemyConfig::crawler_speed_scale},
        {"heavy_speed_scale", &EnemyConfig::heavy_speed_scale},
    };
    for (const Field& field : kFields) {
        if (name == field.name) {
            config.*(field.member) = value;
            return true;
        }
    }
    return false;
}

EnemyRenderState enemy_render_state(const EnemyState& enemy, float alpha) {
    EnemyRenderState state;
    state.active = enemy.active;
    state.id = enemy.id;
    state.mode = enemy.mode;
    state.archetype = enemy.archetype;
    state.awareness = enemy.awareness;
    state.target_active = enemy.target_active;
    state.target = enemy.target;
    state.has_last_noise = enemy.has_last_noise;
    state.last_noise_pos = enemy.last_noise_pos;
    state.last_noise_kind = enemy.last_noise_kind;
    state.sight_range = enemy.sight_range;
    state.sight_half_angle_degrees = enemy.sight_half_angle_degrees;
    const float a = std::min(1.0f, std::max(0.0f, alpha));
    state.pos = Vec3{enemy.prev_pos.x + (enemy.pos.x - enemy.prev_pos.x) * a,
                     enemy.prev_pos.y + (enemy.pos.y - enemy.prev_pos.y) * a,
                     enemy.prev_pos.z + (enemy.pos.z - enemy.prev_pos.z) * a};
    float delta = angle_delta_degrees(enemy.yaw_degrees, enemy.prev_yaw_degrees);
    state.yaw_degrees = wrap_yaw(enemy.prev_yaw_degrees + delta * a);
    state.gait_phase = enemy.prev_gait_phase + (enemy.gait_phase - enemy.prev_gait_phase) * a;
    state.moving = distance_xz(enemy.prev_pos, enemy.pos) > 1e-4f;
    return state;
}

const char* noise_kind_name(NoiseKind kind) {
    switch (kind) {
        case NoiseKind::Footstep: return "footstep";
        case NoiseKind::Sprint: return "sprint";
        case NoiseKind::DoorSlide: return "door_slide";
        case NoiseKind::DoorClunk: return "door_clunk";
        case NoiseKind::Flashlight: return "flashlight";
        case NoiseKind::Scare: return "scare";
        case NoiseKind::Impact: return "impact";
        case NoiseKind::Pencil: return "pencil";
        case NoiseKind::Phone: return "phone";
    }
    return "noise";
}

const char* enemy_mode_name(EnemyMode mode) {
    switch (mode) {
        case EnemyMode::Patrol: return "patrol";
        case EnemyMode::Investigate: return "investigate";
        case EnemyMode::Search: return "search";
        case EnemyMode::Chase: return "chase";
    }
    return "patrol";
}

}  // namespace sb
