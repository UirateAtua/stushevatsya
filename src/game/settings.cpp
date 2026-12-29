#include "game/settings.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <system_error>

#include "assets/json.h"
#include "platform/atomic_file.h"

namespace sb {
namespace {

constexpr std::size_t kMaxSettingsBytes = 64u * 1024u;

bool fail(std::string& error, const std::string& message) {
    error = message;
    return false;
}

bool read_number(const JsonValue& root, const char* key, float& out, std::string& error) {
    const JsonValue* value = root.member(key);
    if (value == nullptr) return fail(error, std::string("missing ") + key);
    if (!value->is_number() || !std::isfinite(value->number) ||
        std::fabs(value->number) > static_cast<double>(std::numeric_limits<float>::max())) {
        return fail(error, std::string(key) + " must be a finite number within the float range");
    }
    out = static_cast<float>(value->number);
    return true;
}

bool read_bool(const JsonValue& root, const char* key, bool& out, std::string& error) {
    const JsonValue* value = root.member(key);
    if (value == nullptr) return fail(error, std::string("missing ") + key);
    if (!value->is_bool()) return fail(error, std::string(key) + " must be true or false");
    out = value->boolean;
    return true;
}

bool read_key_bindings(const JsonValue& root, KeyBindings& out, int file_version, std::string& error) {
    const JsonValue* keys = root.member("key_bindings");
    const std::size_t expected = file_version == 4 ? kControlActionCount - 1u : kControlActionCount;
    if (keys == nullptr || !keys->is_array() || keys->items.size() != expected) {
        return fail(error, "key_bindings must contain exactly " + std::to_string(expected) + " key codes");
    }
    for (std::size_t i = 0; i < expected; ++i) {
        const JsonValue& value = keys->items[i];
        if (!value.is_number() || !std::isfinite(value.number) ||
            std::floor(value.number) != value.number || value.number < 0.0 || value.number > 512.0) {
            return fail(error, "key_bindings entries must be integer key codes");
        }
        out.keys[i] = static_cast<int>(value.number);
    }
    if (file_version == 4) {
        const auto duplicate = [&](int key) {
            for (std::size_t i = 0; i < expected; ++i) if (out.keys[i] == key) return true;
            return false;
        };
        if (duplicate(out.keys[kControlActionCount - 1u])) {
            int replacement = -1;
            for (int key = 65; key <= 90; ++key) {
                if (!duplicate(key)) { replacement = key; break; }
            }
            if (replacement < 0) return fail(error, "could not migrate a free plan key binding");
            out.keys[kControlActionCount - 1u] = replacement;
        }
    }
    return true;
}

std::string number_text(float value) {
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.4f", static_cast<double>(value));
    return buffer;
}



}  // namespace

Settings settings_defaults() {
    return Settings{};
}

int settings_key_binding(const Settings& settings, ControlAction action) {
    const std::size_t index = static_cast<std::size_t>(action);
    return index < settings.bindings.keys.size() ? settings.bindings.keys[index] : -1;
}

bool settings_key_bindable(int key) {
    // Avoid Escape, Enter, Tab and function keys reserved for menus/debug tools.
    return (key >= 48 && key <= 57) || (key >= 65 && key <= 90) || key == 32 ||
           key == 340 || key == 341 || key == 342 || key == 344 || key == 345 || key == 346 ||
           (key >= 262 && key <= 265);
}

bool settings_set_key_binding(Settings& settings, ControlAction action, int key, std::string& error) {
    error.clear();
    const std::size_t index = static_cast<std::size_t>(action);
    if (index >= settings.bindings.keys.size()) return fail(error, "unknown control action");
    if (!settings_key_bindable(key)) return fail(error, "that key is reserved or unsupported");
    for (std::size_t i = 0; i < settings.bindings.keys.size(); ++i) {
        if (i != index && settings.bindings.keys[i] == key) {
            return fail(error, "that key is already assigned");
        }
    }
    settings.bindings.keys[index] = key;
    return true;
}

bool settings_validate(const Settings& s, std::string& error) {
    error.clear();
    for (std::size_t i = 0; i < s.bindings.keys.size(); ++i) {
        if (!settings_key_bindable(s.bindings.keys[i])) return fail(error, "key binding is reserved or unsupported");
        for (std::size_t j = i + 1u; j < s.bindings.keys.size(); ++j) {
            if (s.bindings.keys[i] == s.bindings.keys[j]) return fail(error, "key bindings must be unique");
        }
    }
    if (!std::isfinite(s.master_volume) || s.master_volume < 0.0f || s.master_volume > 1.0f) {
        return fail(error, "master_volume out of range");
    }
    if (!std::isfinite(s.mouse_sensitivity) || s.mouse_sensitivity < 0.02f ||
        s.mouse_sensitivity > 0.50f) {
        return fail(error, "mouse_sensitivity out of range");
    }
    if (!std::isfinite(s.fov_degrees) || s.fov_degrees < 40.0f || s.fov_degrees > 110.0f) {
        return fail(error, "fov_degrees out of range");
    }
    if (!std::isfinite(s.brightness) || s.brightness < 0.5f || s.brightness > 2.0f) {
        return fail(error, "brightness out of range");
    }
    if (!std::isfinite(s.crt_amount) || s.crt_amount < 0.0f || s.crt_amount > 1.0f) {
        return fail(error, "crt_amount out of range");
    }
    if (!std::isfinite(s.vertex_snap_amount) || s.vertex_snap_amount < 0.0f ||
        s.vertex_snap_amount > 1.0f) {
        return fail(error, "vertex_snap_amount out of range");
    }
    const struct {
        const char* name;
        float value;
        float low;
        float high;
    } ranges[] = {
        {"effects_volume", s.effects_volume, 0.0f, 1.0f},
        {"interface_volume", s.interface_volume, 0.0f, 1.0f},
        {"gamma", s.gamma, 0.7f, 1.5f},
        {"vignette", s.vignette, 0.0f, 1.0f},
        {"frame_limit", s.frame_limit, 0.0f, 240.0f},
        {"render_height", s.render_height, 180.0f, 540.0f},
        {"window_height", s.window_height, 540.0f, 2160.0f},
    };
    for (const auto& range : ranges) {
        if (!std::isfinite(range.value) || range.value < range.low || range.value > range.high) {
            return fail(error, std::string(range.name) + " out of range");
        }
    }
    return true;
}

bool settings_to_json(const Settings& s, std::string& output, std::string& error) {
    if (!settings_validate(s, error)) return false;
    std::string out;
    out += "{\n";
    out += "  \"version\": " + std::to_string(kSettingsVersion) + ",\n";
    out += "  \"master_volume\": " + number_text(s.master_volume) + ",\n";
    out += "  \"muted\": " + std::string(s.muted ? "true" : "false") + ",\n";
    out += "  \"mouse_sensitivity\": " + number_text(s.mouse_sensitivity) + ",\n";
    out += "  \"invert_y\": " + std::string(s.invert_y ? "true" : "false") + ",\n";
    out += "  \"fov_degrees\": " + number_text(s.fov_degrees) + ",\n";
    out += "  \"brightness\": " + number_text(s.brightness) + ",\n";
    out += "  \"crt_amount\": " + number_text(s.crt_amount) + ",\n";
    out += "  \"fullscreen\": " + std::string(s.fullscreen ? "true" : "false") + ",\n";
    out += "  \"vsync\": " + std::string(s.vsync ? "true" : "false") + ",\n";
    out += "  \"head_bob\": " + std::string(s.head_bob ? "true" : "false") + ",\n";
    out += "  \"vertex_snap_amount\": " + number_text(s.vertex_snap_amount) + ",\n";
    out += "  \"four_three_mode\": " + std::string(s.four_three_mode ? "true" : "false") + ",\n";
    out += "  \"effects_volume\": " + number_text(s.effects_volume) + ",\n";
    out += "  \"interface_volume\": " + number_text(s.interface_volume) + ",\n";
    out += "  \"gamma\": " + number_text(s.gamma) + ",\n";
    out += "  \"vignette\": " + number_text(s.vignette) + ",\n";
    out += "  \"frame_limit\": " + number_text(s.frame_limit) + ",\n";
    out += "  \"render_height\": " + number_text(s.render_height) + ",\n";
    out += "  \"window_height\": " + number_text(s.window_height) + ",\n";
    out += "  \"show_fps\": " + std::string(s.show_fps ? "true" : "false") + ",\n";
    out += "  \"crouch_toggle\": " + std::string(s.crouch_toggle ? "true" : "false") + ",\n";
    out += "  \"sound_captions\": " + std::string(s.sound_captions ? "true" : "false") + ",\n";
    out += "  \"key_bindings\": [";
    for (std::size_t i = 0; i < s.bindings.keys.size(); ++i) {
        if (i != 0u) out += ", ";
        out += std::to_string(s.bindings.keys[i]);
    }
    out += "]\n";
    out += "}\n";
    output = out;
    return true;
}

bool settings_from_json(const std::string& text, Settings& out, std::string& error) {
    error.clear();
    JsonValue root;
    if (!json_parse(text, root, error)) return false;
    if (!root.is_object()) return fail(error, "settings root must be an object");
    const JsonValue* version = root.member("version");
    if (version == nullptr || !version->is_number() || !std::isfinite(version->number) ||
        (version->number != 1.0 && version->number != 2.0 && version->number != 3.0 &&
         version->number != 4.0 && version->number != static_cast<double>(kSettingsVersion))) {
        return fail(error, "unsupported settings version");
    }
    const int file_version = static_cast<int>(version->number);

    Settings parsed;
    if (!read_number(root, "master_volume", parsed.master_volume, error) ||
        !read_bool(root, "muted", parsed.muted, error) ||
        !read_number(root, "mouse_sensitivity", parsed.mouse_sensitivity, error) ||
        !read_bool(root, "invert_y", parsed.invert_y, error) ||
        !read_number(root, "fov_degrees", parsed.fov_degrees, error) ||
        !read_number(root, "brightness", parsed.brightness, error) ||
        (file_version >= 2 && !read_number(root, "crt_amount", parsed.crt_amount, error)) ||
        !read_bool(root, "fullscreen", parsed.fullscreen, error) ||
        !read_bool(root, "vsync", parsed.vsync, error) ||
        !read_bool(root, "head_bob", parsed.head_bob, error) ||
        !read_number(root, "vertex_snap_amount", parsed.vertex_snap_amount, error) ||
        !read_bool(root, "four_three_mode", parsed.four_three_mode, error)) {
        return false;
    }
    if (file_version >= 3 &&
        (!read_number(root, "effects_volume", parsed.effects_volume, error) ||
         !read_number(root, "interface_volume", parsed.interface_volume, error) ||
         !read_number(root, "gamma", parsed.gamma, error) ||
         !read_number(root, "vignette", parsed.vignette, error) ||
         !read_number(root, "frame_limit", parsed.frame_limit, error) ||
         !read_number(root, "render_height", parsed.render_height, error) ||
         !read_number(root, "window_height", parsed.window_height, error) ||
         !read_bool(root, "show_fps", parsed.show_fps, error) ||
         !read_bool(root, "crouch_toggle", parsed.crouch_toggle, error))) {
        return false;
    }
    if (file_version >= 4 &&
        (!read_bool(root, "sound_captions", parsed.sound_captions, error) ||
         !read_key_bindings(root, parsed.bindings, file_version, error))) return false;
    if (!settings_validate(parsed, error)) return false;
    out = parsed;
    return true;
}

bool settings_load(const std::string& path, Settings& out, std::string& error) {
    out = settings_defaults();
    error.clear();
    const std::filesystem::path file_path = std::filesystem::u8path(path);
    std::error_code ec;
    const bool exists = std::filesystem::exists(file_path, ec);
    if (ec) return fail(error, "could not inspect " + path);
    if (!exists) return false;

    std::ifstream file(file_path, std::ios::binary | std::ios::ate);
    if (!file) return fail(error, "could not open " + path);
    const std::streamoff length = file.tellg();
    if (length < 0 || static_cast<std::uint64_t>(length) > kMaxSettingsBytes) {
        return fail(error, "settings file is too large or could not be measured");
    }
    file.seekg(0, std::ios::beg);
    std::string text(static_cast<std::size_t>(length), '\0');
    if (!text.empty()) file.read(text.data(), length);
    if (!file) return fail(error, "could not read " + path);
    if (!settings_from_json(text, out, error)) {
        out = settings_defaults();
        return false;
    }
    return true;
}

bool settings_save(const std::string& path, const Settings& settings, std::string& error) {
    std::string text;
    if (!settings_to_json(settings, text, error)) return false;
    const std::filesystem::path target = std::filesystem::u8path(path);
    const std::filesystem::path parent = target.parent_path();
    if (!parent.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(parent, ec);
        if (ec) return fail(error, "could not create " + parent.u8string());
    }

    return atomic_write_file(path, text, error);
}

}  // namespace sb
