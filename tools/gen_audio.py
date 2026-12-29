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

from sound_catalog import all_audio_names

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


def make_enemy_step():
    """Heavy, slightly wet footfall with a low resonant body."""
    duration = 0.24
    count = int(RATE * duration)
    rng = random.Random(7506)
    samples = []
    lp = 0.0
    for i in range(count):
        t = i / RATE
        noise = rng.uniform(-1.0, 1.0)
        lp += 0.10 * (noise - lp)
        body = 0.95 * math.sin(TAU * 54.0 * t) * math.exp(-t * 15.0)
        scrape = 0.45 * lp * math.exp(-t * 19.0)
        samples.append(body + scrape)
    fade_edges(samples, int(0.002 * RATE), int(0.025 * RATE))
    return normalize(samples, 0.72)


def make_enemy_suspicious():
    duration = 0.42
    count = int(RATE * duration)
    samples = []
    for i in range(count):
        t = i / RATE
        env = math.exp(-t * 8.0)
        samples.append(env * (0.32 * math.sin(TAU * 640.0 * t) +
                              0.18 * math.sin(TAU * 960.0 * t) +
                              0.08 * math.sin(TAU * 1280.0 * t)))
    fade_edges(samples, int(0.002 * RATE), int(0.04 * RATE))
    return normalize(samples, 0.52)


def make_enemy_searching():
    duration = 0.62
    count = int(RATE * duration)
    rng = random.Random(7731)
    samples = []
    low = 0.0
    for i in range(count):
        t = i / RATE
        low += 0.08 * (rng.uniform(-1.0, 1.0) - low)
        envelope = math.sin(math.pi * min(1.0, t / duration)) ** 2
        samples.append(envelope * (0.24 * math.sin(TAU * 310.0 * t) +
                                   0.18 * math.sin(TAU * 465.0 * t) + 0.12 * low))
    fade_edges(samples, int(0.004 * RATE), int(0.06 * RATE))
    return normalize(samples, 0.48)


def make_enemy_lost():
    duration = 0.50
    count = int(RATE * duration)
    samples = []
    for i in range(count):
        t = i / RATE
        env = math.exp(-t * 5.5)
        frequency = 520.0 - 280.0 * (t / duration)
        samples.append(env * 0.34 * math.sin(TAU * frequency * t))
    fade_edges(samples, int(0.002 * RATE), int(0.05 * RATE))
    return normalize(samples, 0.48)


def make_caught():
    """Short dissonant impact sting for the fail transition."""
    duration = 0.72
    count = int(RATE * duration)
    rng = random.Random(7607)
    samples = []
    lp = 0.0
    for i in range(count):
        t = i / RATE
        noise = rng.uniform(-1.0, 1.0)
        lp += 0.035 * (noise - lp)
        env = math.exp(-t * 4.8)
        tone = math.sin(TAU * (47.0 * t - 13.0 * t * t))
        overtone = math.sin(TAU * 93.0 * t) * 0.28
        samples.append(env * (0.72 * tone + overtone + 0.22 * lp))
    fade_edges(samples, int(0.003 * RATE), int(0.04 * RATE))
    return normalize(samples, 0.82)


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


def make_bottle_impact():
    """Thrown bottle landing: glassy inharmonic ring, low body thud, grit tail."""
    duration = 0.34
    count = int(RATE * duration)
    rng = random.Random(7406)
    samples = []
    grit = 0.0
    for i in range(count):
        t = i / RATE
        noise = rng.uniform(-1.0, 1.0)
        grit += 0.30 * (noise - grit)
        # Inharmonic glass partials with slightly detuned decay rates.
        ring = (0.62 * math.sin(TAU * 1890.0 * t) * math.exp(-t * 34.0) +
                0.38 * math.sin(TAU * 2760.0 * t) * math.exp(-t * 46.0) +
                0.24 * math.sin(TAU * 3510.0 * t) * math.exp(-t * 58.0) +
                0.16 * math.sin(TAU * 4430.0 * t) * math.exp(-t * 72.0))
        # Short low thud as the body meets the floor.
        thud = 0.55 * math.sin(TAU * 165.0 * t) * math.exp(-t * 64.0)
        # Sliding grit as the bottle settles.
        settle = grit * math.exp(-t * 26.0) * 0.35
        samples.append(ring + thud + settle)
    fade_edges(samples, int(0.001 * RATE), int(0.05 * RATE))
    return normalize(samples, 0.72)


