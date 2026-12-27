#include "game/sound.h"

#include <algorithm>
#include <cmath>

namespace sb {

bool sound_cue_from_name(const std::string& name, SoundCue& out) {
    for (const SoundCueInfo& info : kSoundCueCatalog) {
        if (name == info.identifier) {
            out = info.cue;
            return true;
        }
    }
    return false;
}

const char* sound_cue_name(SoundCue cue) {
    for (const SoundCueInfo& info : kSoundCueCatalog) {
        if (info.cue == cue) return info.identifier;
    }
    return "";
}

bool sound_cue_is_scare_name(const std::string& name) {
    for (const SoundCueInfo& info : kSoundCueCatalog) {
        if (name == info.identifier) return info.scare;
    }
    return false;
}

const char* audio_loop_filename(AudioLoop loop) {
    for (const AudioLoopInfo& info : kAudioLoopCatalog) {
        if (info.loop == loop) return info.filename;
    }
    return "";
}

void sound_push(SoundEventQueue& queue, const SoundEvent& event) {
    queue.events[queue.written % SoundEventQueue::kCapacity] = event;
    ++queue.written;
}

const SoundEvent* sound_event_at(const SoundEventQueue& queue, uint32_t sequence) {
    if (sequence >= queue.written) return nullptr;
    if (queue.written - sequence > SoundEventQueue::kCapacity) return nullptr;
    return &queue.events[sequence % SoundEventQueue::kCapacity];
}

uint32_t sound_oldest_sequence(const SoundEventQueue& queue) {
    if (queue.written <= SoundEventQueue::kCapacity) return 0;
    return queue.written - SoundEventQueue::kCapacity;
}

SoundSpatial sound_spatialize(Vec3 listener_pos, float listener_yaw_degrees, const float source_pos[3],
                              float transmission) {
    SoundSpatial out;
    const float dx = source_pos[0] - listener_pos.x;
    const float dy = source_pos[1] - listener_pos.y;
    const float dz = source_pos[2] - listener_pos.z;
    const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
    constexpr float kMaxDistance = 20.0f;
    const float window = std::clamp(1.0f - distance / kMaxDistance, 0.0f, 1.0f);
    if (window <= 0.0f) return out;
    const float blocked = std::clamp(1.0f - transmission, 0.0f, 1.0f);
    const float clear = 1.0f - blocked;
    out.muffle = blocked;
    out.gain = window / (1.0f + 0.10f * distance + 0.04f * distance * distance) *
               std::pow(clear, 1.25f);

    const float flat = std::sqrt(dx * dx + dz * dz);
    if (flat > 1e-5f) {
        const float yaw = listener_yaw_degrees * 3.14159265358979323846f / 180.0f;
        // Camera right for a horizontal view: (cos yaw, 0, sin yaw).
        const float right_dot = (dx * std::cos(yaw) + dz * std::sin(yaw)) / flat;
        out.pan = std::clamp(right_dot, -1.0f, 1.0f);
    }
    return out;
}

}  // namespace sb
