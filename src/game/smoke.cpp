#include "game/smoke.h"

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

enum class Phase {
    WallWalk,
    NavApproach,
    ApproachDoor,
    OpenWait,
    Through,
    Back,
    CloseDoorway,
    Flashlight,
    ReloadMove,
    Reloading,
    Done,
    Failed,
};

constexpr int kDoorIndex = 0;  // intake_door in the relay sandbox

struct SmokeScript {
    std::string map_path;
    std::string error;
    Phase phase = Phase::WallWalk;
    int phase_ticks = 0;
    bool saw_door_closing = false;
    bool reload_checked = false;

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
                if (pt >= 4 && phase == Phase::Flashlight) go(Phase::ReloadMove);
                break;
            }
            case Phase::ReloadMove: {
                const float dist = move_to(game, config, input, 2.5f, 3.0f);
                if (dist <= 0.03f) {
                    go(Phase::Reloading);
                } else if (pt >= 90) {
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

    SmokeScript script;
    script.map_path = map_path;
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
            world_player_overlaps(game.world, game.player.pos, config.player.half_extent)) {
            script.error = "player overlaps a collider after tick " + std::to_string(tick);
            script.phase = Phase::Failed;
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
    return true;
}

}  // namespace sb
