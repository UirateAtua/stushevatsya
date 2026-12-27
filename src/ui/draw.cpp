#include "ui/draw.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "raylib.h"

namespace sb {
namespace {

const Color kPanel{5, 9, 9, 205};
const Color kBorder{70, 102, 78, 220};
const Color kText{210, 224, 202, 255};
const Color kDimText{126, 144, 126, 255};
const Color kAccent{166, 224, 146, 255};
const Color kSelect{48, 78, 58, 235};

const char* text(const RuntimeMap& map, const char* key) {
    const std::string* value = map_string(map, key);
    return value != nullptr ? value->c_str() : key;
}

Vector2 text_size(Font font, const char* value, float size, float spacing) {
    return MeasureTextEx(font, value, size, spacing);
}

void draw_text(Font font, const char* value, float x, float y, float size, Color color, float spacing = 1.0f) {
    DrawTextEx(font, value, Vector2{x, y}, size, spacing, color);
}

void draw_centered(Font font, const char* value, float cx, float y, float size, Color color, float spacing = 1.0f) {
    const Vector2 size_px = text_size(font, value, size, spacing);
    draw_text(font, value, std::round(cx - size_px.x * 0.5f), y, size, color, spacing);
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

}  // namespace

void ui_draw_menu(const RuntimeMap& map, const MenuState& menu, const Settings& settings, int width, int height) {
    if (menu.page == MenuPage::Closed || width <= 0 || height <= 0) return;
    const Font font = GetFontDefault();
    const float w = static_cast<float>(width);
    const float h = static_cast<float>(height);

    DrawRectangle(0, 0, width, height, kPanel);
    const int border = 2;
    DrawRectangle(border, border, width - border * 2, height - border * 2, Color{0, 0, 0, 0});
    DrawRectangleLines(border, border, width - border * 2, height - border * 2, kBorder);
    DrawRectangle(8, 8, width - 16, 1, kBorder);

    const float margin = std::max(18.0f, w * 0.09f);

    if (menu.page == MenuPage::Main) {
        const char* heading = menu.title_screen ? map.title.c_str() : text(map, "menu_title");
        draw_centered(font, heading, w * 0.5f, 58.0f, 22.0f, kAccent, 2.0f);
        DrawRectangle(static_cast<int>(margin), 88, static_cast<int>(w - margin * 2.0f), 1, kBorder);

        const float item_y = menu.title_screen ? 102.0f : 96.0f;
        const float item_step = menu.title_screen ? 21.0f : 17.0f;
        const float bar_w = std::min(w - margin * 2.0f, 210.0f);
        const float bar_x = std::round((w - bar_w) * 0.5f);
        for (int i = 0; i < menu_main_item_count(menu); ++i) {
            const float y = item_y + item_step * static_cast<float>(i);
            const bool enabled = menu_main_item_enabled(menu, i);
            if (i == menu.main_index && enabled) {
                DrawRectangle(static_cast<int>(bar_x), static_cast<int>(y - 3.0f), static_cast<int>(bar_w), 16,
                              kSelect);
                DrawRectangle(static_cast<int>(bar_x), static_cast<int>(y - 3.0f), 2, 16, kAccent);
            }
            const Color color = !enabled ? Color{76, 84, 76, 255}
                                         : (i == menu.main_index ? kText : kDimText);
            draw_centered(font, text(map, main_item_key(i, menu.title_screen)), w * 0.5f, y, 12.0f,
                          color, 1.0f);
        }
        if (!menu.status_text.empty()) {
            draw_centered(font, menu.status_text.c_str(), w * 0.5f, h - 42.0f, 9.0f, kAccent, 0.5f);
        }
        draw_centered(font, text(map, menu.title_screen ? "menu_hint_title" : "menu_hint"), w * 0.5f,
                      h - 25.0f, 9.0f, kDimText, 0.5f);
        return;
    }

    if (menu.page == MenuPage::Controls) {
        draw_centered(font, text(map, "controls_title"), w * 0.5f, 30.0f, 18.0f, kAccent, 2.0f);
        DrawRectangle(static_cast<int>(margin), 58, static_cast<int>(w - margin * 2.0f), 1, kBorder);
        static const char* const kControlKeys[] = {
            "controls_move", "controls_look", "controls_speed",
            "controls_interact", "controls_flashlight", "controls_pause",
        };
        const float row_y = 78.0f;
        const float row_step = 18.0f;
        for (int i = 0; i < 6; ++i) {
            draw_centered(font, text(map, kControlKeys[i]), w * 0.5f, row_y + row_step * static_cast<float>(i),
                          11.0f, kText, 0.5f);
        }
        draw_centered(font, text(map, "controls_hint"), w * 0.5f, h - 25.0f, 9.0f, kDimText, 0.5f);
        return;
    }

    draw_centered(font, text(map, "settings_title"), w * 0.5f, 16.0f, 16.0f, kAccent, 2.0f);
    DrawRectangle(static_cast<int>(margin), 36, static_cast<int>(w - margin * 2.0f), 1, kBorder);

    const float row_y = 44.0f;
    const float row_step = 13.0f;
    const float label_size = 10.0f;
    const float bar_x = std::max(8.0f, margin - 8.0f);
    const float bar_w = w - bar_x * 2.0f;
    const int row_count = settings_row_count();
    for (int i = 0; i < row_count; ++i) {
        const SettingsRow row = static_cast<SettingsRow>(i);
        const char* label = text(map, kSettingsLabels[i].key);
        const float y = row_y + row_step * static_cast<float>(i);
        if (i == menu.settings_index) {
            DrawRectangle(static_cast<int>(bar_x), static_cast<int>(y - 1.5f), static_cast<int>(bar_w), 13,
                          kSelect);
            DrawRectangle(static_cast<int>(bar_x), static_cast<int>(y - 1.5f), 2, 13, kAccent);
        }
        const Color color = i == menu.settings_index ? kText : kDimText;
        draw_text(font, label, margin, y, label_size, color, 0.5f);
        if (row != SettingsRow::Back) {
            char value[32];
            format_setting_value(map, row, settings, value, sizeof(value));
            const Vector2 size = text_size(font, value, label_size, 0.5f);
            draw_text(font, value, w - margin - size.x, y, label_size,
                      i == menu.settings_index ? kAccent : kDimText, 0.5f);
        }
    }
    draw_centered(font, text(map, "settings_hint"), w * 0.5f, h - 17.0f, 8.0f, kDimText, 0.5f);
}

void ui_draw_failed(const RuntimeMap& map, const FailedInfo& info, int width, int height) {
    if (!info.visible || width <= 0 || height <= 0) return;
    const Font font = GetFontDefault();
    const float w = static_cast<float>(width);
    const float h = static_cast<float>(height);
    DrawRectangle(0, 0, width, height, Color{3, 5, 5, 224});
    DrawRectangleLines(5, 5, width - 10, height - 10, Color{94, 55, 55, 220});
    draw_centered(font, text(map, "failed_title"), w * 0.5f, h * 0.31f, 25.0f,
                  Color{194, 92, 82, 255}, 2.0f);
    draw_centered(font, text(map, "failed_body"), w * 0.5f, h * 0.47f, 11.0f, kText, 0.5f);
    char attempts[64];
    std::snprintf(attempts, sizeof(attempts), "%s: %d", text(map, "failed_count"), info.attempts);
    draw_centered(font, attempts, w * 0.5f, h * 0.60f, 9.0f, kDimText, 0.5f);
    draw_centered(font, text(map, "failed_retry"), w * 0.5f, h * 0.73f, 11.0f,
                  Color{184, 203, 174, 255}, 1.0f);
}

void ui_draw_hud(const RuntimeMap& map, const HudInfo& info, int width, int height) {
    if (!info.visible || width <= 0 || height <= 0) return;
    const Font font = GetFontDefault();
    const float h = static_cast<float>(height);
    const float panel_y = std::max(5.0f, h - 29.0f);
    DrawRectangle(7, static_cast<int>(panel_y), 142, 22, kPanel);
    DrawRectangleLines(7, static_cast<int>(panel_y), 142, 22, kBorder);
    draw_text(font, text(map, "hud_inventory"), 13.0f, panel_y + 5.0f, 9.0f, kDimText, 0.5f);
    const char* item = info.has_item && info.inventory_label != nullptr
                           ? info.inventory_label
                           : text(map, "hud_empty");
    draw_text(font, item, 72.0f, panel_y + 5.0f, 9.0f, info.has_item ? kAccent : kDimText, 0.5f);

    if (info.message_key != nullptr) {
        draw_centered(font, text(map, info.message_key), static_cast<float>(width) * 0.5f,
                      panel_y - 23.0f, 9.0f, kAccent, 0.5f);
    }
    if (info.prompt_key != nullptr) {
        char prompt[128];
        if (info.prompt_item_label != nullptr && info.prompt_item_label[0] != '\0') {
            std::snprintf(prompt, sizeof(prompt), "%s  %s", text(map, info.prompt_key),
                          info.prompt_item_label);
        } else {
            std::snprintf(prompt, sizeof(prompt), "%s", text(map, info.prompt_key));
        }
        draw_centered(font, prompt, static_cast<float>(width) * 0.5f, h - 22.0f, 9.0f, kText, 0.5f);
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
                  kPanel);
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
        draw_text(font, label, label_x, y, text_size_value, kDimText, 0.5f);
        draw_text(font, value, value_x, y, text_size_value, kText, 0.5f);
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
