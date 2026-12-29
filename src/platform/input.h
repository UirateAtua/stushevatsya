#pragma once

#include "game/input.h"
#include "ui/menu.h"

namespace sb {

// Samples keyboard/mouse once per rendered frame into the PlayerInput seam.
// Button edges are one-frame events; the game latches them until a tick runs.
PlayerInput poll_player_input(const Settings& settings);
void capture_mouse(bool capture);

struct DebugKeys {
    bool toggle_overlay = false;  // F1
    bool toggle_colliders = false;  // F2
    bool toggle_noclip = false;  // F3
    bool cycle_post = false;  // F4
    bool reload_assets = false;  // F5
    bool toggle_draft_walls = false;  // F6
    bool pause = false;  // Esc
};

DebugKeys poll_debug_keys();
bool inventory_key_pressed(const Settings& settings);

// Keyboard navigation for the pause/settings menu. Esc is reported as `back`.
// Held left/right state and delta time drive key-repeat on settings values.
MenuInput poll_menu_input(float delta_seconds);

}  // namespace sb
