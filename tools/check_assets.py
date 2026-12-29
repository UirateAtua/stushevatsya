#!/usr/bin/env python3
"""Check that every path and view referenced by cooked maps exists exactly.

Asset paths are case-sensitive on the target filesystems, so this walks each
path component with an exact string compare instead of trusting the host
filesystem's case rules. Standard library only.
"""
import argparse
import json
import os
import shutil
import struct
import sys
import tempfile
import wave
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from sound_catalog import required_audio_paths  # noqa: E402

# Runtime audio assets are derived from src/game/sound_catalog.def.
REQUIRED_AUDIO = required_audio_paths()


def validate_relpath(path):
    """Return an error string for a bad asset path, or None if it is valid."""
    if not isinstance(path, str) or not path:
        return "empty path"
    if "\\" in path:
        return f"backslash in path {path!r}"
    if path.startswith("/"):
        return f"absolute path {path!r}"
    if ":" in path:
        return f"drive or colon in path {path!r}"
    for part in path.split("/"):
        if part in ("", ".", ".."):
            return f"empty or relative component in path {path!r}"
    return None


def exact_case_file(root, relpath):
    """Return True if `root/relpath` exists as a file with exact case."""
    root_real = os.path.realpath(root)
    current = root_real
    parts = relpath.split("/")
    for index, part in enumerate(parts):
        try:
            entries = list(os.scandir(current))
        except OSError:
            return False
        match = None
        for entry in entries:
            if entry.name == part:
                match = entry
                break
        if match is None:
            return False
        last = index == len(parts) - 1
        candidate = match.path
        resolved = os.path.realpath(candidate)
        try:
            if os.path.commonpath((root_real, resolved)) != root_real:
                return False
        except ValueError:
            return False
        if last:
            return match.is_file()
        if not match.is_dir():
            return False
        current = candidate
    return False


def png_is_64x64(path):
    try:
        with open(path, "rb") as handle:
            head = handle.read(24)
    except OSError:
        return False
    if len(head) < 24 or head[:8] != b"\x89PNG\r\n\x1a\n" or head[12:16] != b"IHDR":
        return False
    width, height = struct.unpack(">II", head[16:24])
    return width == 64 and height == 64


def wav_is_16bit_mono(path):
    try:
        with wave.open(path, "rb") as handle:
            return (handle.getnchannels() == 1 and handle.getsampwidth() == 2
                    and handle.getframerate() > 0 and handle.getnframes() > 0)
    except (OSError, EOFError, wave.Error):
        return False


def check_part(assets_root, where, part, errors):
    if not isinstance(part, dict):
        errors.append(f"{where}: part is not an object")
        return
    for field, suffix in (("texture", ".png"), ("mesh", ".cmesh")):
        value = part.get(field)
        problem = validate_relpath(value)
        if problem is not None:
            errors.append(f"{where}.{field}: {problem}")
            continue
        if not value.endswith(suffix):
            errors.append(f"{where}.{field}: {value!r} does not end in {suffix}")
            continue
        if not exact_case_file(assets_root, value):
            errors.append(f"{where}.{field}: missing or wrong case: {value}")
            continue
        if field == "texture" and not png_is_64x64(os.path.join(assets_root, value)):
            errors.append(f"{where}.texture: {value} is not a 64x64 PNG")


