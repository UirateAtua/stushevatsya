#include "ui/draw.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "raylib.h"

namespace sb {
namespace {

const Color kPanel{4, 8, 8, 215};
const Color kPanelSolid{3, 6, 6, 232};
const Color kBorder{96, 138, 104, 235};
const Color kText{236, 244, 228, 255};
const Color kDimText{172, 190, 168, 255};
const Color kDisabled{104, 116, 104, 255};
const Color kAccent{196, 240, 166, 255};
const Color kSelect{56, 92, 64, 245};

// The default raylib font has a 10 px base cell. Using exact multiples keeps
// glyphs crisp at internal resolution instead of resampling to uneven widths.
constexpr float kBodyText = 10.0f;
constexpr float kHeadingText = 20.0f;

const char* text(const RuntimeMap& map, const char* key) {
    const std::string* value = map_string(map, key);
    return value != nullptr ? value->c_str() : key;
}

Vector2 text_size(Font font, const char* value, float size, float spacing) {
    return MeasureTextEx(font, value, size, spacing);
}

void draw_text(Font font, const char* value, float x, float y, float size, Color color, float spacing = 1.0f) {
    DrawTextEx(font, value, Vector2{std::round(x), std::round(y)}, size, spacing, color);
}

void draw_centered(Font font, const char* value, float cx, float y, float size, Color color, float spacing = 1.0f) {
    const Vector2 size_px = text_size(font, value, size, spacing);
    draw_text(font, value, std::round(cx - size_px.x * 0.5f), y, size, color, spacing);
}

void draw_centered_boxed(Font font, const char* value, float cx, float y, float size, Color color, float spacing,
                         Color background, float padding_x, float padding_y) {
    const Vector2 size_px = text_size(font, value, size, spacing);
    const float x = std::round(cx - size_px.x * 0.5f);
    DrawRectangle(static_cast<int>(x - padding_x), static_cast<int>(y - padding_y),
                  static_cast<int>(size_px.x + padding_x * 2.0f), static_cast<int>(size + padding_y * 2.0f),
                  background);
    draw_text(font, value, x, y, size, color, spacing);
}

const char* toggle_text(const RuntimeMap& map, bool value) {
    return text(map, value ? "toggle_on" : "toggle_off");
}

struct SettingsLabel {
    SettingsRow row;
    const char* key;
};

const SettingsLabel kSettingsLabels[] = {
    {SettingsRow::Volume, "settings_volume"},
    {SettingsRow::Mute, "settings_mute"},
    {SettingsRow::Sensitivity, "settings_sensitivity"},
    {SettingsRow::InvertY, "settings_invert_y"},
    {SettingsRow::Fov, "settings_fov"},
    {SettingsRow::Brightness, "settings_brightness"},
    {SettingsRow::Crt, "settings_crt"},
    {SettingsRow::Fullscreen, "settings_fullscreen"},
    {SettingsRow::Vsync, "settings_vsync"},
    {SettingsRow::HeadBob, "settings_head_bob"},
    {SettingsRow::VertexSnap, "settings_vertex_snap"},
    {SettingsRow::FourThree, "settings_four_three"},
    {SettingsRow::Back, "settings_back"},
};

void format_setting_value(const RuntimeMap& map, SettingsRow row, const Settings& settings, char* buffer,
                          std::size_t size) {
    buffer[0] = '\0';
    switch (row) {
        case SettingsRow::Volume:
            std::snprintf(buffer, size, "%d%%", static_cast<int>(std::lround(settings.master_volume * 100.0f)));
            break;
        case SettingsRow::Mute:
            std::snprintf(buffer, size, "%s", toggle_text(map, settings.muted));
            break;
        case SettingsRow::Sensitivity:
            std::snprintf(buffer, size, "%.2f", static_cast<double>(settings.mouse_sensitivity));
            break;
        case SettingsRow::InvertY:
            std::snprintf(buffer, size, "%s", toggle_text(map, settings.invert_y));
            break;
        case SettingsRow::Fov:
            std::snprintf(buffer, size, "%.0f", static_cast<double>(settings.fov_degrees));
            break;
        case SettingsRow::Brightness:
            std::snprintf(buffer, size, "%.2f", static_cast<double>(settings.brightness));
            break;
        case SettingsRow::Crt:
            std::snprintf(buffer, size, "%.2f", static_cast<double>(settings.crt_amount));
            break;
        case SettingsRow::Fullscreen:
            std::snprintf(buffer, size, "%s", toggle_text(map, settings.fullscreen));
            break;
        case SettingsRow::Vsync:
            std::snprintf(buffer, size, "%s", toggle_text(map, settings.vsync));
            break;
        case SettingsRow::HeadBob:
            std::snprintf(buffer, size, "%s", toggle_text(map, settings.head_bob));
            break;
        case SettingsRow::VertexSnap:
            std::snprintf(buffer, size, "%.2f", static_cast<double>(settings.vertex_snap_amount));
            break;
        case SettingsRow::FourThree:
            std::snprintf(buffer, size, "%s", toggle_text(map, settings.four_three_mode));
            break;
        case SettingsRow::Back:
        case SettingsRow::Count:
            break;
    }
}

const char* main_item_key(int index, bool title_screen) {
    if (title_screen) {
        switch (index) {
            case 0: return "menu_start";
            case 1: return "menu_continue";
            case 2: return "menu_settings";
            case 3: return "menu_controls";
            case 4: return "menu_quit";
            default: return "menu_start";
        }
    }
    switch (index) {
        case 0: return "menu_resume";
        case 1: return "menu_save";
        case 2: return "menu_load";
        case 3: return "menu_settings";
        case 4: return "menu_controls";
        case 5: return "menu_quit";
        default: return "menu_resume";
    }
}

void draw_page_backdrop(int width, int height) {
    DrawRectangle(0, 0, width, height, kPanel);
    const int border = 2;
    DrawRectangleLines(border, border, width - border * 2, height - border * 2, kBorder);
    DrawRectangle(8, 8, width - 16, 1, kBorder);
}

void draw_page_heading(Font font, const RuntimeMap& map, const char* key, float cx, float y) {
    draw_centered(font, text(map, key), cx, y, kHeadingText, kAccent, 2.0f);
}

float page_margin(float w) {
    return std::round(std::max(18.0f, w * 0.09f));
}

}  // namespace

void ui_draw_menu(const RuntimeMap& map, const MenuState& menu, const Settings& settings, int width, int height) {
    if (menu.page == MenuPage::Closed || width <= 0 || height <= 0) return;
    const Font font = GetFontDefault();
    const float w = static_cast<float>(width);
    const float h = static_cast<float>(height);
    const float margin = page_margin(w);
    const float hint_y = h - 14.0f;

    draw_page_backdrop(width, height);

    if (menu.page == MenuPage::Main) {
        const char* heading = menu.title_screen ? map.title.c_str() : text(map, "menu_title");
        const float heading_y = std::max(6.0f, std::round(h * 0.13f));
        draw_centered(font, heading, w * 0.5f, heading_y, kHeadingText, kAccent, 2.0f);
        const float line_y = heading_y + 27.0f;
        DrawRectangle(static_cast<int>(margin), static_cast<int>(line_y),
                      static_cast<int>(w - margin * 2.0f), 1, kBorder);

        const float status_y = h - 30.0f;
        const float top = line_y + 13.0f;
        const float bottom = status_y - 12.0f;
        const int count = menu_main_item_count(menu);
        int step = 20;
        if (count > 1) {
            const int fit = static_cast<int>((bottom - top - kBodyText) / static_cast<float>(count - 1));
            step = std::max(14, std::min(20, fit));
        }
        const float total_h = static_cast<float>(step * (count - 1)) + kBodyText;
        const float start_y = std::round(top + std::max(0.0f, (bottom - top - total_h) * 0.5f));
        const float bar_w = std::min(w - margin * 2.0f, 220.0f);
        const float bar_x = std::round((w - bar_w) * 0.5f);

        for (int i = 0; i < count; ++i) {
            const float y = start_y + static_cast<float>(step * i);
            const bool enabled = menu_main_item_enabled(menu, i);
            if (i == menu.main_index && enabled) {
                DrawRectangle(static_cast<int>(bar_x), static_cast<int>(y - 2.0f), static_cast<int>(bar_w), 14,
                              kSelect);
                DrawRectangle(static_cast<int>(bar_x), static_cast<int>(y - 2.0f), 2, 14, kAccent);
            }
            const Color color = !enabled ? kDisabled : (i == menu.main_index ? kText : kDimText);
            draw_centered(font, text(map, main_item_key(i, menu.title_screen)), w * 0.5f, y, kBodyText,
                          color, 1.0f);
        }
        if (!menu.status_text.empty()) {
            draw_centered(font, menu.status_text.c_str(), w * 0.5f, status_y, kBodyText, kAccent, 1.0f);
        }
        draw_centered(font, text(map, menu.title_screen ? "menu_hint_title" : "menu_hint"), w * 0.5f,
                      hint_y, kBodyText, kDimText, 1.0f);
        return;
    }

    if (menu.page == MenuPage::Controls) {
        draw_page_heading(font, map, "controls_title", w * 0.5f, 4.0f);
        DrawRectangle(static_cast<int>(margin), 29, static_cast<int>(w - margin * 2.0f), 1, kBorder);
        static const char* const kControlKeys[] = {
            "controls_move", "controls_look", "controls_speed",
            "controls_interact", "controls_flashlight", "controls_pause",
        };
        const float top = 40.0f;
        const float bottom = hint_y - 8.0f;
        constexpr int kRows = 6;
        int step = 20;
        const int fit = static_cast<int>((bottom - top - kBodyText) / static_cast<float>(kRows - 1));
        step = std::max(14, std::min(20, fit));
        const float total_h = static_cast<float>(step * (kRows - 1)) + kBodyText;
        const float start_y = std::round(top + std::max(0.0f, (bottom - top - total_h) * 0.5f));
        for (int i = 0; i < kRows; ++i) {
            draw_centered(font, text(map, kControlKeys[i]), w * 0.5f, start_y + static_cast<float>(step * i),
                          kBodyText, kText, 1.0f);
        }
        draw_centered(font, text(map, "controls_hint"), w * 0.5f, hint_y, kBodyText, kDimText, 1.0f);
        return;
    }

    draw_page_heading(font, map, "settings_title", w * 0.5f, 4.0f);
    DrawRectangle(static_cast<int>(margin), 29, static_cast<int>(w - margin * 2.0f), 1, kBorder);

    const int row_count = settings_row_count();
    const float top = 38.0f;
    const float bottom = hint_y - 8.0f;
    int row_step = 14;
    if (row_count > 1) {
        const int fit = static_cast<int>((bottom - top - kBodyText) / static_cast<float>(row_count - 1));
        row_step = std::max(12, std::min(14, fit));
    }
    const float total_h = static_cast<float>(row_step * (row_count - 1)) + kBodyText;
    const float start_y = std::round(top + std::max(0.0f, (bottom - top - total_h) * 0.5f));
    const float bar_x = std::max(8.0f, margin - 8.0f);
    const float bar_w = w - bar_x * 2.0f;
    for (int i = 0; i < row_count; ++i) {
        const SettingsRow row = static_cast<SettingsRow>(i);
        const char* label = text(map, kSettingsLabels[i].key);
        const float y = start_y + static_cast<float>(row_step * i);
        if (i == menu.settings_index) {
            DrawRectangle(static_cast<int>(bar_x), static_cast<int>(y - 2.0f), static_cast<int>(bar_w), 14,
                          kSelect);
            DrawRectangle(static_cast<int>(bar_x), static_cast<int>(y - 2.0f), 2, 14, kAccent);
        }
        const Color color = i == menu.settings_index ? kText : kDimText;
        draw_text(font, label, margin, y, kBodyText, color, 1.0f);
        if (row != SettingsRow::Back) {
            char value[32];
            format_setting_value(map, row, settings, value, sizeof(value));
            const Vector2 size = text_size(font, value, kBodyText, 1.0f);
            draw_text(font, value, w - margin - size.x, y, kBodyText,
                      i == menu.settings_index ? kAccent : kDimText, 1.0f);
        }
    }
    draw_centered(font, text(map, "settings_hint"), w * 0.5f, hint_y, kBodyText, kDimText, 1.0f);
}

void ui_draw_failed(const RuntimeMap& map, const FailedInfo& info, int width, int height) {
    if (!info.visible || width <= 0 || height <= 0) return;
    const Font font = GetFontDefault();
    const float w = static_cast<float>(width);
    const float h = static_cast<float>(height);
    DrawRectangle(0, 0, width, height, Color{3, 5, 5, 224});
    DrawRectangleLines(5, 5, width - 10, height - 10, Color{120, 66, 66, 235});
    draw_centered(font, text(map, "failed_title"), w * 0.5f, std::round(h * 0.27f), kHeadingText,
                  Color{222, 108, 96, 255}, 2.0f);
    draw_centered(font, text(map, "failed_body"), w * 0.5f, std::round(h * 0.44f), kBodyText, kText, 1.0f);
    char attempts[64];
    std::snprintf(attempts, sizeof(attempts), "%s: %d", text(map, "failed_count"), info.attempts);
    draw_centered(font, attempts, w * 0.5f, std::round(h * 0.57f), kBodyText, kDimText, 1.0f);
    const char* retry = text(map, "failed_retry");
    const float retry_y = std::round(h * 0.71f);
    const Vector2 size_px = text_size(font, retry, kBodyText, 1.0f);
    const float box_w = size_px.x + 28.0f;
    const float box_x = std::round(w * 0.5f - box_w * 0.5f);
    DrawRectangle(static_cast<int>(box_x), static_cast<int>(retry_y - 3.0f), static_cast<int>(box_w), 16, kSelect);
    DrawRectangle(static_cast<int>(box_x), static_cast<int>(retry_y - 3.0f), 2, 16, kAccent);
    draw_centered(font, retry, w * 0.5f, retry_y, kBodyText, kText, 1.0f);
}

void ui_draw_hud(const RuntimeMap& map, const HudInfo& info, int width, int height) {
    if (!info.visible || width <= 0 || height <= 0) return;
    const Font font = GetFontDefault();
    const float h = static_cast<float>(height);
    const float panel_y = std::max(5.0f, h - 30.0f);
    const char* inventory_label = text(map, "hud_inventory");
    const Vector2 label_size = text_size(font, inventory_label, kBodyText, 1.0f);
    const char* item = info.has_item && info.inventory_label != nullptr
                           ? info.inventory_label
                           : text(map, "hud_empty");
    const Vector2 item_size = text_size(font, item, kBodyText, 1.0f);
    const int panel_w = static_cast<int>(12.0f + label_size.x + 8.0f + item_size.x + 10.0f);
    const float item_x = 12.0f + label_size.x + 8.0f;
    DrawRectangle(6, static_cast<int>(panel_y), panel_w, 22, kPanelSolid);
    DrawRectangleLines(6, static_cast<int>(panel_y), panel_w, 22, kBorder);
    draw_text(font, inventory_label, 12.0f, panel_y + 6.0f, kBodyText, kDimText, 1.0f);
    draw_text(font, item, item_x, panel_y + 6.0f, kBodyText, info.has_item ? kAccent : kDimText, 1.0f);

    if (info.message_key != nullptr) {
        draw_centered_boxed(font, text(map, info.message_key), static_cast<float>(width) * 0.5f,
                            h - 62.0f, kBodyText, kAccent, 1.0f, kPanelSolid, 6.0f, 3.0f);
    }
    if (info.prompt_key != nullptr) {
        char prompt[128];
        if (info.prompt_item_label != nullptr && info.prompt_item_label[0] != '\0') {
            std::snprintf(prompt, sizeof(prompt), "%s  %s", text(map, info.prompt_key),
                          info.prompt_item_label);
        } else {
            std::snprintf(prompt, sizeof(prompt), "%s", text(map, info.prompt_key));
        }
        draw_centered_boxed(font, prompt, static_cast<float>(width) * 0.5f, h - 44.0f, kBodyText, kText, 1.0f,
                            kPanelSolid, 6.0f, 3.0f);
    }
}

void ui_draw_overlay(const RuntimeMap& map, const OverlayInfo& info, int width, int height) {
    if (!info.visible || width <= 0 || height <= 0) return;
    const Font font = GetFontDefault();
    const float box_w = std::min(640.0f, static_cast<float>(width) - 24.0f);
    const float line_h = 22.0f;
    const float box_h = 46.0f + 20.0f * line_h + 8.0f;
    const float x0 = 12.0f;
    const float y0 = 12.0f;

    DrawRectangle(static_cast<int>(x0), static_cast<int>(y0), static_cast<int>(box_w), static_cast<int>(box_h),
                  kPanelSolid);
    DrawRectangleLines(static_cast<int>(x0), static_cast<int>(y0), static_cast<int>(box_w), static_cast<int>(box_h),
                       kBorder);
    DrawRectangle(static_cast<int>(x0) + 1, static_cast<int>(y0) + 1, 3, static_cast<int>(box_h) - 2, kAccent);
    draw_text(font, text(map, "overlay_title"), x0 + 16.0f, y0 + 10.0f, 20.0f, kAccent, 1.0f);

    const float label_x = x0 + 16.0f;
    const float value_x = x0 + 236.0f;
    const float text_size_value = 20.0f;
    float y = y0 + 40.0f;
    char buffer[96];

    const auto row = [&](const char* label, const char* value) {
        draw_text(font, label, label_x, y, text_size_value, kDimText, 1.0f);
        draw_text(font, value, value_x, y, text_size_value, kText, 1.0f);
        y += line_h;
    };

    std::snprintf(buffer, sizeof(buffer), "%.1f", static_cast<double>(info.fps));
    row(text(map, "overlay_fps"), buffer);
    std::snprintf(buffer, sizeof(buffer), "%.2f", static_cast<double>(info.frame_ms));
    row(text(map, "overlay_frame"), buffer);
    std::snprintf(buffer, sizeof(buffer), "%d", info.tick);
    row(text(map, "overlay_tick"), buffer);
    std::snprintf(buffer, sizeof(buffer), "%d", info.draw_calls);
    row(text(map, "overlay_draws"), buffer);
    std::snprintf(buffer, sizeof(buffer), "%d", info.triangles);
    row(text(map, "overlay_triangles"), buffer);
    std::snprintf(buffer, sizeof(buffer), "%d", info.meshes);
    row(text(map, "overlay_meshes"), buffer);
    std::snprintf(buffer, sizeof(buffer), "%d", info.textures);
    row(text(map, "overlay_textures"), buffer);
    std::snprintf(buffer, sizeof(buffer), "%.2f, %.2f, %.2f", static_cast<double>(info.player_pos.x),
                  static_cast<double>(info.player_pos.y), static_cast<double>(info.player_pos.z));
    row(text(map, "overlay_player"), buffer);
    row(text(map, "overlay_noclip"), toggle_text(map, info.noclip));
    row(text(map, "overlay_map"), map.name.c_str());
    row(text(map, "overlay_post"), toggle_text(map, info.post_enabled));

    static const char* const kPresetKeys[kPostPresetCount] = {
        "preset_default", "preset_clean", "preset_warped", "preset_flat",
    };
    const int preset = std::clamp(info.preset_index, 0, kPostPresetCount - 1);
    row(text(map, "overlay_preset"), text(map, kPresetKeys[preset]));

    std::snprintf(buffer, sizeof(buffer), "%.2f", static_cast<double>(info.snap));
    row(text(map, "overlay_snap"), buffer);
    std::snprintf(buffer, sizeof(buffer), "%.2f", static_cast<double>(info.affine));
    row(text(map, "overlay_affine"), buffer);
    std::snprintf(buffer, sizeof(buffer), "%.2f", static_cast<double>(info.quantize));
    row(text(map, "overlay_quantize"), buffer);
    std::snprintf(buffer, sizeof(buffer), "%.2f", static_cast<double>(info.vignette));
    row(text(map, "overlay_vignette"), buffer);
    std::snprintf(buffer, sizeof(buffer), "%.2f", static_cast<double>(info.crt_amount));
    row(text(map, "overlay_crt"), buffer);
    std::snprintf(buffer, sizeof(buffer), "%.2f", static_cast<double>(info.brightness));
    row(text(map, "overlay_brightness"), buffer);
    std::snprintf(buffer, sizeof(buffer), "%.0f", static_cast<double>(info.fov));
    row(text(map, "overlay_fov"), buffer);
    row(text(map, "overlay_four_three"), toggle_text(map, info.four_three_mode));
    (void)height;
}

}  // namespace sb
