#include "audio/audio.h"
#include "world/world.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace sb {
namespace {

std::string join_path(const std::string& root, const std::string& relative) {
    if (root.empty()) return relative;
    if (root.back() == '/') return root + relative;
    return root + "/" + relative;
}

int bank_index(SoundBankId id) {
    return static_cast<int>(id);
}

void unload_bank(SoundBank& bank) {
    for (Sound& alias : bank.voices) {
        if (IsSoundValid(alias)) UnloadSoundAlias(alias);
        alias = Sound{};
    }
    if (IsSoundValid(bank.source)) UnloadSound(bank.source);
    bank.source = Sound{};
    bank.next_voice = 0;
}

void unload_content(AudioEngine& audio) {
    if (IsMusicValid(audio.ambient)) {
        StopMusicStream(audio.ambient);
        UnloadMusicStream(audio.ambient);
    }
    audio.ambient = Music{};
    for (int i = 0; i < audio.buzz_count; ++i) {
        if (IsMusicValid(audio.buzz[i])) {
            StopMusicStream(audio.buzz[i]);
            UnloadMusicStream(audio.buzz[i]);
        }
        audio.buzz[i] = Music{};
        audio.buzz_pos[i][0] = audio.buzz_pos[i][1] = audio.buzz_pos[i][2] = 0.0f;
    }
    audio.buzz_count = 0;
    for (SoundBank& bank : audio.banks) unload_bank(bank);
}

bool load_bank(const std::string& path, SoundBank& bank, std::string& error) {
    bank = SoundBank{};
    bank.source = LoadSound(path.c_str());
    if (!IsSoundValid(bank.source)) {
        error = "could not load sound " + path;
        bank.source = Sound{};
        return false;
    }
    for (int i = 0; i < kAudioVoiceCount; ++i) {
        bank.voices[i] = LoadSoundAlias(bank.source);
        if (!IsSoundValid(bank.voices[i])) {
            error = "could not create a voice for " + path;
            unload_bank(bank);
            return false;
        }
    }
    return true;
}

bool load_music(const std::string& path, Music& music, std::string& error) {
    music = Music{};
    music = LoadMusicStream(path.c_str());
    if (!IsMusicValid(music)) {
        error = "could not load music " + path;
        music = Music{};
        return false;
    }
    music.looping = true;
    PlayMusicStream(music);
    return true;
}

bool is_cool_lamp(const MapLight& light) {
    return light.color[2] >= light.color[1] && light.color[2] > light.color[0];
}

bool load_content(AudioEngine& audio, const std::string& assets_root, const RuntimeMap& map, std::string& error) {
    error.clear();
    const std::string audio_root = join_path(assets_root, "audio/");
    if (!load_music(audio_root + "ambient_drone.wav", audio.ambient, error)) return false;

    // Cold-blue emergency lamps double as the audible fluorescent buzz points.
    const MapLight* selected[kMaxBuzzSources] = {};
    int selected_count = 0;
    for (const MapLight& light : map.lights) {
        if (selected_count < kMaxBuzzSources && is_cool_lamp(light)) {
            selected[selected_count++] = &light;
        }
    }
    if (selected_count == 0) {
        for (const MapLight& light : map.lights) {
            if (selected_count < kMaxBuzzSources) selected[selected_count++] = &light;
        }
    }
    for (int i = 0; i < selected_count; ++i) {
        if (!load_music(audio_root + "fluorescent_buzz.wav", audio.buzz[i], error)) {
            unload_content(audio);
            return false;
        }
        for (int axis = 0; axis < 3; ++axis) audio.buzz_pos[i][axis] = selected[i]->pos[axis];
        audio.buzz_count = i + 1;
    }

    struct BankFile {
        SoundBankId id;
        const char* file;
    };
    const BankFile files[] = {
        {SoundBankId::DoorSlide, "door_slide.wav"},
        {SoundBankId::DoorClunk, "door_clunk.wav"},
        {SoundBankId::Footstep, "footstep.wav"},
        {SoundBankId::UiClick, "ui_click.wav"},
        {SoundBankId::EnemyStep, "enemy_step.wav"},
        {SoundBankId::Caught, "caught.wav"},
        {SoundBankId::ScareStinger, "scare_stinger.wav"},
        {SoundBankId::ScareMonitorPop, "scare_monitor_pop.wav"},
        {SoundBankId::ScareMetalRattle, "scare_metal_rattle.wav"},
    };
    for (const BankFile& file : files) {
        if (!load_bank(audio_root + file.file, audio.banks[bank_index(file.id)], error)) {
            unload_content(audio);
            return false;
        }
    }
    return true;
}

float cue_gain(SoundBankId id) {
    switch (id) {
        case SoundBankId::DoorSlide: return 0.75f;
        case SoundBankId::DoorClunk: return 0.90f;
        case SoundBankId::Footstep: return 0.65f;
        case SoundBankId::UiClick: return 0.70f;
        case SoundBankId::EnemyStep: return 0.75f;
        case SoundBankId::Caught: return 0.95f;
        case SoundBankId::ScareStinger: return 0.92f;
        case SoundBankId::ScareMonitorPop: return 0.88f;
        case SoundBankId::ScareMetalRattle: return 0.90f;
        case SoundBankId::Count: break;
    }
    return 0.0f;
}

bool cue_bank(SoundCue cue, SoundBankId& out) {
    switch (cue) {
        case SoundCue::DoorSlide: out = SoundBankId::DoorSlide; return true;
        case SoundCue::DoorClunk: out = SoundBankId::DoorClunk; return true;
        case SoundCue::Footstep: out = SoundBankId::Footstep; return true;
        case SoundCue::UiClick: out = SoundBankId::UiClick; return true;
        case SoundCue::EnemyStep: out = SoundBankId::EnemyStep; return true;
        case SoundCue::Caught: out = SoundBankId::Caught; return true;
        case SoundCue::ScareStinger: out = SoundBankId::ScareStinger; return true;
        case SoundCue::ScareMonitorPop: out = SoundBankId::ScareMonitorPop; return true;
        case SoundCue::ScareMetalRattle: out = SoundBankId::ScareMetalRattle; return true;
    }
    return false;
}

void play_cue(AudioEngine& audio, SoundBankId id, float volume, float pan, float muffle) {
    if (!(volume > 0.0f)) return;
    SoundBank& bank = audio.banks[bank_index(id)];
    int voice = bank.next_voice;
    for (int i = 0; i < kAudioVoiceCount; ++i) {
        const int candidate = (bank.next_voice + i) % kAudioVoiceCount;
        if (!IsSoundPlaying(bank.voices[candidate])) {
            voice = candidate;
            break;
        }
    }
    bank.next_voice = (voice + 1) % kAudioVoiceCount;
    Sound& sound = bank.voices[voice];
    SetSoundVolume(sound, std::clamp(volume, 0.0f, 1.0f));
    SetSoundPan(sound, std::clamp(pan, -1.0f, 1.0f));
    SetSoundPitch(sound, 1.0f - 0.22f * std::clamp(muffle, 0.0f, 1.0f));
    PlaySound(sound);
}

void consume_events(AudioEngine& audio, const Settings& settings, const SoundEventQueue& queue, uint32_t& next_sequence,
                    const World& world, Vec3 listener_pos, float listener_yaw, float master) {
    const uint32_t oldest = sound_oldest_sequence(queue);
    if (next_sequence < oldest) next_sequence = oldest;
    while (next_sequence < queue.written) {
        const SoundEvent* event = sound_event_at(queue, next_sequence++);
        if (event == nullptr) continue;
        SoundBankId id = SoundBankId::Count;
        if (!cue_bank(event->cue, id)) continue;
        float volume = event->volume;
        float pan = 0.0f;
        if (event->spatial) {
            const Vec3 source{event->pos[0], event->pos[1], event->pos[2]};
            const float transmission = world_sound_transmission(world, listener_pos, source);
            const SoundSpatial spatial = sound_spatialize(listener_pos, listener_yaw, event->pos, transmission);
            if (!(spatial.gain > 0.0f)) continue;
            volume *= spatial.gain;
            pan = spatial.pan;
            if (master > 0.0f) play_cue(audio, id, master * volume * cue_gain(id), pan, spatial.muffle);
            continue;
        }
        if (master <= 0.0f) continue;
        play_cue(audio, id, master * volume * cue_gain(id), pan, 0.0f);
    }
    (void)settings;
}

}  // namespace

