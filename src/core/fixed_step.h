#pragma once

namespace sb {

constexpr double kTickRate = 60.0;
constexpr double kTickSeconds = 1.0 / kTickRate;
constexpr double kMaxFrameDelta = 0.25;

// Fixed 60 Hz accumulator. Frame deltas are clamped to 0.25 s so a stalled
// window cannot trigger a long catch-up burst.
struct FixedClock {
    double accumulator = 0.0;
};

void fixed_clock_reset(FixedClock& clock);

// Adds a frame delta (clamped) and returns how many whole ticks should run.
int fixed_step_advance(FixedClock& clock, double frame_dt);

// Fraction of the next tick already accumulated, in [0, 1).
float fixed_step_alpha(const FixedClock& clock);

}  // namespace sb
