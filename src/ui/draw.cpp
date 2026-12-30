#include "ui/draw.h"

#include <vector>
#include <utility>
#include <string>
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

const char* settings_label_key(SettingsRow row) {
    switch (row) {
        case SettingsRow::Category: return "settings_category";
        case SettingsRow::Fullscreen: return "settings_fullscreen";
        case SettingsRow::WindowSize: return "settings_window_size";
        case SettingsRow::RenderHeight: return "settings_render_height";
        case SettingsRow::Vsync: return "settings_vsync";
        case SettingsRow::FrameLimit: return "settings_frame_limit";
        case SettingsRow::Fov: return "settings_fov";
        case SettingsRow::Brightness: return "settings_brightness";
        case SettingsRow::BrightnessCalibration: return "settings_brightness_calibration";
        case SettingsRow::Gamma: return "settings_gamma";
        case SettingsRow::Crt: return "settings_crt";
        case SettingsRow::Vignette: return "settings_vignette";
        case SettingsRow::VertexSnap: return "settings_vertex_snap";
        case SettingsRow::FourThree: return "settings_four_three";
        case SettingsRow::ShowFps: return "settings_show_fps";
        case SettingsRow::Volume: return "settings_volume";
        case SettingsRow::EffectsVolume: return "settings_effects_volume";
        case SettingsRow::InterfaceVolume: return "settings_interface_volume";
        case SettingsRow::Mute: return "settings_mute";
        case SettingsRow::SoundCaptions: return "settings_sound_captions";
        case SettingsRow::Sensitivity: return "settings_sensitivity";
        case SettingsRow::InvertY: return "settings_invert_y";
        case SettingsRow::HeadBob: return "settings_head_bob";
        case SettingsRow::CrouchToggle: return "settings_crouch_toggle";
        case SettingsRow::Reset: return "settings_reset";
        case SettingsRow::Back: return "settings_back";
    }
    return "settings_back";
}

void key_name(int key, char* out, std::size_t size) {
    if ((key >= 65 && key <= 90) || (key >= 48 && key <= 57)) {
        std::snprintf(out, size, "%c", key);
        return;
    }
    const char* name = key == 32 ? "SPACE" : key == 262 ? "RIGHT" :
                       key == 263 ? "LEFT" : key == 264 ? "DOWN" :
                       key == 265 ? "UP" : key == 340 ? "LSHIFT" :
                       key == 341 ? "LCTRL" : key == 342 ? "LALT" :
                       key == 344 ? "RSHIFT" : key == 345 ? "RCTRL" :
                       key == 346 ? "RALT" : "?";
    std::snprintf(out, size, "%s", name);
}

// Fills {interact}, {plan} and {move} with the player's current bindings.
std::string with_keys(std::string value, const Settings* settings) {
    const Settings fallback = settings_defaults();
    const Settings& keys = settings != nullptr ? *settings : fallback;
    const auto label = [&](ControlAction action) {
        char name[24];
        key_name(settings_key_binding(keys, action), name, sizeof(name));
        return std::string(name);
    };
    std::string move = label(ControlAction::MoveForward) + label(ControlAction::MoveLeft) +
                       label(ControlAction::MoveBackward) + label(ControlAction::MoveRight);
    if (move.size() > 4u) move = "MOVE KEYS";
    const std::pair<const char*, std::string> tokens[] = {
        {"{interact}", label(ControlAction::Interact)},
        {"{plan}", label(ControlAction::Plan)},
        {"{move}", move},
    };
    for (const auto& token : tokens) {
        const std::size_t at = value.find(token.first);
        if (at != std::string::npos) value.replace(at, std::strlen(token.first), token.second);
    }
    return value;
}

std::vector<std::string> wrap_lines(Font font, const std::string& value, float size, float max_width) {
    std::vector<std::string> lines;
    std::string line;
    std::size_t at = 0;
    while (at < value.size()) {
        std::size_t end = value.find(' ', at);
        if (end == std::string::npos) end = value.size();
        const std::string word = value.substr(at, end - at);
        const std::string joined = line.empty() ? word : line + " " + word;
        if (!line.empty() && text_size(font, joined.c_str(), size, 1.0f).x > max_width) {
            lines.push_back(line);
            line = word;
        } else {
            line = joined;
        }
        at = end + 1;
    }
    if (!line.empty()) lines.push_back(line);
    return lines;
}