def check_map(assets_root, map_path, required_views):
    """Return a list of problems for one cooked runtime map."""
    errors = []
    label = os.path.basename(os.path.dirname(map_path)) + "/" + os.path.basename(map_path)
    try:
        with open(map_path, "r", encoding="utf-8") as handle:
            data = json.load(handle)
    except (OSError, ValueError) as error:
        return [f"{label}: cannot read map: {error}"]
    if not isinstance(data, dict):
        return [f"{label}: map root is not an object"]

    parts = 0
    for group in ("chunks", "doors", "pickups", "draft_walls"):
        # Pickups and draft walls are optional for maps that do not use them.
        entries = data.get(group, [] if group in ("pickups", "draft_walls") else None)
        if not isinstance(entries, list):
            errors.append(f"{label}: missing or invalid {group} list")
            continue
        for index, entry in enumerate(entries):
            if not isinstance(entry, dict):
                errors.append(f"{label}: {group}[{index}] is not an object")
                continue
            entry_parts = entry.get("parts")
            if not isinstance(entry_parts, list):
                errors.append(f"{label}: {group}[{index}].parts is not an array")
                continue
            if not entry_parts and not (group == "draft_walls" and entry.get("kind") == "record"):
                errors.append(f"{label}: {group}[{index}] has no parts")
                continue
            if group == "draft_walls" and entry.get("kind") == "record" and entry_parts:
                errors.append(f"{label}: draft_walls[{index}] record stroke must not have mesh parts")
            for part_index, part in enumerate(entry_parts):
                check_part(assets_root, f"{label}: {group}[{index}].parts[{part_index}]", part, errors)
                parts += 1

    views = data.get("views")
    names = []
    if not isinstance(views, list) or not views:
        errors.append(f"{label}: missing views list")
    else:
        for index, view in enumerate(views):
            name = view.get("name") if isinstance(view, dict) else None
            if not isinstance(name, str) or not name:
                errors.append(f"{label}: views[{index}] has no name")
            elif name in names:
                errors.append(f"{label}: duplicate view name {name!r}")
            else:
                names.append(name)
    for required in required_views:
        if required not in names:
            errors.append(f"{label}: required view {required!r} is missing")

    if errors:
        return errors
    print(f"{label}: {parts} parts, views {', '.join(names)}: OK")
    return []


def find_maps(assets_root):
    maps = []
    maps_root = os.path.join(assets_root, "maps")
    if os.path.isdir(maps_root):
        for entry in sorted(os.scandir(maps_root), key=lambda item: item.name):
            if entry.is_dir():
                candidate = os.path.join(entry.path, "map.json")
                if os.path.isfile(candidate):
                    maps.append(candidate)
    return maps


def run_check(assets_root, map_paths, required_views):
    errors = []
    if not os.path.isdir(assets_root):
        return [f"assets root not found: {assets_root}"]
    for relpath in REQUIRED_AUDIO:
        if not exact_case_file(assets_root, relpath):
            errors.append(f"missing or wrong case audio asset: {relpath}")
        elif not wav_is_16bit_mono(os.path.join(assets_root, relpath)):
            errors.append(f"audio asset is not 16-bit mono PCM WAV: {relpath}")
    if not map_paths:
        map_paths = find_maps(assets_root)
    if not map_paths:
        return [f"no cooked maps found under {assets_root}/maps"]
    for map_path in map_paths:
        errors.extend(check_map(assets_root, map_path, required_views))
    return errors


def write_test_png(path):
    """Write a tiny 64x64 PNG with the correct header for path checks."""
    width = height = 64
    row = b"\x00" + b"\x20\x30\x40" * width

    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)

    data = b"\x89PNG\r\n\x1a\n"
    data += chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
    data += chunk(b"IDAT", zlib.compress(row * height))
    data += chunk(b"IEND", b"")
    with open(path, "wb") as handle:
        handle.write(data)


def write_test_wav(path, frames=220):
    with wave.open(path, "wb") as handle:
        handle.setnchannels(1)
        handle.setsampwidth(2)
        handle.setframerate(22050)
        handle.writeframes(b"\x00\x00" * frames)


