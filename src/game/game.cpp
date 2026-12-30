#include "game/game.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>
#include <vector>

#include "core/fixed_step.h"
#include "game/save_game.h"

namespace sb {
namespace {

constexpr float kMaxPitch = 89.0f;
constexpr float kStepLength = 0.8f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kBobRadiansPerMetre = kTwoPi / kStepLength;

bool find_nearest_standable_player_position(const World& world, Vec3 origin, float half_extent,
                                                  Vec3& out_position) {
    if (!world_player_overlaps(world, origin, half_extent)) {
        out_position = origin;
        return true;
    }

    const NavGrid& nav = world.nav;
    float best_distance = std::numeric_limits<float>::infinity();
    bool found = false;
    for (int cz = 0; cz < nav.height; ++cz) {
        for (int cx = 0; cx < nav.width; ++cx) {
            if (!nav.walkable_cell(cx, cz)) continue;
            Vec3 candidate = nav.cell_center(cx, cz);
            candidate.y = origin.y;
            if (world_player_overlaps(world, candidate, half_extent)) continue;

            const float dx = candidate.x - origin.x;
            const float dz = candidate.z - origin.z;
            const float distance = dx * dx + dz * dz;
            if (distance < best_distance) {
                best_distance = distance;
                out_position = candidate;
                found = true;
            }
        }
    }
    return found;
}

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

void set_message(GameState& game, GameMessage message, int ticks) {
    if ((game.message == GameMessage::StoryLine && game.message_ticks > 0) || !game.story_queue.empty()) return;
    game.message = message;
    game.message_ticks = ticks;
}

void push_ui_click(GameState& game) {
    SoundEvent click;
    click.cue = SoundCue::UiClick;
    sound_push(game.sounds, click);
}

bool contains_point(const float bounds_min[3], const float bounds_max[3], Vec3 point) {
    return point.x >= bounds_min[0] && point.x <= bounds_max[0] &&
           point.y >= bounds_min[1] && point.y <= bounds_max[1] &&
           point.z >= bounds_min[2] && point.z <= bounds_max[2];
}

void add_campaign_flag(GameState& game, const std::string& flag) {
    if (!flag.empty() && std::find(game.campaign_flags.begin(), game.campaign_flags.end(), flag) ==
                             game.campaign_flags.end()) {
        game.campaign_flags.push_back(flag);
    }
}

std::vector<std::string> available_campaign_flags(const GameState& game) {
    std::vector<std::string> flags = game.campaign_flags;
    const auto add = [&](const std::string& flag) {
        if (!flag.empty() && std::find(flags.begin(), flags.end(), flag) == flags.end()) flags.push_back(flag);
    };
    for (std::size_t i = 0; i < game.map.pickups.size(); ++i) {
        const bool used = (i < game.pickup_taken.size() && game.pickup_taken[i] != 0u) ||
                          (i < game.note_read.size() && game.note_read[i] != 0u);
        if (used) add(game.map.pickups[i].sets_flag);
    }
    for (std::size_t i = 0; i < game.map.triggers.size() && i < game.trigger_fired.size(); ++i) {
        if (game.trigger_fired[i] != 0u) add(game.map.triggers[i].sets_flag);
    }
    return flags;
}

int required_pickup(const GameState& game, int door_index) {
    const std::string& id = game.map.doors[static_cast<std::size_t>(door_index)].required_item;
    for (std::size_t i = 0; i < game.map.pickups.size(); ++i) {
        if (game.map.pickups[i].id == id) return static_cast<int>(i);
    }
    return -1;
}

// A thrown object becomes a simulated bottle: released at the eye along the
// view direction, then flown by update_projectiles until it hits a surface.
void throw_object(GameState& game, const GameConfig& config) {
    const PlayerState& player = game.player;
    const float eye_height = config.player.eye_height +
                            (config.player.crouch_eye_height - config.player.eye_height) * player.crouch_blend;
    const Vec3 eye{player.pos.x, player.pos.y + eye_height, player.pos.z};
    const CameraBasis basis = camera_basis(player.yaw_degrees, player.pitch_degrees);

    ProjectileState projectile;
    projectile.pos = eye;
    projectile.prev_pos = eye;
    projectile.velocity = vec3_scale(basis.forward, config.items.throw_speed);
    projectile.age_ticks = 0;
    game.projectiles.push_back(projectile);
}

// Emits the landing cue and the enemy-facing noise event for a bottle impact.
void emit_projectile_impact(GameState& game, const GameConfig& config, Vec3 impact) {
    if (impact.y < 0.05f) impact.y = 0.05f;

    SoundEvent sound;
    sound.cue = SoundCue::BottleImpact;
    sound.spatial = true;
    sound.pos[0] = impact.x;
    sound.pos[1] = impact.y;
    sound.pos[2] = impact.z;
    sound.volume = 0.85f;
    sound_push(game.sounds, sound);

    NoiseEvent noise;
    noise.kind = NoiseKind::Impact;
    noise.pos = impact;
    noise.radius = config.items.throw_noise_radius;
    noise.tick = static_cast<uint32_t>(game.tick_count);
    noise_log_push(game.noise_log, noise);
}

// Flies every in-flight bottle one fixed tick. The bottle is swept as a ray
// against static geometry and current door boxes, and lands on the implicit
// floor (y = 0) at its body radius. Any surface contact stops the flight and
// emits the impact noise; there is no bounce.
void update_projectiles(GameState& game, const GameConfig& config) {
    const float dt = static_cast<float>(kTickSeconds);
    const float radius = config.items.projectile_radius;
    for (std::size_t i = 0; i < game.projectiles.size();) {
        ProjectileState& projectile = game.projectiles[i];
        projectile.prev_pos = projectile.pos;
        ++projectile.age_ticks;
        projectile.velocity.y -= config.items.throw_gravity * dt;
        const Vec3 step = vec3_scale(projectile.velocity, dt);
        const float step_len = vec3_length(step);

        bool landed = false;
        Vec3 impact{};
        if (step_len > 1e-6f) {
            const Vec3 dir = vec3_scale(step, 1.0f / step_len);
            RayHit hit;
            world_raycast(game.world, projectile.pos, dir, step_len + radius, hit);
            if (hit.hit) {
                // Rest the bottle surface on the collider it struck.
                impact = vec3_add(hit.point, vec3_scale(hit.normal, radius));
                landed = true;
            }
        }
        if (!landed) {
            const Vec3 next = vec3_add(projectile.pos, step);
            if (next.y <= radius) {
                const float denom = next.y - projectile.pos.y;
                const float t = denom < -1e-6f ? (radius - projectile.pos.y) / denom : 0.0f;
                const float clamped = std::min(1.0f, std::max(0.0f, t));
                impact = vec3_add(projectile.pos, vec3_scale(step, clamped));
                impact.y = radius;
                landed = true;
            } else {
                projectile.pos = next;
            }
        }
        if (!landed && projectile.age_ticks >= config.items.throw_max_flight_ticks) {
            // Safety net for maps without reachable floors: force the landing.
            impact = projectile.pos;
            impact.y = std::max(radius, projectile.pos.y);
            landed = true;
        }
        if (landed) {
            emit_projectile_impact(game, config, impact);
            projectile = game.projectiles.back();
            game.projectiles.pop_back();
            continue;
        }
        ++i;
    }
}

bool initialize_owned_map(GameState& game, uint64_t seed, const GameConfig& config, std::string& error) {
    error.clear();
    if (!(config.player.half_extent > 0.0f) || !(config.player.height > 0.0f) ||
        !(config.player.eye_height > 0.0f) || !(config.player.walk_speed > 0.0f) ||
        !(config.player.fast_speed > 0.0f) || !(config.player.skin_width >= 0.0f)) {
        error = "player config has invalid dimensions or speeds";
        return false;
    }
    if (!(config.items.throw_speed > 0.0f) || !(config.items.throw_gravity > 0.0f) ||
        !(config.items.projectile_radius > 0.0f) || config.items.throw_max_flight_ticks <= 0) {
        error = "throw config has invalid speeds, radius or flight cap";
        return false;
    }
    game.seed = seed;
    if (!world_init(game.map, game.world, error)) return false;
    if (!check_movement_safety(game.world, config, error)) return false;
    if (game.map.has_enemy && !enemy_init(game.map, game.world, config.enemy, game.enemy, error)) return false;
    game.additional_enemies.clear();
    for (std::size_t i = 1; i < game.map.enemies.size(); ++i) {
        EnemyConfig enemy_config = config.enemy;
        for (const auto& entry : game.map.enemies[i].tuning) enemy_set_tuning(enemy_config, entry.first, entry.second);
        EnemyState additional;
        if (!enemy_init(game.map, game.map.enemies[i], game.world, enemy_config, additional, error)) return false;
        game.additional_enemies.push_back(std::move(additional));
    }

    game.player.pos = Vec3{game.map.spawn_pos[0], game.map.spawn_pos[1], game.map.spawn_pos[2]};
    game.player.prev_pos = game.player.pos;
    game.player.yaw_degrees = game.map.spawn_yaw_degrees;
    game.player.pitch_degrees = 0.0f;
    game.player.flashlight = false;
    game.player.battery = 0.0f;
    game.flashlight_owned = false;
    game.campaign_flags.clear();
    game.level_states.clear();
    game.requested_level.clear();
    game.player.crouched = false;
    game.player.crouch_blend = 0.0f;
    game.player.prev_crouch_blend = 0.0f;
    game.player.hide_blend = 0.0f;
    game.player.prev_hide_blend = 0.0f;
    game.hide_eye_height = 0.0f;
    game.hide_transition_valid = false;
    game.hiding_spot = -1;
    game.reading_note = -1;
    game.note_read.assign(game.map.pickups.size(), 0u);
    game.batteries = 0;
    game.throwables = 0;
    game.projectiles.clear();
    game.message_item = -1;
    game.message_trigger = -1;
    game.trigger_fired.assign(game.map.triggers.size(), 0u);
    rng_seed(game.rng, seed);
    game.tick_count = 0;
    game.reload_count = 0;
    game.noclip = false;
    game.step_distance = 0.0f;
    noise_log_clear(game.noise_log);
    game.noise_cursor = 0;
    game.failed = false;
    game.pickup_taken.assign(game.map.pickups.size(), 0u);
    game.scare_triggered.assign(game.map.scares.size(), 0u);
    game.scare_pending.assign(game.map.scares.size(), 0u);
    game.active_scare = -1;
    game.scare_elapsed_ticks = 0;
    game.inventory.clear();
    game.message = GameMessage::None;
    game.message_ticks = 0;
    game.story_queue.clear();
    game.fail_count = 0;
    game.door_target_before.assign(game.world.doors.size(), 0);
    game.door_progress_before.assign(game.world.doors.size(), 0.0f);
    plan_initialize(game.plan, game.map);
    game_sync_enemy_wake(game, config);
    return true;
}

}  // namespace

bool game_start(GameState& game, const RuntimeMap& map, uint64_t seed, const GameConfig& config,
                std::string& error) {
    GameState fresh;
    fresh.map = map;
    if (!initialize_owned_map(fresh, seed, config, error)) return false;
    if (!game_set_checkpoint(fresh, error)) return false;
    game = std::move(fresh);
    return true;
}

const CampaignMapState* find_campaign_state(const std::vector<CampaignMapState>& states,
                                            const std::string& map_name) {
    for (const CampaignMapState& state : states) {
        if (state.map_name == map_name) return &state;
    }
    return nullptr;
}

CampaignMapState campaign_capture_map(const GameState& game) {
    CampaignMapState state;
    state.map_name = game.map.name;
    for (std::size_t i = 0; i < game.map.doors.size() && i < game.world.doors.size(); ++i) {
        state.door_ids.push_back(game.map.doors[i].id);
        state.door_open_target.push_back(game.world.doors[i].open_target ? 1u : 0u);
        state.door_progress.push_back(game.world.doors[i].progress);
    }
    state.pickup_taken = game.pickup_taken;
    state.note_read = game.note_read;
    for (const MapPickup& pickup : game.map.pickups) {
        state.pickup_ids.push_back(pickup.id);
        state.pickup_kinds.push_back(pickup.kind);
    }
    state.trigger_fired = game.trigger_fired;
    for (const MapTrigger& trigger : game.map.triggers) state.trigger_ids.push_back(trigger.id);
    state.scare_triggered = game.scare_triggered;
    state.scare_pending = game.scare_pending;
    for (const MapScare& scare : game.map.scares) state.scare_ids.push_back(scare.id);
    state.plan_lines_in_hand = game.plan.lines_in_hand;
    state.plan_visited_rooms = game.plan.visited_rooms;
    state.plan_order = game.plan.order;
    state.plan_unreachable_ticks = game.plan.unreachable_ticks;
    for (std::size_t i = 0; i < game.map.draft_walls.size() && i < game.world.drafts.size(); ++i) {
        state.draft_wall_ids.push_back(game.map.draft_walls[i].id);
        state.draft_wall_drawn.push_back(game.world.drafts[i].drawn ? 1u : 0u);
        state.draft_wall_set.push_back(game.world.drafts[i].set ? 1u : 0u);
        state.draft_wall_progress.push_back(game.world.drafts[i].progress);
    }
    return state;
}


bool game_set_checkpoint(GameState& game, std::string& error) {
    error.clear();
    if (game.failed || game.noclip || game.plan.open || !game.requested_level.empty()) {
        error = "cannot capture a checkpoint in the current game state";
        return false;
    }

    GameCheckpoint checkpoint;
    checkpoint.floor = campaign_capture_map(game);
    checkpoint.others = game.level_states;
    checkpoint.inventory = game.inventory;
    checkpoint.flags = available_campaign_flags(game);
    checkpoint.batteries = game.batteries;
    checkpoint.throwables = game.throwables;
    checkpoint.flashlight_owned = game.flashlight_owned;
    checkpoint.battery = game.player.battery;
    checkpoint.pos = game.player.pos;
    checkpoint.yaw = game.player.yaw_degrees;
    if (!game_save_to_json(game, checkpoint.snapshot_json, error, false)) return false;
    game.checkpoint = std::move(checkpoint);
    return true;
}

namespace {
bool restore_campaign_map_state(GameState& next, const CampaignMapState& saved, std::string& error) {
        if (saved.door_ids.size() != next.map.doors.size() ||
        saved.door_open_target.size() != next.map.doors.size() ||
        saved.door_progress.size() != next.map.doors.size() ||
        saved.pickup_ids.size() != next.map.pickups.size() ||
        saved.pickup_kinds.size() != next.map.pickups.size() ||
        saved.pickup_taken.size() != next.map.pickups.size() ||
        saved.note_read.size() != next.map.pickups.size() ||
        saved.trigger_ids.size() != next.map.triggers.size() ||
        saved.trigger_fired.size() != next.map.triggers.size() ||
        saved.scare_ids.size() != next.map.scares.size() ||
        saved.scare_triggered.size() != next.map.scares.size() ||
        saved.scare_pending.size() != next.map.scares.size() ||
         saved.draft_wall_ids.size() != next.map.draft_walls.size() ||
         saved.draft_wall_drawn.size() != next.map.draft_walls.size() ||
         saved.draft_wall_set.size() != next.map.draft_walls.size() ||
         saved.draft_wall_progress.size() != next.map.draft_walls.size() ||
         saved.plan_lines_in_hand < 0 ||
         saved.plan_lines_in_hand > next.map.line_stock + static_cast<int>(next.map.draft_walls.size()) ||
         saved.plan_order.size() > next.map.draft_walls.size() ||
         saved.plan_lines_in_hand + static_cast<int>(saved.plan_order.size()) != next.map.line_stock ||
         saved.plan_unreachable_ticks < 0 ||
         saved.plan_unreachable_ticks > static_cast<int>(std::ceil(next.map.smudge_seconds * 60.0f)) ||
         (saved.plan_order.empty() && saved.plan_unreachable_ticks != 0)) {
        error = "saved progress for active map has incompatible array sizes";
        return false;
    }
    for (std::size_t i = 0; i < next.map.doors.size(); ++i) {
        if (saved.door_ids[i] != next.map.doors[i].id ||
            !std::isfinite(saved.door_progress[i]) || saved.door_progress[i] < 0.0f ||
            saved.door_progress[i] > 1.0f || saved.door_open_target[i] > 1u) {
            error = "saved progress for active map has incompatible door data";
            return false;
        }
    }
    for (std::size_t i = 0; i < next.map.pickups.size(); ++i) {
        if (saved.pickup_ids[i] != next.map.pickups[i].id ||
            saved.pickup_kinds[i] != next.map.pickups[i].kind ||
            saved.pickup_taken[i] > 1u || saved.note_read[i] > 1u ||
            (saved.note_read[i] != 0u && next.map.pickups[i].kind != "note")) {
            error = "saved progress for active map has incompatible pickup data";
            return false;
        }
    }
    for (std::size_t i = 0; i < next.map.triggers.size(); ++i) {
        if (saved.trigger_ids[i] != next.map.triggers[i].id || saved.trigger_fired[i] > 1u) {
            error = "saved progress for active map has incompatible trigger data";
            return false;
        }
    }
    for (std::size_t i = 0; i < next.map.scares.size(); ++i) {
        if (saved.scare_ids[i] != next.map.scares[i].id ||
            saved.scare_triggered[i] > 1u || saved.scare_pending[i] > 1u ||
            (saved.scare_triggered[i] != 0u && saved.scare_pending[i] != 0u)) {
            error = "saved progress for active map has incompatible scare data";
            return false;
        }
    }
    for (std::size_t i = 0; i < next.map.draft_walls.size(); ++i) {
        if (saved.draft_wall_ids[i] != next.map.draft_walls[i].id ||
            saved.draft_wall_drawn[i] > 1u || saved.draft_wall_set[i] > 1u ||
            !std::isfinite(saved.draft_wall_progress[i]) ||
            saved.draft_wall_progress[i] < 0.0f || saved.draft_wall_progress[i] > 1.0f ||
            (saved.draft_wall_set[i] != 0u &&
             (!next.map.draft_walls[i].set || next.map.draft_walls[i].kind != "pencil" ||
              saved.draft_wall_drawn[i] == 0u))) {
            error = "saved progress for active map has incompatible draft-wall data";
            return false;
        }
        MapDraftWall& authored = next.map.draft_walls[i];
        DraftWallState& state = next.world.drafts[i];
        authored.drawn = saved.draft_wall_drawn[i] != 0u;
        authored.set = saved.draft_wall_set[i] != 0u;
        state.drawn = authored.drawn;
        state.set = authored.set;
        state.progress = saved.draft_wall_progress[i];
        state.prev_progress = state.progress;
    }
    std::vector<uint8_t> seen_order(next.map.draft_walls.size(), 0u);
    for (uint8_t slot : saved.plan_order) {
        if (static_cast<std::size_t>(slot) >= next.map.draft_walls.size() ||
            seen_order[slot] != 0u ||
            next.map.draft_walls[slot].kind != "pencil" ||
            saved.draft_wall_drawn[slot] == 0u || saved.draft_wall_set[slot] != 0u) {
            error = "saved plan order contains an invalid draft wall";
            return false;
        }
        const std::string& pair_id = next.map.draft_walls[slot].pair;
        if (!pair_id.empty()) {
            for (uint8_t previous = 0; previous < seen_order.size(); ++previous) {
                if (seen_order[previous] != 0u && next.map.draft_walls[previous].id == pair_id) {
                    error = "saved plan order contains both halves of a paired line";
                    return false;
                }
            }
        }
        seen_order[slot] = 1u;
    }
    const std::size_t room_count = next.map.plan_rooms.size();
    const uint32_t valid_rooms = room_count >= 32u ? 0xffffffffu :
        (room_count == 0u ? 0u : (uint32_t{1} << room_count) - 1u);
    if ((saved.plan_visited_rooms & ~valid_rooms) != 0u) {
        error = "saved plan visitation references a missing room";
        return false;
    }
    next.plan.lines_in_hand = saved.plan_lines_in_hand;
    next.plan.visited_rooms = saved.plan_visited_rooms;
    next.plan.order = saved.plan_order;
    next.plan.unreachable_ticks = saved.plan_unreachable_ticks;
    next.plan.open = false;
    next.plan.cursor = -1;
    world_rebuild_nav(next.world);

    next.pickup_taken = saved.pickup_taken;
    next.note_read = saved.note_read;
    next.trigger_fired = saved.trigger_fired;
    next.scare_triggered = saved.scare_triggered;
    next.scare_pending = saved.scare_pending;
    for (std::size_t i = 0; i < next.world.doors.size(); ++i) {
        DoorState& door = next.world.doors[i];
        door.open_target = saved.door_open_target[i] != 0u;
        door.progress = saved.door_progress[i];
        door.prev_progress = door.progress;
        const bool has_key = next.map.doors[i].required_item.empty() ||
                             game_has_item(next, next.map.doors[i].required_item);
        const bool has_flag = game_has_flag(next, next.map.doors[i].required_flag);
        if (!has_key || !has_flag) {
            if (door.open_target || door.progress > 0.0001f) {
                error = "saved active-map door is open without its required campaign state";
                return false;
            }
        } else {
            world_unlock_door(next.world, static_cast<int>(i));
        }
    }
    // The restored checkpoint is now the active map state, not a second
    // copy in the campaign snapshot list. It will be snapshotted again
    // when this floor is left.
    next.level_states.erase(std::remove_if(next.level_states.begin(), next.level_states.end(),
        [&](const CampaignMapState& state) { return state.map_name == next.map.name; }),
        next.level_states.end());
    return true;
}
}  // namespace

bool game_enter_level(const GameState& current, const RuntimeMap& next_map, const GameConfig& config,
                      GameState& out, std::string& error) {
    error.clear();
    if (current.failed || current.noclip || current.hiding_spot >= 0 ||
        current.reading_note >= 0 || current.plan.open) {
        error = "cannot change levels while the player is in a modal or failed state";
        return false;
    }
    if (next_map.name.empty() || next_map.name == current.map.name) {
        error = "destination map must have a different non-empty name";
        return false;
    }

    GameState next;
    next.map = next_map;
    if (!initialize_owned_map(next, current.seed, config, error)) return false;
    next.inventory = current.inventory;
    next.batteries = current.batteries;
    next.throwables = current.throwables;
    next.flashlight_owned = current.flashlight_owned;
    next.player.battery = current.player.battery;
    next.player.flashlight = current.player.flashlight && next.flashlight_owned && next.player.battery > 0.0f;
    next.campaign_flags = available_campaign_flags(current);
    next.level_states = current.level_states;
    next.rng.state = current.rng.state;
    next.tick_count = current.tick_count;
    next.reload_count = current.reload_count;
    next.fail_count = current.fail_count;

    CampaignMapState departed = campaign_capture_map(current);
    auto old_state = std::find_if(next.level_states.begin(), next.level_states.end(),
        [&](const CampaignMapState& state) { return state.map_name == departed.map_name; });
    if (old_state == next.level_states.end()) next.level_states.push_back(std::move(departed));
    else *old_state = std::move(departed);

    const CampaignMapState* saved = find_campaign_state(next.level_states, next.map.name);
    if (saved != nullptr && !restore_campaign_map_state(next, *saved, error)) return false;

    game_sync_enemy_wake(next, config);
    game_update_doors(next);
    next.door_target_before.resize(next.world.doors.size());
    next.door_progress_before.resize(next.world.doors.size());
    for (std::size_t i = 0; i < next.world.doors.size(); ++i) {
        next.door_target_before[i] = next.world.doors[i].open_target ? 1u : 0u;
        next.door_progress_before[i] = next.world.doors[i].progress;
    }
    Vec3 safe_spawn{};
    if (!find_nearest_standable_player_position(next.world, next.player.pos,
                                                 config.player.half_extent, safe_spawn)) {
        error = "destination floor has no free position near its spawn";
        return false;
    }
    next.player.pos = safe_spawn;
    next.player.prev_pos = safe_spawn;
    if (!game_set_checkpoint(next, error)) return false;
    out = std::move(next);
    return true;
}

bool game_reload(GameState& game, const RuntimeMap& map, const GameConfig& config, std::string& error) {
    error.clear();
    RuntimeMap new_map = map;
    World new_world;
    if (!world_init(new_map, new_world, error)) return false;
    if (!check_movement_safety(new_world, config, error)) return false;
    EnemyState new_enemy;
    if (!enemy_init(new_map, new_world, config.enemy, new_enemy, error)) return false;

    const float old_yaw = game.player.yaw_degrees;
    const float old_pitch = game.player.pitch_degrees;
    // If the player was hiding, step out of the nook first so the kept
    // position is a legal standing spot in the reloaded world.
    Vec3 stand_pos = game.player.pos;
    if (game.hiding_spot >= 0 &&
        static_cast<std::size_t>(game.hiding_spot) < game.map.hiding_spots.size()) {
        const MapHidingSpot& spot = game.map.hiding_spots[static_cast<std::size_t>(game.hiding_spot)];
        stand_pos = Vec3{spot.pos[0], spot.pos[1], spot.pos[2]};
    }
    const bool keep_pos = !world_player_overlaps(new_world, stand_pos, config.player.half_extent);

    Vec3 new_pos = keep_pos ? stand_pos : Vec3{new_map.spawn_pos[0], new_map.spawn_pos[1], new_map.spawn_pos[2]};
    game.map = std::move(new_map);
    game.world = std::move(new_world);
    plan_initialize(game.plan, game.map);
    game.enemy = std::move(new_enemy);
    game.player.pos = new_pos;
    game.player.prev_pos = new_pos;
    game.player.yaw_degrees = old_yaw;
    game.player.pitch_degrees = old_pitch;
    game.player.flashlight = false;
    game.player.battery = 0.0f;
    game.flashlight_owned = false;
    game.campaign_flags.clear();
    game.level_states.clear();
    game.requested_level.clear();
    game.player.prev_bob_phase = game.player.bob_phase;
    game.player.prev_bob_weight = game.player.bob_weight;
    game.player.hide_blend = 0.0f;
    game.player.prev_hide_blend = 0.0f;
    game.hide_eye_height = 0.0f;
    game.hide_transition_valid = false;
    game.hiding_spot = -1;
    game.reading_note = -1;
    game.note_read.assign(game.map.pickups.size(), 0u);
    game.step_distance = 0.0f;
    noise_log_clear(game.noise_log);
    game.noise_cursor = 0;
    game.failed = false;
    game.pickup_taken.assign(game.map.pickups.size(), 0u);
    game.scare_triggered.assign(game.map.scares.size(), 0u);
    game.scare_pending.assign(game.map.scares.size(), 0u);
    game.active_scare = -1;
    game.scare_elapsed_ticks = 0;
    game.inventory.clear();
    game.batteries = 0;
    game.throwables = 0;
    game.projectiles.clear();
    game.message_item = -1;
    game.message_trigger = -1;
    game.trigger_fired.assign(game.map.triggers.size(), 0u);
    game.message = GameMessage::None;
    game.message_ticks = 0;
    game.story_queue.clear();
    game.door_target_before.assign(game.world.doors.size(), 0);
    game.door_progress_before.assign(game.world.doors.size(), 0.0f);
    ++game.reload_count;
    game_sync_enemy_wake(game, config);
    game.checkpoint.reset();
    if (!game_set_checkpoint(game, error)) return false;
    return true;
}

bool game_retry(GameState& game, const GameConfig& config, std::string& error) {
    const int failures = game.fail_count;
    const std::optional<GameCheckpoint> checkpoint = game.checkpoint;
    GameState restarted;
    if (checkpoint.has_value() && !checkpoint->snapshot_json.empty()) {
        // Runtime plan edits mutate MapDraftWall::drawn/set as well as World. Start
        // the loader from clean authored definitions so enemy_init does not treat a
        // saved player wall as an authored patrol obstruction; the save below restores
        // the exact checkpoint wall state after initialization.
        RuntimeMap load_map = game.map;
        for (MapDraftWall& wall : load_map.draft_walls) {
            wall.drawn = false;
            wall.set = false;
        }
        if (!game_load_from_json(checkpoint->snapshot_json, load_map, config, restarted, error, true)) {
            return false;
        }
        if (!restore_campaign_map_state(restarted, checkpoint->floor, error)) return false;
        game_update_doors(restarted);
        restarted.door_target_before.resize(restarted.world.doors.size());
        restarted.door_progress_before.resize(restarted.world.doors.size());
        for (std::size_t i = 0; i < restarted.world.doors.size(); ++i) {
            restarted.door_target_before[i] = restarted.world.doors[i].open_target ? 1u : 0u;
            restarted.door_progress_before[i] = restarted.world.doors[i].progress;
        }
        restarted.checkpoint = checkpoint;
    } else {
        restarted.map = game.map;
        if (!initialize_owned_map(restarted, game.seed, config, error)) return false;
        if (!game_set_checkpoint(restarted, error)) return false;
    }

    // A checkpoint never preserves an enemy's position: retry always starts each
    // authored enemy at its spawn. Do not rerun enemy_init's authored patrol-clearance
    // checks here: a player-drawn plan wall can legitimately block a patrol node.
    const auto reset_enemy = [&](const MapEnemy& data, const EnemyConfig& enemy_config,
                                 EnemyState& out) {
        enemy_reset_from_map(data, enemy_config, out);
        for (const MapHidingSpot& spot : restarted.map.hiding_spots) {
            out.hides.push_back(Vec3{spot.pos[0], 0.0f, spot.pos[2]});
        }
    };
    if (restarted.map.has_enemy) {
        const MapEnemy& primary_data = restarted.map.enemies.empty()
            ? restarted.map.enemy : restarted.map.enemies.front();
        reset_enemy(primary_data, config.enemy, restarted.enemy);
    } else {
        restarted.enemy = EnemyState{};
    }
    restarted.additional_enemies.clear();
    for (std::size_t i = 1; i < restarted.map.enemies.size(); ++i) {
        EnemyConfig enemy_config = config.enemy;
        for (const auto& entry : restarted.map.enemies[i].tuning) {
            enemy_set_tuning(enemy_config, entry.first, entry.second);
        }
        EnemyState additional;
        reset_enemy(restarted.map.enemies[i], enemy_config, additional);
        restarted.additional_enemies.push_back(std::move(additional));
    }
    game_sync_enemy_wake(restarted, config);
    restarted.sounds = game.sounds;
    restarted.fail_count = failures;
    restarted.failed = false;
    game = std::move(restarted);
    return true;
}

void game_apply_look(GameState& game, float mouse_dx, float mouse_dy, const GameConfig& config) {
    if (game.failed) return;
    PlayerState& player = game.player;
    player.yaw_degrees = wrap_yaw(player.yaw_degrees + mouse_dx * config.look_degrees_per_pixel);
    const float pitch_delta = mouse_dy * config.look_degrees_per_pixel * (config.invert_y ? 1.0f : -1.0f);
    player.pitch_degrees += pitch_delta;
    if (player.pitch_degrees > kMaxPitch) player.pitch_degrees = kMaxPitch;
    if (player.pitch_degrees < -kMaxPitch) player.pitch_degrees = -kMaxPitch;
    // While hidden the view stays inside the nook's authored cone.
    if (game.hiding_spot >= 0 &&
        static_cast<std::size_t>(game.hiding_spot) < game.map.hiding_spots.size()) {
        const MapHidingSpot& spot = game.map.hiding_spots[static_cast<std::size_t>(game.hiding_spot)];
        float delta = std::fmod(spot.hide_yaw_degrees - player.yaw_degrees + 540.0f, 360.0f) - 180.0f;
        if (delta < -180.0f) delta += 360.0f;
        if (delta > spot.yaw_limit_degrees) {
            player.yaw_degrees = wrap_yaw(spot.hide_yaw_degrees - spot.yaw_limit_degrees);
        } else if (delta < -spot.yaw_limit_degrees) {
            player.yaw_degrees = wrap_yaw(spot.hide_yaw_degrees + spot.yaw_limit_degrees);
        }
        if (player.pitch_degrees > spot.pitch_limit_degrees) player.pitch_degrees = spot.pitch_limit_degrees;
        if (player.pitch_degrees < -spot.pitch_limit_degrees) player.pitch_degrees = -spot.pitch_limit_degrees;
    }
    if (game.hide_transition_valid) {
        if (game.hiding_spot >= 0) {
            game.hide_transition_to_yaw = player.yaw_degrees;
            game.hide_transition_to_pitch = player.pitch_degrees;
        } else if (player.hide_blend > 0.0f) {
            game.hide_transition_from_yaw = player.yaw_degrees;
            game.hide_transition_from_pitch = player.pitch_degrees;
        }
    }
}

bool game_has_item(const GameState& game, const std::string& item_id) {
    return std::find(game.inventory.begin(), game.inventory.end(), item_id) != game.inventory.end();
}

bool game_has_flashlight(const GameState& game) {
    return game.flashlight_owned;
}

bool game_is_hidden(const GameState& game) {
    return game.hiding_spot >= 0;
}

void emit_hide_noise(GameState& game, const GameConfig& config, Vec3 pos) {
    SoundEvent rustle;
    rustle.cue = SoundCue::HideRustle;
    rustle.spatial = true;
    rustle.pos[0] = pos.x;
    rustle.pos[1] = pos.y + 0.3f;
    rustle.pos[2] = pos.z;
    rustle.volume = 0.7f;
    sound_push(game.sounds, rustle);

    NoiseEvent noise;
    noise.kind = NoiseKind::Footstep;
    noise.pos = pos;
    noise.radius = config.items.hide_noise_radius;
    noise.tick = static_cast<uint32_t>(game.tick_count);
    noise_log_push(game.noise_log, noise);
}

float hide_camera_ease(float value) {
    const float t = std::clamp(value, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

Vec3 hide_camera_position(const GameState& game, float blend = -1.0f) {
    if (!game.hide_transition_valid) return game.player.pos;
    const float t = hide_camera_ease(blend < 0.0f ? game.player.hide_blend : blend);
    return Vec3{
        game.hide_transition_from_pos.x +
            (game.hide_transition_to_pos.x - game.hide_transition_from_pos.x) * t,
        game.hide_transition_from_pos.y +
            (game.hide_transition_to_pos.y - game.hide_transition_from_pos.y) * t,
        game.hide_transition_from_pos.z +
            (game.hide_transition_to_pos.z - game.hide_transition_from_pos.z) * t,
    };
}

float hide_camera_yaw(const GameState& game, float blend = -1.0f) {
    if (!game.hide_transition_valid) return game.player.yaw_degrees;
    const float t = hide_camera_ease(blend < 0.0f ? game.player.hide_blend : blend);
    const float delta = std::remainder(game.hide_transition_to_yaw - game.hide_transition_from_yaw, 360.0f);
    return game.hide_transition_from_yaw + delta * t;
}

float hide_camera_pitch(const GameState& game, float blend = -1.0f) {
    if (!game.hide_transition_valid) return game.player.pitch_degrees;
    const float t = hide_camera_ease(blend < 0.0f ? game.player.hide_blend : blend);
    return game.hide_transition_from_pitch +
           (game.hide_transition_to_pitch - game.hide_transition_from_pitch) * t;
}

// Entering a nook eases the first-person camera into its authored hide
// position instead of teleporting the view. No visible player body is drawn.
void enter_hiding_spot(GameState& game, const GameConfig& config, int spot_index) {
    PlayerState& player = game.player;
    const MapHidingSpot& spot = game.map.hiding_spots[static_cast<std::size_t>(spot_index)];
    const Vec3 current_camera_pos = hide_camera_position(game);
    const float current_camera_yaw = hide_camera_yaw(game);
    const float current_camera_pitch = hide_camera_pitch(game);
    game.hide_transition_from_pos = current_camera_pos;
    game.hide_transition_to_pos = Vec3{spot.hide_pos[0], spot.hide_pos[1], spot.hide_pos[2]};
    game.hide_transition_from_yaw = current_camera_yaw;
    game.hide_transition_to_yaw = spot.hide_yaw_degrees;
    game.hide_transition_from_pitch = current_camera_pitch;
    game.hide_transition_to_pitch = 0.0f;
    game.hide_transition_valid = true;
    game.hide_eye_height = spot.eye_height;
    game.hiding_spot = spot_index;
    player.hide_blend = 0.0f;
    player.prev_hide_blend = 0.0f;
    player.pos = game.hide_transition_to_pos;
    player.prev_pos = player.pos;
    player.yaw_degrees = spot.hide_yaw_degrees;
    player.pitch_degrees = 0.0f;
    player.crouched = false;
    player.bob_weight = 0.0f;
    player.prev_bob_weight = 0.0f;
    game.step_distance = 0.0f;
    if (player.flashlight) {
        player.flashlight = false;
        NoiseEvent noise;
        noise.kind = NoiseKind::Flashlight;
        noise.pos = player.pos;
        noise.radius = 1.2f;
        noise.tick = static_cast<uint32_t>(game.tick_count);
        noise_log_push(game.noise_log, noise);
    }
    emit_hide_noise(game, config, player.pos);
}

// Leaving reverses the camera path so the view rises and clears the nook.
void leave_hiding_spot(GameState& game, const GameConfig& config) {
    PlayerState& player = game.player;
    const MapHidingSpot& spot = game.map.hiding_spots[static_cast<std::size_t>(game.hiding_spot)];
    game.hide_eye_height = spot.eye_height;
    const Vec3 current_camera_pos = hide_camera_position(game);
    const float current_camera_yaw = hide_camera_yaw(game);
    const float current_camera_pitch = hide_camera_pitch(game);
    // hide_blend is always 1 while leaving: it interpolates the saved hidden
    // camera position (to_pos) back to the stand position (from_pos).
    game.hide_transition_from_pos = Vec3{spot.pos[0], spot.pos[1], spot.pos[2]};
    game.hide_transition_to_pos = current_camera_pos;
    game.hide_transition_from_yaw = player.yaw_degrees;
    game.hide_transition_to_yaw = current_camera_yaw;
    game.hide_transition_from_pitch = player.pitch_degrees;
    game.hide_transition_to_pitch = current_camera_pitch;
    game.hide_transition_valid = true;
    game.hiding_spot = -1;
    player.hide_blend = 1.0f;
    player.prev_hide_blend = 1.0f;
    player.pos = Vec3{spot.pos[0], spot.pos[1], spot.pos[2]};
    player.prev_pos = player.pos;
    player.crouched = false;
    game.step_distance = 0.0f;
    emit_hide_noise(game, config, player.pos);
}


void game_sync_enemy_wake(GameState& game, const GameConfig& config) {
    const auto sync = [&](EnemyState& state, const MapEnemy& definition) {
        if (definition.wake_flag.empty() || !game_has_flag(game, definition.wake_flag)) {
            if (!definition.wake_flag.empty()) state.active = false;
            return;
        }
        if (state.active) return;
        EnemyConfig enemy_config = config.enemy;
        for (const auto& entry : definition.tuning) enemy_set_tuning(enemy_config, entry.first, entry.second);
        enemy_reset_from_map(definition, enemy_config, state);
        state.hides.clear();
        for (const MapHidingSpot& spot : game.map.hiding_spots) {
            state.hides.push_back(Vec3{spot.pos[0], 0.0f, spot.pos[2]});
        }
    };
    if (game.map.has_enemy) {
        const MapEnemy& primary = game.map.enemies.empty() ? game.map.enemy : game.map.enemies.front();
        sync(game.enemy, primary);
    }
    for (std::size_t i = 0; i < game.additional_enemies.size() && i + 1u < game.map.enemies.size(); ++i) {
        sync(game.additional_enemies[i], game.map.enemies[i + 1u]);
    }
}

bool game_has_flag(const GameState& game, const std::string& flag) {
    if (flag.empty()) return true;
    if (std::find(game.campaign_flags.begin(), game.campaign_flags.end(), flag) != game.campaign_flags.end()) {
        return true;
    }
    for (std::size_t i = 0; i < game.map.pickups.size(); ++i) {
        const bool used = (i < game.pickup_taken.size() && game.pickup_taken[i] != 0u) ||
                          (i < game.note_read.size() && game.note_read[i] != 0u);
        if (used && game.map.pickups[i].sets_flag == flag) return true;
    }
    for (std::size_t i = 0; i < game.map.triggers.size() && i < game.trigger_fired.size(); ++i) {
        // A story sequence produces its flag only after the final queued line;
        // firing the trigger must not skip the dialogue or wake its enemy early.
        if (game.trigger_fired[i] != 0u && game.map.triggers[i].lines.empty() &&
            game.map.triggers[i].sets_flag == flag) return true;
    }
    return false;
}

const char* game_objective_key(const GameState& game) {
    for (const MapObjective& objective : game.map.objectives) {
        if (!game_has_flag(game, objective.done_flag)) return objective.text_key.c_str();
    }
    return nullptr;
}

void game_update_doors(GameState& game) {
    for (std::size_t i = 0; i < game.map.doors.size() && i < game.world.doors.size(); ++i) {
        const MapDoor& door = game.map.doors[i];
        // A door with only a flag opens by itself to the player; one that also
        // needs an item still waits for the player to use it.
        if (game.world.doors[i].locked && door.required_item.empty() && !door.required_flag.empty() &&
            game_has_flag(game, door.required_flag)) {
            world_unlock_door(game.world, static_cast<int>(i));
        }
    }
}

const char* game_item_label(const GameState& game, const std::string& item_id) {
    for (const MapPickup& pickup : game.map.pickups) {
        if (pickup.id == item_id) return pickup.label.c_str();
    }
    return nullptr;
}

const char* game_message_key(GameMessage message) {
    switch (message) {
        case GameMessage::KeyAcquired: return "hud_key_acquired";
        case GameMessage::DoorLocked: return "hud_locked_message";
        case GameMessage::DoorUnlocked: return "hud_unlocked_message";
        case GameMessage::ItemFull: return "hud_item_full";
        case GameMessage::BatteryReplaced: return "hud_battery_replaced";
        case GameMessage::NoBattery: return "hud_no_battery";
        case GameMessage::NoThrowable: return "hud_no_throwable";
        case GameMessage::NoFlashlight: return "hud_no_flashlight";
        case GameMessage::FlashlightDead: return "hud_flashlight_dead";
        case GameMessage::DoorSealed: return "hud_sealed";
        case GameMessage::Trigger: break;  // the text comes from the trigger itself
        case GameMessage::PlanSmudged: return "hud_plan_smudged";
        case GameMessage::StoryLine: break;  // text is the front queued story key
        case GameMessage::None: break;
    }
    return nullptr;
}

InteractionTarget game_interaction_target(const GameState& game, const GameConfig& config) {
    InteractionTarget target;
    if (game.failed) return target;
    if (game.hiding_spot >= 0) {
        target.kind = InteractionKind::LeaveHiding;
        target.index = game.hiding_spot;
        return target;
    }
    if (game.reading_note >= 0) return target;

    const PlayerState& player = game.player;
    const float eye_height =
        config.player.eye_height + (config.player.crouch_eye_height - config.player.eye_height) * player.crouch_blend;
    const Vec3 eye{player.pos.x, player.pos.y + eye_height, player.pos.z};
    const CameraBasis basis = camera_basis(player.yaw_degrees, player.pitch_degrees);
    RayHit world_hit;
    world_raycast(game.world, eye, basis.forward, config.interact_reach, world_hit);
    float nearest = world_hit.hit ? world_hit.distance : config.interact_reach + 1.0f;

    for (std::size_t i = 0; i < game.map.pickups.size(); ++i) {
        if (i < game.pickup_taken.size() && game.pickup_taken[i] != 0u) continue;
        const MapPickup& pickup = game.map.pickups[i];
        Aabb bounds;
        for (int axis = 0; axis < 3; ++axis) {
            bounds.min[axis] = pickup.pos[axis] + pickup.bounds_min[axis];
            bounds.max[axis] = pickup.pos[axis] + pickup.bounds_max[axis];
        }
        float distance = 0.0f;
        Vec3 point{};
        Vec3 normal{};
        if (ray_aabb(bounds, eye, basis.forward, config.interact_reach, distance, point, normal) &&
            distance < nearest - 1e-4f) {
            nearest = distance;
            target.kind = pickup.kind == "switch" ? InteractionKind::Use : InteractionKind::Pickup;
            target.index = static_cast<int>(i);
            target.distance = distance;
        }
    }

    // Hiding nooks and ringing phones compete with pickups and doors for the same crosshair.
    for (std::size_t i = 0; i < game.map.hiding_spots.size(); ++i) {
        const MapHidingSpot& spot = game.map.hiding_spots[i];
        Aabb bounds;
        for (int axis = 0; axis < 3; ++axis) {
            bounds.min[axis] = spot.pos[axis] + spot.bounds_min[axis];
            bounds.max[axis] = spot.pos[axis] + spot.bounds_max[axis];
        }
        float distance = 0.0f;
        Vec3 point{};
        Vec3 normal{};
        if (ray_aabb(bounds, eye, basis.forward, config.interact_reach, distance, point, normal) &&
            distance < nearest - 1e-4f) {
            nearest = distance;
            target.kind = InteractionKind::HidingSpot;
            target.index = static_cast<int>(i);
            target.distance = distance;
        }
    }

    for (std::size_t i = 0; i < game.map.phones.size(); ++i) {
        const MapPhone& phone = game.map.phones[i];
        if (!game_has_flag(game, phone.ring_flag) || game_has_flag(game, phone.answer_flag)) continue;
        Aabb bounds;
        bounds.min[0] = phone.pos[0] - 0.32f; bounds.max[0] = phone.pos[0] + 0.32f;
        bounds.min[1] = phone.pos[1] - 0.34f; bounds.max[1] = phone.pos[1] + 0.34f;
        bounds.min[2] = phone.pos[2] - 0.32f; bounds.max[2] = phone.pos[2] + 0.32f;
        float distance = 0.0f; Vec3 point{}; Vec3 normal{};
        if (ray_aabb(bounds, eye, basis.forward, config.interact_reach, distance, point, normal) &&
            distance < nearest - 1e-4f) {
            nearest = distance;
            target.kind = InteractionKind::Answer;
            target.index = static_cast<int>(i);
            target.distance = distance;
        }
    }

    if (target.kind == InteractionKind::Pickup || target.kind == InteractionKind::Use ||
        target.kind == InteractionKind::HidingSpot || target.kind == InteractionKind::Answer ||
        !world_hit.hit || world_hit.door_index < 0) {
        return target;
    }
    const std::size_t door_index = static_cast<std::size_t>(world_hit.door_index);
    if (door_index >= game.map.doors.size() || door_index >= game.world.doors.size()) return target;
    const MapDoor& map_door = game.map.doors[door_index];
    const DoorState& door = game.world.doors[door_index];
    target.index = world_hit.door_index;
    target.distance = world_hit.distance;
    if ((!map_door.required_item.empty() && !game_has_item(game, map_door.required_item)) ||
        !game_has_flag(game, map_door.required_flag)) {
        target.kind = InteractionKind::DoorLocked;
    } else {
        target.kind = door.open_target ? InteractionKind::DoorClose : InteractionKind::DoorOpen;
    }
    return target;
}

void game_tick(GameState& game, const PlayerInput& input, const GameConfig& config) {
    PlayerState& player = game.player;
    const float dt = static_cast<float>(kTickSeconds);
    if (game.failed) {
        if (input.retry) {
            std::string ignored;
            game_retry(game, config, ignored);
        }
        return;
    }
    if (game.active_scare >= 0) {
        ++game.scare_elapsed_ticks;
        const int active_duration = game.map.scares[static_cast<std::size_t>(game.active_scare)].duration_ticks;
        if (game.scare_elapsed_ticks >= active_duration) {
            game.active_scare = -1;
            game.scare_elapsed_ticks = 0;
        }
    }
    bool story_line_finished_this_tick = false;
    if (game.message == GameMessage::StoryLine) {
        // Captions are not drawn under the plan or a note, so the line waits there.
        const bool caption_covered = game.plan.open || game.reading_note >= 0;
        if (game.message_ticks > 0 && !caption_covered) --game.message_ticks;
        if (game.message_ticks == 0) {
            if (!game.story_queue.empty()) {
                const QueuedStoryLine& finished = game.story_queue.front();
                if (finished.cue_on_finish != SoundCue::Count) {
                    SoundEvent cue;
                    cue.cue = finished.cue_on_finish;
                    sound_push(game.sounds, cue);
                }
                add_campaign_flag(game, finished.sets_flag_after);
                game.story_queue.erase(game.story_queue.begin());
            }
            game.message = GameMessage::None;
            story_line_finished_this_tick = true;
        }
    } else if (game.message_ticks > 0) {
        --game.message_ticks;
        if (game.message_ticks == 0) game.message = GameMessage::None;
    }
    if (!story_line_finished_this_tick && game.message == GameMessage::None && !game.story_queue.empty()) {
        game.message = GameMessage::StoryLine;
        game.message_ticks = game.story_queue.front().duration_ticks;
        const SoundCue cue_id = game.story_queue.front().cue_on_start;
        if (cue_id != SoundCue::Count) {
            SoundEvent cue;
            cue.cue = cue_id;
            sound_push(game.sounds, cue);
        }
    }
    player.prev_pos = player.pos;
    player.prev_bob_phase = player.bob_phase;
    player.prev_bob_weight = player.bob_weight;
    player.prev_crouch_blend = player.crouch_blend;
    player.prev_hide_blend = player.hide_blend;

    // Reading a note and hiding are modal: they consume E and lock the body,
    // while doors, bottles and the enemy keep simulating around the player.
    PlayerInput tick_input = input;
    plan_mark_player_room(game);
    if (game.plan.open) {
        if (input.plan || input.plan_close) {
            game.plan.open = false;
            game.plan.last_result = PlanResult::None;
        } else {
            if (input.plan_step_x != 0 || input.plan_step_north != 0) {
                plan_move_cursor(game, input.plan_step_x, input.plan_step_north);
                game.plan.last_result = PlanResult::None;
            }
            if (input.interact && game.plan.cursor >= 0) {
                plan_toggle_wall(game, game.plan.cursor, config);
            }
        }
    } else if (input.plan && game.reading_note < 0 && game.hiding_spot < 0 &&
               !game.hide_transition_valid) {
        game.plan.open = true;
        game.plan.cursor = -1;
        game.plan.last_result = PlanResult::None;
        plan_move_cursor(game, 0, 0);
    }
    if (game.plan.open) {
        tick_input.move_forward = 0.0f;
        tick_input.move_right = 0.0f;
        tick_input.look_dx = 0.0f;
        tick_input.look_dy = 0.0f;
        tick_input.faster = false;
        tick_input.interact = false;
        tick_input.flashlight = false;
        tick_input.move_up = false;
        tick_input.move_down = false;
        tick_input.crouch = false;
        tick_input.use_battery = false;
        tick_input.throw_item = false;
    }
    plan_tick_walls(game, dt);
    if (game.reading_note >= 0) {
        if (input.interact) {
            game.reading_note = -1;
            SoundEvent rustle;
            rustle.cue = SoundCue::NoteRustle;
            rustle.spatial = true;
            rustle.pos[0] = player.pos.x;
            rustle.pos[1] = player.pos.y + 1.0f;
            rustle.pos[2] = player.pos.z;
            rustle.volume = 0.6f;
            sound_push(game.sounds, rustle);
        }
        tick_input.move_forward = 0.0f;
        tick_input.move_right = 0.0f;
        tick_input.move_up = false;
        tick_input.move_down = false;
        tick_input.faster = false;
        tick_input.crouch = false;
        tick_input.interact = false;
        tick_input.flashlight = false;
        tick_input.throw_item = false;
        tick_input.use_battery = false;
    }
    if (game.hiding_spot >= 0 || (game.hide_transition_valid && player.hide_blend > 0.0f)) {
        if (game.hiding_spot >= 0 && input.interact &&
            static_cast<std::size_t>(game.hiding_spot) < game.map.hiding_spots.size()) {
            leave_hiding_spot(game, config);
        }
        tick_input.move_forward = 0.0f;
        tick_input.move_right = 0.0f;
        tick_input.move_up = false;
        tick_input.move_down = false;
        tick_input.faster = false;
        tick_input.crouch = false;
        tick_input.interact = false;
        tick_input.flashlight = false;
        tick_input.throw_item = false;
        tick_input.use_battery = false;
    }
    const float hide_target = game.hiding_spot >= 0 ? 1.0f : 0.0f;
    player.hide_blend += std::clamp(hide_target - player.hide_blend, -3.5f * dt, 3.5f * dt);
    if (player.hide_blend < 1e-4f) player.hide_blend = 0.0f;
    if (game.hide_transition_valid && game.hiding_spot < 0 && player.hide_blend == 0.0f) {
        game.hide_transition_valid = false;
    }

    player.crouched = tick_input.crouch && !game.noclip && game.hiding_spot < 0 && game.reading_note < 0;
    const float crouch_target = player.crouched ? 1.0f : 0.0f;
    player.crouch_blend += std::clamp(crouch_target - player.crouch_blend, -6.0f * dt, 6.0f * dt);

    if (tick_input.use_battery) {
        if (!game_has_flashlight(game)) {
            set_message(game, GameMessage::NoFlashlight, 120);
        } else if (game.batteries > 0 && player.battery < 0.999f) {
            --game.batteries;
            player.battery = 1.0f;
            set_message(game, GameMessage::BatteryReplaced, 120);
            push_ui_click(game);
        } else if (game.batteries == 0) {
            set_message(game, GameMessage::NoBattery, 120);
        }
    }

    if (tick_input.flashlight) {
        if (!game_has_flashlight(game)) {
            set_message(game, GameMessage::NoFlashlight, 120);
        } else if (player.battery <= 0.0f) {
            set_message(game, GameMessage::FlashlightDead, 120);
        } else {
            player.flashlight = !player.flashlight;
            NoiseEvent noise;
            noise.kind = NoiseKind::Flashlight;
            noise.pos = player.pos;
            noise.radius = 1.2f;
            noise.tick = static_cast<uint32_t>(game.tick_count);
            noise_log_push(game.noise_log, noise);
        }
    }
    if (player.flashlight) {
        player.battery = std::max(0.0f, player.battery - dt / std::max(1.0f, config.items.battery_seconds));
        if (player.battery <= 0.0f) {
            player.flashlight = false;
            set_message(game, GameMessage::FlashlightDead, 180);
        }
    }

    if (tick_input.throw_item) {
        if (game.throwables > 0) {
            --game.throwables;
            throw_object(game, config);
        } else {
            set_message(game, GameMessage::NoThrowable, 120);
        }
    }

    bool walking = false;
    if (game.noclip) {
        const CameraBasis basis = camera_basis(player.yaw_degrees, player.pitch_degrees);
        const float vertical = (tick_input.move_up ? 1.0f : 0.0f) - (tick_input.move_down ? 1.0f : 0.0f);
        Vec3 wish = vec3_add(vec3_add(vec3_scale(basis.forward, tick_input.move_forward),
                                      vec3_scale(basis.right, tick_input.move_right)),
                             Vec3{0.0f, vertical, 0.0f});
        const float wish_len = vec3_length(wish);
        if (wish_len > 1.0f) wish = vec3_scale(wish, 1.0f / wish_len);
        const float speed = tick_input.faster ? config.player.fast_speed : config.player.walk_speed;
        player.pos = vec3_add(player.pos, vec3_scale(wish, speed * dt));
        if (player.pos.y < 0.0f) player.pos.y = 0.0f;
    } else {
        const CameraBasis flat = camera_basis(player.yaw_degrees, 0.0f);
        Vec3 wish = vec3_add(vec3_scale(flat.forward, tick_input.move_forward),
                             vec3_scale(flat.right, tick_input.move_right));
        const float wish_len = vec3_length(wish);
        if (wish_len > 1.0f) wish = vec3_scale(wish, 1.0f / wish_len);
        const bool running = tick_input.faster && !player.crouched;
        const float speed = player.crouched ? config.player.crouch_speed
                            : running       ? config.player.fast_speed
                                            : config.player.walk_speed;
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
                const MapFootstepZone* surface = map_footstep_zone_at(game.map, player.pos.x, player.pos.z);
                const std::string& surface_name = surface != nullptr ? surface->surface : std::string("concrete");
                SoundEvent footstep;
                footstep.cue = surface_name == "tile" ? SoundCue::FootstepTile :
                               surface_name == "metal" ? SoundCue::FootstepMetal :
                               surface_name == "wood" ? SoundCue::FootstepWood : SoundCue::Footstep;
                footstep.spatial = true;
                footstep.pos[0] = player.pos.x;
                footstep.pos[1] = player.pos.y + 0.15f;
                footstep.pos[2] = player.pos.z;
                footstep.volume = player.crouched ? 0.2f : running ? 0.85f : 0.55f;
                sound_push(game.sounds, footstep);
                NoiseEvent noise;
                noise.kind = running ? NoiseKind::Sprint : NoiseKind::Footstep;
                noise.pos = player.pos;
                noise.radius = surface == nullptr
                    ? (player.crouched ? 2.0f : running ? 11.0f : 6.0f)
                    : (player.crouched ? surface->crouch_radius :
                       running ? surface->sprint_radius : surface->walk_radius);
                noise.tick = static_cast<uint32_t>(game.tick_count);
                noise_log_push(game.noise_log, noise);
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

    if (tick_input.interact) {
        const InteractionTarget target = game_interaction_target(game, config);
        if (target.kind == InteractionKind::HidingSpot && target.index >= 0 &&
            static_cast<std::size_t>(target.index) < game.map.hiding_spots.size()) {
            enter_hiding_spot(game, config, target.index);
        } else if (target.kind == InteractionKind::Use && target.index >= 0 &&
                   static_cast<std::size_t>(target.index) < game.pickup_taken.size()) {
            game.pickup_taken[static_cast<std::size_t>(target.index)] = 1u;
            add_campaign_flag(game, game.map.pickups[static_cast<std::size_t>(target.index)].sets_flag);
            push_ui_click(game);
        } else if (target.kind == InteractionKind::Answer && target.index >= 0 &&
                   static_cast<std::size_t>(target.index) < game.map.phones.size()) {
            const MapPhone& phone = game.map.phones[static_cast<std::size_t>(target.index)];
            add_campaign_flag(game, phone.answer_flag);
            push_ui_click(game);
        } else if (target.kind == InteractionKind::Pickup && target.index >= 0 &&
                   static_cast<std::size_t>(target.index) < game.map.pickups.size()) {
            const std::size_t pickup_index = static_cast<std::size_t>(target.index);
            const MapPickup& pickup = game.map.pickups[pickup_index];
            if (pickup.kind == "note") {
                // Notes stay in the world; reading opens the overlay and latches.
                game.reading_note = static_cast<int>(pickup_index);
                if (pickup_index < game.note_read.size()) game.note_read[pickup_index] = 1u;
                add_campaign_flag(game, pickup.sets_flag);
                SoundEvent rustle;
                rustle.cue = SoundCue::NoteRustle;
                rustle.spatial = true;
                rustle.pos[0] = pickup.pos[0];
                rustle.pos[1] = pickup.pos[1] + 0.1f;
                rustle.pos[2] = pickup.pos[2];
                rustle.volume = 0.75f;
                sound_push(game.sounds, rustle);
            } else {
                int* count = nullptr;
                int limit = 0;
                if (pickup.kind == "battery") {
                    count = &game.batteries;
                    limit = config.items.max_batteries;
                } else if (pickup.kind == "throwable") {
                    count = &game.throwables;
                    limit = config.items.max_throwables;
                }
                game.message_item = static_cast<int>(pickup_index);
                const bool flashlight_already_owned = pickup.kind == "flashlight" && game_has_flashlight(game);
                if ((count != nullptr && *count >= limit) || flashlight_already_owned) {
                    set_message(game, GameMessage::ItemFull, 120);
                } else {
                    if (count != nullptr) {
                        ++*count;
                    } else if (!game_has_item(game, pickup.id)) {
                        game.inventory.push_back(pickup.id);
                    }
                    if (pickup.kind == "flashlight") {
                        game.flashlight_owned = true;
                        player.flashlight = false;
                        player.battery = 1.0f;
                    }
                    if (pickup_index < game.pickup_taken.size()) game.pickup_taken[pickup_index] = 1u;
                    add_campaign_flag(game, pickup.sets_flag);
                    set_message(game, GameMessage::KeyAcquired, 180);
                }
                push_ui_click(game);
            }
        } else if (target.kind == InteractionKind::DoorLocked) {
            game.message_item = required_pickup(game, target.index);
            const std::string& item = game.map.doors[static_cast<std::size_t>(target.index)].required_item;
            const bool needs_item = !item.empty() && !game_has_item(game, item);
            set_message(game, needs_item ? GameMessage::DoorLocked : GameMessage::DoorSealed, 150);
            push_ui_click(game);
        } else if ((target.kind == InteractionKind::DoorOpen || target.kind == InteractionKind::DoorClose) &&
                   target.index >= 0) {
            DoorState& door = game.world.doors[static_cast<std::size_t>(target.index)];
            const bool unlocking = target.kind == InteractionKind::DoorOpen &&
                                   !game.map.doors[static_cast<std::size_t>(target.index)].required_item.empty();
            if (unlocking) world_unlock_door(game.world, target.index);
            world_set_door_target(game.world, target.index, !door.open_target);
            if (unlocking) {
                game.message_item = required_pickup(game, target.index);
                set_message(game, GameMessage::DoorUnlocked, 150);
            }
        }
    }

    bool checkpoint_requested = false;
    for (std::size_t i = 0; i < game.map.triggers.size() && i < game.trigger_fired.size(); ++i) {
        const MapTrigger& trigger = game.map.triggers[i];
        if (game.trigger_fired[i] != 0u || !contains_point(trigger.min, trigger.max, player.pos) ||
            !game_has_flag(game, trigger.requires_flag) ||
            (!trigger.requires_item.empty() && !game_has_item(game, trigger.requires_item))) {
            continue;
        }
        game.trigger_fired[i] = 1u;
        checkpoint_requested = checkpoint_requested || trigger.checkpoint;
        if (!trigger.lines.empty()) {
            const int duration = std::clamp(static_cast<int>(std::lround(trigger.line_seconds * 60.0f)), 30, 720);
            for (std::size_t line_index = 0; line_index < trigger.lines.size(); ++line_index) {
                QueuedStoryLine line;
                line.text_key = trigger.lines[line_index];
                line.duration_ticks = duration;
                if (line_index + 1u == trigger.lines.size()) line.sets_flag_after = trigger.sets_flag;
                if (line_index == 0u) {
                    line.cue_on_finish = SoundCue::LineBusy;
                } else if (line_index == 1u) {
                    line.cue_on_start = SoundCue::RadioClick;
                }
                if (game.story_queue.size() < 64u) game.story_queue.push_back(std::move(line));
            }
        } else {
            add_campaign_flag(game, trigger.sets_flag);
        }
        if (trigger.lines.empty() && !trigger.message_key.empty()) {
            game.message_trigger = static_cast<int>(i);
            set_message(game, GameMessage::Trigger, 240);
        }
        if (!trigger.sound.empty()) {
            SoundCue cue_id = SoundCue::Count;
            if (sound_cue_from_name(trigger.sound, cue_id)) {
                SoundEvent event;
                event.cue = cue_id;
                event.spatial = true;
                event.volume = 0.82f;
                event.pos[0] = 0.5f * (trigger.min[0] + trigger.max[0]);
                event.pos[1] = 0.5f * (trigger.min[1] + trigger.max[1]);
                event.pos[2] = 0.5f * (trigger.min[2] + trigger.max[2]);
                sound_push(game.sounds, event);
            }
        }
        if (trigger.noise_radius > 0.0f) {
            NoiseEvent noise;
            noise.kind = NoiseKind::Scare;
            noise.pos = player.pos;
            noise.radius = trigger.noise_radius;
            noise.tick = static_cast<uint32_t>(game.tick_count);
            noise_log_push(game.noise_log, noise);
        }
    }
    for (std::size_t i = 0; i < game.map.phones.size(); ++i) {
        const MapPhone& phone = game.map.phones[i];
        if (!game_has_flag(game, phone.ring_flag) || game_has_flag(game, phone.answer_flag)) continue;
        if (game.tick_count % 180 != static_cast<int>((i * 37u) % 180u)) continue;
        SoundEvent ring;
        ring.cue = SoundCue::PhoneRing;
        ring.spatial = true;
        ring.pos[0] = phone.pos[0]; ring.pos[1] = phone.pos[1]; ring.pos[2] = phone.pos[2];
        ring.volume = 0.78f;
        sound_push(game.sounds, ring);
        if (phone.lure) {
            NoiseEvent noise;
            noise.kind = NoiseKind::Phone;
            noise.pos = Vec3{phone.pos[0], phone.pos[1], phone.pos[2]};
            noise.radius = 14.0f;
            noise.tick = static_cast<uint32_t>(game.tick_count);
            noise_log_push(game.noise_log, noise);
        }
    }
    game_sync_enemy_wake(game, config);
    game_update_doors(game);

    // Environmental beats are authored as small trigger volumes in the source
    // level. A trigger entered during another scare's presentation is latched
    // and played as soon as the active pulse ends, even if the player leaves.
    if (game.scare_triggered.size() != game.map.scares.size()) {
        game.scare_triggered.assign(game.map.scares.size(), 0u);
    }
    if (game.scare_pending.size() != game.map.scares.size()) {
        game.scare_pending.assign(game.map.scares.size(), 0u);
    }
    for (std::size_t i = 0; i < game.map.scares.size(); ++i) {
        if (game.scare_triggered[i] != 0u) continue;
        const MapScare& scare = game.map.scares[i];
        if (!scare.required_item.empty() && !game_has_item(game, scare.required_item)) continue;
        if (!scare.after_scare.empty()) {
            bool dependency_triggered = false;
            for (std::size_t previous = 0; previous < i; ++previous) {
                if (game.map.scares[previous].id == scare.after_scare &&
                    game.scare_triggered[previous] != 0u) {
                    dependency_triggered = true;
                    break;
                }
            }
            if (!dependency_triggered) continue;
        }
        if (game.scare_pending[i] == 0u && contains_point(scare.trigger_min, scare.trigger_max, player.pos)) {
            game.scare_pending[i] = 1u;
        }
        if (game.active_scare >= 0 || game.scare_pending[i] == 0u) continue;

        game.scare_pending[i] = 0u;
        game.scare_triggered[i] = 1u;
        game.active_scare = static_cast<int>(i);
        game.scare_elapsed_ticks = 0;

        SoundEvent stinger;
        if (!sound_cue_from_name(scare.sound, stinger.cue)) stinger.cue = SoundCue::ScareStinger;
        stinger.spatial = true;
        stinger.pos[0] = scare.source_pos[0];
        stinger.pos[1] = scare.source_pos[1];
        stinger.pos[2] = scare.source_pos[2];
        stinger.volume = scare.volume;
        sound_push(game.sounds, stinger);

        NoiseEvent noise;
        noise.kind = NoiseKind::Scare;
        noise.pos = Vec3{scare.source_pos[0], scare.source_pos[1], scare.source_pos[2]};
        noise.radius = scare.noise_radius;
        noise.tick = static_cast<uint32_t>(game.tick_count);
        noise_log_push(game.noise_log, noise);
        break;
    }

    Vec3 enemy_positions[8]{};
    std::size_t enemy_count = 0;
    if (game.enemy.active) enemy_positions[enemy_count++] = game.enemy.pos;
    for (const EnemyState& enemy : game.additional_enemies) {
        if (enemy.active && enemy_count < 8u) enemy_positions[enemy_count++] = enemy.pos;
    }
    world_tick_doors_with_enemies(game.world, player.pos, config.player.half_extent,
                                  enemy_positions, enemy_count, config.enemy.half_extent, dt);

    update_projectiles(game, config);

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
        if (target_before != door.open_target) {
            spatial_event(SoundCue::DoorSlide, 0.7f);
            NoiseEvent noise;
            noise.kind = NoiseKind::DoorSlide;
            noise.pos = door_pos;
            noise.radius = 13.0f;
            noise.tick = static_cast<uint32_t>(game.tick_count);
            noise_log_push(game.noise_log, noise);
        }
        const bool reached_open = door.open_target && progress_before < 1.0f && door.progress >= 1.0f;
        const bool reached_closed = !door.open_target && progress_before > 0.0f && door.progress <= 0.0f;
        if (reached_open || reached_closed) {
            spatial_event(SoundCue::DoorClunk, 0.85f);
            NoiseEvent noise;
            noise.kind = NoiseKind::DoorClunk;
            noise.pos = door_pos;
            noise.radius = 16.0f;
            noise.tick = static_cast<uint32_t>(game.tick_count);
            noise_log_push(game.noise_log, noise);
        }
    }

    const auto for_each_enemy = [&](auto&& action) {
        if (game.enemy.active) action(game.enemy, game.map.enemies.empty() ? game.map.enemy : game.map.enemies.front());
        for (std::size_t i = 0; i < game.additional_enemies.size(); ++i) {
            action(game.additional_enemies[i], game.map.enemies[i + 1u]);
        }
    };
    const auto tuned_config = [&](const MapEnemy& definition) {
        EnemyConfig enemy_config = config.enemy;
        for (const auto& entry : definition.tuning) enemy_set_tuning(enemy_config, entry.first, entry.second);
        return enemy_config;
    };
    while (game.noise_cursor < game.noise_log.written) {
        const NoiseEvent* noise = noise_log_at(game.noise_log, game.noise_cursor++);
        if (noise != nullptr) {
            for_each_enemy([&](EnemyState& enemy, const MapEnemy& definition) {
                const EnemyMode previous_mode = enemy.mode;
                enemy_hear_noise(enemy, game.world, *noise, tuned_config(definition));
                if (previous_mode == EnemyMode::Patrol && enemy.mode == EnemyMode::Investigate) {
                    SoundEvent cue;
                    cue.cue = SoundCue::EnemySuspicious;
                    cue.spatial = true;
                    cue.pos[0] = enemy.pos.x;
                    cue.pos[1] = enemy.pos.y + 1.0f;
                    cue.pos[2] = enemy.pos.z;
                    cue.volume = 0.9f;
                    sound_push(game.sounds, cue);
                }
            });
        }
    }
    PlayerVisibility visibility;
    visibility.crouched = player.crouched;
    visibility.light_on = player.flashlight;
    visibility.hidden_spot = game.hiding_spot;
    visibility.hidden = game.hiding_spot >= 0;
    bool caught_player = false;
    for_each_enemy([&](EnemyState& enemy, const MapEnemy& definition) {
        const EnemyMode previous_mode = enemy.mode;
        EnemyTickResult result;
        enemy_tick(enemy, game.world, player.pos, game.rng, tuned_config(definition), result, visibility);
        SoundCue transition = SoundCue::Count;
        if (previous_mode == EnemyMode::Patrol && enemy.mode == EnemyMode::Investigate) {
            transition = SoundCue::EnemySuspicious;
        } else if (previous_mode == EnemyMode::Chase && enemy.mode != EnemyMode::Chase) {
            transition = SoundCue::EnemyLost;
        } else if (previous_mode == EnemyMode::Investigate && enemy.mode == EnemyMode::Search) {
            transition = SoundCue::EnemySearching;
        }
        if (transition != SoundCue::Count) {
            SoundEvent event;
            event.cue = transition;
            event.spatial = true;
            event.pos[0] = enemy.pos.x;
            event.pos[1] = enemy.pos.y + 1.0f;
            event.pos[2] = enemy.pos.z;
            event.volume = 0.9f;
            sound_push(game.sounds, event);
        }
        if (result.emit_step) {
            SoundEvent step;
            step.cue = SoundCue::EnemyStep;
            step.spatial = true;
            step.pos[0] = enemy.pos.x;
            step.pos[1] = enemy.pos.y + 0.1f;
            step.pos[2] = enemy.pos.z;
            step.volume = result.step_volume;
            sound_push(game.sounds, step);
        }
        if (result.caught_player && !caught_player) {
            caught_player = true;
            SoundEvent caught;
            caught.cue = SoundCue::Caught;
            caught.spatial = true;
            caught.pos[0] = enemy.pos.x;
            caught.pos[1] = enemy.pos.y + 1.0f;
            caught.pos[2] = enemy.pos.z;
            caught.volume = 1.0f;
            sound_push(game.sounds, caught);
        }
    });
    if (caught_player) {
        game.failed = true;
        ++game.fail_count;
    }
    if (!game.failed) plan_tick_smudge(game, config);
    if (game.requested_level.empty() && !game.failed && !game.noclip &&
        game.hiding_spot < 0 && game.reading_note < 0) {
        for (const MapExit& exit : game.map.exits) {
            if (contains_point(exit.min, exit.max, player.pos)) {
                game.requested_level = exit.destination;
                break;
            }
        }
    }
    ++game.tick_count;
    if (checkpoint_requested && !game.failed && !game.noclip && game.requested_level.empty()) {
        // Snapshots never keep the plan open, so lower it just for the capture.
        const bool plan_was_open = game.plan.open;
        game.plan.open = false;
        std::string ignored;
        game_set_checkpoint(game, ignored);
        game.plan.open = plan_was_open;
    }
}

void game_set_noclip(GameState& game, bool enabled) {
    if (enabled) {
        game.noclip = true;
        return;
    }
    Vec3 grounded = game.player.pos;
    grounded.y = 0.0f;
    if (world_player_overlaps(game.world, grounded, 0.3f)) {
        grounded = Vec3{game.map.spawn_pos[0], game.map.spawn_pos[1], game.map.spawn_pos[2]};
        if (world_player_overlaps(game.world, grounded, 0.3f)) return;
        game.player.pos = grounded;
        game.player.prev_pos = grounded;
    } else {
        game.player.pos.y = 0.0f;
        game.player.prev_pos.y = 0.0f;
    }
    game.noclip = false;
    game.player.bob_weight = 0.0f;
    game.player.prev_bob_weight = 0.0f;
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
    const float crouch = player.prev_crouch_blend + (player.crouch_blend - player.prev_crouch_blend) * a;
    float eye = config.player.eye_height + (config.player.crouch_eye_height - config.player.eye_height) * crouch;
    const float hide = std::clamp(player.prev_hide_blend + (player.hide_blend - player.prev_hide_blend) * a,
                                 0.0f, 1.0f);
    // Smoothstep avoids a harsh camera velocity at either end of the move.
    const float hide_eased = hide * hide * (3.0f - 2.0f * hide);
    camera.yaw_degrees = player.yaw_degrees;
    camera.pitch_degrees = player.pitch_degrees;
    if (hide > 0.0f) {
        const float nook_eye = game.hiding_spot >= 0 &&
                                      static_cast<std::size_t>(game.hiding_spot) < game.map.hiding_spots.size()
                                  ? game.map.hiding_spots[static_cast<std::size_t>(game.hiding_spot)].eye_height
                                  : game.hide_eye_height;
        eye += (nook_eye - eye) * hide_eased;
        // A small centre-of-motion dip sells the duck-under/stand-up action.
        eye -= 0.035f * 4.0f * hide_eased * (1.0f - hide_eased);
    }
    if (game.hide_transition_valid) {
        const Vec3 transition_pos = hide_camera_position(game, hide);
        camera.pos.x = transition_pos.x;
        camera.pos.y = transition_pos.y;
        camera.pos.z = transition_pos.z;
        camera.yaw_degrees = hide_camera_yaw(game, hide);
        camera.pitch_degrees = hide_camera_pitch(game, hide);
    }
    camera.pos.y += eye;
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

void game_projectile_render_states(const GameState& game, float alpha,
                                    std::vector<ProjectileRenderState>& out_states) {
    const float a = std::min(1.0f, std::max(0.0f, alpha));
    out_states.clear();
    out_states.reserve(game.projectiles.size());
    for (const ProjectileState& projectile : game.projectiles) {
        ProjectileRenderState state;
        state.pos = Vec3{projectile.prev_pos.x + (projectile.pos.x - projectile.prev_pos.x) * a,
                         projectile.prev_pos.y + (projectile.pos.y - projectile.prev_pos.y) * a,
                         projectile.prev_pos.z + (projectile.pos.z - projectile.prev_pos.z) * a};
        state.velocity = projectile.velocity;
        out_states.push_back(state);
    }
}

float game_scare_flicker(const GameState& game) {
    if (game.active_scare < 0 || game.scare_elapsed_ticks < 0 ||
        game.active_scare >= static_cast<int>(game.map.scares.size())) {
        return 0.0f;
    }
    const MapScare& scare = game.map.scares[static_cast<std::size_t>(game.active_scare)];
    const float tick = static_cast<float>(game.scare_elapsed_ticks) * 96.0f /
                       static_cast<float>(std::max(1, scare.duration_ticks));
    float pulse = 0.0f;
    if (tick < 4.0f) pulse = 0.88f;
    else if (tick < 8.0f) pulse = 0.04f;
    else if (tick < 12.0f) pulse = 0.76f;
    else if (tick < 18.0f) pulse = 0.16f;
    else if (tick < 22.0f) pulse = 0.58f;
    else if (tick < 28.0f) pulse = 0.08f;
    else if (tick < 36.0f) pulse = 0.32f;
    else if (tick < 48.0f) pulse = 0.12f;
    else if (tick < 84.0f) {
        const float fade = 1.0f - (tick - 48.0f) / 36.0f;
        pulse = 0.16f * std::max(0.0f, fade);
    }
    return pulse * scare.flicker_strength;
}

}  // namespace sb
