#include "game/input.h"

namespace sb {

void latch_buttons(ButtonLatch& latch, const PlayerInput& frame_input) {
    latch.interact = latch.interact || frame_input.interact;
    latch.flashlight = latch.flashlight || frame_input.flashlight;
    latch.retry = latch.retry || frame_input.retry;
    latch.use_battery = latch.use_battery || frame_input.use_battery;
    latch.throw_item = latch.throw_item || frame_input.throw_item;
    latch.plan = latch.plan || frame_input.plan;
    latch.plan_close = latch.plan_close || frame_input.plan_close;
    if (frame_input.plan_step_x != 0 && latch.plan_step_x == 0) latch.plan_step_x = frame_input.plan_step_x;
    if (frame_input.plan_step_north != 0 && latch.plan_step_north == 0) {
        latch.plan_step_north = frame_input.plan_step_north;
    }
}

void consume_buttons(ButtonLatch& latch, PlayerInput& tick_input) {
    tick_input.interact = latch.interact;
    tick_input.flashlight = latch.flashlight;
    tick_input.retry = latch.retry;
    tick_input.use_battery = latch.use_battery;
    tick_input.throw_item = latch.throw_item;
    tick_input.plan = latch.plan;
    tick_input.plan_close = latch.plan_close;
    tick_input.plan_step_x = latch.plan_step_x;
    tick_input.plan_step_north = latch.plan_step_north;
    latch.interact = false;
    latch.flashlight = false;
    latch.retry = false;
    latch.use_battery = false;
    latch.throw_item = false;
    latch.plan = false;
    latch.plan_close = false;
    latch.plan_step_x = 0;
    latch.plan_step_north = 0;
}

}  // namespace sb
