// Minimal self-contained test harness.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include "assets/cmesh.h"
#include "assets/json.h"
#include "assets/map.h"
#include "core/camera.h"
#include "core/fixed_step.h"
#include "core/launch_options.h"
#include "core/rng.h"
#include "game/game.h"
#include "game/input.h"
#include "game/settings.h"
#include "game/save_game.h"
#include "game/sound.h"
#include "platform/atomic_file.h"
#include "game/smoke.h"
#include "ui/menu.h"
#include "world/collision.h"
#include "world/navigation.h"
#include "world/world.h"

namespace {

int g_failures = 0;
int g_checks = 0;
int g_skips = 0;

void skip_optional_content_test(const char* test_name) {
    ++g_skips;
    std::fprintf(stderr, "SKIP %s: cooked assets are missing; run the cook target first\n", test_name);
}

#define CHECK(condition)                                                         \
    do {                                                                         \
        ++g_checks;                                                              \
        if (!(condition)) {                                                      \
            ++g_failures;                                                        \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
        }                                                                        \
    } while (0)

bool parse(std::initializer_list<const char*> args, sb::LaunchOptions& out, std::string& error) {
    std::vector<const char*> argv{"signal_below"};
    argv.insert(argv.end(), args.begin(), args.end());
    return sb::parse_launch_options(static_cast<int>(argv.size()), argv.data(), out, error);
}

bool rejects(std::initializer_list<const char*> args) {
    sb::LaunchOptions options;
    std::string error;
    return !parse(args, options, error) && !error.empty();
}

void test_launch_options() {
    sb::LaunchOptions options;
    std::string error;

    CHECK(parse({}, options, error));
    CHECK(options.screenshot_path.empty());
    CHECK(options.exit_after == 0);
    CHECK(!options.help);
    CHECK(options.map_path.empty());
    CHECK(options.view_name.empty());
    CHECK(!options.stats);

    CHECK(parse({"--screenshot", "a.png", "--screenshot-frame", "7", "--exit-after", "9"}, options, error));
    CHECK(options.screenshot_path == "a.png");
    CHECK(options.screenshot_frame == 7);
    CHECK(options.exit_after == 9);

    CHECK(parse({"--map", "maps/x.json", "--view", "lit_doorway", "--stats"}, options, error));
    CHECK(options.map_path == "maps/x.json");
    CHECK(options.view_name == "lit_doorway");
    CHECK(options.stats);

    CHECK(parse({"--help"}, options, error));
    CHECK(options.help);

    CHECK(parse({"--seed", "42", "--noaudio", "--headless", "--exit-after", "3"}, options, error));
    CHECK(options.seed == 42u);
    CHECK(options.noaudio);
    CHECK(options.headless);
    CHECK(options.exit_after == 3);
    CHECK(parse({"--smoke-test", "600", "--seed", "18446744073709551615"}, options, error));
    CHECK(options.smoke_test_ticks == 600);
    CHECK(options.seed == 18446744073709551615ULL);

    CHECK(rejects({"--nope"}));
    CHECK(rejects({"--screenshot"}));
    CHECK(rejects({"--screenshot", "a.jpg"}));
    CHECK(rejects({"--screenshot", ".png"}));
    CHECK(rejects({"--exit-after", "0"}));
    CHECK(rejects({"--exit-after", "-1"}));
    CHECK(rejects({"--exit-after", "3x"}));
    CHECK(rejects({"--exit-after", ""}));
    CHECK(rejects({"--exit-after", "99999999999999999999"}));
    CHECK(rejects({"--screenshot-frame", "3"}));
    CHECK(rejects({"--screenshot", "a.png", "--exit-after", "2"}));
    CHECK(rejects({"--map"}));
    CHECK(rejects({"--map", ""}));
    CHECK(rejects({"--view"}));
    CHECK(rejects({"--view", ""}));
    CHECK(rejects({"--seed"}));
    CHECK(rejects({"--seed", ""}));
    CHECK(rejects({"--seed", "-1"}));
    CHECK(rejects({"--seed", "12x"}));
    CHECK(rejects({"--seed", "18446744073709551616"}));
    CHECK(rejects({"--smoke-test"}));
    CHECK(rejects({"--smoke-test", "0"}));
    CHECK(rejects({"--smoke-test", "-2"}));
    CHECK(rejects({"--headless"}));
    CHECK(rejects({"--headless", "--exit-after", "2", "--screenshot", "a.png"}));
    const char* null_argument[] = {"signal_below", nullptr};
    CHECK(!sb::parse_launch_options(2, null_argument, options, error));
    CHECK(error.find("null") != std::string::npos);
    const char* null_value[] = {"signal_below", "--map", nullptr};
    CHECK(!sb::parse_launch_options(3, null_value, options, error));
    CHECK(error.find("missing value") != std::string::npos);
    CHECK(!sb::parse_launch_options(2, nullptr, options, error));
}

void test_frame_schedule() {
    sb::LaunchOptions options;
    CHECK(!sb::should_capture(options, 5));
    CHECK(!sb::should_exit(options, 1000000));

    options.screenshot_path = "a.png";
    options.screenshot_frame = 3;
    options.exit_after = 4;
    CHECK(!sb::should_capture(options, 2));
    CHECK(sb::should_capture(options, 3));
    CHECK(!sb::should_capture(options, 4));
    CHECK(!sb::should_exit(options, 3));
    CHECK(sb::should_exit(options, 4));
}

bool near(float a, float b, float epsilon = 1e-4f) {
    return std::fabs(a - b) <= epsilon;
}

bool near3(sb::Vec3 v, float x, float y, float z, float epsilon = 1e-4f) {
    return near(v.x, x, epsilon) && near(v.y, y, epsilon) && near(v.z, z, epsilon);
}

float dot3(sb::Vec3 a, sb::Vec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

void test_camera_basis() {
    const sb::CameraBasis front = sb::camera_basis(0.0f, 0.0f);
    CHECK(near3(front.forward, 0.0f, 0.0f, -1.0f));
    CHECK(near3(front.right, 1.0f, 0.0f, 0.0f));
    CHECK(near3(front.up, 0.0f, 1.0f, 0.0f));

    const sb::CameraBasis east = sb::camera_basis(90.0f, 0.0f);
    CHECK(near3(east.forward, 1.0f, 0.0f, 0.0f));
    CHECK(near3(east.right, 0.0f, 0.0f, 1.0f));
    CHECK(near3(east.up, 0.0f, 1.0f, 0.0f));

    const sb::CameraBasis tilted = sb::camera_basis(35.0f, -20.0f);
    CHECK(near(dot3(tilted.forward, tilted.forward), 1.0f));
    CHECK(near(dot3(tilted.right, tilted.right), 1.0f));
    CHECK(near(dot3(tilted.up, tilted.up), 1.0f));
    CHECK(near(dot3(tilted.forward, tilted.right), 0.0f));
    CHECK(near(dot3(tilted.forward, tilted.up), 0.0f));
    CHECK(near(dot3(tilted.right, tilted.up), 0.0f));
    CHECK(tilted.forward.y < 0.0f);
}

void test_freecam() {
    sb::FreeCam cam;
    cam.pos = sb::Vec3{1.0f, 2.0f, 3.0f};
    sb::freecam_look(cam, 100.0f, 0.0f, 0.1f, false);
    CHECK(near(cam.yaw_degrees, 10.0f));
    sb::freecam_look(cam, 0.0f, -100.0f, 0.1f, false);
    CHECK(near(cam.pitch_degrees, 10.0f));
    sb::freecam_look(cam, 0.0f, 100000.0f, 0.1f, false);
    CHECK(near(cam.pitch_degrees, -89.0f));
    cam.pitch_degrees = 0.0f;
    sb::freecam_look(cam, 0.0f, 100000.0f, 0.1f, true);
    CHECK(near(cam.pitch_degrees, 89.0f));

    sb::FreeCam mover;
    mover.yaw_degrees = 0.0f;
    sb::freecam_move(mover, 1.0f, 0.0f, 0.0f, 2.0f, 3.0f);
    CHECK(near3(mover.pos, 0.0f, 0.0f, -6.0f));
    sb::freecam_move(mover, 0.0f, 1.0f, 0.0f, 1.0f, 2.0f);
    CHECK(near3(mover.pos, 2.0f, 0.0f, -6.0f));
    sb::freecam_move(mover, 0.0f, 0.0f, 1.0f, 1.0f, 2.0f);
    CHECK(near3(mover.pos, 2.0f, 2.0f, -6.0f));
}

void test_json() {
    sb::JsonValue value;
    std::string error;

    CHECK(sb::json_parse(R"({"a": 1, "b": [true, null, "x"], "c": {"d": -2.5}})", value, error));
    CHECK(value.is_object());
    CHECK(value.keys.size() == 3);
    const sb::JsonValue* a = value.member("a");
    CHECK(a != nullptr && a->is_number() && near(static_cast<float>(a->number), 1.0f));
    const sb::JsonValue* b = value.member("b");
    CHECK(b != nullptr && b->is_array() && b->items.size() == 3);
    CHECK(b->items[0].is_bool() && b->items[0].boolean);
    CHECK(b->items[1].is_null());
    CHECK(b->items[2].is_string() && b->items[2].text == "x");
    const sb::JsonValue* c = value.member("c");
    CHECK(c != nullptr && c->is_object());
    const sb::JsonValue* d = c->member("d");
    CHECK(d != nullptr && d->is_number() && near(static_cast<float>(d->number), -2.5f));
    CHECK(value.member("missing") == nullptr);
    CHECK(a->member("a") == nullptr);

    CHECK(sb::json_parse("[1, 2, 3]", value, error));
    CHECK(value.is_array() && value.items.size() == 3);

    CHECK(!sb::json_parse(R"({"a": 1, "a": 2})", value, error));
    CHECK(!error.empty());
    std::string wide_object = "{";
    constexpr int kWideObjectMembers = 4096;
    for (int i = 0; i < kWideObjectMembers; ++i) {
        if (i != 0) wide_object += ',';
        wide_object += "\"k" + std::to_string(i) + "\":" + std::to_string(i);
    }
    wide_object += '}';
    CHECK(sb::json_parse(wide_object, value, error));
    CHECK(value.keys.size() == static_cast<std::size_t>(kWideObjectMembers));
    const sb::JsonValue* final_member = value.member("k4095");
    CHECK(final_member != nullptr && final_member->is_number() && final_member->number == 4095.0);
    CHECK(!sb::json_parse("{\"a\": }", value, error));
    CHECK(!sb::json_parse("", value, error));
    CHECK(!sb::json_parse("{\"a\": 1} trailing", value, error));
    CHECK(sb::json_parse("{\"a\": 1} \n ", value, error));
    CHECK(!sb::json_parse(std::string(65u * 1024u * 1024u, ' '), value, error));
    std::string too_deep(129u, '[');
    too_deep += "0";
    too_deep.append(129u, ']');
    CHECK(!sb::json_parse(too_deep, value, error));
    CHECK(error.find("nesting") != std::string::npos);
    // Brackets inside quoted strings are not structural nesting.
    std::string bracket_text = "{\"value\":\"" + std::string(300u, '[') + "\"}";
    CHECK(sb::json_parse(bracket_text, value, error));

    const std::filesystem::path oversized = std::filesystem::temp_directory_path() / "sb_oversized_json.tmp";
    std::error_code file_error;
    { std::ofstream create(oversized, std::ios::binary); }
    std::filesystem::resize_file(oversized, 64u * 1024u * 1024u + 1u, file_error);
    CHECK(!file_error);
    if (!file_error) {
        CHECK(!sb::json_parse_file(oversized.string(), value, error));
        sb::RuntimeMap map;
        CHECK(!sb::load_runtime_map(oversized.string(), map, error));
    }
    std::filesystem::remove(oversized, file_error);
}

const char* kValidMap = R"({
  "version": 1,
  "name": "test",
  "title": "Test Room",
  "ambient": [0.1, 0.2, 0.3],
  "spawn": {"pos": [1, 0, 2], "yaw_degrees": 45},
  "fog": {"color": [0.1, 0.2, 0.3], "start": 1, "end": 10},
  "chunks": [{
    "id": "c", "bounds_min": [0, 0, 0], "bounds_max": [1, 1, 1],
    "parts": [{"texture": "textures/a.png", "mesh": "maps/a.cmesh"}]
  }],
  "colliders": [{"id": "col", "min": [0, 0, 0], "max": [1, 1, 1], "kind": "wall"}],
  "doors": [{
    "id": "d", "parts": [{"texture": "textures/a.png", "mesh": "maps/d.cmesh"}],
    "closed_pos": [0, 0, 0], "open_pos": [0, 0, 1],
    "box_min": [0, 0, 0], "box_max": [1, 2, 0.1], "speed": 2.5, "tint": [1, 0.5, 0.25],
    "required_item": "key"
  }],
  "pickups": [{
    "id": "key", "label": "TEST KEY",
    "parts": [{"texture": "textures/a.png", "mesh": "maps/key.cmesh"}],
    "pos": [1, 0, 2], "bounds_min": [-0.2, -0.1, -0.1],
    "bounds_max": [0.2, 0.1, 0.1], "tint": [1, 0.8, 0.6]
  }],
  "scares": [{
    "id": "test_scare", "required_item": "key",
    "trigger_min": [0, 0, 0], "trigger_max": [2, 2, 2],
    "source_pos": [1, 1, 1], "noise_radius": 12, "volume": 0.8
  }],
  "lights": [{"pos": [1, 2, 3], "color": [1, 0.5, 0.2], "radius": 5, "intensity": 1.5}],
  "views": [{"name": "v", "pos": [1, 1, 1], "yaw": 10, "pitch": -5, "flashlight": true, "ui": "overlay"}],
  "strings": {"menu_title": "Paused", "menu_resume": "Resume"}
})";

bool parse_map(const std::string& text, sb::RuntimeMap& out, std::string& error) {
    return sb::parse_runtime_map(text, out, error);
}

bool rejects_map_edit(const std::string& from, const std::string& to) {
    std::string text = kValidMap;
    const std::size_t pos = text.find(from);
    if (pos == std::string::npos) {
        std::fprintf(stderr, "test bug: map pattern not found: %s\n", from.c_str());
        return false;
    }
    text.replace(pos, from.size(), to);
    sb::RuntimeMap map;
    std::string error;
    return !parse_map(text, map, error) && !error.empty();
}

void test_map_validation() {
    sb::RuntimeMap map;
    std::string error;
    CHECK(parse_map(kValidMap, map, error));
    CHECK(map.name == "test" && map.title == "Test Room");
    CHECK(near(map.ambient[1], 0.2f));
    CHECK(near(map.spawn_pos[0], 1.0f) && near(map.spawn_yaw_degrees, 45.0f));
    CHECK(near(map.fog_start, 1.0f) && near(map.fog_end, 10.0f));
    CHECK(map.chunks.size() == 1 && map.chunks[0].parts.size() == 1);
    CHECK(map.chunks[0].parts[0].texture == "textures/a.png");
    CHECK(map.colliders.size() == 1 && map.colliders[0].kind == "wall");
    CHECK(map.doors.size() == 1 && near(map.doors[0].speed, 2.5f) && near(map.doors[0].tint[2], 0.25f));
    CHECK(map.doors[0].required_item == "key");
    CHECK(map.pickups.size() == 1 && map.pickups[0].id == "key");
    CHECK(map.pickups[0].label == "TEST KEY" && near(map.pickups[0].bounds_max[0], 0.2f));
    std::string flashlight_kind_map = kValidMap;
    const std::string pickup_label = "\"label\": \"TEST KEY\",";
    const std::size_t label_pos = flashlight_kind_map.find(pickup_label);
    CHECK(label_pos != std::string::npos);
    if (label_pos != std::string::npos) {
        flashlight_kind_map.replace(label_pos, pickup_label.size(),
                                    pickup_label + "\n    \"kind\": \"flashlight\",");
        sb::RuntimeMap flashlight_kind_parsed;
        CHECK(parse_map(flashlight_kind_map, flashlight_kind_parsed, error));
        CHECK(flashlight_kind_parsed.pickups.size() == 1 &&
              flashlight_kind_parsed.pickups[0].kind == "flashlight");
    }
    CHECK(map.scares.size() == 1 && map.scares[0].id == "test_scare");
    CHECK(map.scares[0].required_item == "key" && near(map.scares[0].noise_radius, 12.0f));
    CHECK(near(map.scares[0].volume, 0.8f));
    CHECK(map.scares[0].sound == "scare_stinger" && map.scares[0].duration_ticks == 96);
    CHECK(map.scares[0].after_scare.empty() && near(map.scares[0].flicker_strength, 1.0f));
    CHECK(map.lights.size() == 1 && near(map.lights[0].radius, 5.0f));
    CHECK(map.views.size() == 1 && map.views[0].ui == sb::ViewUi::Overlay);
    CHECK(map.footstep_zones.empty() && map.ambient_zones.empty());
    CHECK(map.line_stock == 0 && near(map.smudge_seconds, 20.0f));

    std::string authored_draft_walls = kValidMap;
    const std::string draft_anchor = R"JSON("pickups": [{)JSON";
    const std::size_t draft_anchor_pos = authored_draft_walls.find(draft_anchor);
    CHECK(draft_anchor_pos != std::string::npos);
    if (draft_anchor_pos != std::string::npos) {
        authored_draft_walls.insert(draft_anchor_pos, R"JSON(
  "line_stock": 2,
  "smudge_seconds": 20,
  "plan_rooms": [{"id": "r", "rect": [0, 0, 2, 6]}],
  "draft_walls": [{
    "id": "w1", "kind": "pencil", "drawn": true, "set": false,
    "parts": [{"texture": "textures/a.png", "mesh": "maps/w1.cmesh"}],
    "box_min": [2, 0, 2], "box_max": [2.5, 2.5, 6],
    "tint": [1, 1, 1], "rooms": ["r"]
  }],
)JSON");
        sb::RuntimeMap drafted;
        CHECK(parse_map(authored_draft_walls, drafted, error));
        CHECK(drafted.line_stock == 2 && near(drafted.smudge_seconds, 20.0f));
        CHECK(drafted.plan_rooms.size() == 1 && drafted.plan_rooms[0].id == "r");
        CHECK(drafted.draft_walls.size() == 1 && drafted.draft_walls[0].drawn);
        CHECK(drafted.draft_walls[0].kind == "pencil" && !drafted.draft_walls[0].set);
        CHECK(drafted.draft_walls[0].parts.size() == 1);
        CHECK(drafted.draft_walls[0].rooms.size() == 1 && drafted.draft_walls[0].rooms[0] == "r");
        const auto rejects_draft_edit = [&](const std::string& from, const std::string& to) {
            std::string invalid = authored_draft_walls;
            const std::size_t pos = invalid.find(from);
            CHECK(pos != std::string::npos);
            if (pos == std::string::npos) return false;
            invalid.replace(pos, from.size(), to);
            sb::RuntimeMap rejected;
            return !parse_map(invalid, rejected, error) && !error.empty();
        };
        CHECK(rejects_draft_edit(R"JSON("box_max": [2.5, 2.5, 6])JSON",
                                 R"JSON("box_max": [3, 2.5, 6])JSON"));
        CHECK(rejects_draft_edit(R"JSON("rooms": ["r"])JSON",
                                 R"JSON("rooms": ["missing"])JSON"));
        CHECK(rejects_draft_edit(R"JSON("line_stock": 2)JSON",
                                 R"JSON("line_stock": 0)JSON"));
        CHECK(rejects_draft_edit(R"JSON("kind": "pencil")JSON",
                                 R"JSON("kind": "invalid")JSON"));
        CHECK(rejects_draft_edit(R"JSON("plan_rooms": [{"id": "r", "rect": [0, 0, 2, 6]}])JSON",
                                 R"JSON("plan_rooms": [{"id": "r", "rect": [0.1, 0, 2, 6]}])JSON"));
        CHECK(rejects_draft_edit(R"JSON("kind": "pencil")JSON",
                                 R"JSON("kind": "ink")JSON"));
        CHECK(rejects_draft_edit(R"JSON("kind": "pencil", "drawn": true, "set": false)JSON",
                                 R"JSON("kind": "pencil", "drawn": true, "set": false, "pair": "missing")JSON"));
    }

    std::string authored_audio_zones = kValidMap;
    const std::string zone_anchor = R"JSON("views": [)JSON";
    const std::size_t zone_anchor_pos = authored_audio_zones.find(zone_anchor);
    CHECK(zone_anchor_pos != std::string::npos);
    if (zone_anchor_pos != std::string::npos) {
        authored_audio_zones.insert(zone_anchor_pos, R"JSON(
  "footstep_zones": [{
    "id": "metal_hall", "min": [0, 0], "max": [2, 4], "surface": "metal",
    "walk_radius": 9, "sprint_radius": 15, "crouch_radius": 3.5
  }],
  "ambient_zones": [{
    "id": "pipe_hum", "loop": "pipe_hum", "min": [0, 0, 0], "max": [2, 2.5, 4],
    "volume": 0.4, "fade_distance": 2
  }],
)JSON");
        sb::RuntimeMap audio_zones;
        CHECK(parse_map(authored_audio_zones, audio_zones, error));
        CHECK(audio_zones.footstep_zones.size() == 1);
        CHECK(audio_zones.footstep_zones[0].surface == "metal");
        CHECK(near(audio_zones.footstep_zones[0].sprint_radius, 15.0f));
        CHECK(sb::map_footstep_zone_at(audio_zones, 1.0f, 2.0f) == &audio_zones.footstep_zones[0]);
        CHECK(sb::map_footstep_zone_at(audio_zones, 2.0f, 2.0f) == nullptr);
        CHECK(audio_zones.ambient_zones.size() == 1);
        CHECK(audio_zones.ambient_zones[0].loop == "pipe_hum");
        CHECK(near(audio_zones.ambient_zones[0].volume, 0.4f));
        const auto rejects_audio_zone_edit = [&](const std::string& from, const std::string& to) {
            std::string invalid = authored_audio_zones;
            const std::size_t position = invalid.find(from);
            if (position == std::string::npos) return false;
            invalid.replace(position, from.size(), to);
            sb::RuntimeMap rejected;
            return !parse_map(invalid, rejected, error) && !error.empty();
        };
        CHECK(rejects_audio_zone_edit(R"JSON("surface": "metal")JSON", R"JSON("surface": "stone")JSON"));
        CHECK(rejects_audio_zone_edit(R"JSON("loop": "pipe_hum")JSON", R"JSON("loop": "unknown")JSON"));
        CHECK(rejects_audio_zone_edit(R"JSON("volume": 0.4)JSON", R"JSON("volume": 1.2)JSON"));
        CHECK(rejects_audio_zone_edit(R"JSON("crouch_radius": 3.5)JSON", R"JSON("crouch_radius": 16)JSON"));
    }

    // Enemy archetypes are authored per map; old content without the field defaults to stalker.
    std::string typed_enemy_map = kValidMap;
    const std::string views_field = R"JSON("views": [)JSON";
    const std::size_t view_field = typed_enemy_map.find(views_field);
    CHECK(view_field != std::string::npos);
    if (view_field != std::string::npos) {
        const std::string enemy_field = R"JSON("enemy": {"archetype": "crawler", "spawn": {"pos": [1, 0, 2]}, "patrol": [{"pos": [2, 2]}]},
  )JSON";
        typed_enemy_map.insert(view_field, enemy_field);
        sb::RuntimeMap typed_enemy;
        CHECK(parse_map(typed_enemy_map, typed_enemy, error));
        CHECK(typed_enemy.has_enemy && typed_enemy.enemy.archetype == "crawler");

        std::string legacy_enemy_map = typed_enemy_map;
        const std::string archetype_field = R"JSON("archetype": "crawler", )JSON";
        const std::size_t archetype_pos = legacy_enemy_map.find(archetype_field);
        CHECK(archetype_pos != std::string::npos);
        if (archetype_pos != std::string::npos) {
            legacy_enemy_map.erase(archetype_pos, archetype_field.size());
            sb::RuntimeMap legacy_enemy;
            CHECK(parse_map(legacy_enemy_map, legacy_enemy, error));
            CHECK(legacy_enemy.enemy.archetype == "stalker");
        }

        std::string unknown_enemy_map = typed_enemy_map;
        const std::string crawler_name = R"JSON("crawler")JSON";
        const std::size_t crawler_pos = unknown_enemy_map.find(crawler_name);
        CHECK(crawler_pos != std::string::npos);
        if (crawler_pos != std::string::npos) {
            unknown_enemy_map.replace(crawler_pos, crawler_name.size(), R"JSON("unknown")JSON");
            CHECK(!parse_map(unknown_enemy_map, typed_enemy, error));
        }
    }

    const sb::MapView* view = sb::find_view(map, "v");
    CHECK(view != nullptr && view->flashlight);
    CHECK(sb::find_view(map, "other") == nullptr);
    CHECK(std::string(sb::view_ui_name(sb::ViewUi::Menu)) == "menu");
    CHECK(map.strings.size() == 2);
    const std::string* title = sb::map_string(map, "menu_title");
    CHECK(title != nullptr && *title == "Paused");
    CHECK(sb::map_string(map, "missing") == nullptr);

    CHECK(rejects_map_edit("\"version\": 1", "\"version\": 2"));
    CHECK(rejects_map_edit("\"version\": 1", "\"version\": \"1\""));
    CHECK(rejects_map_edit("\"name\": \"test\",", ""));
    CHECK(rejects_map_edit("\"name\": \"test\"", "\"name\": \"\""));
    CHECK(rejects_map_edit("\"spawn\"", "\"spawn2\""));
    CHECK(rejects_map_edit("\"spawn\": {\"pos\": [1, 0, 2], \"yaw_degrees\": 45}",
                           "\"spawn\": {\"pos\": [1, 0], \"yaw_degrees\": 45}"));
    CHECK(rejects_map_edit("\"fog\": {\"color\": [0.1, 0.2, 0.3], \"start\": 1, \"end\": 10}",
                           "\"fog\": {\"color\": [0.1, 0.2, 0.3], \"start\": 10, \"end\": 10}"));
    CHECK(rejects_map_edit("\"id\": \"key\"", "\"id\": \"unknown_key\""));
    CHECK(rejects_map_edit("\"bounds_max\": [0.2, 0.1, 0.1]",
                           "\"bounds_max\": [0.2, -0.1, 0.1]"));
    CHECK(rejects_map_edit("\"fog\": {\"color\": [0.1, 0.2, 0.3], \"start\": 1, \"end\": 10}",
                           "\"fog\": {\"color\": [0.1, 0.2, 0.3], \"start\": -1, \"end\": 10}"));
    CHECK(rejects_map_edit("\"chunks\": [{", "\"chunks\": [{\"id\": \"c2\","));
    CHECK(rejects_map_edit("\"texture\": \"textures/a.png\"", "\"texture\": \"textures\\\\a.png\""));
    CHECK(rejects_map_edit("\"texture\": \"textures/a.png\"", "\"texture\": \"/textures/a.png\""));
    CHECK(rejects_map_edit("\"texture\": \"textures/a.png\"", "\"texture\": \"textures/../a.png\""));
    CHECK(rejects_map_edit("\"texture\": \"textures/a.png\"", "\"texture\": \"textures/a.jpg\""));
    CHECK(rejects_map_edit("\"mesh\": \"maps/a.cmesh\"", "\"mesh\": \"maps/a.png\""));
    CHECK(rejects_map_edit("\"texture\": \"textures/a.png\"", "\"texture\": \"\""));
    CHECK(rejects_map_edit("\"kind\": \"wall\"", "\"kind\": \"\""));
    CHECK(rejects_map_edit("\"min\": [0, 0, 0], \"max\": [1, 1, 1]", "\"min\": [2, 0, 0], \"max\": [1, 1, 1]"));
    CHECK(rejects_map_edit("\"speed\": 2.5", "\"speed\": 0"));
    CHECK(rejects_map_edit("\"tint\": [1, 0.5, 0.25]", "\"tint\": [1, 0.5]"));
    CHECK(rejects_map_edit("\"tint\": [1, 0.5, 0.25]", "\"tint\": [9, 0.5, 0.25]"));
    CHECK(rejects_map_edit("\"tint\": [1, 0.5, 0.25]", "\"tint\": [-0.1, 0.5, 0.25]"));
    CHECK(rejects_map_edit("\"tint\": [1, 0.8, 0.6]", "\"tint\": [1, 0.8, 9]"));
    CHECK(rejects_map_edit("\"radius\": 5", "\"radius\": 0"));
    CHECK(rejects_map_edit("\"intensity\": 1.5", "\"intensity\": -1"));
    CHECK(rejects_map_edit("\"ambient\": [0.1, 0.2, 0.3]", "\"ambient\": [1e300, 0.2, 0.3]"));
    CHECK(rejects_map_edit("\"speed\": 2.5", "\"speed\": 1000001"));
    CHECK(rejects_map_edit("\"tint\": [1, 0.5, 0.25]", "\"tint\": [1, 1e300, 0.25]"));
    CHECK(rejects_map_edit("\"noise_radius\": 12", "\"noise_radius\": 0"));
    CHECK(rejects_map_edit("\"noise_radius\": 12", "\"noise_radius\": 101"));
    CHECK(rejects_map_edit("\"volume\": 0.8", "\"volume\": 1.2"));
    std::string bad_scare_sound = kValidMap;
    const std::string scare_sound_field = "\"noise_radius\": 12, \"volume\": 0.8";
    const std::size_t sound_field_pos = bad_scare_sound.find(scare_sound_field);
    CHECK(sound_field_pos != std::string::npos);
    if (sound_field_pos != std::string::npos) {
        bad_scare_sound.replace(sound_field_pos, scare_sound_field.size(),
                                "\"noise_radius\": 12, \"volume\": 0.8, \"sound\": \"unknown\"");
        CHECK(!parse_map(bad_scare_sound, map, error));
    }
    std::string bad_scare_dependency = kValidMap;
    const std::string scare_volume_field = "\"volume\": 0.8";
    const std::size_t dependency_pos = bad_scare_dependency.find(scare_volume_field);
    CHECK(dependency_pos != std::string::npos);
    if (dependency_pos != std::string::npos) {
        bad_scare_dependency.replace(dependency_pos, scare_volume_field.size(),
                                     "\"volume\": 0.8, \"after_scare\": \"missing\"");
        CHECK(!parse_map(bad_scare_dependency, map, error));
    }
    std::string bad_scare_duration = kValidMap;
    const std::size_t duration_pos = bad_scare_duration.find(scare_volume_field);
    if (duration_pos != std::string::npos) {
        bad_scare_duration.replace(duration_pos, scare_volume_field.size(),
                                   "\"volume\": 0.8, \"duration_ticks\": 12.5");
        CHECK(!parse_map(bad_scare_duration, map, error));
    }
    CHECK(rejects_map_edit("\"trigger_max\": [2, 2, 2]", "\"trigger_max\": [0, 2, 2]"));
    std::string missing_scare_item = kValidMap;
    const std::size_t scare_pos = missing_scare_item.find("\"scares\"");
    const std::size_t scare_item_pos = missing_scare_item.find("\"required_item\": \"key\"", scare_pos);
    CHECK(scare_pos != std::string::npos && scare_item_pos != std::string::npos);
    if (scare_pos != std::string::npos && scare_item_pos != std::string::npos) {
        missing_scare_item.replace(scare_item_pos, std::string("\"required_item\": \"key\"").size(),
                                   "\"required_item\": \"missing_key\"");
        CHECK(!parse_map(missing_scare_item, map, error));
    }
    CHECK(rejects_map_edit("\"color\": [1, 0.5, 0.2]", "\"color\": [1, -0.5, 0.2]"));
    CHECK(rejects_map_edit("\"flashlight\": true", "\"flashlight\": 1"));
    CHECK(rejects_map_edit("\"ui\": \"overlay\"", "\"ui\": \"pause\""));
    CHECK(rejects_map_edit("\"name\": \"v\"", "\"name\": \"\""));
    CHECK(rejects_map_edit("\"menu_title\": \"Paused\"", "\"menu_title\": 2"));
    CHECK(rejects_map_edit("\"strings\": {\"menu_title\": \"Paused\", \"menu_resume\": \"Resume\"}",
                           "\"strings\": []"));
    CHECK(rejects_map_edit("\"strings\": {\"menu_title\": \"Paused\", \"menu_resume\": \"Resume\"}",
                           "\"strings\": {\"\": \"x\"}"));
    // Duplicate ids: reuse the chunk id in a second chunk, and duplicate a view.
    CHECK(rejects_map_edit("\"chunks\": [{",
                           "\"chunks\": [{\"id\": \"c\", \"bounds_min\": [0, 0, 0], \"bounds_max\": [1, 1, 1], "
                           "\"parts\": [{\"texture\": \"textures/a.png\", \"mesh\": \"maps/a.cmesh\"}]}, {"));
    CHECK(rejects_map_edit("\"views\": [{",
                           "\"views\": [{\"name\": \"v\", \"pos\": [1, 1, 1], \"yaw\": 10, \"pitch\": -5, "
                           "\"flashlight\": true, \"ui\": \"none\"}, {"));
    // Trigger-only cycles have no reachable seed flag and must be rejected.
    const std::string trigger_bounds = R"JSON("min": [0, 0, 0], "max": [2, 2, 2])JSON";
    std::string self_cycle = kValidMap;
    std::size_t trigger_pos = self_cycle.find(R"JSON("views": [)JSON");
    CHECK(trigger_pos != std::string::npos);
    if (trigger_pos != std::string::npos) {
        self_cycle.insert(trigger_pos, R"JSON("triggers": [{"id":"loop","requires_flag":"loop","sets_flag":"loop",)JSON" +
                          trigger_bounds + R"JSON(}],)JSON");
        CHECK(!parse_map(self_cycle, map, error));
    }
    std::string mutual_cycle = kValidMap;
    trigger_pos = mutual_cycle.find(R"JSON("views": [)JSON");
    if (trigger_pos != std::string::npos) {
        mutual_cycle.insert(trigger_pos,
            R"JSON("triggers": [
              {"id":"a","requires_flag":"b","sets_flag":"a",)JSON" + trigger_bounds +
            R"JSON(},
              {"id":"b","requires_flag":"a","sets_flag":"b",)JSON" + trigger_bounds +
            R"JSON(}],)JSON");
        CHECK(!parse_map(mutual_cycle, map, error));
    }
    std::string missing_trigger_text = kValidMap;
    trigger_pos = missing_trigger_text.find(R"JSON("views": [)JSON");
    if (trigger_pos != std::string::npos) {
        missing_trigger_text.insert(trigger_pos,
            R"JSON("triggers": [{"id":"text","message_key":"missing","sets_flag":"done",)JSON" +
            trigger_bounds + R"JSON(}],)JSON");
        CHECK(!parse_map(missing_trigger_text, map, error));
    }

    CHECK(!parse_map("not json", map, error));
    CHECK(!parse_map("[]", map, error));
}