bool audio_init(AudioEngine& audio, const std::string& assets_root, const RuntimeMap& map, bool noaudio,
                std::string& warning, std::string& error) {
    audio = AudioEngine{};
    warning.clear();
    error.clear();
    if (noaudio) return true;

    InitAudioDevice();
    if (!IsAudioDeviceReady()) {
        warning = "audio device unavailable; continuing without sound";
        return true;
    }
    audio.active = true;
    if (!load_content(audio, assets_root, map, error)) {
        unload_content(audio);
        CloseAudioDevice();
        audio.active = false;
        return false;
    }
    return true;
}

void audio_shutdown(AudioEngine& audio) {
    if (!audio.active) {
        audio = AudioEngine{};
        return;
    }
    unload_content(audio);
    CloseAudioDevice();
    audio = AudioEngine{};
}

bool audio_refresh(AudioEngine& audio, const std::string& assets_root, const RuntimeMap& map, std::string& error) {
    error.clear();
    if (!audio.active) return true;
    AudioEngine fresh;
    fresh.active = true;
    if (!load_content(fresh, assets_root, map, error)) return false;
    const uint32_t game_sequence = audio.next_game_sequence;
    const uint32_t ui_sequence = audio.next_ui_sequence;
    unload_content(audio);
    audio = fresh;
    audio.next_game_sequence = game_sequence;
    audio.next_ui_sequence = ui_sequence;
    return true;
}

