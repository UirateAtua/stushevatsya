#include "core/fixed_step.h"

#include <cmath>

namespace sb {

void fixed_clock_reset(FixedClock& clock) {
    clock.accumulator = 0.0;
}

int fixed_step_advance(FixedClock& clock, double frame_dt) {
    if (!(frame_dt > 0.0)) frame_dt = 0.0;
    if (frame_dt > kMaxFrameDelta) frame_dt = kMaxFrameDelta;
    clock.accumulator += frame_dt;
    int ticks = static_cast<int>(std::floor((clock.accumulator + 1e-9) / kTickSeconds));
    if (ticks < 0) ticks = 0;
    clock.accumulator -= static_cast<double>(ticks) * kTickSeconds;
    if (clock.accumulator < 0.0 && clock.accumulator > -1e-9) clock.accumulator = 0.0;
    if (clock.accumulator >= kTickSeconds) clock.accumulator = kTickSeconds - 1e-12;
    return ticks;
}

float fixed_step_alpha(const FixedClock& clock) {
    double alpha = clock.accumulator / kTickSeconds;
    if (!(alpha > 0.0)) return 0.0f;
    if (alpha >= 1.0) return 0.99999994f;
    return static_cast<float>(alpha);
}

}  // namespace sb
