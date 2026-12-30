#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "assets/map.h"
#include "core/math.h"
#include "game/settings.h"
#include "ui/menu.h"

namespace sb {

constexpr int kPostPresetCount = 4;

struct FailedInfo {
    bool visible = false;
    int attempts = 0;
};

struct HudInfo {
    const Settings* settings = nullptr;  // names the bound keys in hints
    bool visible = false;
    bool has_item = false;
    bool has_flashlight = false;
    const char* inventory_label = nullptr;
    const char* prompt_key = nullptr;
    const char* prompt_item_label = nullptr;
    const char* message_key = nullptr;
    const char* message_item_label = nullptr;
    const char* caption_text = nullptr;
    const char* caption_direction = nullptr;
    float battery = 1.0f;
    int batteries = 0;
    int throwables = 0;
    bool crouched = false;
    bool hidden = false;  // inside a hiding nook
    float awareness = 0.0f;  // how close the enemy is to spotting the player
    bool hunted = false;
    int fps = 0;  // 0 hides the counter
    const char* objective_key = nullptr;
};

// The readable-note overlay. Draws into the internal target after post, like
// the menu; `text` is the level-authored note body (no wrapping applied yet).
struct NoteInfo {
    const Settings* settings = nullptr;  // names the bound keys in hints
    bool visible = false;
    const char* text = nullptr;
    const char* label = nullptr;  // note pickup label, shown as the heading
};

struct PlanInfo {
    const Settings* settings = nullptr;  // names the bound keys in hints
    bool visible = false;
    int cursor = -1;
    int lines_in_hand = 0;
    uint32_t visited_rooms = 0;
    const char* result_key = nullptr;
    Vec3 player_pos{};
    float player_yaw = 0.0f;
    std::vector<std::string> notes;
};

struct OverlayInfo {
    bool visible = false;
    float fps = 0.0f;
    float frame_ms = 0.0f;
    int tick = 0;
    int draw_calls = 0;
    int triangles = 0;
    int meshes = 0;
    int textures = 0;
    Vec3 player_pos{};
    bool noclip = false;
    int preset_index = 0;
    float snap = 0.0f;
    float affine = 0.0f;
    float quantize = 0.0f;
    float vignette = 0.0f;
    float crt_amount = 0.0f;
    float brightness = 1.0f;
    float fov = 70.0f;
    bool post_enabled = true;
    bool four_three_mode = false;
    int enemy_count = 0;
    char enemy_lines[8][128]{};
};

// Both draw with raylib's default 2D shader. The menu draws into the internal
// target after post; the overlay draws into the window after the blit.
void ui_draw_menu(const RuntimeMap& map, const MenuState& menu, const Settings& settings, int width, int height);
void ui_draw_hud(const RuntimeMap& map, const HudInfo& info, int width, int height);
void ui_draw_overlay(const RuntimeMap& map, const OverlayInfo& info, int width, int height);
void ui_draw_failed(const RuntimeMap& map, const FailedInfo& info, int width, int height);
void ui_draw_note(const RuntimeMap& map, const NoteInfo& info, int width, int height);
void ui_draw_plan(const RuntimeMap& map, const PlanInfo& info, int width, int height);

}  // namespace sb