void test_map_exit_validation() {
    std::string valid = kValidMap;
    const std::string old_chunk_bounds = R"JSON("bounds_max": [1, 1, 1])JSON";
    const std::size_t chunk_bounds_at = valid.find(old_chunk_bounds);
    CHECK(chunk_bounds_at != std::string::npos);
    if (chunk_bounds_at != std::string::npos) {
        valid.replace(chunk_bounds_at, old_chunk_bounds.size(),
                      R"JSON("bounds_max": [3, 2.5, 3])JSON");
    }
    const std::size_t object_end = valid.rfind('}');
    CHECK(object_end != std::string::npos);
    if (object_end != std::string::npos) {
        valid.insert(object_end,
            R"JSON(,
  "exits": [{"id":"to_annex","destination":"annex","min":[1.2,0,1.2],"max":[1.8,2,1.8]}]
)JSON");
    }

    sb::RuntimeMap map;
    std::string error;
    CHECK(sb::parse_runtime_map(valid, map, error));
    CHECK(map.exits.size() == 1u);
    if (!map.exits.empty()) CHECK(map.exits[0].destination == "annex");

    std::string unsafe_destination = valid;
    const std::string destination = R"JSON("destination":"annex")JSON";
    std::size_t pos = unsafe_destination.find(destination);
    CHECK(pos != std::string::npos);
    if (pos != std::string::npos) unsafe_destination.replace(pos, destination.size(),
        R"JSON("destination":"../escape")JSON");
    CHECK(!sb::parse_runtime_map(unsafe_destination, map, error));

    std::string self_destination = valid;
    pos = self_destination.find(destination);
    if (pos != std::string::npos) self_destination.replace(pos, destination.size(),
        R"JSON("destination":"test")JSON");
    CHECK(!sb::parse_runtime_map(self_destination, map, error));

    std::string duplicate = valid;
    const std::string one_exit = R"JSON({"id":"to_annex","destination":"annex","min":[1.2,0,1.2],"max":[1.8,2,1.8]})JSON";
    pos = duplicate.find(one_exit);
    CHECK(pos != std::string::npos);
    if (pos != std::string::npos) duplicate.replace(pos, one_exit.size(), one_exit + "," + one_exit);
    CHECK(!sb::parse_runtime_map(duplicate, map, error));

    std::string out_of_bounds = valid;
    const std::string max_bound = R"JSON("max":[1.8,2,1.8])JSON";
    pos = out_of_bounds.find(max_bound);
    if (pos != std::string::npos) out_of_bounds.replace(pos, max_bound.size(),
        R"JSON("max":[8,2,8])JSON");
    CHECK(!sb::parse_runtime_map(out_of_bounds, map, error));

    std::string blocked = valid;
    const std::string original_colliders =
        R"JSON("colliders": [{"id": "col", "min": [0, 0, 0], "max": [1, 1, 1], "kind": "wall"}])JSON";
    pos = blocked.find(original_colliders);
    CHECK(pos != std::string::npos);
    if (pos != std::string::npos) blocked.replace(pos, original_colliders.size(),
        R"JSON("colliders": [
          {"id":"col","min":[0,0,0],"max":[1,1,1],"kind":"wall"},
          {"id":"exit_block","min":[1.2,0,1.2],"max":[1.8,2,1.8],"kind":"wall"}
        ])JSON");
    CHECK(!sb::parse_runtime_map(blocked, map, error));
}

sb::CmeshData sample_mesh() {
    sb::CmeshData mesh;
    sb::CmeshVertex v0{};
    v0.pos[0] = 0.0f; v0.pos[1] = 0.25f; v0.pos[2] = -1.5f;
    v0.normal[0] = 0.0f; v0.normal[1] = 1.0f; v0.normal[2] = 0.0f;
    v0.uv[0] = 0.5f; v0.uv[1] = 0.75f;
    v0.rgba[0] = 10; v0.rgba[1] = 20; v0.rgba[2] = 30; v0.rgba[3] = 255;
    sb::CmeshVertex v1{};
    v1.pos[0] = 1.0f; v1.pos[1] = 0.0f; v1.pos[2] = 0.0f;
    v1.normal[0] = -1.0f; v1.normal[1] = 0.0f; v1.normal[2] = 0.0f;
    v1.uv[0] = 1.0f; v1.uv[1] = 0.0f;
    v1.rgba[0] = 1; v1.rgba[1] = 2; v1.rgba[2] = 3; v1.rgba[3] = 4;
    sb::CmeshVertex v2{};
    v2.pos[0] = 0.0f; v2.pos[1] = 0.0f; v2.pos[2] = 2.0f;
    v2.normal[0] = 0.0f; v2.normal[1] = 0.0f; v2.normal[2] = 1.0f;
    v2.uv[0] = 0.0f; v2.uv[1] = 1.0f;
    v2.rgba[0] = 255; v2.rgba[1] = 128; v2.rgba[2] = 0; v2.rgba[3] = 128;
    mesh.vertices = {v0, v1, v2};
    mesh.indices = {0, 1, 2};
    return mesh;
}

void test_cmesh() {
    const std::filesystem::path path = std::filesystem::temp_directory_path() / "sb_test_mesh.cmesh";
    std::string error;
    const sb::CmeshData mesh = sample_mesh();
    CHECK(sb::write_cmesh(path.string(), mesh, error));
    sb::CmeshData loaded;
    CHECK(sb::load_cmesh(path.string(), loaded, error));
    CHECK(loaded.vertices.size() == 3 && loaded.indices.size() == 3);
    CHECK(loaded.vertices[0].rgba[3] == 255);
    for (std::size_t i = 0; i < 3; ++i) {
        for (int axis = 0; axis < 3; ++axis) {
            CHECK(near(loaded.vertices[i].pos[axis], mesh.vertices[i].pos[axis]));
            CHECK(near(loaded.vertices[i].normal[axis], mesh.vertices[i].normal[axis]));
        }
        for (int axis = 0; axis < 2; ++axis) {
            CHECK(near(loaded.vertices[i].uv[axis], mesh.vertices[i].uv[axis]));
        }
        for (int channel = 0; channel < 4; ++channel) {
            CHECK(loaded.vertices[i].rgba[channel] == mesh.vertices[i].rgba[channel]);
        }
    }
    CHECK(loaded.indices[0] == 0 && loaded.indices[1] == 1 && loaded.indices[2] == 2);
    std::error_code ignored;
    std::filesystem::remove(path, ignored);

    // Invalid data cannot be written.
    sb::CmeshData bad = mesh;
    bad.indices = {0, 1, 3};
    CHECK(!sb::write_cmesh(path.string(), bad, error));
    bad = mesh;
    bad.indices = {0, 1};
    CHECK(!sb::write_cmesh(path.string(), bad, error));
    bad = mesh;
    bad.vertices.clear();
    CHECK(!sb::write_cmesh(path.string(), bad, error));
    bad = mesh;
    bad.vertices[0].pos[0] = std::nanf("");
    CHECK(!sb::write_cmesh(path.string(), bad, error));
    bad = mesh;
    bad.vertices[0].normal[1] = INFINITY;
    CHECK(!sb::write_cmesh(path.string(), bad, error));
    bad = mesh;
    bad.vertices[0].uv[1] = NAN;
    CHECK(!sb::write_cmesh(path.string(), bad, error));

    // Build raw bytes for corruption tests by writing a valid file first.
    CHECK(sb::write_cmesh(path.string(), mesh, error));
    std::vector<unsigned char> bytes;
    {
        std::FILE* file = nullptr;
#ifdef _MSC_VER
        fopen_s(&file, path.string().c_str(), "rb");
#else
        file = std::fopen(path.string().c_str(), "rb");
#endif
        CHECK(file != nullptr);
        if (file != nullptr) {
            unsigned char buffer[256];
            const std::size_t got = std::fread(buffer, 1, sizeof(buffer), file);
            bytes.assign(buffer, buffer + got);
            std::fclose(file);
        }
    }
    std::filesystem::remove(path, ignored);
    const std::size_t expected_size = 16u + 36u * 3u + 2u * 3u;
    CHECK(bytes.size() == expected_size);

    auto parse_bytes = [&](const std::vector<unsigned char>& input) {
        sb::CmeshData out;
        std::string err;
        return sb::parse_cmesh_bytes(input.data(), input.size(), out, err);
    };
    CHECK(parse_bytes(bytes));

    std::vector<unsigned char> mutant = bytes;
    mutant[0] = 'X';
    CHECK(!parse_bytes(mutant));
    mutant = bytes;
    mutant[4] = 2;  // version 2
    CHECK(!parse_bytes(mutant));
    mutant = bytes;
    mutant[8] = 0; mutant[9] = 0; mutant[10] = 0; mutant[11] = 0;  // vertex count 0
    CHECK(!parse_bytes(mutant));
    mutant = bytes;
    mutant[12] = 2; mutant[13] = 0; mutant[14] = 0; mutant[15] = 0;  // index count not a multiple of 3
    CHECK(!parse_bytes(mutant));
    mutant = bytes;
    mutant.resize(bytes.size() - 1);  // truncated
    CHECK(!parse_bytes(mutant));
    mutant = bytes;
    mutant.push_back(0);  // trailing byte
    CHECK(!parse_bytes(mutant));
    mutant = bytes;
    mutant.resize(8);  // truncated header
    CHECK(!parse_bytes(mutant));

    // Non-finite float in the first vertex position.
    mutant = bytes;
    const unsigned char nan_bits[4] = {0x00, 0x00, 0xc0, 0x7f};  // quiet NaN
    std::memcpy(mutant.data() + 16, nan_bits, 4);
    CHECK(!parse_bytes(mutant));
    mutant = bytes;
    const unsigned char inf_bits[4] = {0x00, 0x00, 0x80, 0x7f};  // +inf
    std::memcpy(mutant.data() + 16 + 12, inf_bits, 4);  // normal.x
    CHECK(!parse_bytes(mutant));
    mutant = bytes;
    std::memcpy(mutant.data() + 16 + 24, nan_bits, 4);  // uv.x
    CHECK(!parse_bytes(mutant));

    // Index 3 is out of range for 3 vertices.
    mutant = bytes;
    const std::size_t first_index = 16u + 36u * 3u;
    mutant[first_index] = 3;
    mutant[first_index + 1] = 0;
    CHECK(!parse_bytes(mutant));

    CHECK(!sb::parse_cmesh_bytes(nullptr, 0, loaded, error));
    CHECK(!sb::load_cmesh((std::filesystem::temp_directory_path() / "sb_missing_mesh.cmesh").string(), loaded, error));
    const std::filesystem::path oversized = std::filesystem::temp_directory_path() / "sb_oversized_mesh.cmesh";
    std::error_code file_error;
    { std::ofstream create(oversized, std::ios::binary); }
    std::filesystem::resize_file(oversized, 16u * 1024u * 1024u + 1u, file_error);
    CHECK(!file_error);
    if (!file_error) CHECK(!sb::load_cmesh(oversized.string(), loaded, error));
    std::filesystem::remove(oversized, file_error);
}

// Windows user folders may hold non-ASCII names. fopen only finds them if the
// process code page is UTF-8, which cmake/utf8.manifest sets.
void test_utf8_paths() {
    const char* name = "sb_test_\xC3\xBC_\xD8\xB3.tmp";  // u-umlaut and Arabic seen
    std::FILE* file = nullptr;
#ifdef _MSC_VER
    if (fopen_s(&file, name, "wb") != 0) file = nullptr;
#else
    file = std::fopen(name, "wb");
#endif
    CHECK(file != nullptr);
    if (file != nullptr) std::fclose(file);

    const std::filesystem::path path = std::filesystem::u8path(name);
    std::error_code ignored;
    CHECK(std::filesystem::exists(path, ignored));
    std::filesystem::remove(path, ignored);
}


void test_fixed_step_and_latch() {
    sb::FixedClock clock;
    CHECK(sb::fixed_step_alpha(clock) == 0.0f);
    CHECK(sb::fixed_step_advance(clock, 0.0) == 0);
    CHECK(sb::fixed_step_advance(clock, -1.0) == 0);
    CHECK(sb::fixed_step_advance(clock, 0.01) == 0);
    CHECK(near(sb::fixed_step_alpha(clock), 0.6f));
    const int expect_one = sb::fixed_step_advance(clock, 0.01);
    CHECK(expect_one == 1);

    sb::FixedClock clamped;
    CHECK(sb::fixed_step_advance(clamped, 10.0) == 15);  // 0.25 s * 60 Hz
    CHECK(near(sb::fixed_step_alpha(clamped), 0.0f));

    sb::FixedClock hz;
    int total_ticks = 0;
    for (int frame = 0; frame < 144; ++frame) {
        total_ticks += sb::fixed_step_advance(hz, 1.0 / 144.0);
        CHECK(sb::fixed_step_alpha(hz) >= 0.0f && sb::fixed_step_alpha(hz) < 1.0f);
    }
    CHECK(total_ticks == 60);

    sb::ButtonLatch latch;
    sb::PlayerInput frame;
    frame.interact = true;
    sb::latch_buttons(latch, frame);
    frame.interact = false;
    sb::latch_buttons(latch, frame);
    frame.interact = false;
    sb::latch_buttons(latch, frame);
    sb::PlayerInput tick;
    sb::consume_buttons(latch, tick);
    CHECK(tick.interact);
    CHECK(!tick.flashlight);
    tick = sb::PlayerInput{};
    sb::consume_buttons(latch, tick);
    CHECK(!tick.interact);
    CHECK(!tick.flashlight);
}

void test_rng() {
    sb::Rng a, b, c;
    sb::rng_seed(a, 12345u);
    sb::rng_seed(b, 12345u);
    sb::rng_seed(c, 12346u);
    bool differs = false;
    for (int i = 0; i < 64; ++i) {
        const uint32_t va = sb::rng_next_u32(a);
        const uint32_t vb = sb::rng_next_u32(b);
        const uint32_t vc = sb::rng_next_u32(c);
        CHECK(va == vb);
        if (va != vc) differs = true;
    }
    CHECK(differs);
    sb::rng_seed(a, 9u);
    for (int i = 0; i < 64; ++i) {
        const float f = sb::rng_next_float(a);
        CHECK(f >= 0.0f && f < 1.0f);
    }
}

void test_ray_box() {
    const sb::Aabb box{{0.0f, 0.0f, 0.0f}, {2.0f, 1.0f, 1.0f}};
    float t = 0.0f;
    sb::Vec3 p{};
    sb::Vec3 n{};

    CHECK(sb::ray_aabb(box, sb::Vec3{-1, 0.5f, 0.5f}, sb::Vec3{1, 0, 0}, 10.0f, t, p, n));
    CHECK(near(t, 1.0f) && near3(p, 0.0f, 0.5f, 0.5f) && near3(n, -1.0f, 0.0f, 0.0f));
    CHECK(sb::ray_aabb(box, sb::Vec3{3, 0.5f, 0.5f}, sb::Vec3{-1, 0, 0}, 10.0f, t, p, n));
    CHECK(near(t, 1.0f) && near3(p, 2.0f, 0.5f, 0.5f) && near3(n, 1.0f, 0.0f, 0.0f));
    CHECK(sb::ray_aabb(box, sb::Vec3{1, -1, 0.5f}, sb::Vec3{0, 1, 0}, 10.0f, t, p, n));
    CHECK(near(t, 1.0f) && near3(p, 1.0f, 0.0f, 0.5f) && near3(n, 0.0f, -1.0f, 0.0f));
    CHECK(sb::ray_aabb(box, sb::Vec3{1, 2, 0.5f}, sb::Vec3{0, -1, 0}, 10.0f, t, p, n));
    CHECK(near(t, 1.0f) && near3(p, 1.0f, 1.0f, 0.5f) && near3(n, 0.0f, 1.0f, 0.0f));
    CHECK(sb::ray_aabb(box, sb::Vec3{1, 0.5f, -1}, sb::Vec3{0, 0, 1}, 10.0f, t, p, n));
    CHECK(near(t, 1.0f) && near3(p, 1.0f, 0.5f, 0.0f) && near3(n, 0.0f, 0.0f, -1.0f));
    CHECK(sb::ray_aabb(box, sb::Vec3{1, 0.5f, 2}, sb::Vec3{0, 0, -1}, 10.0f, t, p, n));
    CHECK(near(t, 1.0f) && near3(p, 1.0f, 0.5f, 1.0f) && near3(n, 0.0f, 0.0f, 1.0f));

    // Misses: outside, parallel and too far, plus zero direction.
    CHECK(!sb::ray_aabb(box, sb::Vec3{-1, 2, 0.5f}, sb::Vec3{1, 0, 0}, 10.0f, t, p, n));
    CHECK(!sb::ray_aabb(box, sb::Vec3{-1, 0.5f, 2}, sb::Vec3{1, 0, 0}, 10.0f, t, p, n));
    CHECK(!sb::ray_aabb(box, sb::Vec3{-1, 0.5f, 0.5f}, sb::Vec3{1, 0, 0}, 0.5f, t, p, n));
    CHECK(!sb::ray_aabb(box, sb::Vec3{-1, 0.5f, 0.5f}, sb::Vec3{0, 1, 0}, 10.0f, t, p, n));
    CHECK(!sb::ray_aabb(box, sb::Vec3{-1, 0.5f, 0.5f}, sb::Vec3{0, 0, 0}, 10.0f, t, p, n));

    // Origin inside returns the exit surface.
    CHECK(sb::ray_aabb(box, sb::Vec3{1, 0.5f, 0.5f}, sb::Vec3{1, 0, 0}, 10.0f, t, p, n));
    CHECK(near(t, 1.0f) && near3(p, 2.0f, 0.5f, 0.5f) && near3(n, 1.0f, 0.0f, 0.0f));
    CHECK(sb::ray_aabb(box, sb::Vec3{1, 0.5f, 0.5f}, sb::Vec3{-1, 0, 0}, 10.0f, t, p, n));
    CHECK(near(t, 1.0f) && near3(p, 0.0f, 0.5f, 0.5f) && near3(n, -1.0f, 0.0f, 0.0f));

    const sb::Aabb a{{0, 0, 0}, {1, 1, 1}};
    CHECK(!sb::aabb_overlap(a, sb::Aabb{{1, 0, 0}, {2, 1, 1}}));
    CHECK(sb::aabb_overlap(a, sb::Aabb{{0.5f, 0, 0}, {2, 1, 1}}));
}

const char* kPlayMap = R"({
  "version": 1,
  "name": "play",
  "title": "Play Test",
  "ambient": [0.1, 0.1, 0.1],
  "spawn": {"pos": [2, 0, 2], "yaw_degrees": 0},
  "fog": {"color": [0.02, 0.02, 0.02], "start": 1, "end": 20},
  "chunks": [],
  "colliders": [
    {"id": "north", "min": [-1, 0, -0.5], "max": [5, 2.5, 0], "kind": "wall"},
    {"id": "south", "min": [-1, 0, 4.5], "max": [5, 2.5, 5], "kind": "wall"},
    {"id": "west", "min": [-0.5, 0, -0.5], "max": [0, 2.5, 5], "kind": "wall"},
    {"id": "east_top", "min": [4, 0, -0.5], "max": [4.5, 2.5, 1.5], "kind": "wall"},
    {"id": "east_bottom", "min": [4, 0, 2.5], "max": [4.5, 2.5, 4.5], "kind": "wall"},
    {"id": "block", "min": [2.5, 0, 2.5], "max": [3, 2.5, 3], "kind": "prop"}
  ],
  "doors": [{
    "id": "d",
    "parts": [{"texture": "textures/a.png", "mesh": "maps/d.cmesh"}],
    "closed_pos": [4.0, 0, 2.0], "open_pos": [4.0, 0, 3.0],
    "box_min": [-0.05, 0, -0.5], "box_max": [0.05, 2, 0.5],
    "speed": 1.2, "tint": [1, 1, 1]
  }],
  "lights": [],
  "views": [{"name": "v", "pos": [0, 0, 0], "yaw": 0, "pitch": 0, "flashlight": false, "ui": "none"}]
})";

bool play_map(sb::RuntimeMap& map, std::string& error) {
    return sb::parse_runtime_map(kPlayMap, map, error);
}

bool make_plan_fixture(sb::RuntimeMap& map, std::string& error) {
    if (!sb::parse_runtime_map(kPlayMap, map, error)) return false;
    map.line_stock = 1;
    map.smudge_seconds = 20.0f;

    sb::MapPlanRoom room;
    room.id = "paper_room";
    room.rect[0] = 0.0f; room.rect[1] = 0.0f;
    room.rect[2] = 4.0f; room.rect[3] = 4.0f;
    map.plan_rooms.push_back(room);

    sb::MapDraftWall wall;
    wall.id = "paper_gap";
    wall.kind = "pencil";
    wall.drawn = false;
    wall.set = false;
    wall.box_min[0] = 1.0f; wall.box_min[1] = 0.0f; wall.box_min[2] = 1.0f;
    wall.box_max[0] = 1.5f; wall.box_max[1] = 2.5f; wall.box_max[2] = 3.0f;
    wall.tint[0] = 1.0f; wall.tint[1] = 1.0f; wall.tint[2] = 1.0f;
    wall.rooms.push_back("paper_room");
    map.draft_walls.push_back(wall);
    return true;
}