void format_setting_value(const RuntimeMap& map, SettingsCategory category, SettingsRow row,
                          const Settings& settings, char* buffer, std::size_t size) {
    buffer[0] = '\0';
    const auto number = [&](const char* format, float value) {
        std::snprintf(buffer, size, format, static_cast<double>(value));
    };
    const auto percent = [&](float value) {
        std::snprintf(buffer, size, "%d%%", static_cast<int>(std::lround(value * 100.0f)));
    };
    const auto toggle = [&](bool value) { std::snprintf(buffer, size, "%s", toggle_text(map, value)); };
    switch (row) {
        case SettingsRow::Category: {
            const char* key = category == SettingsCategory::Audio      ? "category_audio"
                              : category == SettingsCategory::Controls ? "category_controls"
                                                                       : "category_video";
            std::snprintf(buffer, size, "< %s >", text(map, key));
            break;
        }
        case SettingsRow::Fullscreen: toggle(settings.fullscreen); break;
        case SettingsRow::WindowSize:
            std::snprintf(buffer, size, "%dx%d", static_cast<int>(settings.window_height) * 16 / 9,
                          static_cast<int>(settings.window_height));
            break;
        case SettingsRow::RenderHeight: number("%.0fp", settings.render_height); break;
        case SettingsRow::Vsync: toggle(settings.vsync); break;
        case SettingsRow::FrameLimit:
            if (settings.frame_limit <= 0.0f) toggle(false);
            else number("%.0f", settings.frame_limit);
            break;
        case SettingsRow::Fov: number("%.0f", settings.fov_degrees); break;
        case SettingsRow::Brightness: number("%.2f", settings.brightness); break;
        case SettingsRow::BrightnessCalibration: std::snprintf(buffer, size, "%s", text(map, "settings_open")); break;
        case SettingsRow::Gamma: number("%.2f", settings.gamma); break;
        case SettingsRow::Crt: number("%.2f", settings.crt_amount); break;
        case SettingsRow::Vignette: number("%.1f", settings.vignette); break;
        case SettingsRow::VertexSnap: number("%.2f", settings.vertex_snap_amount); break;
        case SettingsRow::FourThree: toggle(settings.four_three_mode); break;
        case SettingsRow::ShowFps: toggle(settings.show_fps); break;
        case SettingsRow::Volume: percent(settings.master_volume); break;
        case SettingsRow::EffectsVolume: percent(settings.effects_volume); break;
        case SettingsRow::InterfaceVolume: percent(settings.interface_volume); break;
        case SettingsRow::Mute: toggle(settings.muted); break;
        case SettingsRow::Sensitivity: number("%.2f", settings.mouse_sensitivity); break;
        case SettingsRow::InvertY: toggle(settings.invert_y); break;
        case SettingsRow::HeadBob: toggle(settings.head_bob); break;
        case SettingsRow::CrouchToggle: toggle(settings.crouch_toggle); break;
        case SettingsRow::SoundCaptions: toggle(settings.sound_captions); break;
        case SettingsRow::Reset:
        case SettingsRow::Back:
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
            "controls_bind_forward", "controls_bind_backward", "controls_bind_left",
            "controls_bind_right", "controls_bind_interact", "controls_bind_flashlight",
            "controls_bind_sprint", "controls_bind_crouch", "controls_bind_battery",
            "controls_bind_throw", "controls_bind_inventory", "controls_bind_plan",
        };
        const float top = 36.0f;
        const float bottom = hint_y - 20.0f;
        const float row_step = std::min(13.0f, (bottom - top) / static_cast<float>(kControlActionCount));
        char key_label[24];
        for (std::size_t i = 0; i < kControlActionCount; ++i) {
            const float y = top + row_step * static_cast<float>(i);
            const bool selected = static_cast<int>(i) == menu.control_index;
            if (selected) {
                DrawRectangle(static_cast<int>(margin - 6.0f), static_cast<int>(y - 1.0f),
                              static_cast<int>(w - margin * 2.0f + 12.0f), 12, kSelect);
                DrawRectangle(static_cast<int>(margin - 6.0f), static_cast<int>(y - 1.0f), 2, 12, kAccent);
            }
            draw_text(font, text(map, kControlKeys[i]), margin, y, kBodyText,
                      selected ? kText : kDimText, 1.0f);
            const int key = settings_key_binding(settings, static_cast<ControlAction>(i));
            key_name(key, key_label, sizeof(key_label));
            const Vector2 value_size = text_size(font, key_label, kBodyText, 1.0f);
            draw_text(font, key_label, w - margin - value_size.x, y, kBodyText,
                      selected ? kAccent : kText, 1.0f);
        }
        const char* hint = menu.awaiting_key_binding ? text(map, "controls_press_key") :
                           text(map, "controls_rebind_hint");
        draw_centered(font, hint, w * 0.5f, hint_y - 12.0f, kBodyText, kAccent, 1.0f);
        if (!menu.status_text.empty()) {
            draw_centered(font, text(map, menu.status_text.c_str()), w * 0.5f,
                          hint_y - 24.0f, kBodyText, kAccent, 1.0f);
        }
        draw_centered(font, text(map, "controls_hint"), w * 0.5f, hint_y, kBodyText, kDimText, 1.0f);
        return;
    }

    if (menu.page == MenuPage::Calibration) {
        draw_page_heading(font, map, "calibration_title", w * 0.5f, 4.0f);
        DrawRectangle(static_cast<int>(margin), 29, static_cast<int>(w - margin * 2.0f), 1, kBorder);
        draw_centered(font, text(map, "calibration_hint"), w * 0.5f, 42.0f, kBodyText, kDimText, 1.0f);
        constexpr int patch_count = 8;
        const float gap = 5.0f;
        const float available = w - margin * 2.0f - gap * static_cast<float>(patch_count - 1);
        const float patch_w = available / static_cast<float>(patch_count);
        const float patch_y = std::round(h * 0.40f);
        const float patch_h = std::max(22.0f, h * 0.22f);
        const unsigned char values[patch_count] = {2u, 4u, 7u, 11u, 18u, 30u, 48u, 76u};
        for (int i = 0; i < patch_count; ++i) {
            const float x = margin + static_cast<float>(i) * (patch_w + gap);
            const float source = static_cast<float>(values[i]) / 255.0f;
            const float adjusted = std::pow(
                std::clamp(source * settings.brightness, 0.0f, 1.0f),
                1.0f / std::max(settings.gamma, 0.01f));
            const unsigned char displayed = static_cast<unsigned char>(
                std::lround(std::clamp(adjusted, 0.0f, 1.0f) * 255.0f));
            DrawRectangle(static_cast<int>(std::round(x)), static_cast<int>(patch_y),
                          static_cast<int>(std::ceil(patch_w)), static_cast<int>(patch_h),
                          Color{displayed, displayed, displayed, 255});
            DrawRectangleLines(static_cast<int>(std::round(x)), static_cast<int>(patch_y),
                               static_cast<int>(std::ceil(patch_w)), static_cast<int>(patch_h), kBorder);
        }
        char brightness[48];
        std::snprintf(brightness, sizeof(brightness), "%s: %.2f", text(map, "settings_brightness"),
                      static_cast<double>(settings.brightness));
        draw_centered(font, brightness, w * 0.5f, patch_y + patch_h + 18.0f, kBodyText, kAccent, 1.0f);
        draw_centered(font, text(map, "calibration_dark_hint"), w * 0.5f, patch_y + patch_h + 34.0f,
                      kBodyText, kDimText, 1.0f);
        draw_centered(font, text(map, "calibration_adjust_hint"), w * 0.5f, hint_y - 10.0f,
                      kBodyText, kAccent, 1.0f);
        draw_centered(font, text(map, "calibration_back_hint"), w * 0.5f, hint_y,
                      kBodyText, kDimText, 1.0f);
        return;
    }

    if (menu.page == MenuPage::Inventory) {
        draw_page_heading(font, map, "inventory_title", w * 0.5f, 4.0f);
        DrawRectangle(static_cast<int>(margin), 29, static_cast<int>(w - margin * 2.0f), 1, kBorder);
        if (menu.inventory.empty()) {
            draw_centered(font, text(map, "hud_empty"), w * 0.5f, 48.0f, kBodyText, kDimText, 1.0f);
        }
        const int count = static_cast<int>(menu.inventory.size());
        const int visible = std::max(1, static_cast<int>((hint_y - 70.0f) / 14.0f));
        const int first = std::max(0, std::min(menu.inventory_index - visible + 1, count - visible));
        for (int i = first; i < count && i < first + visible; ++i) {
            const InventoryEntry& entry = menu.inventory[static_cast<std::size_t>(i)];
            const float y = 40.0f + 14.0f * static_cast<float>(i - first);
            const bool selected = i == menu.inventory_index;
            if (selected) {
                DrawRectangle(static_cast<int>(margin - 8.0f), static_cast<int>(y - 2.0f),
                              static_cast<int>(w - margin * 2.0f + 16.0f), 14, kSelect);
            }
            draw_text(font, entry.name.c_str(), margin, y, kBodyText, selected ? kText : kDimText, 1.0f);
            char amount[16];
            std::snprintf(amount, sizeof(amount), "x%d", entry.count);
            const Vector2 size = text_size(font, amount, kBodyText, 1.0f);
            draw_text(font, amount, w - margin - size.x, y, kBodyText, selected ? kAccent : kDimText, 1.0f);
        }
        if (menu.inventory_index < count) {
            draw_centered(font, menu.inventory[static_cast<std::size_t>(menu.inventory_index)].detail.c_str(),
                          w * 0.5f, hint_y - 16.0f, kBodyText, kAccent, 1.0f);
        }
        draw_centered(font, text(map, "inventory_hint"), w * 0.5f, hint_y, kBodyText, kDimText, 1.0f);
        return;
    }

    draw_page_heading(font, map, "settings_title", w * 0.5f, 4.0f);
    DrawRectangle(static_cast<int>(margin), 29, static_cast<int>(w - margin * 2.0f), 1, kBorder);

    const std::vector<SettingsRow>& rows = settings_rows(menu.category);
    const int row_count = static_cast<int>(rows.size());
    const float top = 34.0f;
    const float bottom = hint_y - 4.0f;
    // Long pages scroll so the selected row is always on screen.
    constexpr int kRowStep = 12;
    const int visible = std::max(1, static_cast<int>((bottom - top) / static_cast<float>(kRowStep)));
    const int first = std::max(0, std::min(menu.settings_index - visible / 2, row_count - visible));
    const float bar_x = std::max(8.0f, margin - 8.0f);
    const float bar_w = w - bar_x * 2.0f;
    for (int i = first; i < row_count && i < first + visible; ++i) {
        const SettingsRow row = rows[static_cast<std::size_t>(i)];
        const float y = top + static_cast<float>(kRowStep * (i - first));
        if (i == menu.settings_index) {
            DrawRectangle(static_cast<int>(bar_x), static_cast<int>(y - 1.0f), static_cast<int>(bar_w), 12,
                          kSelect);
            DrawRectangle(static_cast<int>(bar_x), static_cast<int>(y - 1.0f), 2, 12, kAccent);
        }
        const Color color = i == menu.settings_index ? kText : kDimText;
        draw_text(font, text(map, settings_label_key(row)), margin, y, kBodyText, color, 1.0f);
        char value[32];
        format_setting_value(map, menu.category, row, settings, value, sizeof(value));
        const Vector2 size = text_size(font, value, kBodyText, 1.0f);
        draw_text(font, value, w - margin - size.x, y, kBodyText, i == menu.settings_index ? kAccent : kDimText,
                  1.0f);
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
    const float w = static_cast<float>(width);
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

    // Flashlight charge and carried consumables, bottom right.
    char counts[96];
    std::snprintf(counts, sizeof(counts), "%s %d   %s %d", text(map, "hud_batteries"), info.batteries,
                  text(map, "hud_throwables"), info.throwables);
    const Vector2 counts_size = text_size(font, counts, kBodyText, 1.0f);
    const float right = w - 8.0f;
    draw_text(font, counts, right - counts_size.x, panel_y + 12.0f, kBodyText, kDimText, 1.0f);
    const int bar_w = 60;
    const int bar_x = static_cast<int>(right) - bar_w;
    if (info.has_flashlight) {
        DrawRectangleLines(bar_x, static_cast<int>(panel_y), bar_w, 7, kBorder);
        DrawRectangle(bar_x + 1, static_cast<int>(panel_y) + 1,
                      static_cast<int>(static_cast<float>(bar_w - 2) * info.battery), 5,
                      info.battery < 0.2f ? Color{222, 108, 96, 255} : kAccent);
    } else {
        const char* none = text(map, "hud_no_flashlight");
        draw_text(font, none, right - text_size(font, none, kBodyText, 1.0f).x, panel_y, kBodyText,
                  kDimText, 1.0f);
    }
    if (info.objective_key != nullptr) {
        const char* objective = text(map, info.objective_key);
        const Vector2 size = text_size(font, objective, kBodyText, 1.0f);
        draw_text(font, objective, w - 8.0f - size.x, 6.0f, kBodyText, kDimText, 1.0f);
    }
    if (info.crouched) {
        draw_text(font, text(map, "hud_crouched"), 12.0f, panel_y - 14.0f, kBodyText, kDimText, 1.0f);
    }
    if (info.hidden) {
        // Drawn above the crouch line so both states stay readable.
        draw_centered_boxed(font, text(map, "hud_hidden"), w * 0.5f, 8.0f, kBodyText,
                            Color{230, 196, 96, 255}, 1.0f, kPanelSolid, 6.0f, 3.0f);
    }
    // Detection meter: fills while the enemy is noticing the player.
    if (info.hunted || info.awareness > 0.02f) {
        const float fill = info.hunted ? 1.0f : info.awareness;
        const int meter_w = 40;
        const int meter_x = static_cast<int>(w * 0.5f) - meter_w / 2;
        DrawRectangle(meter_x, 8, meter_w, 4, kPanelSolid);
        DrawRectangle(meter_x, 8, static_cast<int>(static_cast<float>(meter_w) * fill), 4,
                      info.hunted ? Color{222, 108, 96, 255} : Color{230, 196, 96, 255});
    }
    if (info.fps > 0) {
        char fps[16];
        std::snprintf(fps, sizeof(fps), "%d", info.fps);
        draw_text(font, fps, 6.0f, 6.0f, kBodyText, kDimText, 1.0f);
    }

    // Message and caption wrap to the screen and stack upwards from above the prompt.
    float stack_bottom = h - 48.0f;
    const auto stack_text = [&](const char* value, Color color) {
        const std::vector<std::string> lines = wrap_lines(font, value, kBodyText, w - 32.0f);
        for (auto line = lines.rbegin(); line != lines.rend(); ++line) {
            stack_bottom -= 14.0f;
            draw_centered_boxed(font, line->c_str(), w * 0.5f, stack_bottom, kBodyText, color, 1.0f,
                                kPanelSolid, 6.0f, 3.0f);
        }
        stack_bottom -= 4.0f;
    };
    if (info.message_key != nullptr) {
        char message[256];
        if (info.message_item_label != nullptr) {
            std::snprintf(message, sizeof(message), "%s  %s", info.message_item_label, text(map, info.message_key));
        } else {
            std::snprintf(message, sizeof(message), "%s", text(map, info.message_key));
        }
        stack_text(message, kAccent);
    }
    if (info.caption_text != nullptr) {
        char caption[160];
        if (info.caption_direction != nullptr) {
            std::snprintf(caption, sizeof(caption), "%s  (%s)", info.caption_text,
                          text(map, info.caption_direction));
        } else {
            std::snprintf(caption, sizeof(caption), "%s", info.caption_text);
        }
        stack_text(caption, kDimText);
    }
    if (info.prompt_key != nullptr) {
        char prompt[128];
        const std::string action = with_keys(text(map, info.prompt_key), info.settings);
        if (info.prompt_item_label != nullptr && info.prompt_item_label[0] != '\0') {
            std::snprintf(prompt, sizeof(prompt), "%s  %s", action.c_str(), info.prompt_item_label);
        } else {
            std::snprintf(prompt, sizeof(prompt), "%s", action.c_str());
        }
        draw_centered_boxed(font, prompt, static_cast<float>(width) * 0.5f, h - 44.0f, kBodyText, kText, 1.0f,
                            kPanelSolid, 6.0f, 3.0f);
    }
}