void audio_update(AudioEngine& audio, const Settings& settings, const SoundEventQueue& game_sounds,
                  const SoundEventQueue& ui_sounds, const World& world, Vec3 listener_pos, float listener_yaw_degrees) {
    if (!audio.active) return;
    const float master = settings.muted ? 0.0f : std::clamp(settings.master_volume, 0.0f, 1.0f);

    if (IsMusicValid(audio.ambient)) {
        SetMusicVolume(audio.ambient, master * 0.55f);
        SetMusicPan(audio.ambient, 0.0f);
        UpdateMusicStream(audio.ambient);
    }
    for (int i = 0; i < audio.buzz_count; ++i) {
        if (!IsMusicValid(audio.buzz[i])) continue;
        const Vec3 source{audio.buzz_pos[i][0], audio.buzz_pos[i][1], audio.buzz_pos[i][2]};
        const float transmission = world_sound_transmission(world, listener_pos, source);
        const SoundSpatial spatial = sound_spatialize(listener_pos, listener_yaw_degrees, audio.buzz_pos[i], transmission);
        SetMusicVolume(audio.buzz[i], master * 0.42f * spatial.gain);
        SetMusicPan(audio.buzz[i], spatial.pan);
        SetMusicPitch(audio.buzz[i], 1.0f - 0.18f * spatial.muffle);
        UpdateMusicStream(audio.buzz[i]);
    }

    consume_events(audio, settings, game_sounds, audio.next_game_sequence, world, listener_pos, listener_yaw_degrees,
                   master);
    consume_events(audio, settings, ui_sounds, audio.next_ui_sequence, world, listener_pos, listener_yaw_degrees, master);
}

}  // namespace sb
