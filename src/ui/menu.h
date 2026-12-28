#pragma once

#include <string>
#include <vector>

#include "game/settings.h"

namespace sb {

enum class MenuPage { Closed, Main, Settings, Controls, Calibration, Inventory };

enum class SettingsRow : int {
    Category = 0,
    // Video
    Fullscreen,
    WindowSize,
    RenderHeight,
    Vsync,
    FrameLimit,
    Fov,
    Brightness,
    BrightnessCalibration,
    Gamma,
    Crt,
    Vignette,
    VertexSnap,
    FourThree,
    ShowFps,
    // Audio
    Volume,
    EffectsVolume,
    InterfaceVolume,
    SoundCaptions,
    Mute,
    // Controls
    Sensitivity,
    InvertY,
    HeadBob,
    CrouchToggle,
    // Every category
    Reset,
    Back,
};

enum class SettingsCategory : int { Video = 0, Audio, Controls, Count };

// Rows shown for a category, top to bottom.
const std::vector<SettingsRow>& settings_rows(SettingsCategory category);

enum class InventoryAction { None, UseBattery, Throw };

// One line of the inventory screen; the game fills these in.
struct InventoryEntry {
    std::string name;
    std::string detail;
    int count = 1;
    InventoryAction action = InventoryAction::None;
};

struct MenuState {
    MenuPage page = MenuPage::Closed;
    bool title_screen = false;  // startup main menu; first item is Start Game
    bool save_available = false;
    int main_index = 0;
    int settings_index = 0;  // index into settings_rows(category)
    SettingsCategory category = SettingsCategory::Video;
    std::vector<InventoryEntry> inventory;
    int inventory_index = 0;
    int control_index = 0;
    bool awaiting_key_binding = false;
    std::string status_text;
    // Held left/right repeat on adjustable settings rows.
    int repeat_direction = 0;
    float repeat_timer = 0.0f;
};

struct MenuInput {
    bool up = false;
    bool down = false;
    bool left = false;
    bool right = false;
    bool confirm = false;
    bool back = false;
    int key_pressed = 0;
    // Held state and frame delta let settings rows keep changing while held.
    bool left_held = false;
    bool right_held = false;
    float delta_seconds = 0.0f;
};

struct MenuResult {
    bool click = false;       // any navigation or activation, for the UI click cue
    bool changed = false;     // settings values changed and should be applied/saved
    bool resumed = false;     // menu just closed back into the game
    bool save_game = false;   // request saving the current game state
    bool load_game = false;   // request loading the current save slot
    bool quit = false;        // user chose Quit to desktop
    InventoryAction action = InventoryAction::None;  // item used from the inventory
};

void menu_open(MenuState& menu, bool title_screen = false, bool save_available = false);
void menu_close(MenuState& menu);
void menu_open_inventory(MenuState& menu, std::vector<InventoryEntry> entries);
// Moves the settings cursor to `row`, switching category if needed.
void menu_select_setting(MenuState& menu, SettingsRow row);
void menu_set_save_available(MenuState& menu, bool available);
int menu_main_item_count(const MenuState& menu);
bool menu_main_item_enabled(const MenuState& menu, int index);
MenuResult menu_handle(MenuState& menu, const MenuInput& input, Settings& settings);

}  // namespace sb
