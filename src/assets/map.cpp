#include "assets/map.h"
#include "game/sound.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <sstream>
#include <utility>

#include "assets/json.h"

namespace sb {
namespace {

bool get_member(const JsonValue& object, const char* key, const char* context, const JsonValue*& out,
                std::string& error) {
    out = object.member(key);
    if (out == nullptr) {
        error = std::string(context) + ": missing " + key;
        return false;
    }
    return true;
}

constexpr double kMaxMapScalarMagnitude = 1000000.0;

bool read_number(const JsonValue& value, const char* what, double& out, std::string& error) {
    if (!value.is_number() || !std::isfinite(value.number) ||
        std::abs(value.number) > kMaxMapScalarMagnitude) {
        error = std::string(what) + " must be finite and within +/-1,000,000";
        return false;
    }
    out = value.number;
    return true;
}

bool read_float(const JsonValue& value, const char* what, float& out, std::string& error) {
    double number = 0.0;
    if (!read_number(value, what, number, error)) return false;
    out = static_cast<float>(number);
    if (!std::isfinite(out)) {
        error = std::string(what) + " is outside the supported float range";
        return false;
    }
    return true;
}

bool get_number(const JsonValue& object, const char* key, bool required, double fallback, double& out,
                const std::string& context, std::string& error) {
    const JsonValue* value = object.member(key);
    if (value == nullptr) {
        if (required) {
            error = context + ": missing " + key;
            return false;
        }
        out = fallback;
        return true;
    }
    return read_number(*value, (context + "." + key).c_str(), out, error);
}

bool get_string(const JsonValue& object, const char* key, bool required, const std::string& fallback,
                std::string& out, const std::string& context, std::string& error) {
    const JsonValue* value = object.member(key);
    if (value == nullptr) {
        if (required) {
            error = context + ": missing " + key;
            return false;
        }
        out = fallback;
        return true;
    }
    if (!value->is_string()) {
        error = context + "." + key + " must be a string";
        return false;
    }
    out = value->text;
    return true;
}

bool get_bool(const JsonValue& object, const char* key, bool required, bool fallback, bool& out,
              const std::string& context, std::string& error) {
    const JsonValue* value = object.member(key);
    if (value == nullptr) {
        if (required) {
            error = context + ": missing " + key;
            return false;
        }
        out = fallback;
        return true;
    }
    if (!value->is_bool()) {
        error = context + "." + key + " must be true or false";
        return false;
    }
    out = value->boolean;
    return true;
}

bool get_vec3(const JsonValue& object, const char* key, bool required, const float fallback[3], float out[3],
              const std::string& context, std::string& error) {
    const JsonValue* value = object.member(key);
    if (value == nullptr) {
        if (required) {
            error = context + ": missing " + key;
            return false;
        }
        for (int i = 0; i < 3; ++i) out[i] = fallback[i];
        return true;
    }
    if (!value->is_array() || value->items.size() != 3) {
        error = context + "." + key + " must be an array of 3 numbers";
        return false;
    }
    for (int i = 0; i < 3; ++i) {
        if (!read_float(value->items[static_cast<std::size_t>(i)],
                        (context + "." + key + "[" + std::to_string(i) + "]").c_str(), out[i], error)) {
            return false;
        }
    }
    return true;
}

bool safe_level_identifier(const std::string& value) {
    if (value.empty() || value.size() > 64u) return false;
    return std::all_of(value.begin(), value.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '_' || c == '-';
    });
}

bool valid_asset_path(const std::string& path, const char* extension, std::string& error) {
    if (path.empty()) {
        error = "asset path is empty";
        return false;
    }
    if (path.find('\\') != std::string::npos) {
        error = "asset path must use forward slashes: " + path;
        return false;
    }
    if (path.front() == '/') {
        error = "asset path must be relative: " + path;
        return false;
    }
    if (path.find(':') != std::string::npos) {
        error = "asset path must not contain a drive prefix: " + path;
        return false;
    }
    std::size_t start = 0;
    while (start <= path.size()) {
        const std::size_t slash = path.find('/', start);
        const std::size_t end = slash == std::string::npos ? path.size() : slash;
        const std::string part = path.substr(start, end - start);
        if (part.empty() || part == "." || part == "..") {
            error = "asset path has an invalid component: " + path;
            return false;
        }
        if (slash == std::string::npos) break;
        start = slash + 1;
    }
    const std::size_t ext_length = std::strlen(extension);
    if (path.size() <= ext_length || path.compare(path.size() - ext_length, ext_length, extension) != 0) {
        error = "asset path must end in " + std::string(extension) + ": " + path;
        return false;
    }
    return true;
}

bool parse_part(const JsonValue& value, const std::string& context, MapPart& out, std::string& error) {
    if (!value.is_object()) {
        error = context + " must be an object";
        return false;
    }
    std::string texture;
    std::string mesh;
    if (!get_string(value, "texture", true, "", texture, context, error) ||
        !get_string(value, "mesh", true, "", mesh, context, error)) {
        return false;
    }
    if (!valid_asset_path(texture, ".png", error) || !valid_asset_path(mesh, ".cmesh", error)) return false;
    out.texture = std::move(texture);
    out.mesh = std::move(mesh);
    return true;
}

bool parse_parts(const JsonValue& object, const std::string& context, std::vector<MapPart>& out,
                 std::string& error) {
    const JsonValue* parts = nullptr;
    if (!get_member(object, "parts", context.c_str(), parts, error)) return false;
    if (!parts->is_array() || parts->items.empty()) {
        error = context + ".parts must be a non-empty array";
        return false;
    }
    out.clear();
    for (std::size_t i = 0; i < parts->items.size(); ++i) {
        MapPart part;
        if (!parse_part(parts->items[i], context + ".parts[" + std::to_string(i) + "]", part, error)) {
            return false;
        }
        out.push_back(std::move(part));
    }
    return true;
}

bool check_bounds(const float min[3], const float max[3], const std::string& context, std::string& error) {
    for (int i = 0; i < 3; ++i) {
        if (min[i] > max[i]) {
            error = context + ": bounds min is greater than max";
            return false;
        }
    }
    return true;
}

bool check_duplicate(const std::string& id, const std::vector<std::string>& seen, const std::string& what,
                     std::string& error) {
    for (const std::string& previous : seen) {
        if (previous == id) {
            error = "duplicate " + what + " id: " + id;
            return false;
        }
    }
    return true;
}

bool parse_chunk(const JsonValue& value, std::size_t index, MapChunk& out, std::string& error) {
    const std::string context = "chunks[" + std::to_string(index) + "]";
    if (!value.is_object()) {
        error = context + " must be an object";
        return false;
    }
    if (!get_string(value, "id", true, "", out.id, context, error) || out.id.empty()) {
        if (error.empty()) error = context + ".id must not be empty";
        return false;
    }
    const float zero[3] = {0.0f, 0.0f, 0.0f};
    if (!get_vec3(value, "bounds_min", true, zero, out.bounds_min, context, error) ||
        !get_vec3(value, "bounds_max", true, zero, out.bounds_max, context, error)) {
        return false;
    }
    if (!check_bounds(out.bounds_min, out.bounds_max, context, error)) return false;
    return parse_parts(value, context, out.parts, error);
}

bool parse_collider(const JsonValue& value, std::size_t index, MapCollider& out, std::string& error) {
    const std::string context = "colliders[" + std::to_string(index) + "]";
    if (!value.is_object()) {
        error = context + " must be an object";
        return false;
    }
    if (!get_string(value, "id", true, "", out.id, context, error) || out.id.empty()) {
        if (error.empty()) error = context + ".id must not be empty";
        return false;
    }
    const float zero[3] = {0.0f, 0.0f, 0.0f};
    if (!get_vec3(value, "min", true, zero, out.min, context, error) ||
        !get_vec3(value, "max", true, zero, out.max, context, error) ||
        !get_string(value, "kind", true, "", out.kind, context, error)) {
        return false;
    }
    if (out.kind.empty()) {
        error = context + ".kind must not be empty";
        return false;
    }
    return check_bounds(out.min, out.max, context, error);
}

bool parse_door(const JsonValue& value, std::size_t index, MapDoor& out, std::string& error) {
    const std::string context = "doors[" + std::to_string(index) + "]";
    if (!value.is_object()) {
        error = context + " must be an object";
        return false;
    }
    if (!get_string(value, "id", true, "", out.id, context, error) || out.id.empty()) {
        if (error.empty()) error = context + ".id must not be empty";
        return false;
    }
    if (!get_string(value, "required_item", false, "", out.required_item, context, error) ||
        !get_string(value, "required_flag", false, "", out.required_flag, context, error)) {
        return false;
    }
    if (!parse_parts(value, context, out.parts, error)) return false;
    const float zero[3] = {0.0f, 0.0f, 0.0f};
    if (!get_vec3(value, "closed_pos", true, zero, out.closed_pos, context, error) ||
        !get_vec3(value, "open_pos", true, zero, out.open_pos, context, error) ||
        !get_vec3(value, "box_min", true, zero, out.box_min, context, error) ||
        !get_vec3(value, "box_max", true, zero, out.box_max, context, error)) {
        return false;
    }
    if (!check_bounds(out.box_min, out.box_max, context, error)) return false;
    double speed = 0.0;
    if (!get_number(value, "speed", true, 0.0, speed, context, error)) return false;
    if (speed <= 0.0) {
        error = context + ".speed must be positive";
        return false;
    }
    out.speed = static_cast<float>(speed);
    const JsonValue* tint = nullptr;
    if (!get_member(value, "tint", context.c_str(), tint, error)) return false;
    if (!tint->is_array() || tint->items.size() != 3) {
        error = context + ".tint must be an array of 3 numbers";
        return false;
    }
    for (int i = 0; i < 3; ++i) {
        if (!read_float(tint->items[static_cast<std::size_t>(i)],
                        (context + ".tint[" + std::to_string(i) + "]").c_str(), out.tint[i], error)) {
            return false;
        }
        if (out.tint[i] < 0.0f || out.tint[i] > 8.0f) {
            error = context + ".tint components must be in 0..8";
            return false;
        }
    }
    return true;
}

bool parse_plan_room(const JsonValue& value, std::size_t index, MapPlanRoom& out,
                      std::string& error) {
    const std::string context = "plan_rooms[" + std::to_string(index) + "]";
    if (!value.is_object() || !get_string(value, "id", true, "", out.id, context, error)) {
        if (error.empty()) error = context + " must be an object";
        return false;
    }
    if (!safe_level_identifier(out.id)) {
        error = context + ".id must be a safe identifier";
        return false;
    }
    const JsonValue* rect = value.member("rect");
    if (rect == nullptr || !rect->is_array() || rect->items.size() != 4u) {
        error = context + ".rect must be [x0, z0, x1, z1]";
        return false;
    }
    for (std::size_t i = 0; i < 4u; ++i) {
        if (!read_float(rect->items[i], (context + ".rect[" + std::to_string(i) + "]").c_str(),
                        out.rect[i], error)) return false;
    }
    for (float coordinate : out.rect) {
        if (std::fabs(coordinate * 2.0f - std::round(coordinate * 2.0f)) > 1e-4f) {
            error = context + ".rect coordinates must align to the 0.5 m grid";
            return false;
        }
    }
    if (!(out.rect[0] < out.rect[2] && out.rect[1] < out.rect[3]) ||
        out.rect[2] - out.rect[0] > 24.0f || out.rect[3] - out.rect[1] > 24.0f) {
        error = context + ".rect must have positive dimensions no larger than 24 m";
        return false;
    }
    return true;
}

bool parse_draft_wall(const JsonValue& value, std::size_t index, MapDraftWall& out,
                      std::string& error) {
    const std::string context = "draft_walls[" + std::to_string(index) + "]";
    if (!value.is_object()) {
        error = context + " must be an object";
        return false;
    }
    if (!get_string(value, "id", true, "", out.id, context, error) ||
        !get_string(value, "kind", true, "", out.kind, context, error) ||
        !get_string(value, "pair", false, "", out.pair, context, error) ||
        !get_string(value, "requires_flag", false, "", out.requires_flag, context, error) ||
        !get_string(value, "drawn_flag", false, "", out.drawn_flag, context, error) ||
        !get_string(value, "erased_flag", false, "", out.erased_flag, context, error) ||
        !get_bool(value, "drawn", true, false, out.drawn, context, error) ||
        !get_bool(value, "set", false, false, out.set, context, error)) return false;
    if (!safe_level_identifier(out.id)) {
        error = context + ".id must be a safe identifier";
        return false;
    }
    if (out.kind != "pencil" && out.kind != "ink" && out.kind != "record") {
        error = context + ".kind must be pencil, ink or record";
        return false;
    }
    for (const std::string* flag : {&out.pair, &out.requires_flag, &out.drawn_flag, &out.erased_flag}) {
        if (!flag->empty() && !safe_level_identifier(*flag)) {
            error = context + " contains an invalid pair or flag identifier";
            return false;
        }
    }
    if (out.pair == out.id) {
        error = context + ".pair cannot refer to itself";
        return false;
    }
    if (out.set && (out.kind != "pencil" || !out.drawn)) {
        error = context + ".set is only valid on an initially drawn pencil wall";
        return false;
    }
    if ((out.kind == "ink" || out.kind == "record") && out.requires_flag.empty()) {
        error = context + ".requires_flag is required for ink walls and record strokes";
        return false;
    }
    if (!out.drawn_flag.empty() && out.drawn_flag == out.erased_flag) {
        error = context + " drawn_flag and erased_flag must be different";
        return false;
    }
    if (out.kind == "record") {
        const JsonValue* parts = value.member("parts");
        if (parts != nullptr && (!parts->is_array() || !parts->items.empty())) {
            error = context + ".record strokes must not have mesh parts";
            return false;
        }
    } else if (!parse_parts(value, context, out.parts, error)) {
        return false;
    }
    const float zero[3] = {0.0f, 0.0f, 0.0f};
    if (!get_vec3(value, "box_min", true, zero, out.box_min, context, error) ||
        !get_vec3(value, "box_max", true, zero, out.box_max, context, error) ||
        !check_bounds(out.box_min, out.box_max, context, error)) return false;
    for (int axis = 0; axis < 3; ++axis) {
        if (out.box_min[axis] >= out.box_max[axis]) {
            error = context + " bounds must have positive size";
            return false;
        }
    }
    const float dx = out.box_max[0] - out.box_min[0];
    const float dz = out.box_max[2] - out.box_min[2];
    const bool thin_x = std::fabs(dx - 0.5f) <= 1e-4f;
    const bool thin_z = std::fabs(dz - 0.5f) <= 1e-4f;
    if (thin_x == thin_z) {
        error = context + " must be exactly 0.5 m thick on one horizontal axis only";
        return false;
    }
    for (float coordinate : {out.box_min[0], out.box_min[2], out.box_max[0], out.box_max[2]}) {
        if (std::fabs(coordinate * 2.0f - std::round(coordinate * 2.0f)) > 1e-4f) {
            error = context + " horizontal bounds must align to the 0.5 m grid";
            return false;
        }
    }
    if (std::fabs(out.box_min[1]) > 1e-4f || out.box_max[1] <= 0.5f || out.box_max[1] > 8.0f) {
        error = context + " vertical bounds must start at floor level and have height in (0.5, 8]";
        return false;
    }
    const JsonValue* tint = value.member("tint");
    if (tint == nullptr || !tint->is_array() || tint->items.size() != 3u) {
        error = context + ".tint must be an array of 3 numbers";
        return false;
    }
    for (int i = 0; i < 3; ++i) {
        if (!read_float(tint->items[static_cast<std::size_t>(i)],
                        (context + ".tint[" + std::to_string(i) + "]").c_str(),
                        out.tint[i], error)) return false;
        if (out.tint[i] < 0.0f || out.tint[i] > 8.0f) {
            error = context + ".tint components must be in 0..8";
            return false;
        }
    }
    const JsonValue* rooms = value.member("rooms");
    const std::size_t minimum_rooms = out.kind == "record" ? 0u : 1u;
    if (rooms == nullptr || !rooms->is_array() ||
        rooms->items.size() < minimum_rooms || rooms->items.size() > 2u) {
        error = context + ".rooms must contain zero to two ids for record strokes, or one to two ids for wall slots";
        return false;
    }
    for (const JsonValue& room : rooms->items) {
        if (!room.is_string() || !safe_level_identifier(room.text)) {
            error = context + ".rooms entries must be safe room identifiers";
            return false;
        }
        if (std::find(out.rooms.begin(), out.rooms.end(), room.text) != out.rooms.end()) {
            error = context + ".rooms contains a duplicate room id";
            return false;
        }
        out.rooms.push_back(room.text);
    }
    return true;
}

bool parse_pickup(const JsonValue& value, std::size_t index, MapPickup& out, std::string& error) {
    const std::string context = "pickups[" + std::to_string(index) + "]";
    if (!value.is_object()) {
        error = context + " must be an object";
        return false;
    }
    if (!get_string(value, "id", true, "", out.id, context, error) || out.id.empty()) {
        if (error.empty()) error = context + ".id must not be empty";
        return false;
    }
    if (!get_string(value, "label", true, "", out.label, context, error) || out.label.empty()) {
        if (error.empty()) error = context + ".label must not be empty";
        return false;
    }
    if (!get_string(value, "kind", false, "key", out.kind, context, error)) return false;
    if (!get_string(value, "sets_flag", false, "", out.sets_flag, context, error)) return false;
    if (out.kind == "switch" && out.sets_flag.empty()) {
        error = context + ".sets_flag is required for a switch";
        return false;
    }
    if (out.kind != "key" && out.kind != "battery" && out.kind != "throwable" && out.kind != "flashlight" &&
        out.kind != "note" && out.kind != "switch") {
        error = context + ".kind is not a supported item kind";
        return false;
    }
    if (!get_string(value, "text", false, "", out.text, context, error)) return false;
    if (out.kind == "note") {
        if (out.text.empty()) {
            error = context + ".text is required for a note pickup";
            return false;
        }
        if (out.text.size() > 600u) {
            error = context + ".text must be at most 600 bytes";
            return false;
        }
    } else if (!out.text.empty()) {
        error = context + ".text is only allowed on note pickups";
        return false;
    }
    const float zero[3] = {0.0f, 0.0f, 0.0f};
    if (!get_vec3(value, "pos", true, zero, out.pos, context, error) ||
        !get_vec3(value, "bounds_min", true, zero, out.bounds_min, context, error) ||
        !get_vec3(value, "bounds_max", true, zero, out.bounds_max, context, error)) {
        return false;
    }
    if (!check_bounds(out.bounds_min, out.bounds_max, context, error)) return false;
    for (int axis = 0; axis < 3; ++axis) {
        if (out.bounds_min[axis] == out.bounds_max[axis]) {
            error = context + " interaction bounds must have positive volume";
            return false;
        }
    }
    if (!parse_parts(value, context, out.parts, error)) return false;
    const JsonValue* tint = nullptr;
    if (!get_member(value, "tint", context.c_str(), tint, error)) return false;
    if (!tint->is_array() || tint->items.size() != 3) {
        error = context + ".tint must be an array of 3 numbers";
        return false;
    }
    for (int axis = 0; axis < 3; ++axis) {
        if (!read_float(tint->items[static_cast<std::size_t>(axis)],
                        (context + ".tint[" + std::to_string(axis) + "]").c_str(), out.tint[axis], error)) {
            return false;
        }
        if (out.tint[axis] < 0.0f || out.tint[axis] > 8.0f) {
            error = context + ".tint components must be in 0..8";
            return false;
        }
    }
    return true;
}

bool parse_hiding_spot(const JsonValue& value, std::size_t index, MapHidingSpot& out, std::string& error) {
    const std::string context = "hiding_spots[" + std::to_string(index) + "]";
    if (!value.is_object()) {
        error = context + " must be an object";
        return false;
    }
    if (!get_string(value, "id", true, "", out.id, context, error) || out.id.empty()) {
        if (error.empty()) error = context + ".id must not be empty";
        return false;
    }
    if (!get_string(value, "label", true, "", out.label, context, error) || out.label.empty()) {
        if (error.empty()) error = context + ".label must not be empty";
        return false;
    }
    const float zero[3] = {0.0f, 0.0f, 0.0f};
    if (!get_vec3(value, "pos", true, zero, out.pos, context, error) ||
        !get_vec3(value, "hide_pos", true, zero, out.hide_pos, context, error) ||
        !get_vec3(value, "bounds_min", true, zero, out.bounds_min, context, error) ||
        !get_vec3(value, "bounds_max", true, zero, out.bounds_max, context, error)) {
        return false;
    }
    if (std::fabs(out.pos[1]) > 1e-4f || std::fabs(out.hide_pos[1]) > 1e-4f) {
        error = context + " positions must sit on the floor level (y = 0)";
        return false;
    }
    if (!check_bounds(out.bounds_min, out.bounds_max, context, error)) return false;
    for (int axis = 0; axis < 3; ++axis) {
        if (out.bounds_min[axis] >= out.bounds_max[axis]) {
            error = context + " interaction bounds must have positive volume";
            return false;
        }
    }
    struct Field {
        const char* name;
        float* target;
        float min_value;
        float max_value;
    };
    Field fields[] = {
        {"hide_yaw_degrees", &out.hide_yaw_degrees, -360.0f, 360.0f},
        {"eye_height", &out.eye_height, 0.2f, 1.8f},
        {"yaw_limit_degrees", &out.yaw_limit_degrees, 1.0f, 89.0f},
        {"pitch_limit_degrees", &out.pitch_limit_degrees, 1.0f, 89.0f},
    };
    for (const Field& field : fields) {
        double number = 0.0;
        if (!get_number(value, field.name, false, static_cast<double>(*field.target), number, context, error)) {
            return false;
        }
        if (!(number >= static_cast<double>(field.min_value) && number <= static_cast<double>(field.max_value))) {
            error = context + "." + field.name + " is out of range";
            return false;
        }
        *field.target = static_cast<float>(number);
    }
    return true;
}

bool parse_light(const JsonValue& value, std::size_t index, MapLight& out, std::string& error) {
    const std::string context = "lights[" + std::to_string(index) + "]";
    if (!value.is_object()) {
        error = context + " must be an object";
        return false;
    }
    const float zero[3] = {0.0f, 0.0f, 0.0f};
    if (!get_vec3(value, "pos", true, zero, out.pos, context, error) ||
        !get_vec3(value, "color", true, zero, out.color, context, error)) {
        return false;
    }
    for (int i = 0; i < 3; ++i) {
        if (out.color[i] < 0.0f) {
            error = context + ".color must not be negative";
            return false;
        }
    }
    double radius = 0.0;
    double intensity = 0.0;
    if (!get_number(value, "radius", true, 0.0, radius, context, error) ||
        !get_number(value, "intensity", true, 0.0, intensity, context, error)) {
        return false;
    }
    if (radius <= 0.0) {
        error = context + ".radius must be positive";
        return false;
    }
    if (intensity < 0.0) {
        error = context + ".intensity must not be negative";
        return false;
    }
    out.radius = static_cast<float>(radius);
    out.intensity = static_cast<float>(intensity);
    return true;
}

bool parse_enemy(const JsonValue& value, MapEnemy& out, std::string& error, bool require_id = false) {
    if (!value.is_object()) {
        error = "enemy entry must be an object";
        return false;
    }
    if (!get_string(value, "id", require_id, "enemy", out.id, "enemy", error) ||
        !get_string(value, "archetype", false, "stalker", out.archetype, "enemy", error) ||
        !get_string(value, "wake_flag", false, "", out.wake_flag, "enemy", error)) return false;
    if (out.archetype != "stalker" && out.archetype != "crawler" && out.archetype != "heavy") {
        error = "enemy.archetype must be stalker, crawler or heavy";
        return false;
    }
    const JsonValue* spawn = value.member("spawn");
    if (spawn == nullptr) {
        error = "map.enemy: missing spawn";
        return false;
    }
    if (!spawn->is_object()) {
        error = "map.enemy.spawn must be an object";
        return false;
    }
    const float zero[3] = {0.0f, 0.0f, 0.0f};
    if (!get_vec3(*spawn, "pos", true, zero, out.spawn_pos, "enemy.spawn", error)) return false;
    double yaw = 0.0;
    if (!get_number(*spawn, "yaw_degrees", false, 0.0, yaw, "enemy.spawn", error)) return false;
    out.spawn_yaw_degrees = static_cast<float>(yaw);

    const JsonValue* patrol = value.member("patrol");
    if (patrol == nullptr) {
        error = "map.enemy: missing patrol";
        return false;
    }
    if (!patrol->is_array() || patrol->items.empty()) {
        error = "map.enemy.patrol must be a non-empty array";
        return false;
    }
    out.patrol.clear();
    for (std::size_t i = 0; i < patrol->items.size(); ++i) {
        const JsonValue& item = patrol->items[i];
        const std::string context = "enemy.patrol[" + std::to_string(i) + "]";
        if (!item.is_object()) {
            error = context + " must be an object";
            return false;
        }
        const JsonValue* pos = item.member("pos");
        if (pos == nullptr) {
            error = context + ": missing pos";
            return false;
        }
        if (!pos->is_array() || pos->items.size() != 2) {
            error = context + ".pos must be an array of 2 numbers";
            return false;
        }
        MapEnemyPoint point;
        for (int axis = 0; axis < 2; ++axis) {
            const JsonValue& coordinate = pos->items[static_cast<std::size_t>(axis)];
            if (!read_float(coordinate, (context + ".pos[" + std::to_string(axis) + "]").c_str(),
                            point.pos[axis], error)) {
                return false;
            }
        }
        double wait = 0.0;
        if (!get_number(item, "wait", false, 0.0, wait, context, error)) return false;
        if (wait < 0.0) {
            error = context + ".wait must not be negative";
            return false;
        }
        point.wait = static_cast<float>(wait);
        out.patrol.push_back(point);
    }
    const JsonValue* tuning = value.member("tuning");
    out.tuning.clear();
    if (tuning != nullptr) {
        if (!tuning->is_object()) {
            error = "map.enemy.tuning must be an object";
            return false;
        }
        for (std::size_t i = 0; i < tuning->items.size(); ++i) {
            const std::string& name = tuning->keys[i];
            float number = 0.0f;
            if (!read_float(tuning->items[i], ("enemy.tuning." + name).c_str(), number, error)) return false;
            if (!(number > 0.0f) || number > 1000.0f) {
                error = "map.enemy.tuning." + name + " is out of range";
                return false;
            }
            out.tuning[name] = number;
        }
    }
    return true;
}

bool parse_exit(const JsonValue& value, std::size_t index, MapExit& out, std::string& error) {
    const std::string context = "exits[" + std::to_string(index) + "]";
    if (!value.is_object()) {
        error = context + " must be an object";
        return false;
    }
    const float zero[3] = {0.0f, 0.0f, 0.0f};
    if (!get_string(value, "id", true, "", out.id, context, error) ||
        !get_string(value, "destination", true, "", out.destination, context, error) ||
        !get_vec3(value, "min", true, zero, out.min, context, error) ||
        !get_vec3(value, "max", true, zero, out.max, context, error) ||
        !check_bounds(out.min, out.max, context, error)) return false;
    if (!safe_level_identifier(out.id) || !safe_level_identifier(out.destination)) {
        error = context + " id and destination must be safe level identifiers";
        return false;
    }
    return true;
}

bool parse_trigger(const JsonValue& value, std::size_t index, MapTrigger& out, std::string& error) {
    const std::string context = "triggers[" + std::to_string(index) + "]";
    if (!value.is_object()) {
        error = context + " must be an object";
        return false;
    }
    const float zero[3] = {0.0f, 0.0f, 0.0f};
    double radius = 0.0;
    double line_seconds = 3.0;
    if (!get_string(value, "id", true, "", out.id, context, error) ||
        !get_string(value, "requires_item", false, "", out.requires_item, context, error) ||
        !get_string(value, "requires_flag", false, "", out.requires_flag, context, error) ||
        !get_string(value, "sets_flag", false, "", out.sets_flag, context, error) ||
        !get_string(value, "message_key", false, "", out.message_key, context, error) ||
        !get_string(value, "sound", false, "", out.sound, context, error) ||
        !get_vec3(value, "min", true, zero, out.min, context, error) ||
        !get_vec3(value, "max", true, zero, out.max, context, error) ||
        !get_number(value, "noise_radius", false, 0.0, radius, context, error) ||
        !get_number(value, "line_seconds", false, 3.0, line_seconds, context, error) ||
        !get_bool(value, "checkpoint", false, false, out.checkpoint, context, error) ||
        !check_bounds(out.min, out.max, context, error)) {
        return false;
    }
    const bool valid_sound = out.sound.empty() || out.sound == "phone_ring" ||
                             out.sound == "radio_click" || out.sound == "line_busy" || out.sound == "knock";
    if (out.id.empty() || radius < 0.0 || radius > 1000.0 || line_seconds < 0.5 ||
        line_seconds > 12.0 || !valid_sound) {
        error = context + " has an empty id, invalid sound/noise_radius or line_seconds outside 0.5..12";
        return false;
    }
    out.noise_radius = static_cast<float>(radius);
    out.line_seconds = static_cast<float>(line_seconds);
    const JsonValue* lines = value.member("lines");
    out.lines.clear();
    if (lines != nullptr) {
        if (!lines->is_array() || lines->items.size() > 16u) {
            error = context + ".lines must be an array with at most 16 entries";
            return false;
        }
        for (const JsonValue& line : lines->items) {
            if (!line.is_string() || line.text.empty()) {
                error = context + ".lines entries must be non-empty string keys";
                return false;
            }
            out.lines.push_back(line.text);
        }
    }
    return true;
}

// Resolve flag prerequisites from pickups, editable pencil walls and answerable
// phones, then repeatedly satisfy triggers and phone ring gates. Keep this in sync
// with tools/cook_level.py so cooked maps cannot pass one validator and fail the other.
bool check_progression(const RuntimeMap& map, std::string& error) {
    std::vector<std::string> reachable_flags;
    const auto contains_flag = [&](const std::string& flag) {
        return std::find(reachable_flags.begin(), reachable_flags.end(), flag) != reachable_flags.end();
    };
    const auto add_flag = [&](const std::string& flag) {
        if (!flag.empty() && !contains_flag(flag)) reachable_flags.push_back(flag);
    };
    for (const MapPickup& pickup : map.pickups) add_flag(pickup.sets_flag);
    for (const MapDraftWall& wall : map.draft_walls) {
        if (wall.kind == "pencil" && !wall.set) {
            add_flag(wall.drawn_flag);
            add_flag(wall.erased_flag);
        }
    }

    for (std::size_t i = 0; i < map.triggers.size(); ++i) {
        const MapTrigger& trigger = map.triggers[i];
        for (std::size_t j = 0; j < i; ++j) {
            if (map.triggers[j].id == trigger.id) {
                error = "duplicate trigger id: " + trigger.id;
                return false;
            }
        }
        if (!trigger.message_key.empty() && map.strings.find(trigger.message_key) == map.strings.end()) {
            error = "trigger " + trigger.id + " uses missing string: " + trigger.message_key;
            return false;
        }
        if (!trigger.requires_item.empty()) {
            bool found = false;
            for (const MapPickup& pickup : map.pickups) {
                found = found || (pickup.id == trigger.requires_item && pickup.kind == "key");
            }
            if (!found) {
                error = "trigger " + trigger.id + " requires missing key item " + trigger.requires_item;
                return false;
            }
        }
    }

    bool changed = false;
    do {
        changed = false;
        for (const MapPhone& phone : map.phones) {
            if (phone.ring_flag.empty() || contains_flag(phone.ring_flag)) {
                if (!phone.answer_flag.empty() && !contains_flag(phone.answer_flag)) {
                    reachable_flags.push_back(phone.answer_flag);
                    changed = true;
                }
            }
        }
        for (const MapTrigger& trigger : map.triggers) {
            if (trigger.requires_flag.empty() || contains_flag(trigger.requires_flag)) {
                if (!trigger.sets_flag.empty() && !contains_flag(trigger.sets_flag)) {
                    reachable_flags.push_back(trigger.sets_flag);
                    changed = true;
                }
            }
        }
    } while (changed);

    const auto need = [&](const std::string& flag, const std::string& who) {
        if (flag.empty() || contains_flag(flag)) return true;
        error = who + " waits for a flag that is never reachable: " + flag;
        return false;
    };
    for (const MapDoor& door : map.doors) {
        if (!need(door.required_flag, "door " + door.id)) return false;
    }
    for (const MapDraftWall& wall : map.draft_walls) {
        if (!need(wall.requires_flag, "draft wall " + wall.id)) return false;
    }
    for (const MapPhone& phone : map.phones) {
        if (!need(phone.ring_flag, "phone " + phone.id)) return false;
    }
    for (const MapPlanNote& note : map.plan_notes) {
        if (!need(note.flag, "plan note " + note.text_key)) return false;
    }
    for (const MapTrigger& trigger : map.triggers) {
        if (!need(trigger.requires_flag, "trigger " + trigger.id)) return false;
    }
    for (const MapObjective& objective : map.objectives) {
        if (objective.text_key.empty() || objective.done_flag.empty()) {
            error = "objectives need text_key and done_flag";
            return false;
        }
        if (map.strings.find(objective.text_key) == map.strings.end()) {
            error = "objective uses missing string: " + objective.text_key;
            return false;
        }
        if (!need(objective.done_flag, "objective " + objective.text_key)) return false;
    }
    return true;
}

bool hiding_point_clear(const RuntimeMap& map, const MapHidingSpot& spot, const float point[3],
                        float body_height, const char* position_kind, std::string& error) {
    constexpr float margin = 0.05f;
    const float body_top = point[1] + body_height;
    for (const MapCollider& collider : map.colliders) {
        const bool xz_inside = point[0] > collider.min[0] - margin &&
                               point[0] < collider.max[0] + margin &&
                               point[2] > collider.min[2] - margin &&
                               point[2] < collider.max[2] + margin;
        if (xz_inside && collider.min[1] < body_top && collider.max[1] > point[1]) {
            error = "hiding spot " + spot.id + " " + position_kind + " overlaps collider " + collider.id;
            return false;
        }
    }
    for (const MapDoor& door : map.doors) {
        const bool xz_inside = point[0] > door.closed_pos[0] + door.box_min[0] - margin &&
                               point[0] < door.closed_pos[0] + door.box_max[0] + margin &&
                               point[2] > door.closed_pos[2] + door.box_min[2] - margin &&
                               point[2] < door.closed_pos[2] + door.box_max[2] + margin;
        const float door_min_y = door.closed_pos[1] + door.box_min[1];
        const float door_max_y = door.closed_pos[1] + door.box_max[1];
        if (xz_inside && door_min_y < body_top && door_max_y > point[1]) {
            error = "hiding spot " + spot.id + " " + position_kind + " overlaps door " + door.id;
            return false;
        }
    }
    return true;
}

bool parse_scare(const JsonValue& value, std::size_t index, MapScare& out, std::string& error) {
    const std::string context = "scares[" + std::to_string(index) + "]";
    if (!value.is_object()) {
        error = context + " must be an object";
        return false;
    }
    if (!get_string(value, "id", true, "", out.id, context, error) || out.id.empty()) {
        if (error.empty()) error = context + ".id must not be empty";
        return false;
    }
    if (!get_string(value, "required_item", false, "", out.required_item, context, error) ||
        !get_string(value, "after_scare", false, "", out.after_scare, context, error) ||
        !get_string(value, "sound", false, sound_cue_name(SoundCue::ScareStinger), out.sound, context, error)) {
        return false;
    }
    if (!sound_cue_is_scare_name(out.sound)) {
        error = context + ".sound is not a supported scare cue";
        return false;
    }
    const float zero[3] = {0.0f, 0.0f, 0.0f};
    if (!get_vec3(value, "trigger_min", true, zero, out.trigger_min, context, error) ||
        !get_vec3(value, "trigger_max", true, zero, out.trigger_max, context, error) ||
        !get_vec3(value, "source_pos", true, zero, out.source_pos, context, error)) {
        return false;
    }
    if (!check_bounds(out.trigger_min, out.trigger_max, context, error)) return false;
    for (int axis = 0; axis < 3; ++axis) {
        if (out.trigger_min[axis] >= out.trigger_max[axis]) {
            error = context + ": trigger bounds must have positive volume";
            return false;
        }
    }
    double noise_radius = 0.0;
    double volume = 0.0;
    double duration_ticks = 96.0;
    double flicker_strength = 1.0;
    if (!get_number(value, "noise_radius", true, 0.0, noise_radius, context, error) ||
        !get_number(value, "volume", true, 0.0, volume, context, error) ||
        !get_number(value, "duration_ticks", false, 96.0, duration_ticks, context, error) ||
        !get_number(value, "flicker_strength", false, 1.0, flicker_strength, context, error)) {
        return false;
    }
    if (noise_radius <= 0.0 || noise_radius > 100.0) {
        error = context + ".noise_radius must be in (0, 100]";
        return false;
    }
    if (volume < 0.0 || volume > 1.0) {
        error = context + ".volume must be between 0 and 1";
        return false;
    }
    if (duration_ticks < 12.0 || duration_ticks > 600.0 || std::floor(duration_ticks) != duration_ticks) {
        error = context + ".duration_ticks must be an integer in 12..600";
        return false;
    }
    if (flicker_strength < 0.0 || flicker_strength > 1.0) {
        error = context + ".flicker_strength must be between 0 and 1";
        return false;
    }
    out.noise_radius = static_cast<float>(noise_radius);
    out.volume = static_cast<float>(volume);
    out.duration_ticks = static_cast<int>(duration_ticks);
    out.flicker_strength = static_cast<float>(flicker_strength);
    return true;
}

bool parse_view(const JsonValue& value, std::size_t index, MapView& out, std::string& error) {
    const std::string context = "views[" + std::to_string(index) + "]";
    if (!value.is_object()) {
        error = context + " must be an object";
        return false;
    }
    if (!get_string(value, "name", true, "", out.name, context, error) || out.name.empty()) {
        if (error.empty()) error = context + ".name must not be empty";
        return false;
    }
    const float zero[3] = {0.0f, 0.0f, 0.0f};
    if (!get_vec3(value, "pos", true, zero, out.pos, context, error)) return false;
    double yaw = 0.0;
    double pitch = 0.0;
    if (!get_number(value, "yaw", true, 0.0, yaw, context, error) ||
        !get_number(value, "pitch", true, 0.0, pitch, context, error)) {
        return false;
    }
    out.yaw = static_cast<float>(yaw);
    out.pitch = static_cast<float>(pitch);
    if (!get_bool(value, "flashlight", true, false, out.flashlight, context, error)) return false;
    std::string ui;
    if (!get_string(value, "ui", true, "", ui, context, error)) return false;
    if (ui == "none") {
        out.ui = ViewUi::None;
    } else if (ui == "menu") {
        out.ui = ViewUi::Menu;
    } else if (ui == "overlay") {
        out.ui = ViewUi::Overlay;
    } else if (ui == "failed") {
        out.ui = ViewUi::Failed;
    } else if (ui == "note") {
        out.ui = ViewUi::Note;
    } else if (ui == "plan") {
        out.ui = ViewUi::Plan;
    } else {
        error = context + ".ui must be none, menu, overlay, failed, note or plan";
        return false;
    }
    return true;
}

template <typename T, typename ParseFn>
bool parse_array(const JsonValue& root, const char* key, std::vector<T>& out, const char* what,
                 ParseFn parse_one, std::string& error) {
    const JsonValue* array = root.member(key);
    if (array == nullptr) {
        error = std::string(what) + ": missing " + key;
        return false;
    }
    if (!array->is_array()) {
        error = std::string(what) + "." + key + " must be an array";
        return false;
    }
    out.clear();
    for (std::size_t i = 0; i < array->items.size(); ++i) {
        T item{};
        if (!parse_one(array->items[i], i, item, error)) return false;
        out.push_back(std::move(item));
    }
    return true;
}

}  // namespace

