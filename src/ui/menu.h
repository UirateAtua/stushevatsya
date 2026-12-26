#pragma once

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
    int main_index = 0;         // Start/Resume, Settings, Controls, Quit
    int settings_index = 0;     // SettingsRow
};

struct MenuInput {
    bool up = false;
    bool down = false;
    bool left = false;
    bool right = false;
    bool confirm = false;
    bool back = false;
};

struct MenuResult {
    bool click = false;    // any navigation or activation, for the UI click cue
    bool changed = false;  // settings values changed and should be applied/saved
    bool resumed = false;  // menu just closed back into the game
    bool quit = false;     // user chose Quit to desktop
};

void menu_open(MenuState& menu, bool title_screen = false);
void menu_close(MenuState& menu);
MenuResult menu_handle(MenuState& menu, const MenuInput& input, Settings& settings);

}  // namespace sb
