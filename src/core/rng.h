#pragma once

#include <cstdint>

namespace sb {

// Small deterministic SplitMix64 generator. All gameplay randomness uses one
// seeded instance of this.
struct Rng {
    uint64_t state = 0;
};

void rng_seed(Rng& rng, uint64_t seed);
uint32_t rng_next_u32(Rng& rng);
float rng_next_float(Rng& rng);  // [0, 1)

}  // namespace sb