const char* view_ui_name(ViewUi ui) {
    switch (ui) {
        case ViewUi::None: return "none";
        case ViewUi::Menu: return "menu";
        case ViewUi::Overlay: return "overlay";
        case ViewUi::Failed: return "failed";
        case ViewUi::Note: return "note";
        case ViewUi::Plan: return "plan";
    }
    return "none";
}

bool parse_runtime_map(const std::string& json_text, RuntimeMap& out, std::string& error) {
    out = RuntimeMap{};
    error.clear();
    JsonValue root;
    if (!json_parse(json_text, root, error)) return false;
    if (!root.is_object()) {
        error = "map root must be an object";
        return false;
    }

    double version = 0.0;
    if (!get_number(root, "version", true, 0.0, version, "map", error)) return false;
    if (version != 1.0) {
        error = "unsupported runtime map version";
        return false;
    }
    if (!get_string(root, "name", true, "", out.name, "map", error)) return false;
    if (!safe_level_identifier(out.name)) {
        error = "map.name must be a safe level identifier";
        return false;
    }
    if (!get_string(root, "title", false, "", out.title, "map", error)) return false;

    const float zero[3] = {0.0f, 0.0f, 0.0f};
    if (!get_vec3(root, "ambient", false, zero, out.ambient, "map", error)) return false;

    const JsonValue* spawn = nullptr;
    if (!get_member(root, "spawn", "map", spawn, error)) return false;
    if (!spawn->is_object()) {
        error = "map.spawn must be an object";
        return false;
    }
    if (!get_vec3(*spawn, "pos", true, zero, out.spawn_pos, "spawn", error)) return false;
    double yaw = 0.0;
    if (!get_number(*spawn, "yaw_degrees", true, 0.0, yaw, "spawn", error)) return false;
    out.spawn_yaw_degrees = static_cast<float>(yaw);

    const JsonValue* fog = nullptr;
    if (!get_member(root, "fog", "map", fog, error)) return false;
    if (!fog->is_object()) {
        error = "map.fog must be an object";
        return false;
    }
    if (!get_vec3(*fog, "color", true, zero, out.fog_color, "fog", error)) return false;
    double fog_start = 0.0;
    double fog_end = 0.0;
    if (!get_number(*fog, "start", true, 0.0, fog_start, "fog", error) ||
        !get_number(*fog, "end", true, 0.0, fog_end, "fog", error)) {
        return false;
    }
    if (fog_start < 0.0) {
        error = "fog.start must not be negative";
        return false;
    }
    if (fog_end <= fog_start) {
        error = "fog.end must be greater than fog.start";
        return false;
    }
    out.fog_start = static_cast<float>(fog_start);
    out.fog_end = static_cast<float>(fog_end);

    const JsonValue* enemy = root.member("enemy");
    const JsonValue* enemies = root.member("enemies");
    if (enemy != nullptr && enemies != nullptr) {
        error = "map cannot define both enemy and enemies";
        return false;
    }
    out.enemies.clear();
    if (enemy != nullptr) {
        if (!parse_enemy(*enemy, out.enemy, error)) return false;
        out.enemies.push_back(out.enemy);
    } else if (enemies != nullptr) {
        if (!enemies->is_array() || enemies->items.empty() || enemies->items.size() > 8u) {
            error = "map.enemies must contain between 1 and 8 entries";
            return false;
        }
        std::vector<std::string> ids;
        for (const JsonValue& value : enemies->items) {
            MapEnemy parsed;
            if (!parse_enemy(value, parsed, error, true)) return false;
            if (!safe_level_identifier(parsed.id) ||
                std::find(ids.begin(), ids.end(), parsed.id) != ids.end()) {
                error = "map.enemies contains an unsafe or duplicate id: " + parsed.id;
                return false;
            }
            ids.push_back(parsed.id);
            out.enemies.push_back(std::move(parsed));
        }
    }
    out.has_enemy = !out.enemies.empty();
    if (out.has_enemy) out.enemy = out.enemies.front();
    if (!parse_array(root, "chunks", out.chunks, "map", parse_chunk, error)) return false;
    if (!parse_array(root, "colliders", out.colliders, "map", parse_collider, error)) return false;
    if (!parse_array(root, "doors", out.doors, "map", parse_door, error)) return false;
    const JsonValue* pickups = root.member("pickups");
    if (pickups != nullptr) {
        if (!pickups->is_array()) {
            error = "map.pickups must be an array";
            return false;
        }
        out.pickups.clear();
        for (std::size_t i = 0; i < pickups->items.size(); ++i) {
            MapPickup pickup;
            if (!parse_pickup(pickups->items[i], i, pickup, error)) return false;
            out.pickups.push_back(std::move(pickup));
        }
    }
    const JsonValue* hiding_spots = root.member("hiding_spots");
    if (hiding_spots != nullptr) {
        if (!hiding_spots->is_array()) {
            error = "map.hiding_spots must be an array";
            return false;
        }
        if (hiding_spots->items.size() > 32u) {
            error = "map.hiding_spots may contain at most 32 entries";
            return false;
        }
        out.hiding_spots.clear();
        for (std::size_t i = 0; i < hiding_spots->items.size(); ++i) {
            MapHidingSpot spot;
            if (!parse_hiding_spot(hiding_spots->items[i], i, spot, error)) return false;
            out.hiding_spots.push_back(std::move(spot));
        }
    }
    const JsonValue* triggers = root.member("triggers");
    out.triggers.clear();
    if (triggers != nullptr) {
        if (!triggers->is_array()) {
            error = "map.triggers must be an array";
            return false;
        }
        for (std::size_t t = 0; t < triggers->items.size(); ++t) {
            MapTrigger trigger;
            if (!parse_trigger(triggers->items[t], t, trigger, error)) return false;
            out.triggers.push_back(std::move(trigger));
        }
    }
    const JsonValue* phones = root.member("phones");
    out.phones.clear();
    if (phones != nullptr) {
        if (!phones->is_array() || phones->items.size() > 32u) {
            error = "map.phones must be an array with at most 32 entries";
            return false;
        }
        for (std::size_t i = 0; i < phones->items.size(); ++i) {
            const JsonValue& value = phones->items[i];
            MapPhone phone;
            const std::string context = "phones[" + std::to_string(i) + "]";
            const float phone_zero[3] = {0.0f, 0.0f, 0.0f};
            if (!value.is_object() ||
                !get_string(value, "id", true, "", phone.id, context, error) ||
                !get_string(value, "ring_flag", false, "", phone.ring_flag, context, error) ||
                !get_string(value, "answer_flag", true, "", phone.answer_flag, context, error) ||
                !get_vec3(value, "pos", true, phone_zero, phone.pos, context, error) ||
                !get_bool(value, "lure", false, false, phone.lure, context, error)) {
                if (error.empty()) error = context + " must be an object";
                return false;
            }
            if (!safe_level_identifier(phone.id) || !safe_level_identifier(phone.answer_flag) ||
                (!phone.ring_flag.empty() && !safe_level_identifier(phone.ring_flag))) {
                error = context + " contains an unsafe identifier";
                return false;
            }
            out.phones.push_back(std::move(phone));
        }
    }

    const JsonValue* plan_notes = root.member("plan_notes");
    out.plan_notes.clear();
    if (plan_notes != nullptr) {
        if (!plan_notes->is_array() || plan_notes->items.size() > 32u) {
            error = "map.plan_notes must be an array with at most 32 entries";
            return false;
        }
        for (std::size_t i = 0; i < plan_notes->items.size(); ++i) {
            const JsonValue& value = plan_notes->items[i];
            MapPlanNote note;
            const std::string context = "plan_notes[" + std::to_string(i) + "]";
            if (!value.is_object() ||
                !get_string(value, "flag", true, "", note.flag, context, error) ||
                !get_string(value, "text_key", true, "", note.text_key, context, error)) {
                if (error.empty()) error = context + " must be an object";
                return false;
            }
            if (!safe_level_identifier(note.flag) || note.text_key.empty()) {
                error = context + " contains an invalid flag or text key";
                return false;
            }
            out.plan_notes.push_back(std::move(note));
        }
    }

    const JsonValue* objectives = root.member("objectives");
    out.objectives.clear();
    if (objectives != nullptr) {
        if (!objectives->is_array()) {
            error = "map.objectives must be an array";
            return false;
        }
        for (const JsonValue& item : objectives->items) {
            MapObjective objective;
            if (!item.is_object() ||
                !get_string(item, "text_key", true, "", objective.text_key, "objectives", error) ||
                !get_string(item, "done_flag", true, "", objective.done_flag, "objectives", error)) {
                if (error.empty()) error = "map.objectives entries must be objects";
                return false;
            }
            out.objectives.push_back(std::move(objective));
        }
    }
    const JsonValue* exits = root.member("exits");
    out.exits.clear();
    if (exits != nullptr) {
        if (!exits->is_array()) {
            error = "map.exits must be an array";
            return false;
        }
        for (std::size_t i = 0; i < exits->items.size(); ++i) {
            MapExit exit;
            if (!parse_exit(exits->items[i], i, exit, error)) return false;
            if (exit.destination == out.name) {
                error = "exit " + exit.id + " cannot target its own map";
                return false;
            }
            out.exits.push_back(std::move(exit));
        }
    }

    const JsonValue* scares = root.member("scares");
    if (scares != nullptr) {
        if (!scares->is_array()) {
            error = "map.scares must be an array";
            return false;
        }
        out.scares.clear();
        for (std::size_t i = 0; i < scares->items.size(); ++i) {
            MapScare scare;
            if (!parse_scare(scares->items[i], i, scare, error)) return false;
            out.scares.push_back(std::move(scare));
        }
    }
    if (!parse_array(root, "lights", out.lights, "map", parse_light, error)) return false;
    if (!parse_array(root, "views", out.views, "map", parse_view, error)) return false;

    double line_stock = 0.0;
    double smudge_seconds = 20.0;
    const bool has_line_stock = root.member("line_stock") != nullptr;
    if (!get_number(root, "line_stock", false, 0.0, line_stock, "map", error) ||
        !get_number(root, "smudge_seconds", false, 20.0, smudge_seconds, "map", error)) return false;
    if (line_stock < 0.0 || line_stock > 32.0 || std::floor(line_stock) != line_stock ||
        smudge_seconds < 1.0 || smudge_seconds > 120.0) {
        error = "map line_stock must be an integer in 0..32 and smudge_seconds must be in 1..120";
        return false;
    }
    out.line_stock = static_cast<int>(line_stock);
    out.smudge_seconds = static_cast<float>(smudge_seconds);

    const JsonValue* plan_rooms = root.member("plan_rooms");
    if (plan_rooms != nullptr) {
        if (!plan_rooms->is_array() || plan_rooms->items.size() > 32u) {
            error = "map.plan_rooms must be an array with at most 32 entries";
            return false;
        }
        for (std::size_t i = 0; i < plan_rooms->items.size(); ++i) {
            MapPlanRoom room;
            if (!parse_plan_room(plan_rooms->items[i], i, room, error)) return false;
            for (const MapPlanRoom& previous : out.plan_rooms) {
                if (previous.id == room.id) {
                    error = "duplicate plan room id: " + room.id;
                    return false;
                }
                const bool overlap_x = room.rect[0] < previous.rect[2] && room.rect[2] > previous.rect[0];
                const bool overlap_z = room.rect[1] < previous.rect[3] && room.rect[3] > previous.rect[1];
                if (overlap_x && overlap_z) {
                    error = "plan room " + room.id + " overlaps plan room " + previous.id;
                    return false;
                }
            }
            out.plan_rooms.push_back(std::move(room));
        }
    }

    const JsonValue* draft_walls = root.member("draft_walls");
    if (draft_walls != nullptr) {
        if (!draft_walls->is_array() || draft_walls->items.size() > 32u) {
            error = "map.draft_walls must be an array with at most 32 entries";
            return false;
        }
        int initial_lines = 0;
        for (std::size_t i = 0; i < draft_walls->items.size(); ++i) {
            MapDraftWall wall;
            if (!parse_draft_wall(draft_walls->items[i], i, wall, error)) return false;
            for (const MapDraftWall& previous : out.draft_walls) {
                if (previous.id == wall.id) {
                    error = "duplicate draft wall id: " + wall.id;
                    return false;
                }
            }
            for (const MapDraftWall& previous : out.draft_walls) {
                bool overlap = true;
                for (int axis = 0; axis < 3; ++axis) {
                    overlap = overlap && previous.box_min[axis] < wall.box_max[axis] &&
                              previous.box_max[axis] > wall.box_min[axis];
                }
                if (overlap) {
                    error = "draft wall " + wall.id + " overlaps draft wall " + previous.id;
                    return false;
                }
            }
            for (const std::string& room_id : wall.rooms) {
                const bool found = std::any_of(out.plan_rooms.begin(), out.plan_rooms.end(),
                                               [&](const MapPlanRoom& room) { return room.id == room_id; });
                if (!found) {
                    error = "draft wall " + wall.id + " refers to missing plan room " + room_id;
                    return false;
                }
            }
            if (wall.drawn && wall.kind == "pencil" && !wall.set) {
                const bool paired_already_counted = !wall.pair.empty() &&
                    std::any_of(out.draft_walls.begin(), out.draft_walls.end(),
                                [&](const MapDraftWall& prior) { return prior.id == wall.pair; });
                if (!paired_already_counted) ++initial_lines;
            }
            out.draft_walls.push_back(std::move(wall));
        }
        if (!out.draft_walls.empty() && out.plan_rooms.empty()) {
            error = "map.plan_rooms is required when draft_walls are present";
            return false;
        }
        if (!out.draft_walls.empty() && !has_line_stock) {
            error = "map.line_stock is required when draft_walls are present";
            return false;
        }
        if (!out.draft_walls.empty()) {
            float min_x = out.plan_rooms.front().rect[0];
            float min_z = out.plan_rooms.front().rect[1];
            float max_x = out.plan_rooms.front().rect[2];
            float max_z = out.plan_rooms.front().rect[3];
            for (const MapPlanRoom& room : out.plan_rooms) {
                min_x = std::min(min_x, room.rect[0]);
                min_z = std::min(min_z, room.rect[1]);
                max_x = std::max(max_x, room.rect[2]);
                max_z = std::max(max_z, room.rect[3]);
            }
            if (max_x - min_x > 24.0f || max_z - min_z > 24.0f) {
                error = "map plan rooms may span at most 24 x 24 m when draft walls are present";
                return false;
            }
        }
        for (const MapDraftWall& wall : out.draft_walls) {
            if (wall.pair.empty()) continue;
            const auto paired = std::find_if(out.draft_walls.begin(), out.draft_walls.end(),
                                             [&](const MapDraftWall& other) { return other.id == wall.pair; });
            if (paired == out.draft_walls.end() || paired->pair != wall.id ||
                paired->drawn != wall.drawn || paired->kind != wall.kind ||
                paired->set != wall.set) {
                error = "draft wall " + wall.id + " has a missing, non-mutual or mismatched pair";
                return false;
            }
        }
        if (initial_lines > out.line_stock) {
            error = "map.line_stock is below the number of initially drawn pencil lines";
            return false;
        }
    }

    const JsonValue* footstep_zones = root.member("footstep_zones");
    out.footstep_zones.clear();
    if (footstep_zones != nullptr) {
        if (!footstep_zones->is_array() || footstep_zones->items.size() > 64u) {
            error = "map.footstep_zones must be an array with at most 64 entries";
            return false;
        }
        for (std::size_t i = 0; i < footstep_zones->items.size(); ++i) {
            const JsonValue& value = footstep_zones->items[i];
            const std::string context = "footstep_zones[" + std::to_string(i) + "]";
            if (!value.is_object()) {
                error = context + " must be an object";
                return false;
            }
            MapFootstepZone zone;
            if (!get_string(value, "id", true, "", zone.id, context, error) ||
                !get_string(value, "surface", true, "", zone.surface, context, error)) return false;
            if (!safe_level_identifier(zone.id)) {
                error = context + ".id must be a safe identifier";
                return false;
            }
            if (zone.surface != "concrete" && zone.surface != "tile" &&
                zone.surface != "metal" && zone.surface != "wood") {
                error = context + ".surface must be concrete, tile, metal or wood";
                return false;
            }
            for (const auto& prior : out.footstep_zones) {
                if (prior.id == zone.id) {
                    error = "duplicate footstep zone id: " + zone.id;
                    return false;
                }
            }
            const auto read_xz = [&](const char* key, float out_values[2]) {
                const JsonValue* array = value.member(key);
                if (array == nullptr || !array->is_array() || array->items.size() != 2u) {
                    error = context + "." + key + " must be [x, z]";
                    return false;
                }
                for (int axis = 0; axis < 2; ++axis) {
                    const std::string label = context + "." + key + "[" + std::to_string(axis) + "]";
                    if (!read_float(array->items[static_cast<std::size_t>(axis)], label.c_str(), out_values[axis], error)) {
                        return false;
                    }
                }
                return true;
            };
            if (!read_xz("min", zone.min) || !read_xz("max", zone.max)) return false;
            if (!(zone.max[0] > zone.min[0]) || !(zone.max[1] > zone.min[1])) {
                error = context + " bounds must have positive X and Z size";
                return false;
            }
            double walk = 0.0, sprint = 0.0, crouch = 0.0;
            if (!get_number(value, "walk_radius", true, 0.0, walk, context, error) ||
                !get_number(value, "sprint_radius", true, 0.0, sprint, context, error) ||
                !get_number(value, "crouch_radius", true, 0.0, crouch, context, error)) return false;
            if (!(walk > 0.0 && walk <= 40.0 && sprint > 0.0 && sprint <= 40.0 &&
                  crouch > 0.0 && crouch <= walk && walk <= sprint)) {
                error = context + " noise radii must satisfy 0 < crouch <= walk <= sprint <= 40";
                return false;
            }
            zone.walk_radius = static_cast<float>(walk);
            zone.sprint_radius = static_cast<float>(sprint);
            zone.crouch_radius = static_cast<float>(crouch);
            for (const MapFootstepZone& prior : out.footstep_zones) {
                const bool overlap_x = zone.min[0] < prior.max[0] && zone.max[0] > prior.min[0];
                const bool overlap_z = zone.min[1] < prior.max[1] && zone.max[1] > prior.min[1];
                if (overlap_x && overlap_z) {
                    error = context + " overlaps footstep zone " + prior.id;
                    return false;
                }
            }
            out.footstep_zones.push_back(std::move(zone));
        }
    }

    const JsonValue* ambient_zones = root.member("ambient_zones");
    out.ambient_zones.clear();
    if (ambient_zones != nullptr) {
        if (!ambient_zones->is_array() || ambient_zones->items.size() > 8u) {
            error = "map.ambient_zones must be an array with at most 8 entries";
            return false;
        }
        for (std::size_t i = 0; i < ambient_zones->items.size(); ++i) {
            const JsonValue& value = ambient_zones->items[i];
            const std::string context = "ambient_zones[" + std::to_string(i) + "]";
            if (!value.is_object()) {
                error = context + " must be an object";
                return false;
            }
            MapAmbientZone zone;
            if (!get_string(value, "id", true, "", zone.id, context, error) ||
                !get_string(value, "loop", true, "", zone.loop, context, error)) return false;
            if (!safe_level_identifier(zone.id)) {
                error = context + ".id must be a safe identifier";
                return false;
            }
            if (zone.loop != "pipe_hum" && zone.loop != "water_drip" && zone.loop != "air_vent" &&
                zone.loop != "line_hiss" && zone.loop != "concrete_pump") {
                error = context + ".loop must be pipe_hum, water_drip, air_vent, line_hiss or concrete_pump";
                return false;
            }
            for (const auto& prior : out.ambient_zones) {
                if (prior.id == zone.id) {
                    error = "duplicate ambient zone id: " + zone.id;
                    return false;
                }
            }
            if (!get_vec3(value, "min", true, zero, zone.min, context, error) ||
                !get_vec3(value, "max", true, zero, zone.max, context, error)) return false;
            if (!(zone.max[0] > zone.min[0]) || !(zone.max[1] > zone.min[1]) ||
                !(zone.max[2] > zone.min[2])) {
                error = context + " bounds must have positive size on all axes";
                return false;
            }
            double volume = 0.0, fade = 0.0;
            if (!get_number(value, "volume", true, 0.0, volume, context, error) ||
                !get_number(value, "fade_distance", true, 0.0, fade, context, error)) return false;
            if (!(volume >= 0.0 && volume <= 1.0 && fade >= 0.1 && fade <= 50.0)) {
                error = context + " volume must be 0..1 and fade_distance 0.1..50";
                return false;
            }
            zone.volume = static_cast<float>(volume);
            zone.fade_distance = static_cast<float>(fade);
            out.ambient_zones.push_back(std::move(zone));
        }
    }

    const JsonValue* strings = root.member("strings");
    if (strings != nullptr) {
        if (!strings->is_object()) {
            error = "map.strings must be an object";
            return false;
        }
        for (std::size_t i = 0; i < strings->keys.size(); ++i) {
            const std::string& key = strings->keys[i];
            if (key.empty()) {
                error = "map.strings key must not be empty";
                return false;
            }
            const JsonValue& value = strings->items[i];
            if (!value.is_string()) {
                error = "map.strings." + key + " must be a string";
                return false;
            }
            out.strings[key] = value.text;
        }
    }

    for (const MapTrigger& trigger : out.triggers) {
        for (const std::string& line : trigger.lines) {
            if (out.strings.find(line) == out.strings.end()) {
                error = "trigger " + trigger.id + " uses a missing story string: " + line;
                return false;
            }
        }
    }
    for (const MapPlanNote& note : out.plan_notes) {
        if (out.strings.find(note.text_key) == out.strings.end()) {
            error = "plan note references a missing string: " + note.text_key;
            return false;
        }
    }
    std::vector<std::string> seen;
    for (const MapChunk& chunk : out.chunks) {
        if (!check_duplicate(chunk.id, seen, "chunk", error)) return false;
        seen.push_back(chunk.id);
    }
    seen.clear();
    for (const MapCollider& collider : out.colliders) {
        if (!check_duplicate(collider.id, seen, "collider", error)) return false;
        seen.push_back(collider.id);
    }
    seen.clear();
    for (const MapDoor& door : out.doors) {
        if (!check_duplicate(door.id, seen, "door", error)) return false;
        seen.push_back(door.id);
    }
    seen.clear();
    for (const MapPhone& phone : out.phones) {
        if (!check_duplicate(phone.id, seen, "phone", error)) return false;
        seen.push_back(phone.id);
    }
    seen.clear();
    for (const MapPickup& pickup : out.pickups) {
        if (!check_duplicate(pickup.id, seen, "pickup", error)) return false;
        seen.push_back(pickup.id);
    }
    seen.clear();
    for (const MapDraftWall& wall : out.draft_walls) {
        if (!check_duplicate(wall.id, seen, "draft wall", error)) return false;
        seen.push_back(wall.id);
    }
    seen.clear();
    for (std::size_t scare_index = 0; scare_index < out.scares.size(); ++scare_index) {
        const MapScare& scare = out.scares[scare_index];
        if (!check_duplicate(scare.id, seen, "scare", error)) return false;
        seen.push_back(scare.id);
        if (!scare.after_scare.empty()) {
            bool previous_found = false;
            for (std::size_t previous = 0; previous < scare_index; ++previous) {
                if (out.scares[previous].id == scare.after_scare) {
                    previous_found = true;
                    break;
                }
            }
            if (!previous_found) {
                error = "scare " + scare.id + " must depend on an earlier scare: " + scare.after_scare;
                return false;
            }
        }
        if (scare.required_item.empty()) continue;
        bool found = false;
        for (const MapPickup& pickup : out.pickups) {
            if (pickup.id == scare.required_item &&
                (pickup.kind == "key" || pickup.kind == "flashlight")) {
                found = true;
                break;
            }
        }
        if (!found) {
            error = "scare " + scare.id + " requires a missing or non-inventory item " + scare.required_item;
            return false;
        }
    }
    seen.clear();
    for (const MapHidingSpot& spot : out.hiding_spots) {
        if (!check_duplicate(spot.id, seen, "hiding spot", error)) return false;
        seen.push_back(spot.id);
        // Check the hidden body and full-height standing exit against all
        // static colliders and closed door volumes; tabletop clearance remains legal.
        if (!hiding_point_clear(out, spot, spot.hide_pos, spot.eye_height + 0.25f, "hide_pos", error) ||
            !hiding_point_clear(out, spot, spot.pos, 1.75f, "pos", error)) {
            return false;
        }
    }
    for (const MapDoor& door : out.doors) {
        if (door.required_item.empty()) continue;
        bool found = false;
        for (const MapPickup& pickup : out.pickups) {
            if (pickup.id == door.required_item &&
                (pickup.kind == "key" || pickup.kind == "flashlight")) {
                found = true;
                break;
            }
        }
        if (!found) {
            error = "door " + door.id + " requires a missing or non-inventory item " + door.required_item;
            return false;
        }
    }
    seen.clear();
    for (const MapView& view : out.views) {
        if (!check_duplicate(view.name, seen, "view", error)) return false;
        seen.push_back(view.name);
    }
    seen.clear();
    for (const MapExit& exit : out.exits) {
        if (!check_duplicate(exit.id, seen, "exit", error)) return false;
        seen.push_back(exit.id);
        const float cx = (exit.min[0] + exit.max[0]) * 0.5f;
        const float cz = (exit.min[2] + exit.max[2]) * 0.5f;
        bool inside_chunks = false;
        for (const MapChunk& chunk : out.chunks) {
            if (cx >= chunk.bounds_min[0] && cx <= chunk.bounds_max[0] &&
                cz >= chunk.bounds_min[2] && cz <= chunk.bounds_max[2]) {
                inside_chunks = true;
                break;
            }
        }
        if (!inside_chunks) {
            error = "exit " + exit.id + " is outside the cooked map bounds";
            return false;
        }
        for (const MapCollider& collider : out.colliders) {
            if (exit.min[0] < collider.max[0] && exit.max[0] > collider.min[0] &&
                exit.min[1] < collider.max[1] && exit.max[1] > collider.min[1] &&
                exit.min[2] < collider.max[2] && exit.max[2] > collider.min[2]) {
                error = "exit " + exit.id + " overlaps collider " + collider.id;
                return false;
            }
        }
        for (const MapDoor& door : out.doors) {
            const float lo[3] = {door.closed_pos[0] + door.box_min[0],
                                 door.closed_pos[1] + door.box_min[1],
                                 door.closed_pos[2] + door.box_min[2]};
            const float hi[3] = {door.closed_pos[0] + door.box_max[0],
                                 door.closed_pos[1] + door.box_max[1],
                                 door.closed_pos[2] + door.box_max[2]};
            if (exit.min[0] < hi[0] && exit.max[0] > lo[0] &&
                exit.min[1] < hi[1] && exit.max[1] > lo[1] &&
                exit.min[2] < hi[2] && exit.max[2] > lo[2]) {
                error = "exit " + exit.id + " overlaps door " + door.id;
                return false;
            }
        }
    }
    // Repeat the cooker's draft-slot safety checks against the runtime payload.
    // These checks protect hand-authored or externally modified cooked maps too.
    if (!out.draft_walls.empty()) {
        const auto overlaps = [](const float a_min[3], const float a_max[3],
                                 const float b_min[3], const float b_max[3]) {
            for (int axis = 0; axis < 3; ++axis) {
                if (!(a_min[axis] < b_max[axis] && a_max[axis] > b_min[axis])) return false;
            }
            return true;
        };
        for (const MapDraftWall& wall : out.draft_walls) {
            const bool thin_x = std::fabs((wall.box_max[0] - wall.box_min[0]) - 0.5f) <= 1e-4f;
            std::vector<std::string> adjacent_rooms;
            for (const MapPlanRoom& room : out.plan_rooms) {
                const bool overlap_z = std::min(wall.box_max[2], room.rect[3]) >
                                       std::max(wall.box_min[2], room.rect[1]) + 1e-4f;
                const bool overlap_x = std::min(wall.box_max[0], room.rect[2]) >
                                       std::max(wall.box_min[0], room.rect[0]) + 1e-4f;
                const bool touches_x = overlap_z &&
                    (std::fabs(room.rect[2] - wall.box_min[0]) <= 1e-4f ||
                     std::fabs(room.rect[0] - wall.box_max[0]) <= 1e-4f);
                const bool touches_z = overlap_x &&
                    (std::fabs(room.rect[3] - wall.box_min[2]) <= 1e-4f ||
                     std::fabs(room.rect[1] - wall.box_max[2]) <= 1e-4f);
                if ((wall.kind == "record" && (touches_x || touches_z)) ||
                    (wall.kind != "record" && (thin_x ? touches_x : touches_z))) {
                    adjacent_rooms.push_back(room.id);
                }
            }
            std::vector<std::string> declared_rooms = wall.rooms;
            std::sort(adjacent_rooms.begin(), adjacent_rooms.end());
            std::sort(declared_rooms.begin(), declared_rooms.end());
            if ((wall.kind != "record" && adjacent_rooms.empty()) ||
                adjacent_rooms.size() > 2u || adjacent_rooms != declared_rooms) {
                error = "draft wall " + wall.id + " has invalid adjacent plan rooms";
                return false;
            }
            for (const MapCollider& collider : out.colliders) {
                if (overlaps(wall.box_min, wall.box_max, collider.min, collider.max)) {
                    error = "draft wall " + wall.id + " overlaps collider " + collider.id;
                    return false;
                }
            }
            for (const MapDoor& door : out.doors) {
                float sweep_min[3], sweep_max[3];
                for (int axis = 0; axis < 3; ++axis) {
                    sweep_min[axis] = std::min(door.closed_pos[axis], door.open_pos[axis]) +
                                      door.box_min[axis];
                    sweep_max[axis] = std::max(door.closed_pos[axis], door.open_pos[axis]) +
                                      door.box_max[axis];
                }
                if (overlaps(wall.box_min, wall.box_max, sweep_min, sweep_max)) {
                    error = "draft wall " + wall.id + " overlaps door sweep " + door.id;
                    return false;
                }
            }
            for (const MapPickup& pickup : out.pickups) {
                float pickup_min[3], pickup_max[3];
                for (int axis = 0; axis < 3; ++axis) {
                    pickup_min[axis] = pickup.pos[axis] + pickup.bounds_min[axis];
                    pickup_max[axis] = pickup.pos[axis] + pickup.bounds_max[axis];
                }
                if (overlaps(wall.box_min, wall.box_max, pickup_min, pickup_max)) {
                    error = "draft wall " + wall.id + " overlaps pickup " + pickup.id;
                    return false;
                }
            }
            for (const MapHidingSpot& spot : out.hiding_spots) {
                for (const float* position : {spot.pos, spot.hide_pos}) {
                    float spot_min[3], spot_max[3];
                    for (int axis = 0; axis < 3; ++axis) {
                        spot_min[axis] = position[axis] + spot.bounds_min[axis];
                        spot_max[axis] = position[axis] + spot.bounds_max[axis];
                    }
                    if (overlaps(wall.box_min, wall.box_max, spot_min, spot_max)) {
                        error = "draft wall " + wall.id + " overlaps hiding spot " + spot.id;
                        return false;
                    }
                }
            }
            for (const MapExit& exit : out.exits) {
                if (overlaps(wall.box_min, wall.box_max, exit.min, exit.max)) {
                    error = "draft wall " + wall.id + " overlaps exit " + exit.id;
                    return false;
                }
            }
            float player_min[3] = {out.spawn_pos[0] - 0.3f, out.spawn_pos[1],
                                   out.spawn_pos[2] - 0.3f};
            float player_max[3] = {out.spawn_pos[0] + 0.3f, out.spawn_pos[1] + 1.75f,
                                   out.spawn_pos[2] + 0.3f};
            if (overlaps(wall.box_min, wall.box_max, player_min, player_max)) {
                error = "draft wall " + wall.id + " overlaps player spawn";
                return false;
            }
            for (const MapEnemy& enemy_def : out.enemies) {
                float enemy_min[3] = {enemy_def.spawn_pos[0] - 0.3f, enemy_def.spawn_pos[1],
                                      enemy_def.spawn_pos[2] - 0.3f};
                float enemy_max[3] = {enemy_def.spawn_pos[0] + 0.3f, enemy_def.spawn_pos[1] + 1.75f,
                                      enemy_def.spawn_pos[2] + 0.3f};
                if (overlaps(wall.box_min, wall.box_max, enemy_min, enemy_max)) {
                    error = "draft wall " + wall.id + " overlaps enemy spawn " + enemy_def.id;
                    return false;
                }
                for (const MapEnemyPoint& patrol : enemy_def.patrol) {
                    const float patrol_min[3] = {patrol.pos[0] - 0.3f, 0.0f, patrol.pos[1] - 0.3f};
                    const float patrol_max[3] = {patrol.pos[0] + 0.3f, 1.75f, patrol.pos[1] + 0.3f};
                    if (overlaps(wall.box_min, wall.box_max, patrol_min, patrol_max)) {
                        error = "draft wall " + wall.id + " overlaps enemy patrol " + enemy_def.id;
                        return false;
                    }
                }
            }
        }
    }

    if (!check_progression(out, error)) return false;
    return true;
}