void test_plan_editing_and_save_state() {
    sb::RuntimeMap map;
    std::string error;
    CHECK(make_plan_fixture(map, error));
    sb::GameConfig config;
    sb::GameState game;
    CHECK(sb::game_start(game, map, 101u, config, error));
    CHECK(game.plan.lines_in_hand == 1);
    CHECK(game.plan.order.empty());
    CHECK(game.world.drafts.size() == 1u);
    CHECK(!sb::world_draft_solid(game.world.drafts[0]));

    game.plan.open = true;
    CHECK(sb::plan_toggle_wall(game, 0, config) == sb::PlanResult::NotVisited);
    CHECK(game.plan.lines_in_hand == 1);
    sb::plan_mark_player_room(game);
    CHECK((game.plan.visited_rooms & 1u) != 0u);

    game.plan.lines_in_hand = 0;
    CHECK(sb::plan_toggle_wall(game, 0, config) == sb::PlanResult::NoLines);
    game.plan.lines_in_hand = 1;

    game.player.pos = sb::Vec3{1.25f, 0.0f, 2.0f};
    CHECK(sb::plan_toggle_wall(game, 0, config) == sb::PlanResult::Occupied);
    CHECK(game.plan.lines_in_hand == 1);
    game.player.pos = sb::Vec3{2.0f, 0.0f, 2.0f};
    game.player.prev_pos = game.player.pos;

    CHECK(sb::plan_toggle_wall(game, 0, config) == sb::PlanResult::Drawn);
    CHECK(game.map.draft_walls[0].drawn && game.world.drafts[0].drawn);
    CHECK(game.plan.lines_in_hand == 0 && game.plan.order.size() == 1u);
    CHECK(game.plan.order[0] == 0u && sb::world_draft_solid(game.world.drafts[0]));

    sb::Vec3 blocked_move{2.0f, 0.0f, 2.0f};
    sb::world_move_player(game.world, blocked_move, config.player.half_extent,
                          config.player.skin_width, sb::Vec3{-1.0f, 0.0f, 0.0f});
    CHECK(blocked_move.x > 1.75f && blocked_move.x < 1.9f);

    sb::plan_tick_walls(game, 1.5f);
    CHECK(near(game.world.drafts[0].progress, 1.0f));
    CHECK(sb::plan_toggle_wall(game, 0, config) == sb::PlanResult::Erased);
    CHECK(!game.map.draft_walls[0].drawn && !game.world.drafts[0].drawn);
    CHECK(game.plan.lines_in_hand == 1 && game.plan.order.empty());
    CHECK(sb::world_draft_solid(game.world.drafts[0]));
    sb::plan_tick_walls(game, 0.75f);
    CHECK(near(game.world.drafts[0].progress, 0.5f));
    CHECK(sb::world_draft_solid(game.world.drafts[0]));
    sb::plan_tick_walls(game, 0.75f);
    CHECK(near(game.world.drafts[0].progress, 0.0f));
    CHECK(!sb::world_draft_solid(game.world.drafts[0]));

    game.enemy.active = true;
    game.enemy.pos = sb::Vec3{1.25f, 0.0f, 2.0f};
    CHECK(sb::plan_toggle_wall(game, 0, config) == sb::PlanResult::Occupied);
    game.enemy.active = false;
    CHECK(game.plan.lines_in_hand == 1 && !game.world.drafts[0].drawn);

    // The modal opens on the Q event, freezes walking, and E edits its initial selection.
    sb::GameState modal;
    CHECK(sb::game_start(modal, map, 102u, config, error));
    const sb::Vec3 modal_start = modal.player.pos;
    sb::PlayerInput open_plan;
    open_plan.plan = true;
    open_plan.move_forward = 1.0f;
    sb::game_tick(modal, open_plan, config);
    CHECK(modal.plan.open && modal.plan.cursor == 0);
    CHECK(near3(modal.player.pos, modal_start.x, modal_start.y, modal_start.z));
    sb::PlayerInput draw_plan;
    draw_plan.interact = true;
    sb::game_tick(modal, draw_plan, config);
    CHECK(modal.map.draft_walls[0].drawn && modal.plan.lines_in_hand == 0);
    sb::PlayerInput close_plan;
    close_plan.plan_close = true;
    sb::game_tick(modal, close_plan, config);
    CHECK(!modal.plan.open);

    // Save midway through an erase: the lowered wall must still block after load.
    sb::GameState saved_game;
    CHECK(sb::game_start(saved_game, map, 103u, config, error));
    sb::plan_mark_player_room(saved_game);
    saved_game.plan.open = true;
    CHECK(sb::plan_toggle_wall(saved_game, 0, config) == sb::PlanResult::Drawn);
    sb::plan_tick_walls(saved_game, 0.75f);
    CHECK(near(saved_game.world.drafts[0].progress, 0.5f));
    CHECK(sb::plan_toggle_wall(saved_game, 0, config) == sb::PlanResult::Erased);
    sb::plan_tick_walls(saved_game, 0.25f);
    saved_game.plan.open = false;

    std::string json;
    saved_game.plan.open = true;
    CHECK(!sb::game_save_to_json(saved_game, json, error));
    saved_game.plan.open = false;
    CHECK(sb::game_save_to_json(saved_game, json, error));
    CHECK(json.find("\"draft_walls\"") != std::string::npos);
    sb::GameState restored;
    CHECK(sb::game_load_from_json(json, map, config, restored, error));
    CHECK(!restored.plan.open);
    CHECK(restored.plan.lines_in_hand == 1 && restored.plan.order.empty());
    CHECK(!restored.world.drafts[0].drawn);
    CHECK(restored.world.drafts[0].progress > 0.3f && restored.world.drafts[0].progress < 0.5f);
    CHECK(sb::world_draft_solid(restored.world.drafts[0]));

    // A map visited earlier in the campaign keeps its plan progress across level changes.
    sb::RuntimeMap other_map = map;
    other_map.name = "plan_other";
    sb::GameState other_level;
    CHECK(sb::game_enter_level(restored, other_map, config, other_level, error));
    sb::GameState returned;
    CHECK(sb::game_enter_level(other_level, map, config, returned, error));
    CHECK(returned.plan.lines_in_hand == 1 && returned.plan.order.empty());
    CHECK(returned.plan.visited_rooms == restored.plan.visited_rooms);
    CHECK(!returned.world.drafts[0].drawn);
    CHECK(near(returned.world.drafts[0].progress, restored.world.drafts[0].progress));
    CHECK(sb::world_draft_solid(returned.world.drafts[0]));
}

void test_plan_smudge_and_pencil_audio() {
    sb::RuntimeMap map;
    std::string error;
    CHECK(play_map(map, error));
    map.line_stock = 1;
    map.smudge_seconds = 1.0f;

    sb::MapPlanRoom room;
    room.id = "whole_floor";
    room.rect[0] = 0.0f; room.rect[1] = 0.0f;
    room.rect[2] = 4.0f; room.rect[3] = 4.5f;
    map.plan_rooms.push_back(room);

    sb::MapDraftWall wall;
    wall.id = "partition";
    wall.kind = "pencil";
    wall.box_min[0] = 2.0f; wall.box_min[1] = 0.0f; wall.box_min[2] = 0.0f;
    wall.box_max[0] = 2.5f; wall.box_max[1] = 2.5f; wall.box_max[2] = 4.5f;
    wall.rooms.push_back("whole_floor");
    map.draft_walls.push_back(wall);

    map.has_enemy = true;
    map.enemy.id = "test_stalker";
    map.enemy.spawn_pos[0] = 1.0f; map.enemy.spawn_pos[1] = 0.0f; map.enemy.spawn_pos[2] = 2.0f;
    map.enemy.spawn_yaw_degrees = 90.0f;
    map.enemy.patrol.push_back(sb::MapEnemyPoint{{1.0f, 1.0f}, 0.2f});
    map.enemy.patrol.push_back(sb::MapEnemyPoint{{1.0f, 4.0f}, 0.2f});

    sb::GameConfig config;
    sb::GameState game;
    CHECK(sb::game_start(game, map, 104u, config, error));
    game.player.pos = sb::Vec3{3.5f, 0.0f, 2.0f};
    game.player.prev_pos = game.player.pos;
    sb::plan_mark_player_room(game);
    game.plan.open = true;

    CHECK(sb::plan_toggle_wall(game, 0, config) == sb::PlanResult::Drawn);
    CHECK(game.sounds.written == 2u);
    const sb::SoundEvent* scratch = sb::sound_event_at(game.sounds, 0u);
    const sb::SoundEvent* grind = sb::sound_event_at(game.sounds, 1u);
    CHECK(scratch != nullptr && scratch->cue == sb::SoundCue::PencilDraw && scratch->spatial);
    CHECK(grind != nullptr && grind->cue == sb::SoundCue::WallGrind && grind->spatial);
    CHECK(scratch != nullptr && near(scratch->pos[0], 2.6f) && near(scratch->pos[1], 1.25f));
    const sb::NoiseEvent* pencil = sb::noise_log_at(game.noise_log, 0u);
    CHECK(pencil != nullptr && pencil->kind == sb::NoiseKind::Pencil &&
          near(pencil->radius, 14.0f) && near(pencil->pos.x, 2.6f));
    CHECK(pencil != nullptr && std::string(sb::noise_kind_name(pencil->kind)) == "pencil");
    CHECK(std::string(sb::sound_caption_key(sb::SoundCue::PencilDraw)) == "caption_pencil_draw");
    CHECK(std::string(sb::sound_caption_key(sb::SoundCue::PencilErase)) == "caption_pencil_erase");
    CHECK(std::string(sb::sound_caption_key(sb::SoundCue::WallGrind)) == "caption_wall_grind");

    std::vector<sb::Vec3> route;
    CHECK(!sb::world_find_path(game.world, game.enemy.pos, game.player.pos, route));
    if (pencil != nullptr) {
        sb::enemy_hear_noise(game.enemy, game.world, *pencil, config.enemy);
        CHECK(game.enemy.mode == sb::EnemyMode::Investigate);
        CHECK(game.enemy.last_noise_kind == sb::NoiseKind::Pencil);
    }

    game.plan.open = false;
    for (int i = 0; i < 30; ++i) sb::game_tick(game, sb::PlayerInput{}, config);
    CHECK(game.plan.unreachable_ticks == 30);

    // Time on a floor remains paused, rather than reset, while visiting another floor.
    sb::RuntimeMap other_map = map;
    other_map.name = "plan_other";
    sb::GameState other_level;
    CHECK(sb::game_enter_level(game, other_map, config, other_level, error));
    std::string campaign_save;
    CHECK(sb::game_save_to_json(other_level, campaign_save, error));
    sb::GameState loaded_other;
    CHECK(sb::game_load_from_json(campaign_save, other_map, config, loaded_other, error));
    CHECK(loaded_other.checkpoint.has_value());
    CHECK(loaded_other.checkpoint->others.size() == 1u);

    // A configured enemy may be dormant at save time before it has awakened.
    const bool enemy_was_active = loaded_other.enemy.active;
    loaded_other.enemy.active = false;
    std::string dormant_save;
    CHECK(sb::game_save_to_json(loaded_other, dormant_save, error));
    sb::GameState dormant_load;
    CHECK(sb::game_load_from_json(dormant_save, other_map, config, dormant_load, error));
    CHECK(!dormant_load.enemy.active);
    loaded_other.enemy.active = enemy_was_active;

    // Checkpoint walls may cover an authored patrol point. Retry must still reset
    // the enemy at spawn instead of rejecting a valid player-created floor state.
    loaded_other.map.enemy.patrol[1].pos[0] = 2.25f;
    loaded_other.map.enemy.patrol[1].pos[1] = 2.5f;
    if (!loaded_other.map.enemies.empty()) {
        loaded_other.map.enemies.front().patrol = loaded_other.map.enemy.patrol;
    }
    loaded_other.player.pos = sb::Vec3{3.3f, 0.0f, 2.0f};
    loaded_other.player.prev_pos = loaded_other.player.pos;
    sb::plan_mark_player_room(loaded_other);
    loaded_other.plan.open = true;
    CHECK(sb::plan_toggle_wall(loaded_other, 0, config) == sb::PlanResult::Drawn);
    loaded_other.plan.open = false;
    CHECK(sb::game_set_checkpoint(loaded_other, error));

    sb::SoundEvent pending_retry_sound;
    pending_retry_sound.cue = sb::SoundCue::DoorClunk;
    sb::sound_push(loaded_other.sounds, pending_retry_sound);
    const uint32_t retry_sound_sequence = loaded_other.sounds.written - 1u;
    loaded_other.enemy.pos = sb::Vec3{2.7f, 0.0f, 3.8f};
    loaded_other.enemy.prev_pos = loaded_other.enemy.pos;
    loaded_other.failed = true;
    loaded_other.fail_count = 1;
    if (!sb::game_retry(loaded_other, config, error)) {
        std::fprintf(stderr, "checkpoint retry error: %s\\n", error.c_str());
        CHECK(false);
    }
    CHECK(!loaded_other.failed && loaded_other.fail_count == 1);
    CHECK(loaded_other.level_states.size() == 1u);
    CHECK(loaded_other.level_states[0].map_name == map.name);
    CHECK(loaded_other.level_states[0].plan_unreachable_ticks == 30);
    CHECK(sb::world_draft_solid(loaded_other.world.drafts[0]));
    CHECK(near3(loaded_other.enemy.pos, other_map.enemy.spawn_pos[0], other_map.enemy.spawn_pos[1],
                other_map.enemy.spawn_pos[2]));
    CHECK(sb::sound_event_at(loaded_other.sounds, retry_sound_sequence) != nullptr);
    sb::GameState returned;
    CHECK(sb::game_enter_level(loaded_other, map, config, returned, error));
    CHECK(returned.plan.unreachable_ticks == 30);
    CHECK(!sb::world_player_overlaps(returned.world, returned.player.pos, config.player.half_extent));
    CHECK(returned.plan.order.size() == 1u && returned.map.draft_walls[0].drawn);

    std::string save;
    CHECK(sb::game_save_to_json(game, save, error));
    sb::GameState loaded;
    CHECK(sb::game_load_from_json(save, map, config, loaded, error));
    CHECK(loaded.plan.unreachable_ticks == 30);
    for (int i = 0; i < 30; ++i) sb::game_tick(loaded, sb::PlayerInput{}, config);
    CHECK(!loaded.map.draft_walls[0].drawn);
    CHECK(loaded.plan.order.empty() && loaded.plan.lines_in_hand == 1);
    CHECK(loaded.plan.unreachable_ticks == 0);
    CHECK(loaded.plan.last_result == sb::PlanResult::Smudged);
    CHECK(loaded.message == sb::GameMessage::PlanSmudged);
    CHECK(std::string(sb::game_message_key(loaded.message)) == "hud_plan_smudged");
    CHECK(loaded.sounds.written >= 2u);
    const sb::SoundEvent* erasure = sb::sound_event_at(loaded.sounds, loaded.sounds.written - 2u);
    const sb::SoundEvent* moving = sb::sound_event_at(loaded.sounds, loaded.sounds.written - 1u);
    CHECK(erasure != nullptr && erasure->cue == sb::SoundCue::PencilErase);
    CHECK(moving != nullptr && moving->cue == sb::SoundCue::WallGrind);
    const sb::NoiseEvent* smudge_noise = sb::noise_log_at(loaded.noise_log, loaded.noise_log.written - 1u);
    CHECK(smudge_noise != nullptr && smudge_noise->kind == sb::NoiseKind::Pencil);

    // An accessible player position resets the timer instead of consuming a line.
    sb::GameState reachable;
    CHECK(sb::game_start(reachable, map, 105u, config, error));
    reachable.player.pos = sb::Vec3{1.3f, 0.0f, 2.0f};
    reachable.player.prev_pos = reachable.player.pos;
    sb::plan_mark_player_room(reachable);
    reachable.plan.open = true;
    CHECK(sb::plan_toggle_wall(reachable, 0, config) == sb::PlanResult::Drawn);
    reachable.enemy.pos = sb::Vec3{1.2f, 0.0f, 3.5f};
    reachable.enemy.prev_pos = reachable.enemy.pos;
    reachable.player.pos = sb::Vec3{1.5f, 0.0f, 3.5f};
    reachable.player.prev_pos = reachable.player.pos;
    reachable.plan.unreachable_ticks = 30;
    reachable.tick_count = 29;
    reachable.plan.open = false;
    sb::plan_tick_smudge(reachable, config);
    CHECK(reachable.plan.unreachable_ticks == 0);
    CHECK(reachable.map.draft_walls[0].drawn);
}

void test_multiple_enemies_and_pacing() {
    std::string plural = kPlayMap;
    const std::size_t views_at = plural.find(R"JSON("views": [)JSON");
    CHECK(views_at != std::string::npos);
    if (views_at == std::string::npos) return;
    plural.insert(views_at, R"JSON("enemies": [
      {"id":"west_patrol","archetype":"stalker",
       "spawn":{"pos":[0.8,0,1.0],"yaw_degrees":90},
       "patrol":[{"pos":[1.1,1.0]},{"pos":[1.2,3.5]},{"pos":[3.5,3.5]}]},
      {"id":"east_patrol","archetype":"crawler",
       "spawn":{"pos":[3.5,0,3.8],"yaw_degrees":180},
       "patrol":[{"pos":[3.5,3.3]},{"pos":[3.5,1.0]}]}
    ],
    )JSON");

    sb::RuntimeMap map;
    std::string error;
    CHECK(sb::parse_runtime_map(plural, map, error));
    CHECK(map.has_enemy && map.enemies.size() == 2u);
    CHECK(map.enemy.id == "west_patrol" && map.enemy.archetype == "stalker");
    CHECK(map.enemies[1].id == "east_patrol" && map.enemies[1].archetype == "crawler");

    std::string duplicate_id = plural;
    const std::string second_id = R"JSON("id":"east_patrol")JSON";
    const std::size_t duplicate_at = duplicate_id.find(second_id);
    CHECK(duplicate_at != std::string::npos);
    if (duplicate_at != std::string::npos) {
        duplicate_id.replace(duplicate_at, second_id.size(), R"JSON("id":"west_patrol")JSON");
        CHECK(!sb::parse_runtime_map(duplicate_id, map, error));
    }
    std::string both_forms = plural;
    const std::size_t enemy_at = both_forms.find(R"JSON("enemies": [)JSON");
    CHECK(enemy_at != std::string::npos);
    if (enemy_at != std::string::npos) {
        both_forms.replace(enemy_at, std::string(R"JSON("enemies": [)JSON").size(),
                            R"JSON("enemy": {}, "enemies": [)JSON");
        CHECK(!sb::parse_runtime_map(both_forms, map, error));
    }

    CHECK(sb::parse_runtime_map(plural, map, error));
    sb::GameConfig config;
    config.enemy.patrol_near_quiet_seconds = 0.5f;
    sb::GameState first;
    sb::GameState second;
    CHECK(sb::game_start(first, map, 0x12345678u, config, error));
    CHECK(sb::game_start(second, map, 0x12345678u, config, error));
    CHECK(first.enemy.active && first.additional_enemies.size() == 1u);
    CHECK(first.enemy.id == "west_patrol" && first.additional_enemies[0].id == "east_patrol");
    CHECK(first.additional_enemies[0].archetype == sb::EnemyArchetype::Crawler);
    for (int tick = 0; tick < 24; ++tick) {
        sb::game_tick(first, sb::PlayerInput{}, config);
        sb::game_tick(second, sb::PlayerInput{}, config);
    }
    CHECK(near3(first.enemy.pos, second.enemy.pos.x, second.enemy.pos.y, second.enemy.pos.z));
    CHECK(near3(first.additional_enemies[0].pos, second.additional_enemies[0].pos.x,
                second.additional_enemies[0].pos.y, second.additional_enemies[0].pos.z));
    CHECK(first.rng.state == second.rng.state);

    // After a quiet stretch the patrol selects a reachable route point near
    // the player; the enemy still approaches it through its normal path.
    sb::RuntimeMap pacing_map;
    CHECK(sb::parse_runtime_map(kPlayMap, pacing_map, error));
    sb::GameState pacing_game;
    CHECK(sb::game_start(pacing_game, pacing_map, 9u, config, error));
    sb::MapEnemy pacing_definition;
    pacing_definition.id = "director";
    pacing_definition.spawn_pos[0] = 0.8f;
    pacing_definition.spawn_pos[1] = 0.0f;
    pacing_definition.spawn_pos[2] = 1.0f;
    pacing_definition.patrol = {
        sb::MapEnemyPoint{{1.1f, 1.0f}, 0.0f},
        sb::MapEnemyPoint{{1.2f, 3.5f}, 0.0f},
        sb::MapEnemyPoint{{3.5f, 3.5f}, 0.0f},
    };
    sb::EnemyConfig fast_director = config.enemy;
    fast_director.patrol_near_quiet_seconds = 0.015f;
    sb::EnemyState directed;
    CHECK(sb::enemy_init(pacing_map, pacing_definition, pacing_game.world, fast_director, directed, error));
    sb::Rng rng{11u};
    sb::EnemyTickResult tick_result;
    sb::PlayerVisibility hidden;
    hidden.hidden = true;
    const sb::Vec3 player_position{3.5f, 0.0f, 3.5f};
    sb::enemy_tick(directed, pacing_game.world, player_position, rng, fast_director, tick_result, hidden);
    CHECK(directed.target_active);
    CHECK(near(directed.target.x, 3.5f) && near(directed.target.z, 3.5f));
}

void test_enemy_awareness_and_stealth() {
    sb::RuntimeMap map;
    std::string error;
    CHECK(play_map(map, error));
    sb::World world;
    CHECK(sb::world_init(map, world, error));
    const sb::EnemyConfig config;
    sb::Rng rng;
    sb::rng_seed(rng, 3u);

    // Ticks until a stationary enemy facing +X starts chasing a player 3 m away.
    const auto ticks_to_chase = [&](const sb::PlayerVisibility& visibility) {
        sb::EnemyState enemy;
        enemy.active = true;
        enemy.pos = sb::Vec3{0.6f, 0.0f, 1.0f};
        enemy.yaw_degrees = 90.0f;
        enemy.pause_timer = 100.0f;
        for (int tick = 1; tick <= 600; ++tick) {
            enemy.pos = sb::Vec3{0.6f, 0.0f, 1.0f};
            enemy.yaw_degrees = 90.0f;
            sb::EnemyTickResult result;
            sb::enemy_tick(enemy, world, sb::Vec3{3.6f, 0.0f, 1.0f}, rng, config, result, visibility);
            if (enemy.mode == sb::EnemyMode::Chase) return tick;
        }
        return 0;
    };
    sb::PlayerVisibility standing;
    sb::PlayerVisibility sneaking;
    sneaking.crouched = true;
    sneaking.light_on = false;
    const int fast = ticks_to_chase(standing);
    const int slow = ticks_to_chase(sneaking);
    CHECK(fast > 1 && slow > fast);

    // The render pose interpolates the distance-driven gait and detects a stopped actor.
    sb::EnemyState animated;
    animated.active = true;
    animated.prev_pos = sb::Vec3{0.0f, 0.0f, 0.0f};
    animated.pos = sb::Vec3{0.5f, 0.0f, 0.0f};
    animated.prev_gait_phase = 1.0f;
    animated.gait_phase = 3.0f;
    const sb::EnemyRenderState walking_pose = sb::enemy_render_state(animated, 0.25f);
    CHECK(walking_pose.active && walking_pose.moving);
    CHECK(near(walking_pose.gait_phase, 1.5f, 1e-5f));
    animated.prev_pos = animated.pos;
    const sb::EnemyRenderState idle_pose = sb::enemy_render_state(animated, 1.0f);
    CHECK(!idle_pose.moving);

    // The authored archetype selects a distinct runtime rig and traversal cadence.
    sb::MapEnemy archetype_data;
    archetype_data.patrol.push_back(sb::MapEnemyPoint{});
    archetype_data.archetype = "crawler";
    sb::EnemyState crawler;
    sb::enemy_reset_from_map(archetype_data, config, crawler);
    CHECK(crawler.archetype == sb::EnemyArchetype::Crawler);
    CHECK(sb::enemy_render_state(crawler, 1.0f).archetype == sb::EnemyArchetype::Crawler);
    archetype_data.archetype = "heavy";
    sb::EnemyState heavy;
    sb::enemy_reset_from_map(archetype_data, config, heavy);
    CHECK(heavy.archetype == sb::EnemyArchetype::Heavy);
    archetype_data.archetype = "stalker";
    sb::EnemyState stalker;
    sb::enemy_reset_from_map(archetype_data, config, stalker);
    CHECK(stalker.archetype == sb::EnemyArchetype::Stalker);

    sb::EnemyConfig tuned = config;
    CHECK(sb::enemy_set_tuning(tuned, "chase_speed", 3.5f) && near(tuned.chase_speed, 3.5f));
    CHECK(!sb::enemy_set_tuning(tuned, "no_such_field", 1.0f));
}

void test_items_battery_and_throwing() {
    sb::RuntimeMap map;
    std::string error;
    CHECK(play_map(map, error));
    sb::MapPickup battery;
    battery.id = "cell";
    battery.label = "CELL";
    battery.kind = "battery";
    battery.pos[0] = 2.0f;
    battery.pos[1] = 1.5f;
    battery.pos[2] = 1.0f;
    for (int axis = 0; axis < 3; ++axis) {
        battery.bounds_min[axis] = -0.2f;
        battery.bounds_max[axis] = 0.2f;
    }
    map.pickups.push_back(battery);
    sb::MapPickup bottle = battery;
    bottle.id = "bottle";
    bottle.kind = "throwable";
    bottle.pos[0] = 1.0f;
    bottle.pos[2] = 2.0f;
    map.pickups.push_back(bottle);
    sb::MapPickup flashlight = battery;
    flashlight.id = "flashlight";
    flashlight.label = "FLASHLIGHT";
    flashlight.kind = "flashlight";
    map.pickups.push_back(flashlight);

    sb::GameConfig config;
    config.items.battery_seconds = 2.0f;
    sb::GameState game;
    CHECK(sb::game_start(game, map, 5u, config, error));
    CHECK(!sb::game_has_flashlight(game) && !game.player.flashlight && near(game.player.battery, 0.0f));

    sb::PlayerInput toggle_before_pickup;
    toggle_before_pickup.flashlight = true;
    sb::game_tick(game, toggle_before_pickup, config);
    CHECK(!game.player.flashlight && game.message == sb::GameMessage::NoFlashlight);

    sb::PlayerInput use;
    use.interact = true;
    sb::game_tick(game, use, config);
    CHECK(game.batteries == 1 && game.inventory.empty() && game.pickup_taken[0] == 1u);
    sb::PlayerInput recharge_before_pickup;
    recharge_before_pickup.use_battery = true;
    sb::game_tick(game, recharge_before_pickup, config);
    CHECK(game.batteries == 1 && near(game.player.battery, 0.0f) &&
          game.message == sb::GameMessage::NoFlashlight);

    // The flashlight is a separate, permanent pickup. Collecting it supplies
    // the initial charge; pressing F is still required to turn the beam on.
    sb::game_tick(game, use, config);
    CHECK(sb::game_has_flashlight(game) && !game.player.flashlight && near(game.player.battery, 1.0f));
    sb::PlayerInput toggle;
    toggle.flashlight = true;
    sb::game_tick(game, toggle, config);
    CHECK(game.player.flashlight);

    game.player.yaw_degrees = 270.0f;  // face -X towards the bottle
    sb::game_tick(game, use, config);
    CHECK(game.throwables == 1);

    const sb::PlayerInput idle;
    for (int i = 0; i < 150; ++i) sb::game_tick(game, idle, config);
    CHECK(!game.player.flashlight && near(game.player.battery, 0.0f));
    sb::PlayerInput dead_toggle;
    dead_toggle.flashlight = true;
    sb::game_tick(game, dead_toggle, config);
    CHECK(!game.player.flashlight && game.message == sb::GameMessage::FlashlightDead);
    sb::PlayerInput recharge;
    recharge.use_battery = true;
    sb::game_tick(game, recharge, config);
    CHECK(game.batteries == 0 && near(game.player.battery, 1.0f));

    sb::PlayerInput throwing;
    throwing.throw_item = true;
    throwing.crouch = true;
    const uint32_t before = game.noise_log.written;
    sb::game_tick(game, throwing, config);
    CHECK(game.throwables == 0 && game.noise_log.written == before);
    CHECK(game.projectiles.size() == 1 && game.projectiles[0].velocity.x < 0.0f);
    CHECK(game.player.crouched);

    // M7: the bottle flies; the impact noise arrives only when it lands. The
    // flight ticks run without crouch held, so the player is standing again by
    // the time the impact arrives.
    int flight_ticks = 0;
    while (game.noise_log.written == before && flight_ticks < 120) {
        sb::game_tick(game, idle, config);
        ++flight_ticks;
    }
    CHECK(flight_ticks >= 5 && game.noise_log.written > before && game.projectiles.empty());
    const sb::NoiseEvent* noise = sb::noise_log_at(game.noise_log, game.noise_log.written - 1u);
    CHECK(noise != nullptr && noise->kind == sb::NoiseKind::Impact && noise->pos.x < game.player.pos.x);

    // Throw aiming starts at the interpolated crouch eye height. A low blocker
    // should stop a crouched throw in flight while a standing throw clears it.
    sb::RuntimeMap low_map;
    CHECK(play_map(low_map, error));
    sb::MapCollider low_blocker;
    low_blocker.id = "low_blocker";
    low_blocker.min[0] = 1.0f;
    low_blocker.min[1] = 0.8f;
    low_blocker.min[2] = 1.5f;
    low_blocker.max[0] = 1.2f;
    low_blocker.max[1] = 1.3f;
    low_blocker.max[2] = 2.5f;
    low_blocker.kind = "prop";
    low_map.colliders.push_back(low_blocker);

    sb::GameState standing_throw;
    CHECK(sb::game_start(standing_throw, low_map, 7u, config, error));
    standing_throw.player.yaw_degrees = 270.0f;
    standing_throw.throwables = 1;
    sb::PlayerInput throw_now;
    throw_now.throw_item = true;
    sb::game_tick(standing_throw, throw_now, config);
    CHECK(standing_throw.projectiles.size() == 1);
    for (int i = 0; i < 120 && !standing_throw.projectiles.empty(); ++i) {
        sb::game_tick(standing_throw, sb::PlayerInput{}, config);
    }
    const sb::NoiseEvent* standing_impact =
        sb::noise_log_at(standing_throw.noise_log, standing_throw.noise_log.written - 1u);
    // The level standing release clears the 1.3 m blocker and strikes the west wall.
    CHECK(standing_impact != nullptr && standing_impact->kind == sb::NoiseKind::Impact);
    CHECK(standing_impact->pos.x < 0.5f && standing_impact->pos.y > 1.3f);

    sb::GameState crouched_throw;
    CHECK(sb::game_start(crouched_throw, low_map, 7u, config, error));
    crouched_throw.player.yaw_degrees = 270.0f;
    crouched_throw.throwables = 1;
    sb::PlayerInput crouch_only;
    crouch_only.crouch = true;
    for (int i = 0; i < 12; ++i) sb::game_tick(crouched_throw, crouch_only, config);
    sb::game_tick(crouched_throw, throw_now, config);
    for (int i = 0; i < 120 && !crouched_throw.projectiles.empty(); ++i) {
        sb::game_tick(crouched_throw, crouch_only, config);
    }
    const sb::NoiseEvent* crouched_impact =
        sb::noise_log_at(crouched_throw.noise_log, crouched_throw.noise_log.written - 1u);
    // The crouched release flies lower and meets the blocker's east face.
    CHECK(crouched_impact != nullptr && crouched_impact->kind == sb::NoiseKind::Impact);
    CHECK(crouched_impact->pos.x > 1.0f && crouched_impact->pos.x < 1.5f);

    std::string json;
    CHECK(sb::game_save_to_json(game, json, error));
    sb::GameState restored;
    CHECK(sb::game_load_from_json(json, map, config, restored, error));
    CHECK(restored.batteries == 0 && restored.throwables == 0 && restored.projectiles.empty());
    CHECK(!restored.player.crouched);
    CHECK(sb::game_has_flashlight(restored) && !restored.player.flashlight);
    CHECK(near(restored.player.battery, game.player.battery));

    // More carried items than were ever collected is rejected.
    const std::size_t at = json.find("\"throwables\": 0");
    CHECK(at != std::string::npos);
    if (at != std::string::npos) json.replace(at, std::string("\"throwables\": 0").size(), "\"throwables\": 3");
    CHECK(!sb::game_load_from_json(json, map, config, restored, error));
}

