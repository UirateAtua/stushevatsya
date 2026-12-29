#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace sb {

constexpr int kSettingsVersion = 5;

// User settings persisted as versioned JSON. All fields are validated on load;
// a corrupt file or an unknown version is discarded for defaults.
enum class ControlAction : uint8_t {
    MoveForward = 0,
    MoveBackward,
    MoveLeft,
    MoveRight,
    Interact,
    Flashlight,
    Sprint,
    Crouch,
    UseBattery,
    ThrowItem,
    Inventory,
    Plan,
    Count,
};

constexpr std::size_t kControlActionCount = static_cast<std::size_t>(ControlAction::Count);

struct KeyBindings {
    // Raylib/GLFW key codes; kept as integers so game_core stays platform-free.
    std::array<int, kControlActionCount> keys{{87, 83, 65, 68, 69, 70, 340, 341, 82, 71, 73, 81}};
};

struct Settings {
    KeyBindings bindings{};
    bool sound_captions = true;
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
    // Added in version 3.
    float effects_volume = 1.0f;     // world sounds, 0..1
    float interface_volume = 1.0f;   // menu clicks, 0..1
    float gamma = 1.0f;              // 0.7..1.5
    float vignette = 0.0f;           // 0..1
    float frame_limit = 0.0f;        // 0 = none, else 30..240
    float render_height = 216.0f;    // target internal height, 180..540
    float window_height = 720.0f;    // windowed mode size, 16:9
    bool show_fps = false;
    bool crouch_toggle = false;
};

Settings settings_defaults();
int settings_key_binding(const Settings& settings, ControlAction action);
bool settings_key_bindable(int key);
bool settings_set_key_binding(Settings& settings, ControlAction action, int key, std::string& error);

bool settings_validate(const Settings& settings, std::string& error);
bool settings_to_json(const Settings& settings, std::string& output, std::string& error);
bool settings_from_json(const std::string& text, Settings& out, std::string& error);

// Missing files return defaults with an empty error and `false`. Invalid files
// fill defaults, set `error`, and return `false`.
bool settings_load(const std::string& path, Settings& out, std::string& error);

// Writes the whole file beside the destination and renames it into place.
bool settings_save(const std::string& path, const Settings& settings, std::string& error);

}  // namespace sb
