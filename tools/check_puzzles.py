#!/usr/bin/env python3
"""Source-level reachability checker for paper-plan room and wall puzzles."""
import argparse
import json
from collections import deque
from pathlib import Path


def overlaps(a0, a1, b0, b1):
    return min(a1, b1) - max(a0, b0) > 1e-6


def links_for(rooms, walls, pencil_mask, grid):
    links = []
    pencil_indices = [i for i, wall in enumerate(walls) if wall.get("kind", "pencil") == "pencil"
                      and not wall.get("set", False)]
    for left, first in enumerate(rooms):
        ax0, az0, ax1, az1 = first["rect"]
        for right in range(left + 1, len(rooms)):
            bx0, bz0, bx1, bz1 = rooms[right]["rect"]
            seam = None
            if abs(ax1 - bx0) <= grid + 1e-6 and overlaps(az0, az1, bz0, bz1):
                seam = ("x", 0.5 * (ax1 + bx0), max(az0, bz0), min(az1, bz1))
            elif abs(bx1 - ax0) <= grid + 1e-6 and overlaps(az0, az1, bz0, bz1):
                seam = ("x", 0.5 * (bx1 + ax0), max(az0, bz0), min(az1, bz1))
            elif abs(az1 - bz0) <= grid + 1e-6 and overlaps(ax0, ax1, bx0, bx1):
                seam = ("z", 0.5 * (az1 + bz0), max(ax0, bx0), min(ax1, bx1))
            elif abs(bz1 - az0) <= grid + 1e-6 and overlaps(ax0, ax1, bx0, bx1):
                seam = ("z", 0.5 * (bz1 + az0), max(ax0, bx0), min(ax1, bx1))
            if seam is None:
                continue
            axis, coordinate, low, high = seam
            blocked = False
            for wi in pencil_indices:
                if not (pencil_mask & (1 << pencil_indices.index(wi))):
                    continue
                x0, z0, x1, z1 = walls[wi]["rect"]
                if axis == "x":
                    crosses = x0 <= coordinate + grid * 0.5 and x1 >= coordinate - grid * 0.5 and overlaps(z0, z1, low, high)
                else:
                    crosses = z0 <= coordinate + grid * 0.5 and z1 >= coordinate - grid * 0.5 and overlaps(x0, x1, low, high)
                if crosses:
                    blocked = True
                    break
            if not blocked:
                for wall in walls:
                    if wall.get("kind") != "ink" or not wall.get("drawn", False):
                        continue
                    x0, z0, x1, z1 = wall["rect"]
                    if axis == "x":
                        crosses = x0 <= coordinate + grid * 0.5 and x1 >= coordinate - grid * 0.5 and overlaps(z0, z1, low, high)
                    else:
                        crosses = z0 <= coordinate + grid * 0.5 and z1 >= coordinate - grid * 0.5 and overlaps(x0, x1, low, high)
                    if crosses:
                        blocked = True
                        break
            if not blocked:
                links.append((left, right))
    return links, pencil_indices


