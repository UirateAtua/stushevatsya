// Minimal self-contained test harness.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <string>
#include <system_error>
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
#include "game/sound.h"
#include "ui/menu.h"
#include "world/collision.h"
#include "world/world.h"

namespace {

int g_failures = 0;
int g_checks = 0;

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
    CHECK(!sb::json_parse("{\"a\": }", value, error));
    CHECK(!sb::json_parse("", value, error));
    CHECK(!sb::json_parse("{\"a\": 1} trailing", value, error));
    CHECK(sb::json_parse("{\"a\": 1} \n ", value, error));
    CHECK(!sb::json_parse(std::string(65u * 1024u * 1024u, ' '), value, error));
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
    "box_min": [0, 0, 0], "box_max": [1, 2, 0.1], "speed": 2.5, "tint": [1, 0.5, 0.25]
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
    CHECK(map.lights.size() == 1 && near(map.lights[0].radius, 5.0f));
    CHECK(map.views.size() == 1 && map.views[0].ui == sb::ViewUi::Overlay);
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
    CHECK(rejects_map_edit("\"radius\": 5", "\"radius\": 0"));
    CHECK(rejects_map_edit("\"intensity\": 1.5", "\"intensity\": -1"));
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
    CHECK(!parse_map("not json", map, error));
    CHECK(!parse_map("[]", map, error));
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

void test_world_raycast_and_movement() {
    sb::RuntimeMap map;
    std::string error;
    CHECK(play_map(map, error));

    sb::World world;
    CHECK(sb::world_init(map, world, error));
    CHECK(world.static_boxes.size() == 6);
    CHECK(world.doors.size() == 1);
    CHECK(near(sb::world_min_collider_thickness(world), 0.1f));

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
}

void test_menu_model() {
    sb::Settings settings = sb::settings_defaults();
    sb::MenuState menu;
    CHECK(menu.page == sb::MenuPage::Closed);
    sb::MenuInput input;

    sb::menu_open(menu);
    CHECK(menu.page == sb::MenuPage::Main && menu.main_index == 0);
    input = sb::MenuInput{};
    input.down = true;
    sb::MenuResult result = sb::menu_handle(menu, input, settings);
    CHECK(result.click && menu.main_index == 1);
    input = sb::MenuInput{};
    input.confirm = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.click && menu.page == sb::MenuPage::Settings && menu.settings_index == 0);

    // Volume step, clamp and click.
    menu.settings_index = static_cast<int>(sb::SettingsRow::Volume);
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