void ui_draw_note(const RuntimeMap& map, const NoteInfo& info, int width, int height) {
    if (!info.visible || info.text == nullptr || width <= 0 || height <= 0) return;
    const Font font = GetFontDefault();
    const float w = static_cast<float>(width);
    const float h = static_cast<float>(height);

    // A dark reading overlay with a paper-toned sheet, sized to the internal
    // target so it also fits the 216 px minimum height.
    const float sheet_w = std::min(w - 32.0f, 320.0f);
    const float sheet_x = std::round((w - sheet_w) * 0.5f);
    const float sheet_y = std::round(h * 0.16f);
    const float sheet_h = std::round(h * 0.68f);
    DrawRectangle(0, 0, width, height, kPanel);
    const Color paper{196, 188, 158, 255};
    const Color ink{44, 42, 34, 255};
    const Color paper_edge{120, 112, 88, 255};
    DrawRectangle(static_cast<int>(sheet_x), static_cast<int>(sheet_y), static_cast<int>(sheet_w),
                  static_cast<int>(sheet_h), paper);
    DrawRectangleLines(static_cast<int>(sheet_x), static_cast<int>(sheet_y), static_cast<int>(sheet_w),
                       static_cast<int>(sheet_h), paper_edge);

    const char* label = info.label != nullptr && info.label[0] != '\0' ? info.label : text(map, "note_title");
    const Vector2 label_size = text_size(font, label, kHeadingText, 2.0f);
    draw_text(font, label, std::round(sheet_x + (sheet_w - label_size.x) * 0.5f), sheet_y + 10.0f,
              kHeadingText, ink, 2.0f);
    DrawRectangle(static_cast<int>(sheet_x + 14.0f), static_cast<int>(sheet_y + 34.0f),
                  static_cast<int>(sheet_w - 28.0f), 1, paper_edge);

    // Word-wrap the level-authored body text inside the sheet margins.
    const float text_x = sheet_x + 14.0f;
    const float max_w = sheet_w - 28.0f;
    float y = sheet_y + 42.0f;
    const float line_step = 13.0f;
    const char* cursor = info.text;
    while (*cursor != '\0' && y + line_step <= sheet_y + sheet_h - 10.0f) {
        const char* line_end = cursor;
        const char* line_break = nullptr;
        while (*line_end != '\0' && *line_end != '\n') {
            if (*line_end == ' ') line_break = line_end;
            const std::size_t length = static_cast<std::size_t>(line_end - cursor);
            if (length >= sizeof(char) * 120u) break;
            char probe[121];
            std::memcpy(probe, cursor, length);
            probe[length] = '\0';
            const Vector2 size = text_size(font, probe, kBodyText, 1.0f);
            if (size.x > max_w) break;
            ++line_end;
        }
        const char* end = line_end;
        if (line_break != nullptr && *line_end != '\0' && *line_end != '\n' && line_break != cursor) {
            end = line_break;
        }
        const std::size_t length = static_cast<std::size_t>(end - cursor);
        char line[121];
        std::memcpy(line, cursor, std::min(length, static_cast<std::size_t>(120)));
        line[std::min(length, static_cast<std::size_t>(120))] = '\0';
        draw_text(font, line, text_x, y, kBodyText, ink, 1.0f);
        cursor = *end == '\0' ? end : end + 1;
        y += line_step;
    }
    draw_centered(font, with_keys(text(map, "note_close"), info.settings).c_str(), w * 0.5f, std::round(h * 0.90f), kBodyText, kDimText, 1.0f);
}

