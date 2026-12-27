#pragma once

#include <string>

#include "game/settings.h"

namespace sb {

enum class MenuPage { Closed, Main, Settings, Controls };

enum class SettingsRow : int {
    Volume = 0,
    Mute,
    Sensitivity,
    InvertY,
    Fov,
    Brightness,
    Crt,
    Fullscreen,
    Vsync,
    HeadBob,
    VertexSnap,
    FourThree,
    Back,
    Count,
};

inline int settings_row_count() { return static_cast<int>(SettingsRow::Count); }

struct MenuState {
    MenuPage page = MenuPage::Closed;
    bool title_screen = false;  // startup main menu; first item is Start Game
    bool save_available = false;
    int main_index = 0;
    int settings_index = 0;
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
};

void menu_open(MenuState& menu, bool title_screen = false, bool save_available = false);
void menu_close(MenuState& menu);
void menu_set_save_available(MenuState& menu, bool available);
int menu_main_item_count(const MenuState& menu);
bool menu_main_item_enabled(const MenuState& menu, int index);
MenuResult menu_handle(MenuState& menu, const MenuInput& input, Settings& settings);

}  // namespace sb
