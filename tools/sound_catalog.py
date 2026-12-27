#!/usr/bin/env python3
"""Read the canonical audio catalog shared with the C++ runtime."""
import re
from pathlib import Path

CATALOG = Path(__file__).resolve().parents[1] / "src" / "game" / "sound_catalog.def"
_CUE = re.compile(
    r"SB_SOUND_CUE\(\s*([A-Za-z0-9_]+)\s*,\s*([A-Za-z0-9_]+)\s*,\s*([A-Za-z0-9_]+)\s*,\s*"
    r"([0-9]+(?:\.[0-9]+)?f?)\s*,\s*(true|false)\s*\)"
)
_LOOP = re.compile(r"SB_AUDIO_LOOP\(\s*([A-Za-z0-9_]+)\s*\)")


def read_catalog():
    cues = []
    loops = []
    for number, line in enumerate(CATALOG.read_text(encoding="utf-8").splitlines(), 1):
        line = line.strip()
        if not line or line.startswith("//"):
            continue
        cue = _CUE.fullmatch(line)
        if cue:
            symbol, identifier, basename, gain, scare = cue.groups()
            cues.append({"symbol": symbol, "identifier": identifier, "basename": basename,
                         "gain": float(gain.removesuffix("f")), "scare": scare == "true"})
            continue
        loop = _LOOP.fullmatch(line)
        if loop:
            loops.append(loop.group(1))
            continue
        raise ValueError(f"{CATALOG}:{number}: malformed audio catalog entry")
    names = [entry["identifier"] for entry in cues] + loops
    if not cues or len(names) != len(set(names)):
        raise ValueError(f"{CATALOG}: empty or duplicate audio catalog identifiers")
    return cues, loops


def all_audio_names():
    cues, loops = read_catalog()
    return {entry["basename"] for entry in cues} | set(loops)


def scare_sound_names():
    cues, _ = read_catalog()
    return {entry["identifier"] for entry in cues if entry["scare"]}


def required_audio_paths():
    return tuple(f"audio/{name}.wav" for name in sorted(all_audio_names()))


def default_scare_sound():
    cues, _ = read_catalog()
    for entry in cues:
        if entry["scare"]:
            return entry["identifier"]
    raise ValueError(f"{CATALOG}: no scare cue is declared")
