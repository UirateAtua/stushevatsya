#include "ui/menu.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <utility>

namespace sb {
namespace {

constexpr float kHoldRepeatDelay = 0.35f;
constexpr float kHoldRepeatInterval = 0.07f;

float snapped(float value) {
    return std::round(value * 100.0f) / 100.0f;
}

void reset_repeat(MenuState& menu) {
    menu.repeat_direction = 0;
    menu.repeat_timer = 0.0f;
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

// Steps through a fixed list of choices, clamping at both ends.
bool adjust_choice(float& value, std::initializer_list<float> choices, int direction) {
    float next = value;
    if (direction > 0) {
        for (const float choice : choices) {
            if (choice > value + 0.5f) {
                next = choice;
                break;
            }
        }
    } else {
        for (const float choice : choices) {
            if (choice < value - 0.5f) next = choice;
        }
    }
    if (next == value) return false;
    value = next;
    return true;
}

bool* toggle_for(Settings& settings, SettingsRow row) {
    switch (row) {
        case SettingsRow::Mute: return &settings.muted;
        case SettingsRow::SoundCaptions: return &settings.sound_captions;
        case SettingsRow::InvertY: return &settings.invert_y;
        case SettingsRow::Fullscreen: return &settings.fullscreen;
        case SettingsRow::Vsync: return &settings.vsync;
        case SettingsRow::HeadBob: return &settings.head_bob;
        case SettingsRow::FourThree: return &settings.four_three_mode;
        case SettingsRow::ShowFps: return &settings.show_fps;
        case SettingsRow::CrouchToggle: return &settings.crouch_toggle;
        default: return nullptr;
    }
}

bool apply_setting_direction(Settings& settings, SettingsRow row, int direction) {
    if (bool* toggle = toggle_for(settings, row)) return adjust_toggle(*toggle, direction);
    switch (row) {
        case SettingsRow::Volume:
            return adjust_float(settings.master_volume, 0.05f, 0.0f, 1.0f, direction);
        case SettingsRow::EffectsVolume:
            return adjust_float(settings.effects_volume, 0.05f, 0.0f, 1.0f, direction);
        case SettingsRow::InterfaceVolume:
            return adjust_float(settings.interface_volume, 0.05f, 0.0f, 1.0f, direction);
        case SettingsRow::Sensitivity:
            return adjust_float(settings.mouse_sensitivity, 0.01f, 0.02f, 0.50f, direction);
        case SettingsRow::Fov:
            return adjust_float(settings.fov_degrees, 5.0f, 40.0f, 110.0f, direction);
        case SettingsRow::Brightness:
            return adjust_float(settings.brightness, 0.05f, 0.5f, 2.0f, direction);
        case SettingsRow::Gamma:
            return adjust_float(settings.gamma, 0.05f, 0.7f, 1.5f, direction);
        case SettingsRow::Crt:
            return adjust_float(settings.crt_amount, 0.05f, 0.0f, 1.0f, direction);
        case SettingsRow::Vignette:
            return adjust_float(settings.vignette, 0.1f, 0.0f, 1.0f, direction);
        case SettingsRow::VertexSnap:
            return adjust_float(settings.vertex_snap_amount, 0.1f, 0.0f, 1.0f, direction);
        case SettingsRow::WindowSize:
            return adjust_choice(settings.window_height, {540.0f, 720.0f, 900.0f, 1080.0f, 1440.0f}, direction);
        case SettingsRow::RenderHeight:
            return adjust_choice(settings.render_height, {180.0f, 216.0f, 270.0f, 360.0f, 540.0f}, direction);
        case SettingsRow::FrameLimit:
            return adjust_choice(settings.frame_limit, {0.0f, 30.0f, 60.0f, 120.0f, 144.0f, 240.0f}, direction);
        default:
            return false;
    }
}

// Restores only the rows of one category.
bool reset_category(Settings& settings, SettingsCategory category) {
    const Settings defaults = settings_defaults();
    Settings next = settings;
    switch (category) {
        case SettingsCategory::Video:
            next.fullscreen = defaults.fullscreen;
            next.window_height = defaults.window_height;
            next.render_height = defaults.render_height;
            next.vsync = defaults.vsync;
            next.frame_limit = defaults.frame_limit;
            next.fov_degrees = defaults.fov_degrees;
            next.brightness = defaults.brightness;
            next.gamma = defaults.gamma;
            next.crt_amount = defaults.crt_amount;
            next.vignette = defaults.vignette;
            next.vertex_snap_amount = defaults.vertex_snap_amount;
            next.four_three_mode = defaults.four_three_mode;
            next.show_fps = defaults.show_fps;
            break;
        case SettingsCategory::Audio:
            next.master_volume = defaults.master_volume;
            next.effects_volume = defaults.effects_volume;
            next.interface_volume = defaults.interface_volume;
            next.muted = defaults.muted;
            next.sound_captions = defaults.sound_captions;
            break;
        case SettingsCategory::Controls:
            next.mouse_sensitivity = defaults.mouse_sensitivity;
            next.invert_y = defaults.invert_y;
            next.head_bob = defaults.head_bob;
            next.crouch_toggle = defaults.crouch_toggle;
            next.bindings = defaults.bindings;
            break;
        case SettingsCategory::Count:
            break;
    }
    settings = next;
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

const std::vector<SettingsRow>& settings_rows(SettingsCategory category) {
    using R = SettingsRow;
    static const std::vector<R> video = {
        R::Category, R::Fullscreen, R::WindowSize, R::RenderHeight, R::Vsync, R::FrameLimit,
        R::Fov, R::Brightness, R::BrightnessCalibration, R::Gamma, R::Crt, R::Vignette, R::VertexSnap,
        R::FourThree, R::ShowFps, R::Reset, R::Back};
    static const std::vector<R> audio = {
        R::Category, R::Volume, R::EffectsVolume, R::InterfaceVolume, R::SoundCaptions, R::Mute, R::Reset, R::Back};
    static const std::vector<R> controls = {
        R::Category, R::Sensitivity, R::InvertY, R::HeadBob, R::CrouchToggle, R::Reset, R::Back};
    if (category == SettingsCategory::Audio) return audio;
    if (category == SettingsCategory::Controls) return controls;
    return video;
}

void menu_select_setting(MenuState& menu, SettingsRow row) {
    menu.page = MenuPage::Settings;
    for (int c = 0; c < static_cast<int>(SettingsCategory::Count); ++c) {
        const std::vector<SettingsRow>& rows = settings_rows(static_cast<SettingsCategory>(c));
        for (std::size_t i = 0; i < rows.size(); ++i) {
            if (rows[i] != row) continue;
            menu.category = static_cast<SettingsCategory>(c);
            menu.settings_index = static_cast<int>(i);
            return;
        }
    }
}

void menu_open_inventory(MenuState& menu, std::vector<InventoryEntry> entries) {
    menu.page = MenuPage::Inventory;
    menu.title_screen = false;
    menu.inventory = std::move(entries);
    menu.inventory_index = 0;
    menu.status_text.clear();
    reset_repeat(menu);
}

void menu_open(MenuState& menu, bool title_screen, bool save_available) {
    menu.page = MenuPage::Main;
    menu.title_screen = title_screen;
    menu.save_available = save_available;
    menu.main_index = 0;
    menu.settings_index = 0;
    menu.control_index = 0;
    menu.awaiting_key_binding = false;
    menu.status_text.clear();
    reset_repeat(menu);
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
    reset_repeat(menu);
}

MenuResult menu_handle(MenuState& menu, const MenuInput& input, Settings& settings) {
    MenuResult result;
    if (menu.page == MenuPage::Closed) return result;

    if (menu.page == MenuPage::Inventory) {
        const int count = static_cast<int>(menu.inventory.size());
        if (input.back) {
            menu_close(menu);
            result.click = result.resumed = true;
        } else if ((input.up || input.down) && count > 0) {
            menu.inventory_index = wrap(menu.inventory_index + (input.down ? 1 : -1), count);
            result.click = true;
        } else if (input.confirm && menu.inventory_index < count) {
            const InventoryEntry& entry = menu.inventory[static_cast<std::size_t>(menu.inventory_index)];
            if (entry.action != InventoryAction::None && entry.count > 0) {
                result.action = entry.action;
                menu_close(menu);
                result.click = result.resumed = true;
            }
        }
        return result;
    }

    if (menu.page == MenuPage::Controls) {
        if (menu.awaiting_key_binding) {
            if (input.back || input.key_pressed == 256) {
                menu.awaiting_key_binding = false;
                menu.status_text = "controls_binding_cancelled";
                result.click = true;
            } else if (input.key_pressed > 0) {
                std::string error;
                if (settings_set_key_binding(settings, static_cast<ControlAction>(menu.control_index),
                                             input.key_pressed, error)) {
                    menu.awaiting_key_binding = false;
                    menu.status_text.clear();
                    result.changed = true;
                } else {
                    menu.status_text = settings_key_bindable(input.key_pressed)
                                           ? "controls_key_duplicate"
                                           : "controls_key_invalid";
                }
                result.click = true;
            }
            return result;
        }
        if (input.back) {
            menu.page = MenuPage::Main;
            menu.status_text.clear();
            result.click = true;
            return result;
        }
        if (input.up || input.down) {
            menu.control_index = wrap(menu.control_index + (input.down ? 1 : -1),
                                      static_cast<int>(kControlActionCount));
            menu.status_text.clear();
            result.click = true;
        }
        if (input.confirm) {
            menu.awaiting_key_binding = true;
            menu.status_text.clear();
            result.click = true;
        }
        return result;
    }

    if (menu.page == MenuPage::Calibration) {
        if (input.back || input.confirm) {
            menu.page = MenuPage::Settings;
            reset_repeat(menu);
            result.click = true;
            return result;
        }
        int direction = (input.right ? 1 : 0) - (input.left ? 1 : 0);
        bool repeated = false;
        if (direction != 0) {
            menu.repeat_direction = direction;
            menu.repeat_timer = kHoldRepeatDelay;
        } else {
            const int held = (input.right_held ? 1 : 0) - (input.left_held ? 1 : 0);
            if (held == 0) {
                reset_repeat(menu);
            } else if (menu.repeat_direction != held) {
                menu.repeat_direction = held;
                menu.repeat_timer = kHoldRepeatDelay;
            } else {
                menu.repeat_timer -= std::clamp(input.delta_seconds, 0.0f, 0.1f);
                if (menu.repeat_timer <= 0.0f) {
                    direction = held;
                    repeated = true;
                    menu.repeat_timer = kHoldRepeatInterval;
                }
            }
        }
        if (direction != 0) {
            result.changed = adjust_float(settings.brightness, 0.05f, 0.5f, 2.0f, direction);
            result.click = result.changed && !repeated;
        }
        return result;
    }

    const int row_count = static_cast<int>(settings_rows(menu.category).size());

    if (input.up) {
        reset_repeat(menu);
        if (menu.page == MenuPage::Main) {
            menu.main_index = next_main_index(menu, -1);
            result.click = true;
        } else if (menu.page == MenuPage::Settings) {
            menu.settings_index = wrap(menu.settings_index - 1, row_count);
            result.click = true;
        }
    }
    if (input.down) {
        reset_repeat(menu);
        if (menu.page == MenuPage::Main) {
            menu.main_index = next_main_index(menu, 1);
            result.click = true;
        } else if (menu.page == MenuPage::Settings) {
            menu.settings_index = wrap(menu.settings_index + 1, row_count);
            result.click = true;
        }
    }

    if (input.back) {
        reset_repeat(menu);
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

    const int edge_direction = (input.right ? 1 : 0) - (input.left ? 1 : 0);

    if (menu.page == MenuPage::Main) {
        reset_repeat(menu);
        if (input.confirm) {
            if (!menu_main_item_enabled(menu, menu.main_index)) return result;
            result.click = true;
            if (menu.main_index == 0) {
                menu_close(menu);
                result.resumed = true;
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

    const SettingsRow row =
        settings_rows(menu.category)[static_cast<std::size_t>(wrap(menu.settings_index, row_count))];
    if (row == SettingsRow::BrightnessCalibration) {
        reset_repeat(menu);
        if (input.confirm) {
            menu.page = MenuPage::Calibration;
            result.click = true;
        }
        return result;
    }
    if (row == SettingsRow::Back || row == SettingsRow::Reset) {
        reset_repeat(menu);
        if (input.confirm) {
            result.click = true;
            if (row == SettingsRow::Reset) {
                result.changed = reset_category(settings, menu.category);
            } else {
                menu.page = MenuPage::Main;
                menu.settings_index = 0;
            }
        }
        return result;
    }
    if (row == SettingsRow::Category) {
        reset_repeat(menu);
        const int step = edge_direction != 0 ? edge_direction : (input.confirm ? 1 : 0);
        if (step != 0) {
            const int count = static_cast<int>(SettingsCategory::Count);
            menu.category = static_cast<SettingsCategory>(wrap(static_cast<int>(menu.category) + step, count));
            result.click = true;
        }
        return result;
    }

    int direction = edge_direction;
    bool repeat_fired = false;
    if (edge_direction != 0) {
        // Fresh press: apply once, then wait before repeating while held.
        menu.repeat_direction = edge_direction;
        menu.repeat_timer = kHoldRepeatDelay;
    } else {
        const int held_direction = (input.right_held ? 1 : 0) - (input.left_held ? 1 : 0);
        if (held_direction != 0) {
            if (menu.repeat_direction != held_direction) {
                menu.repeat_direction = held_direction;
                menu.repeat_timer = kHoldRepeatDelay;
            } else {
                const float dt = std::clamp(input.delta_seconds, 0.0f, 0.1f);
                menu.repeat_timer -= dt;
                if (menu.repeat_timer <= 0.0f) {
                    direction = held_direction;
                    repeat_fired = true;
                    menu.repeat_timer = kHoldRepeatInterval;
                }
            }
        } else {
            reset_repeat(menu);
        }
    }

    if (direction != 0) {
        if (!repeat_fired) result.click = true;
        result.changed = apply_setting_direction(settings, row, direction);
        return result;
    }

    if (input.confirm) {
        reset_repeat(menu);
        result.click = true;
        if (bool* toggle = toggle_for(settings, row)) {
            *toggle = !*toggle;
            result.changed = true;
        }
    }
    return result;
}

}  // namespace sb
