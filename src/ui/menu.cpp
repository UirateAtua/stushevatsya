#include "ui/menu.h"

#include <algorithm>
#include <cmath>

namespace sb {
namespace {

constexpr int kMainItemCount = 4;

float snapped(float value) {
    return std::round(value * 100.0f) / 100.0f;
}

bool adjust_float(float& value, float step, float lo, float hi, int direction) {
    const float next = std::min(hi, std::max(lo, snapped(value + step * static_cast<float>(direction))));
    if (next == snapped(value)) return false;
    value = next;
    return true;
}

bool adjust_toggle(bool& value, int direction) {
    const bool next = direction > 0;
    if (value == next) return false;
    value = next;
    return true;
}

int wrap(int index, int count) {
    if (count <= 0) return 0;
    index %= count;
    if (index < 0) index += count;
    return index;
}

}  // namespace

void menu_open(MenuState& menu, bool title_screen) {
    menu.page = MenuPage::Main;
    menu.title_screen = title_screen;
    menu.main_index = 0;
    menu.settings_index = 0;
}

void menu_close(MenuState& menu) {
    menu.page = MenuPage::Closed;
}

MenuResult menu_handle(MenuState& menu, const MenuInput& input, Settings& settings) {
    MenuResult result;
    if (menu.page == MenuPage::Closed) return result;

    if (input.up) {
        if (menu.page == MenuPage::Main) {
            menu.main_index = wrap(menu.main_index - 1, kMainItemCount);
            result.click = true;
        } else if (menu.page == MenuPage::Settings) {
            menu.settings_index = wrap(menu.settings_index - 1, settings_row_count());
            result.click = true;
        }
    }
    if (input.down) {
        if (menu.page == MenuPage::Main) {
            menu.main_index = wrap(menu.main_index + 1, kMainItemCount);
            result.click = true;
        } else if (menu.page == MenuPage::Settings) {
            menu.settings_index = wrap(menu.settings_index + 1, settings_row_count());
            result.click = true;
        }
    }

    if (input.back) {
        if (menu.page == MenuPage::Main && menu.title_screen) {
            return result;  // Esc does not dismiss the startup title screen
        }
        result.click = true;
        if (menu.page != MenuPage::Main) {
            menu.page = MenuPage::Main;
            menu.settings_index = 0;
        } else {
            menu_close(menu);
            result.resumed = true;
        }
        return result;
    }

    const int direction = (input.right ? 1 : 0) - (input.left ? 1 : 0);

    if (menu.page == MenuPage::Controls) {
        if (input.confirm) {
            result.click = true;
            menu.page = MenuPage::Main;
        }
        return result;
    }

    if (menu.page == MenuPage::Main) {
        if (input.confirm) {
            result.click = true;
            if (menu.main_index == 0) {
                menu_close(menu);
                result.resumed = true;
                return result;
            }
            if (menu.main_index == 1) {
                menu.page = MenuPage::Settings;
                menu.settings_index = 0;
                return result;
            }
            if (menu.main_index == 2) {
                menu.page = MenuPage::Controls;
                return result;
            }
            menu_close(menu);
            result.quit = true;
            return result;
        }
        return result;
    }

    const SettingsRow row = static_cast<SettingsRow>(menu.settings_index);
    if (row == SettingsRow::Back) {
        if (input.confirm) {
            result.click = true;
            menu.page = MenuPage::Main;
            menu.settings_index = 0;
        }
        return result;
    }

    if (direction != 0) {
        result.click = true;
        bool changed = false;
        switch (row) {
            case SettingsRow::Volume:
                changed = adjust_float(settings.master_volume, 0.05f, 0.0f, 1.0f, direction);
                break;
            case SettingsRow::Mute:
                changed = adjust_toggle(settings.muted, direction);
                break;
            case SettingsRow::Sensitivity:
                changed = adjust_float(settings.mouse_sensitivity, 0.01f, 0.02f, 0.50f, direction);
                break;
            case SettingsRow::InvertY:
                changed = adjust_toggle(settings.invert_y, direction);
                break;
            case SettingsRow::Fov:
                changed = adjust_float(settings.fov_degrees, 5.0f, 40.0f, 110.0f, direction);
                break;
            case SettingsRow::Brightness:
                changed = adjust_float(settings.brightness, 0.05f, 0.5f, 2.0f, direction);
                break;
            case SettingsRow::Fullscreen:
                changed = adjust_toggle(settings.fullscreen, direction);
                break;
            case SettingsRow::Vsync:
                changed = adjust_toggle(settings.vsync, direction);
                break;
            case SettingsRow::HeadBob:
                changed = adjust_toggle(settings.head_bob, direction);
                break;
            case SettingsRow::VertexSnap:
                changed = adjust_float(settings.vertex_snap_amount, 0.1f, 0.0f, 1.0f, direction);
                break;
            case SettingsRow::FourThree:
                changed = adjust_toggle(settings.four_three_mode, direction);
                break;
            default:
                break;
        }
        result.changed = changed;
        return result;
    }

    if (input.confirm) {
        result.click = true;
        bool changed = false;
        switch (row) {
            case SettingsRow::Mute:
                settings.muted = !settings.muted;
                changed = true;
                break;
            case SettingsRow::InvertY:
                settings.invert_y = !settings.invert_y;
                changed = true;
                break;
            case SettingsRow::Fullscreen:
                settings.fullscreen = !settings.fullscreen;
                changed = true;
                break;
            case SettingsRow::Vsync:
                settings.vsync = !settings.vsync;
                changed = true;
                break;
            case SettingsRow::HeadBob:
                settings.head_bob = !settings.head_bob;
                changed = true;
                break;
            case SettingsRow::FourThree:
                settings.four_three_mode = !settings.four_three_mode;
                changed = true;
                break;
            default:
                break;
        }
        result.changed = changed;
    }
    return result;
}

}  // namespace sb
