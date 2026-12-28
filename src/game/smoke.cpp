#include "game/smoke.h"

#include <algorithm>

#include <cmath>
#include <string>

#include "assets/map.h"
#include "core/fixed_step.h"

namespace sb {
namespace {

constexpr float kPi = 3.14159265358979323846f;

float distance_xz(Vec3 a, Vec3 b) {
    const float dx = a.x - b.x;
    const float dz = a.z - b.z;
    return std::sqrt(dx * dx + dz * dz);
}

float angle_delta_degrees(float target, float current) {
    float d = std::fmod(target - current + 540.0f, 360.0f) - 180.0f;
    if (d < -180.0f) d += 360.0f;
    return d;
}

float yaw_towards(Vec3 from, Vec3 to) {
    const float dx = to.x - from.x;
    const float dz = to.z - from.z;
    return std::atan2(dx, -dz) * (180.0f / kPi);
}

void aim_at(GameState& game, const GameConfig& config, PlayerInput& input, float target_x, float target_z) {
    const float desired = yaw_towards(game.player.pos, Vec3{target_x, game.player.pos.y, target_z});
    const float delta = angle_delta_degrees(desired, game.player.yaw_degrees);
    input.look_dx = delta / config.look_degrees_per_pixel;
    input.look_dy = 0.0f;
}

float move_to(GameState& game, const GameConfig& config, PlayerInput& input, float target_x, float target_z) {
    aim_at(game, config, input, target_x, target_z);
    const float dist = distance_xz(game.player.pos, Vec3{target_x, game.player.pos.y, target_z});
    const float step = config.player.walk_speed * static_cast<float>(kTickSeconds);
    if (dist > 0.0f) {
        input.move_forward = dist >= step ? 1.0f : dist / step;
        if (dist < 0.03f) input.move_forward = 0.0f;
    }
    return dist;
}

// Aims the view ray at a 3D point using one look frame; the smoke loop calls
// game_apply_look with these deltas before the tick.
void aim_at_point(GameState& game, const GameConfig& config, PlayerInput& input, float x, float y, float z) {
    aim_at(game, config, input, x, z);
    const float dx = x - game.player.pos.x;
    const float dz = z - game.player.pos.z;
    const float dy = y - (game.player.pos.y + config.player.eye_height);
    const float desired = std::atan2(dy, std::sqrt(dx * dx + dz * dz)) * (180.0f / kPi);
    input.look_dy = (game.player.pitch_degrees - desired) / config.look_degrees_per_pixel;
}

enum class Phase {
    WallWalk,
    NavApproach,
    ApproachDoor,
    OpenWait,
    Through,
    Back,
    CloseDoorway,
    Flashlight,
    NookApproach,
    NookAim,
    NookEnter,
    NookHidden,
    NoteAim,
    NoteOpen,
    NoteReading,
    NoteClose,
    ReloadMove,
    Reloading,
    Done,
    Failed,
};

constexpr int kDoorIndex = 0;  // intake_door in the relay sandbox

// Returns the index of a pickup by id, or map.pickups.size() when missing.
std::size_t pickup_index_by_id(const RuntimeMap& map, const char* id) {
    for (std::size_t i = 0; i < map.pickups.size(); ++i) {
        if (map.pickups[i].id == id) return i;
    }
    return map.pickups.size();
}

struct SmokeScript {
    std::string map_path;
    std::string error;
    Phase phase = Phase::WallWalk;
    int phase_ticks = 0;
    bool saw_door_closing = false;
    bool reload_checked = false;
    std::size_t nook_index = 0;
    std::size_t note_index = 0;

    void bind_fixtures(const RuntimeMap& map) {
        for (std::size_t i = 0; i < map.hiding_spots.size(); ++i) {
            if (map.hiding_spots[i].id == "intake_table_nook") nook_index = i;
        }
        note_index = pickup_index_by_id(map, "intake_note");
    }

    void fail(const std::string& message) {
        if (error.empty()) error = message;
        phase = Phase::Failed;
        phase_ticks = 0;
    }

