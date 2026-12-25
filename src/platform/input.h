#pragma once

#include "game/input.h"

namespace sb {

// Samples keyboard/mouse once per rendered frame into the PlayerInput seam.
// Button edges are one-frame events; the game latches them until a tick runs.
PlayerInput poll_player_input();
void capture_mouse(bool capture);

struct DebugKeys {
    bool toggle_colliders = false;
};

DebugKeys poll_debug_keys();

}  // namespace sb
