#include "game/game.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

#include "core/fixed_step.h"

namespace sb {
namespace {

constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
constexpr float kMaxPitch = 89.0f;
constexpr float kStepLength = 0.8f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kBobRadiansPerMetre = kTwoPi / kStepLength;

bool check_movement_safety(const World& world, const GameConfig& config, std::string& error) {
    const float thinnest = world_min_collider_thickness(world);
    if (!(thinnest > 0.0f)) {
        error = "map has no colliders to validate movement against";
        return false;
    }
    const float max_speed = std::max(config.player.walk_speed, config.player.fast_speed);
    const float travel_per_tick = max_speed * static_cast<float>(kTickSeconds);
    const float half_thinnest = 0.5f * thinnest;
    if (!(travel_per_tick < half_thinnest)) {
        error = "player movement per tick (" + std::to_string(travel_per_tick) +
                " m) must stay below half the thinnest collider (" + std::to_string(half_thinnest) + " m)";
        return false;
    }
    return true;
}

float wrap_yaw(float yaw) {
    if (yaw > 360.0f || yaw < -360.0f) yaw = std::fmod(yaw, 360.0f);
    return yaw;
}

}  // namespace

bool game_start(GameState& game, const RuntimeMap& map, uint64_t seed, const GameConfig& config,
                std::string& error) {
    game = GameState{};
    error.clear();
    if (!(config.player.half_extent > 0.0f) || !(config.player.height > 0.0f) ||
        !(config.player.eye_height > 0.0f) || !(config.player.walk_speed > 0.0f) ||
        !(config.player.fast_speed > 0.0f) || !(config.player.skin_width >= 0.0f)) {
        error = "player config has invalid dimensions or speeds";
        return false;
    }
    game.map = map;
    if (!world_init(game.map, game.world, error)) return false;
    if (!check_movement_safety(game.world, config, error)) return false;

    game.player.pos = Vec3{game.map.spawn_pos[0], game.map.spawn_pos[1], game.map.spawn_pos[2]};
    game.player.prev_pos = game.player.pos;
    game.player.yaw_degrees = game.map.spawn_yaw_degrees;
    game.player.pitch_degrees = 0.0f;
    game.player.flashlight = true;
    rng_seed(game.rng, seed);
    game.tick_count = 0;
    game.reload_count = 0;
    game.noclip = false;
    game.step_distance = 0.0f;
    game.door_target_before.assign(game.world.doors.size(), 0);
    game.door_progress_before.assign(game.world.doors.size(), 0.0f);
    return true;
}

bool game_reload(GameState& game, const RuntimeMap& map, const GameConfig& config, std::string& error) {
    error.clear();
    RuntimeMap new_map = map;
    World new_world;
    if (!world_init(new_map, new_world, error)) return false;
    if (!check_movement_safety(new_world, config, error)) return false;

    const Vec3 old_pos = game.player.pos;
    const float old_yaw = game.player.yaw_degrees;
    const float old_pitch = game.player.pitch_degrees;
    const bool old_flashlight = game.player.flashlight;
    const bool keep_pos = !world_player_overlaps(new_world, old_pos, config.player.half_extent);

    Vec3 new_pos = old_pos;
    if (!keep_pos) {
        new_pos = Vec3{new_map.spawn_pos[0], new_map.spawn_pos[1], new_map.spawn_pos[2]};
    }
    game.map = std::move(new_map);
    game.world = std::move(new_world);
    game.player.pos = new_pos;
    game.player.prev_pos = new_pos;
    game.player.yaw_degrees = old_yaw;
    game.player.pitch_degrees = old_pitch;
    game.player.flashlight = old_flashlight;
    game.player.prev_bob_phase = game.player.bob_phase;
    game.player.prev_bob_weight = game.player.bob_weight;
    game.step_distance = 0.0f;
    game.door_target_before.assign(game.world.doors.size(), 0);
    game.door_progress_before.assign(game.world.doors.size(), 0.0f);
    ++game.reload_count;
    return true;
}

void game_apply_look(GameState& game, float mouse_dx, float mouse_dy, const GameConfig& config) {
    PlayerState& player = game.player;
    player.yaw_degrees = wrap_yaw(player.yaw_degrees + mouse_dx * config.look_degrees_per_pixel);
    const float pitch_delta = mouse_dy * config.look_degrees_per_pixel * (config.invert_y ? 1.0f : -1.0f);
    player.pitch_degrees += pitch_delta;
    if (player.pitch_degrees > kMaxPitch) player.pitch_degrees = kMaxPitch;
    if (player.pitch_degrees < -kMaxPitch) player.pitch_degrees = -kMaxPitch;
}

void game_tick(GameState& game, const PlayerInput& input, const GameConfig& config) {
    PlayerState& player = game.player;
    const float dt = static_cast<float>(kTickSeconds);
    player.prev_pos = player.pos;
    player.prev_bob_phase = player.bob_phase;
    player.prev_bob_weight = player.bob_weight;

    if (input.flashlight) player.flashlight = !player.flashlight;

    bool walking = false;
    if (game.noclip) {
        const CameraBasis basis = camera_basis(player.yaw_degrees, player.pitch_degrees);
        const float vertical = (input.move_up ? 1.0f : 0.0f) - (input.move_down ? 1.0f : 0.0f);
        Vec3 wish = vec3_add(vec3_add(vec3_scale(basis.forward, input.move_forward),
                                      vec3_scale(basis.right, input.move_right)),
                             Vec3{0.0f, vertical, 0.0f});
        const float wish_len = vec3_length(wish);
        if (wish_len > 1.0f) wish = vec3_scale(wish, 1.0f / wish_len);
        const float speed = input.faster ? config.player.fast_speed : config.player.walk_speed;
        player.pos = vec3_add(player.pos, vec3_scale(wish, speed * dt));
        if (player.pos.y < 0.0f) player.pos.y = 0.0f;
    } else {
        const CameraBasis flat = camera_basis(player.yaw_degrees, 0.0f);
        Vec3 wish = vec3_add(vec3_scale(flat.forward, input.move_forward),
                             vec3_scale(flat.right, input.move_right));
        const float wish_len = vec3_length(wish);
        if (wish_len > 1.0f) wish = vec3_scale(wish, 1.0f / wish_len);
        const float speed = input.faster ? config.player.fast_speed : config.player.walk_speed;
        const Vec3 delta = vec3_scale(wish, speed * dt);
        world_move_player(game.world, player.pos, config.player.half_extent, config.player.skin_width, delta);
        const float dx = player.pos.x - player.prev_pos.x;
        const float dz = player.pos.z - player.prev_pos.z;
        const float moved = std::sqrt(dx * dx + dz * dz);
        if (moved > 1e-5f) {
            walking = true;
            player.bob_phase += moved * kBobRadiansPerMetre;
            game.step_distance += moved;
            while (game.step_distance >= kStepLength) {
                game.step_distance -= kStepLength;
                SoundEvent footstep;
                footstep.cue = SoundCue::Footstep;
                footstep.spatial = false;
                footstep.volume = 0.55f;
                sound_push(game.sounds, footstep);
            }
        }
    }
    const float target_weight = (walking && !game.noclip) ? 1.0f : 0.0f;
    player.bob_weight += (target_weight - player.bob_weight) * std::min(1.0f, 10.0f * dt);
    if (player.bob_weight < 1e-4f) player.bob_weight = 0.0f;

    // Snapshot door state so a tick can emit slide/clunk sound events.
    for (std::size_t i = 0; i < game.world.doors.size(); ++i) {
        game.door_target_before[i] = game.world.doors[i].open_target ? 1u : 0u;
        game.door_progress_before[i] = game.world.doors[i].progress;
    }

    if (input.interact) {
        const Vec3 eye{player.pos.x, player.pos.y + config.player.eye_height, player.pos.z};
        const CameraBasis basis = camera_basis(player.yaw_degrees, player.pitch_degrees);
        RayHit hit;
        world_raycast(game.world, eye, basis.forward, config.interact_reach, hit);
        if (hit.hit && hit.door_index >= 0) {
            DoorState& door = game.world.doors[static_cast<std::size_t>(hit.door_index)];
            world_set_door_target(game.world, hit.door_index, !door.open_target);
        }
    }

    world_tick_doors(game.world, player.pos, config.player.half_extent, dt);

    for (std::size_t i = 0; i < game.world.doors.size(); ++i) {
        const DoorState& door = game.world.doors[i];
        const bool target_before = game.door_target_before[i] != 0u;
        const float progress_before = game.door_progress_before[i];
        const Vec3 door_pos = world_door_position(door, door.progress);
        const auto spatial_event = [&](SoundCue cue, float volume) {
            SoundEvent event;
            event.cue = cue;
            event.spatial = true;
            event.pos[0] = door_pos.x;
            event.pos[1] = door_pos.y + 1.0f;
            event.pos[2] = door_pos.z;
            event.volume = volume;
            sound_push(game.sounds, event);
        };
        if (target_before != door.open_target) spatial_event(SoundCue::DoorSlide, 0.7f);
        const bool reached_open = door.open_target && progress_before < 1.0f && door.progress >= 1.0f;
        const bool reached_closed = !door.open_target && progress_before > 0.0f && door.progress <= 0.0f;
        if (reached_open || reached_closed) spatial_event(SoundCue::DoorClunk, 0.85f);
    }
    ++game.tick_count;
}

void game_set_noclip(GameState& game, bool enabled) {
    game.noclip = enabled;
    if (!enabled) {
        game.player.pos.y = 0.0f;
        game.player.prev_pos.y = 0.0f;
        game.player.bob_weight = 0.0f;
        game.player.prev_bob_weight = 0.0f;
    }
}

Vec3 game_player_render_position(const GameState& game, float alpha) {
    const float a = std::min(1.0f, std::max(0.0f, alpha));
    const Vec3& prev = game.player.prev_pos;
    const Vec3& curr = game.player.pos;
    return Vec3{prev.x + (curr.x - prev.x) * a, prev.y + (curr.y - prev.y) * a,
                prev.z + (curr.z - prev.z) * a};
}

FrameCamera game_camera(const GameState& game, const GameConfig& config, float alpha) {
    const float a = std::min(1.0f, std::max(0.0f, alpha));
    const PlayerState& player = game.player;
    FrameCamera camera;
    camera.pos = game_player_render_position(game, alpha);
    camera.pos.y += config.player.eye_height;
    camera.yaw_degrees = player.yaw_degrees;
    camera.pitch_degrees = player.pitch_degrees;
    camera.flashlight = player.flashlight;
    if (config.head_bob) {
        const float phase = player.prev_bob_phase + (player.bob_phase - player.prev_bob_phase) * a;
        const float weight = player.prev_bob_weight + (player.bob_weight - player.prev_bob_weight) * a;
        if (weight > 0.0f) {
            const float yaw = player.yaw_degrees * (kTwoPi / 360.0f);
            const float right_x = std::cos(yaw);
            const float right_z = std::sin(yaw);
            const float lateral = std::sin(phase) * 0.012f * weight;
            camera.pos.x += right_x * lateral;
            camera.pos.z += right_z * lateral;
            camera.pos.y += std::sin(phase * 2.0f) * 0.010f * weight;
            camera.yaw_degrees += std::sin(phase) * 0.12f * weight;
            camera.pitch_degrees += std::cos(phase * 2.0f) * 0.08f * weight;
        }
    }
    return camera;
}

void game_door_render_positions(const GameState& game, float alpha, Vec3* out_positions) {
    world_door_render_positions(game.world, alpha, out_positions);
}

}  // namespace sb
