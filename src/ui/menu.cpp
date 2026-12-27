#include "ui/menu.h"

#include <algorithm>
#include <cmath>

namespace sb {
namespace {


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

int next_main_index(const MenuState& menu, int direction) {
    const int count = menu_main_item_count(menu);
    int index = menu.main_index;
    for (int attempt = 0; attempt < count; ++attempt) {
        index = wrap(index + direction, count);
        if (menu_main_item_enabled(menu, index)) return index;
    }
    return menu.main_index;
}

}  // namespace

void menu_open(MenuState& menu, bool title_screen, bool save_available) {
    menu.page = MenuPage::Main;
    menu.title_screen = title_screen;
    menu.save_available = save_available;
    menu.main_index = 0;
    menu.settings_index = 0;
    menu.status_text.clear();
}

void menu_set_save_available(MenuState& menu, bool available) {
    menu.save_available = available;
    if (menu.page == MenuPage::Main && !menu_main_item_enabled(menu, menu.main_index)) {
        menu.main_index = 0;
    }
}

int menu_main_item_count(const MenuState& menu) {
    return menu.title_screen ? 5 : 6;
}

bool menu_main_item_enabled(const MenuState& menu, int index) {
    if (index < 0 || index >= menu_main_item_count(menu)) return false;
    if (menu.title_screen && index == 1) return menu.save_available;
    if (!menu.title_screen && index == 2) return menu.save_available;
    return true;
}

void menu_close(MenuState& menu) {
    menu.page = MenuPage::Closed;
}

MenuResult menu_handle(MenuState& menu, const MenuInput& input, Settings& settings) {
    MenuResult result;
    if (menu.page == MenuPage::Closed) return result;

    if (input.up) {
        if (menu.page == MenuPage::Main) {
            menu.main_index = next_main_index(menu, -1);
            result.click = true;
        } else if (menu.page == MenuPage::Settings) {
            menu.settings_index = wrap(menu.settings_index - 1, settings_row_count());
            result.click = true;
        }
    }
    if (input.down) {
        if (menu.page == MenuPage::Main) {
            menu.main_index = next_main_index(menu, 1);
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
            if (!menu_main_item_enabled(menu, menu.main_index)) return result;
            result.click = true;
            if (menu.main_index == 0) {
                if (menu.title_screen) {
                    menu_close(menu);
                    result.resumed = true;
                } else {
                    menu_close(menu);
                    result.resumed = true;
                }
                return result;
            }
            if (menu.title_screen) {
                if (menu.main_index == 1) {
                    result.load_game = true;
                    return result;
                }
                if (menu.main_index == 2) {
                    menu.page = MenuPage::Settings;
                    menu.settings_index = 0;
                    return result;
                }
                if (menu.main_index == 3) {
                    menu.page = MenuPage::Controls;
                    return result;
                }
            } else {
                if (menu.main_index == 1) {
                    result.save_game = true;
                    return result;
                }
                if (menu.main_index == 2) {
                    result.load_game = true;
                    return result;
                }
                if (menu.main_index == 3) {
                    menu.page = MenuPage::Settings;
                    menu.settings_index = 0;
                    return result;
                }
                if (menu.main_index == 4) {
                    menu.page = MenuPage::Controls;
                    return result;
                }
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
            case SettingsRow::Crt:
                changed = adjust_float(settings.crt_amount, 0.05f, 0.0f, 1.0f, direction);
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
