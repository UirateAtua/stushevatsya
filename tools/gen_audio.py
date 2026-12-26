#!/usr/bin/env python3
"""Generate the procedural WAV sound effects and seamless loops (stdlib only).

Every sample is built from periodic sine partials or decaying/noise envelopes,
written as deterministic 16-bit mono PCM WAV. No external assets.
"""
import argparse
import math
import os
import random
import struct
import wave

RATE = 22050
TAU = 2.0 * math.pi


def normalize(samples, peak):
    current = max((abs(v) for v in samples), default=0.0)
    if current <= 1e-9:
        return samples
    scale = peak / current
    return [v * scale for v in samples]


def write_wav(path, samples):
    frames = bytearray()
    for value in samples:
        clamped = max(-1.0, min(1.0, value))
        frames += struct.pack("<h", int(round(clamped * 32767.0)))
    with wave.open(path, "wb") as handle:
        handle.setnchannels(1)
        handle.setsampwidth(2)
        handle.setframerate(RATE)
        handle.writeframes(bytes(frames))


def make_ambient_drone():
    """8 s seamless loop: low beating partials plus a high airy shimmer."""
    duration = 8.0
    count = int(RATE * duration)
    rng = random.Random(7001)
    partials = []
    # (frequency in integer cycles over the loop, amplitude, phase)
    base = [(55.0, 0.55), (55.5, 0.35), (82.5, 0.30), (110.0, 0.20), (165.0, 0.12)]
    for freq, amp in base:
        partials.append((int(round(freq * duration)), amp, rng.uniform(0.0, TAU)))
    for _ in range(10):
        cycles = rng.randint(160, 2800)
        partials.append((cycles, 0.16 / (1.0 + (cycles / 900.0)), rng.uniform(0.0, TAU)))
    lfo = [(1, 0.12, rng.uniform(0.0, TAU)), (2, 0.08, rng.uniform(0.0, TAU)),
           (3, 0.05, rng.uniform(0.0, TAU))]
    samples = []
    for i in range(count):
        t = i / RATE
        angle = TAU * t / duration
        env = 0.78
        for cycles, depth, phase in lfo:
            env += depth * math.sin(angle * cycles + phase)
        value = 0.0
        for cycles, amp, phase in partials:
            value += amp * math.sin(angle * cycles + phase)
        samples.append(value * env)
    return normalize(samples, 0.55)


def make_fluorescent_buzz():
    """2 s seamless loop: 60/120 Hz buzz with harmonics and a tiny flicker."""
    duration = 2.0
    count = int(RATE * duration)
    partials = [
        (60.0, 0.55), (120.0, 0.35), (180.0, 0.18), (240.0, 0.14),
        (300.0, 0.08), (360.0, 0.09), (480.0, 0.06), (600.0, 0.04),
        (900.0, 0.025), (1200.0, 0.02), (2400.0, 0.012),
    ]
    phases = [0.3 * i for i in range(len(partials))]
    samples = []
    for i in range(count):
        t = i / RATE
        angle = TAU * t / duration
        tick = 0.82 + 0.12 * math.sin(angle * 2 + 0.5) + 0.06 * math.sin(angle * 7 + 1.3)
        value = 0.0
        for (freq, amp), phase in zip(partials, phases):
            value += amp * math.sin(TAU * freq * t + phase)
        samples.append(value * tick)
    return normalize(samples, 0.38)


def fade_edges(samples, attack_samples, release_samples):
    total = len(samples)
    for i in range(min(attack_samples, total)):
        samples[i] *= i / max(1, attack_samples)
    for i in range(min(release_samples, total)):
        samples[total - 1 - i] *= i / max(1, release_samples)
    return samples


def make_door_slide():
    duration = 0.85
    count = int(RATE * duration)
    rng = random.Random(7102)
    samples = []
    lp = 0.0
    lp2 = 0.0
    for i in range(count):
        t = i / RATE
        noise = rng.uniform(-1.0, 1.0)
        lp += 0.10 * (noise - lp)
        lp2 += 0.025 * (noise - lp2)
        whip = 0.025 * (noise - lp) * (0.4 + 0.6 * math.sin(TAU * 6.0 * t) ** 2)
        slide_phase = TAU * (150.0 * t + (55.0 * t * t) / duration)
        metal = 0.16 * math.sin(slide_phase) + 0.07 * math.sin(slide_phase * 2.02)
        envelope = min(1.0, t / 0.06) * min(1.0, (duration - t) / 0.12)
        samples.append((lp * 1.7 + lp2 * 0.9 + whip + metal) * envelope)
    fade_edges(samples, int(0.01 * RATE), int(0.02 * RATE))
    return normalize(samples, 0.62)


def make_door_clunk():
    duration = 0.32
    count = int(RATE * duration)
    rng = random.Random(7203)
    samples = []
    lp = 0.0
    for i in range(count):
        t = i / RATE
        noise = rng.uniform(-1.0, 1.0)
        lp += 0.22 * (noise - lp)
        thud = 0.8 * math.sin(TAU * 72.0 * t) * math.exp(-t * 20.0)
        knock = 0.35 * math.sin(TAU * 145.0 * t) * math.exp(-t * 34.0)
        rattle = 0.55 * lp * math.exp(-t * 26.0 + 1.0)
        samples.append(thud + knock + rattle)
    fade_edges(samples, int(0.002 * RATE), int(0.02 * RATE))
    return normalize(samples, 0.82)


def make_footstep():
    duration = 0.18
    count = int(RATE * duration)
    rng = random.Random(7304)
    samples = []
    lp = 0.0
    for i in range(count):
        t = i / RATE
        noise = rng.uniform(-1.0, 1.0)
        lp += 0.16 * (noise - lp)
        thump = 0.85 * math.sin(TAU * 88.0 * t) * math.exp(-t * 30.0)
        scuff = 0.9 * lp * math.exp(-t * 36.0 + 0.6)
        samples.append(thump + scuff)
    fade_edges(samples, int(0.002 * RATE), int(0.02 * RATE))
    return normalize(samples, 0.68)


def make_ui_click():
    duration = 0.075
    count = int(RATE * duration)
    rng = random.Random(7405)
    samples = []
    for i in range(count):
        t = i / RATE
        click = 0.65 * math.sin(TAU * 880.0 * t) * math.exp(-t * 70.0)
        overtone = 0.30 * math.sin(TAU * 1760.0 * t) * math.exp(-t * 90.0)
        tick = 0.3 * rng.uniform(-1.0, 1.0) * math.exp(-t * 140.0)
        samples.append(click + overtone + tick)
    fade_edges(samples, int(0.001 * RATE), int(0.01 * RATE))
    return normalize(samples, 0.58)


SOUNDS = {
    "ambient_drone": make_ambient_drone,
    "fluorescent_buzz": make_fluorescent_buzz,
    "door_slide": make_door_slide,
    "door_clunk": make_door_clunk,
    "footstep": make_footstep,
    "ui_click": make_ui_click,
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", default="assets/audio", help="output directory")
    args = parser.parse_args()
    os.makedirs(args.out, exist_ok=True)
    for name in sorted(SOUNDS):
        samples = SOUNDS[name]()
        path = os.path.join(args.out, name + ".wav")
        write_wav(path, samples)
        print(f"wrote {path} ({len(samples) / RATE:.2f}s)")


if __name__ == "__main__":
    main()
