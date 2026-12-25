// Minimal self-contained test harness.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <initializer_list>
#include <string>
#include <system_error>
#include <vector>

#include "assets/cmesh.h"
#include "assets/json.h"
#include "assets/map.h"
#include "core/camera.h"
#include "core/launch_options.h"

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
  "views": [{"name": "v", "pos": [1, 1, 1], "yaw": 10, "pitch": -5, "flashlight": true, "ui": "overlay"}]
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
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
