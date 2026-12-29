#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "core/math.h"

namespace sb {

// Sound cues are emitted by the game (and UI) as data events. The audio layer
// only reads this queue; it never touches game state.
enum class SoundCue : uint8_t {
#define SB_SOUND_CUE(symbol, identifier, basename, gain, scare) symbol,
#define SB_AUDIO_LOOP(identifier)
#include "game/sound_catalog.def"
#undef SB_AUDIO_LOOP
#undef SB_SOUND_CUE
    Count,
};

struct SoundCueInfo {
    SoundCue cue;
    const char* identifier;
    const char* filename;
    float playback_gain;
    bool scare;
};

inline constexpr SoundCueInfo kSoundCueCatalog[] = {
#define SB_SOUND_CUE(symbol, identifier, basename, gain, is_scare) \
    {SoundCue::symbol, #identifier, #basename ".wav", gain, is_scare},
#define SB_AUDIO_LOOP(identifier)
#include "game/sound_catalog.def"
#undef SB_AUDIO_LOOP
#undef SB_SOUND_CUE
};
static_assert(sizeof(kSoundCueCatalog) / sizeof(kSoundCueCatalog[0]) ==
              static_cast<std::size_t>(SoundCue::Count), "sound cue catalog and enum must stay aligned");

enum class AudioLoop : uint8_t {
#define SB_SOUND_CUE(symbol, identifier, basename, gain, is_scare)
#define SB_AUDIO_LOOP(identifier) identifier,
#include "game/sound_catalog.def"
#undef SB_AUDIO_LOOP
#undef SB_SOUND_CUE
    Count,
};

struct AudioLoopInfo {
    AudioLoop loop;
    const char* filename;
};

inline constexpr AudioLoopInfo kAudioLoopCatalog[] = {
#define SB_SOUND_CUE(symbol, identifier, basename, gain, is_scare)
#define SB_AUDIO_LOOP(identifier) {AudioLoop::identifier, #identifier ".wav"},
#include "game/sound_catalog.def"
#undef SB_AUDIO_LOOP
#undef SB_SOUND_CUE
};
static_assert(sizeof(kAudioLoopCatalog) / sizeof(kAudioLoopCatalog[0]) ==
              static_cast<std::size_t>(AudioLoop::Count), "audio loop catalog and enum must stay aligned");

const char* audio_loop_filename(AudioLoop loop);

bool sound_cue_from_name(const std::string& name, SoundCue& out);
const char* sound_cue_name(SoundCue cue);
const char* sound_caption_key(SoundCue cue);
bool sound_cue_is_scare_name(const std::string& name);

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
// Rewinds a consumer after a queue reset and skips events overwritten by the producer.
uint32_t sound_reconcile_cursor(const SoundEventQueue& queue, uint32_t cursor);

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