// A long, open hall so a level release lands on the floor before any wall.
const char* kThrowHallMap = R"({
  "version": 1,
  "name": "throw_hall",
  "title": "Throw Hall",
  "ambient": [0.1, 0.1, 0.1],
  "spawn": {"pos": [11, 0, 3], "yaw_degrees": 270},
  "fog": {"color": [0.02, 0.02, 0.02], "start": 1, "end": 40},
  "chunks": [],
  "colliders": [
    {"id": "north", "min": [-1, 0, -0.5], "max": [13, 2.5, 0], "kind": "wall"},
    {"id": "south", "min": [-1, 0, 5.5], "max": [13, 2.5, 6], "kind": "wall"},
    {"id": "west", "min": [-0.5, 0, -0.5], "max": [0, 2.5, 6], "kind": "wall"},
    {"id": "east", "min": [12, 0, -0.5], "max": [12.5, 2.5, 6], "kind": "wall"}
  ],
  "doors": [],
  "lights": [],
  "views": [{"name": "v", "pos": [0, 0, 0], "yaw": 0, "pitch": 0, "flashlight": false, "ui": "none"}]
})";

void test_thrown_object_flight() {
    sb::RuntimeMap map;
    std::string error;
    CHECK(sb::parse_runtime_map(kThrowHallMap, map, error));
    sb::GameConfig config;
    sb::GameState game;
    CHECK(sb::game_start(game, map, 11u, config, error));
    CHECK(near3(game.player.pos, 11.0f, 0.0f, 3.0f));

    const sb::PlayerInput idle;
    const auto throw_bottle = [&](float pitch) {
        game.player.pitch_degrees = pitch;
        sb::PlayerInput input;
        input.throw_item = true;
        sb::game_tick(game, input, config);
    };
    const auto fly_until_landing = [&]() {
        int ticks = 0;
        while (game.noise_log.written == 0u && ticks < 200) {
            sb::game_tick(game, idle, config);
            ++ticks;
        }
        return ticks;
    };

    // A level release from 1.60 m at 11 m/s lands on the floor about 6 m ahead,
    // roughly a third of a second later. Physics: t = sqrt(2h/g), d = v * t.
    game.throwables = 1;
    throw_bottle(0.0f);
    CHECK(game.noise_log.written == 0u && game.projectiles.size() == 1);
    const int level_ticks = fly_until_landing();
    CHECK(level_ticks >= 25 && level_ticks <= 45);
    CHECK(game.projectiles.empty() && game.noise_log.written == 1u);
    const sb::NoiseEvent* level_impact = sb::noise_log_at(game.noise_log, 0u);
    CHECK(level_impact != nullptr && level_impact->kind == sb::NoiseKind::Impact);
    CHECK(level_impact->pos.y <= 0.08f);
    CHECK(level_impact->pos.x < 5.5f && level_impact->pos.x > 3.5f);  // 11 - ~6 m
    CHECK(std::fabs(level_impact->pos.z - 3.0f) < 0.3f);
    CHECK(level_impact->radius == config.items.throw_noise_radius);
    // Copy now: the pointer aliases the ring buffer, which the next section reuses.
    const float level_impact_x = level_impact->pos.x;

    // A steeper release stays airborne longer and clears the far wall's height,
    // landing on the floor beyond the hall's long axis.
    sb::noise_log_clear(game.noise_log);
    game.noise_cursor = 0;
    game.throwables = 1;
    throw_bottle(45.0f);
    const int raised_ticks = fly_until_landing();
    CHECK(raised_ticks > level_ticks + 10);
    const sb::NoiseEvent* raised_impact = sb::noise_log_at(game.noise_log, game.noise_log.written - 1u);
    // The raised arc stays airborne longer and carries beyond the level landing.
    CHECK(raised_impact != nullptr && raised_impact->pos.x < level_impact_x - 1.0f);

    // Several bottles can be airborne at once; each lands with its own impact.
    sb::noise_log_clear(game.noise_log);
    game.noise_cursor = 0;
    game.throwables = config.items.max_throwables;
    const uint32_t before = game.noise_log.written;
    for (int i = 0; i < config.items.max_throwables; ++i) throw_bottle(0.0f);
    CHECK(game.throwables == 0 && game.projectiles.size() == 3u);
    for (int i = 0; i < 200 && !game.projectiles.empty(); ++i) sb::game_tick(game, idle, config);
    CHECK(game.projectiles.empty() && game.noise_log.written == before + 3u);
    int impacts = 0;
    for (uint32_t seq = 0u; seq < game.noise_log.written; ++seq) {
        const sb::NoiseEvent* event = sb::noise_log_at(game.noise_log, seq);
        if (event != nullptr && event->kind == sb::NoiseKind::Impact) ++impacts;
    }
    CHECK(impacts == 3);

    // A map reload drops any bottle still in the air.
    game.throwables = 1;
    throw_bottle(0.0f);
    CHECK(game.projectiles.size() == 1u);
    CHECK(sb::game_reload(game, map, config, error));
    CHECK(game.projectiles.empty() && game.throwables == 0);

    // Mid-flight save/load round trip: the resumed bottle lands exactly where
    // the uninterrupted flight lands, on the same tick.
    sb::GameState flying;
    CHECK(sb::game_start(flying, map, 13u, config, error));
    flying.player.yaw_degrees = 270.0f;
    flying.player.pitch_degrees = 0.0f;
    flying.throwables = 1;
    sb::MapPickup bottle_pickup;
    bottle_pickup.id = "bottle";
    bottle_pickup.label = "BOTTLE";
    bottle_pickup.kind = "throwable";
    bottle_pickup.pos[0] = 10.0f;
    bottle_pickup.pos[1] = 0.0f;
    bottle_pickup.pos[2] = 3.0f;
    for (int axis = 0; axis < 3; ++axis) {
        bottle_pickup.bounds_min[axis] = -0.2f;
        bottle_pickup.bounds_max[axis] = 0.2f;
    }
    sb::RuntimeMap bottle_map = map;
    bottle_map.pickups.push_back(bottle_pickup);
    sb::GameState flying_saved;
    CHECK(sb::game_start(flying_saved, bottle_map, 13u, config, error));
    flying_saved.player.yaw_degrees = 270.0f;
    // Mark the authored bottle as collected, then carry and throw it.
    CHECK(bottle_map.pickups.size() == 1u);
    flying_saved.pickup_taken[0] = 1u;
    flying_saved.throwables = 1;
    for (int i = 0; i < 2; ++i) {
        sb::PlayerInput input;
        if (i == 0) input.throw_item = true;
        sb::game_tick(flying, input, config);
        sb::game_tick(flying_saved, input, config);
    }
    CHECK(flying.projectiles.size() == 1u && flying_saved.projectiles.size() == 1u);
    std::string flight_json;
    CHECK(sb::game_save_to_json(flying_saved, flight_json, error));
    sb::GameState resumed;
    CHECK(sb::game_load_from_json(flight_json, bottle_map, config, resumed, error));
    CHECK(resumed.projectiles.size() == 1u);
    CHECK(near3(resumed.projectiles[0].pos, flying_saved.projectiles[0].pos.x,
                flying_saved.projectiles[0].pos.y, flying_saved.projectiles[0].pos.z));
    CHECK(near3(resumed.projectiles[0].velocity, flying_saved.projectiles[0].velocity.x,
                flying_saved.projectiles[0].velocity.y, flying_saved.projectiles[0].velocity.z));
    const uint32_t flying_impacts = flying.noise_log.written;
    const uint32_t resumed_impacts = resumed.noise_log.written;
    CHECK(flying_impacts == 0u && resumed_impacts == 0u);
    while (flying.noise_log.written == flying_impacts) sb::game_tick(flying, idle, config);
    while (resumed.noise_log.written == resumed_impacts) sb::game_tick(resumed, idle, config);
    CHECK(flying.noise_log.written == flying_impacts + 1u);
    CHECK(resumed.noise_log.written == resumed_impacts + 1u);
    const sb::NoiseEvent* flying_impact =
        sb::noise_log_at(flying.noise_log, flying.noise_log.written - 1u);
    const sb::NoiseEvent* resumed_impact =
        sb::noise_log_at(resumed.noise_log, resumed.noise_log.written - 1u);
    CHECK(flying_impact != nullptr && resumed_impact != nullptr);
    CHECK(near3(resumed_impact->pos, flying_impact->pos.x, flying_impact->pos.y, flying_impact->pos.z));
    CHECK(flying.tick_count == resumed.tick_count);

    // A tampered save with more bottles in flight than were ever collected is
    // rejected, as is an out-of-bounds projectile.
    std::string duplicated = flight_json;
    const std::size_t array_at = duplicated.find("\"projectiles\": [{");
    CHECK(array_at != std::string::npos);
    if (array_at != std::string::npos) {
        const std::size_t object_start = duplicated.find('{', array_at);
        const std::size_t object_end = duplicated.find('}', object_start);
        const std::size_t array_close = duplicated.find(']', object_end);
        CHECK(object_start != std::string::npos && object_end != std::string::npos &&
              array_close != std::string::npos);
        if (array_close != std::string::npos) {
            duplicated.insert(array_close, "," + duplicated.substr(object_start, object_end - object_start + 1));
            CHECK(!sb::game_load_from_json(duplicated, bottle_map, config, resumed, error));
        }
    }
    std::string wild = flight_json;
    const std::size_t pos_key = wild.find("\"projectiles\": [{\"pos\":[");
    CHECK(pos_key != std::string::npos);
    if (pos_key != std::string::npos) {
        const std::size_t open = wild.find('[', pos_key);
        const std::size_t close = wild.find(']', open);
        CHECK(open != std::string::npos && close != std::string::npos);
        if (close != std::string::npos) {
            wild.replace(open, close - open + 1, "[500,0,3]");
            CHECK(!sb::game_load_from_json(wild, bottle_map, config, resumed, error));
        }
    }
}

void test_flags_switches_triggers_and_nook_checks() {
    sb::RuntimeMap map;
    std::string error;
    CHECK(play_map(map, error));
    sb::MapPickup item;
    item.id = "lever";
    item.label = "LEVER";
    item.kind = "switch";
    item.sets_flag = "powered";
    item.pos[0] = 2.0f;
    item.pos[1] = 1.5f;
    item.pos[2] = 1.0f;
    for (int axis = 0; axis < 3; ++axis) {
        item.bounds_min[axis] = -0.2f;
        item.bounds_max[axis] = 0.2f;
    }
    map.pickups.push_back(item);
    sb::MapPickup note = item;
    note.id = "note";
    note.kind = "note";
    note.sets_flag.clear();
    note.text = "body";
    note.sets_flag = "read";
    note.pos[0] = 1.0f;
    note.pos[2] = 2.0f;
    map.pickups.push_back(note);
    map.doors[0].required_flag = "powered";
    sb::MapTrigger trigger;
    trigger.id = "t";
    trigger.requires_flag = "powered";
    trigger.sets_flag = "entered";
    trigger.message_key = "msg";
    trigger.checkpoint = true;
    for (int axis = 0; axis < 3; ++axis) {
        trigger.min[axis] = -1.0f;
        trigger.max[axis] = 5.0f;
    }
    map.triggers.push_back(trigger);
    map.objectives.push_back({"first", "powered"});
    map.objectives.push_back({"second", "never"});

    const sb::GameConfig config;
    sb::GameState game;
    CHECK(sb::game_start(game, map, 2u, config, error));
    CHECK(game.world.doors[0].locked);
    CHECK(game.checkpoint.has_value());
    const std::string spawn_checkpoint = game.checkpoint->snapshot_json;
    CHECK(std::string(sb::game_objective_key(game)) == "first");
    const sb::PlayerInput idle;
    sb::game_tick(game, idle, config);
    CHECK(game.trigger_fired[0] == 0u);  // its flag is not set yet

    sb::PlayerInput use;
    use.interact = true;
    sb::game_tick(game, use, config);  // the switch straight ahead
    CHECK(sb::game_has_flag(game, "powered") && sb::game_has_flag(game, "entered"));
    CHECK(!game.world.doors[0].locked && game.inventory.empty());
    CHECK(game.message == sb::GameMessage::Trigger && game.message_trigger == 0);
    CHECK(game.checkpoint.has_value());
    CHECK(game.checkpoint->snapshot_json != spawn_checkpoint);
    CHECK(game.checkpoint->floor.trigger_fired.size() == 1u && game.checkpoint->floor.trigger_fired[0] == 1u);
    CHECK(std::string(sb::game_objective_key(game)) == "second");
    CHECK(sb::game_interaction_target(game, config).kind != sb::InteractionKind::Use);

    game.player.yaw_degrees = 270.0f;
    sb::game_tick(game, use, config);
    CHECK(game.reading_note == 1 && sb::game_has_flag(game, "read"));  // reading a note sets its flag
    sb::game_tick(game, use, config);
    CHECK(game.reading_note == -1);

    std::string json;
    CHECK(sb::game_save_to_json(game, json, error));
    sb::GameState restored;
    CHECK(sb::game_load_from_json(json, map, config, restored, error));
    CHECK(sb::game_has_flag(restored, "entered") && !restored.world.doors[0].locked);


    // A searching enemy may check a nook near the last contact; an empty one is left alone.
    sb::World world;
    CHECK(sb::world_init(map, world, error));
    sb::Rng rng;
    sb::rng_seed(rng, 4u);
    sb::EnemyConfig enemy_config;
    const auto caught_in_nook = [&](float chance, int hidden_spot) {
        enemy_config.hide_check_chance = chance;
        sb::EnemyState enemy;
        enemy.active = true;
        enemy.mode = sb::EnemyMode::Search;
        enemy.pos = sb::Vec3{0.6f, 0.0f, 1.0f};
        enemy.search_timer = 30.0f;
        enemy.last_known = sb::Vec3{3.0f, 0.0f, 1.0f};
        enemy.hides.push_back(sb::Vec3{3.0f, 0.0f, 1.0f});
        sb::PlayerVisibility visibility;
        visibility.hidden = true;
        visibility.hidden_spot = hidden_spot;
        for (int tick = 0; tick < 600; ++tick) {
            sb::EnemyTickResult result;
            sb::enemy_tick(enemy, world, sb::Vec3{3.4f, 0.0f, 1.6f}, rng, enemy_config, result, visibility);
            if (result.caught_player) return true;
        }
        return false;
    };
    CHECK(caught_in_nook(1.0f, 0));
    CHECK(!caught_in_nook(0.0f, 0));
    CHECK(!caught_in_nook(1.0f, 1));
}


void test_phone_story_queue_and_enemy_wake() {
    sb::RuntimeMap map;
    std::string error;
    CHECK(play_map(map, error));
    sb::GameConfig config;
    const sb::CameraBasis basis = sb::camera_basis(map.spawn_yaw_degrees, 0.0f);
    sb::MapPhone phone;
    phone.id = "night_desk";
    phone.pos[0] = map.spawn_pos[0] + basis.forward.x;
    phone.pos[1] = 1.30f;
    phone.pos[2] = map.spawn_pos[2] + basis.forward.z;
    phone.answer_flag = "phone_answered";
    map.phones.push_back(phone);
    map.strings["caller_line"] = "Night desk. Where are you calling from?";
    map.strings["foreman_line_1"] = "Halloran? Who were you talking to? Those lines were pulled years ago.";
    map.strings["foreman_line_2"] = "Every room on your plan gets walked before we pour. What isn't on it gets filled.";
    map.strings["foreman_line_3"] = "Pumps start at five. Your mum cranked that bulkhead by hand. You can manage a survey.";
    map.strings["plan_note"] = "CITY PLAN: ENTRANCE STAIR - CAPPED. ONE PENCIL LINE REMAINS.";
    sb::MapPlanNote note; note.flag = "phone_answered"; note.text_key = "plan_note";
    map.plan_notes.push_back(note);
    sb::MapTrigger call;
    call.id = "night_desk_call";
    call.min[0] = -1.0f; call.min[1] = 0.0f; call.min[2] = -1.0f;
    call.max[0] = 5.0f; call.max[1] = 2.5f; call.max[2] = 5.0f;
    call.requires_flag = "phone_answered"; call.sets_flag = "foreman_finished";
    call.lines = {"caller_line", "foreman_line_1", "foreman_line_2", "foreman_line_3"};
    call.line_seconds = 0.5f; call.sound = "knock"; call.noise_radius = 7.0f;
    map.triggers.push_back(call);
    sb::MapEnemy enemy;
    enemy.id = "survey_stalker"; enemy.archetype = "stalker";
    enemy.spawn_pos[0] = 3.45f; enemy.spawn_pos[1] = 0.0f; enemy.spawn_pos[2] = 4.0f;
    enemy.wake_flag = "foreman_finished";
    sb::MapEnemyPoint a; a.pos[0] = 3.4f; a.pos[1] = 4.0f; a.wait = 0.2f;
    sb::MapEnemyPoint b; b.pos[0] = 3.5f; b.pos[1] = 1.0f; b.wait = 0.2f;
    enemy.patrol = {a,b};
    map.has_enemy = true; map.enemy = enemy; map.enemies.push_back(enemy);
    sb::GameState game;
    CHECK(sb::game_start(game, map, 991u, config, error));
    CHECK(!game.enemy.active);
    sb::PlayerInput idle;
    sb::game_tick(game, idle, config);
    bool rang = false;
    for (uint32_t s=sb::sound_oldest_sequence(game.sounds); s<game.sounds.written; ++s) {
        const sb::SoundEvent* e=sb::sound_event_at(game.sounds,s);
        if (e && e->cue==sb::SoundCue::PhoneRing) rang=true;
    }
    CHECK(rang);
    CHECK(std::string(sb::sound_caption_key(sb::SoundCue::PhoneRing))=="caption_phone_ring");
    CHECK(sb::game_interaction_target(game,config).kind==sb::InteractionKind::Answer);
    sb::PlayerInput answer; answer.interact=true; sb::game_tick(game,answer,config);
    CHECK(sb::game_has_flag(game,"phone_answered"));
    CHECK(game.story_queue.size()==4u);
    CHECK(game.story_queue.front().cue_on_finish==sb::SoundCue::LineBusy);
    CHECK(!sb::game_has_flag(game,"foreman_finished"));
    CHECK(game.map.plan_notes.size()==1u);
    bool knocked=false;
    for(uint32_t s=sb::sound_oldest_sequence(game.sounds);s<game.sounds.written;++s){
        const sb::SoundEvent* e=sb::sound_event_at(game.sounds,s);
        if(e&&e->cue==sb::SoundCue::Knock)knocked=true;
    }
    CHECK(knocked);
    CHECK(std::string(sb::sound_caption_key(sb::SoundCue::Knock))=="caption_knock");
    sb::game_tick(game,idle,config);
    CHECK(game.message==sb::GameMessage::StoryLine && game.message_ticks==30);
    CHECK(game.story_queue.front().cue_on_start==sb::SoundCue::Count);
    CHECK(game.story_queue[1].cue_on_start==sb::SoundCue::RadioClick);
    std::string json;
    CHECK(sb::game_save_to_json(game,json,error));
    CHECK(json.find("\"story_queue\"")!=std::string::npos);
    CHECK(json.find("\"story_message_ticks\": 30")!=std::string::npos);
    sb::GameState restored;
    const bool loaded = sb::game_load_from_json(json,map,config,restored,error);
    if (!loaded) std::fprintf(stderr, "phone/story save-load failed: %s\\n", error.c_str());
    CHECK(loaded);
    CHECK(restored.story_queue.size()==4u);
    CHECK(restored.message==sb::GameMessage::StoryLine && restored.message_ticks==30);
    if (!restored.story_queue.empty()) CHECK(restored.story_queue.front().text_key=="caller_line");
    CHECK(!restored.enemy.active);
    for(int tick=0;tick<180&&!sb::game_has_flag(restored,"foreman_finished");++tick){
        sb::game_tick(restored,idle,config);
    }
    CHECK(restored.story_queue.empty());
    CHECK(sb::game_has_flag(restored,"foreman_finished"));
    CHECK(restored.enemy.active);
    CHECK(std::string(sb::sound_caption_key(sb::SoundCue::RadioClick))=="caption_radio_click");
    CHECK(std::string(sb::sound_caption_key(sb::SoundCue::LineBusy))=="caption_line_busy");
}

void test_inventory_menu_and_settings_pages() {
    sb::Settings settings = sb::settings_defaults();
    sb::MenuState menu;
    sb::menu_open_inventory(menu, {{"KEY", "d", 1, sb::InventoryAction::None},
                                   {"CELL", "d", 2, sb::InventoryAction::UseBattery}});
    sb::MenuInput confirm;
    confirm.confirm = true;
    CHECK(sb::menu_handle(menu, confirm, settings).action == sb::InventoryAction::None);
    CHECK(menu.page == sb::MenuPage::Inventory);
    sb::MenuInput down;
    down.down = true;
    sb::menu_handle(menu, down, settings);
    const sb::MenuResult used = sb::menu_handle(menu, confirm, settings);
    CHECK(used.action == sb::InventoryAction::UseBattery && used.resumed);
    CHECK(menu.page == sb::MenuPage::Closed);

    sb::menu_select_setting(menu, sb::SettingsRow::RenderHeight);
    sb::MenuInput right;
    right.right = true;
    CHECK(sb::menu_handle(menu, right, settings).changed && near(settings.render_height, 270.0f));
    settings.gamma = 1.3f;
    settings.master_volume = 0.2f;
    sb::menu_select_setting(menu, sb::SettingsRow::Reset);
    CHECK(menu.category == sb::SettingsCategory::Video);
    CHECK(sb::menu_handle(menu, confirm, settings).changed);
    CHECK(near(settings.gamma, 1.0f) && near(settings.render_height, 216.0f));
    CHECK(near(settings.master_volume, 0.2f));  // other categories are untouched

    // Version 2 files predate the new video and audio fields.
    std::string text;
    std::string error;
    CHECK(sb::settings_to_json(sb::settings_defaults(), text, error));
    const std::size_t added = text.find(",\n  \"effects_volume\"");
    CHECK(added != std::string::npos);
    std::string old = text.substr(0, added) + "\n}\n";
    old.replace(old.find("\"version\": 5"), std::string("\"version\": 5").size(), "\"version\": 2");
    sb::Settings parsed;
    CHECK(sb::settings_from_json(old, parsed, error));
    CHECK(near(parsed.gamma, 1.0f) && !parsed.show_fps);
}

void test_navigation_safety_limits() {
    sb::NavGrid nav;
    std::vector<sb::NavObstacle> oversized = {{0.0f, 0.0f, 1500.0f, 1500.0f}};
    sb::nav_build(nav, oversized, sb::kNavAgentHalfExtent);
    CHECK(nav.walkable.empty());
    CHECK(nav.width == 0 && nav.height == 0);

    std::vector<sb::NavObstacle> small = {{0.0f, 0.0f, 4.0f, 4.0f}};
    sb::nav_build(nav, small, sb::kNavAgentHalfExtent);
    CHECK(!nav.walkable.empty());
    int cx = 0;
    int cz = 0;
    CHECK(!nav.cell_of(sb::Vec3{1e30f, 0.0f, -1e30f}, cx, cz));
    CHECK(cx == nav.width && cz == -1);
    std::vector<sb::Vec3> path;
    CHECK(!sb::nav_find_path(nav, sb::Vec3{NAN, 0.0f, 1.0f}, sb::Vec3{2.0f, 0.0f, 2.0f}, path));

    const std::vector<sb::NavObstacle> obstacles = {
        {-1.0f, -0.5f, 0.5f, 0.5f}, {1.0f, 1.0f, 2.0f, 2.5f},
        {-2.25f, 1.0f, -1.75f, 2.0f}, {0.0f, -2.0f, 1.5f, -1.5f}};
    sb::nav_build(nav, obstacles, 0.22f);
    for (int z = 0; z < nav.height; ++z) {
        for (int x = 0; x < nav.width; ++x) {
            const sb::Vec3 center = nav.cell_center(x, z);
            bool expected_walkable = true;
            for (const sb::NavObstacle& box : obstacles) {
                const bool blocked = center.x + 0.22f > box.min_x && center.x - 0.22f < box.max_x &&
                                     center.z + 0.22f > box.min_z && center.z - 0.22f < box.max_z;
                if (blocked) expected_walkable = false;
            }
            CHECK(nav.walkable[static_cast<std::size_t>(z * nav.width + x)] ==
                  static_cast<uint8_t>(expected_walkable ? 1u : 0u));
        }
    }
}