def solve_level(level):
    start_id = level.get("puzzle_start_room")
    goals = level.get("puzzle_goal_rooms")
    if start_id is None and goals is None:
        return None
    if not isinstance(start_id, str) or not isinstance(goals, list) or not goals:
        raise ValueError("puzzle_start_room and a non-empty puzzle_goal_rooms must be authored together")
    rooms = level.get("rooms", [])
    walls = level.get("draft_walls", [])
    if not rooms:
        raise ValueError("a puzzle needs authored rooms")
    ids = [room.get("id") for room in rooms]
    if len(ids) != len(set(ids)) or start_id not in ids or any(goal not in ids for goal in goals):
        raise ValueError("puzzle room ids are missing or duplicated")
    if not isinstance(walls, list):
        raise ValueError("draft_walls must be an array")
    pencil = [wall for wall in walls if wall.get("kind", "pencil") == "pencil" and not wall.get("set", False)]
    if len(pencil) > 20:
        raise ValueError("puzzle search is limited to 20 editable pencil lines")
    stock = level.get("line_stock", 0)
    if not isinstance(stock, int) or isinstance(stock, bool) or stock < 0:
        raise ValueError("line_stock must be a non-negative integer")
    mask = 0
    initially_drawn = 0
    for i, wall in enumerate(pencil):
        if wall.get("drawn", False):
            mask |= 1 << i
            initially_drawn += 1
    if stock < initially_drawn:
        raise ValueError("line_stock is below the initially drawn pencil-line count")
    available = stock - initially_drawn
    grid = level.get("grid", 0.5)
    if not isinstance(grid, (int, float)) or isinstance(grid, bool) or grid <= 0:
        raise ValueError("grid must be a positive number")
    spawn = level.get("spawn", {}).get("pos", [])
    if not isinstance(spawn, list) or len(spawn) != 3:
        raise ValueError("puzzle spawn must be [x, y, z]")
    start = ids.index(start_id)
    sx, sz = spawn[0], spawn[2]
    rx0, rz0, rx1, rz1 = rooms[start]["rect"]
    if not (rx0 <= sx <= rx1 and rz0 <= sz <= rz1):
        raise ValueError("puzzle spawn is outside puzzle_start_room")
    accessible = []
    for room in rooms:
        x0, z0, x1, z1 = room["rect"]
        margin = 2 * grid
        allowed = []
        for i, wall in enumerate(pencil):
            wx0, wz0, wx1, wz1 = wall["rect"]
            if overlaps(wx0, wx1, x0 - margin, x1 + margin) and overlaps(wz0, wz1, z0 - margin, z1 + margin):
                allowed.append(i)
        accessible.append(allowed)
    queue = deque([(start, mask, available)])
    seen = set(queue)
    goal_ids = {ids.index(goal) for goal in goals}
    explored = 0
    while queue:
        room, drawn_mask, hand = queue.popleft()
        explored += 1
        if room in goal_ids:
            return explored
        links, _ = links_for(rooms, walls, drawn_mask, grid)
        for a, b in links:
            next_room = b if a == room else a if b == room else -1
            if next_room >= 0:
                state = (next_room, drawn_mask, hand)
                if state not in seen:
                    seen.add(state)
                    queue.append(state)
        for i in accessible[room]:
            bit = 1 << i
            if drawn_mask & bit:
                state = (room, drawn_mask & ~bit, hand + 1)
            else:
                if hand <= 0:
                    continue
                state = (room, drawn_mask | bit, hand - 1)
            if state not in seen:
                seen.add(state)
                queue.append(state)
        if explored > 500000:
            raise ValueError("puzzle search exceeded 500000 states")
    raise ValueError("no valid sequence of room movement and pencil edits reaches a goal room")


def self_test():
    sample = {
        "grid": 0.5, "spawn": {"pos": [1.0, 0.0, 2.0]},
        "puzzle_start_room": "start", "puzzle_goal_rooms": ["goal"], "line_stock": 1,
        "rooms": [{"id": "start", "rect": [0.5, 0.5, 2.5, 3.5]},
                  {"id": "goal", "rect": [3.0, 0.5, 5.0, 3.5]}],
        "draft_walls": [{"id": "gate", "kind": "pencil", "rect": [2.5, 1.0, 3.0, 3.0], "drawn": True}],
    }
    assert solve_level(sample) > 0
    bad = dict(sample)
    bad["line_stock"] = 0
    try:
        solve_level(bad)
    except ValueError:
        pass
    else:
        raise AssertionError("an invalid line stock was accepted")
    return 2


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--project-root", default=".", help="repository root with levels_src/")
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()
    if args.self_test:
        print(f"puzzle checker self-test: {self_test()} checks passed")
    source_dir = Path(args.project_root) / "levels_src"
    if not source_dir.is_dir():
        if args.self_test:
            return
        raise SystemExit(f"puzzle checker: missing {source_dir}")
    checked = 0
    for path in sorted(source_dir.glob("*.json")):
        try:
            level = json.loads(path.read_text(encoding="utf-8"))
            count = solve_level(level)
        except (OSError, json.JSONDecodeError, ValueError, TypeError) as exc:
            raise SystemExit(f"puzzle checker: {path}: {exc}")
        if count is not None:
            checked += 1
            print(f"puzzle checker: {path.stem}: {count} reachable states; goal reached")
    if checked == 0:
        print("puzzle checker: no authored puzzle gates found")


if __name__ == "__main__":
    main()
