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
    Impact,  // a thrown object landing
    Pencil,  // deliberate plan edit; appended to preserve saved values
    Phone,   // ringing telephone; appended to preserve saved values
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

enum class EnemyArchetype : uint8_t {
    Stalker = 0,
    Crawler,
    Heavy,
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
    // Awareness: how long continuous sight takes to become a chase.
    float instant_detect_distance = 2.0f;
    float detect_seconds_near = 0.25f;
    float detect_seconds_far = 1.4f;
    float suspicious_awareness = 0.35f;
    float awareness_decay = 0.35f;  // per second while unseen
    float crouch_visibility = 0.55f;
    float dark_visibility = 0.65f;  // player's flashlight is off
    // After contact the enemy stays wary for a while.
    float alert_duration = 30.0f;
    float alert_sight_multiplier = 1.25f;
    float alert_speed_multiplier = 1.12f;
    // Where the player is assumed to have gone after sight is lost.
    float prediction_seconds = 1.0f;
    // A chasing enemy this close to a nook still finds the hidden player, metres.
    float hide_find_distance = 0.9f;
    // Chance per search that a nook near the last contact gets checked (0..1).
    float hide_check_chance = 0.35f;
    // Speed multipliers for the body variants.
    float crawler_speed_scale = 1.08f;
    float heavy_speed_scale = 0.72f;
    float patrol_near_quiet_seconds = 45.0f;
};

// What the enemy can perceive about the player besides position.
struct PlayerVisibility {
    bool crouched = false;
    bool light_on = true;
    bool hidden = false;  // inside a hiding nook; no sight unless it is already chasing
    int hidden_spot = -1;  // nook in use; only matters if the enemy checks it
};

struct EnemyState {
    std::string id = "enemy";
    bool active = false;
    EnemyMode mode = EnemyMode::Patrol;
    EnemyArchetype archetype = EnemyArchetype::Stalker;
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
    Vec3 last_noise_pos{};
    bool has_last_noise = false;
    float step_distance = 0.0f;
    // Presentation-only gait phase, advanced from travelled distance for deterministic animation.
    float gait_phase = 0.0f;
    float prev_gait_phase = 0.0f;
    Vec3 last_known{};
    std::vector<Vec3> search_visited;
    std::vector<Vec3> hides;        // stand positions of the map's hiding nooks
    int hide_target = -1;           // nook the enemy is on its way to check
    uint32_t hides_considered = 0;  // one bit per nook, cleared for each search
    float awareness = 0.0f;  // 0..1; a chase starts at 1
    float alert_timer = 0.0f;
    float quiet_timer = 0.0f;
    float sight_range = 7.5f;
    float sight_half_angle_degrees = 48.0f;
    bool was_seen = false;  // seen on the previous tick
    Vec3 last_seen_velocity{};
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
    std::string id;
    Vec3 pos{};
    float yaw_degrees = 0.0f;
    EnemyArchetype archetype = EnemyArchetype::Stalker;
    float gait_phase = 0.0f;
    bool moving = false;
    EnemyMode mode = EnemyMode::Patrol;
    float awareness = 0.0f;
    bool target_active = false;
    Vec3 target{};
    bool has_last_noise = false;
    Vec3 last_noise_pos{};
    NoiseKind last_noise_kind = NoiseKind::Footstep;
    float sight_range = 7.5f;
    float sight_half_angle_degrees = 48.0f;
};

// Validates spawn/patrol placement and reachability, then resets runtime state.
// A map without enemy data yields an inactive enemy and returns true.
bool enemy_init(const RuntimeMap& map, const World& world, const EnemyConfig& config, EnemyState& out,
                std::string& error);
bool enemy_init(const RuntimeMap& map, const MapEnemy& data, const World& world, const EnemyConfig& config,
                EnemyState& out, std::string& error);
void enemy_reset_from_map(const MapEnemy& data, const EnemyConfig& config, EnemyState& out);
void enemy_hear_noise(EnemyState& enemy, const World& world, const NoiseEvent& noise, const EnemyConfig& config);
void enemy_tick(EnemyState& enemy, World& world, Vec3 player_pos, Rng& rng, const EnemyConfig& config,
                EnemyTickResult& result, const PlayerVisibility& visibility = PlayerVisibility{});
// Applies per-map overrides by field name; unknown names return false.
bool enemy_set_tuning(EnemyConfig& config, const std::string& name, float value);
EnemyRenderState enemy_render_state(const EnemyState& enemy, float alpha);

const char* noise_kind_name(NoiseKind kind);
const char* enemy_mode_name(EnemyMode mode);

}  // namespace sb