void test_world_raycast_and_movement() {
    sb::RuntimeMap map;
    std::string error;
    CHECK(play_map(map, error));

    sb::World world;
    CHECK(sb::world_init(map, world, error));
    CHECK(world.static_boxes.size() == 6);
    CHECK(world.doors.size() == 1);
    CHECK(near(sb::world_min_collider_thickness(world), 0.1f));
    std::vector<sb::Vec3> nav_path;
    CHECK(sb::world_find_path(world, sb::Vec3{2.0f, 0.0f, 2.0f}, sb::Vec3{6.0f, 0.0f, 2.0f}, nav_path));
    CHECK(!nav_path.empty());
    CHECK(!sb::world_line_clear(world, sb::Vec3{2.2f, 1.0f, 2.0f}, sb::Vec3{6.0f, 1.0f, 2.0f}));
    CHECK(sb::world_sound_transmission(world, sb::Vec3{2.2f, 1.0f, 2.0f},
                                       sb::Vec3{6.0f, 1.0f, 2.0f}) < 1.0f);

    // Sliding collision: X moves, Z is stopped by the north wall with skin.
    sb::Vec3 pos{2.0f, 0.0f, 0.4f};
    sb::world_move_player(world, pos, 0.3f, 0.001f, sb::Vec3{0.5f, 0.0f, -0.5f});
    CHECK(near(pos.x, 2.5f));
    CHECK(near(pos.z, 0.301f));
    CHECK(!sb::world_player_overlaps(world, pos, 0.3f));

    // Ray hits the closed door, and the wall blocks the ray when off the opening.
    sb::RayHit hit;
    sb::world_raycast(world, sb::Vec3{2.2f, 1.6f, 2.0f}, sb::Vec3{1, 0, 0}, 2.0f, hit);
    CHECK(hit.hit && hit.door_index == 0);
    CHECK(near(hit.distance, 1.75f) && near3(hit.normal, -1, 0, 0));
    CHECK(hit.collider_id == 6);
    sb::world_raycast(world, sb::Vec3{2.2f, 1.6f, 1.0f}, sb::Vec3{1, 0, 0}, 2.0f, hit);
    CHECK(hit.hit && hit.door_index == -1);
    CHECK(near(hit.distance, 1.8f) && near3(hit.normal, -1, 0, 0));
    sb::world_raycast(world, sb::Vec3{2.2f, 1.6f, 2.0f}, sb::Vec3{-1, 0, 0}, 1.0f, hit);
    CHECK(!hit.hit);  // wall is beyond the 1 m reach? west wall at x=0, distance 2.2 > 1

    // Player cannot hide inside a collider.
    CHECK(sb::world_player_overlaps(world, sb::Vec3{0.0f, 0.0f, 2.0f}, 0.3f));
    CHECK(!sb::world_player_overlaps(world, sb::Vec3{2.0f, 0.0f, 2.0f}, 0.3f));

    sb::RuntimeMap draft_map = map;
    sb::MapDraftWall draft;
    draft.id = "temporary_wall";
    draft.kind = "pencil";
    draft.drawn = true;
    draft.box_min[0] = 2.0f; draft.box_min[1] = 0.0f; draft.box_min[2] = 1.5f;
    draft.box_max[0] = 2.5f; draft.box_max[1] = 2.5f; draft.box_max[2] = 2.5f;
    draft_map.draft_walls.push_back(draft);
    sb::World draft_world;
    CHECK(sb::world_init(draft_map, draft_world, error));
    CHECK(draft_world.drafts.size() == 1u);
    CHECK(sb::world_draft_solid(draft_world.drafts[0]));
    CHECK(sb::world_player_overlaps(draft_world, sb::Vec3{2.2f, 0.0f, 2.0f}, 0.3f));
    sb::Vec3 blocked_move{1.0f, 0.0f, 2.0f};
    sb::world_move_player(draft_world, blocked_move, 0.3f, 0.001f, sb::Vec3{2.0f, 0.0f, 0.0f});
    CHECK(blocked_move.x < 1.71f && blocked_move.x > 1.68f);
    CHECK(!sb::world_line_clear(draft_world, sb::Vec3{1.0f, 1.0f, 2.0f},
                                sb::Vec3{3.5f, 1.0f, 2.0f}));
    CHECK(sb::world_sound_transmission(draft_world, sb::Vec3{1.0f, 1.0f, 2.0f},
                                       sb::Vec3{3.5f, 1.0f, 2.0f}) < 1.0f);
    sb::RayHit draft_hit;
    sb::world_raycast(draft_world, sb::Vec3{1.0f, 1.6f, 2.0f}, sb::Vec3{1, 0, 0}, 3.0f, draft_hit);
    CHECK(draft_hit.hit && draft_hit.draft_index == 0);
    std::vector<sb::Vec3> rerouted_path;
    CHECK(sb::world_find_path(draft_world, sb::Vec3{1.0f, 0.0f, 2.0f},
                              sb::Vec3{3.5f, 0.0f, 2.0f}, rerouted_path));
    bool path_touches_wall = false;
    for (const sb::Vec3& point : rerouted_path) {
        if (point.x > 2.0f + 1e-4f && point.x < 2.5f - 1e-4f &&
            point.z > 1.5f + 1e-4f && point.z < 2.5f - 1e-4f) path_touches_wall = true;
    }
    CHECK(!path_touches_wall);
    draft_world.drafts[0].drawn = false;
    draft_world.drafts[0].progress = 0.0f;
    sb::world_rebuild_nav(draft_world);
    CHECK(!sb::world_draft_solid(draft_world.drafts[0]));
    CHECK(!sb::world_player_overlaps(draft_world, sb::Vec3{2.2f, 0.0f, 2.0f}, 0.3f));

    // Locked doors are nav obstacles until the world unlocks them.
    sb::RuntimeMap locked_map = map;
    sb::MapDoor barrier;
    barrier.id = "locked_partition";
    barrier.required_item = "maintenance_key";
    barrier.closed_pos[0] = 2.0f; barrier.closed_pos[1] = 0.0f; barrier.closed_pos[2] = 2.0f;
    barrier.open_pos[0] = 2.0f; barrier.open_pos[1] = 0.0f; barrier.open_pos[2] = 2.0f;
    barrier.box_min[0] = -0.05f; barrier.box_min[1] = 0.0f; barrier.box_min[2] = -2.75f;
    barrier.box_max[0] = 0.05f; barrier.box_max[1] = 2.5f; barrier.box_max[2] = 2.75f;
    locked_map.doors.push_back(barrier);
    sb::World locked_world;
    CHECK(sb::world_init(locked_map, locked_world, error));
    std::vector<sb::Vec3> locked_path;
    CHECK(locked_world.doors.size() == 2u && locked_world.doors[1].locked);
    CHECK(!sb::world_find_path(locked_world, sb::Vec3{1.0f, 0.0f, 2.0f},
                               sb::Vec3{3.5f, 0.0f, 2.0f}, locked_path));
    sb::world_unlock_door(locked_world, 1);
    CHECK(!locked_world.doors[1].locked);
    CHECK(sb::world_find_path(locked_world, sb::Vec3{1.0f, 0.0f, 2.0f},
                              sb::Vec3{3.5f, 0.0f, 2.0f}, locked_path));
}

void test_game_interaction_reload_and_random_walk() {
    sb::RuntimeMap map;
    std::string error;
    CHECK(play_map(map, error));
    sb::GameConfig config;
    sb::GameState game;
    CHECK(sb::game_start(game, map, 7u, config, error));

    // Interaction toggles the door under the crosshair and flashlight is a tick toggle.
    game.player.pos = sb::Vec3{2.2f, 0.0f, 2.0f};
    game.player.prev_pos = game.player.pos;
    game.player.yaw_degrees = 90.0f;
    sb::PlayerInput input;
    input.interact = true;
    input.flashlight = true;
    sb::game_tick(game, input, config);
    CHECK(game.world.doors[0].open_target);
    CHECK(!game.player.flashlight);

    // Run the door open, then put the player in the doorway and try to close it.
    for (int i = 0; i < 80; ++i) {
        sb::PlayerInput idle;
        sb::game_tick(game, idle, config);
    }
    CHECK(near(game.world.doors[0].progress, 1.0f));
    game.player.pos = sb::Vec3{4.0f, 0.0f, 2.0f};
    game.player.prev_pos = game.player.pos;
    game.player.yaw_degrees = 180.0f;  // face the slid-open door pocket (+Z)
    sb::PlayerInput close;
    close.interact = true;
    sb::game_tick(game, close, config);
    CHECK(!game.world.doors[0].open_target);
    bool saw_closing = false;
    for (int i = 0; i < 120; ++i) {
        sb::PlayerInput idle;
        sb::game_tick(game, idle, config);
        if (game.world.doors[0].progress < 0.999f) saw_closing = true;
        CHECK(!sb::world_player_overlaps(game.world, game.player.pos, config.player.half_extent));
    }
    CHECK(saw_closing);
    CHECK(game.world.doors[0].open_target);
    CHECK(near(game.world.doors[0].progress, 1.0f));

    // Reload keeps a free position, resets doors closed and keeps look/flashlight.
    game.player.pos = sb::Vec3{1.5f, 0.0f, 2.0f};
    game.player.prev_pos = game.player.pos;
    game.player.yaw_degrees = 33.0f;
    game.player.pitch_degrees = -4.0f;
    CHECK(sb::game_reload(game, map, config, error));
    CHECK(near3(game.player.pos, 1.5f, 0.0f, 2.0f));
    CHECK(near(game.player.yaw_degrees, 33.0f));
    CHECK(!game.player.flashlight);
    CHECK(game.world.doors[0].progress == 0.0f && !game.world.doors[0].open_target);
    CHECK(game.reload_count == 1);

    // Reload falls back to spawn when the old position is now inside a collider.
    game.player.pos = sb::Vec3{0.0f, 0.0f, 2.0f};
    CHECK(sb::game_reload(game, map, config, error));
    CHECK(near3(game.player.pos, 2.0f, 0.0f, 2.0f));

    // A too-fast player config violates the half-thinnest-collider rule.
    sb::GameConfig fast = config;
    fast.player.fast_speed = 10.0f;
    sb::GameState rejected;
    CHECK(!sb::game_start(rejected, map, 1u, fast, error));
    CHECK(!error.empty());

    // Long seeded random walk never penetrates a collider.
    sb::GameState walk;
    CHECK(sb::game_start(walk, map, 99u, config, error));
    sb::Rng rng;
    sb::rng_seed(rng, 0xBADC0FFEEULL);
    bool penetrated = false;
    bool bad_state = false;
    for (int tick = 0; tick < 5000; ++tick) {
        sb::PlayerInput move;
        move.move_forward = sb::rng_next_float(rng) * 2.0f - 1.0f;
        move.move_right = sb::rng_next_float(rng) * 2.0f - 1.0f;
        move.faster = (sb::rng_next_u32(rng) % 4u) == 0u;
        move.look_dx = (sb::rng_next_float(rng) * 2.0f - 1.0f) * 30.0f;
        move.look_dy = (sb::rng_next_float(rng) * 2.0f - 1.0f) * 10.0f;
        move.flashlight = (sb::rng_next_u32(rng) % 53u) == 0u;
        sb::game_apply_look(walk, move.look_dx, move.look_dy, config);
        sb::game_tick(walk, move, config);
        if (!std::isfinite(walk.player.pos.x) || !std::isfinite(walk.player.pos.y) ||
            !std::isfinite(walk.player.pos.z)) {
            bad_state = true;
        }
        if (sb::world_player_overlaps(walk.world, walk.player.pos, config.player.half_extent)) penetrated = true;
    }
    CHECK(!penetrated);
    CHECK(!bad_state);
    CHECK(walk.tick_count == 5000);
}

void test_inventory_key_puzzle() {
    sb::RuntimeMap map;
    std::string error;
    CHECK(play_map(map, error));
    map.doors[0].required_item = "storage_key";
    sb::MapPickup pickup;
    pickup.id = "storage_key";
    pickup.label = "STORAGE KEY";
    pickup.pos[0] = 3.0f;
    pickup.pos[1] = 1.6f;
    pickup.pos[2] = 2.0f;
    pickup.bounds_min[0] = -0.1f;
    pickup.bounds_min[1] = -0.1f;
    pickup.bounds_min[2] = -0.1f;
    pickup.bounds_max[0] = 0.1f;
    pickup.bounds_max[1] = 0.1f;
    pickup.bounds_max[2] = 0.1f;
    map.pickups.push_back(pickup);

    // Static geometry must occlude a pickup instead of showing an E prompt through a wall.
    sb::RuntimeMap occluded_map = map;
    sb::MapCollider blocker;
    blocker.id = "pickup_occluder";
    blocker.min[0] = 2.5f; blocker.min[1] = 0.0f; blocker.min[2] = 1.5f;
    blocker.max[0] = 2.8f; blocker.max[1] = 2.5f; blocker.max[2] = 2.5f;
    blocker.kind = "wall";
    occluded_map.colliders.push_back(blocker);
    sb::GameConfig config;
    sb::GameState occluded;
    CHECK(sb::game_start(occluded, occluded_map, 17u, config, error));
    occluded.player.pos = sb::Vec3{2.2f, 0.0f, 2.0f};
    occluded.player.prev_pos = occluded.player.pos;
    occluded.player.yaw_degrees = 90.0f;
    CHECK(sb::game_interaction_target(occluded, config).kind == sb::InteractionKind::None);

    sb::GameState locked;
    CHECK(sb::game_start(locked, map, 17u, config, error));
    locked.player.pos = sb::Vec3{2.2f, 0.0f, 2.0f};
    locked.player.prev_pos = locked.player.pos;
    locked.player.yaw_degrees = 90.0f;
    locked.pickup_taken[0] = 1u;  // key is out of the world, but not in inventory
    sb::InteractionTarget target = sb::game_interaction_target(locked, config);
    CHECK(target.kind == sb::InteractionKind::DoorLocked && target.index == 0);
    CHECK(locked.world.doors[0].locked);
    sb::world_set_door_target(locked.world, 0, true);
    CHECK(!locked.world.doors[0].open_target);  // neither AI nor a direct target can bypass the key
    locked.enemy.active = true;
    locked.enemy.mode = sb::EnemyMode::Investigate;
    locked.enemy.pos = sb::Vec3{3.4f, 0.0f, 2.0f};
    locked.enemy.target = sb::Vec3{2.0f, 0.0f, 2.0f};
    locked.enemy.target_active = true;
    locked.enemy.path = {locked.enemy.target};
    locked.enemy.path_index = 0;
    locked.enemy.pause_timer = 0.0f;
    locked.enemy.repath_timer = 5.0f;
    sb::Rng locked_rng;
    sb::rng_seed(locked_rng, 4u);
    sb::EnemyTickResult locked_enemy_result;
    sb::enemy_tick(locked.enemy, locked.world, sb::Vec3{1.0f, 0.0f, 1.0f}, locked_rng,
                   config.enemy, locked_enemy_result);
    CHECK(locked.world.doors[0].locked && !locked.world.doors[0].open_target);
    sb::PlayerInput interact;
    interact.interact = true;
    sb::game_tick(locked, interact, config);
    CHECK(!locked.world.doors[0].open_target);
    CHECK(locked.message == sb::GameMessage::DoorLocked);
    CHECK(std::string(sb::game_message_key(locked.message)) == "hud_locked_message");
    const sb::SoundEvent* locked_click = sb::sound_event_at(locked.sounds, 0);
    CHECK(locked_click != nullptr && locked_click->cue == sb::SoundCue::UiClick);

    sb::GameState game;
    CHECK(sb::game_start(game, map, 17u, config, error));
    game.player.pos = sb::Vec3{2.2f, 0.0f, 2.0f};
    game.player.prev_pos = game.player.pos;
    game.player.yaw_degrees = 90.0f;
    target = sb::game_interaction_target(game, config);
    CHECK(target.kind == sb::InteractionKind::Pickup && target.index == 0);
    sb::game_tick(game, interact, config);
    CHECK(sb::game_has_item(game, "storage_key"));
    CHECK(game.pickup_taken[0] == 1u);
    CHECK(game.message == sb::GameMessage::KeyAcquired);
    const sb::SoundEvent* pickup_click = sb::sound_event_at(game.sounds, 0);
    CHECK(pickup_click != nullptr && pickup_click->cue == sb::SoundCue::UiClick);
    target = sb::game_interaction_target(game, config);
    CHECK(target.kind == sb::InteractionKind::DoorOpen && target.index == 0);
    sb::game_tick(game, interact, config);
    CHECK(game.world.doors[0].open_target);
    CHECK(!game.world.doors[0].locked);
    CHECK(sb::game_has_item(game, "storage_key"));  // key is not consumed
    CHECK(game.message == sb::GameMessage::DoorUnlocked);
    target = sb::game_interaction_target(game, config);
    CHECK(target.kind == sb::InteractionKind::DoorClose);

    CHECK(sb::game_reload(game, map, config, error));
    CHECK(game.inventory.empty());
    CHECK(game.pickup_taken.size() == 1 && game.pickup_taken[0] == 0u);
    CHECK(game.message == sb::GameMessage::None);

    game.player.pos = sb::Vec3{2.2f, 0.0f, 2.0f};
    game.player.prev_pos = game.player.pos;
    game.player.yaw_degrees = 90.0f;
    sb::game_tick(game, interact, config);
    CHECK(sb::game_has_item(game, "storage_key"));
    game.failed = true;
    sb::PlayerInput retry;
    retry.retry = true;
    sb::game_tick(game, retry, config);
    CHECK(!game.failed);
    CHECK(game.inventory.empty());
    CHECK(game.pickup_taken.size() == 1 && game.pickup_taken[0] == 0u);
}

void test_game_scare_director() {
    sb::RuntimeMap map;
    std::string error;
    CHECK(play_map(map, error));

    sb::MapPickup pickup;
    pickup.id = "storage_key";
    pickup.label = "STORAGE KEY";
    map.pickups.push_back(pickup);

    sb::MapScare scare;
    scare.id = "pipe_crash";
    scare.required_item = "storage_key";
    scare.trigger_min[0] = 1.5f; scare.trigger_min[1] = 0.0f; scare.trigger_min[2] = 1.5f;
    scare.trigger_max[0] = 2.5f; scare.trigger_max[1] = 2.0f; scare.trigger_max[2] = 2.5f;
    scare.source_pos[0] = 3.2f; scare.source_pos[1] = 1.25f; scare.source_pos[2] = 2.0f;
    scare.noise_radius = 12.0f;
    scare.volume = 0.85f;
    map.scares.push_back(scare);

    sb::GameConfig config;
    sb::GameState game;
    CHECK(sb::game_start(game, map, 77u, config, error));
    game.player.pos = sb::Vec3{2.0f, 0.0f, 2.0f};
    game.player.prev_pos = game.player.pos;

    sb::PlayerInput idle;
    sb::game_tick(game, idle, config);
    CHECK(game.scare_triggered.size() == 1u && game.scare_triggered[0] == 0u);
    CHECK(game.active_scare == -1 && sb::game_scare_flicker(game) == 0.0f);

    // The trigger is gated by the authored key prerequisite.
    game.pickup_taken[0] = 1u;
    game.inventory.push_back("storage_key");
    sb::game_tick(game, idle, config);
    CHECK(game.scare_triggered[0] == 1u && game.active_scare == 0);
    CHECK(game.scare_elapsed_ticks == 0 && near(sb::game_scare_flicker(game), 0.88f));
    CHECK(game.sounds.written == 1u);
    const sb::SoundEvent* stinger = sb::sound_event_at(game.sounds, 0u);
    CHECK(stinger != nullptr && stinger->cue == sb::SoundCue::ScareStinger && stinger->spatial);
    CHECK(stinger != nullptr && near(stinger->pos[0], scare.source_pos[0]) &&
          near(stinger->pos[2], scare.source_pos[2]));
    const sb::NoiseEvent* noise = sb::noise_log_at(game.noise_log, 0u);
    CHECK(noise != nullptr && noise->kind == sb::NoiseKind::Scare);
    CHECK(noise != nullptr && near(noise->radius, scare.noise_radius));

    // Remaining in the trigger cannot queue duplicate sound/noise events.
    sb::game_tick(game, idle, config);
    CHECK(game.sounds.written == 1u && game.noise_log.written == 1u);

    // A save taken mid-beat preserves both the one-shot flag and pulse phase.
    std::string saved;
    CHECK(sb::game_save_to_json(game, saved, error));
    sb::GameState restored;
    CHECK(sb::game_load_from_json(saved, map, config, restored, error));
    CHECK(restored.scare_triggered.size() == 1u && restored.scare_triggered[0] == 1u);
    CHECK(restored.active_scare == game.active_scare);
    CHECK(restored.scare_elapsed_ticks == game.scare_elapsed_ticks);
    CHECK(near(sb::game_scare_flicker(restored), sb::game_scare_flicker(game)));

    for (int i = 0; i < 100; ++i) sb::game_tick(game, idle, config);
    CHECK(game.active_scare == -1 && sb::game_scare_flicker(game) == 0.0f);
    CHECK(game.sounds.written == 1u && game.noise_log.written == 1u);

    CHECK(sb::game_reload(game, map, config, error));
    CHECK(game.scare_triggered.size() == 1u && game.scare_triggered[0] == 0u);
    CHECK(game.active_scare == -1 && game.scare_elapsed_ticks == 0);
}

void test_game_sequenced_scares() {
    sb::RuntimeMap map;
    std::string error;
    CHECK(play_map(map, error));
    sb::MapPickup pickup;
    pickup.id = "storage_key";
    pickup.label = "STORAGE KEY";
    map.pickups.push_back(pickup);

    sb::MapScare first;
    first.id = "pipe_crash";
    first.required_item = "storage_key";
    first.trigger_min[0] = 1.5f; first.trigger_min[1] = 0.0f; first.trigger_min[2] = 1.5f;
    first.trigger_max[0] = 2.5f; first.trigger_max[1] = 2.0f; first.trigger_max[2] = 2.5f;
    first.source_pos[0] = 3.2f; first.source_pos[1] = 1.25f; first.source_pos[2] = 2.0f;
    first.noise_radius = 12.0f;
    first.volume = 0.85f;
    first.duration_ticks = 24;
    map.scares.push_back(first);

    sb::MapScare second = first;
    second.id = "monitor_pop";
    second.after_scare = "pipe_crash";
    second.sound = "scare_monitor_pop";
    second.duration_ticks = 240;
    second.flicker_strength = 0.5f;
    second.source_pos[0] = 3.8f;
    map.scares.push_back(second);

    sb::GameConfig config;
    sb::GameState game;
    CHECK(sb::game_start(game, map, 991u, config, error));
    game.enemy.active = false;
    game.player.pos = sb::Vec3{2.0f, 0.0f, 2.0f};
    game.player.prev_pos = game.player.pos;
    sb::PlayerInput idle;
    sb::game_tick(game, idle, config);
    CHECK(game.active_scare == -1 && game.scare_triggered[0] == 0u && game.scare_triggered[1] == 0u);

    game.inventory.push_back("storage_key");
    game.pickup_taken[0] = 1u;
    sb::game_tick(game, idle, config);
    CHECK(game.active_scare == 0 && game.scare_triggered[0] == 1u && game.scare_triggered[1] == 0u);
    const sb::SoundEvent* first_sound = sb::sound_event_at(game.sounds, 0u);
    CHECK(first_sound != nullptr && first_sound->cue == sb::SoundCue::ScareStinger);

    // The second trigger is entered while the first pulse is active. It must latch
    // immediately and fire after the active presentation ends, without re-entry.
    sb::game_tick(game, idle, config);
    CHECK(game.active_scare == 0 && game.scare_triggered[1] == 0u && game.scare_pending[1] == 1u);
    std::string pending_save;
    CHECK(sb::game_save_to_json(game, pending_save, error));
    sb::GameState pending_restored;
    CHECK(sb::game_load_from_json(pending_save, map, config, pending_restored, error));
    CHECK(pending_restored.scare_pending[1] == 1u && pending_restored.scare_triggered[1] == 0u);
    for (int tick = 0; tick < 22; ++tick) sb::game_tick(game, idle, config);
    CHECK(game.active_scare == 0 && game.scare_triggered[1] == 0u && game.scare_pending[1] == 1u);
    sb::game_tick(game, idle, config);
    CHECK(game.active_scare == 1 && game.scare_triggered[1] == 1u);
    const sb::SoundEvent* second_sound = sb::sound_event_at(game.sounds, 1u);
    CHECK(second_sound != nullptr && second_sound->cue == sb::SoundCue::ScareMonitorPop);
    CHECK(near(sb::game_scare_flicker(game), 0.44f));

    // Long authored pulses remain saveable beyond the old 96-tick ceiling.
    game.scare_elapsed_ticks = 120;
    const float long_pulse = sb::game_scare_flicker(game);
    CHECK(long_pulse > 0.0f);
    std::string saved;
    CHECK(sb::game_save_to_json(game, saved, error));
    sb::GameState restored;
    CHECK(sb::game_load_from_json(saved, map, config, restored, error));
    CHECK(restored.active_scare == 1 && restored.scare_triggered[0] == 1u && restored.scare_triggered[1] == 1u);
    CHECK(restored.scare_elapsed_ticks == 120);
    CHECK(near(sb::game_scare_flicker(restored), long_pulse));
    std::string expired_pulse = saved;
    const std::string elapsed_field = "\"scare_elapsed_ticks\": 120";
    const std::size_t elapsed_offset = expired_pulse.find(elapsed_field);
    CHECK(elapsed_offset != std::string::npos);
    if (elapsed_offset != std::string::npos) {
        expired_pulse.replace(elapsed_offset, elapsed_field.size(), "\"scare_elapsed_ticks\": 240");
    }
    sb::GameState rejected_elapsed;
    CHECK(!sb::game_load_from_json(expired_pulse, map, config, rejected_elapsed, error));

    sb::RuntimeMap changed_map = map;
    changed_map.scares[1].sound = "scare_metal_rattle";
    sb::GameState rejected;
    CHECK(!sb::game_load_from_json(saved, changed_map, config, rejected, error));
}