def make_scare_monitor_pop():
    """Short CRT/relay failure: capacitor snap, descending buzz and glassy fizz."""
    duration = 0.72
    count = int(RATE * duration)
    rng = random.Random(7719)
    samples = []
    low = 0.0
    high = 0.0
    for i in range(count):
        t = i / RATE
        noise = rng.uniform(-1.0, 1.0)
        low += 0.08 * (noise - low)
        high += 0.42 * (noise - high)
        snap = 0.65 * math.sin(TAU * 1120.0 * t) * math.exp(-t * 58.0)
        sweep_phase = TAU * (520.0 * t - 245.0 * t * t)
        buzz = math.sin(sweep_phase) * math.exp(-t * 5.8)
        fizz = (high - low * 0.45) * math.exp(-t * 7.0)
        samples.append(0.55 * snap + 0.44 * buzz + 0.28 * fizz)
    fade_edges(samples, int(0.001 * RATE), int(0.08 * RATE))
    return normalize(samples, 0.68)


def make_scare_metal_rattle():
    """Loose locker latch and sheet-metal rattle, with irregular decaying hits."""
    duration = 0.88
    count = int(RATE * duration)
    rng = random.Random(7720)
    impacts = [(0.04, 0.9), (0.13, 0.55), (0.26, 0.44), (0.43, 0.30), (0.57, 0.18)]
    samples = []
    low = 0.0
    for i in range(count):
        t = i / RATE
        noise = rng.uniform(-1.0, 1.0)
        low += 0.16 * (noise - low)
        ring = 0.0
        for start, amplitude in impacts:
            if t >= start:
                local = t - start
                env = math.exp(-local * (9.0 + amplitude * 5.0))
                ring += amplitude * env * (
                    0.55 * math.sin(TAU * 192.0 * local) +
                    0.32 * math.sin(TAU * 317.0 * local + 0.8) +
                    0.18 * math.sin(TAU * 463.0 * local + 1.6))
        samples.append(ring + 0.22 * low * math.exp(-t * 5.0))
    fade_edges(samples, int(0.002 * RATE), int(0.09 * RATE))
    return normalize(samples, 0.72)


def make_scare_stinger():
    """0.95 s localized pipe crash: a soft reverse swell into a detuned metal hit."""
    duration = 0.95
    count = int(RATE * duration)
    rng = random.Random(7708)
    samples = []
    lp = 0.0
    lp2 = 0.0
    for i in range(count):
        t = i / RATE
        noise = rng.uniform(-1.0, 1.0)
        lp += 0.14 * (noise - lp)
        lp2 += 0.035 * (noise - lp2)
        # A low pre-impact swell gives the ear a brief warning before the clang.
        swell = max(0.0, min(1.0, t / 0.22)) ** 2 * math.exp(-t * 1.8)
        impact_t = max(0.0, t - 0.20)
        impact = math.exp(-impact_t * 7.5) if t >= 0.20 else 0.0
        body = math.sin(TAU * (63.0 * impact_t - 8.0 * impact_t * impact_t))
        metal = (0.55 * math.sin(TAU * 173.0 * impact_t) +
                 0.32 * math.sin(TAU * 287.0 * impact_t + 0.7) +
                 0.19 * math.sin(TAU * 421.0 * impact_t + 1.4))
        rattle = (0.75 * lp + 0.35 * lp2) * math.exp(-impact_t * 11.0)
        samples.append(0.11 * swell * lp + impact * (0.28 * body + 0.38 * metal + 0.30 * rattle))
    fade_edges(samples, int(0.003 * RATE), int(0.08 * RATE))
    return normalize(samples, 0.70)


