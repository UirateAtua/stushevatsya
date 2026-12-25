#include "core/rng.h"

namespace sb {

void rng_seed(Rng& rng, uint64_t seed) {
    rng.state = seed + 0x9E3779B97F4A7C15ULL;
}

uint32_t rng_next_u32(Rng& rng) {
    rng.state += 0x9E3779B97F4A7C15ULL;
    uint64_t z = rng.state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    z = z ^ (z >> 31);
    return static_cast<uint32_t>(z >> 32);
}

float rng_next_float(Rng& rng) {
    return static_cast<float>(rng_next_u32(rng) >> 8) * (1.0f / 16777216.0f);
}

}  // namespace sb
