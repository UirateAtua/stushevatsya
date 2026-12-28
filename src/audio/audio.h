#pragma once

#include <cstdint>
#include <string>

#include "assets/map.h"
#include "core/math.h"
#include "game/settings.h"
#include "game/sound.h"
#include "world/world.h"
#include "raylib.h"

namespace sb {

constexpr int kAudioVoiceCount = 4;
constexpr int kMaxBuzzSources = 4;
constexpr int kMaxAmbientZones = 8;



struct SoundBank {
    Sound source{};
    Sound voices[kAudioVoiceCount]{};
    int next_voice = 0;
};

// Reads game state and sound events; never writes game state. With `noaudio`
// or headless runs the engine stays inactive and never opens an audio device.
struct AudioEngine {
    bool active = false;
    Music ambient{};
    Music buzz[kMaxBuzzSources]{};
    int buzz_count = 0;
    float buzz_pos[kMaxBuzzSources][3] = {};
    Music zone_music[kMaxAmbientZones]{};
    int zone_count = 0;
    float zone_min[kMaxAmbientZones][3] = {};
    float zone_max[kMaxAmbientZones][3] = {};
    float zone_volume[kMaxAmbientZones] = {};
    float zone_fade_distance[kMaxAmbientZones] = {};
    float zone_gain[kMaxAmbientZones] = {};
    SoundBank banks[static_cast<int>(SoundCue::Count)]{};
    uint32_t next_game_sequence = 0;
    uint32_t next_ui_sequence = 0;
};

// `noaudio` guarantees that InitAudioDevice is never called. If the device
// cannot be opened the engine stays silent and fills `warning`, not `error`.
bool audio_init(AudioEngine& audio, const std::string& assets_root, const RuntimeMap& map, bool noaudio,
                std::string& warning, std::string& error);
void audio_shutdown(AudioEngine& audio);

// Reloads WAV content (used by F5). Keeps the event sequence cursors so old
// cues are not replayed. No-op when the engine is inactive.
bool audio_refresh(AudioEngine& audio, const std::string& assets_root, const RuntimeMap& map, std::string& error);

void audio_update(AudioEngine& audio, const Settings& settings, const SoundEventQueue& game_sounds,
                  const SoundEventQueue& ui_sounds, const World& world, Vec3 listener_pos, float listener_yaw_degrees);

}  // namespace sb