void test_game_save_load_round_trip_and_rejection() {
    sb::RuntimeMap map;
    std::string error;
    CHECK(play_map(map, error));
    map.doors[0].required_item = "storage_key";
    map.has_enemy = true;
    map.enemy.id = "primary";
    map.enemy.spawn_pos[0] = 1.5f;
    map.enemy.spawn_pos[1] = 0.0f;
    map.enemy.spawn_pos[2] = 1.5f;
    map.enemy.spawn_yaw_degrees = 25.0f;
    sb::MapEnemyPoint patrol;
    patrol.pos[0] = 3.4f;
    patrol.pos[1] = 3.4f;
    patrol.wait = 0.35f;
    map.enemy.patrol.push_back(patrol);
    map.enemies.push_back(map.enemy);
    sb::MapEnemy secondary;
    secondary.id = "secondary";
    secondary.archetype = "crawler";
    secondary.spawn_pos[0] = 0.8f;
    secondary.spawn_pos[1] = 0.0f;
    secondary.spawn_pos[2] = 3.6f;
    sb::MapEnemyPoint secondary_patrol;
    secondary_patrol.pos[0] = 1.2f;
    secondary_patrol.pos[1] = 3.6f;
    secondary.patrol.push_back(secondary_patrol);
    map.enemies.push_back(secondary);
    sb::MapPickup pickup;
    pickup.id = "storage_key";
    pickup.label = "STORAGE KEY";
    pickup.pos[0] = 3.2f;
    pickup.pos[1] = 1.6f;
    pickup.pos[2] = 2.0f;
    pickup.bounds_min[0] = -0.1f;
    pickup.bounds_min[1] = -0.1f;
    pickup.bounds_min[2] = -0.1f;
    pickup.bounds_max[0] = 0.1f;
    pickup.bounds_max[1] = 0.1f;
    pickup.bounds_max[2] = 0.1f;
    map.pickups.push_back(pickup);

    sb::GameConfig config;
    sb::GameState original;
    CHECK(sb::game_start(original, map, 18446744073709551615ULL, config, error));
    original.tick_count = 321;
    original.reload_count = 4;
    original.fail_count = 2;
    original.rng.state = 0xfedcba9876543210ULL;
    original.player.pos = sb::Vec3{1.5f, 0.0f, 2.0f};
    original.player.prev_pos = original.player.pos;
    original.player.yaw_degrees = 123.5f;
    original.player.pitch_degrees = -21.25f;
    original.player.flashlight = false;
    original.player.bob_phase = 4.25f;
    original.player.prev_bob_phase = 4.25f;
    original.player.bob_weight = 0.45f;
    original.player.prev_bob_weight = 0.45f;
    original.step_distance = 0.31f;
    original.world.doors[0].open_target = true;
    original.world.doors[0].progress = 0.37f;
    original.world.doors[0].prev_progress = 0.37f;
    original.pickup_taken[0] = 1u;
    original.inventory.push_back("storage_key");
    if (!map.scares.empty()) {
        original.scare_triggered[0] = 1u;
        original.active_scare = 0;
        original.scare_elapsed_ticks = 15;
    }

    original.enemy.mode = sb::EnemyMode::Search;
    original.enemy.pos = sb::Vec3{3.4f, 0.0f, 3.7f};
    original.enemy.prev_pos = original.enemy.pos;
    original.enemy.yaw_degrees = 211.0f;
    original.enemy.prev_yaw_degrees = 211.0f;
    original.enemy.patrol_index = 0;
    original.enemy.target = sb::Vec3{2.8f, 0.0f, 3.4f};
    original.enemy.target_active = true;
    original.enemy.path = {sb::Vec3{1.5f, 0.0f, 2.5f}, sb::Vec3{2.0f, 0.0f, 3.2f}};
    original.enemy.path_index = 1;
    original.enemy.repath_timer = 0.22f;
    original.enemy.pause_timer = 0.31f;
    original.enemy.search_timer = 4.2f;
    original.enemy.lose_sight_timer = 0.42f;
    original.enemy.sight_memory_timer = 0.61f;
    original.enemy.noise_memory_timer = 1.2f;
    original.enemy.noise_confidence = 0.83f;
    original.enemy.last_noise_kind = sb::NoiseKind::Pencil;
    original.enemy.last_noise_pos = sb::Vec3{3.7f, 0.0f, 2.1f};
    original.enemy.has_last_noise = true;
    original.enemy.step_distance = 0.52f;
    original.additional_enemies[0].mode = sb::EnemyMode::Investigate;
    original.additional_enemies[0].pos = sb::Vec3{0.8f, 0.0f, 3.6f};
    original.additional_enemies[0].prev_pos = original.additional_enemies[0].pos;
    original.additional_enemies[0].target = sb::Vec3{1.2f, 0.0f, 3.6f};
    original.additional_enemies[0].target_active = true;
    original.additional_enemies[0].quiet_timer = 2.25f;
    original.additional_enemies[0].last_noise_pos = sb::Vec3{1.1f, 0.0f, 2.8f};
    original.additional_enemies[0].has_last_noise = true;
    original.enemy.last_known = sb::Vec3{2.6f, 0.0f, 3.1f};
    original.enemy.search_visited = {sb::Vec3{1.8f, 0.0f, 2.7f}, sb::Vec3{2.9f, 0.0f, 3.1f}};

    sb::NoiseEvent noise;
    noise.kind = sb::NoiseKind::Sprint;
    noise.pos = sb::Vec3{1.6f, 0.0f, 2.1f};
    noise.radius = 11.0f;
    noise.tick = 320;
    sb::noise_log_push(original.noise_log, noise);
    noise.kind = sb::NoiseKind::DoorClunk;
    noise.pos = sb::Vec3{3.9f, 0.0f, 2.0f};
    noise.radius = 16.0f;
    noise.tick = 321;
    sb::noise_log_push(original.noise_log, noise);
    original.noise_cursor = original.noise_log.written;

    std::string json;
    CHECK(sb::game_save_to_json(original, json, error));
    CHECK(error.empty());
    CHECK(json.find("\"version\": 15") != std::string::npos);
    CHECK(json.find("\"additional_enemies\": [") != std::string::npos);
    CHECK(json.find("\"rng_state\": \"18364758544493064720\"") != std::string::npos);

    sb::GameState restored;
    CHECK(sb::game_load_from_json(json, map, config, restored, error));
    CHECK(error.empty());
    CHECK(restored.map.name == original.map.name);
    CHECK(restored.checkpoint.has_value());
    CHECK(restored.checkpoint->floor.map_name == map.name);
    CHECK(restored.checkpoint->snapshot_json == original.checkpoint->snapshot_json);
    CHECK(restored.seed == original.seed && restored.rng.state == original.rng.state);
    CHECK(restored.tick_count == 321 && restored.reload_count == 4 && restored.fail_count == 2);
    CHECK(near3(restored.player.pos, 1.5f, 0.0f, 2.0f));
    CHECK(near(restored.player.yaw_degrees, 123.5f) && near(restored.player.pitch_degrees, -21.25f));
    CHECK(!restored.player.flashlight && near(restored.player.bob_phase, 4.25f));
    CHECK(near(restored.player.bob_weight, 0.45f) && near(restored.step_distance, 0.31f));
    CHECK(restored.world.doors[0].open_target && near(restored.world.doors[0].progress, 0.37f));
    CHECK(restored.pickup_taken.size() == 1 && restored.pickup_taken[0] == 1u);
    CHECK(sb::game_has_item(restored, "storage_key"));
    CHECK(!restored.world.doors[0].locked);
    CHECK(restored.enemy.active && restored.enemy.mode == sb::EnemyMode::Search);
    CHECK(near3(restored.enemy.pos, 3.4f, 0.0f, 3.7f));
    CHECK(near(restored.enemy.yaw_degrees, 211.0f));
    CHECK(restored.enemy.path.size() == 2 && restored.enemy.path_index == 1);
    CHECK(near(restored.enemy.repath_timer, 0.22f) && near(restored.enemy.search_timer, 4.2f));
    CHECK(restored.enemy.last_noise_kind == sb::NoiseKind::Pencil);
    CHECK(restored.enemy.has_last_noise && near3(restored.enemy.last_noise_pos, 3.7f, 0.0f, 2.1f));
    CHECK(restored.enemy.search_visited.size() == 2);
    CHECK(restored.additional_enemies.size() == 1u);
    CHECK(restored.additional_enemies[0].id == "secondary");
    CHECK(restored.additional_enemies[0].mode == sb::EnemyMode::Investigate);
    CHECK(near(restored.additional_enemies[0].quiet_timer, 2.25f));
    CHECK(restored.additional_enemies[0].has_last_noise);
    CHECK(near3(restored.additional_enemies[0].last_noise_pos, 1.1f, 0.0f, 2.8f));
    CHECK(restored.noise_log.written == original.noise_log.written);
    CHECK(restored.noise_cursor == original.noise_cursor);
    const sb::NoiseEvent* restored_noise = sb::noise_log_at(restored.noise_log, 1u);
    CHECK(restored_noise != nullptr && restored_noise->kind == sb::NoiseKind::DoorClunk);
    CHECK(near3(restored.player.prev_pos, restored.player.pos.x, restored.player.pos.y, restored.player.pos.z));
    CHECK(near3(restored.enemy.prev_pos, restored.enemy.pos.x, restored.enemy.pos.y, restored.enemy.pos.z));

    // Continued simulation after loading is deterministic, including enemy AI and PRNG state.
    sb::PlayerInput next_input;
    next_input.move_forward = 1.0f;
    next_input.faster = true;
    sb::game_tick(original, next_input, config);
    sb::game_tick(restored, next_input, config);
    CHECK(near3(restored.player.pos, original.player.pos.x, original.player.pos.y, original.player.pos.z));
    CHECK(near3(restored.enemy.pos, original.enemy.pos.x, original.enemy.pos.y, original.enemy.pos.z));
    CHECK(near3(restored.additional_enemies[0].pos,
                original.additional_enemies[0].pos.x, original.additional_enemies[0].pos.y,
                original.additional_enemies[0].pos.z));
    CHECK(restored.rng.state == original.rng.state);
    CHECK(restored.tick_count == original.tick_count);

    // Atomic file save/load and overwrite.
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "sb_game_save_test";
    std::error_code ignored;
    std::filesystem::remove_all(dir, ignored);
    const std::string path = (dir / "save.json").u8string();
    CHECK(!sb::game_save_file_exists(path));
    const bool saved = sb::game_save_file(path, restored, error);
    if (!saved) std::fprintf(stderr, "save error: %s\n", error.c_str());
    CHECK(saved);
    CHECK(error.empty() && sb::game_save_file_exists(path));
    CHECK(!std::filesystem::exists(dir / "save.json.tmp"));
    sb::GameState from_file;
    CHECK(sb::game_load_file(path, map, config, from_file, error));
    CHECK(from_file.tick_count == restored.tick_count && from_file.rng.state == restored.rng.state);

    // A changed map, unknown version, corrupt document and unsafe position are rejected
    // without modifying the caller's existing state.
    sb::GameState sentinel;
    CHECK(sb::game_start(sentinel, map, 99u, config, error));
    const sb::Vec3 sentinel_pos = sentinel.player.pos;
    std::string bad_version = json;
    const std::size_t version_pos = bad_version.find("\"version\": 15");
    CHECK(version_pos != std::string::npos);
    if (version_pos != std::string::npos) {
        bad_version.replace(version_pos, std::string("\"version\": 15").size(), "\"version\": 16");
    }
    CHECK(!sb::game_load_from_json(bad_version, map, config, sentinel, error));
    CHECK(near3(sentinel.player.pos, sentinel_pos.x, sentinel_pos.y, sentinel_pos.z) && sentinel.seed == 99u);
    CHECK(!sb::game_load_from_json("{broken", map, config, sentinel, error));
    sb::RuntimeMap changed_map = map;
    changed_map.colliders[0].max[0] += 0.1f;
    CHECK(!sb::game_load_from_json(json, changed_map, config, sentinel, error));
    CHECK(sentinel.seed == 99u);
    std::string blocked_player = json;
    const std::string saved_player = "\"pos\": [1.5,0,2]";
    const std::size_t pos = blocked_player.find(saved_player);
    CHECK(pos != std::string::npos);
    if (pos != std::string::npos) blocked_player.replace(pos, saved_player.size(), "\"pos\": [4,0,2]");
    CHECK(!sb::game_load_from_json(blocked_player, map, config, sentinel, error));
    CHECK(sentinel.seed == 99u);

    sb::GameState locked_door_state;
    CHECK(sb::game_start(locked_door_state, map, 77u, config, error));
    std::string locked_door_json;
    CHECK(sb::game_save_to_json(locked_door_state, locked_door_json, error));
    const std::string closed_door = "\"open_target\":false";
    const std::size_t closed_door_pos = locked_door_json.find(closed_door);
    CHECK(closed_door_pos != std::string::npos);
    if (closed_door_pos != std::string::npos) {
        locked_door_json.replace(closed_door_pos, closed_door.size(), "\"open_target\":true");
        CHECK(!sb::game_load_from_json(locked_door_json, map, config, sentinel, error));
    }

    sb::GameState failed = restored;
    failed.failed = true;
    CHECK(!sb::game_save_to_json(failed, json, error));
    failed = restored;
    failed.noclip = true;
    CHECK(!sb::game_save_to_json(failed, json, error));
    std::filesystem::remove_all(dir, ignored);
}

void test_sound_queue_and_spatialization() {
    sb::SoundEventQueue queue;
    CHECK(queue.written == 0);
    CHECK(sb::sound_oldest_sequence(queue) == 0);
    CHECK(sb::sound_event_at(queue, 0) == nullptr);
    for (uint32_t i = 0; i < 70; ++i) {
        sb::SoundEvent event;
        event.volume = static_cast<float>(i);
        sb::sound_push(queue, event);
    }
    CHECK(queue.written == 70);
    CHECK(sb::sound_oldest_sequence(queue) == 6);
    CHECK(sb::sound_event_at(queue, 5) == nullptr);
    const sb::SoundEvent* first = sb::sound_event_at(queue, 6);
    const sb::SoundEvent* last = sb::sound_event_at(queue, 69);
    CHECK(first != nullptr && near(first->volume, 6.0f));
    CHECK(last != nullptr && near(last->volume, 69.0f));
    CHECK(sb::sound_event_at(queue, 70) == nullptr);

    // Retry can replace a queue and reset its sequence; the consumer must rewind.
    uint32_t cursor = queue.written;
    sb::SoundEventQueue restarted_queue;
    CHECK(sb::sound_reconcile_cursor(restarted_queue, cursor) == 0u);
    sb::SoundEvent retry_cue;
    retry_cue.cue = sb::SoundCue::DoorClunk;
    sb::sound_push(restarted_queue, retry_cue);
    cursor = sb::sound_reconcile_cursor(restarted_queue, cursor);
    CHECK(cursor == 0u);
    const sb::SoundEvent* retry_event = sb::sound_event_at(restarted_queue, cursor);
    CHECK(retry_event != nullptr && retry_event->cue == sb::SoundCue::DoorClunk);

    const sb::Vec3 listener{0.0f, 1.6f, 0.0f};
    float ahead[3] = {0.0f, 1.6f, -5.0f};
    float right[3] = {5.0f, 1.6f, 0.0f};
    float left[3] = {-5.0f, 1.6f, 0.0f};
    float behind[3] = {0.0f, 1.6f, 5.0f};
    float far[3] = {0.0f, 1.6f, -15.0f};
    float too_far[3] = {0.0f, 1.6f, -25.0f};
    const sb::SoundSpatial s_ahead = sb::sound_spatialize(listener, 0.0f, ahead);
    const sb::SoundSpatial s_right = sb::sound_spatialize(listener, 0.0f, right);
    const sb::SoundSpatial s_left = sb::sound_spatialize(listener, 0.0f, left);
    const sb::SoundSpatial s_behind = sb::sound_spatialize(listener, 0.0f, behind);
    const sb::SoundSpatial s_far = sb::sound_spatialize(listener, 0.0f, far);
    const sb::SoundSpatial s_too_far = sb::sound_spatialize(listener, 0.0f, too_far);
    CHECK(s_ahead.gain > 0.0f);
    CHECK(near(s_ahead.pan, 0.0f));
    CHECK(s_right.pan > 0.9f);
    CHECK(s_left.pan < -0.9f);
    CHECK(near(s_behind.pan, 0.0f));
    CHECK(near(s_right.gain, s_ahead.gain));
    CHECK(s_far.gain < s_ahead.gain);
    CHECK(s_too_far.gain == 0.0f);
    // Yaw 90 looks toward +X, so +Z is to the listener's right.
    float plus_z[3] = {0.0f, 1.6f, 5.0f};
    const sb::SoundSpatial s_yaw = sb::sound_spatialize(listener, 90.0f, plus_z);
    CHECK(s_yaw.pan > 0.9f);
    const sb::SoundSpatial muffled = sb::sound_spatialize(listener, 0.0f, ahead, 0.45f);
    CHECK(muffled.muffle > 0.5f);
    CHECK(muffled.gain < s_ahead.gain);
    CHECK(sb::sound_caption_key(sb::SoundCue::Footstep) == nullptr);
    CHECK(sb::sound_caption_key(sb::SoundCue::FootstepTile) == nullptr);
    CHECK(sb::sound_caption_key(sb::SoundCue::FootstepMetal) == nullptr);
    CHECK(sb::sound_caption_key(sb::SoundCue::FootstepWood) == nullptr);
    CHECK(sb::sound_caption_key(sb::SoundCue::EnemyStep) == nullptr);
}

void test_menu_model() {
    sb::Settings settings = sb::settings_defaults();
    sb::MenuState menu;
    CHECK(menu.page == sb::MenuPage::Closed);
    sb::MenuInput input;

    // Pause menu exposes Save and Load; Load is skipped when no slot exists.
    sb::menu_open(menu, false, false);
    CHECK(menu.page == sb::MenuPage::Main && sb::menu_main_item_count(menu) == 6);
    input.down = true;
    sb::MenuResult result = sb::menu_handle(menu, input, settings);
    CHECK(result.click && menu.main_index == 1);
    input = sb::MenuInput{};
    input.confirm = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.click && result.save_game && menu.page == sb::MenuPage::Main);
    sb::menu_set_save_available(menu, true);
    input = sb::MenuInput{};
    input.down = true;
    sb::menu_handle(menu, input, settings);
    CHECK(menu.main_index == 2);
    input = sb::MenuInput{};
    input.confirm = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.click && result.load_game && menu.page == sb::MenuPage::Main);

    // Settings still adjust, clamp and return to the main menu.
    menu.main_index = 3;
    input = sb::MenuInput{};
    input.confirm = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.click && menu.page == sb::MenuPage::Settings && menu.settings_index == 0);
    sb::menu_select_setting(menu, sb::SettingsRow::Volume);
    input = sb::MenuInput{};
    input.right = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.changed && near(settings.master_volume, 0.85f));
    for (int i = 0; i < 30; ++i) {
        input = sb::MenuInput{};
        input.left = true;
        result = sb::menu_handle(menu, input, settings);
        CHECK(result.click);
        CHECK(result.changed || i >= 17);
    }
    CHECK(near(settings.master_volume, 0.0f));
    input = sb::MenuInput{};
    input.left = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(!result.changed);

    // Holding a direction repeats the setting adjustment after an initial
    // delay, without requiring fresh key presses, and clamps at the limit.
    sb::menu_select_setting(menu, sb::SettingsRow::Volume);
    settings.master_volume = 0.50f;
    input = sb::MenuInput{};
    input.right = true;
    input.right_held = true;
    input.delta_seconds = 1.0f / 60.0f;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.changed && result.click && near(settings.master_volume, 0.55f));
    int repeat_changes = 0;
    for (int i = 0; i < 20; ++i) {
        input = sb::MenuInput{};
        input.right_held = true;
        input.delta_seconds = 1.0f / 60.0f;
        result = sb::menu_handle(menu, input, settings);
        CHECK(!result.click);
        if (result.changed) ++repeat_changes;
    }
    CHECK(repeat_changes == 0);
    CHECK(near(settings.master_volume, 0.55f));
    for (int i = 0; i < 40; ++i) {
        input = sb::MenuInput{};
        input.right_held = true;
        input.delta_seconds = 1.0f / 60.0f;
        result = sb::menu_handle(menu, input, settings);
        if (result.changed) ++repeat_changes;
    }
    CHECK(repeat_changes >= 2);
    CHECK(settings.master_volume > 0.60f);
    // Releasing stops repeat; a new press applies immediately again.
    input = sb::MenuInput{};
    input.delta_seconds = 1.0f / 60.0f;
    sb::menu_handle(menu, input, settings);
    const float after_hold = settings.master_volume;
    input = sb::MenuInput{};
    input.left = true;
    input.left_held = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.changed && result.click && near(settings.master_volume, after_hold - 0.05f));

    sb::menu_select_setting(menu, sb::SettingsRow::Crt);
    settings.crt_amount = 0.10f;
    input = sb::MenuInput{};
    input.left = true;
    input.left_held = true;
    sb::menu_handle(menu, input, settings);
    CHECK(near(settings.crt_amount, 0.05f));
    for (int i = 0; i < 150; ++i) {
        input = sb::MenuInput{};
        input.left_held = true;
        input.delta_seconds = 1.0f / 60.0f;
        sb::menu_handle(menu, input, settings);
    }
    CHECK(near(settings.crt_amount, 0.0f));
    input = sb::MenuInput{};
    input.left_held = true;
    input.delta_seconds = 1.0f / 60.0f;
    result = sb::menu_handle(menu, input, settings);
    CHECK(!result.changed);
    settings.crt_amount = 0.30f;

    sb::menu_select_setting(menu, sb::SettingsRow::Mute);
    input = sb::MenuInput{};
    input.confirm = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.changed && settings.muted);
    sb::menu_select_setting(menu, sb::SettingsRow::Fov);
    input = sb::MenuInput{};
    input.right = true;
    sb::menu_handle(menu, input, settings);
    CHECK(near(settings.fov_degrees, 75.0f));
    for (int i = 0; i < 20; ++i) {
        input = sb::MenuInput{};
        input.left = true;
        sb::menu_handle(menu, input, settings);
    }
    CHECK(near(settings.fov_degrees, 40.0f));
    sb::menu_select_setting(menu, sb::SettingsRow::Crt);
    input = sb::MenuInput{};
    input.left = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.changed && near(settings.crt_amount, 0.25f));
    for (int i = 0; i < 10; ++i) {
        input = sb::MenuInput{};
        input.left = true;
        sb::menu_handle(menu, input, settings);
    }
    CHECK(near(settings.crt_amount, 0.0f));
    input = sb::MenuInput{};
    input.left = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(!result.changed);
    sb::menu_select_setting(menu, sb::SettingsRow::Sensitivity);
    input = sb::MenuInput{};
    input.left = true;
    sb::menu_handle(menu, input, settings);
    CHECK(near(settings.mouse_sensitivity, 0.11f));
    sb::menu_select_setting(menu, sb::SettingsRow::InvertY);
    input = sb::MenuInput{};
    input.right = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.changed && settings.invert_y);
    sb::menu_select_setting(menu, sb::SettingsRow::Fullscreen);
    input = sb::MenuInput{};
    input.confirm = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.changed && !settings.fullscreen);
    sb::menu_select_setting(menu, sb::SettingsRow::FourThree);
    input = sb::MenuInput{};
    input.confirm = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.changed && settings.four_three_mode);
    sb::menu_select_setting(menu, sb::SettingsRow::VertexSnap);
    input = sb::MenuInput{};
    input.left = true;
    sb::menu_handle(menu, input, settings);
    CHECK(near(settings.vertex_snap_amount, 0.9f));

    sb::menu_select_setting(menu, sb::SettingsRow::Back);
    input = sb::MenuInput{};
    input.confirm = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(menu.page == sb::MenuPage::Main);
    input = sb::MenuInput{};
    input.back = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.resumed && menu.page == sb::MenuPage::Closed);
    CHECK(!result.quit);

    // Settings and Controls navigation remains available in the pause menu.
    sb::menu_open(menu, false, false);
    input = sb::MenuInput{};
    input.down = true;
    sb::menu_handle(menu, input, settings);  // Save
    input = sb::MenuInput{};
    input.down = true;
    sb::menu_handle(menu, input, settings);  // skips disabled Load -> Settings
    CHECK(menu.main_index == 3);
    input = sb::MenuInput{};
    input.down = true;
    sb::menu_handle(menu, input, settings);
    CHECK(menu.main_index == 4);
    input = sb::MenuInput{};
    input.confirm = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.click && menu.page == sb::MenuPage::Controls);
    input = sb::MenuInput{};
    input.back = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.click && menu.page == sb::MenuPage::Main && !result.resumed);

    // Title menu skips Continue without a save and exposes it once a save exists.
    sb::menu_open(menu, true, false);
    CHECK(menu.page == sb::MenuPage::Main && menu.title_screen && sb::menu_main_item_count(menu) == 5);
    input = sb::MenuInput{};
    input.down = true;
    sb::menu_handle(menu, input, settings);
    CHECK(menu.main_index == 2);  // disabled Continue was skipped
    input = sb::MenuInput{};
    input.back = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(menu.page == sb::MenuPage::Main && !result.resumed && !result.click);
    menu.main_index = 0;
    input = sb::MenuInput{};
    input.confirm = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.resumed && menu.page == sb::MenuPage::Closed);

    sb::menu_open(menu, true, true);
    input = sb::MenuInput{};
    input.down = true;
    sb::menu_handle(menu, input, settings);
    CHECK(menu.main_index == 1);
    input = sb::MenuInput{};
    input.confirm = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.load_game && menu.page == sb::MenuPage::Main);

    // Pause menu Quit remains the final item.
    sb::menu_open(menu, false, false);
    for (int i = 0; i < 4; ++i) {
        input = sb::MenuInput{};
        input.down = true;
        sb::menu_handle(menu, input, settings);
    }
    CHECK(menu.main_index == 5);
    input = sb::MenuInput{};
    input.confirm = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.quit && menu.page == sb::MenuPage::Closed);
}

void test_atomic_file_concurrent_writes() {
    const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto thread_tag = std::hash<std::thread::id>{}(std::this_thread::get_id());
    const std::filesystem::path dir = std::filesystem::temp_directory_path() /
        ("sb_atomic_write_concurrency_" + std::to_string(nonce) + "_" + std::to_string(thread_tag));
    std::error_code ignored;
    std::filesystem::create_directories(dir, ignored);
    CHECK(!ignored);
    const std::string path = (dir / "shared.json").u8string();
    const std::string payload_a(32u * 1024u, 'A');
    const std::string payload_b(32u * 1024u, 'B');
    std::string error;
    CHECK(sb::atomic_write_file(path, payload_a, error));

    std::atomic<int> failures{0};
    std::atomic<int> reads{0};
    std::atomic<int> mixed_reads{0};
    std::atomic<bool> reader_ready{false};
    std::atomic<bool> writers_done{false};
    std::thread reader([&]() {
        const auto inspect_snapshot = [&]() {
            std::ifstream snapshot(path, std::ios::binary);
            if (!snapshot) return;
            const std::string contents((std::istreambuf_iterator<char>(snapshot)), std::istreambuf_iterator<char>());
            reads.fetch_add(1, std::memory_order_relaxed);
            if (contents != payload_a && contents != payload_b) {
                mixed_reads.fetch_add(1, std::memory_order_relaxed);
            }
        };
        inspect_snapshot();
        reader_ready.store(true, std::memory_order_release);
        while (!writers_done.load(std::memory_order_acquire)) inspect_snapshot();
    });
    while (!reader_ready.load(std::memory_order_acquire)) std::this_thread::yield();

    auto writer = [&](const std::string& payload) {
        for (int i = 0; i < 48; ++i) {
            std::string write_error;
            if (!sb::atomic_write_file(path, payload, write_error)) {
                if (failures.fetch_add(1, std::memory_order_relaxed) == 0) {
                    std::fprintf(stderr, "first concurrent write failure: %s\n", write_error.c_str());
                }
            }
        }
    };
    std::thread first(writer, std::cref(payload_a));
    std::thread second(writer, std::cref(payload_b));
    first.join();
    second.join();
    writers_done.store(true, std::memory_order_release);
    reader.join();
    CHECK(failures.load(std::memory_order_relaxed) == 0);
    CHECK(reads.load(std::memory_order_relaxed) > 0);
    CHECK(mixed_reads.load(std::memory_order_relaxed) == 0);

    std::ifstream input(path, std::ios::binary);
    const std::string final_payload((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    CHECK(final_payload == payload_a || final_payload == payload_b);

    int leftovers = 0;
    for (const auto& entry : std::filesystem::directory_iterator(dir)) {
        if (entry.path().filename().string().find("shared.json.tmp-") == 0u) ++leftovers;
    }
    CHECK(leftovers == 0);
    std::filesystem::remove_all(dir, ignored);
}


void test_accessibility_controls() {
    sb::Settings settings = sb::settings_defaults();
    std::string error;
    CHECK(settings.sound_captions);
    CHECK(sb::settings_key_binding(settings, sb::ControlAction::Crouch) == 341);
    CHECK(sb::settings_key_bindable(66));
    CHECK(sb::settings_key_bindable(262));
    CHECK(!sb::settings_key_bindable(256));
    CHECK(sb::settings_set_key_binding(settings, sb::ControlAction::MoveForward, 66, error));
    CHECK(sb::settings_key_binding(settings, sb::ControlAction::MoveForward) == 66);
    CHECK(!sb::settings_set_key_binding(settings, sb::ControlAction::MoveBackward, 66, error));
    CHECK(!error.empty());
    CHECK(!sb::settings_set_key_binding(settings, sb::ControlAction::Interact, 256, error));
    CHECK(!sb::settings_set_key_binding(settings, static_cast<sb::ControlAction>(sb::kControlActionCount), 65, error));
    sb::Settings duplicate = sb::settings_defaults();
    duplicate.bindings.keys[1] = duplicate.bindings.keys[0];
    CHECK(!sb::settings_validate(duplicate, error));

    CHECK(sb::sound_caption_key(sb::SoundCue::Footstep) == nullptr);
    CHECK(sb::sound_caption_key(sb::SoundCue::FootstepTile) == nullptr);
    CHECK(sb::sound_caption_key(sb::SoundCue::FootstepMetal) == nullptr);
    CHECK(sb::sound_caption_key(sb::SoundCue::FootstepWood) == nullptr);
    CHECK(sb::sound_caption_key(sb::SoundCue::EnemyStep) == nullptr);
    CHECK(std::string(sb::sound_caption_key(sb::SoundCue::EnemySuspicious)) == "caption_enemy_suspicious");
    CHECK(std::string(sb::sound_caption_key(sb::SoundCue::EnemySearching)) == "caption_enemy_searching");
    CHECK(std::string(sb::sound_caption_key(sb::SoundCue::EnemyLost)) == "caption_enemy_lost_player");
    CHECK(sb::sound_caption_key(sb::SoundCue::UiClick) == nullptr);
    CHECK(sb::sound_caption_key(sb::SoundCue::Count) == nullptr);

    sb::MenuState menu;
    sb::menu_open(menu, false, false);
    menu.main_index = 4;
    sb::MenuInput input;
    input.confirm = true;
    sb::MenuResult result = sb::menu_handle(menu, input, settings);
    CHECK(result.click && menu.page == sb::MenuPage::Controls);
    input = sb::MenuInput{};
    input.confirm = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.click && menu.awaiting_key_binding);
    input = sb::MenuInput{};
    input.key_pressed = 73;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.click && menu.awaiting_key_binding && !result.changed);
    CHECK(menu.status_text == "controls_key_duplicate");
    input = sb::MenuInput{};
    input.key_pressed = 66;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.changed && !menu.awaiting_key_binding);
    CHECK(sb::settings_key_binding(settings, sb::ControlAction::MoveForward) == 66);
    input = sb::MenuInput{};
    input.back = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.click && menu.page == sb::MenuPage::Main);

    sb::menu_select_setting(menu, sb::SettingsRow::SoundCaptions);
    input = sb::MenuInput{};
    input.confirm = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.changed && !settings.sound_captions);
    menu.category = sb::SettingsCategory::Audio;
    menu.page = sb::MenuPage::Settings;
    menu.settings_index = 6;  // Audio category Reset row (Category, volume, effects, interface, captions, mute, Reset).
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.changed && settings.sound_captions);

    CHECK(sb::settings_set_key_binding(settings, sb::ControlAction::MoveForward, 66, error));
    menu.category = sb::SettingsCategory::Controls;
    menu.page = sb::MenuPage::Settings;
    menu.settings_index = 5;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.changed);
    CHECK(sb::settings_key_binding(settings, sb::ControlAction::MoveForward) == 87);

    sb::menu_select_setting(menu, sb::SettingsRow::BrightnessCalibration);
    input = sb::MenuInput{};
    input.confirm = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.click && menu.page == sb::MenuPage::Calibration);
    input = sb::MenuInput{};
    input.right = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.changed && near(settings.brightness, 1.05f));
    input = sb::MenuInput{};
    input.back = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.click && menu.page == sb::MenuPage::Settings);
}

