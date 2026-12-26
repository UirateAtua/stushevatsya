#pragma once

#include <map>
#include <string>
#include <vector>

namespace sb {

struct MapPart {
    std::string texture;  // relative to the assets root, forward slashes
    std::string mesh;     // relative to the assets root, forward slashes
};

struct MapChunk {
    std::string id;
    float bounds_min[3] = {0.0f, 0.0f, 0.0f};
    float bounds_max[3] = {0.0f, 0.0f, 0.0f};
    std::vector<MapPart> parts;
};

struct MapCollider {
    std::string id;
    float min[3] = {0.0f, 0.0f, 0.0f};
    float max[3] = {0.0f, 0.0f, 0.0f};
    std::string kind;
};

struct MapDoor {
    std::string id;
    std::vector<MapPart> parts;
    float closed_pos[3] = {0.0f, 0.0f, 0.0f};
    float open_pos[3] = {0.0f, 0.0f, 0.0f};
    float box_min[3] = {0.0f, 0.0f, 0.0f};
    float box_max[3] = {0.0f, 0.0f, 0.0f};
    float speed = 0.0f;
    float tint[3] = {1.0f, 1.0f, 1.0f};
};

struct MapLight {
    float pos[3] = {0.0f, 0.0f, 0.0f};
    float color[3] = {0.0f, 0.0f, 0.0f};
    float radius = 0.0f;
    float intensity = 0.0f;
};

enum class ViewUi { None, Menu, Overlay };

struct MapView {
    std::string name;
    float pos[3] = {0.0f, 0.0f, 0.0f};
    float yaw = 0.0f;
    float pitch = 0.0f;
    bool flashlight = false;
    ViewUi ui = ViewUi::None;
};

struct RuntimeMap {
    std::string name;
    std::string title;  // may be empty; main falls back to name
    float ambient[3] = {0.0f, 0.0f, 0.0f};
    float spawn_pos[3] = {0.0f, 0.0f, 0.0f};
    float spawn_yaw_degrees = 0.0f;
    float fog_color[3] = {0.0f, 0.0f, 0.0f};
    float fog_start = 0.0f;
    float fog_end = 1.0f;
    std::vector<MapChunk> chunks;
    std::vector<MapCollider> colliders;
    std::vector<MapDoor> doors;
    std::vector<MapLight> lights;
    std::vector<MapView> views;
    std::map<std::string, std::string> strings;  // UI text lives in map data
};

const char* view_ui_name(ViewUi ui);

bool parse_runtime_map(const std::string& json_text, RuntimeMap& out, std::string& error);
bool load_runtime_map(const std::string& path, RuntimeMap& out, std::string& error);
const MapView* find_view(const RuntimeMap& map, const std::string& name);
const std::string* map_string(const RuntimeMap& map, const char* key);

}  // namespace sb
