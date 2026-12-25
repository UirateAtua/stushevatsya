#!/usr/bin/env python3
"""Run the headless smoke test and prove it fails with a missing wall collider.

The valid run uses the real cooked relay map. The must-fail fixture is a copy of
that map with `wall_0` removed from its collider list, written to a temporary
directory. Standard library only.
"""
import argparse
import json
import os
import subprocess
import sys
import tempfile


def run_smoke(binary, map_path, ticks, seed):
    command = [
        binary,
        "--headless",
        "--smoke-test",
        str(ticks),
        "--map",
        map_path,
        "--seed",
        str(seed),
        "--noaudio",
        "--stats",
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
    stderr = result.stderr.strip()
    stdout = result.stdout.strip()
    detail = stderr or stdout or "(no output)"
    print(f"{name}: exit {result.returncode}: {detail}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", required=True, help="path to signal_below")
    parser.add_argument("--map", required=True, help="path to the cooked relay map.json")
    parser.add_argument("--ticks", type=int, default=600, help="smoke test ticks (default 600)")
    parser.add_argument("--seed", type=int, default=1, help="gameplay seed (default 1)")
    parser.add_argument("--skip-if-missing", action="store_true",
                        help="exit 77 when the map (cooked assets) does not exist")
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

    valid = run_smoke(args.binary, args.map, args.ticks, args.seed)
    describe_result("valid smoke", valid)
    if valid.returncode != 0:
        print("check_smoke: valid map smoke test failed")
        return 1
    stats = parse_stats(valid.stdout)
    if stats is None:
        print("check_smoke: valid smoke test did not print a JSON stats line")
        return 1

    with open(args.map, "r", encoding="utf-8") as handle:
        fixture = json.load(handle)
    colliders = fixture.get("colliders")
    if not isinstance(colliders, list):
        print("check_smoke: map has no collider list")
        return 1
    original_count = len(colliders)
    remaining = [c for c in colliders if not (isinstance(c, dict) and c.get("id") == "wall_0")]
    if len(remaining) == original_count:
        print("check_smoke: fixture map has no wall_0 collider to remove")
        return 1
    fixture["colliders"] = remaining

    with tempfile.TemporaryDirectory(prefix="sb_smoke_fixture_") as temp_dir:
        fixture_path = os.path.join(temp_dir, "missing_wall_collider.json")
        with open(fixture_path, "w", encoding="utf-8") as handle:
            json.dump(fixture, handle)
        must_fail = run_smoke(args.binary, fixture_path, args.ticks, args.seed)
    describe_result("must-fail fixture", must_fail)
    if must_fail.returncode == 0:
        print("check_smoke: fixture with missing wall collider unexpectedly passed")
        return 1
    fixture_stats = parse_stats(must_fail.stdout)
    if fixture_stats is None:
        print("check_smoke: must-fail fixture did not print a JSON stats line")
        return 1
    if fixture_stats.get("errors", 0) <= 0:
        print("check_smoke: must-fail fixture reported no errors in stats")
        return 1
    if fixture_stats.get("collider_count") != original_count - 1:
        print("check_smoke: must-fail fixture failed before loading the mutated map "
              f"(collider_count={fixture_stats.get('collider_count')})")
        return 1

    print("check_smoke: OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
