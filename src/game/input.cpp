#include "game/input.h"

namespace sb {

void latch_buttons(ButtonLatch& latch, const PlayerInput& frame_input) {
    latch.interact = latch.interact || frame_input.interact;
    latch.flashlight = latch.flashlight || frame_input.flashlight;
}

void consume_buttons(ButtonLatch& latch, PlayerInput& tick_input) {
    tick_input.interact = latch.interact;
    tick_input.flashlight = latch.flashlight;
    latch.interact = false;
    latch.flashlight = false;
}

}  // namespace sb