    // Mute toggle by confirm.
    menu.settings_index = static_cast<int>(sb::SettingsRow::Mute);
    input = sb::MenuInput{};
    input.confirm = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.changed && settings.muted);

    // Discrete row values and clamps.
    menu.settings_index = static_cast<int>(sb::SettingsRow::Fov);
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

    menu.settings_index = static_cast<int>(sb::SettingsRow::Sensitivity);
    input = sb::MenuInput{};
    input.left = true;
    sb::menu_handle(menu, input, settings);
    CHECK(near(settings.mouse_sensitivity, 0.11f));

    menu.settings_index = static_cast<int>(sb::SettingsRow::InvertY);
    input = sb::MenuInput{};
    input.right = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.changed && settings.invert_y);

    menu.settings_index = static_cast<int>(sb::SettingsRow::Fullscreen);
    input = sb::MenuInput{};
    input.confirm = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.changed && !settings.fullscreen);
    menu.settings_index = static_cast<int>(sb::SettingsRow::FourThree);
    input = sb::MenuInput{};
    input.confirm = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.changed && settings.four_three_mode);
    menu.settings_index = static_cast<int>(sb::SettingsRow::VertexSnap);
    input = sb::MenuInput{};
    input.left = true;
    sb::menu_handle(menu, input, settings);
    CHECK(near(settings.vertex_snap_amount, 0.9f));

    // Back row returns to main; Esc in main resumes.
    menu.settings_index = static_cast<int>(sb::SettingsRow::Back);
    input = sb::MenuInput{};
    input.confirm = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(menu.page == sb::MenuPage::Main);
    input = sb::MenuInput{};
    input.back = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.resumed && menu.page == sb::MenuPage::Closed);
    CHECK(!result.quit);

    // Back from settings goes to main, not to the game.
    sb::menu_open(menu);
    input = sb::MenuInput{};
    input.down = true;
    sb::menu_handle(menu, input, settings);
    input = sb::MenuInput{};
    input.confirm = true;
    sb::menu_handle(menu, input, settings);
    CHECK(menu.page == sb::MenuPage::Settings);
    input = sb::MenuInput{};
    input.back = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(menu.page == sb::MenuPage::Main && !result.resumed);

    // Controls page opens from main and returns on confirm/back.
    sb::menu_open(menu);
    input = sb::MenuInput{};
    input.down = true;
    sb::menu_handle(menu, input, settings);
    input = sb::MenuInput{};
    input.down = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.click && menu.main_index == 2);
    input = sb::MenuInput{};
    input.confirm = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.click && menu.page == sb::MenuPage::Controls);
    input = sb::MenuInput{};
    input.back = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.click && menu.page == sb::MenuPage::Main && !result.resumed);

    // Title menu: first item is Start Game, Esc does not dismiss it, and
    // returning from Settings keeps the title-menu mode.
    sb::menu_open(menu, true);
    CHECK(menu.page == sb::MenuPage::Main && menu.title_screen && menu.main_index == 0);
    input = sb::MenuInput{};
    input.back = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(menu.page == sb::MenuPage::Main && !result.resumed && !result.click);
    input = sb::MenuInput{};
    input.confirm = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.resumed && menu.page == sb::MenuPage::Closed);
    sb::menu_open(menu, true);
    input = sb::MenuInput{};
    input.down = true;
    sb::menu_handle(menu, input, settings);
    input = sb::MenuInput{};
    input.confirm = true;
    sb::menu_handle(menu, input, settings);
    CHECK(menu.page == sb::MenuPage::Settings);
    input = sb::MenuInput{};
    input.back = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(menu.page == sb::MenuPage::Main && menu.title_screen && !result.resumed);

    // Quit item.
    sb::menu_open(menu);
    for (int i = 0; i < 3; ++i) {
        input = sb::MenuInput{};
        input.down = true;
        sb::menu_handle(menu, input, settings);
    }
    CHECK(menu.main_index == 3);
    input = sb::MenuInput{};
    input.confirm = true;
    result = sb::menu_handle(menu, input, settings);
    CHECK(result.quit && menu.page == sb::MenuPage::Closed);
}

void test_settings_file_round_trip_and_corrupt() {
    std::string error;
    sb::Settings defaults = sb::settings_defaults();
    CHECK(sb::settings_validate(defaults, error));
    CHECK(error.empty());

    std::string text;
    CHECK(sb::settings_to_json(defaults, text, error));
    CHECK(text.find("\"version\": 1") != std::string::npos);
    sb::Settings parsed;
    CHECK(sb::settings_from_json(text, parsed, error));
    CHECK(near(parsed.master_volume, defaults.master_volume));
    CHECK(near(parsed.mouse_sensitivity, defaults.mouse_sensitivity));
    CHECK(near(parsed.fov_degrees, defaults.fov_degrees));
    CHECK(near(parsed.brightness, defaults.brightness));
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
    CHECK(!parsed.fullscreen && !parsed.vsync && !parsed.head_bob);
    CHECK(near(parsed.vertex_snap_amount, 0.4f));
    CHECK(parsed.four_three_mode);

    // Unknown version, malformed JSON, missing fields and out-of-range values fail.
    std::string bad = text;
    bad.replace(bad.find("\"version\": 1"), std::string("\"version\": 1").size(), "\"version\": 2");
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
    CHECK(sb::settings_validate(custom, error));
    sb::Settings invalid = defaults;
    invalid.master_volume = 1.2f;
    CHECK(!sb::settings_validate(invalid, error));
    CHECK(!sb::settings_to_json(invalid, text, error));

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
    std::filesystem::remove_all(dir, ignored);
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
    test_cmesh();
    test_fixed_step_and_latch();
    test_rng();
    test_ray_box();
    test_world_raycast_and_movement();
    test_game_interaction_reload_and_random_walk();
    test_settings_file_round_trip_and_corrupt();
    test_sound_queue_and_spatialization();
    test_menu_model();
    test_game_noclip_sounds_and_events();
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