    void go(Phase next) {
        phase = next;
        phase_ticks = 0;
    }

    PlayerInput step(GameState& game, const GameConfig& config) {
        PlayerInput input;
        const int pt = phase_ticks++;
        switch (phase) {
            case Phase::WallWalk: {
                // From spawn (7, 3.5) walk north into the intake room's outer wall.
                aim_at(game, config, input, game.player.pos.x, game.player.pos.z - 1.0f);
                input.move_forward = 1.0f;
                if (pt >= 90) {
                    if (game.player.pos.z < 0.78f || game.player.pos.z > 0.82f) {
                        fail("did not stop at the north wall (z=" + std::to_string(game.player.pos.z) + ")");
                    } else if (std::fabs(game.player.pos.x - 7.0f) > 0.05f) {
                        fail("drifted along the north wall approach");
                    } else {
                        go(Phase::NavApproach);
                    }
                }
                break;
            }
            case Phase::NavApproach: {
                const float dist = move_to(game, config, input, 5.5f, 3.0f);
                if (dist <= 0.03f) {
                    go(Phase::ApproachDoor);
                } else if (pt >= 150) {
                    fail("timed out walking to the intake door approach");
                }
                break;
            }
            case Phase::ApproachDoor: {
                aim_at(game, config, input, 3.75f, 3.0f);
                input.move_forward = 1.0f;
                if (pt > 0) {
                    const float moved = distance_xz(game.player.pos, game.player.prev_pos);
                    if (moved < 1e-4f && pt > 5) {
                        if (game.player.pos.x < 4.08f || game.player.pos.x > 4.12f ||
                            std::fabs(game.player.pos.z - 3.0f) > 0.03f) {
                            fail("closed door did not stop the player at the expected face (x=" +
                                 std::to_string(game.player.pos.x) + ")");
                        } else if (game.world.doors.size() <= static_cast<std::size_t>(kDoorIndex) ||
                                   game.world.doors[kDoorIndex].progress != 0.0f) {
                            fail("door was not closed at the start of the approach");
                        } else {
                            go(Phase::OpenWait);
                        }
                    }
                }
                if (pt >= 110 && phase == Phase::ApproachDoor) {
                    fail("timed out walking into the closed door");
                }
                break;
            }
            case Phase::OpenWait: {
                aim_at(game, config, input, 3.75f, 3.0f);
                input.interact = pt == 0;
                if (game.world.doors.size() <= static_cast<std::size_t>(kDoorIndex)) {
                    fail("map has no intake door");
                    break;
                }
                const DoorState& door = game.world.doors[kDoorIndex];
                if (pt > 0 && door.progress >= 0.9999f) {
                    if (!door.open_target) fail("door opened without an open target");
                    else go(Phase::Through);
                } else if (pt >= 90) {
                    fail("door did not finish opening");
                }
                break;
            }
            case Phase::Through: {
                const float dist = move_to(game, config, input, 2.5f, 3.0f);
                if (dist <= 0.03f) {
                    if (game.player.pos.x > 3.2f) fail("did not walk through the doorway");
                    else go(Phase::Back);
                } else if (pt >= 90) {
                    fail("timed out walking through the doorway");
                }
                break;
            }
            case Phase::Back: {
                const float dist = move_to(game, config, input, 3.75f, 3.0f);
                if (dist <= 0.03f) {
                    go(Phase::CloseDoorway);
                } else if (pt >= 90) {
                    fail("timed out returning to the doorway");
                }
                break;
            }
            case Phase::CloseDoorway: {
                aim_at(game, config, input, 3.75f, 4.0f);  // face the slid-open door pocket
                input.interact = pt == 0;
                if (game.world.doors.size() <= static_cast<std::size_t>(kDoorIndex)) {
                    fail("map has no intake door");
                    break;
                }
                const DoorState& door = game.world.doors[kDoorIndex];
                if (pt > 0) {
                    const float progress = door.progress;
                    if (progress < 0.999f) saw_door_closing = true;
                    if (saw_door_closing && progress >= 0.9999f) {
                        if (!door.open_target) {
                            fail("door did not reopen after stopping on the player");
                        } else {
                            go(Phase::Flashlight);
                        }
                    }
                }
                if (pt >= 140 && phase == Phase::CloseDoorway) {
                    fail("timed out testing the door closing on the player");
                }
                break;
            }
            case Phase::Flashlight: {
                if (pt == 0) input.flashlight = true;
                if (pt == 1 && game.player.flashlight) fail("flashlight did not toggle off");
                if (pt == 2) input.flashlight = true;
                if (pt == 3 && !game.player.flashlight) fail("flashlight did not toggle back on");
                if (pt >= 4 && phase == Phase::Flashlight) go(Phase::NookApproach);
                break;
            }
            case Phase::NookApproach: {
                // Walk to the stand position in front of the intake table nook.
                const float dist = move_to(game, config, input, 9.0f, 4.0f);
                if (dist <= 0.03f) {
                    if (game.map.hiding_spots.size() <= nook_index || note_index >= game.map.pickups.size() ||
                        game.map.pickups[note_index].kind != "note") {
                        fail("relay nook or note fixtures are missing");
                    } else {
                        go(Phase::NookAim);
                    }
                } else if (pt >= 220) {
                    fail("timed out walking to the intake table nook");
                }
                break;
            }
            case Phase::NookAim: {
                aim_at_point(game, config, input, 9.0f, 0.35f, 4.75f);
                if (pt > 0) {
                    const InteractionTarget target = game_interaction_target(game, config);
                    if (target.kind != InteractionKind::HidingSpot ||
                        target.index != static_cast<int>(nook_index)) {
                        fail("could not target the intake table nook");
                    } else {
                        go(Phase::NookEnter);
                    }
                }
                break;
            }
            case Phase::NookEnter: {
                aim_at_point(game, config, input, 9.0f, 0.35f, 4.75f);
                input.interact = pt == 0;
                if (pt == 1) {
                    const MapHidingSpot& spot = game.map.hiding_spots[nook_index];
                    if (game.hiding_spot != static_cast<int>(nook_index)) {
                        fail("interact did not enter the nook");
                    } else if (game.player.pos.x != spot.hide_pos[0] ||
                               game.player.pos.z != spot.hide_pos[2] ||
                               game.player.yaw_degrees != spot.hide_yaw_degrees) {
                        fail("entering the nook did not snap position and facing");
                    } else if (game.player.flashlight) {
                        fail("the flashlight stayed on while hiding");
                    } else {
                        go(Phase::NookHidden);
                    }
                }
                break;
            }
            case Phase::NookHidden: {
                // Look is clamped to the nook cone and movement is locked;
                // stepping out returns to the authored stand position.
                const MapHidingSpot& spot = game.map.hiding_spots[nook_index];
                if (pt == 0) {
                    input.look_dx = 5000.0f;  // a huge turn that must be clamped
                    input.move_forward = 1.0f;
                } else if (pt == 1) {
                    if (game.player.yaw_degrees > spot.hide_yaw_degrees + spot.yaw_limit_degrees + 0.01f ||
                        game.player.yaw_degrees < spot.hide_yaw_degrees - spot.yaw_limit_degrees - 0.01f) {
                        fail("look was not clamped to the nook cone");
                    } else if (distance_xz(game.player.pos, Vec3{spot.hide_pos[0], 0.0f, spot.hide_pos[2]}) >
                               0.001f) {
                        fail("the hidden player moved out of the nook");
                    }
                } else if (pt == 2) {
                    aim_at_point(game, config, input, 9.0f, 0.35f, 4.75f);
                    input.interact = true;
                } else if (pt == 3) {
                    if (game.hiding_spot != -1) fail("interact did not leave the nook");
                    if (distance_xz(game.player.pos, Vec3{spot.pos[0], 0.0f, spot.pos[2]}) > 0.001f) {
                        fail("leaving the nook did not return to the stand position");
                    } else {
                        go(Phase::NoteAim);
                    }
                }
                break;
            }
            case Phase::NoteAim: {
                const MapPickup& note = game.map.pickups[note_index];
                const float note_y = note.pos[1] + 0.5f * (note.bounds_min[1] + note.bounds_max[1]);
                aim_at_point(game, config, input, note.pos[0], note_y, note.pos[2]);
                if (pt > 0) {
                    const InteractionTarget target = game_interaction_target(game, config);
                    if (target.kind != InteractionKind::Pickup ||
                        target.index != static_cast<int>(note_index)) {
                        fail("could not target the intake note on the table");
                    } else {
                        go(Phase::NoteOpen);
                    }
                }
                break;
            }
            case Phase::NoteOpen: {
                const MapPickup& note = game.map.pickups[note_index];
                const float note_y = note.pos[1] + 0.5f * (note.bounds_min[1] + note.bounds_max[1]);
                aim_at_point(game, config, input, note.pos[0], note_y, note.pos[2]);
                input.interact = pt == 0;
                if (pt == 1) {
                    if (game.reading_note != static_cast<int>(note_index)) {
                        fail("interact did not open the note");
                    } else if (note_index < game.note_read.size() && game.note_read[note_index] == 0u) {
                        fail("reading the note did not latch its read state");
                    } else if (game.pickup_taken[note_index] != 0u) {
                        fail("the note was collected instead of left in the world");
                    } else {
                        go(Phase::NoteReading);
                    }
                }
                break;
            }
            case Phase::NoteReading: {
                // Movement is locked while the sheet is open.
                const Vec3 before = game.player.pos;
                if (pt == 0) {
                    input.move_forward = 1.0f;
                } else if (pt == 1) {
                    if (distance_xz(game.player.pos, before) > 0.001f) {
                        fail("the player moved while reading the note");
                    }
                    go(Phase::NoteClose);
                }
                break;
            }
            case Phase::NoteClose: {
                input.interact = pt == 0;
                if (pt == 1) {
                    if (game.reading_note != -1) {
                        fail("interact did not close the note");
                    } else {
                        go(Phase::ReloadMove);
                    }
                }
                break;
            }
            case Phase::ReloadMove: {
                const float dist = move_to(game, config, input, 2.5f, 3.0f);
                if (dist <= 0.03f) {
                    go(Phase::Reloading);
                } else if (pt >= 300) {
                    fail("timed out moving clear of the doorway for reload");
                }
                break;
            }
            case Phase::Reloading: {
                if (pt == 0) {
                    RuntimeMap reloaded;
                    std::string load_error;
                    const Vec3 before = game.player.pos;
                    const int before_reloads = game.reload_count;
                    if (!load_runtime_map(map_path, reloaded, load_error)) {
                        fail("reload parse failed: " + load_error);
                    } else if (!game_reload(game, reloaded, config, load_error)) {
                        fail("reload init failed: " + load_error);
                    } else {
                        if (distance_xz(game.player.pos, before) > 1e-4f) {
                            fail("reload did not keep the free player position");
                        } else if (game.reload_count != before_reloads + 1) {
                            fail("reload did not increment the reload counter");
                        } else if (game.world.doors.size() <= static_cast<std::size_t>(kDoorIndex) ||
                                   game.world.doors[kDoorIndex].progress != 0.0f ||
                                   game.world.doors[kDoorIndex].open_target) {
                            fail("reload did not reset doors to closed");
                        } else {
                            reload_checked = true;
                            go(Phase::Done);
                        }
                    }
                }
                if (pt >= 5 && phase == Phase::Reloading) fail("reload phase did not finish");
                break;
            }
            case Phase::Done:
            case Phase::Failed:
                break;
        }
        return input;
    }
};

bool run_inventory_puzzle_smoke(const RuntimeMap& map, uint64_t seed, const GameConfig& config,
                                std::string& error) {
    std::size_t pickup_index = map.pickups.size();
    std::size_t door_index = map.doors.size();
    for (std::size_t i = 0; i < map.pickups.size(); ++i) {
        if (map.pickups[i].id == "storage_key") pickup_index = i;
    }
    for (std::size_t i = 0; i < map.doors.size(); ++i) {
        if (map.doors[i].required_item == "storage_key") door_index = i;
    }
    if (pickup_index >= map.pickups.size() || door_index >= map.doors.size()) {
        error = "M3 smoke requires the storage_key pickup and its keyed door";
        return false;
    }

    GameState game;
    if (!game_start(game, map, seed, config, error)) return false;
    // Keep this focused puzzle check independent of the patrol/fail simulation.
    game.enemy.active = false;

    const auto aim_at_point = [&](Vec3 target) {
        const Vec3 eye{game.player.pos.x, game.player.pos.y + config.player.eye_height, game.player.pos.z};
        const float dx = target.x - eye.x;
        const float dy = target.y - eye.y;
        const float dz = target.z - eye.z;
        game.player.yaw_degrees = yaw_towards(eye, target);
        game.player.pitch_degrees = std::atan2(dy, std::sqrt(dx * dx + dz * dz)) * (180.0f / kPi);
    };
    const auto interact = [&]() {
        PlayerInput input;
        input.interact = true;
        game_tick(game, input, config);
    };
    const MapDoor& door = map.doors[door_index];
    const MapPickup& pickup = map.pickups[pickup_index];

    // First prove the storage door rejects the player before the key is owned.
    game.player.pos = Vec3{door.closed_pos[0], 0.0f, door.closed_pos[2] - 1.5f};
    game.player.prev_pos = game.player.pos;
    aim_at_point(Vec3{door.closed_pos[0], door.closed_pos[1] + 1.0f, door.closed_pos[2]});
    InteractionTarget target = game_interaction_target(game, config);
    if (target.kind != InteractionKind::DoorLocked || target.index != static_cast<int>(door_index)) {
        error = "M3 smoke did not target the locked storage door";
        return false;
    }
    interact();
    if (game.world.doors[door_index].open_target || game.message != GameMessage::DoorLocked) {
        error = "M3 smoke opened a locked door or omitted the locked message";
        return false;
    }

    // Approach the key from the near side of the table and aim down at it.
    game.player.pos = Vec3{pickup.pos[0], 0.0f, pickup.pos[2] - 0.95f};
    game.player.prev_pos = game.player.pos;
    const float pickup_center_y = pickup.pos[1] +
                                  0.5f * (pickup.bounds_min[1] + pickup.bounds_max[1]);
    aim_at_point(Vec3{pickup.pos[0], pickup_center_y, pickup.pos[2]});
    target = game_interaction_target(game, config);
    if (target.kind != InteractionKind::Pickup || target.index != static_cast<int>(pickup_index)) {
        error = "M3 smoke could not see the storage key pickup from the intake table approach";
        return false;
    }
    interact();
    if (!game_has_item(game, "storage_key") || pickup_index >= game.pickup_taken.size() ||
        game.pickup_taken[pickup_index] == 0u || game.message != GameMessage::KeyAcquired) {
        error = "M3 smoke did not collect and hide the storage key";
        return false;
    }

    // The acquired key must authorize the storage door and remain in inventory.
    game.player.pos = Vec3{door.closed_pos[0], 0.0f, door.closed_pos[2] - 1.5f};
    game.player.prev_pos = game.player.pos;
    aim_at_point(Vec3{door.closed_pos[0], door.closed_pos[1] + 1.0f, door.closed_pos[2]});
    target = game_interaction_target(game, config);
    if (target.kind != InteractionKind::DoorOpen || target.index != static_cast<int>(door_index)) {
        error = "M3 smoke did not recognize the key at the storage door";
        return false;
    }
    interact();
    if (!game.world.doors[door_index].open_target || !game_has_item(game, "storage_key") ||
        game.message != GameMessage::DoorUnlocked) {
        error = "M3 smoke failed to unlock the storage door without consuming the key";
        return false;
    }

    if (!game_reload(game, map, config, error)) return false;
    if (!game.inventory.empty() || game.pickup_taken[pickup_index] != 0u ||
        game.world.doors[door_index].open_target) {
        error = "M3 smoke map reload did not reset the key, inventory and keyed door";
        return false;
    }

    // Collect once more to verify failure/retry also restores the puzzle state.
    game.player.pos = Vec3{pickup.pos[0], 0.0f, pickup.pos[2] - 0.95f};
    game.player.prev_pos = game.player.pos;
    aim_at_point(Vec3{pickup.pos[0], pickup_center_y, pickup.pos[2]});
    if (game_interaction_target(game, config).kind != InteractionKind::Pickup) {
        error = "M3 smoke could not reacquire the storage key after reload";
        return false;
    }
    interact();
    game.failed = true;
    PlayerInput retry;
    retry.retry = true;
    game_tick(game, retry, config);
    if (game.failed || !game.inventory.empty() || game.pickup_taken[pickup_index] != 0u ||
        game.world.doors[door_index].open_target) {
        error = "M3 smoke retry did not reset the key puzzle";
        return false;
    }
    return true;
}

bool run_bottle_throw_smoke(const RuntimeMap& map, uint64_t seed, const GameConfig& config,
                            std::string& error) {
    std::size_t bottle_index = map.pickups.size();
    for (std::size_t i = 0; i < map.pickups.size(); ++i) {
        if (map.pickups[i].kind == "throwable") bottle_index = i;
    }
    if (bottle_index >= map.pickups.size()) {
        error = "M7 smoke requires a throwable bottle pickup";
        return false;
    }

    GameState game;
    if (!game_start(game, map, seed, config, error)) return false;
    // Isolate the flight mechanics from the patrol/fail simulation, like the
    // M3 puzzle smoke. Seed the authored bottle as collected.
    game.enemy.active = false;
    game.pickup_taken[bottle_index] = 1u;
    game.throwables = 1;

    // From spawn, throw level toward the north outer wall (-Z).
    game.player.yaw_degrees = 0.0f;
    game.player.pitch_degrees = 0.0f;
    const uint32_t noise_before = game.noise_log.written;
    const uint32_t sounds_before = game.sounds.written;
    PlayerInput throw_input;
    throw_input.throw_item = true;
    game_tick(game, throw_input, config);
    if (game.throwables != 0 || game.projectiles.size() != 1 ||
        game.noise_log.written != noise_before) {
        error = "M7 smoke did not release the bottle as a silent in-flight projectile";
        return false;
    }

    PlayerInput idle;
    int flight_ticks = 0;
    while (game.noise_log.written == noise_before && flight_ticks < 120) {
        game_tick(game, idle, config);
        ++flight_ticks;
    }
    if (flight_ticks < 3 || !game.projectiles.empty()) {
        error = "M7 smoke bottle did not fly visibly before landing";
        return false;
    }
    const NoiseEvent* noise = noise_log_at(game.noise_log, game.noise_log.written - 1u);
    if (noise == nullptr || noise->kind != NoiseKind::Impact ||
        noise->pos.z >= game.player.pos.z - 0.5f || noise->pos.y < 0.5f) {
        error = "M7 smoke bottle did not impact ahead of the player";
        return false;
    }
    bool heard_bottle = false;
    for (uint32_t seq = sounds_before; seq < game.sounds.written; ++seq) {
        const SoundEvent* sound = sound_event_at(game.sounds, seq);
        if (sound != nullptr && sound->cue == SoundCue::BottleImpact && sound->spatial) {
            heard_bottle = true;
        }
    }
    if (!heard_bottle) {
        error = "M7 smoke bottle impact emitted no spatial bottle impact cue";
        return false;
    }
    return true;
}

bool run_scare_smoke(const RuntimeMap& map, uint64_t seed, const GameConfig& config, std::string& error) {
    if (map.scares.empty() || map.scares[0].id != "storage_pipe_crash") {
        error = "M5 smoke requires storage_pipe_crash as the first authored scare";
        return false;
    }

    GameState game;
    if (!game_start(game, map, seed, config, error)) return false;

    // The M3 puzzle smoke already proves pickup collection; seed its resulting
    // inventory state here to isolate the authored M5 event sequence.
    for (const MapScare& scare : map.scares) {
        if (scare.required_item.empty()) continue;
        std::size_t pickup_index = map.pickups.size();
        for (std::size_t i = 0; i < map.pickups.size(); ++i) {
            if (map.pickups[i].id == scare.required_item) pickup_index = i;
        }
        if (pickup_index >= map.pickups.size()) {
            error = "M5 scare prerequisite references a missing pickup";
            return false;
        }
        game.pickup_taken[pickup_index] = 1u;
        if (std::find(game.inventory.begin(), game.inventory.end(), scare.required_item) == game.inventory.end()) {
            game.inventory.push_back(scare.required_item);
        }
    }

    PlayerInput idle;
    for (std::size_t i = 0; i < map.scares.size(); ++i) {
        const MapScare& scare = map.scares[i];
        game.player.pos = Vec3{
            0.5f * (scare.trigger_min[0] + scare.trigger_max[0]), 0.0f,
            0.5f * (scare.trigger_min[2] + scare.trigger_max[2])};
        game.player.prev_pos = game.player.pos;

        // The first event must reach a live enemy and prove the investigation path.
        // Later events run with the enemy frozen so this remains a deterministic
        // content-trigger test rather than a catch-distance contest after teleporting.
        if (i > 0u) game.enemy.active = false;
        const std::size_t previous_sounds = static_cast<std::size_t>(game.sounds.written);
        const std::size_t previous_noises = static_cast<std::size_t>(game.noise_log.written);
        const int guard = (i == 0u) ? 1 : map.scares[i - 1u].duration_ticks + 2;
        for (int tick = 0; tick < guard; ++tick) {
            game_tick(game, idle, config);
            if (game.active_scare == static_cast<int>(i)) break;
        }

        if (game.scare_triggered.size() <= i || game.scare_triggered[i] == 0u ||
            game.active_scare != static_cast<int>(i) || !(game_scare_flicker(game) > 0.0f)) {
            error = "M5 sequenced scare " + scare.id + " did not start its authored visual pulse";
            return false;
        }
        const SoundEvent* sound = sound_event_at(game.sounds, static_cast<uint32_t>(previous_sounds));
        SoundCue expected_cue = SoundCue::ScareStinger;
        if (!sound_cue_from_name(scare.sound, expected_cue)) expected_cue = SoundCue::ScareStinger;
        if (sound == nullptr || sound->cue != expected_cue || !sound->spatial ||
            std::fabs(sound->pos[0] - scare.source_pos[0]) > 1e-4f ||
            std::fabs(sound->pos[2] - scare.source_pos[2]) > 1e-4f) {
            error = "M5 scare " + scare.id + " emitted the wrong localized audio cue";
            return false;
        }
        const NoiseEvent* noise = noise_log_at(game.noise_log, static_cast<uint32_t>(previous_noises));
        if (noise == nullptr || noise->kind != NoiseKind::Scare ||
            std::fabs(noise->radius - scare.noise_radius) > 1e-4f) {
            error = "M5 scare " + scare.id + " did not emit its authored enemy-attracting noise";
            return false;
        }
        if (i == 0u && (game.enemy.last_noise_kind != NoiseKind::Scare ||
                       game.enemy.mode != EnemyMode::Investigate)) {
            error = "M5 first scare noise did not reach the enemy investigation system";
            return false;
        }

        const uint32_t sound_count = game.sounds.written;
        const uint32_t noise_count = game.noise_log.written;
        game_tick(game, idle, config);
        if (game.sounds.written != sound_count || game.noise_log.written != noise_count) {
            error = "M5 scare " + scare.id + " emitted duplicate events while the player remained inside it";
            return false;
        }
    }
    return true;
}

}  // namespace

bool smoke_test_run(const std::string& map_path, int ticks, uint64_t seed, const GameConfig& config,
                    int& collider_count, std::string& error) {
    error.clear();
    collider_count = 0;
    if (ticks <= 0) {
        error = "smoke test needs a positive tick count";
        return false;
    }
    RuntimeMap map;
    if (!load_runtime_map(map_path, map, error)) return false;
    collider_count = static_cast<int>(map.colliders.size());

    GameState game;
    if (!game_start(game, map, seed, config, error)) return false;
    // The smoke route tests the flashlight toggle, not the pickup route. Seed the
    // authored pickup as collected; actual pickup behaviour has a dedicated unit test.
    for (std::size_t i = 0; i < map.pickups.size(); ++i) {
        if (map.pickups[i].kind != "flashlight") continue;
        game.pickup_taken[i] = 1u;
        game.inventory.push_back(map.pickups[i].id);
        game.player.battery = 1.0f;
        // The script's Flashlight phase verifies an on -> off -> on toggle.
        game.player.flashlight = true;
        break;
    }

    SmokeScript script;
    script.map_path = map_path;
    script.bind_fixtures(map);
    ButtonLatch latch;

    for (int tick = 0; tick < ticks; ++tick) {
        PlayerInput input = script.step(game, config);
        game_apply_look(game, input.look_dx, input.look_dy, config);
        latch_buttons(latch, input);
        consume_buttons(latch, input);
        game_tick(game, input, config);

        if (!std::isfinite(game.player.pos.x) || !std::isfinite(game.player.pos.y) ||
            !std::isfinite(game.player.pos.z)) {
            if (script.error.empty()) script.error = "player position became non-finite";
            script.phase = Phase::Failed;
        }
        if (script.error.empty() &&
            world_player_overlaps(game.world, game.player.pos, config.player.half_extent) &&
            game.hiding_spot < 0) {
            // A hidden player sits inside a nook under furniture on purpose;
            // their position is checked against the authored spot instead.
            script.error = "player overlaps a collider after tick " + std::to_string(tick);
            script.phase = Phase::Failed;
        }
        if (script.error.empty() && game.hiding_spot >= 0) {
            const std::size_t spot_index = static_cast<std::size_t>(game.hiding_spot);
            if (spot_index >= game.map.hiding_spots.size()) {
                script.error = "hiding spot index is out of range after tick " + std::to_string(tick);
                script.phase = Phase::Failed;
            } else {
                const MapHidingSpot& spot = game.map.hiding_spots[spot_index];
                if (game.player.pos.x != spot.hide_pos[0] || game.player.pos.y != spot.hide_pos[1] ||
                    game.player.pos.z != spot.hide_pos[2]) {
                    script.error = "hidden player drifted from its nook after tick " + std::to_string(tick);
                    script.phase = Phase::Failed;
                }
            }
        }
        if (script.error.empty()) {
            for (const DoorState& door : game.world.doors) {
                if (!std::isfinite(door.progress) || door.progress < 0.0f || door.progress > 1.0f) {
                    script.error = "door progress out of range after tick " + std::to_string(tick);
                    script.phase = Phase::Failed;
                    break;
                }
            }
        }
    }

    if (script.error.empty() && script.phase != Phase::Done) {
        script.error = "smoke script did not complete within " + std::to_string(ticks) + " ticks";
    }
    if (!script.error.empty()) {
        error = script.error;
        return false;
    }
    if (!run_inventory_puzzle_smoke(map, seed, config, error)) return false;
    if (!run_bottle_throw_smoke(map, seed, config, error)) return false;
    if (!run_scare_smoke(map, seed, config, error)) return false;
    return true;
}

}  // namespace sb
