#include "game/input.h"

namespace sb {

void latch_buttons(ButtonLatch& latch, const PlayerInput& frame_input) {
    latch.interact = latch.interact || frame_input.interact;
    latch.flashlight = latch.flashlight || frame_input.flashlight;
    latch.retry = latch.retry || frame_input.retry;
    latch.use_battery = latch.use_battery || frame_input.use_battery;
    latch.throw_item = latch.throw_item || frame_input.throw_item;
}

void consume_buttons(ButtonLatch& latch, PlayerInput& tick_input) {
    tick_input.interact = latch.interact;
    tick_input.flashlight = latch.flashlight;
    tick_input.retry = latch.retry;
    tick_input.use_battery = latch.use_battery;
    tick_input.throw_item = latch.throw_item;
    latch.interact = false;
    latch.flashlight = false;
    latch.retry = false;
    latch.use_battery = false;
    latch.throw_item = false;
}

}  // namespace sb