void ui_draw_plan(const RuntimeMap& map, const PlanInfo& info, int width, int height) {
    if (!info.visible || width <= 0 || height <= 0) return;

    DrawRectangle(0, 0, width, height, Color{3, 7, 7, 238});
    const Font font = GetFontDefault();
    // Drawn at window resolution, so text scales in whole steps of the 10 px font.
    const float body = 10.0f * std::max(1.0f, std::floor(static_cast<float>(height) / 360.0f));
    const float line = body + 4.0f;
    draw_centered(font, text(map, "plan_title"), width * 0.5f, height * 0.045f,
                  std::max(18.0f, height * 0.035f), kAccent, 1.0f);

    char tally[96];
    std::snprintf(tally, sizeof(tally), "%s: %02d", text(map, "plan_lines_left"),
                  std::max(0, info.lines_in_hand));
    draw_centered(font, tally, width * 0.5f, height * 0.105f, body,
                  kText, 1.0f);

    float min_x = 0.0f, min_z = 0.0f, max_x = 8.0f, max_z = 8.0f;
    bool have_bounds = false;
    const auto include = [&](float x0, float z0, float x1, float z1) {
        if (!have_bounds) {
            min_x = x0; min_z = z0; max_x = x1; max_z = z1;
            have_bounds = true;
        } else {
            min_x = std::min(min_x, x0); min_z = std::min(min_z, z0);
            max_x = std::max(max_x, x1); max_z = std::max(max_z, z1);
        }
    };
    const auto room_visited = [&](std::size_t index) {
        return index < 32u && (info.visited_rooms & (uint32_t{1} << index)) != 0u;
    };
    const auto wall_visited = [&](const MapDraftWall& wall) {
        for (const std::string& id : wall.rooms) {
            for (std::size_t i = 0; i < map.plan_rooms.size(); ++i) {
                if (map.plan_rooms[i].id == id && room_visited(i)) return true;
            }
        }
        return false;
    };
    const auto overlaps_room = [&](float x0, float z0, float x1, float z1) {
        for (std::size_t i = 0; i < map.plan_rooms.size(); ++i) {
            if (!room_visited(i)) continue;
            const float* rect = map.plan_rooms[i].rect;
            if (x0 < rect[2] && x1 > rect[0] && z0 < rect[3] && z1 > rect[1]) return true;
        }
        return false;
    };
    for (std::size_t i = 0; i < map.plan_rooms.size(); ++i) {
        if (!room_visited(i)) continue;
        const MapPlanRoom& room = map.plan_rooms[i];
        include(room.rect[0], room.rect[1], room.rect[2], room.rect[3]);
    }
    for (const MapDraftWall& wall : map.draft_walls) {
        if (wall_visited(wall)) include(wall.box_min[0], wall.box_min[2],
                                       wall.box_max[0], wall.box_max[2]);
    }
    if (!have_bounds) include(0.0f, 0.0f, 8.0f, 8.0f);
    min_x -= 0.5f; min_z -= 0.5f; max_x += 0.5f; max_z += 0.5f;

    const float card_x = width * 0.055f;
    const float card_y = height * 0.105f + body + 4.0f;
    const float card_w = width * 0.89f;
    std::vector<std::string> note_lines;
    for (std::size_t i = 0; i < std::min<std::size_t>(3u, info.notes.size()); ++i) {
        for (std::string& wrapped : wrap_lines(font, info.notes[i], body, card_w - 16.0f)) {
            note_lines.push_back(std::move(wrapped));
        }
    }
    const float card_h = line * static_cast<float>(note_lines.size() + 1u) + 6.0f;
    const float map_left = width * 0.10f;
    const float map_top = note_lines.empty() ? height * 0.19f : card_y + card_h + 16.0f;
    const float map_width = width * 0.80f;
    const float map_height = height * 0.76f - map_top;
    const float span_x = std::max(0.5f, max_x - min_x);
    const float span_z = std::max(0.5f, max_z - min_z);
    const float scale = std::min(map_width / span_x, map_height / span_z);
    const float origin_x = map_left + (map_width - span_x * scale) * 0.5f;
    const float origin_y = map_top + (map_height - span_z * scale) * 0.5f;
    const auto project = [&](float x, float z) {
        return Vector2{origin_x + (x - min_x) * scale, origin_y + (max_z - z) * scale};
    };
    const auto draw_world_rect = [&](float x0, float z0, float x1, float z1,
                                     Color fill, Color outline, int outline_width = 1) {
        const Vector2 a = project(x0, z1);
        const Vector2 b = project(x1, z0);
        const int px = static_cast<int>(std::lround(a.x));
        const int py = static_cast<int>(std::lround(a.y));
        const int pw = std::max(1, static_cast<int>(std::lround(b.x - a.x)));
        const int ph = std::max(1, static_cast<int>(std::lround(b.y - a.y)));
        DrawRectangle(px, py, pw, ph, fill);
        if (outline_width <= 1) DrawRectangleLines(px, py, pw, ph, outline);
        else DrawRectangleLinesEx(Rectangle{static_cast<float>(px), static_cast<float>(py),
                                            static_cast<float>(pw), static_cast<float>(ph)},
                                  static_cast<float>(outline_width), outline);
    };

    DrawRectangle(static_cast<int>(map_left - 12.0f), static_cast<int>(map_top - 12.0f),
                  static_cast<int>(map_width + 24.0f), static_cast<int>(map_height + 24.0f),
                  Color{222, 218, 190, 255});
    DrawRectangleLines(static_cast<int>(map_left - 12.0f), static_cast<int>(map_top - 12.0f),
                       static_cast<int>(map_width + 24.0f), static_cast<int>(map_height + 24.0f),
                       Color{107, 104, 87, 255});

    const float grid_step = scale * 0.5f;
    if (grid_step >= 5.0f) {
        for (float x = std::ceil(min_x * 2.0f) * 0.5f; x <= max_x; x += 0.5f) {
            const Vector2 a = project(x, min_z);
            const Vector2 b = project(x, max_z);
            DrawLineEx(a, b, 1.0f, Color{155, 153, 130, 45});
        }
        for (float z = std::ceil(min_z * 2.0f) * 0.5f; z <= max_z; z += 0.5f) {
            const Vector2 a = project(min_x, z);
            const Vector2 b = project(max_x, z);
            DrawLineEx(a, b, 1.0f, Color{155, 153, 130, 45});
        }
    }

    for (std::size_t i = 0; i < map.plan_rooms.size(); ++i) {
        if (!room_visited(i)) continue;
        const MapPlanRoom& room = map.plan_rooms[i];
        draw_world_rect(room.rect[0], room.rect[1], room.rect[2], room.rect[3],
                        Color{187, 201, 168, 105}, Color{81, 117, 78, 255}, 2);
        const Vector2 center = project((room.rect[0] + room.rect[2]) * 0.5f,
                                       (room.rect[1] + room.rect[3]) * 0.5f);
        draw_centered(font, room.id.c_str(), center.x, center.y - 5.0f,
                      std::clamp(scale * 0.22f, 9.0f, 16.0f),
                      Color{42, 70, 42, 255}, 1.0f);
    }

    // Existing architecture is a thin pencil outline on the paper map.
    for (const MapCollider& collider : map.colliders) {
        if (collider.kind != "wall" ||
            !overlaps_room(collider.min[0], collider.min[2], collider.max[0], collider.max[2])) continue;
        draw_world_rect(collider.min[0], collider.min[2], collider.max[0], collider.max[2],
                        Color{58, 61, 55, 180}, Color{58, 61, 55, 210});
    }
    // Doors are shown at their closed plan position; this is a schematic, not a live 3D view.
    for (const MapDoor& door : map.doors) {
        const float x0 = door.closed_pos[0] + door.box_min[0];
        const float z0 = door.closed_pos[2] + door.box_min[2];
        const float x1 = door.closed_pos[0] + door.box_max[0];
        const float z1 = door.closed_pos[2] + door.box_max[2];
        if (!overlaps_room(x0, z0, x1, z1)) continue;
        draw_world_rect(x0, z0, x1, z1, Color{167, 130, 77, 220}, Color{94, 66, 39, 255}, 2);
    }

    for (std::size_t i = 0; i < map.draft_walls.size(); ++i) {
        const MapDraftWall& wall = map.draft_walls[i];
        if (!wall_visited(wall)) continue;
        const bool selected = static_cast<int>(i) == info.cursor;
        const Color edge = selected ? Color{27, 111, 130, 255} : Color{66, 73, 61, 230};
        if (wall.drawn) {
            draw_world_rect(wall.box_min[0], wall.box_min[2], wall.box_max[0], wall.box_max[2],
                            wall.kind == "ink" ? Color{35, 40, 35, 255} : Color{63, 67, 55, 255},
                            edge, selected ? 3 : 2);
        } else {
            draw_world_rect(wall.box_min[0], wall.box_min[2], wall.box_max[0], wall.box_max[2],
                            Color{185, 184, 155, 80}, edge, selected ? 3 : 1);
            const float dx = wall.box_max[0] - wall.box_min[0];
            const float dz = wall.box_max[2] - wall.box_min[2];
            const bool vertical = dx <= dz;
            const float span = vertical ? dz : dx;
            const int segments = std::clamp(static_cast<int>(span / 0.18f), 2, 32);
            for (int segment = 0; segment < segments; ++segment) {
                if ((segment & 1) != 0) continue;
                const float t0 = static_cast<float>(segment) / static_cast<float>(segments);
                const float t1 = static_cast<float>(segment + 1) / static_cast<float>(segments);
                Vector2 a{}, b{};
                if (vertical) {
                    const float x = (wall.box_min[0] + wall.box_max[0]) * 0.5f;
                    const float z0 = wall.box_max[2] - dz * t0;
                    const float z1 = wall.box_max[2] - dz * t1;
                    a = project(x, z0); b = project(x, z1);
                } else {
                    const float z = (wall.box_min[2] + wall.box_max[2]) * 0.5f;
                    const float x0 = wall.box_min[0] + dx * t0;
                    const float x1 = wall.box_min[0] + dx * t1;
                    a = project(x0, z); b = project(x1, z);
                }
                DrawLineEx(a, b, selected ? 3.0f : 2.0f, Color{64, 69, 57, 220});
            }
        }
        if (selected) {
            draw_world_rect(wall.box_min[0] - 0.06f, wall.box_min[2] - 0.06f,
                            wall.box_max[0] + 0.06f, wall.box_max[2] + 0.06f,
                            Color{0, 0, 0, 0}, Color{24, 105, 127, 255}, 3);
        }
    }

    // Player marker points in the direction the first-person camera faces.
    const Vector2 player = project(info.player_pos.x, info.player_pos.z);
    const float angle = info.player_yaw * 0.017453292519943295f;
    const float forward_x = std::sin(angle);
    const float forward_y = -std::cos(angle);
    const float size = std::clamp(scale * 0.20f, 6.0f, 13.0f);
    const Vector2 tip{player.x + forward_x * size, player.y + forward_y * size};
    const Vector2 rear{player.x - forward_x * size * 0.65f, player.y - forward_y * size * 0.65f};
    const Vector2 left{rear.x - forward_y * size * 0.58f, rear.y + forward_x * size * 0.58f};
    const Vector2 right{rear.x + forward_y * size * 0.58f, rear.y - forward_x * size * 0.58f};
    DrawTriangle(tip, left, right, Color{21, 112, 145, 255});
    DrawTriangleLines(tip, left, right, Color{9, 54, 72, 255});

    const float bottom_y = std::min(height - 58.0f, map_top + map_height + 25.0f);
    const char* result = info.result_key != nullptr ? text(map, info.result_key) : nullptr;
    if (result != nullptr) {
        draw_centered(font, result, width * 0.5f, bottom_y, body,
                      kAccent, 1.0f);
    }
    if (!note_lines.empty()) {
        DrawRectangle(static_cast<int>(card_x), static_cast<int>(card_y), static_cast<int>(card_w), static_cast<int>(card_h), kPanelSolid);
        DrawRectangleLines(static_cast<int>(card_x), static_cast<int>(card_y), static_cast<int>(card_w), static_cast<int>(card_h), kBorder);
        draw_text(font, text(map, "plan_notes_title"), card_x + 8.0f, card_y + 4.0f, body, kAccent, 1.0f);
        for (std::size_t i = 0; i < note_lines.size(); ++i) {
            draw_text(font, note_lines[i].c_str(), card_x + 8.0f,
                      card_y + 4.0f + line * static_cast<float>(i + 1u), body, kText, 1.0f);
        }
    }
    draw_centered(font, with_keys(text(map, "plan_controls"), info.settings).c_str(), width * 0.5f, height * 0.91f,
                  body, kText, 1.0f);
}

void ui_draw_overlay(const RuntimeMap& map, const OverlayInfo& info, int width, int height) {
    if (!info.visible || width <= 0 || height <= 0) return;
    const Font font = GetFontDefault();
    const float box_w = std::min(640.0f, static_cast<float>(width) - 24.0f);
    const float line_h = 22.0f;
    const int enemy_lines = std::clamp(info.enemy_count, 0, 8);
    const float box_h = 46.0f + static_cast<float>(20 + enemy_lines) * line_h + 8.0f;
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
    for (int i = 0; i < enemy_lines; ++i) {
        draw_text(font, info.enemy_lines[i], label_x, y, text_size_value, kAccent, 1.0f);
        y += line_h;
    }
    (void)height;
}

}  // namespace sb