void test_settings_file_round_trip_and_corrupt() {
    std::string error;
    sb::Settings defaults = sb::settings_defaults();
    CHECK(sb::settings_validate(defaults, error));
    CHECK(error.empty());

    std::string text;
    CHECK(sb::settings_to_json(defaults, text, error));
    CHECK(text.find("\"version\": 5") != std::string::npos);
    CHECK(sb::settings_key_binding(defaults, sb::ControlAction::Plan) == 81);
    sb::Settings parsed;
    CHECK(sb::settings_from_json(text, parsed, error));
    CHECK(near(parsed.master_volume, defaults.master_volume));
    CHECK(near(parsed.mouse_sensitivity, defaults.mouse_sensitivity));
    CHECK(near(parsed.fov_degrees, defaults.fov_degrees));
    CHECK(near(parsed.brightness, defaults.brightness));
    CHECK(near(parsed.crt_amount, defaults.crt_amount));
    CHECK(near(parsed.vertex_snap_amount, defaults.vertex_snap_amount));
    CHECK(parsed.muted == defaults.muted && parsed.invert_y == defaults.invert_y);
    CHECK(parsed.fullscreen == defaults.fullscreen && defaults.fullscreen);
    CHECK(parsed.vsync == defaults.vsync);
    CHECK(parsed.head_bob == defaults.head_bob && parsed.four_three_mode == defaults.four_three_mode);

    sb::Settings custom = defaults;
    custom.master_volume = 0.35f;
    custom.muted = true;
    custom.mouse_sensitivity = 0.21f;
    custom.invert_y = true;
    custom.fov_degrees = 95.0f;
    custom.brightness = 1.4f;
    custom.crt_amount = 0.75f;
    custom.fullscreen = false;
    custom.vsync = false;
    custom.head_bob = false;
    custom.vertex_snap_amount = 0.4f;
    custom.four_three_mode = true;
    CHECK(sb::settings_to_json(custom, text, error));
    CHECK(sb::settings_from_json(text, parsed, error));
    CHECK(near(parsed.master_volume, 0.35f));
    CHECK(parsed.muted);
    CHECK(near(parsed.mouse_sensitivity, 0.21f));
    CHECK(parsed.invert_y);
    CHECK(near(parsed.fov_degrees, 95.0f));
    CHECK(near(parsed.brightness, 1.4f));
    CHECK(near(parsed.crt_amount, 0.75f));
    CHECK(!parsed.fullscreen && !parsed.vsync && !parsed.head_bob);
    CHECK(near(parsed.vertex_snap_amount, 0.4f));
    CHECK(parsed.four_three_mode);

    custom.sound_captions = false;
    CHECK(sb::settings_set_key_binding(custom, sb::ControlAction::MoveForward, 66, error));
    CHECK(sb::settings_to_json(custom, text, error));
    CHECK(sb::settings_from_json(text, parsed, error));
    CHECK(!parsed.sound_captions);
    CHECK(sb::settings_key_binding(parsed, sb::ControlAction::MoveForward) == 66);
    CHECK(sb::settings_key_binding(parsed, sb::ControlAction::Crouch) == 341);

    // Version 4 had eleven bindings. It migrates by adding Q as Plan; if a
    // custom legacy binding already uses Q, migration selects the first free key.
    std::string version_four = text;
    const std::size_t old_keys = version_four.find("\"key_bindings\": [");
    const std::size_t keys_end = version_four.find(']', old_keys);
    const std::size_t keys_comma = version_four.rfind(',', keys_end);
    CHECK(old_keys != std::string::npos && keys_end != std::string::npos && keys_comma != std::string::npos);
    if (keys_comma != std::string::npos) version_four.erase(keys_comma, keys_end - keys_comma);
    version_four.replace(version_four.find("\"version\": 5"),
                         std::string("\"version\": 5").size(), "\"version\": 4");
    CHECK(sb::settings_from_json(version_four, parsed, error));
    CHECK(sb::settings_key_binding(parsed, sb::ControlAction::Plan) == 81);

    std::string version_four_conflict = version_four;
    const std::size_t conflict_keys = version_four_conflict.find("\"key_bindings\": [");
    const std::size_t old_inventory = version_four_conflict.find("73", conflict_keys);
    CHECK(old_inventory != std::string::npos);
    if (old_inventory != std::string::npos) version_four_conflict.replace(old_inventory, 2, "81");
    CHECK(sb::settings_from_json(version_four_conflict, parsed, error));
    CHECK(sb::settings_key_binding(parsed, sb::ControlAction::Inventory) == 81);
    CHECK(sb::settings_key_binding(parsed, sb::ControlAction::Plan) == 67);

    // A version-3 file lacks the v4/v5 properties and loads their defaults.
    std::string version_three = text;
    const std::size_t v4_fields = version_three.find("  \"sound_captions\":");
    CHECK(v4_fields != std::string::npos);
    if (v4_fields != std::string::npos) {
        const std::size_t preceding_comma = version_three.rfind(',', v4_fields);
        CHECK(preceding_comma != std::string::npos);
        if (preceding_comma != std::string::npos) {
            version_three.erase(preceding_comma);
            version_three += "\n}\n";
        }
    }
    version_three.replace(version_three.find("\"version\": 5"),
                          std::string("\"version\": 5").size(), "\"version\": 3");
    CHECK(sb::settings_from_json(version_three, parsed, error));
    CHECK(parsed.sound_captions);
    CHECK(sb::settings_key_binding(parsed, sb::ControlAction::MoveForward) == 87);

    // Unknown version, malformed JSON, missing fields and out-of-range values fail.
    std::string bad = text;
    bad.replace(bad.find("\"version\": 5"), std::string("\"version\": 5").size(), "\"version\": 6");
    CHECK(!sb::settings_from_json(bad, parsed, error));
    CHECK(!error.empty());
    CHECK(!sb::settings_from_json("{not json", parsed, error));
    CHECK(!sb::settings_from_json("[]", parsed, error));
    bad = text;
    const std::size_t head_bob = bad.find("  \"head_bob\": false,\n");
    CHECK(head_bob != std::string::npos);
    bad.erase(head_bob, std::string("  \"head_bob\": false,\n").size());
    CHECK(!sb::settings_from_json(bad, parsed, error));
    bad = text;
    bad.replace(bad.find("0.3500"), 6, "1.5000");
    CHECK(!sb::settings_from_json(bad, parsed, error));
    bad = text;
    bad.replace(bad.find("0.7500"), 6, "1.5000");
    CHECK(!sb::settings_from_json(bad, parsed, error));
    bad = text;
    bad.replace(bad.find("0.7500"), 6, "1e300");
    CHECK(!sb::settings_from_json(bad, parsed, error));
    bad = text;
    const std::size_t binding_array = bad.find("\"key_bindings\": [");
    CHECK(binding_array != std::string::npos);
    if (binding_array != std::string::npos) {
        const std::size_t first_key = bad.find("66", binding_array);
        CHECK(first_key != std::string::npos);
        if (first_key != std::string::npos) bad.replace(first_key, 2, "83");
        CHECK(!sb::settings_from_json(bad, parsed, error));
    }

    // Version 1 settings migrate with the default CRT amount.
    std::string legacy = text;
    const std::string crt_line = "  \"crt_amount\": 0.7500,\n";
    const std::size_t crt_offset = legacy.find(crt_line);
    CHECK(crt_offset != std::string::npos);
    legacy.erase(crt_offset, crt_line.size());
    legacy.replace(legacy.find("\"version\": 5"), std::string("\"version\": 5").size(), "\"version\": 1");
    CHECK(sb::settings_from_json(legacy, parsed, error));
    CHECK(near(parsed.crt_amount, defaults.crt_amount));

    // Version 2 requires the new field instead of silently accepting a partial file.
    bad = text;
    const std::string current_crt_line = "  \"crt_amount\": 0.7500,\n";
    const std::size_t current_crt_offset = bad.find(current_crt_line);
    CHECK(current_crt_offset != std::string::npos);
    bad.erase(current_crt_offset, current_crt_line.size());
    CHECK(!sb::settings_from_json(bad, parsed, error));
    CHECK(sb::settings_validate(custom, error));
    sb::Settings invalid = defaults;
    invalid.master_volume = 1.2f;
    CHECK(!sb::settings_validate(invalid, error));
    CHECK(!sb::settings_to_json(invalid, text, error));
    invalid = defaults;
    invalid.crt_amount = -0.1f;
    CHECK(!sb::settings_validate(invalid, error));

    // File round trip, overwrite, corrupt fallback and directory creation.
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "sb_settings_test_dir";
    std::error_code ignored;
    std::filesystem::remove_all(dir, ignored);
    const std::string path = (dir / "settings.json").u8string();
    sb::Settings loaded;
    CHECK(!sb::settings_load(path, loaded, error));
    CHECK(error.empty());
    CHECK(near(loaded.master_volume, defaults.master_volume));

    CHECK(sb::settings_save(path, custom, error));
    CHECK(error.empty());
    CHECK(std::filesystem::exists(dir / "settings.json"));
    CHECK(!std::filesystem::exists(dir / "settings.json.tmp"));
    CHECK(sb::settings_load(path, loaded, error));
    CHECK(error.empty());
    CHECK(near(loaded.master_volume, 0.35f) && loaded.four_three_mode);

    sb::Settings updated = defaults;
    updated.master_volume = 0.55f;
    updated.fov_degrees = 85.0f;
    CHECK(sb::settings_save(path, updated, error));
    CHECK(sb::settings_load(path, loaded, error));
    CHECK(near(loaded.master_volume, 0.55f) && near(loaded.fov_degrees, 85.0f));
    CHECK(!std::filesystem::exists(dir / "settings.json.tmp"));

    {
        std::ofstream out(dir / "settings.json", std::ios::binary | std::ios::trunc);
        out << "{\"version\": 1, \"master_volume\": ";
    }
    CHECK(!sb::settings_load(path, loaded, error));
    CHECK(!error.empty());
    CHECK(near(loaded.master_volume, defaults.master_volume));
    CHECK(loaded.vsync == defaults.vsync);

    { std::ofstream create(dir / "settings.json", std::ios::binary | std::ios::trunc); }
    std::filesystem::resize_file(dir / "settings.json", 64u * 1024u + 1u, ignored);
    CHECK(!ignored);
    if (!ignored) {
        CHECK(!sb::settings_load(path, loaded, error));
        CHECK(error.find("too large") != std::string::npos);
    }
    std::filesystem::remove_all(dir, ignored);
}

std::vector<std::filesystem::path> find_cooked_map_paths() {
    const std::vector<std::filesystem::path> roots = {"../../assets/maps", "assets/maps"};
    for (const std::filesystem::path& root : roots) {
        std::error_code error;
        if (!std::filesystem::is_directory(root, error) || error) continue;
        std::vector<std::filesystem::path> paths;
        for (std::filesystem::directory_iterator it(root, error), end; !error && it != end; it.increment(error)) {
            if (!it->is_directory(error) || error) continue;
            const std::filesystem::path candidate = it->path() / "map.json";
            if (std::filesystem::is_regular_file(candidate, error) && !error) paths.push_back(candidate);
            error.clear();
        }
        std::sort(paths.begin(), paths.end());
        if (!paths.empty()) return paths;
    }
    return {};
}

std::filesystem::path find_cooked_map_path(const std::function<bool(const sb::RuntimeMap&)>& predicate) {
    for (const std::filesystem::path& path : find_cooked_map_paths()) {
        sb::RuntimeMap map;
        std::string error;
        if (sb::load_runtime_map(path.string(), map, error) && predicate(map)) return path;
    }
    return {};
}


void add_cooked_test_enemy(sb::RuntimeMap& map) {
    sb::MapEnemy enemy;
    enemy.id = "test_cooked_stalker";
    enemy.archetype = "stalker";
    enemy.spawn_pos[0] = 1.5f;
    enemy.spawn_pos[1] = 0.0f;
    enemy.spawn_pos[2] = 9.0f;
    enemy.spawn_yaw_degrees = 90.0f;
    enemy.patrol.push_back(sb::MapEnemyPoint{{5.0f, 9.0f}, 0.8f});
    enemy.patrol.push_back(sb::MapEnemyPoint{{10.0f, 9.0f}, 0.8f});
    enemy.patrol.push_back(sb::MapEnemyPoint{{16.5f, 9.0f}, 0.8f});
    enemy.patrol.push_back(sb::MapEnemyPoint{{10.0f, 9.0f}, 0.8f});
    map.has_enemy = true;
    map.enemy = enemy;
    map.enemies.assign(1u, enemy);
}

void test_cooked_authored_enemy_spawns() {
    const std::vector<std::filesystem::path> paths = find_cooked_map_paths();
    if (paths.empty()) {
        skip_optional_content_test("authored enemy spawns");
        return;
    }
    bool saw_prologue = false;
    bool saw_relay = false;
    bool saw_annex = false;
    for (const std::filesystem::path& path : paths) {
        sb::RuntimeMap map;
        std::string error;
        if (!sb::load_runtime_map(path.string(), map, error)) {
            CHECK(false);
            continue;
        }
        // Only the prologue has an enemy for now.
        CHECK(map.has_enemy == (map.name == "prologue"));
        CHECK(map.enemies.size() == (map.name == "prologue" ? 1u : 0u));
        if (map.name == "prologue") {
            CHECK(map.enemy.wake_flag == "cap_knocked");
            saw_prologue = true;
            CHECK(map.phones.size() == 1u);
            CHECK(map.draft_walls.size() == 2u);
        } else if (map.name == "relay") {
            saw_relay = true;
            CHECK(map.pickups.size() == 9u);
            CHECK(map.hiding_spots.empty());
            CHECK(map.scares.empty());
            for (const sb::MapCollider& collider : map.colliders) CHECK(collider.kind != "prop");
        } else if (map.name == "annex") {
            saw_annex = true;
            CHECK(map.pickups.empty());
            for (const sb::MapCollider& collider : map.colliders) CHECK(collider.kind != "prop");
        }
    }
    CHECK(saw_prologue);
    CHECK(saw_relay);
    CHECK(saw_annex);
}

void test_cooked_enemy_integration() {
    const std::filesystem::path map_path = find_cooked_map_path(
        [](const sb::RuntimeMap& candidate) { return candidate.name == "relay" && !candidate.pickups.empty(); });
    if (map_path.empty()) {
        skip_optional_content_test("cooked enemy integration");
        return;
    }
    sb::RuntimeMap map;
    std::string error;
    CHECK(sb::load_runtime_map(map_path.string(), map, error));
    CHECK(!map.has_enemy);
    add_cooked_test_enemy(map);
    CHECK(map.has_enemy);
    CHECK(!map.footstep_zones.empty());
    CHECK(!map.ambient_zones.empty());
    sb::GameState game;
    sb::GameConfig config;
    CHECK(sb::game_start(game, map, 991u, config, error));
    CHECK(game.enemy.active);
    CHECK(game.enemy.archetype == sb::EnemyArchetype::Stalker);
    const sb::Vec3 initial = game.enemy.pos;
    for (int i = 0; i < 360; ++i) {
        sb::PlayerInput input;
        if (i < 90) input.move_forward = 1.0f;
        sb::game_tick(game, input, config);
        CHECK(std::isfinite(game.enemy.pos.x) && std::isfinite(game.enemy.pos.z));
        CHECK(!sb::world_player_overlaps(game.world, game.enemy.pos, config.enemy.half_extent));
    }
    CHECK(game.enemy.pos.x != initial.x || game.enemy.pos.z != initial.z ||
          game.enemy.mode != sb::EnemyMode::Patrol);
    sb::GameState replay;
    CHECK(sb::game_start(replay, map, 991u, config, error));
    for (int i = 0; i < 360; ++i) {
        sb::PlayerInput input;
        if (i < 90) input.move_forward = 1.0f;
        sb::game_tick(replay, input, config);
    }
    CHECK(near(game.enemy.pos.x, replay.enemy.pos.x, 1e-5f));
    CHECK(near(game.enemy.pos.z, replay.enemy.pos.z, 1e-5f));
    CHECK(game.enemy.mode == replay.enemy.mode);
    CHECK(std::isfinite(game.enemy.gait_phase));
    CHECK(near(game.enemy.gait_phase, replay.enemy.gait_phase, 1e-5f));

    // Sight escalation and catch resolution are covered by focused gameplay
    // tests. Keep this cooked-map integration independent of floor coordinates.

    // Recent, strong sounds hold focus; weak distant sounds do not constantly
    // redirect an investigation. Fresh visual contact also outranks noise.
    sb::GameState hearing;
    CHECK(sb::game_start(hearing, map, 81u, config, error));
    sb::NoiseEvent close_step;
    close_step.kind = sb::NoiseKind::Footstep;
    close_step.pos = sb::Vec3{hearing.enemy.pos.x + 1.5f, 0.0f, hearing.enemy.pos.z};
    close_step.radius = 6.0f;
    close_step.tick = 10;
    sb::enemy_hear_noise(hearing.enemy, hearing.world, close_step, config.enemy);
    CHECK(hearing.enemy.mode == sb::EnemyMode::Investigate);
    CHECK(near(hearing.enemy.target.x, close_step.pos.x, 1e-4f));

    const sb::Vec3 strong_target = hearing.enemy.target;
    sb::NoiseEvent distant_step = close_step;
    distant_step.pos = sb::Vec3{hearing.enemy.pos.x + 4.4f, 0.0f, hearing.enemy.pos.z};
    distant_step.tick = 11;
    sb::enemy_hear_noise(hearing.enemy, hearing.world, distant_step, config.enemy);
    CHECK(near(hearing.enemy.target.x, strong_target.x, 1e-4f));

    sb::NoiseEvent sprint = close_step;
    sprint.kind = sb::NoiseKind::Sprint;
    sprint.pos = sb::Vec3{hearing.enemy.pos.x + 0.5f, 0.0f, hearing.enemy.pos.z + 1.5f};
    sprint.radius = 11.0f;
    sprint.tick = 12;
    sb::enemy_hear_noise(hearing.enemy, hearing.world, sprint, config.enemy);
    CHECK(near(hearing.enemy.target.x, sprint.pos.x, 1e-4f));

    hearing.enemy.mode = sb::EnemyMode::Chase;
    hearing.enemy.target = sb::Vec3{8.0f, 0.0f, 9.0f};
    hearing.enemy.last_known = hearing.enemy.target;
    hearing.enemy.target_active = true;
    hearing.enemy.sight_memory_timer = 0.8f;
    hearing.enemy.noise_memory_timer = 0.0f;
    hearing.enemy.noise_confidence = 0.0f;
    sb::enemy_hear_noise(hearing.enemy, hearing.world, close_step, config.enemy);
    CHECK(near(hearing.enemy.target.x, 8.0f, 1e-4f));

    hearing.enemy.sight_memory_timer = 0.0f;
    sb::NoiseEvent door_clunk = close_step;
    door_clunk.kind = sb::NoiseKind::DoorClunk;
    door_clunk.pos = sb::Vec3{hearing.enemy.pos.x + 3.0f, 0.0f, hearing.enemy.pos.z};
    door_clunk.radius = 16.0f;
    door_clunk.tick = 13;
    sb::enemy_hear_noise(hearing.enemy, hearing.world, door_clunk, config.enemy);
    CHECK(near(hearing.enemy.last_known.x, door_clunk.pos.x, 1e-4f));

    // Search selection is deterministic and excludes already searched spots.
    sb::EnemyState search_a = hearing.enemy;
    search_a.mode = sb::EnemyMode::Search;
    search_a.pos = hearing.enemy.pos;
    search_a.prev_pos = search_a.pos;
    search_a.last_known = search_a.pos;
    search_a.target_active = false;
    search_a.path.clear();
    search_a.path_index = 0;
    search_a.pause_timer = 0.0f;
    search_a.search_timer = 30.0f;
    search_a.search_visited.clear();
    search_a.search_visited.push_back(search_a.last_known);
    sb::EnemyState search_b = search_a;
    sb::EnemyConfig search_config = config.enemy;
    search_config.search_radius = 4.0f;
    search_config.search_revisit_distance = 1.0f;
    sb::Rng search_rng_a;
    sb::Rng search_rng_b;
    sb::rng_seed(search_rng_a, 1234u);
    sb::rng_seed(search_rng_b, 1234u);
    sb::EnemyTickResult search_result;
    sb::enemy_tick(search_a, hearing.world, sb::Vec3{hearing.enemy.pos.x + 10.0f, 0.0f, hearing.enemy.pos.z + 10.0f}, search_rng_a,
                   search_config, search_result);
    sb::enemy_tick(search_b, hearing.world, sb::Vec3{hearing.enemy.pos.x + 10.0f, 0.0f, hearing.enemy.pos.z + 10.0f}, search_rng_b,
                   search_config, search_result);
    CHECK(search_a.target_active && search_b.target_active);
    CHECK(near(search_a.target.x, search_b.target.x, 1e-5f));
    CHECK(near(search_a.target.z, search_b.target.z, 1e-5f));
    search_b.search_visited.push_back(search_b.target);
    search_b.target_active = false;
    search_b.path.clear();
    search_b.path_index = 0;
    sb::rng_seed(search_rng_b, 1234u);
    sb::enemy_tick(search_b, hearing.world, sb::Vec3{hearing.enemy.pos.x + 10.0f, 0.0f, hearing.enemy.pos.z + 10.0f}, search_rng_b,
                   search_config, search_result);
    CHECK(search_b.target_active);
    CHECK(std::sqrt((search_b.target.x - search_a.target.x) * (search_b.target.x - search_a.target.x) +
                    (search_b.target.z - search_a.target.z) * (search_b.target.z - search_a.target.z)) >=
          search_config.search_revisit_distance);
}

void test_cooked_map_save_load_round_trip() {
    const std::filesystem::path map_path = find_cooked_map_path([](const sb::RuntimeMap& candidate) {
        for (const sb::MapPickup& pickup : candidate.pickups) {
            if (pickup.kind != "key") continue;
            for (const sb::MapDoor& door : candidate.doors) {
                if (door.required_item == pickup.id) return true;
            }
        }
        return false;
    });
    if (map_path.empty()) {
        skip_optional_content_test("cooked map save/load integration");
        return;
    }

    sb::RuntimeMap map;
    std::string error;
    CHECK(sb::load_runtime_map(map_path.string(), map, error));
    CHECK(!map.has_enemy && !map.pickups.empty());
    add_cooked_test_enemy(map);
    CHECK(map.enemy.archetype == "stalker");
    if (map.name == "relay") {
        CHECK(!map.triggers.empty() && map.triggers[0].checkpoint);
        for (const sb::MapCollider& collider : map.colliders) CHECK(collider.kind != "prop");
    }
    map.enemy.tuning["hide_check_chance"] = 0.7f;
    map.enemies.front().tuning = map.enemy.tuning;

    sb::GameConfig config;
    sb::GameState original;
    CHECK(sb::game_start(original, map, 0x12345678u, config, error));
    original.tick_count = 73;
    if (!map.scares.empty()) {
        original.scare_triggered[0] = 1u;
        original.active_scare = 0;
        original.scare_elapsed_ticks = 15;
    }
    original.player.flashlight = false;
    original.player.yaw_degrees = 187.5f;
    original.player.prev_pos = original.player.pos;
    std::size_t key_pickup_index = map.pickups.size();
    std::size_t keyed_door_index = map.doors.size();
    for (std::size_t pickup_index = 0; pickup_index < map.pickups.size(); ++pickup_index) {
        const sb::MapPickup& pickup = map.pickups[pickup_index];
        if (pickup.kind != "key") continue;
        for (std::size_t door_index = 0; door_index < map.doors.size(); ++door_index) {
            if (map.doors[door_index].required_item == pickup.id) {
                key_pickup_index = pickup_index;
                keyed_door_index = door_index;
                break;
            }
        }
        if (keyed_door_index != map.doors.size()) break;
    }
    const bool keyed_door_found = keyed_door_index < map.doors.size();
    CHECK(keyed_door_found);
    if (!keyed_door_found) return;
    const sb::MapPickup& key_pickup = map.pickups[key_pickup_index];
    original.pickup_taken[key_pickup_index] = 1u;
    original.inventory.push_back(key_pickup.id);
    const auto add_flag = [&](const std::string& flag) {
        if (!flag.empty() && std::find(original.campaign_flags.begin(), original.campaign_flags.end(), flag) ==
                                 original.campaign_flags.end()) original.campaign_flags.push_back(flag);
    };
    add_flag(map.doors[keyed_door_index].required_flag);
    add_flag(key_pickup.sets_flag);
    sb::world_unlock_door(original.world, static_cast<int>(keyed_door_index));
    original.world.doors[keyed_door_index].open_target = true;
    original.world.doors[keyed_door_index].progress = 0.42f;
    original.world.doors[keyed_door_index].prev_progress = 0.42f;

    std::string json;
    CHECK(sb::game_save_to_json(original, json, error));
    sb::GameState restored;
    CHECK(sb::game_load_from_json(json, map, config, restored, error));
    CHECK(restored.map.name == map.name && restored.enemy.active);
    CHECK(restored.tick_count == 73 && !restored.player.flashlight);

    // A changed non-default archetype also changes traversal pace, so old saves must not cross it.
    sb::RuntimeMap changed_archetype = map;
    changed_archetype.enemy.archetype = "heavy";
    sb::GameState incompatible;
    CHECK(!sb::game_load_from_json(json, changed_archetype, config, incompatible, error));
    sb::RuntimeMap changed_tuning = map;
    changed_tuning.enemy.tuning["hide_check_chance"] += 0.1f;
    CHECK(!sb::game_load_from_json(json, changed_tuning, config, incompatible, error));
    if (!map.triggers.empty()) {
        sb::RuntimeMap changed_trigger = map;
        changed_trigger.triggers[0].noise_radius += 0.1f;
        CHECK(!sb::game_load_from_json(json, changed_trigger, config, incompatible, error));
        sb::RuntimeMap changed_checkpoint_trigger = map;
        changed_checkpoint_trigger.triggers[0].checkpoint = !changed_checkpoint_trigger.triggers[0].checkpoint;
        CHECK(!sb::game_load_from_json(json, changed_checkpoint_trigger, config, incompatible, error));
    }
    if (!map.objectives.empty()) {
        sb::RuntimeMap changed_objective = map;
        changed_objective.objectives[0].done_flag += "_changed";
        CHECK(!sb::game_load_from_json(json, changed_objective, config, incompatible, error));
    }
    CHECK(near(restored.player.yaw_degrees, 187.5f));
    CHECK(restored.pickup_taken.size() == original.pickup_taken.size());
    CHECK(restored.pickup_taken[key_pickup_index] == 1u && sb::game_has_item(restored, key_pickup.id));
    CHECK(restored.scare_triggered == original.scare_triggered);
    CHECK(restored.active_scare == original.active_scare);
    CHECK(restored.scare_elapsed_ticks == original.scare_elapsed_ticks);
    if (!map.scares.empty()) {
        CHECK(restored.scare_triggered[0] == 1u && restored.active_scare == 0);
        CHECK(near(sb::game_scare_flicker(restored), sb::game_scare_flicker(original)));
    }
    CHECK(keyed_door_found);
    CHECK(restored.world.doors[keyed_door_index].open_target);
    CHECK(near(restored.world.doors[keyed_door_index].progress, 0.42f));

    // Exercise the first authored M5 trigger in any suitable cooked map.
    if (!map.scares.empty()) {
        const sb::MapScare& scare = map.scares[0];
        sb::GameState scare_game;
        CHECK(sb::game_start(scare_game, map, 0x5CA4Eu, config, error));
        scare_game.player.pos = sb::Vec3{
            (scare.trigger_min[0] + scare.trigger_max[0]) * 0.5f,
            0.0f,
            (scare.trigger_min[2] + scare.trigger_max[2]) * 0.5f};
        scare_game.player.prev_pos = scare_game.player.pos;
        if (!scare.required_item.empty()) {
            scare_game.inventory.push_back(scare.required_item);
            for (std::size_t i = 0; i < map.pickups.size(); ++i) {
                if (map.pickups[i].id == scare.required_item) scare_game.pickup_taken[i] = 1u;
            }
        }
        sb::PlayerInput idle;
        sb::game_tick(scare_game, idle, config);
        CHECK(scare_game.scare_triggered[0] == 1u && scare_game.active_scare == 0);
        CHECK(scare_game.sounds.written > 0u);
        CHECK(scare_game.enemy.last_noise_kind == sb::NoiseKind::Scare);
        CHECK(scare_game.enemy.mode == sb::EnemyMode::Investigate);
    }
}

void test_cooked_headless_smoke() {
    const std::vector<std::filesystem::path> map_paths = find_cooked_map_paths();
    if (map_paths.empty()) {
        skip_optional_content_test("cooked maps headless smoke");
        return;
    }

    sb::GameConfig config;
    int collider_count = 0;
    std::string error;
    for (const std::filesystem::path& map_path : map_paths) {
        const bool success = sb::smoke_test_run(map_path.string(), 900, 1u, config, collider_count, error);
        if (!success) std::fprintf(stderr, "headless map smoke failed for %s: %s\n",
                                   map_path.string().c_str(), error.c_str());
        CHECK(success);
        CHECK(collider_count > 0);
    }
}

