#pragma once

#include <cstdint>

#include "core/math.h"

namespace sb {

// Sound cues are emitted by the game (and UI) as data events. The audio layer
// only reads this queue; it never touches game state.
enum class SoundCue : uint8_t {
    Footstep = 0,
    DoorSlide,
    DoorClunk,
    UiClick,
    EnemyStep,
    Caught,
    ScareStinger,
    ScareMonitorPop,
    ScareMetalRattle,
};

struct SoundEvent {
    SoundCue cue = SoundCue::UiClick;
    bool spatial = false;
    float pos[3] = {0.0f, 0.0f, 0.0f};
    float volume = 1.0f;  // before master volume/mute
};

struct SoundEventQueue {
    static constexpr uint32_t kCapacity = 64;
    SoundEvent events[kCapacity];
    uint32_t written = 0;
};

// Appends one cue, overwriting the oldest if the queue is full.
void sound_push(SoundEventQueue& queue, const SoundEvent& event);

// Returns the event for a monotonic sequence number, or nullptr if that
// sequence has not been written or was already overwritten.
const SoundEvent* sound_event_at(const SoundEventQueue& queue, uint32_t sequence);
uint32_t sound_oldest_sequence(const SoundEventQueue& queue);

// Distance attenuation, stereo pan and occlusion muffle for a point sound
// relative to the listener. Pan is -1 (left) .. +1 (right); `gain` is 0 beyond
// the 20 m range. `transmission` is the wall/door line-of-sight factor
// (1 = clear, lower = more walls); it attenuates gain and raises `muffle` so
// the audio layer can lower pitch and soften walled-off sounds.
struct SoundSpatial {
    float gain = 0.0f;
    float pan = 0.0f;
    float muffle = 0.0f;
};

SoundSpatial sound_spatialize(Vec3 listener_pos, float listener_yaw_degrees, const float source_pos[3],
                              float transmission = 1.0f);

}  // namespace sb