def make_hide_rustle():
    """Squeezing into a nook: two soft cloth scuffles over a low body shift."""
    duration = 0.52
    count = int(RATE * duration)
    rng = random.Random(7721)
    samples = []
    lp = 0.0
    for i in range(count):
        t = i / RATE
        noise = rng.uniform(-1.0, 1.0)
        lp += 0.09 * (noise - lp)
        # Two overlapping swishes as fabric drags and settles.
        swish_a = math.exp(-((t - 0.10) / 0.11) ** 2)
        swish_b = 0.7 * math.exp(-((t - 0.30) / 0.13) ** 2)
        body = 0.4 * math.sin(TAU * 96.0 * t) * math.exp(-t * 6.0)
        samples.append((swish_a + swish_b) * (lp * 1.6 + 0.18 * body))
    fade_edges(samples, int(0.004 * RATE), int(0.05 * RATE))
    return normalize(samples, 0.52)


def make_note_rustle():
    """Picking up and unfolding a sheet of paper: bright dry crackle."""
    duration = 0.34
    count = int(RATE * duration)
    rng = random.Random(7722)
    samples = []
    prev_input = 0.0
    prev_output = 0.0
    for i in range(count):
        t = i / RATE
        noise = rng.uniform(-1.0, 1.0)
        # One-pole high-pass keeps only the dry crackle of the sheet.
        hp = 0.78 * (prev_output + noise - prev_input)
        prev_input = noise
        prev_output = hp
        # A fast opening flick then lighter settling crackles.
        flick = math.exp(-((t - 0.045) / 0.030) ** 2)
        settle = 0.55 * math.exp(-((t - 0.16) / 0.10) ** 2)
        samples.append((flick + settle) * hp * 1.8)
    fade_edges(samples, int(0.002 * RATE), int(0.04 * RATE))
    return normalize(samples, 0.6)


def make_footstep_tile():
    """Short ceramic-tile step: crisp heel tick with a small hollow room body."""
    duration = 0.17
    count = int(RATE * duration)
    samples = []
    rng = random.Random(7311)
    low = 0.0
    for i in range(count):
        t = i / RATE
        noise = rng.uniform(-1.0, 1.0)
        low += 0.11 * (noise - low)
        env = math.exp(-t * 27.0)
        heel = math.exp(-((t - 0.018) / 0.012) ** 2)
        toe = 0.42 * math.exp(-((t - 0.075) / 0.022) ** 2)
        body = 0.30 * math.sin(TAU * 205.0 * t) + 0.12 * math.sin(TAU * 410.0 * t)
        samples.append(env * ((heel + toe) * (0.50 * noise + 0.20 * low) + body))
    fade_edges(samples, int(0.001 * RATE), int(0.035 * RATE))
    return normalize(samples, 0.48)


def make_footstep_metal():
    """Hollow metal tread with two bright clacks and a short resonant ring."""
    duration = 0.24
    count = int(RATE * duration)
    samples = []
    rng = random.Random(7312)
    low = 0.0
    for i in range(count):
        t = i / RATE
        noise = rng.uniform(-1.0, 1.0)
        low += 0.045 * (noise - low)
        strike = math.exp(-((t - 0.018) / 0.009) ** 2) + 0.48 * math.exp(-((t - 0.085) / 0.014) ** 2)
        ring = math.exp(-t * 15.0) * (0.45 * math.sin(TAU * 510.0 * t) +
                                      0.24 * math.sin(TAU * 785.0 * t + 0.2) +
                                      0.10 * math.sin(TAU * 1260.0 * t))
        samples.append(strike * (0.38 * noise + 0.15 * low) + ring)
    fade_edges(samples, int(0.001 * RATE), int(0.065 * RATE))
    return normalize(samples, 0.42)


def make_footstep_wood():
    """Muted wooden footfall: rounded low thump and a quick dry creak."""
    duration = 0.19
    count = int(RATE * duration)
    samples = []
    rng = random.Random(7313)
    low = 0.0
    for i in range(count):
        t = i / RATE
        noise = rng.uniform(-1.0, 1.0)
        low += 0.18 * (noise - low)
        thud = math.exp(-((t - 0.028) / 0.024) ** 2)
        creak = math.exp(-((t - 0.06) / 0.045) ** 2) * math.sin(TAU * (170.0 * t + 24.0 * t * t))
        samples.append(thud * (0.46 * low + 0.12 * noise) + 0.25 * creak)
    fade_edges(samples, int(0.002 * RATE), int(0.045 * RATE))
    return normalize(samples, 0.50)