// Saving must round-trip on a map that ships with a pencil wall already drawn.
void test_prologue_save_and_story_order() {
    const std::filesystem::path path = find_cooked_map_path(
        [](const sb::RuntimeMap& candidate) { return candidate.name == "prologue"; });
    if (path.empty()) {
        skip_optional_content_test("prologue save and story order");
        return;
    }
    sb::RuntimeMap map;
    std::string error;
    CHECK(sb::load_runtime_map(path.string(), map, error));
    sb::GameConfig config;
    sb::GameState game;
    CHECK(sb::game_start(game, map, 7u, config, error));
    const auto round_trips = [&]() {
        std::string json;
        sb::GameState restored;
        const bool ok = sb::game_save_to_json(game, json, error) &&
                        sb::game_load_from_json(json, map, config, restored, error);
        if (!ok) std::fprintf(stderr, "prologue save round trip: %s\n", error.c_str());
        return ok && restored.plan.order == game.plan.order &&
               restored.plan.lines_in_hand == game.plan.lines_in_hand;
    };
    CHECK(round_trips());

    sb::PlayerInput idle;
    sb::PlayerInput use;
    use.interact = true;
    game.plan.open = true;
    sb::plan_mark_player_room(game);
    CHECK(sb::plan_toggle_wall(game, 0, config) == sb::PlanResult::NotEditable);
    game.campaign_flags.push_back("foreman_finished");
    CHECK(sb::plan_toggle_wall(game, 0, config) == sb::PlanResult::Erased);
    game.plan.open = false;
    CHECK(round_trips());

    // Redrawn from reception: the stair stays open until the player is across.
    game.plan.open = true;
    CHECK(sb::plan_toggle_wall(game, 0, config) == sb::PlanResult::Drawn);
    game.plan.open = false;
    for (int tick = 0; tick < 5; ++tick) sb::game_tick(game, idle, config);
    CHECK(!game.world.drafts[1].drawn);
    game.player.pos = game.player.prev_pos = sb::Vec3{4.7f, 0.0f, 2.5f};
    for (int tick = 0; tick < 5; ++tick) sb::game_tick(game, idle, config);
    CHECK(game.world.drafts[1].drawn);
    CHECK(game.enemy.active);
    CHECK(round_trips());

    // The knock can fire with the plan still up; it must still checkpoint, and
    // neither that run nor a retry may let her reach the player through the cap.
    CHECK(sb::game_start(game, map, 7u, config, error));
    game.campaign_flags.push_back("foreman_finished");
    game.player.pos = game.player.prev_pos = sb::Vec3{4.7f, 0.0f, 2.5f};
    sb::plan_mark_player_room(game);
    game.plan.open = true;
    CHECK(sb::plan_toggle_wall(game, 0, config) == sb::PlanResult::Erased);
    CHECK(sb::plan_toggle_wall(game, 0, config) == sb::PlanResult::Drawn);
    sb::game_tick(game, idle, config);
    CHECK(game.plan.open && game.enemy.active);
    CHECK(game.checkpoint.has_value() && !game.checkpoint->flags.empty());
    for (int tick = 0; tick < 3600; ++tick) sb::game_tick(game, idle, config);
    CHECK(!game.failed);
    CHECK(sb::game_retry(game, config, error));
    CHECK(game.enemy.active && game.player.pos.x > 3.5f);
    for (int tick = 0; tick < 3600; ++tick) sb::game_tick(game, idle, config);
    CHECK(!game.failed);

    // Dialogue must not run out while the plan hides its caption.
    CHECK(sb::game_start(game, map, 7u, config, error));
    game.campaign_flags.push_back("phone_answered");
    sb::game_tick(game, idle, config);
    sb::game_tick(game, idle, config);
    CHECK(game.message == sb::GameMessage::StoryLine);
    const int ticks_left = game.message_ticks;
    sb::PlayerInput open_plan;
    open_plan.plan = true;
    sb::game_tick(game, open_plan, config);
    for (int tick = 0; tick < 600; ++tick) sb::game_tick(game, idle, config);
    CHECK(game.message == sb::GameMessage::StoryLine && game.message_ticks >= ticks_left - 1);
}

void test_hiding_spots_and_notes() {
    sb::RuntimeMap map;
    std::string error;
    CHECK(play_map(map, error));

    // A nook at the room centre and a readable note above it.
    map.hiding_spots.clear();
    sb::MapHidingSpot nook;
    nook.id = "table_nook";
    nook.label = "HIDE";
    nook.pos[0] = 1.5f; nook.pos[1] = 0.0f; nook.pos[2] = 1.5f;
    nook.hide_pos[0] = 1.5f; nook.hide_pos[1] = 0.0f; nook.hide_pos[2] = 2.0f;
    nook.hide_yaw_degrees = 180.0f;
    nook.eye_height = 0.5f;
    nook.yaw_limit_degrees = 40.0f;
    nook.pitch_limit_degrees = 20.0f;
    nook.bounds_min[0] = -0.6f; nook.bounds_min[1] = 0.0f; nook.bounds_min[2] = -0.6f;
    nook.bounds_max[0] = 0.6f; nook.bounds_max[1] = 0.8f; nook.bounds_max[2] = 0.6f;
    map.hiding_spots.push_back(nook);

    sb::MapPickup battery;
    battery.id = "spare";
    battery.label = "BATTERY";
    battery.kind = "battery";
    battery.pos[0] = 0.5f; battery.pos[1] = 0.0f; battery.pos[2] = 0.5f;
    battery.bounds_min[0] = -0.1f; battery.bounds_min[1] = -0.02f; battery.bounds_min[2] = -0.1f;
    battery.bounds_max[0] = 0.1f; battery.bounds_max[1] = 0.2f; battery.bounds_max[2] = 0.1f;
    battery.tint[0] = 1.0f; battery.tint[1] = 1.0f; battery.tint[2] = 1.0f;
    map.pickups.push_back(battery);

    sb::MapPickup note;
    note.id = "desk_note";
    note.label = "NOTE";
    note.kind = "note";
    note.text = "TEST NOTE TEXT.";
    note.pos[0] = 1.5f; note.pos[1] = 0.85f; note.pos[2] = 1.5f;
    note.bounds_min[0] = -0.15f; note.bounds_min[1] = -0.02f; note.bounds_min[2] = -0.15f;
    note.bounds_max[0] = 0.15f; note.bounds_max[1] = 0.06f; note.bounds_max[2] = 0.15f;
    note.tint[0] = 1.0f; note.tint[1] = 1.0f; note.tint[2] = 1.0f;
    map.pickups.push_back(note);
    const int note_index = static_cast<int>(map.pickups.size() - 1);
    sb::GameConfig config;
    sb::GameState game;
    CHECK(sb::game_start(game, map, 11u, config, error));

    // Stand south of the nook, aim down at its centre and hide. The eye at
    // 1.6 m needs a steep pitch to reach under the 0.8 m nook box.
    game.player.pos = sb::Vec3{1.5f, 0.0f, 2.9f};
    game.player.prev_pos = game.player.pos;
    game.player.yaw_degrees = 0.0f;
    game.player.pitch_degrees = -40.6f;  // atan2(1.2, 1.4) down toward the nook centre
    sb::InteractionTarget target = sb::game_interaction_target(game, config);
    CHECK(target.kind == sb::InteractionKind::HidingSpot && target.index == 0);
    game.player.flashlight = true;  // must be doused on entry
    sb::PlayerInput hide;
    hide.interact = true;
    sb::game_tick(game, hide, config);
    CHECK(game.hiding_spot == 0);
    CHECK(game.player.pos.x == 1.5f && game.player.pos.z == 2.0f);
    CHECK(game.player.yaw_degrees == 180.0f);
    CHECK(!game.player.flashlight);
    CHECK(sb::game_is_hidden(game));
    CHECK(game.hide_transition_valid);
    sb::PlayerInput idle_transition;
    for (int tick = 0; tick < 5; ++tick) sb::game_tick(game, idle_transition, config);
    sb::FrameCamera entering_camera = sb::game_camera(game, config, 1.0f);
    CHECK(entering_camera.pos.z > 2.0f && entering_camera.pos.z < 2.9f);
    CHECK(entering_camera.yaw_degrees > 0.0f && entering_camera.yaw_degrees < 180.0f);
    // Movement is locked and look is clamped to the authored cone.
    sb::PlayerInput walk;
    walk.move_forward = 1.0f;
    sb::game_apply_look(game, 5000.0f, 0.0f, config);
    sb::game_tick(game, walk, config);
    CHECK(game.player.pos.x == 1.5f && game.player.pos.z == 2.0f);
    CHECK(game.player.yaw_degrees <= 220.0f && game.player.yaw_degrees >= 140.0f);

    // A patrolling enemy at arm's length neither sees nor catches the hidden
    // player; a chasing one this close still finds them.
    sb::World world;
    CHECK(sb::world_init(map, world, error));
    sb::EnemyState enemy;
    enemy.active = true;
    enemy.pos = sb::Vec3{1.5f, 0.0f, 1.5f};
    enemy.yaw_degrees = 0.0f;
    sb::EnemyTickResult result;
    sb::PlayerVisibility hidden_visibility;
    hidden_visibility.hidden = true;
    sb::Rng rng;
    sb::rng_seed(rng, 5u);
    sb::enemy_tick(enemy, world, game.player.pos, rng, config.enemy, result, hidden_visibility);
    CHECK(!result.sees_player && !result.caught_player);
    enemy.mode = sb::EnemyMode::Chase;
    sb::enemy_tick(enemy, world, game.player.pos, rng, config.enemy, result, hidden_visibility);
    CHECK(result.caught_player);
    enemy.mode = sb::EnemyMode::Patrol;
    enemy.pos = sb::Vec3{1.5f, 0.0f, 4.0f};  // beyond hide_find_distance
    sb::enemy_tick(enemy, world, game.player.pos, rng, config.enemy, result, hidden_visibility);
    CHECK(!result.caught_player);

    // Let the entry camera reach the authored hidden endpoint before reversing it.
    for (int tick = 0; tick < 12; ++tick) sb::game_tick(game, idle_transition, config);

    // Step back out to the authored stand position.
    sb::PlayerInput leave;
    leave.interact = true;
    sb::game_tick(game, leave, config);
    CHECK(game.hiding_spot == -1);
    CHECK(game.player.pos.x == 1.5f && game.player.pos.z == 1.5f);
    CHECK(!sb::game_is_hidden(game));
    for (int tick = 0; tick < 5; ++tick) sb::game_tick(game, idle_transition, config);
    sb::FrameCamera leaving_camera = sb::game_camera(game, config, 1.0f);
    CHECK(leaving_camera.pos.z > 1.5f && leaving_camera.pos.z < 2.0f);
    for (int tick = 0; tick < 24; ++tick) sb::game_tick(game, idle_transition, config);
    CHECK(game.player.hide_blend == 0.0f && !game.hide_transition_valid);
    sb::FrameCamera standing_camera = sb::game_camera(game, config, 1.0f);
    CHECK(near(standing_camera.pos.z, 1.5f, 1e-4f));

    // A hidden player is invisible to the ordinary sight check.
    sb::EnemyState seer;
    seer.active = true;
    seer.pos = sb::Vec3{1.5f, 0.0f, 3.0f};
    seer.yaw_degrees = 0.0f;
    sb::PlayerVisibility hidden_again;
    hidden_again.hidden = true;
    sb::enemy_tick(seer, world, sb::Vec3{1.5f, 0.0f, 2.0f}, rng, config.enemy, result, hidden_again);
    CHECK(!result.sees_player);

    // Read the note: it opens, latches and stays in the world.
    game.player.pos = sb::Vec3{1.5f, 0.0f, 2.9f};
    game.player.prev_pos = game.player.pos;
    game.player.yaw_degrees = 0.0f;
    game.player.pitch_degrees = -27.2f;  // atan2(0.72, 1.4) at the note centre
    target = sb::game_interaction_target(game, config);
    CHECK(target.kind == sb::InteractionKind::Pickup && target.index == note_index);
    sb::PlayerInput read;
    read.interact = true;
    sb::game_tick(game, read, config);
    CHECK(game.reading_note == note_index);
    CHECK(game.note_read[static_cast<std::size_t>(note_index)] == 1u);
    CHECK(game.pickup_taken[static_cast<std::size_t>(note_index)] == 0u);
    CHECK(game.inventory.empty());

    // Movement is locked while the sheet is open; interact closes it.
    const sb::Vec3 before = game.player.pos;
    sb::game_tick(game, walk, config);
    CHECK(game.player.pos.x == before.x && game.player.pos.z == before.z);
    sb::game_tick(game, read, config);
    CHECK(game.reading_note == -1);

    // Re-reading works; the note never becomes inventory.
    sb::game_tick(game, read, config);
    CHECK(game.reading_note == note_index);
    sb::game_tick(game, read, config);
    CHECK(game.reading_note == -1 && game.inventory.empty());

    // Hide again and save: the hidden state round-trips exactly.
    game.player.pos = sb::Vec3{1.5f, 0.0f, 2.9f};
    game.player.prev_pos = game.player.pos;
    game.player.yaw_degrees = 0.0f;
    game.player.pitch_degrees = -40.6f;
    sb::game_tick(game, hide, config);
    CHECK(game.hiding_spot == 0);
    for (int tick = 0; tick < 24; ++tick) sb::game_tick(game, idle_transition, config);
    std::string json;
    CHECK(sb::game_save_to_json(game, json, error));
    sb::GameState restored;
    CHECK(sb::game_load_from_json(json, map, config, restored, error));
    CHECK(restored.hiding_spot == 0);
    CHECK(restored.player.pos.x == 1.5f && restored.player.pos.z == 2.0f);
    CHECK(near(restored.player.hide_blend, 1.0f));
    CHECK(restored.note_read[static_cast<std::size_t>(note_index)] == 1u);

    // A save with a reading note round-trips the open sheet.
    sb::game_tick(game, leave, config);
    for (int tick = 0; tick < 24; ++tick) sb::game_tick(game, idle_transition, config);
    game.player.pos = sb::Vec3{1.5f, 0.0f, 2.9f};
    game.player.prev_pos = game.player.pos;
    game.player.yaw_degrees = 0.0f;
    game.player.pitch_degrees = -27.2f;
    sb::game_tick(game, read, config);
    CHECK(game.reading_note == note_index);
    CHECK(sb::game_save_to_json(game, json, error));
    CHECK(sb::game_load_from_json(json, map, config, restored, error));
    CHECK(restored.reading_note == note_index);
    CHECK(restored.hiding_spot == -1);

    // A reading_note that does not name a note pickup is rejected.
    std::string bad_note = json;
    const std::size_t note_pos = bad_note.find("\"reading_note\": " + std::to_string(note_index));
    CHECK(note_pos != std::string::npos);
    bad_note.replace(note_pos, std::string("\"reading_note\": ").size() + std::to_string(note_index).size(),
                     "\"reading_note\": 0");
    CHECK(!sb::game_load_from_json(bad_note, map, config, restored, error));

    // Battery replacement is a modal action and must be ignored while hidden.
    sb::RuntimeMap battery_map = map;
    sb::MapPickup flashlight;
    flashlight.id = "hand_light";
    flashlight.label = "FLASHLIGHT";
    flashlight.kind = "flashlight";
    flashlight.bounds_min[0] = flashlight.bounds_min[1] = flashlight.bounds_min[2] = -0.1f;
    flashlight.bounds_max[0] = flashlight.bounds_max[1] = flashlight.bounds_max[2] = 0.1f;
    battery_map.pickups.push_back(flashlight);
    sb::GameState hidden_battery;
    CHECK(sb::game_start(hidden_battery, battery_map, 17u, config, error));
    const std::size_t flashlight_index = battery_map.pickups.size() - 1u;
    hidden_battery.pickup_taken[flashlight_index] = 1u;
    hidden_battery.inventory.push_back("hand_light");
    hidden_battery.flashlight_owned = true;
    hidden_battery.hiding_spot = 0;
    hidden_battery.player.pos = sb::Vec3{
        battery_map.hiding_spots[0].hide_pos[0],
        battery_map.hiding_spots[0].hide_pos[1],
        battery_map.hiding_spots[0].hide_pos[2],
    };
    hidden_battery.player.prev_pos = hidden_battery.player.pos;
    hidden_battery.player.hide_blend = 1.0f;
    hidden_battery.player.battery = 0.35f;
    hidden_battery.batteries = 1;
    sb::PlayerInput use_battery;
    use_battery.use_battery = true;
    sb::game_tick(hidden_battery, use_battery, config);
    CHECK(sb::game_is_hidden(hidden_battery));
    CHECK(hidden_battery.batteries == 1 && near(hidden_battery.player.battery, 0.35f));
}

void test_map_hiding_and_note_validation() {
    // A nook whose hidden body intersects a collider is rejected at parse time.
    const char* overlapping = R"({
      "version": 1, "name": "nooks", "title": "",
      "ambient": [0.1, 0.1, 0.1],
      "spawn": {"pos": [2, 0, 2], "yaw_degrees": 0},
      "fog": {"color": [0.02, 0.02, 0.02], "start": 1, "end": 20},
      "chunks": [],
      "colliders": [{"id": "block", "min": [1, 0, 1], "max": [2, 2.5, 2], "kind": "prop"}],
      "doors": [], "pickups": [], "lights": [],
      "hiding_spots": [{
        "id": "bad_nook", "label": "HIDE",
        "pos": [3, 0, 1.5], "hide_pos": [1.5, 0, 1.5],
        "hide_yaw_degrees": 0, "eye_height": 0.5,
        "yaw_limit_degrees": 40, "pitch_limit_degrees": 20,
        "bounds_min": [-0.6, 0, -0.6], "bounds_max": [0.6, 0.8, 0.6]
      }],
      "views": [{"name": "v", "pos": [0, 0, 0], "yaw": 0, "pitch": 0, "flashlight": false, "ui": "none"}]
    })";
    sb::RuntimeMap map;
    std::string error;
    CHECK(!sb::parse_runtime_map(overlapping, map, error));
    CHECK(error.find("overlaps collider") != std::string::npos);

    // A valid under-table nook parses and keeps its authored limits.
    const char* valid = R"({
      "version": 1, "name": "nooks", "title": "",
      "ambient": [0.1, 0.1, 0.1],
      "spawn": {"pos": [2, 0, 2], "yaw_degrees": 0},
      "fog": {"color": [0.02, 0.02, 0.02], "start": 1, "end": 20},
      "chunks": [],
      "colliders": [{"id": "table", "min": [1, 0.85, 1], "max": [2, 1, 1.6], "kind": "prop"}],
      "doors": [],
      "pickups": [{
        "id": "n", "label": "NOTE", "kind": "note", "text": "HELLO NOTE.",
        "parts": [{"texture": "textures/a.png", "mesh": "maps/n.cmesh"}],
        "pos": [1.5, 1.0, 1.3], "bounds_min": [-0.15, -0.02, -0.15],
        "bounds_max": [0.15, 0.06, 0.15], "tint": [1, 1, 1]
      }],
      "lights": [],
      "hiding_spots": [{
        "id": "under_table", "label": "HIDE",
        "pos": [1.5, 0, 0.6], "hide_pos": [1.5, 0, 1.3],
        "hide_yaw_degrees": 180, "eye_height": 0.5,
        "yaw_limit_degrees": 40, "pitch_limit_degrees": 20,
        "bounds_min": [-0.6, 0, -0.6], "bounds_max": [0.6, 0.8, 0.6]
      }],
      "views": [{"name": "v", "pos": [0, 0, 0], "yaw": 0, "pitch": 0, "flashlight": false, "ui": "none"}]
    })";
    CHECK(sb::parse_runtime_map(valid, map, error));
    CHECK(map.hiding_spots.size() == 1 && map.pickups.size() == 1);
    CHECK(map.pickups[0].text == "HELLO NOTE.");
    CHECK(near(map.hiding_spots[0].eye_height, 0.5f));


    std::string standing_overlaps = valid;
    std::size_t stand_at = standing_overlaps.find(R"JSON("pos": [1.5, 0, 0.6])JSON");
    CHECK(stand_at != std::string::npos);
    if (stand_at != std::string::npos) standing_overlaps.replace(stand_at,
        std::string(R"JSON("pos": [1.5, 0, 0.6])JSON").size(), R"JSON("pos": [1.5, 0, 1.3])JSON");
    CHECK(!sb::parse_runtime_map(standing_overlaps, map, error));
    CHECK(error.find("pos overlaps collider") != std::string::npos);

    std::string floor_invalid = valid;
    stand_at = floor_invalid.find(R"JSON("pos": [1.5, 0, 0.6])JSON");
    if (stand_at != std::string::npos) floor_invalid.replace(stand_at,
        std::string(R"JSON("pos": [1.5, 0, 0.6])JSON").size(), R"JSON("pos": [1.5, 0.1, 0.6])JSON");
    CHECK(!sb::parse_runtime_map(floor_invalid, map, error));
    CHECK(error.find("floor level") != std::string::npos);

    std::string too_many_nooks = valid;
    const std::string hiding_key = R"JSON("hiding_spots": [)JSON";
    const std::size_t hiding_start = too_many_nooks.find(hiding_key);
    const std::size_t hiding_content = hiding_start == std::string::npos ? std::string::npos : hiding_start + hiding_key.size();
    const std::size_t hiding_end = hiding_content == std::string::npos ? std::string::npos :
        too_many_nooks.find("],\n      \"views\"", hiding_content);
    CHECK(hiding_start != std::string::npos && hiding_end != std::string::npos);
    if (hiding_content != std::string::npos && hiding_end != std::string::npos) {
        std::string spots;
        for (int i = 0; i < 33; ++i) {
            if (i != 0) spots += ",";
            spots += R"JSON({})JSON";
        }
        too_many_nooks.replace(hiding_content, hiding_end - hiding_content, spots);
    }
    CHECK(!sb::parse_runtime_map(too_many_nooks, map, error));
    CHECK(error.find("at most 32") != std::string::npos);
    // Note rules: text is required for notes and forbidden elsewhere.
    std::string missing_text = valid;
    const std::size_t text_pos = missing_text.find("\"text\": \"HELLO NOTE.\",");
    CHECK(text_pos != std::string::npos);
    missing_text.replace(text_pos, std::string("\"text\": \"HELLO NOTE.\",").size(), "");
    CHECK(!sb::parse_runtime_map(missing_text, map, error));
    CHECK(error.find("text is required") != std::string::npos);

    std::string wrong_kind = valid;
    const std::size_t kind_pos = wrong_kind.find("\"kind\": \"note\"");
    CHECK(kind_pos != std::string::npos);
    wrong_kind.replace(kind_pos, std::string("\"kind\": \"note\"").size(), "\"kind\": \"battery\"");
    CHECK(!sb::parse_runtime_map(wrong_kind, map, error));
    CHECK(error.find("text is only allowed") != std::string::npos);
}

void test_game_noclip_sounds_and_events() {
    sb::RuntimeMap map;
    std::string error;
    CHECK(play_map(map, error));
    sb::GameConfig config;
    sb::GameState game;
    CHECK(sb::game_start(game, map, 7u, config, error));

    // Noclip ignores collision and leaving it returns to the floor.
    sb::game_set_noclip(game, true);
    CHECK(game.noclip);
    game.player.pos = sb::Vec3{0.2f, 1.2f, 2.0f};  // just inside the room, facing the west wall
    game.player.prev_pos = game.player.pos;
    game.player.yaw_degrees = 270.0f;
    sb::PlayerInput through;
    through.move_forward = 1.0f;
    for (int i = 0; i < 10; ++i) sb::game_tick(game, through, config);
    CHECK(game.player.pos.x < 0.0f);  // crossed the west wall x = -0.5..0
    CHECK(near(game.player.pos.y, 1.2f));
    sb::game_set_noclip(game, false);
    CHECK(!game.noclip);
    CHECK(near(game.player.pos.y, 0.0f));
    CHECK(!sb::world_player_overlaps(game.world, game.player.pos, config.player.half_extent));

    // Disabling noclip while embedded in a solid prop recovers to the valid spawn.
    sb::game_set_noclip(game, true);
    game.player.pos = sb::Vec3{2.75f, 1.0f, 2.75f};
    game.player.prev_pos = game.player.pos;
    sb::game_set_noclip(game, false);
    CHECK(!game.noclip);
    CHECK(near3(game.player.pos, map.spawn_pos[0], map.spawn_pos[1], map.spawn_pos[2]));
    CHECK(!sb::world_player_overlaps(game.world, game.player.pos, config.player.half_extent));

    // Walking emits footsteps, and door motion emits slide and clunk cues.
    sb::GameState walk;
    CHECK(sb::game_start(walk, map, 3u, config, error));
    walk.player.pos = sb::Vec3{2.0f, 0.0f, 2.0f};
    walk.player.prev_pos = walk.player.pos;
    walk.player.yaw_degrees = 0.0f;
    int footsteps = 0;
    for (int i = 0; i < 45; ++i) {
        sb::PlayerInput move;
        move.move_forward = 1.0f;
        sb::game_tick(walk, move, config);
    }
    for (uint32_t seq = sb::sound_oldest_sequence(walk.sounds); seq < walk.sounds.written; ++seq) {
        const sb::SoundEvent* event = sb::sound_event_at(walk.sounds, seq);
        if (event != nullptr && event->cue == sb::SoundCue::Footstep) ++footsteps;
    }
    CHECK(footsteps >= 1);

    sb::RuntimeMap metal_map = map;
    sb::MapFootstepZone metal_zone;
    metal_zone.id = "test_metal_floor";
    metal_zone.min[0] = -10.0f; metal_zone.min[1] = -10.0f;
    metal_zone.max[0] = 10.0f; metal_zone.max[1] = 10.0f;
    metal_zone.surface = "metal";
    metal_zone.walk_radius = 9.0f;
    metal_zone.sprint_radius = 15.0f;
    metal_zone.crouch_radius = 3.5f;
    metal_map.footstep_zones.push_back(metal_zone);
    sb::GameState metal_walk;
    CHECK(sb::game_start(metal_walk, metal_map, 31u, config, error));
    metal_walk.player.pos = sb::Vec3{2.0f, 0.0f, 2.0f};
    metal_walk.player.prev_pos = metal_walk.player.pos;
    metal_walk.player.yaw_degrees = 0.0f;
    for (int i = 0; i < 45; ++i) {
        sb::PlayerInput move;
        move.move_forward = 1.0f;
        move.faster = true;
        sb::game_tick(metal_walk, move, config);
    }
    int metal_footsteps = 0;
    for (uint32_t seq = sb::sound_oldest_sequence(metal_walk.sounds); seq < metal_walk.sounds.written; ++seq) {
        const sb::SoundEvent* event = sb::sound_event_at(metal_walk.sounds, seq);
        if (event != nullptr && event->cue == sb::SoundCue::FootstepMetal) ++metal_footsteps;
    }
    CHECK(metal_footsteps >= 1);
    bool heard_metal_sprint = false;
    const uint32_t oldest_noise = metal_walk.noise_log.written > sb::kNoiseLogCapacity
        ? metal_walk.noise_log.written - sb::kNoiseLogCapacity : 0u;
    for (uint32_t seq = oldest_noise; seq < metal_walk.noise_log.written; ++seq) {
        const sb::NoiseEvent* noise = sb::noise_log_at(metal_walk.noise_log, seq);
        if (noise != nullptr && noise->kind == sb::NoiseKind::Sprint && near(noise->radius, 15.0f)) {
            heard_metal_sprint = true;
        }
    }
    CHECK(heard_metal_sprint);

    sb::GameState door_game;
    CHECK(sb::game_start(door_game, map, 5u, config, error));
    door_game.player.pos = sb::Vec3{2.2f, 0.0f, 2.0f};
    door_game.player.prev_pos = door_game.player.pos;
    door_game.player.yaw_degrees = 90.0f;
    sb::PlayerInput open;
    open.interact = true;
    sb::game_tick(door_game, open, config);
    int slides = 0;
    int clunks = 0;
    for (int i = 0; i < 90; ++i) {
        sb::PlayerInput idle;
        sb::game_tick(door_game, idle, config);
    }
    for (uint32_t seq = sb::sound_oldest_sequence(door_game.sounds); seq < door_game.sounds.written; ++seq) {
        const sb::SoundEvent* event = sb::sound_event_at(door_game.sounds, seq);
        if (event == nullptr) continue;
        if (event->cue == sb::SoundCue::DoorSlide) {
            ++slides;
            CHECK(event->spatial);
        }
        if (event->cue == sb::SoundCue::DoorClunk) {
            ++clunks;
            CHECK(event->spatial);
            CHECK(event->pos[1] > 0.5f);
        }
    }
    CHECK(slides == 1);
    CHECK(clunks == 1);

    // Failure freezes the simulation until retry; retry restores spawn and doors.
    door_game.failed = true;
    door_game.fail_count = 1;
    const int frozen_tick = door_game.tick_count;
    sb::PlayerInput retry;
    retry.move_forward = 1.0f;
    sb::game_tick(door_game, retry, config);
    CHECK(door_game.failed);
    CHECK(door_game.tick_count == frozen_tick);
    retry.retry = true;
    sb::game_tick(door_game, retry, config);
    CHECK(!door_game.failed);
    CHECK(door_game.tick_count == 0);
    CHECK(door_game.fail_count == 1);
    CHECK(near3(door_game.player.pos, map.spawn_pos[0], map.spawn_pos[1], map.spawn_pos[2]));
}

}  // namespace

int main() {
    test_launch_options();
    test_frame_schedule();
    test_utf8_paths();
    test_camera_basis();
    test_freecam();
    test_json();
    test_map_validation();
    test_map_exit_validation();
    test_cmesh();
    test_navigation_safety_limits();
    test_fixed_step_and_latch();
    test_rng();
    test_ray_box();
    test_world_raycast_and_movement();
    test_plan_editing_and_save_state();
    test_plan_smudge_and_pencil_audio();
    test_game_interaction_reload_and_random_walk();
    test_inventory_key_puzzle();
    test_multiple_enemies_and_pacing();
    test_enemy_awareness_and_stealth();
    test_items_battery_and_throwing();
    test_thrown_object_flight();
    test_flags_switches_triggers_and_nook_checks();
    test_phone_story_queue_and_enemy_wake();
    test_prologue_save_and_story_order();
    test_inventory_menu_and_settings_pages();
    test_game_scare_director();
    test_game_sequenced_scares();
    test_game_save_load_round_trip_and_rejection();
    test_atomic_file_concurrent_writes();
    test_accessibility_controls();
    test_settings_file_round_trip_and_corrupt();
    test_sound_queue_and_spatialization();
    test_menu_model();
    test_game_noclip_sounds_and_events();
    test_hiding_spots_and_notes();
    test_map_hiding_and_note_validation();
    test_cooked_authored_enemy_spawns();
    test_cooked_enemy_integration();
    test_cooked_map_save_load_round_trip();
    test_cooked_headless_smoke();
    std::printf("%d checks, %d failed, %d optional content tests skipped\n", g_checks, g_failures, g_skips);
    return g_failures == 0 ? 0 : 1;
}
