#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "assets/map.h"
#include "core/camera.h"
#include "core/math.h"
#include "core/rng.h"
#include "game/enemy.h"
#include "game/input.h"
#include "game/plan.h"
#include "game/sound.h"
#include "world/world.h"

namespace sb {

struct PlayerConfig {
    float half_extent = 0.3f;  // 0.6 x 0.6 m footprint
    float height = 1.75f;
    float eye_height = 1.60f;
    float walk_speed = 2.2f;   // metres per second
    float fast_speed = 2.8f;   // Shift; keeps a tick's travel below half a door's thickness
    float skin_width = 0.001f;
    float crouch_speed = 1.2f;
    float crouch_eye_height = 1.05f;
};

struct ItemConfig {
    float battery_seconds = 300.0f;  // flashlight runtime on a full charge
    int max_batteries = 4;
    int max_throwables = 3;
    float throw_noise_radius = 12.0f;
    float throw_speed = 11.0f;            // release speed, metres per second
    float throw_gravity = 9.81f;          // downward acceleration, metres per second^2
    float projectile_radius = 0.07f;      // bottle body radius, metres
    int throw_max_flight_ticks = 300;     // hard flight cap, ticks (5 s at 60 Hz)
    // Squeezing into or out of a hiding nook makes a small nearby noise.
    float hide_noise_radius = 1.6f;
};

// One thrown bottle in flight. Fixed-tick ballistics in game_core; the
// renderer only reads pos/velocity.
struct ProjectileState {
    Vec3 pos;
    Vec3 prev_pos;  // position at the previous tick, for render interpolation
    Vec3 velocity;
    int age_ticks = 0;
};

// Interpolated render snapshot of a projectile.
struct ProjectileRenderState {
    Vec3 pos;
    Vec3 velocity;
};

// Progress retained when leaving a map. IDs and kinds accompany state arrays
// so a later visit can reject incompatible level data.
struct CampaignMapState {
    std::string map_name;
    std::vector<std::string> door_ids;
    std::vector<uint8_t> door_open_target;
    std::vector<float> door_progress;
    std::vector<std::string> pickup_ids;
    std::vector<std::string> pickup_kinds;
    std::vector<uint8_t> pickup_taken;
    std::vector<uint8_t> note_read;
    std::vector<std::string> trigger_ids;
    std::vector<uint8_t> trigger_fired;
    std::vector<std::string> scare_ids;
    std::vector<uint8_t> scare_triggered;
    std::vector<uint8_t> scare_pending;
    std::vector<std::string> draft_wall_ids;
    std::vector<uint8_t> draft_wall_drawn;
    std::vector<uint8_t> draft_wall_set;
    std::vector<float> draft_wall_progress;
    std::vector<uint8_t> plan_order;
    int plan_lines_in_hand = 0;
    uint32_t plan_visited_rooms = 0;
    int plan_unreachable_ticks = 0;
};

struct GameCheckpoint {
    CampaignMapState floor;
    std::vector<CampaignMapState> others;
    std::vector<std::string> inventory, flags;
    int batteries = 0, throwables = 0;
    bool flashlight_owned = false;
    float battery = 0.0f;
    Vec3 pos{};
    float yaw = 0.0f;
    // Validated save snapshot used by the shared load path on retry.
    std::string snapshot_json;
};

struct GameConfig {
    PlayerConfig player;
    EnemyConfig enemy;
    ItemConfig items;
    float look_degrees_per_pixel = 0.12f;
    float interact_reach = 2.0f;
    bool invert_y = false;
    bool head_bob = true;
};

struct PlayerState {
    Vec3 pos;       // feet centre on the floor
    Vec3 prev_pos;  // position at the previous tick, for render interpolation
    float yaw_degrees = 0.0f;
    float pitch_degrees = 0.0f;
    bool flashlight = false;  // only usable after collecting the flashlight pickup
    float battery = 0.0f;  // flashlight charge, 0..1; zero until the flashlight is collected
    bool crouched = false;
    float crouch_blend = 0.0f;  // 0 standing .. 1 crouched, interpolated
    float prev_crouch_blend = 0.0f;
    // Head bob / flashlight sway phase and blend, interpolated for rendering.
    float bob_phase = 0.0f;
    float prev_bob_phase = 0.0f;
    float bob_weight = 0.0f;
    float prev_bob_weight = 0.0f;
    // Hiding nook state: index into map.hiding_spots, or -1 when not hidden.
    float hide_blend = 0.0f;     // 0 standing .. 1 hidden, interpolated for the camera
    float prev_hide_blend = 0.0f;
};

enum class InteractionKind {
    None,
    Use,  // a switch
    Pickup,
    DoorOpen,
    DoorClose,
    DoorLocked,
    HidingSpot,   // a nook the player can enter with E
    LeaveHiding,  // already hidden; E steps back out
    Answer,       // answer an authored ringing phone
};

struct InteractionTarget {
    InteractionKind kind = InteractionKind::None;
    int index = -1;  // pickup or door index, depending on kind
    float distance = 0.0f;
};

enum class GameMessage {
    None,
    KeyAcquired,
    DoorLocked,
    DoorUnlocked,
    ItemFull,
    BatteryReplaced,
    NoBattery,
    NoThrowable,
    NoFlashlight,
    FlashlightDead,
    DoorSealed,
    Trigger,
    PlanSmudged,
    StoryLine,
};

struct QueuedStoryLine {
    std::string text_key;
    int duration_ticks = 180;
    std::string sets_flag_after;
    SoundCue cue_on_start = SoundCue::Count;
    SoundCue cue_on_finish = SoundCue::Count;
};

struct GameState {
    RuntimeMap map;
    World world;
    PlanState plan;
    PlayerState player;
    EnemyState enemy;
    std::vector<EnemyState> additional_enemies;
    Rng rng;
    uint64_t seed = 1;
    int tick_count = 0;
    int reload_count = 0;
    int fail_count = 0;
    bool failed = false;
    bool noclip = false;
    bool flashlight_owned = false;  // persists even when this map has no flashlight pickup
    std::vector<std::string> campaign_flags;
    std::vector<CampaignMapState> level_states;  // snapshots of maps visited earlier
    std::optional<GameCheckpoint> checkpoint;
    std::string requested_level;  // destination requested by a map exit
    std::vector<uint8_t> pickup_taken;
    std::vector<uint8_t> trigger_fired;
    int message_trigger = -1;          // trigger whose text is showing
    std::vector<uint8_t> note_read;    // notes stay in the world; reading is latched
    int reading_note = -1;             // pickup index shown in the note overlay, or -1
    int hiding_spot = -1;               // hiding_spots index while hidden, or -1
    // Eye height of the nook being entered/left; keeps the camera blend
    // well-defined while hide_blend decays after stepping out.
    float hide_eye_height = 0.0f;
    // Camera-only endpoints for the short hide/leave transition. These are
    // presentation state and are re-derived (or bypassed) after loading.
    Vec3 hide_transition_from_pos{};
    Vec3 hide_transition_to_pos{};
    float hide_transition_from_yaw = 0.0f;
    float hide_transition_to_yaw = 0.0f;
    float hide_transition_from_pitch = 0.0f;
    float hide_transition_to_pitch = 0.0f;
    bool hide_transition_valid = false;
    std::vector<uint8_t> scare_triggered;
    std::vector<uint8_t> scare_pending;  // Triggered spatially while another presentation pulse was active.
    int active_scare = -1;
    int scare_elapsed_ticks = 0;
    std::vector<std::string> inventory;  // ids of collected key items
    int batteries = 0;                   // spare flashlight batteries
    int throwables = 0;
    std::vector<ProjectileState> projectiles;  // thrown bottles still in flight
    int message_item = -1;               // pickup index named by the current message
    GameMessage message = GameMessage::None;
    int message_ticks = 0;
    std::vector<QueuedStoryLine> story_queue;
    SoundEventQueue sounds;
    float step_distance = 0.0f;
    NoiseLog noise_log;
    uint32_t noise_cursor = 0;
    std::vector<uint8_t> door_target_before;
    std::vector<float> door_progress_before;
};

bool game_start(GameState& game, const RuntimeMap& map, uint64_t seed, const GameConfig& config,
                std::string& error);

// Enter a different map without discarding campaign inventory, flags or
// previously visited level state. out is unchanged if initialization fails.
bool game_enter_level(const GameState& current, const RuntimeMap& next_map, const GameConfig& config,
                      GameState& out, std::string& error);
const CampaignMapState* find_campaign_state(const std::vector<CampaignMapState>& states,
                                            const std::string& map_name);
CampaignMapState campaign_capture_map(const GameState& game);
// Captures the current floor and campaign state as the active death checkpoint.
bool game_set_checkpoint(GameState& game, std::string& error);
// Activates enemies whose authored wake flag is now present in campaign progress.
void game_sync_enemy_wake(GameState& game, const GameConfig& config);

// Rebuilds the world from `map`. Keeps the player position if it is still free
// (otherwise uses spawn), preserves look, resets doors closed, pickups/inventory
// and flashlight ownership, resets the enemy to spawn, and clears the noise log.
bool game_reload(GameState& game, const RuntimeMap& map, const GameConfig& config, std::string& error);

// Restores the latest checkpoint after failure, retaining campaign progress and
// restarting enemies from their authored spawn positions.
bool game_retry(GameState& game, const GameConfig& config, std::string& error);

// Mouse look is applied every rendered frame, not per simulation tick.
void game_apply_look(GameState& game, float mouse_dx, float mouse_dy, const GameConfig& config);

// Runs one fixed 60 Hz simulation tick. While `failed` only `input.retry` has
// an effect and resets the run.
void game_tick(GameState& game, const PlayerInput& input, const GameConfig& config);

// Current nearest usable target along the player's view ray. Static geometry
// and closed doors occlude pickups, matching the ordinary interaction ray.
InteractionTarget game_interaction_target(const GameState& game, const GameConfig& config);
bool game_has_item(const GameState& game, const std::string& item_id);
bool game_has_flashlight(const GameState& game);
bool game_is_hidden(const GameState& game);
// Flags are derived from used pickups, read notes and fired triggers.
bool game_has_flag(const GameState& game, const std::string& flag);
// String key of the current objective, or nullptr when there is none.
const char* game_objective_key(const GameState& game);
// Unlocks doors that wait only for a flag which is now set.
void game_update_doors(GameState& game);
// Display label of the pickup with this id, or nullptr.
const char* game_item_label(const GameState& game, const std::string& item_id);
const char* game_message_key(GameMessage message);

// Debug noclip toggle. Leaving noclip drops the player back to the floor.
void game_set_noclip(GameState& game, bool enabled);

Vec3 game_player_render_position(const GameState& game, float alpha);
FrameCamera game_camera(const GameState& game, const GameConfig& config, float alpha);
void game_door_render_positions(const GameState& game, float alpha, Vec3* out_positions);
// Interpolated render snapshots of all in-flight thrown bottles, in flight order.
void game_projectile_render_states(const GameState& game, float alpha,
                                    std::vector<ProjectileRenderState>& out_states);
float game_scare_flicker(const GameState& game);

}  // namespace sb