def make_pipe_hum():
    """Six-second seamless low pipe resonance with slow beating harmonics."""
    duration = 6.0
    count = int(RATE * duration)
    rng = random.Random(7421)
    partials = []
    for frequency, amplitude in ((42.0, 0.42), (63.0, 0.27), (84.0, 0.18),
                                 (126.0, 0.12), (168.0, 0.07), (252.0, 0.04)):
        partials.append((int(round(frequency * duration)), amplitude, rng.uniform(0.0, TAU)))
    samples = []
    for i in range(count):
        angle = TAU * i / count
        env = 0.78 + 0.13 * math.sin(angle) + 0.06 * math.sin(angle * 2.0 + 0.4)
        value = sum(amp * math.sin(angle * cycles + phase) for cycles, amp, phase in partials)
        samples.append(value * env)
    return normalize(samples, 0.42)


def make_water_drip():
    """Six-second seamless damp drip loop, with three soft periodic impacts."""
    duration = 6.0
    count = int(RATE * duration)
    samples = []
    rng = random.Random(7422)
    positions = (0.55, 2.35, 4.65)
    phases = (0.1, 1.7, 2.4)
    for i in range(count):
        t = i / RATE
        value = 0.035 * math.sin(TAU * 37.0 * t) + 0.018 * math.sin(TAU * 61.0 * t + 0.3)
        for index, position in enumerate(positions):
            delta = (t - position) % duration
            if delta < 0.34:
                value += math.exp(-delta * 17.0) * (
                    0.22 * math.sin(TAU * (720.0 + index * 95.0) * delta + phases[index]) +
                    0.11 * math.sin(TAU * (1320.0 + index * 120.0) * delta)
                )
        noise = rng.uniform(-1.0, 1.0)
        value += 0.006 * noise
        samples.append(value)
    # Blend a tiny loop seam to hide deterministic noise's discontinuity.
    fade = int(0.035 * RATE)
    for i in range(fade):
        t = (i + 1) / fade
        blended = samples[i] * (1.0 - t) + samples[-fade + i] * t
        samples[i] = blended
        samples[-fade + i] = blended
    return normalize(samples, 0.32)


def make_air_vent():
    """Four-second seamless ventilation bed with fan blade harmonics and air."""
    duration = 4.0
    count = int(RATE * duration)
    rng = random.Random(7423)
    partials = []
    for frequency, amplitude in ((48.0, 0.36), (96.0, 0.24), (144.0, 0.13),
                                 (192.0, 0.08), (288.0, 0.05), (384.0, 0.03)):
        partials.append((int(round(frequency * duration)), amplitude, rng.uniform(0.0, TAU)))
    samples = []
    for i in range(count):
        angle = TAU * i / count
        hum = sum(amp * math.sin(angle * cycles + phase) for cycles, amp, phase in partials)
        air = 0.045 * math.sin(angle * 18.0 + 0.6) + 0.025 * math.sin(angle * 43.0 + 2.1)
        samples.append(hum * (0.82 + 0.08 * math.sin(angle * 2.0)) + air)
    return normalize(samples, 0.34)


def make_pencil_draw():
    """Dry graphite strokes: bright grain with several short pressure changes."""
    duration = 0.46
    count = int(RATE * duration)
    rng = random.Random(7424)
    low = 0.0
    slower = 0.0
    samples = []
    for i in range(count):
        t = i / RATE
        noise = rng.uniform(-1.0, 1.0)
        low += 0.24 * (noise - low)
        slower += 0.035 * (noise - slower)
        stroke = 0.34 + 0.66 * (0.5 + 0.5 * math.sin(TAU * 7.5 * t + 0.7))
        grit = 0.78 * (noise - low) + 0.22 * (low - slower)
        squeak = 0.12 * math.sin(TAU * (920.0 + 180.0 * math.sin(TAU * 3.0 * t)) * t)
        envelope = math.sin(math.pi * min(1.0, t / duration)) ** 0.45
        samples.append(envelope * stroke * (grit + squeak))
    return normalize(samples, 0.48)


