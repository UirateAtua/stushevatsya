#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "assets/map.h"
#include "core/math.h"
#include "core/rng.h"
#include "world/world.h"

namespace sb {

constexpr uint32_t kNoiseLogCapacity = 64;

enum class NoiseKind : uint8_t {
    Footstep = 0,
    Sprint,
    DoorSlide,
    DoorClunk,
    Flashlight,
    Scare,
};

struct NoiseEvent {
    NoiseKind kind = NoiseKind::Footstep;
    Vec3 pos{};
    float radius = 0.0f;
    uint32_t tick = 0;
};

struct NoiseLog {
    NoiseEvent events[kNoiseLogCapacity];
    uint32_t written = 0;
};

void noise_log_push(NoiseLog& log, const NoiseEvent& event);
const NoiseEvent* noise_log_at(const NoiseLog& log, uint32_t sequence);
void noise_log_clear(NoiseLog& log);

enum class EnemyMode : uint8_t {
    Patrol = 0,
    Investigate,
    Search,
    Chase,
};

struct EnemyConfig {
    float half_extent = kNavAgentHalfExtent;
    float skin_width = 0.001f;
    float patrol_speed = 1.15f;
    float investigate_speed = 1.55f;
    float search_speed = 1.35f;
    float chase_speed = 2.40f;
    float catch_distance = 0.72f;
    float sight_range = 7.5f;
    float sight_half_angle_degrees = 65.0f;
    float close_sense_distance = 1.4f;
    float search_radius = 3.5f;
    float investigate_pause = 1.8f;
    float search_point_pause = 0.9f;
    float search_duration = 10.0f;
    float lose_sight_delay = 1.1f;
    float sight_memory_duration = 1.35f;
    float noise_memory_duration = 1.8f;
    float noise_min_confidence = 0.08f;
    float noise_replace_ratio = 0.72f;
    float search_revisit_distance = 1.15f;
    float repath_interval = 0.35f;
    float chase_repath_interval = 0.15f;
    float step_length = 0.7f;
};

struct EnemyState {
    bool active = false;
    EnemyMode mode = EnemyMode::Patrol;
    Vec3 pos{};
    Vec3 prev_pos{};
    float yaw_degrees = 0.0f;
    float prev_yaw_degrees = 0.0f;
    std::vector<MapEnemyPoint> patrol;
    int patrol_index = 0;
    Vec3 target{};
    bool target_active = false;
    std::vector<Vec3> path;
    std::size_t path_index = 0;
    float repath_timer = 0.0f;
    float pause_timer = 0.0f;
    float search_timer = 0.0f;
    float lose_sight_timer = 0.0f;
    float sight_memory_timer = 0.0f;
    float noise_memory_timer = 0.0f;
    float noise_confidence = 0.0f;
    NoiseKind last_noise_kind = NoiseKind::Footstep;
    float step_distance = 0.0f;
    Vec3 last_known{};
    std::vector<Vec3> search_visited;
};

struct EnemyTickResult {
    bool sees_player = false;
    bool caught_player = false;
    bool entered_chase = false;
    bool emit_step = false;
    float step_volume = 0.0f;
};

struct EnemyRenderState {
    bool active = false;
    Vec3 pos{};
    float yaw_degrees = 0.0f;
    EnemyMode mode = EnemyMode::Patrol;
};

// Validates spawn/patrol placement and reachability, then resets runtime state.
// A map without enemy data yields an inactive enemy and returns true.
bool enemy_init(const RuntimeMap& map, const World& world, const EnemyConfig& config, EnemyState& out,
                std::string& error);
void enemy_reset_from_map(const MapEnemy& data, const EnemyConfig& config, EnemyState& out);
void enemy_hear_noise(EnemyState& enemy, const World& world, const NoiseEvent& noise, const EnemyConfig& config);
void enemy_tick(EnemyState& enemy, World& world, Vec3 player_pos, Rng& rng, const EnemyConfig& config,
                EnemyTickResult& result);
EnemyRenderState enemy_render_state(const EnemyState& enemy, float alpha);

const char* noise_kind_name(NoiseKind kind);
const char* enemy_mode_name(EnemyMode mode);

}  // namespace sb
