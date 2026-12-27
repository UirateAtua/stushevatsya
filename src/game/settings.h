#pragma once

#include <string>

namespace sb {

constexpr int kSettingsVersion = 2;

// User settings persisted as versioned JSON. All fields are validated on load;
// a corrupt file or an unknown version is discarded for defaults.
struct Settings {
    float master_volume = 0.8f;         // 0..1
    bool muted = false;
    float mouse_sensitivity = 0.12f;    // degrees per pixel
    bool invert_y = false;
    float fov_degrees = 70.0f;
    float brightness = 1.0f;
    float crt_amount = 0.30f;           // 0..1, subtle phosphor/scanline/curvature mix
    bool fullscreen = true;
    bool vsync = true;
    bool head_bob = true;
    float vertex_snap_amount = 1.0f;    // 0..1
    bool four_three_mode = false;
};

Settings settings_defaults();

bool settings_validate(const Settings& settings, std::string& error);
bool settings_to_json(const Settings& settings, std::string& output, std::string& error);
bool settings_from_json(const std::string& text, Settings& out, std::string& error);

// Missing files return defaults with an empty error and `false`. Invalid files
// fill defaults, set `error`, and return `false`.
bool settings_load(const std::string& path, Settings& out, std::string& error);

// Writes the whole file beside the destination and renames it into place.
bool settings_save(const std::string& path, const Settings& settings, std::string& error);

}  // namespace sb