def make_pencil_erase():
    """Broad, dry paper abrasion with two deliberate back-and-forth rubs."""
    duration = 0.58
    count = int(RATE * duration)
    rng = random.Random(7425)
    low = 0.0
    mid = 0.0
    samples = []
    for i in range(count):
        t = i / RATE
        noise = rng.uniform(-1.0, 1.0)
        low += 0.12 * (noise - low)
        mid += 0.34 * (noise - mid)
        rubbing = max(0.0, math.sin(TAU * 3.7 * t + 0.3)) ** 1.4
        pressure = 0.24 + 0.76 * rubbing
        rasp = 0.62 * (noise - mid) + 0.38 * (mid - low)
        paper = 0.13 * math.sin(TAU * 510.0 * t + 0.8 * math.sin(TAU * 2.0 * t))
        envelope = math.sin(math.pi * min(1.0, t / duration)) ** 0.5
        samples.append(envelope * pressure * (rasp + paper))
    return normalize(samples, 0.46)


def make_wall_grind():
    """A short concrete shift: low mechanical strain, grit and a settling thud."""
    duration = 1.05
    count = int(RATE * duration)
    rng = random.Random(7426)
    low = 0.0
    mid = 0.0
    samples = []
    for i in range(count):
        t = i / RATE
        noise = rng.uniform(-1.0, 1.0)
        low += 0.045 * (noise - low)
        mid += 0.16 * (noise - mid)
        ramp = min(1.0, t / 0.12)
        release = min(1.0, (duration - t) / 0.20)
        envelope = max(0.0, ramp * release)
        strain = (0.42 * math.sin(TAU * (49.0 * t + 5.0 * t * t)) +
                  0.22 * math.sin(TAU * (97.0 * t + 2.5 * t * t)))
        grit = 0.50 * (mid - low) + 0.18 * low + 0.12 * noise
        settle = 0.18 * math.sin(TAU * 68.0 * t) * math.exp(-max(0.0, t - 0.76) * 16.0)
        samples.append(envelope * (strain + grit) + settle)
    return normalize(samples, 0.52)



def make_phone_ring():
    """A two-burst analogue desk-phone ring with a slightly detuned bell pair."""
    duration = 1.15
    count = int(RATE * duration)
    rng = random.Random(7427)
    samples = []
    for i in range(count):
        t = i / RATE
        pulse = 1.0 if (0.04 <= t < 0.42 or 0.58 <= t < 0.96) else 0.0
        phase = t % 0.54
        edge = min(1.0, max(0.0, phase / 0.025), max(0.0, (0.42 - phase) / 0.025))
        carrier = (0.58 * math.sin(TAU * 930.0 * t) +
                   0.34 * math.sin(TAU * 1380.0 * t + 0.3) +
                   0.16 * math.sin(TAU * 1860.0 * t + 1.1))
        grit = 0.018 * rng.uniform(-1.0, 1.0)
        samples.append(pulse * edge * carrier + grit * pulse)
    fade_edges(samples, int(0.008 * RATE), int(0.025 * RATE))
    return normalize(samples, 0.48)


def make_radio_click():
    duration = 0.18
    count = int(RATE * duration)
    rng = random.Random(7811)
    samples = []
    low = 0.0
    for i in range(count):
        t = i / RATE
        noise = rng.uniform(-1.0, 1.0)
        low += 0.34 * (noise - low)
        envelope = math.exp(-t * 24.0)
        tick = 0.22 * math.sin(TAU * 1700.0 * t) * math.exp(-t * 55.0)
        samples.append(envelope * (0.55 * (noise - low) + 0.18 * low) + tick)
    fade_edges(samples, int(0.001 * RATE), int(0.018 * RATE))
    return normalize(samples, 0.48)


