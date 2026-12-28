#!/usr/bin/env python3
"""Run the generic campaign smoke test and prove it rejects missing wall collision."""
import argparse
import json
import os
import subprocess
import sys
import tempfile


def run_smoke(binary, map_path, ticks, seed):
    command = [
        binary, "--headless", "--smoke-test", str(ticks),
        "--map", map_path, "--seed", str(seed), "--noaudio", "--stats",
    ]
    return subprocess.run(command, capture_output=True, text=True)


def parse_stats(stdout):
    lines = [line for line in stdout.splitlines() if line.strip()]
    if not lines:
        return None
    try:
        return json.loads(lines[-1])
    except json.JSONDecodeError:
        return None


def describe_result(name, result):
    detail = result.stderr.strip() or result.stdout.strip() or "(no output)"
    print(f"{name}: exit {result.returncode}: {detail}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", required=True, help="path to signal_below")
    parser.add_argument("--map", required=True, help="path to a cooked source map")
    parser.add_argument("--ticks", type=int, default=900)
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--skip-if-missing", action="store_true")
    args = parser.parse_args()

    if not os.path.isfile(args.binary):
        print(f"check_smoke: binary not found: {args.binary}")
        return 1
    if not os.path.isfile(args.map):
        if args.skip_if_missing:
            print(f"check_smoke: SKIP (missing {args.map}; cook assets first)")
            return 77
        print(f"check_smoke: map not found: {args.map}")
        return 1

    with open(args.map, "r", encoding="utf-8") as handle:
        original = json.load(handle)
    colliders = original.get("colliders")
    if not isinstance(colliders, list):
        print("check_smoke: map has no collider list")
        return 1
    wall_colliders = [item for item in colliders
                      if isinstance(item, dict) and item.get("kind") == "wall"]
    if not wall_colliders:
        print("check_smoke: map has no wall collider to remove")
        return 1

    valid = run_smoke(args.binary, args.map, args.ticks, args.seed)
    describe_result("valid campaign smoke", valid)
    if valid.returncode != 0:
        print("check_smoke: valid map smoke test failed")
        return 1
    if parse_stats(valid.stdout) is None:
        print("check_smoke: valid smoke did not print a JSON stats line")
        return 1

    fixture = dict(original)
    fixture["colliders"] = [item for item in colliders
                            if not (isinstance(item, dict) and item.get("kind") == "wall")]
    with tempfile.TemporaryDirectory(prefix="sb_smoke_fixture_") as temp_dir:
        fixture_path = os.path.join(temp_dir, "missing_walls.json")
        with open(fixture_path, "w", encoding="utf-8") as handle:
            json.dump(fixture, handle)
        must_fail = run_smoke(args.binary, fixture_path, args.ticks, args.seed)
    describe_result("must-fail fixture", must_fail)
    if must_fail.returncode == 0:
        print("check_smoke: fixture with no wall colliders unexpectedly passed")
        return 1
    fixture_stats = parse_stats(must_fail.stdout)
    if fixture_stats is None or fixture_stats.get("errors", 0) <= 0:
        print("check_smoke: malformed fixture did not report a smoke error")
        return 1
    if fixture_stats.get("collider_count") != len(colliders) - len(wall_colliders):
        print("check_smoke: malformed fixture failed before loading the mutated map")
        return 1

    print("check_smoke: OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