bool load_runtime_map(const std::string& path, RuntimeMap& out, std::string& error) {
    out = RuntimeMap{};
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        error = "could not open " + path;
        return false;
    }
    const std::streamoff length = file.tellg();
    constexpr std::streamoff kMaxMapBytes = 64ll * 1024ll * 1024ll;
    if (length < 0 || length > kMaxMapBytes) {
        error = "runtime map is too large or could not be measured: " + path;
        return false;
    }
    file.seekg(0, std::ios::beg);
    std::string contents(static_cast<std::size_t>(length), '\0');
    if (!contents.empty()) file.read(contents.data(), length);
    if (!file) {
        error = "could not read " + path;
        return false;
    }
    return parse_runtime_map(contents, out, error);
}

const MapFootstepZone* map_footstep_zone_at(const RuntimeMap& map, float x, float z) {
    for (const MapFootstepZone& zone : map.footstep_zones) {
        if (x >= zone.min[0] && x < zone.max[0] && z >= zone.min[1] && z < zone.max[1]) return &zone;
    }
    return nullptr;
}

const MapView* find_view(const RuntimeMap& map, const std::string& name) {
    for (const MapView& view : map.views) {
        if (view.name == name) return &view;
    }
    return nullptr;
}

const std::string* map_string(const RuntimeMap& map, const char* key) {
    if (key == nullptr) return nullptr;
    const auto it = map.strings.find(key);
    return it == map.strings.end() ? nullptr : &it->second;
}

}  // namespace sb