def make_line_busy():
    duration = 1.15
    count = int(RATE * duration)
    samples = []
    for i in range(count):
        t = i / RATE
        pulse = 1.0 if (0.04 <= t < 0.42 or 0.66 <= t < 1.04) else 0.0
        edge_phase = t % 0.62
        edge = min(1.0, max(0.0, edge_phase / 0.035), max(0.0, (0.42 - edge_phase) / 0.035))
        tone = 0.55 * math.sin(TAU * 480.0 * t) + 0.45 * math.sin(TAU * 620.0 * t)
        samples.append(pulse * edge * tone)
    fade_edges(samples, int(0.006 * RATE), int(0.025 * RATE))
    return normalize(samples, 0.46)


def make_knock():
    duration = 0.78
    count = int(RATE * duration)
    rng = random.Random(7813)
    samples = []
    low = 0.0
    for i in range(count):
        t = i / RATE
        noise = rng.uniform(-1.0, 1.0)
        low += 0.11 * (noise - low)
        value = 0.0
        for start, amplitude in ((0.05, 0.9), (0.36, 0.72)):
            local = t - start
            if local >= 0.0:
                envelope = math.exp(-local * 18.0)
                body = math.sin(TAU * (72.0 * local - 12.0 * local * local))
                metal = 0.38 * math.sin(TAU * 184.0 * local) + 0.17 * math.sin(TAU * 317.0 * local)
                value += amplitude * envelope * (0.55 * body + metal + 0.12 * low)
        samples.append(value)
    fade_edges(samples, int(0.002 * RATE), int(0.08 * RATE))
    return normalize(samples, 0.72)


def make_line_hiss():
    duration = 8.0
    count = int(RATE * duration)
    partials = [(int(round(freq * duration)), amp, phase)
                for freq, amp, phase in ((57.0, 0.30, 0.2), (312.0, 0.22, 1.1),
                                         (468.0, 0.18, 2.4), (936.0, 0.10, 0.7),
                                         (1872.0, 0.06, 1.8), (2640.0, 0.035, 0.4))]
    samples = []
    for i in range(count):
        angle = TAU * i / count
        bed = sum(amp * math.sin(TAU * cycles * i / count + phase)
                  for cycles, amp, phase in partials)
        flutter = 0.86 + 0.10 * math.sin(angle * 3.0) + 0.04 * math.sin(angle * 7.0)
        samples.append(bed * flutter)
    return normalize(samples, 0.26)


def make_concrete_pump():
    duration = 8.0
    count = int(RATE * duration)
    partials = [(int(round(freq * duration)), amp, phase)
                for freq, amp, phase in ((31.0, 0.42, 0.0), (62.0, 0.24, 0.3),
                                         (94.0, 0.12, 0.9), (124.0, 0.08, 1.5),
                                         (248.0, 0.055, 0.4), (372.0, 0.035, 2.0))]
    samples = []
    for i in range(count):
        angle = TAU * i / count
        rumble = sum(amp * math.sin(TAU * cycles * i / count + phase)
                     for cycles, amp, phase in partials)
        pressure = 0.66 + 0.26 * math.sin(angle * 2.0 - 0.8) + 0.08 * math.sin(angle * 5.0)
        samples.append(rumble * pressure)
    return normalize(samples, 0.34)


# Generator names mirror catalog basenames (`make_<basename>`). The shared
# catalog decides which of these functions are emitted as runtime WAV assets.
GENERATORS = {
    value.__name__[5:]: value
    for value in globals().values()
    if callable(value) and getattr(value, "__name__", "").startswith("make_")
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", default="assets/audio", help="output directory")
    args = parser.parse_args()
    expected = all_audio_names()
    if set(GENERATORS) != expected:
        missing = sorted(expected - set(GENERATORS))
        extra = sorted(set(GENERATORS) - expected)
        raise SystemExit(f"gen_audio: catalog mismatch; missing={missing}, extra={extra}")
    os.makedirs(args.out, exist_ok=True)
    for name in sorted(expected):
        samples = GENERATORS[name]()
        path = os.path.join(args.out, name + ".wav")
        write_wav(path, samples)
        print(f"wrote {path} ({len(samples) / RATE:.2f}s)")


if __name__ == "__main__":
    main()