def self_test():
    failures = 0

    def expect(condition, message):
        nonlocal failures
        if not condition:
            failures += 1
            print(f"self-test FAIL: {message}")

    root = tempfile.mkdtemp(prefix="sb_check_assets_")
    try:
        os.makedirs(os.path.join(root, "textures"))
        os.makedirs(os.path.join(root, "audio"))
        os.makedirs(os.path.join(root, "maps", "test"))
        write_test_png(os.path.join(root, "textures", "tile.png"))
        for relpath in REQUIRED_AUDIO:
            write_test_wav(os.path.join(root, relpath))
        with open(os.path.join(root, "maps", "test", "mesh.cmesh"), "wb") as handle:
            handle.write(b"CMES")
        map_path = os.path.join(root, "maps", "test", "map.json")

        def write_map(parts, views, pickup_parts=None):
            document = {
                "chunks": [{"id": "c", "parts": parts}],
                "doors": [],
                "pickups": ([{"id": "key", "parts": pickup_parts}] if pickup_parts is not None else []),
                "views": views,
            }
            with open(map_path, "w", encoding="utf-8") as handle:
                json.dump(document, handle)

        good_parts = [{"texture": "textures/tile.png", "mesh": "maps/test/mesh.cmesh"}]
        write_map(good_parts, [{"name": "a"}], good_parts)
        alone = run_check(root, [map_path], [])
        expect(alone == [], f"good map with pickup rejected: {alone}")

        write_map(good_parts, [{"name": "a"}])
        missing_view = run_check(root, [map_path], ["not_there"])
        expect(len(missing_view) == 1, "missing required view was not reported")

        write_map(good_parts, [{"name": "a"}])
        missing_audio_path = os.path.join(root, "audio", "footstep.wav")
        backup_audio = missing_audio_path + ".bak"
        os.replace(missing_audio_path, backup_audio)
        expect(run_check(root, [map_path], []) != [], "missing audio asset was accepted")
        write_test_wav(backup_audio)
        wrong_audio = os.path.join(root, "audio", "wrong.wav")
        os.replace(backup_audio, wrong_audio)
        expect(run_check(root, [map_path], []) != [], "wrong-case audio asset was accepted")
        with open(os.path.join(root, "audio", "footstep.wav"), "wb") as handle:
            handle.write(b"not a wav")
        expect(run_check(root, [map_path], []) != [], "corrupt audio asset was accepted")
        os.remove(wrong_audio)
        write_test_wav(missing_audio_path)

        wrong_case = [{"texture": "textures/Tile.png", "mesh": "maps/test/mesh.cmesh"}]
        write_map(wrong_case, [{"name": "a"}])
        expect(run_check(root, [map_path], []) != [], "wrong-case texture path was accepted")

        missing_mesh = [{"texture": "textures/tile.png", "mesh": "maps/test/nope.cmesh"}]
        write_map(good_parts, [{"name": "a"}], missing_mesh)
        expect(run_check(root, [map_path], []) != [], "missing pickup mesh was accepted")

        escaping = [{"texture": "../textures/tile.png", "mesh": "maps/test/mesh.cmesh"}]
        write_map(escaping, [{"name": "a"}])
        expect(run_check(root, [map_path], []) != [], "escaping path was accepted")

        outside = os.path.join(os.path.dirname(root), "outside_texture.png")
        write_test_png(outside)
        link_dir = os.path.join(root, "outside_link")
        try:
            os.symlink(os.path.dirname(outside), link_dir)
        except (OSError, NotImplementedError):
            pass
        else:
            linked_parts = [{"texture": "outside_link/outside_texture.png",
                             "mesh": "maps/test/mesh.cmesh"}]
            write_map(linked_parts, [{"name": "a"}])
            expect(run_check(root, [map_path], []) != [], "symlink escape was accepted")

        write_map(good_parts, [{"name": "a"}, {"name": "a"}])
        expect(run_check(root, [map_path], []) != [], "duplicate view was accepted")
    finally:
        shutil.rmtree(root, ignore_errors=True)

    print("check_assets self-test:", "OK" if failures == 0 else f"{failures} failed")
    return failures == 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--assets", default="assets", help="cooked assets root (default: assets)")
    parser.add_argument("--map", action="append", default=[], help="runtime map.json (default: all under assets/maps)")
    parser.add_argument("--require-view", action="append", default=[], help="view name every map must define")
    parser.add_argument("--self-test", action="store_true", help="check that the checker can fail")
    args = parser.parse_args()

    if args.self_test:
        return 0 if self_test() else 1
    errors = run_check(args.assets, args.map, args.require_view)
    for error in errors:
        print(f"check_assets: {error}")
    if errors:
        return 1
    print("check_assets: OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
