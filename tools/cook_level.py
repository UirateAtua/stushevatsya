#!/usr/bin/env python3
"""Cook one levels_src/<name>.json into runtime map JSON and .cmesh meshes.

Python standard library only. Output is deterministic: no timestamps, stable
ordering, and explicit little-endian .cmesh writing. Geometry and collision come
from the same source, and the baker checks the cooked result for common errors.
"""
import argparse
import contextlib
import atexit
import itertools
import io
import json
import math
import os
import re
import shutil
import struct
import sys
import tempfile
import uuid

from sound_catalog import default_scare_sound, scare_sound_names
TRIGGER_SOUND_CUES = {"phone_ring", "radio_click", "line_busy", "knock"}

GRID = 0.5
EPS = 1e-7
MAX_LEVEL_NUMBER = 1_000_000.0
MAX_ROOM_CELLS = 50_000
FOOTSTEP_SURFACE_DEFAULTS = {
    "stained_concrete": "concrete",
    "grime": "tile",
    "dirty_tile": "tile",
    "painted_metal": "metal",
    "dark_wood": "wood",
}
FOOTSTEP_NOISE = {
    "concrete": {"walk_radius": 6.0, "sprint_radius": 11.0, "crouch_radius": 2.0},
    "tile": {"walk_radius": 7.0, "sprint_radius": 12.0, "crouch_radius": 2.5},
    "metal": {"walk_radius": 9.0, "sprint_radius": 15.0, "crouch_radius": 3.5},
    "wood": {"walk_radius": 4.5, "sprint_radius": 8.0, "crouch_radius": 1.5},
}
AMBIENT_LOOPS = {"pipe_hum", "water_drip", "air_vent", "line_hiss", "concrete_pump"}


PICKUP_SHAPES = {
    "key": {
        "boxes": [
            (-0.20, 0.0, -0.09, -0.06, 0.04, -0.05),
            (-0.20, 0.0, 0.05, -0.06, 0.04, 0.09),
            (-0.20, 0.0, -0.05, -0.16, 0.04, 0.05),
            (-0.10, 0.0, -0.05, -0.06, 0.04, 0.05),
            (-0.06, 0.0, -0.022, 0.22, 0.04, 0.022),
            (0.10, 0.0, 0.022, 0.145, 0.04, 0.075),
            (0.18, 0.0, 0.022, 0.22, 0.04, 0.065),
        ],
        "bounds_min": [-0.22, -0.01, -0.09],
        "bounds_max": [0.23, 0.16, 0.09],
    },
    "battery": {
        "boxes": [
            (-0.035, 0.0, -0.035, 0.035, 0.11, 0.035),
            (-0.012, 0.11, -0.012, 0.012, 0.125, 0.012),
        ],
        "bounds_min": [-0.12, -0.02, -0.12],
        "bounds_max": [0.12, 0.2, 0.12],
    },
    "bottle": {
        "boxes": [
            (-0.045, 0.0, -0.045, 0.045, 0.17, 0.045),
            (-0.018, 0.17, -0.018, 0.018, 0.25, 0.018),
        ],
        "bounds_min": [-0.12, -0.02, -0.12],
        "bounds_max": [0.12, 0.3, 0.12],
    },
    "lever": {
        "boxes": [(-0.08, 0.0, -0.05, 0.08, 0.06, 0.05), (-0.015, 0.06, -0.015, 0.015, 0.2, 0.015)],
        "bounds_min": [-0.13, -0.03, -0.1],
        "bounds_max": [0.13, 0.25, 0.1],
    },
    "small_box": {
        "boxes": [
            (-0.09, 0.0, -0.075, 0.09, 0.11, 0.075),
            (-0.07, 0.11, -0.06, 0.07, 0.125, 0.06),
        ],
        "bounds_min": [-0.10, -0.01, -0.085],
        "bounds_max": [0.10, 0.14, 0.085],
    },
    "note": {
        "boxes": [
            (-0.11, 0.0, -0.15, 0.11, 0.012, 0.15),
        ],
        "bounds_min": [-0.14, -0.02, -0.18],
        "bounds_max": [0.14, 0.08, 0.18],
    },
    "keycard": {
        "boxes": [
            (-0.12, 0.0, -0.08, 0.12, 0.018, 0.08),
            (-0.075, 0.018, -0.045, 0.075, 0.022, -0.038),
        ],
        "bounds_min": [-0.13, -0.01, -0.09],
        "bounds_max": [0.13, 0.04, 0.09],
    },
    "flashlight": {
        "boxes": [
            (-0.20, 0.0, -0.035, 0.12, 0.06, 0.035),
            (0.12, 0.0, -0.055, 0.22, 0.075, 0.055),
            (-0.24, 0.0, -0.045, -0.20, 0.055, 0.045),
            (-0.035, 0.06, -0.015, 0.035, 0.08, 0.015),
        ],
        "bounds_min": [-0.26, -0.02, -0.08],
        "bounds_max": [0.24, 0.10, 0.08],
    },
}


def pickup_shape_spec(shape, context):
    if not isinstance(shape, str) or shape not in PICKUP_SHAPES:
        fail(f"{context} must be one of: {', '.join(sorted(PICKUP_SHAPES))}")
    return PICKUP_SHAPES[shape]


def fail(message):
    print(f"cook_level: {message}", file=sys.stderr)
    sys.exit(1)


def v_add(a, b):
    return (a[0] + b[0], a[1] + b[1], a[2] + b[2])


def v_sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def v_mul(a, s):
    return (a[0] * s, a[1] * s, a[2] * s)


def v_dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def v_len(a):
    return math.sqrt(v_dot(a, a))


def v_norm(a):
    length = v_len(a)
    return (a[0] / length, a[1] / length, a[2] / length) if length > 1e-9 else (0.0, 0.0, 0.0)


def is_num(value):
    if not isinstance(value, (int, float)) or isinstance(value, bool):
        return False
    try:
        return math.isfinite(value) and abs(value) <= MAX_LEVEL_NUMBER
    except OverflowError:
        return False


def need_vec3(value, what):
    if not isinstance(value, list) or len(value) != 3 or not all(is_num(v) for v in value):
        fail(f"{what} must be an array of 3 finite numbers")
    return (float(value[0]), float(value[1]), float(value[2]))


def need_vec2(value, what):
    if not isinstance(value, list) or len(value) != 2 or not all(is_num(v) for v in value):
        fail(f"{what} must be an array of 2 finite numbers")
    return (float(value[0]), float(value[1]))


def need_str(value, what):
    if not isinstance(value, str) or not value:
        fail(f"{what} must be a non-empty string")
    return value


def safe_identifier(value):
    return isinstance(value, str) and re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_-]{0,63}", value) is not None


def need_identifier(value, what):
    if not safe_identifier(value):
        fail(f"{what} must be a 1..64 character filename-safe identifier (letters, digits, '_' or '-')")
    return value


def need_bool(value, what):
    if not isinstance(value, bool):
        fail(f"{what} must be true or false")
    return value


def on_grid(value, what):
    if abs(value / GRID - round(value / GRID)) > 1e-6:
        fail(f"{what} ({value}) must lie on the {GRID} m grid")
    return int(round(value / GRID))


def round_out(value):
    rounded = round(float(value), 6)
    return 0.0 if rounded == 0 else rounded


def draft_wall_grid_spec(rect, context):
    """Return grid-cell bounds for a one-cell-thick, axis-aligned plan wall."""
    if not isinstance(rect, list) or len(rect) != 4 or not all(is_num(v) for v in rect):
        fail(f"{context} must be [x0, z0, x1, z1]")
    ix0 = on_grid(float(rect[0]), f"{context}[0]")
    iz0 = on_grid(float(rect[1]), f"{context}[1]")
    ix1 = on_grid(float(rect[2]), f"{context}[2]")
    iz1 = on_grid(float(rect[3]), f"{context}[3]")
    width, depth = ix1 - ix0, iz1 - iz0
    if width <= 0 or depth <= 0 or (width == 1) == (depth == 1):
        fail(f"{context} must be positive and exactly one 0.5 m cell thick")
    if width > 48 or depth > 48:
        fail(f"{context} may not exceed 24 m in either direction")
    return ix0, iz0, ix1, iz1


def exact_exists(root, relpath):
    """Return a project-contained path with exact case; reject symlink escapes."""
    root_real = os.path.realpath(root)
    if not os.path.isdir(root_real):
        return None
    current = root_real
    for part in relpath.split("/"):
        try:
            names = os.listdir(current)
        except OSError:
            return None
        if part not in names:
            return None
        current = os.path.join(current, part)
        resolved = os.path.realpath(current)
        try:
            if os.path.commonpath((root_real, resolved)) != root_real:
                return None
        except ValueError:
            return None
    return current if os.path.isfile(current) else None


class CmeshBuilder:
    def __init__(self):
        self.vertices = []
        self.indices = []

    def add_quad(self, corners, normal, uvs, colors):
        base = len(self.vertices)
        if base + 4 > 65535:
            fail("mesh exceeds 65535 vertices")
        for i in range(4):
            self.vertices.append((corners[i], normal, uvs[i], colors[i]))
        self.indices.extend((base, base + 1, base + 2, base, base + 2, base + 3))

    def add_triangle(self, corners, normal, uvs, colors):
        base = len(self.vertices)
        if base + 3 > 65535:
            fail("mesh exceeds 65535 vertices")
        for i in range(3):
            self.vertices.append((corners[i], normal, uvs[i], colors[i]))
        self.indices.extend((base, base + 1, base + 2))

    def bytes(self):
        if not self.vertices:
            fail("attempted to write an empty .cmesh")
        out = bytearray(b"CMES")
        out += struct.pack("<III", 1, len(self.vertices), len(self.indices))
        for pos, normal, uv, rgba in self.vertices:
            out += struct.pack(
                "<8f4B",
                pos[0], pos[1], pos[2],
                normal[0], normal[1], normal[2],
                uv[0], uv[1],
                rgba[0], rgba[1], rgba[2], rgba[3],
            )
        out += struct.pack("<" + "H" * len(self.indices), *self.indices)
        return bytes(out)


def face_uv(point, normal):
    if abs(normal[1]) > 0.5:
        return (point[0], point[2])
    if abs(normal[0]) > 0.5:
        return (point[2], point[1])
    return (point[0], point[1])


def split_range(a, b):
    """Split [a, b] at multiples of GRID, endpoints included."""
    if b <= a + EPS:
        fail("degenerate range")
    cuts = [a]
    first = math.floor(a / GRID + 1e-9) + 1
    value = first * GRID
    while value < b - 1e-9:
        cuts.append(value)
        value += GRID
    cuts.append(b)
    return [(cuts[i], cuts[i + 1]) for i in range(len(cuts) - 1)]


def add_quad_face(faces, material, corners, normal, lattice=True):
    center = (
        sum(c[0] for c in corners) / 4.0,
        sum(c[1] for c in corners) / 4.0,
        sum(c[2] for c in corners) / 4.0,
    )
    faces.append({"material": material, "corners": corners, "normal": normal, "center": center, "lattice": lattice})


def add_triangle_face(faces, material, corners, normal, uvs=None):
    center = (
        sum(c[0] for c in corners) / 3.0,
        sum(c[1] for c in corners) / 3.0,
        sum(c[2] for c in corners) / 3.0,
    )
    face = {"material": material, "corners": corners, "normal": normal, "center": center, "lattice": False}
    if uvs is not None:
        face["uvs"] = uvs
    faces.append(face)


def add_box_faces(faces, box, material, keep_face=None, lattice=True):
    x0, y0, z0, x1, y1, z1 = box
    xs = split_range(x0, x1)
    ys = split_range(y0, y1)
    zs = split_range(z0, z1)

    def emit(corners, normal, probe_point):
        if keep_face is not None and not keep_face(probe_point, normal):
            return
        add_quad_face(faces, material, corners, normal, lattice)

    # -X / +X
    for x, nx in ((x0, (-1.0, 0.0, 0.0)), (x1, (1.0, 0.0, 0.0))):
        for (ya, yb), (za, zb) in itertools.product(ys, zs):
            corners = [(x, ya, za), (x, yb, za), (x, yb, zb), (x, ya, zb)]
            emit(corners, nx, (x + nx[0] * 0.01, (ya + yb) / 2.0, (za + zb) / 2.0))
    # -Y / +Y
    for y, ny in ((y0, (0.0, -1.0, 0.0)), (y1, (0.0, 1.0, 0.0))):
        for (xa, xb), (za, zb) in itertools.product(xs, zs):
            corners = [(xa, y, za), (xb, y, za), (xb, y, zb), (xa, y, zb)]
            emit(corners, ny, ((xa + xb) / 2.0, y + ny[1] * 0.01, (za + zb) / 2.0))
    # -Z / +Z
    for z, nz in ((z0, (0.0, 0.0, -1.0)), (z1, (0.0, 0.0, 1.0))):
        for (xa, xb), (ya, yb) in itertools.product(xs, ys):
            corners = [(xa, ya, z), (xb, ya, z), (xb, yb, z), (xa, yb, z)]
            emit(corners, nz, ((xa + xb) / 2.0, (ya + yb) / 2.0, z + nz[2] * 0.01))



def aabb_overlaps(a, b):
    """Strict overlap test for two [min xyz, max xyz] AABBs."""
    return all(a[axis] < b[axis + 3] - EPS and a[axis + 3] > b[axis] + EPS
               for axis in range(3))


def door_pocket_face_matches(face, pocket):
    center = face["center"]
    normal = face["normal"]
    front_face = (
        all(abs(normal[axis] - pocket["front_normal"][axis]) <= 1e-6 for axis in range(3)) and
        abs(center[pocket["normal_axis"]] - pocket["front_plane"]) <= EPS and
        pocket["slide_min"] - EPS <= center[pocket["slide_axis"]] <= pocket["slide_max"] + EPS and
        pocket["y_min"] - EPS <= center[1] <= pocket["y_max"] + EPS
    )
    entry_jamb = (
        all(abs(normal[axis] - pocket["entry_normal"][axis]) <= 1e-6 for axis in range(3)) and
        abs(center[pocket["slide_axis"]] - pocket["entry_plane"]) <= EPS and
        pocket["depth_min"] - EPS <= center[pocket["normal_axis"]] <= pocket["depth_max"] + EPS and
        pocket["y_min"] - EPS <= center[1] <= pocket["y_max"] + EPS
    )
    return front_face or entry_jamb


def remove_door_pocket_faces(faces, pocket):
    """Remove only the approach wall and shared doorway jamb surfaces of a slide pocket."""
    return [face for face in faces if not door_pocket_face_matches(face, pocket)]


def add_door_pocket_faces(faces, pocket):
    """Finish the blind recess with its far wall, floor and ceiling, split on the cook lattice."""
    y0, y1 = pocket["y_min"], pocket["y_max"]
    material = pocket["material"]
    if pocket["slide_axis"] == 0:
        x = pocket["far_plane"]
        for (ya, yb), (za, zb) in itertools.product(
                split_range(y0, y1), split_range(pocket["depth_min"], pocket["depth_max"])):
            corners = [(x, ya, za), (x, yb, za), (x, yb, zb), (x, ya, zb)]
            add_quad_face(faces, material, corners, pocket["entry_normal"])
    else:
        z = pocket["far_plane"]
        for (ya, yb), (xa, xb) in itertools.product(
                split_range(y0, y1), split_range(pocket["depth_min"], pocket["depth_max"])):
            corners = [(xa, ya, z), (xb, ya, z), (xb, yb, z), (xa, yb, z)]
            add_quad_face(faces, material, corners, pocket["entry_normal"])

    for (xa, xb), (za, zb) in itertools.product(
            split_range(pocket["slide_min"], pocket["slide_max"]),
            split_range(pocket["depth_min"], pocket["depth_max"])):
        floor_corners = [(xa, y0, za), (xb, y0, za), (xb, y0, zb), (xa, y0, zb)]
        ceiling_corners = [(xa, y1, za), (xb, y1, za), (xb, y1, zb), (xa, y1, zb)]
        add_quad_face(faces, pocket["floor_material"], floor_corners, (0.0, 1.0, 0.0))
        add_quad_face(faces, material, ceiling_corners, (0.0, -1.0, 0.0))


def _ray_hits_box(origin, direction, box):
    """Exact segment/AABB test shared by the brute-force and grid paths."""
    ox, oy, oz = origin
    dx, dy, dz = direction
    bmin, bmax = box
    sx0, sx1 = sorted((ox, ox + dx))
    sy0, sy1 = sorted((oy, oy + dy))
    sz0, sz1 = sorted((oz, oz + dz))
    if (bmax[0] < sx0 or bmin[0] > sx1 or bmax[1] < sy0 or bmin[1] > sy1 or
            bmax[2] < sz0 or bmin[2] > sz1):
        return False
    tmin, tmax = 0.0, 1.0
    for axis, o, d in ((0, ox, dx), (1, oy, dy), (2, oz, dz)):
        lo, hi = bmin[axis], bmax[axis]
        if abs(d) < 1e-12:
            if o < lo or o > hi:
                return False
            continue
        inv = 1.0 / d
        t1 = (lo - o) * inv
        t2 = (hi - o) * inv
        if t1 > t2:
            t1, t2 = t2, t1
        tmin = max(tmin, t1)
        tmax = min(tmax, t2)
        if tmin > tmax:
            return False
    return tmin < 1.0 - 1e-4 and tmax > 1e-4


class ShadowBoxGrid:
    """Uniform XZ grid for conservative segment-shadow candidate lookup."""
    def __init__(self, boxes, cell_size=2.0):
        self.boxes = boxes
        self.cell_size = cell_size
        self.cells = {}
        self.box_tests = 0
        self.fallback_rays = 0
        self.fallback_examples = []
        for index, (bmin, bmax) in enumerate(boxes):
            x0 = math.floor((bmin[0] - EPS) / cell_size)
            x1 = math.floor((bmax[0] + EPS) / cell_size)
            z0 = math.floor((bmin[2] - EPS) / cell_size)
            z1 = math.floor((bmax[2] + EPS) / cell_size)
            for cx in range(x0, x1 + 1):
                for cz in range(z0, z1 + 1):
                    self.cells.setdefault((cx, cz), []).append(index)

    def ray_hits(self, origin, direction):
        ox, oz = origin[0], origin[2]
        dx, dz = direction[0], direction[2]
        size = self.cell_size
        cx = math.floor(ox / size)
        cz = math.floor(oz / size)
        end_x = ox + dx
        end_z = oz + dz
        end_cx = math.floor(end_x / size)
        end_cz = math.floor(end_z / size)
        # Do not dead-zone tiny but non-zero deltas: a ray beginning very
        # close to a grid boundary can cross into the adjacent cell with a
        # sub-1e-12 displacement, and must still step there.
        step_x = 1 if dx > 0.0 else (-1 if dx < 0.0 else 0)
        step_z = 1 if dz > 0.0 else (-1 if dz < 0.0 else 0)
        if step_x:
            boundary_x = (cx + (1 if step_x > 0 else 0)) * size
            t_max_x = (boundary_x - ox) / dx
            t_delta_x = size / abs(dx)
        else:
            t_max_x = math.inf
            t_delta_x = math.inf
        if step_z:
            boundary_z = (cz + (1 if step_z > 0 else 0)) * size
            t_max_z = (boundary_z - oz) / dz
            t_delta_z = size / abs(dz)
        else:
            t_max_z = math.inf
            t_delta_z = math.inf

        tested = set()
        # A monotonic grid traversal must visit at most the Manhattan cell
        # distance plus one. Keep a hard bound as a defensive guard against
        # floating-point corner cases; the fallback preserves exact behavior.
        max_steps = abs(end_cx - cx) + abs(end_cz - cz) + 2
        steps = 0
        # Amanatides-Woo traversal follows cells touched by the projected ray.
        # Box insertion includes boundary-touching cells, so corner grazes remain conservative.
        while True:
            steps += 1
            if steps > max_steps:
                self.fallback_rays += 1
                if len(self.fallback_examples) < 5:
                    self.fallback_examples.append((origin, direction, cx, cz, end_cx, end_cz,
                                                   step_x, step_z, t_max_x, t_max_z))
                return any(_ray_hits_box(origin, direction, box) for box in self.boxes)
            for index in self.cells.get((cx, cz), ()):
                if index in tested:
                    continue
                tested.add(index)
                self.box_tests += 1
                if _ray_hits_box(origin, direction, self.boxes[index]):
                    return True
            if cx == end_cx and cz == end_cz:
                break
            # The segment endpoint itself is excluded by _ray_hits_box. Do not
            # step into cells crossed only at t == 1: a negative-going axis
            # can otherwise leave the floor(endpoint) cell unchanged and
            # DDA may walk past it due to a floating-point near-tie.
            if min(t_max_x, t_max_z) >= 1.0 - 1e-12:
                break
            if t_max_x < t_max_z:
                cx += step_x
                t_max_x += t_delta_x
            elif t_max_z < t_max_x:
                cz += step_z
                t_max_z += t_delta_z
            else:
                # At an exact grid corner, the box insertion's inclusive edge
                # handling makes the diagonal cell sufficient for point contact.
                cx += step_x
                cz += step_z
                t_max_x += t_delta_x
                t_max_z += t_delta_z
        return False


def ray_hits_segment(origin, direction, boxes, grid=None):
    """True if the segment origin -> origin+direction is blocked by any box."""
    if grid is not None:
        return grid.ray_hits(origin, direction)
    return any(_ray_hits_box(origin, direction, box) for box in boxes)


class Baker:
    def __init__(self, ambient, lights, boxes):
        self.ambient = ambient
        self.lights = lights
        self.boxes = boxes
        self.shadow_grid = ShadowBoxGrid(boxes)
        self.rays = 0

    def shade(self, point, normal, face_center):
        total = [self.ambient[0], self.ambient[1], self.ambient[2]]
        origin = v_add(point, v_mul(normal, 0.015))
        toward = v_sub(face_center, point)
        toward_len = v_len(toward)
        if toward_len > 1e-6:
            origin = v_add(origin, v_mul(toward, 0.02 / toward_len))
        for pos, color, radius, intensity in self.lights:
            delta = v_sub(pos, origin)
            dist = v_len(delta)
            if dist >= radius or dist < 1e-5:
                continue
            ndotl = v_dot(normal, delta) / dist
            if ndotl <= 0.0:
                continue
            ratio = dist / radius
            window = (1.0 - ratio * ratio) ** 2
            if window <= 0.0:
                continue
            self.rays += 1
            if ray_hits_segment(origin, delta, self.boxes, self.shadow_grid):
                continue
            atten = 1.0 / max(dist * dist, 0.25)
            k = intensity * ndotl * window * atten
            total[0] += k * color[0]
            total[1] += k * color[1]
            total[2] += k * color[2]
        return [max(0.0, min(2.0, c)) for c in total]

    def probe(self, point):
        total = [self.ambient[0], self.ambient[1], self.ambient[2]]
        for pos, color, radius, intensity in self.lights:
            delta = v_sub(pos, point)
            dist = v_len(delta)
            if dist >= radius:
                continue
            ratio = dist / radius
            window = (1.0 - ratio * ratio) ** 2
            atten = 1.0 / max(dist * dist, 0.25)
            k = intensity * window * atten
            total[0] += k * color[0]
            total[1] += k * color[1]
            total[2] += k * color[2]
        return [max(0.0, min(2.0, c)) for c in total]


def encode_color(light):
    return tuple(int(round(max(0.0, min(1.0, c / 2.0)) * 255.0)) for c in light) + (255,)


def replace_directory_transactionally(staged_dir, target_dir):
    """Replace a cooked map only after its complete staged output is ready."""
    parent = os.path.dirname(target_dir)
    backup_dir = None
    if os.path.lexists(target_dir):
        backup_dir = os.path.join(
            parent, f".{os.path.basename(target_dir)}.backup-{uuid.uuid4().hex}")
        os.replace(target_dir, backup_dir)
    try:
        os.replace(staged_dir, target_dir)
    except OSError:
        if backup_dir is not None and os.path.lexists(backup_dir):
            os.replace(backup_dir, target_dir)
        raise
    if backup_dir is not None:
        try:
            if os.path.islink(backup_dir) or not os.path.isdir(backup_dir):
                os.unlink(backup_dir)
            else:
                shutil.rmtree(backup_dir)
        except OSError:
            # The new map is already committed; a stale hidden backup is safer
            # than reporting failure after replacing a valid cooked map.
            pass


def validate_progression_graph(pickups, triggers, doors, objectives, draft_walls=(), phones=(), plan_notes=()):
    """Compute flags reachable from pickups, answerable phones and satisfiable triggers."""
    reachable = {pickup["sets_flag"] for pickup in pickups if pickup.get("sets_flag")}
    # The player can set or clear every editable, non-permanent pencil line.
    # Both authored edge flags are therefore attainable through the plan UI.
    for wall in draft_walls:
        if wall.get("kind", "pencil") == "pencil" and not wall.get("set", False):
            if wall.get("drawn_flag"):
                reachable.add(wall["drawn_flag"])
            if wall.get("erased_flag"):
                reachable.add(wall["erased_flag"])
    changed = True
    while changed:
        changed = False
        for phone in phones:
            required = phone.get("ring_flag", "")
            produced = phone.get("answer_flag", "")
            if required and required not in reachable:
                continue
            if produced and produced not in reachable:
                reachable.add(produced)
                changed = True
        for trigger in triggers:
            required = trigger.get("requires_flag", "")
            produced = trigger.get("sets_flag", "")
            if required and required not in reachable:
                continue
            if produced and produced not in reachable:
                reachable.add(produced)
                changed = True

    def need_flag(flag, owner):
        if flag and flag not in reachable:
            fail(f"{owner} waits for a flag that is never reachable: {flag}")

    for door in doors:
        need_flag(door.get("required_flag", ""), f"door {door['id']}")
    for trigger in triggers:
        need_flag(trigger.get("requires_flag", ""), f"trigger {trigger['id']}")
    for phone in phones:
        need_flag(phone.get("ring_flag", ""), f"phone {phone['id']}")
    for objective in objectives:
        need_flag(objective["done_flag"], f"objective {objective['text_key']}")
    for wall in draft_walls:
        need_flag(wall.get("requires_flag", ""), f"draft wall {wall['id']}")
    for note in plan_notes:
        need_flag(note.get("flag", ""), f"plan note {note['text_key']}")
    return reachable


def self_test():
    assert is_num(1) and is_num(0.5)
    assert not is_num(True) and not is_num(float("inf")) and not is_num(1e300)
    assert not is_num(10 ** 10000)

    assert aabb_overlaps((0, 0, 0, 1, 1, 1), (0.5, 0.5, 0.5, 1.5, 1.5, 1.5))
    assert not aabb_overlaps((0, 0, 0, 1, 1, 1), (1, 0, 0, 2, 1, 1))
    assert draft_wall_grid_spec([2.0, 1.0, 2.5, 5.0], "self-test") == (4, 2, 5, 10)
    for invalid in ([2.0, 1.0, 3.0, 5.0], [2.0, 1.0, 2.5, 1.5], [2.1, 1.0, 2.6, 5.0]):
        try:
            draft_wall_grid_spec(invalid, "self-test")
            raise AssertionError(f"invalid draft wall rect accepted: {invalid}")
        except SystemExit:
            pass
    pocket = {
        "normal_axis": 2, "slide_axis": 0,
        "front_normal": (0.0, 0.0, -1.0), "entry_normal": (-1.0, 0.0, 0.0),
        "front_plane": 10.5, "entry_plane": 6.0, "far_plane": 7.0,
        "slide_min": 6.0, "slide_max": 7.0, "depth_min": 10.5, "depth_max": 11.0,
        "y_min": 0.0, "y_max": 2.0, "material": "rust", "floor_material": "stained_concrete",
    }
    pocket_fixture = [
        {"normal": (0.0, 0.0, -1.0), "center": (6.5, 1.0, 10.5)},
        {"normal": (-1.0, 0.0, 0.0), "center": (6.0, 1.0, 10.75)},
        {"normal": (0.0, 0.0, 1.0), "center": (6.5, 1.0, 11.0)},
        {"normal": (-1.0, 0.0, 0.0), "center": (5.5, 1.0, 10.5)},
    ]
    kept = remove_door_pocket_faces(pocket_fixture, pocket)
    assert len(kept) == 2 and pocket_fixture[2] in kept and pocket_fixture[3] in kept
    add_door_pocket_faces(kept, pocket)
    assert len(kept) == 10, "door pocket did not add its far side, floor and ceiling panels"
    for face in kept[2:]:
        assert face["material"] in ("rust", "stained_concrete")
        for corner in face["corners"]:
            for axis in range(3):
                assert abs(corner[axis] / GRID - round(corner[axis] / GRID)) < 1e-6
        for edge in range(4):
            a, b = face["corners"][edge], face["corners"][(edge + 1) % 4]
            delta = [abs(round(b[axis] / GRID) - round(a[axis] / GRID)) for axis in range(3)]
            assert delta.count(0) == 2 and max(delta) == 1, "door pocket face has an unsplit grid edge"
    assert safe_identifier("relay")
    assert safe_identifier("storage_key-2")
    assert FOOTSTEP_SURFACE_DEFAULTS["stained_concrete"] == "concrete"
    assert FOOTSTEP_SURFACE_DEFAULTS["grime"] == "tile"
    assert FOOTSTEP_NOISE["metal"]["sprint_radius"] > FOOTSTEP_NOISE["concrete"]["sprint_radius"]
    assert {"key", "small_box", "keycard"}.issubset(PICKUP_SHAPES)
    assert all(spec["boxes"] and len(spec["bounds_min"]) == 3 and len(spec["bounds_max"]) == 3
               for spec in PICKUP_SHAPES.values())
    assert all(spec["bounds_min"][axis] < spec["bounds_max"][axis]
               for spec in PICKUP_SHAPES.values() for axis in range(3))
    assert pickup_shape_spec("key", "self-test") is PICKUP_SHAPES["key"]
    seeded = [{"sets_flag": "start"}]
    chain = [
        {"id": "a", "requires_flag": "", "sets_flag": "middle"},
        {"id": "b", "requires_flag": "middle", "sets_flag": "done"},
    ]
    assert validate_progression_graph(seeded, chain, [], [
        {"text_key": "done", "done_flag": "done"}
    ]) == {"start", "middle", "done"}
    for cycle in (
        [{"id": "self", "requires_flag": "loop", "sets_flag": "loop"}],
        [{"id": "a", "requires_flag": "b", "sets_flag": "a"},
         {"id": "b", "requires_flag": "a", "sets_flag": "b"}],
    ):
        try:
            with contextlib.redirect_stderr(io.StringIO()):
                validate_progression_graph([], cycle, [], [{"text_key": "done", "done_flag": "loop"}])
        except SystemExit:
            pass
        else:
            raise AssertionError("unseeded trigger cycle was accepted")
    try:
        with contextlib.redirect_stderr(io.StringIO()):
            pickup_shape_spec("unknown", "self-test")
    except SystemExit:
        pass
    else:
        raise AssertionError("unknown pickup shape was accepted")
    for unsafe in ("", ".", "..", "../escape", "a/b", "a\\b", "C:drive", "white space", "x" * 65):
        assert not safe_identifier(unsafe), f"unsafe identifier accepted: {unsafe!r}"
    with tempfile.TemporaryDirectory() as folder:
        target = os.path.join(folder, "relay")
        staged = os.path.join(folder, ".relay-stage")
        os.makedirs(target)
        os.makedirs(staged)
        with open(os.path.join(target, "old.txt"), "w", encoding="utf-8") as handle:
            handle.write("old")
        with open(os.path.join(staged, "new.txt"), "w", encoding="utf-8") as handle:
            handle.write("new")
        replace_directory_transactionally(staged, target)
        assert not os.path.exists(os.path.join(target, "old.txt"))
        assert open(os.path.join(target, "new.txt"), encoding="utf-8").read() == "new"

        missing_stage = os.path.join(folder, ".missing-stage")
        try:
            replace_directory_transactionally(missing_stage, target)
        except OSError:
            pass
        else:
            raise AssertionError("transactional replacement accepted a missing staging directory")
        assert open(os.path.join(target, "new.txt"), encoding="utf-8").read() == "new", \
            "failed replacement did not restore the previous cooked map"

        root = os.path.join(folder, "project")
        outside = os.path.join(folder, "outside")
        os.makedirs(root)
        with open(outside, "w", encoding="utf-8") as handle:
            handle.write("outside")
        link = os.path.join(root, "escape")
        try:
            os.symlink(outside, link)
        except (OSError, NotImplementedError):
            pass  # Symlink creation is unavailable on some Windows runners.
        else:
            assert exact_exists(root, "escape") is None, "symlink escape was accepted"
    shadow_boxes = []
    for x in range(-10, 11, 2):
        for z in range(-10, 11, 2):
            shadow_boxes.append(((x + 0.2, 0.0, z + 0.2), (x + 0.8, 2.5, z + 0.8)))
    shadow_grid = ShadowBoxGrid(shadow_boxes)
    rays = [
        ((-12.0, 1.0, -12.0), (24.0, 0.0, 24.0)),
        ((-12.0, 1.0, 0.5), (24.0, 0.0, 0.0)),
        ((0.5, 1.0, -12.0), (0.0, 0.0, 24.0)),
        ((-12.0, 1.0, 2.0), (24.0, 0.0, 0.0)),
        ((0.5, 1.0, 0.5), (0.0, 0.0, 0.0)),
        ((12.0, 1.0, 12.0), (-24.0, 0.0, -24.0)),
        # Both projected axes terminate exactly on a cell boundary. The end
        # point is not a shadow hit, and traversal must not step beyond it.
        ((1.985857864376269, 2.485, 3.485857864376269),
         (0.014142135623731011, -0.335, -1.485857864376269)),
        ((3.485857864376269, 2.485, 1.985857864376269),
         (-1.485857864376269, -0.335, 0.014142135623731011)),
    ]
    for origin, direction in rays:
        brute = ray_hits_segment(origin, direction, shadow_boxes)
        accelerated = ray_hits_segment(origin, direction, shadow_boxes, shadow_grid)
        assert accelerated == brute, f"shadow grid mismatch for ray {origin} + {direction}"
    for index in range(240):
        ox = (((index * 37) % 121) - 60) * 0.25
        oz = (((index * 53) % 127) - 63) * 0.25
        ex = (((index * 67) % 131) - 65) * 0.25
        ez = (((index * 89) % 137) - 68) * 0.25
        origin = (ox, 1.0, oz)
        direction = (ex - ox, 0.0, ez - oz)
        brute = ray_hits_segment(origin, direction, shadow_boxes)
        accelerated = ray_hits_segment(origin, direction, shadow_boxes, shadow_grid)
        assert accelerated == brute, f"shadow grid mismatch for deterministic ray {index}"
    assert shadow_grid.fallback_rays == 0, "ordinary shadow rays unexpectedly used the safety fallback"
    sparse_boxes = [((float(i * 5), 0.0, 30.0), (float(i * 5 + 1), 2.5, 31.0)) for i in range(80)]
    sparse_grid = ShadowBoxGrid(sparse_boxes)
    sparse_grid.ray_hits((-1.0, 1.0, 0.5), (5.0, 0.0, 0.0))
    assert sparse_grid.box_tests < len(sparse_boxes), "shadow grid did not reduce candidate tests"

    print("cook_level safety self-test: OK")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--level", help="levels_src/<name>.json")
    parser.add_argument("--out", help="assets output directory")
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()
    if args.self_test:
        self_test()
        return 0
    if not args.level or not args.out:
        parser.error("--level and --out are required unless --self-test is used")

    try:
        with open(args.level, "r", encoding="utf-8") as handle:
            level = json.load(handle)
    except (OSError, json.JSONDecodeError) as error:
        fail(f"could not read {args.level}: {error}")
    if not isinstance(level, dict):
        fail("level root must be an object")
    if not is_num(level.get("version")) or level.get("version") != 1:
        fail("unsupported level version")
    name = need_identifier(level.get("name"), "name")
    title = level.get("title", "")
    project_root = os.path.dirname(os.path.dirname(os.path.abspath(args.level)))
    if not isinstance(title, str):
        fail("title must be a string")
    if level.get("grid") != GRID:
        fail(f"grid must be {GRID}")
    raw_ceiling_height = level.get("ceiling_height", 0.0)
    if not is_num(raw_ceiling_height) or raw_ceiling_height <= 0:
        fail("ceiling_height must be a positive finite number")
    ceiling_height = float(raw_ceiling_height)
    hk = on_grid(ceiling_height, "ceiling_height")
    if abs(hk * GRID - ceiling_height) > 1e-6:
        fail("ceiling_height must be a multiple of grid")
    raw_chunk_size = level.get("chunk_size", 4.0)
    if not is_num(raw_chunk_size) or raw_chunk_size <= 0:
        fail("chunk_size must be a positive finite number")
    chunk_size = float(raw_chunk_size)
    ambient = need_vec3(level.get("ambient", [0.0, 0.0, 0.0]), "ambient")
    out_dir = os.path.abspath(args.out)
    textures_dir = os.path.join(out_dir, "textures")
    map_dir_rel = f"maps/{name}"
    map_dir = os.path.join(out_dir, "maps", name)

    # ---- rooms ----
    rooms = []
    room_cells = {}
    unknown_materials = set()

    def check_material(material, what):
        material = need_identifier(material, what)
        path = os.path.join(textures_dir, material + ".png")
        if exact_exists(textures_dir, material + ".png") is None:
            fail(f"missing material texture for {what}: {path}")
        unknown_materials.add(material)

    room_cell_budget = 0
    for index, raw in enumerate(level.get("rooms", [])):
        if not isinstance(raw, dict):
            fail(f"rooms[{index}] must be an object")
        rid = need_identifier(raw.get("id"), f"rooms[{index}].id")
        if not isinstance(raw.get("rect"), list) or len(raw["rect"]) != 4 or not all(is_num(v) for v in raw["rect"]):
            fail(f"rooms[{index}].rect must be [x0, z0, x1, z1]")
        x0, z0, x1, z1 = (float(v) for v in raw["rect"])
        ix0 = on_grid(x0, f"rooms[{index}].rect[0]")
        iz0 = on_grid(z0, f"rooms[{index}].rect[1]")
        ix1 = on_grid(x1, f"rooms[{index}].rect[2]")
        iz1 = on_grid(z1, f"rooms[{index}].rect[3]")
        if ix1 <= ix0 or iz1 <= iz0:
            fail(f"rooms[{index}].rect is empty")
        room_cell_budget += (ix1 - ix0) * (iz1 - iz0)
        if room_cell_budget > MAX_ROOM_CELLS:
            fail(f"room layout exceeds the {MAX_ROOM_CELLS:,}-cell safety limit")
        floor = need_str(raw.get("floor"), f"rooms[{index}].floor")
        wall = need_str(raw.get("wall"), f"rooms[{index}].wall")
        ceiling = need_str(raw.get("ceiling"), f"rooms[{index}].ceiling")
        check_material(floor, f"rooms[{index}].floor")
        check_material(wall, f"rooms[{index}].wall")
        check_material(ceiling, f"rooms[{index}].ceiling")
        surface_default = FOOTSTEP_SURFACE_DEFAULTS.get(floor, "concrete")
        surface = raw.get("footstep_surface", surface_default)
        if surface not in FOOTSTEP_NOISE:
            fail(f"rooms[{index}].footstep_surface must be concrete, tile, metal or wood")
        room = {
            "id": rid, "ix0": ix0, "iz0": iz0, "ix1": ix1, "iz1": iz1,
            "floor": floor, "wall": wall, "ceiling": ceiling, "footstep_surface": surface,
        }
        for ix in range(ix0, ix1):
            for iz in range(iz0, iz1):
                if (ix, iz) in room_cells:
                    fail(f"rooms overlap at cell ({ix}, {iz})")
                room_cells[(ix, iz)] = room
        rooms.append(room)
    if not rooms:
        fail("level needs at least one room")

    # A cooked noise surface follows the same room cells used for the rendered floor.
    footstep_zones_out = []
    for room in rooms:
        radii = FOOTSTEP_NOISE[room["footstep_surface"]]
        footstep_zones_out.append({
            "id": room["id"],
            "min": [round_out(room["ix0"] * GRID), round_out(room["iz0"] * GRID)],
            "max": [round_out(room["ix1"] * GRID), round_out(room["iz1"] * GRID)],
            "surface": room["footstep_surface"],
            **radii,
        })


    # ---- wall cells: solid shell, 0.5 m thick around every room ----
    wall_cells = set()
    for (ix, iz) in room_cells:
        for dx in (-1, 0, 1):
            for dz in (-1, 0, 1):
                cell = (ix + dx, iz + dz)
                if cell not in room_cells:
                    wall_cells.add(cell)

    # ---- openings ----
    opening_cells = {}
    openings = []
    for index, raw in enumerate(level.get("openings", [])):
        if not isinstance(raw, dict):
            fail(f"openings[{index}] must be an object")
        oid = need_identifier(raw.get("id"), f"openings[{index}].id")
        lo = need_vec2(raw.get("min"), f"openings[{index}].min")
        hi = need_vec2(raw.get("max"), f"openings[{index}].max")
        ix0 = on_grid(lo[0], f"openings[{index}].min[0]")
        iz0 = on_grid(lo[1], f"openings[{index}].min[1]")
        ix1 = on_grid(hi[0], f"openings[{index}].max[0]")
        iz1 = on_grid(hi[1], f"openings[{index}].max[1]")
        if ix1 <= ix0 or iz1 <= iz0:
            fail(f"openings[{index}] is empty")
        raw_height = raw.get("height", ceiling_height)
        if not is_num(raw_height) or raw_height <= 0 or raw_height > ceiling_height + 1e-9:
            fail(f"openings[{index}].height is out of range")
        height = float(raw_height)
        open_k = on_grid(height, f"openings[{index}].height")
        if abs(open_k * GRID - height) > 1e-6:
            fail(f"openings[{index}].height must be a multiple of grid")
        reveal = raw.get("reveal", "")
        check_material(reveal, f"openings[{index}].reveal")
        floor_mat = raw.get("floor")
        if floor_mat is not None:
            check_material(floor_mat, f"openings[{index}].floor")
        opening = {
            "id": oid, "ix0": ix0, "iz0": iz0, "ix1": ix1, "iz1": iz1,
            "open_k": open_k, "reveal": reveal, "floor": floor_mat,
        }
        for ix in range(ix0, ix1):
            for iz in range(iz0, iz1):
                if (ix, iz) not in wall_cells:
                    fail(f"opening {oid} cuts cell ({ix}, {iz}) which is not a wall")
                if (ix, iz) in opening_cells:
                    fail(f"openings overlap at cell ({ix}, {iz})")
                opening_cells[(ix, iz)] = opening
        openings.append(opening)

    # ---- plan rooms and draft-wall slots ----
    raw_draft_walls = level.get("draft_walls", [])
    if not isinstance(raw_draft_walls, list) or len(raw_draft_walls) > 32:
        fail("draft_walls must be an array containing at most 32 entries")
    raw_line_stock = level.get("line_stock", 0)
    raw_smudge_seconds = level.get("smudge_seconds", 20.0)
    if not is_num(raw_line_stock) or raw_line_stock < 0 or raw_line_stock > 32 or int(raw_line_stock) != raw_line_stock:
        fail("line_stock must be an integer in 0..32")
    if not is_num(raw_smudge_seconds) or not 1.0 <= raw_smudge_seconds <= 120.0:
        fail("smudge_seconds must be in 1..120")
    line_stock = int(raw_line_stock)
    smudge_seconds = float(raw_smudge_seconds)
    if raw_draft_walls and "line_stock" not in level:
        fail("line_stock is required when draft_walls are authored")
    plan_rooms_out = ([
        {"id": room["id"],
         "rect": [round_out(room["ix0"] * GRID), round_out(room["iz0"] * GRID),
                  round_out(room["ix1"] * GRID), round_out(room["iz1"] * GRID)]}
        for room in rooms
    ] if raw_draft_walls else [])
    if raw_draft_walls:
        if len(rooms) > 32:
            fail("a floor with draft walls may contain at most 32 plan rooms")
        min_x = min(room["ix0"] for room in rooms) * GRID
        min_z = min(room["iz0"] for room in rooms) * GRID
        max_x = max(room["ix1"] for room in rooms) * GRID
        max_z = max(room["iz1"] for room in rooms) * GRID
        if max_x - min_x > 24.0 + EPS or max_z - min_z > 24.0 + EPS:
            fail("a floor with draft walls may span at most 24 x 24 m")
    draft_specs = []
    draft_ids = set()
    for index, raw in enumerate(raw_draft_walls):
        context = f"draft_walls[{index}]"
        if not isinstance(raw, dict):
            fail(f"{context} must be an object")
        wall_id = need_identifier(raw.get("id"), f"{context}.id")
        if wall_id in draft_ids:
            fail(f"duplicate draft wall id: {wall_id}")
        draft_ids.add(wall_id)
        kind = raw.get("kind", "pencil")
        if kind not in ("pencil", "ink", "record"):
            fail(f"{context}.kind must be pencil, ink or record")
        drawn = need_bool(raw.get("drawn", False), f"{context}.drawn")
        set_line = need_bool(raw.get("set", False), f"{context}.set")
        pair = raw.get("pair", "")
        requires_flag = raw.get("requires_flag", "")
        drawn_flag = raw.get("drawn_flag", "")
        erased_flag = raw.get("erased_flag", "")
        for field, value in (("pair", pair), ("requires_flag", requires_flag),
                             ("drawn_flag", drawn_flag), ("erased_flag", erased_flag)):
            if not isinstance(value, str):
                fail(f"{context}.{field} must be a string")
            if value:
                need_identifier(value, f"{context}.{field}")
        if pair == wall_id:
            fail(f"{context}.pair cannot refer to itself")
        if set_line and (kind != "pencil" or not drawn):
            fail(f"{context}.set is only valid on an initially drawn pencil wall")
        if kind in ("ink", "record") and not requires_flag:
            fail(f"{context}.requires_flag is required for ink walls and record strokes")
        if drawn_flag and drawn_flag == erased_flag:
            fail(f"{context}.drawn_flag and erased_flag must be different")
        ix0, iz0, ix1, iz1 = draft_wall_grid_spec(raw.get("rect"), f"{context}.rect")
        cells = [(ix, iz) for ix in range(ix0, ix1) for iz in range(iz0, iz1)]
        adjacent_rooms = set()
        thin_x = ix1 - ix0 == 1
        neighbor_steps = ((-1, 0), (1, 0)) if thin_x else ((0, -1), (0, 1))
        if kind != "record":
            for cell in cells:
                if cell not in wall_cells:
                    fail(f"draft wall {wall_id} does not occupy a solid wall cell {cell}")
                if cell in opening_cells:
                    fail(f"draft wall {wall_id} overlaps opening {opening_cells[cell]['id']}")
            for ix, iz in cells:
                for dx, dz in neighbor_steps:
                    neighbor = room_cells.get((ix + dx, iz + dz))
                    if neighbor is not None:
                        adjacent_rooms.add(neighbor["id"])
            if not 1 <= len(adjacent_rooms) <= 2:
                fail(f"draft wall {wall_id} must touch one or two rooms")
            for cell in cells:
                wall_cells.remove(cell)
        else:
            for ix, iz in cells:
                for dx, dz in ((-1, 0), (1, 0), (0, -1), (0, 1)):
                    neighbor = room_cells.get((ix + dx, iz + dz))
                    if neighbor is not None:
                        adjacent_rooms.add(neighbor["id"])
            if len(adjacent_rooms) > 2:
                fail(f"record stroke {wall_id} may touch at most two plan rooms")
        material = ""
        if kind != "record":
            material = need_str(raw.get("material"), f"{context}.material")
            check_material(material, f"{context}.material")
        box = (ix0 * GRID, 0.0, iz0 * GRID, ix1 * GRID, ceiling_height, iz1 * GRID)
        draft_specs.append({
            "id": wall_id, "kind": kind, "drawn": drawn, "set": set_line,
            "pair": pair, "requires_flag": requires_flag,
            "drawn_flag": drawn_flag, "erased_flag": erased_flag,
            "material": material, "rooms": sorted(adjacent_rooms),
            "rect_cells": (ix0, iz0, ix1, iz1), "cells": cells, "box": box,
        })
    for draft in draft_specs:
        if draft["pair"]:
            pair = next((other for other in draft_specs if other["id"] == draft["pair"]), None)
            if (pair is None or pair["pair"] != draft["id"] or pair["kind"] != draft["kind"] or
                    pair["drawn"] != draft["drawn"] or pair["set"] != draft["set"]):
                fail(f"draft wall {draft['id']} has a missing, non-mutual or mismatched pair")
    initial_lines = 0
    counted = set()
    for draft in draft_specs:
        if draft["kind"] != "pencil" or not draft["drawn"] or draft["set"] or draft["id"] in counted:
            continue
        initial_lines += 1
        counted.add(draft["id"])
        if draft["pair"]:
            counted.add(draft["pair"])
    if initial_lines > line_stock:
        fail("line_stock is below the number of initially drawn non-set pencil lines")

    # ---- lights ----
    lights = []
    for index, raw in enumerate(level.get("lights", [])):
        if not isinstance(raw, dict):
            fail(f"lights[{index}] must be an object")
        pos = need_vec3(raw.get("pos"), f"lights[{index}].pos")
        color = need_vec3(raw.get("color"), f"lights[{index}].color")
        if any(c < 0 for c in color):
            fail(f"lights[{index}].color must not be negative")
        raw_radius = raw.get("radius", 0.0)
        raw_intensity = raw.get("intensity", 0.0)
        if not is_num(raw_radius) or raw_radius <= 0 or not is_num(raw_intensity) or raw_intensity < 0:
            fail(f"lights[{index}] has an invalid radius or intensity")
        radius = float(raw_radius)
        intensity = float(raw_intensity)
        lights.append((pos, color, radius, intensity))

    # ---- occupancy helpers ----
    def air_at(ix, iz, k):
        """('room'|'opening', object) if cell (ix,iz,k) is air, else None."""
        if 0 <= k < hk:
            room = room_cells.get((ix, iz))
            if room is not None:
                return ("room", room)
            opening = opening_cells.get((ix, iz))
            if opening is not None and k < opening["open_k"]:
                return ("opening", opening)
        return None

    def point_in_air(point):
        ix = math.floor(point[0] / GRID)
        iy = math.floor(point[1] / GRID)
        iz = math.floor(point[2] / GRID)
        return air_at(ix, iz, iy) is not None

    # ---- static faces from architecture ----
    faces = []

    # Floors and ceilings per room cell.
    for (ix, iz), room in sorted(room_cells.items()):
        x0, z0 = ix * GRID, iz * GRID
        x1, z1 = x0 + GRID, z0 + GRID
        add_quad_face(faces, room["floor"],
                      [(x0, 0.0, z0), (x1, 0.0, z0), (x1, 0.0, z1), (x0, 0.0, z1)], (0.0, 1.0, 0.0))
        add_quad_face(faces, room["ceiling"],
                      [(x0, ceiling_height, z0), (x1, ceiling_height, z0),
                       (x1, ceiling_height, z1), (x0, ceiling_height, z1)], (0.0, -1.0, 0.0))

    # Doorway thresholds: floor under opening cells.
    for (ix, iz), opening in sorted(opening_cells.items()):
        floor_mat = opening["floor"]
        if floor_mat is None:
            neighbors = []
            for dx, dz in ((-1, 0), (1, 0), (0, -1), (0, 1)):
                room = room_cells.get((ix + dx, iz + dz))
                if room is not None:
                    neighbors.append(room)
            if not neighbors:
                fail(f"opening {opening['id']} has no adjacent room to take a floor material from")
            floor_mat = neighbors[0]["floor"]
        x0, z0 = ix * GRID, iz * GRID
        x1, z1 = x0 + GRID, z0 + GRID
        add_quad_face(faces, floor_mat,
                      [(x0, 0.0, z0), (x1, 0.0, z0), (x1, 0.0, z1), (x0, 0.0, z1)], (0.0, 1.0, 0.0))

    # Wall faces facing air, plus reveals around openings.
    dirs = (
        ((1, 0, 0), (1.0, 0.0, 0.0)),
        ((-1, 0, 0), (-1.0, 0.0, 0.0)),
        ((0, 1, 0), (0.0, 1.0, 0.0)),
        ((0, -1, 0), (0.0, -1.0, 0.0)),
        ((0, 0, 1), (0.0, 0.0, 1.0)),
        ((0, 0, -1), (0.0, 0.0, -1.0)),
    )
    for (ix, iz) in sorted(wall_cells):
        cx0, cz0 = ix * GRID, iz * GRID
        cx1, cz1 = cx0 + GRID, cz0 + GRID
        for k in range(hk):
            # If this cell is open at this height, there is no solid here.
            opening_here = opening_cells.get((ix, iz))
            if opening_here is not None and k < opening_here["open_k"]:
                continue
            cy0, cy1 = k * GRID, (k + 1) * GRID
            for (dx, dy, dz), normal in dirs:
                neighbor = air_at(ix + dx, iz + dz, k + dy)
                if neighbor is None:
                    continue
                kind, obj = neighbor
                material = obj["wall"] if kind == "room" else obj["reveal"]
                if dx != 0:
                    x = cx1 if dx > 0 else cx0
                    corners = [(x, cy0, cz0), (x, cy1, cz0), (x, cy1, cz1), (x, cy0, cz1)]
                elif dy != 0:
                    y = cy1 if dy > 0 else cy0
                    corners = [(cx0, y, cz0), (cx1, y, cz0), (cx1, y, cz1), (cx0, y, cz1)]
                else:
                    z = cz1 if dz > 0 else cz0
                    corners = [(cx0, cy0, z), (cx1, cy0, z), (cx1, cy1, z), (cx0, cy1, z)]
                add_quad_face(faces, material, corners, normal)

    architecture_face_count = len(faces)

    # ---- props ----
    prop_boxes = []
    static_prop_boxes = []
    colliders = []

    def collide_box(ident, box, kind):
        colliders.append({
            "id": ident,
            "min": [round_out(box[0]), round_out(box[1]), round_out(box[2])],
            "max": [round_out(box[3]), round_out(box[4]), round_out(box[5])],
            "kind": kind,
        })

    for index, raw in enumerate(level.get("props", [])):
        if not isinstance(raw, dict):
            fail(f"props[{index}] must be an object")
        pid = need_identifier(raw.get("id"), f"props[{index}].id")
        lo = need_vec3(raw.get("min"), f"props[{index}].min")
        hi = need_vec3(raw.get("max"), f"props[{index}].max")
        if any(lo[a] >= hi[a] for a in range(3)):
            fail(f"prop {pid} has empty bounds")
        material = need_str(raw.get("material"), f"props[{index}].material")
        check_material(material, f"props[{index}].material")
        collide = need_bool(raw.get("collide", True), f"props[{index}].collide")
        box = (lo[0], lo[1], lo[2], hi[0], hi[1], hi[2])
        prop_boxes.append(box)
        static_prop_boxes.append((pid, box))
        add_box_faces(faces, box, material,
                      keep_face=lambda point, normal: point_in_air(point), lattice=False)
        if collide:
            collide_box("prop_" + pid, box, "prop")

    # Blender-authored static meshes use a tiny versioned JSON interchange format.
    # The runtime still receives only cooked .cmesh; Blender is never a runtime dependency.
    mesh_prop_ids = set()
    for index, raw in enumerate(level.get("mesh_props", [])):
        if not isinstance(raw, dict):
            fail(f"mesh_props[{index}] must be an object")
        pid = need_identifier(raw.get("id"), f"mesh_props[{index}].id")
        if pid in mesh_prop_ids:
            fail(f"duplicate mesh prop id: {pid}")
        mesh_prop_ids.add(pid)
        source = need_str(raw.get("source"), f"mesh_props[{index}].source")
        if source.startswith("/") or "\\" in source or ":" in source or any(
                part in ("", ".", "..") for part in source.split("/")):
            fail(f"mesh prop {pid} source must be a safe project-relative path")
        source_path = exact_exists(project_root, source)
        if source_path is None:
            fail(f"mesh prop {pid} source is missing or has wrong case: {source}")
        if os.path.getsize(source_path) > 16 * 1024 * 1024:
            fail(f"mesh prop {pid} source exceeds the 16 MiB safety limit")
        try:
            with open(source_path, "r", encoding="utf-8") as source_file:
                source_data = json.load(source_file)
        except (OSError, json.JSONDecodeError) as error:
            fail(f"mesh prop {pid} source could not be read: {error}")
        if not isinstance(source_data, dict) or source_data.get("format") != "SBMESH" or source_data.get("version") != 1:
            fail(f"mesh prop {pid} source has an unsupported SBMESH format/version")
        if source_data.get("coordinate_system") != "signal-below-y-up":
            fail(f"mesh prop {pid} source has an unsupported coordinate system")
        objects = source_data.get("objects")
        if not isinstance(objects, list):
            fail(f"mesh prop {pid} source objects must be an array")
        object_names = set()
        for source_object in objects:
            if not isinstance(source_object, dict):
                fail(f"mesh prop {pid} source contains a non-object entry")
            source_name = need_str(source_object.get("name"), f"mesh prop {pid} source object.name")
            if source_name in object_names:
                fail(f"mesh prop {pid} source contains duplicate object name {source_name}")
            object_names.add(source_name)
        object_name = need_str(raw.get("object"), f"mesh_props[{index}].object")
        asset_object = next((obj for obj in objects if obj.get("name") == object_name), None)
        if asset_object is None:
            fail(f"mesh prop {pid} source has no object named {object_name}")
        triangles = asset_object.get("triangles")
        if not isinstance(triangles, list) or not triangles:
            fail(f"mesh prop {pid} object {object_name} has no triangles")
        origin = need_vec3(raw.get("origin"), f"mesh_props[{index}].origin")
        yaw = raw.get("yaw_degrees", 0.0)
        if not is_num(yaw) or abs((yaw / 90.0) - round(yaw / 90.0)) > 1e-6:
            fail(f"mesh prop {pid} yaw_degrees must be a multiple of 90")
        yaw_steps = int(round(yaw / 90.0)) % 4
        collide = need_bool(raw.get("collide", False), f"mesh_props[{index}].collide")
        cosine, sine = ((1.0, 0.0), (0.0, 1.0), (-1.0, 0.0), (0.0, -1.0))[yaw_steps]

        def transform_point(point):
            local = need_vec3(point, f"mesh prop {pid} vertex")
            x, y, z = local
            return (round_out(origin[0] + x * cosine + z * sine),
                    round_out(origin[1] + y),
                    round_out(origin[2] - x * sine + z * cosine))

        def transform_normal(normal):
            local = need_vec3(normal, f"mesh prop {pid} normal")
            x, y, z = local
            return v_norm((x * cosine + z * sine, y, -x * sine + z * cosine))

        mesh_points = []
        for tri_index, tri in enumerate(triangles):
            if not isinstance(tri, dict):
                fail(f"mesh prop {pid} triangle {tri_index} must be an object")
            material = need_str(tri.get("material"), f"mesh prop {pid} triangle {tri_index}.material")
            check_material(material, f"mesh prop {pid} triangle {tri_index}.material")
            vertices = tri.get("vertices")
            uvs = tri.get("uvs")
            if not isinstance(vertices, list) or len(vertices) != 3:
                fail(f"mesh prop {pid} triangle {tri_index}.vertices must contain three points")
            if not isinstance(uvs, list) or len(uvs) != 3:
                fail(f"mesh prop {pid} triangle {tri_index}.uvs must contain three pairs")
            corners = [transform_point(point) for point in vertices]
            uv_values = [need_vec2(uv, f"mesh prop {pid} triangle {tri_index}.uv") for uv in uvs]
            normal = transform_normal(tri.get("normal"))
            if v_len(normal) < 0.99:
                fail(f"mesh prop {pid} triangle {tri_index}.normal must be non-zero")
            area = v_len(v_sub(corners[1], corners[0]))
            cross = (v_sub(corners[1], corners[0])[1] * v_sub(corners[2], corners[0])[2] -
                     v_sub(corners[1], corners[0])[2] * v_sub(corners[2], corners[0])[1],
                     v_sub(corners[1], corners[0])[2] * v_sub(corners[2], corners[0])[0] -
                     v_sub(corners[1], corners[0])[0] * v_sub(corners[2], corners[0])[2],
                     v_sub(corners[1], corners[0])[0] * v_sub(corners[2], corners[0])[1] -
                     v_sub(corners[1], corners[0])[1] * v_sub(corners[2], corners[0])[0])
            if area <= EPS or v_len(cross) <= EPS:
                fail(f"mesh prop {pid} triangle {tri_index} is degenerate")
            mesh_points.extend(corners)
            add_triangle_face(faces, material, corners, normal, uv_values)
        if not mesh_points:
            fail(f"mesh prop {pid} contains no usable geometry")
        bounds_min = tuple(min(point[axis] for point in mesh_points) for axis in range(3))
        bounds_max = tuple(max(point[axis] for point in mesh_points) for axis in range(3))
        if any(bounds_max[axis] - bounds_min[axis] <= EPS for axis in range(3)):
            fail(f"mesh prop {pid} has empty bounds")
        mesh_box = bounds_min + bounds_max
        prop_boxes.append(mesh_box)
        static_prop_boxes.append((pid, mesh_box))
        if collide:
            collide_box("mesh_prop_" + pid, mesh_box, "prop")

    # ---- spawn and fog ----
    spawn_raw = level.get("spawn")
    if not isinstance(spawn_raw, dict):
        fail("spawn must be an object")
    spawn_pos = need_vec3(spawn_raw.get("pos"), "spawn.pos")
    raw_spawn_yaw = spawn_raw.get("yaw_degrees", 0.0)
    if not is_num(raw_spawn_yaw):
        fail("spawn.yaw_degrees must be a finite number")
    spawn_yaw = float(raw_spawn_yaw)
    spawn_cell = (math.floor(spawn_pos[0] / GRID), math.floor(spawn_pos[2] / GRID))
    if spawn_cell not in room_cells:
        fail("spawn is not inside a room")
    fog_raw = level.get("fog")
    if not isinstance(fog_raw, dict):
        fail("fog must be an object")
    fog_color = need_vec3(fog_raw.get("color"), "fog.color")
    raw_fog_start = fog_raw.get("start", 0.0)
    raw_fog_end = fog_raw.get("end", 0.0)
    if not is_num(raw_fog_start) or not is_num(raw_fog_end) or raw_fog_start < 0 or raw_fog_end <= raw_fog_start:
        fail("fog.start/end are invalid")
    fog_start = float(raw_fog_start)
    fog_end = float(raw_fog_end)

    # ---- doorways and doors ----
    door_meshes = []
    door_pockets = []
    door_pocket_cells = {}
    for index, raw in enumerate(level.get("doors", [])):
        if not isinstance(raw, dict):
            fail(f"doors[{index}] must be an object")
        did = need_identifier(raw.get("id"), f"doors[{index}].id")
        closed_pos = need_vec3(raw.get("closed_pos"), f"doors[{index}].closed_pos")
        open_pos = need_vec3(raw.get("open_pos"), f"doors[{index}].open_pos")
        size = need_vec3(raw.get("size"), f"doors[{index}].size")
        if size[0] <= 0 or size[1] <= 0 or size[2] <= 0:
            fail(f"door {did} size must be positive")
        raw_speed = raw.get("speed", 0.0)
        if not is_num(raw_speed) or raw_speed <= 0:
            fail(f"door {did} speed must be positive")
        speed = float(raw_speed)
        material = need_str(raw.get("material"), f"doors[{index}].material")
        check_material(material, f"doors[{index}].material")
        required_item = raw.get("required_item", "")
        if not isinstance(required_item, str):
            fail(f"doors[{index}].required_item must be a string")
        required_flag = raw.get("required_flag", "")
        if required_flag:
            need_identifier(required_flag, f"doors[{index}].required_flag")
        half_x, half_z = size[0] / 2.0, size[2] / 2.0
        local_min = (-half_x, 0.0, -half_z)
        local_max = (half_x, size[1], half_z)
        # Closed door must sit in an opening.
        matched = None
        for opening in openings:
            ox0, ox1 = opening["ix0"] * GRID, opening["ix1"] * GRID
            oz0, oz1 = opening["iz0"] * GRID, opening["iz1"] * GRID
            if ox0 - EPS <= closed_pos[0] <= ox1 + EPS and oz0 - EPS <= closed_pos[2] <= oz1 + EPS:
                matched = opening
                break
        if matched is None:
            fail(f"door {did} is not placed in an opening")
        if closed_pos[1] + size[1] > matched["open_k"] * GRID + 1e-6:
            fail(f"door {did} is taller than its opening")
        # Open door must not still cover doorway cells.
        open_min = (open_pos[0] + local_min[0], open_pos[1] + local_min[1], open_pos[2] + local_min[2])
        open_max = (open_pos[0] + local_max[0], open_pos[1] + local_max[1], open_pos[2] + local_max[2])
        for ix in range(matched["ix0"], matched["ix1"]):
            for iz in range(matched["iz0"], matched["iz1"]):
                px, pz = (ix + 0.5) * GRID, (iz + 0.5) * GRID
                if (open_min[0] - EPS <= px <= open_max[0] + EPS and
                        open_min[2] - EPS <= pz <= open_max[2] + EPS and
                        open_min[1] < 1.0 and open_max[1] > 0.0):
                    fail(f"open door {did} still blocks its doorway")

        pocket_face = raw.get("pocket_face", "")
        if not isinstance(pocket_face, str) or pocket_face not in ("", "-x", "+x", "-z", "+z"):
            fail(f"door {did} pocket_face must be -x, +x, -z or +z")
        pocket = None
        if pocket_face:
            face_sign = -1 if pocket_face[0] == "-" else 1
            normal_axis = 0 if pocket_face.endswith("x") else 2
            slide_axis = 2 if normal_axis == 0 else 0
            slide_delta = open_pos[slide_axis] - closed_pos[slide_axis]
            if (size[normal_axis] >= size[slide_axis] or
                    abs(open_pos[normal_axis] - closed_pos[normal_axis]) > EPS or
                    abs(open_pos[1] - closed_pos[1]) > EPS):
                fail(f"door {did} pocket must slide parallel to its wall")
            if abs(abs(slide_delta) - size[slide_axis]) > EPS:
                fail(f"door {did} pocket slide must move exactly one leaf width")
            if abs(closed_pos[1]) > EPS:
                fail(f"door {did} pocket leaf must start at floor level")
            y_min, y_max = closed_pos[1], closed_pos[1] + size[1]
            on_grid(y_min, f"door {did} pocket bottom")
            on_grid(y_max, f"door {did} pocket top")

            slide_min = open_pos[slide_axis] - size[slide_axis] * 0.5
            slide_max = open_pos[slide_axis] + size[slide_axis] * 0.5
            slide_cell_min = on_grid(slide_min, f"door {did} pocket minimum")
            slide_cell_max = on_grid(slide_max, f"door {did} pocket maximum")
            if slide_cell_max <= slide_cell_min:
                fail(f"door {did} pocket has empty bounds")

            if slide_axis == 0:
                opening_slide_min = matched["ix0"] * GRID
                opening_slide_max = matched["ix1"] * GRID
            else:
                opening_slide_min = matched["iz0"] * GRID
                opening_slide_max = matched["iz1"] * GRID
            if slide_delta > 0.0:
                if abs(slide_min - opening_slide_max) > EPS:
                    fail(f"door {did} positive slide pocket must adjoin the opening")
                slide_sign = 1
                entry_plane, far_plane = slide_min, slide_max
            else:
                if abs(slide_max - opening_slide_min) > EPS:
                    fail(f"door {did} negative slide pocket must adjoin the opening")
                slide_sign = -1
                entry_plane, far_plane = slide_max, slide_min

            if normal_axis == 0:
                wall_low, wall_high = matched["ix0"], matched["ix1"]
                if wall_high - wall_low != 1:
                    fail(f"door {did} pocket requires a one-cell-thick wall")
                wall_index = wall_low if face_sign < 0 else wall_high - 1
                depth_min, depth_max = wall_low * GRID, wall_high * GRID
            else:
                wall_low, wall_high = matched["iz0"], matched["iz1"]
                if wall_high - wall_low != 1:
                    fail(f"door {did} pocket requires a one-cell-thick wall")
                wall_index = wall_low if face_sign < 0 else wall_high - 1
                depth_min, depth_max = wall_low * GRID, wall_high * GRID
            front_plane = depth_min if face_sign < 0 else depth_max

            front_normal_values = [0.0, 0.0, 0.0]
            front_normal_values[normal_axis] = float(face_sign)
            entry_normal_values = [0.0, 0.0, 0.0]
            entry_normal_values[slide_axis] = float(-slide_sign)
            front_normal = tuple(front_normal_values)
            entry_normal = tuple(entry_normal_values)

            pocket_cells = []
            for slide_cell in range(slide_cell_min, slide_cell_max):
                if normal_axis == 0:
                    cell = (wall_index, slide_cell)
                    front_cell = (wall_index + face_sign, slide_cell)
                    back_cell = (wall_index - face_sign, slide_cell)
                else:
                    cell = (slide_cell, wall_index)
                    front_cell = (slide_cell, wall_index + face_sign)
                    back_cell = (slide_cell, wall_index - face_sign)
                if cell not in wall_cells or cell in opening_cells:
                    fail(f"door {did} pocket does not occupy a continuous solid wall")
                if front_cell not in room_cells or back_cell not in room_cells:
                    fail(f"door {did} pocket must be bounded by rooms on both sides")
                if cell in door_pocket_cells:
                    fail(f"door {did} pocket overlaps another door pocket")
                pocket_cells.append(cell)

            floor_material = matched["floor"]
            if floor_material is None:
                if normal_axis == 0:
                    adjacent = room_cells.get((wall_index - face_sign, slide_cell_min))
                else:
                    adjacent = room_cells.get((slide_cell_min, wall_index - face_sign))
                floor_material = adjacent["floor"] if adjacent is not None else material

            pocket = {
                "normal_axis": normal_axis,
                "slide_axis": slide_axis,
                "front_normal": front_normal,
                "entry_normal": entry_normal,
                "front_plane": front_plane,
                "entry_plane": entry_plane,
                "far_plane": far_plane,
                "slide_min": slide_min,
                "slide_max": slide_max,
                "depth_min": depth_min,
                "depth_max": depth_max,
                "y_min": y_min,
                "y_max": y_max,
                "material": matched["reveal"] or material,
                "floor_material": floor_material,
            }
            for cell in pocket_cells:
                door_pocket_cells[cell] = pocket
            door_pockets.append(pocket)

        swept_box = tuple(min(closed_pos[axis], open_pos[axis]) + local_min[axis]
                          for axis in range(3)) + tuple(
                          max(closed_pos[axis], open_pos[axis]) + local_max[axis]
                          for axis in range(3))
        for prop_id, prop_box in static_prop_boxes:
            if aabb_overlaps(swept_box, prop_box):
                fail(f"door {did} movement path overlaps static prop {prop_id}")
        door_meshes.append({
            "id": did,
            "min": local_min,
            "max": local_max,
            "material": material,
            "closed_pos": closed_pos,
            "open_pos": open_pos,
            "speed": speed,
            "required_item": required_item,
            "required_flag": required_flag,
            "pocket": pocket,
            "probe": v_add(closed_pos, (0.0, size[1] * 0.5, 0.0)),
        })

    if door_pockets:
        architecture_faces = faces[:architecture_face_count]
        authored_faces = faces[architecture_face_count:]
        for pocket in door_pockets:
            architecture_faces = remove_door_pocket_faces(architecture_faces, pocket)
            add_door_pocket_faces(architecture_faces, pocket)
        faces = architecture_faces + authored_faces

    # ---- colliders: merged solid wall runs ----
    solid_wall_cells = set()
    for (ix, iz) in wall_cells:
        opening = opening_cells.get((ix, iz))
        if opening is None or opening["open_k"] == 0:
            solid_wall_cells.add((ix, iz))
    rows = {}
    for (ix, iz) in solid_wall_cells:
        rows.setdefault(iz, []).append(ix)
    wall_collider_count = 0
    for iz in sorted(rows):
        xs = sorted(set(rows[iz]))
        start = xs[0]
        previous = xs[0]
        runs = []
        for ix in xs[1:]:
            if ix == previous + 1:
                previous = ix
            else:
                runs.append((start, previous))
                start = previous = ix
        runs.append((start, previous))
        for (xa, xb) in runs:
            box = (xa * GRID, 0.0, iz * GRID, (xb + 1) * GRID, ceiling_height, (iz + 1) * GRID)
            collide_box(f"wall_{wall_collider_count}", box, "wall")
            wall_collider_count += 1

    # Spawn must be free of collider footprints.
    for collider in colliders:
        lo, hi = collider["min"], collider["max"]
        if lo[0] - EPS <= spawn_pos[0] <= hi[0] + EPS and lo[2] - EPS <= spawn_pos[2] <= hi[2] + EPS:
            fail("spawn is inside a collider")

    # ---- T-junction / lattice check on static geometry ----
    def q(v):
        return int(round(v / GRID))
    for face in faces:
        if not face.get("lattice", True):
            continue
        for corner in face["corners"]:
            for axis in range(3):
                if abs(corner[axis] / GRID - round(corner[axis] / GRID)) > 1e-6:
                    fail("static geometry vertex is off the cook lattice")
        for i in range(4):
            a = face["corners"][i]
            b = face["corners"][(i + 1) % 4]
            delta = [abs(q(b[axis]) - q(a[axis])) for axis in range(3)]
            if delta.count(0) != 2 or max(delta) != 1:
                fail("static geometry has an unsplit edge (T-junction risk)")

    # ---- baked light ----
    shadow_boxes = []
    # Wall shadow boxes: merge each solid column vertically, keep lintels too.
    by_column = {}
    for (ix, iz) in wall_cells:
        pocket = door_pocket_cells.get((ix, iz))
        if pocket is not None:
            if pocket["y_max"] < ceiling_height - EPS:
                shadow_boxes.append(((ix * GRID, pocket["y_max"], iz * GRID),
                                    ((ix + 1) * GRID, ceiling_height, (iz + 1) * GRID)))
            # The blind far wall remains an occluder. Place the thin blocker on
            # its back side so the pocket-facing surface does not shadow itself.
            thickness = min(0.02, (pocket["depth_max"] - pocket["depth_min"]) * 0.1)
            back_min = [ix * GRID, pocket["y_min"], iz * GRID]
            back_max = [(ix + 1) * GRID, pocket["y_max"], (iz + 1) * GRID]
            normal_axis = pocket["slide_axis"]
            back_sign = -1.0 if pocket["entry_normal"][normal_axis] > 0.0 else 1.0
            if back_sign > 0.0:
                back_min[normal_axis] = pocket["far_plane"]
                back_max[normal_axis] = pocket["far_plane"] + thickness
            else:
                back_min[normal_axis] = pocket["far_plane"] - thickness
                back_max[normal_axis] = pocket["far_plane"]
            shadow_boxes.append((tuple(back_min), tuple(back_max)))
            # The blind end wall is also a real light blocker. Its visible
            # pocket face must not self-shadow, so keep this slab just behind it.
            depth_axis = pocket["normal_axis"]
            rear_sign = -1.0 if pocket["front_normal"][depth_axis] > 0.0 else 1.0
            rear_min = [ix * GRID, pocket["y_min"], iz * GRID]
            rear_max = [(ix + 1) * GRID, pocket["y_max"], (iz + 1) * GRID]
            if rear_sign > 0.0:
                rear_min[depth_axis] = pocket["depth_max"]
                rear_max[depth_axis] = pocket["depth_max"] + thickness
            else:
                rear_min[depth_axis] = pocket["depth_min"] - thickness
                rear_max[depth_axis] = pocket["depth_min"]
            shadow_boxes.append((tuple(rear_min), tuple(rear_max)))
            continue
        opening = opening_cells.get((ix, iz))
        if opening is None:
            by_column[(ix, iz)] = [(0, hk)]
        else:
            ranges = []
            start = opening["open_k"]
            if start < hk:
                ranges.append((start, hk))
            if ranges:
                by_column[(ix, iz)] = ranges
    for (ix, iz), ranges in sorted(by_column.items()):
        for (ka, kb) in ranges:
            shadow_boxes.append((
                (ix * GRID, ka * GRID, iz * GRID),
                ((ix + 1) * GRID, kb * GRID, (iz + 1) * GRID),
            ))
    for box in prop_boxes:
        shadow_boxes.append(((box[0], box[1], box[2]), (box[3], box[4], box[5])))

    baker = Baker(ambient, lights, shadow_boxes)

    # Chunk assignment and mesh building.
    chunk_faces = {}
    for face in faces:
        cx, cz = face["center"][0], face["center"][2]
        cix, ciz = math.floor(cx / chunk_size), math.floor(cz / chunk_size)
        chunk_faces.setdefault((cix, ciz), []).append(face)

    maps_root = os.path.dirname(map_dir)
    os.makedirs(maps_root, exist_ok=True)
    staging_map_dir = tempfile.mkdtemp(prefix=f".{name}.cook-", dir=maps_root)
    atexit.register(shutil.rmtree, staging_map_dir, ignore_errors=True)

    chunks_out = []
    for (cix, ciz) in sorted(chunk_faces):
        chunk_faces_list = chunk_faces[(cix, ciz)]
        bounds_min = [math.inf, math.inf, math.inf]
        bounds_max = [-math.inf, -math.inf, -math.inf]
        for face in chunk_faces_list:
            for corner in face["corners"]:
                for axis in range(3):
                    bounds_min[axis] = min(bounds_min[axis], corner[axis])
                    bounds_max[axis] = max(bounds_max[axis], corner[axis])
        by_material = {}
        for face in chunk_faces_list:
            by_material.setdefault(face["material"], []).append(face)
        parts_out = []
        for material in sorted(by_material):
            builders = [CmeshBuilder()]
            for face in by_material[material]:
                # Bake per-vertex light.
                colors = []
                uvs = []
                for corner_index, corner in enumerate(face["corners"]):
                    light = baker.shade(corner, face["normal"], face["center"])
                    colors.append(encode_color(light))
                    authored_uvs = face.get("uvs")
                    uvs.append(authored_uvs[corner_index] if authored_uvs is not None else
                               face_uv(corner, face["normal"]))
                builder = builders[-1]
                vertex_count = len(face["corners"])
                if len(builder.vertices) + vertex_count > 65535:
                    builder = CmeshBuilder()
                    builders.append(builder)
                if vertex_count == 3:
                    builder.add_triangle(face["corners"], face["normal"], uvs, colors)
                elif vertex_count == 4:
                    builder.add_quad(face["corners"], face["normal"], uvs, colors)
                else:
                    fail("static face must be a triangle or quad")
            for part_index, builder in enumerate(builders):
                suffix = f"_p{part_index + 1}" if len(builders) > 1 else ""
                mesh_rel = f"{map_dir_rel}/chunk_{cix}_{ciz}_{material}{suffix}.cmesh"
                with open(os.path.join(staging_map_dir, os.path.basename(mesh_rel)), "wb") as handle:
                    handle.write(builder.bytes())
                parts_out.append({"texture": f"textures/{material}.png", "mesh": mesh_rel})
            parts_out.sort(key=lambda p: p["mesh"])
        chunk_id = f"c_{cix}_{ciz}"
        chunks_out.append({
            "id": chunk_id,
            "bounds_min": [round_out(v) for v in bounds_min],
            "bounds_max": [round_out(v) for v in bounds_max],
            "parts": sorted(parts_out, key=lambda p: p["mesh"]),
        })

    # ---- door meshes ----
    # Inset the rendered leaf slightly inside its collider/opening so its
    # edge faces never lie coplanar with the doorway reveal (which z-fights
    # because the renderer has backface culling disabled).
    door_visibility_inset = 0.01
    doors_out = []
    for door in door_meshes:
        faces_door = []
        add_box_faces(faces_door, (door["min"][0] + door_visibility_inset,
                                   door["min"][1] + door_visibility_inset,
                                   door["min"][2] + door_visibility_inset,
                                   door["max"][0] - door_visibility_inset,
                                   door["max"][1] - door_visibility_inset,
                                   door["max"][2] - door_visibility_inset),
                      door["material"], keep_face=None)
        builder = CmeshBuilder()
        for face in faces_door:
            uvs = [face_uv(corner, face["normal"]) for corner in face["corners"]]
            neutral = (128, 128, 128, 255)
            colors = [neutral, neutral, neutral, neutral]
            builder.add_quad(face["corners"], face["normal"], uvs, colors)
        mesh_rel = f"{map_dir_rel}/door_{door['id']}.cmesh"
        with open(os.path.join(staging_map_dir, os.path.basename(mesh_rel)), "wb") as handle:
            handle.write(builder.bytes())
        tint = baker.probe(door["probe"])
        doors_out.append({
            "id": door["id"],
            "parts": [{"texture": f"textures/{door['material']}.png", "mesh": mesh_rel}],
            "closed_pos": [round_out(v) for v in door["closed_pos"]],
            "open_pos": [round_out(v) for v in door["open_pos"]],
            "box_min": [round_out(v) for v in door["min"]],
            "box_max": [round_out(v) for v in door["max"]],
            "speed": round_out(door["speed"]),
            "tint": [round_out(c) for c in tint],
            **({"required_item": door["required_item"]} if door["required_item"] else {}),
            **({"required_flag": door["required_flag"]} if door["required_flag"] else {}),
        })

    # ---- plan draft-wall meshes ----
    draft_walls_out = []
    for draft in draft_specs:
        parts = []
        tint = [1.0, 1.0, 1.0]
        box = draft["box"]
        if draft["kind"] != "record":
            faces_draft = []
            add_box_faces(faces_draft, box, draft["material"], keep_face=None)
            builder = CmeshBuilder()
            for face in faces_draft:
                uvs = [face_uv(corner, face["normal"]) for corner in face["corners"]]
                neutral = (128, 128, 128, 255)
                builder.add_quad(face["corners"], face["normal"], uvs, [neutral] * 4)
            mesh_rel = f"{map_dir_rel}/draft_{draft['id']}.cmesh"
            with open(os.path.join(staging_map_dir, os.path.basename(mesh_rel)), "wb") as handle:
                handle.write(builder.bytes())
            parts = [{"texture": f"textures/{draft['material']}.png", "mesh": mesh_rel}]
            probe = ((box[0] + box[3]) * 0.5, (box[1] + box[4]) * 0.5, (box[2] + box[5]) * 0.5)
            tint = [round_out(c) for c in baker.probe(probe)]
        draft_walls_out.append({
            "id": draft["id"],
            "kind": draft["kind"],
            "drawn": draft["drawn"],
            "set": draft["set"],
            "parts": parts,
            "box_min": [round_out(box[0]), round_out(box[1]), round_out(box[2])],
            "box_max": [round_out(box[3]), round_out(box[4]), round_out(box[5])],
            "tint": tint,
            "rooms": list(draft["rooms"]),
            **({"pair": draft["pair"]} if draft["pair"] else {}),
            **({"requires_flag": draft["requires_flag"]} if draft["requires_flag"] else {}),
            **({"drawn_flag": draft["drawn_flag"]} if draft["drawn_flag"] else {}),
            **({"erased_flag": draft["erased_flag"]} if draft["erased_flag"] else {}),
        })

    # ---- dynamic pickups ----
    # The M3 inventory deliberately starts with one simple physical key. Its
    # mesh is a separate moving-object asset so it can disappear on pickup.
    raw_pickups = level.get("pickups", [])
    if not isinstance(raw_pickups, list):
        fail("pickups must be an array")
    pickups_out = []
    seen_pickups = set()
    for index, raw in enumerate(raw_pickups):
        if not isinstance(raw, dict):
            fail(f"pickups[{index}] must be an object")
        pid = need_identifier(raw.get("id"), f"pickups[{index}].id")
        if pid in seen_pickups:
            fail(f"duplicate pickup id: {pid}")
        seen_pickups.add(pid)
        label = need_str(raw.get("label"), f"pickups[{index}].label")
        kind = raw.get("kind", "key")
        if kind not in ("key", "battery", "throwable", "flashlight", "note", "switch"):
            fail(f"pickups[{index}].kind is not a supported item kind")
        sets_flag = raw.get("sets_flag", "")
        if sets_flag:
            need_identifier(sets_flag, f"pickups[{index}].sets_flag")
        if kind == "switch" and not sets_flag:
            fail(f"pickups[{index}].sets_flag is required for a switch")
        text = raw.get("text", "")
        if not isinstance(text, str):
            fail(f"pickups[{index}].text must be a string")
        if kind == "note":
            if not text:
                fail(f"pickups[{index}].text is required for a note pickup")
            if len(text) > 600:
                fail(f"pickups[{index}].text must be at most 600 characters")
        elif text:
            fail(f"pickups[{index}].text is only allowed on note pickups")
        pos = need_vec3(raw.get("pos"), f"pickups[{index}].pos")
        material = need_str(raw.get("material"), f"pickups[{index}].material")
        shape = raw.get("shape", "note" if kind == "note" else "key")
        shape_spec = pickup_shape_spec(shape, f"pickups[{index}].shape")
        check_material(material, f"pickups[{index}].material")
        if (math.floor(pos[0] / GRID), math.floor(pos[2] / GRID)) not in room_cells:
            fail(f"pickup {pid} is not inside a room")
        pickup_faces = []
        for box in shape_spec["boxes"]:
            add_box_faces(pickup_faces, box, material, keep_face=None, lattice=False)
        builder = CmeshBuilder()
        for face in pickup_faces:
            uvs = [face_uv(corner, face["normal"]) for corner in face["corners"]]
            neutral = (128, 128, 128, 255)
            builder.add_quad(face["corners"], face["normal"], uvs, [neutral] * 4)
        mesh_rel = f"{map_dir_rel}/pickup_{pid}.cmesh"
        with open(os.path.join(staging_map_dir, os.path.basename(mesh_rel)), "wb") as handle:
            handle.write(builder.bytes())
        tint = baker.probe((pos[0], pos[1] + 0.04, pos[2]))
        pickups_out.append({
            "id": pid,
            "label": label,
            "kind": kind,
            **({"text": text} if kind == "note" else {}),
            **({"sets_flag": sets_flag} if sets_flag else {}),
            "parts": [{"texture": f"textures/{material}.png", "mesh": mesh_rel}],
            "pos": [round_out(v) for v in pos],
            "bounds_min": shape_spec["bounds_min"],
            "bounds_max": shape_spec["bounds_max"],
            "tint": [round_out(c) for c in tint],
        })

    for door in door_meshes:
        if door["required_item"]:
            required_pickup = next((p for p in pickups_out if p["id"] == door["required_item"]), None)
            if required_pickup is None or required_pickup["kind"] not in ("key", "flashlight"):
                fail(f"door {door['id']} requires a missing or non-inventory item {door['required_item']}")

    # ---- hiding nooks ----
    # A nook is authored on the spot where the player stands to enter; the
    # interaction box is fixed rather than per-spot level data. It stays below
    # the table tops so aiming at a note on the tabletop targets the note.
    nook_bounds_min = [-0.75, 0.0, -0.75]
    nook_bounds_max = [0.75, 0.8, 0.75]

    def nook_overlaps_collider(x, y, z, eye_height, ident):
        body_top = y + eye_height + 0.25
        margin = 0.05
        for collider in colliders:
            xz_inside = (x > collider["min"][0] - margin and x < collider["max"][0] + margin and
                         z > collider["min"][2] - margin and z < collider["max"][2] + margin)
            y_overlap = collider["min"][1] < body_top and collider["max"][1] > y
            if xz_inside and y_overlap:
                fail(f"hiding spot {ident} position overlaps collider {collider['id']}")
        for door in doors_out:
            local = door  # door boxes slide along one axis; check the closed volume
            xz_inside = (x > local["closed_pos"][0] + local["box_min"][0] - margin and
                         x < local["closed_pos"][0] + local["box_max"][0] + margin and
                         z > local["closed_pos"][2] + local["box_min"][2] - margin and
                         z < local["closed_pos"][2] + local["box_max"][2] + margin)
            if xz_inside and local["box_min"][1] < body_top and local["box_max"][1] > y:
                fail(f"hiding spot {ident} position overlaps door {local['id']}")

    raw_hiding = level.get("hiding_spots", [])
    if not isinstance(raw_hiding, list):
        fail("hiding_spots must be an array")
    if len(raw_hiding) > 32:
        fail("hiding_spots may contain at most 32 entries")
    hiding_out = []
    seen_hiding = set()
    for index, raw in enumerate(raw_hiding):
        if not isinstance(raw, dict):
            fail(f"hiding_spots[{index}] must be an object")
        hid = need_identifier(raw.get("id"), f"hiding_spots[{index}].id")
        if hid in seen_hiding:
            fail(f"duplicate hiding spot id: {hid}")
        seen_hiding.add(hid)
        label = need_str(raw.get("label"), f"hiding_spots[{index}].label")
        pos = need_vec3(raw.get("pos"), f"hiding_spots[{index}].pos")
        hide_pos = need_vec3(raw.get("hide_pos"), f"hiding_spots[{index}].hide_pos")
        for point_name, point in (("pos", pos), ("hide_pos", hide_pos)):
            if (math.floor(point[0] / GRID), math.floor(point[2] / GRID)) not in room_cells:
                fail(f"hiding spot {hid} {point_name} is not inside a room")
        def need_range(field, low, high, default):
            value = raw.get(field, default)
            if not is_num(value) or not (low <= value <= high):
                fail(f"hiding_spots[{index}].{field} must be in {low}..{high}")
            return round_out(float(value))
        hide_yaw = need_range("hide_yaw_degrees", -360.0, 360.0, 0.0)
        eye_height = need_range("eye_height", 0.2, 1.8, 0.55)
        yaw_limit = need_range("yaw_limit_degrees", 1.0, 89.0, 55.0)
        pitch_limit = need_range("pitch_limit_degrees", 1.0, 89.0, 25.0)
        if pos[1] != 0.0 or hide_pos[1] != 0.0:
            fail(f"hiding spot {hid} positions must sit on the floor level (y = 0)")
        nook_overlaps_collider(hide_pos[0], hide_pos[1], hide_pos[2], eye_height, f"{hid} hide_pos")
        # The standing player occupies 0..1.75 m at the exit position.
        nook_overlaps_collider(pos[0], 0.0, pos[2], 1.75, f"{hid} pos")
        hiding_out.append({
            "id": hid,
            "label": label,
            "pos": [round_out(v) for v in pos],
            "hide_pos": [round_out(v) for v in hide_pos],
            "hide_yaw_degrees": hide_yaw,
            "eye_height": eye_height,
            "yaw_limit_degrees": yaw_limit,
            "pitch_limit_degrees": pitch_limit,
            "bounds_min": nook_bounds_min,
            "bounds_max": nook_bounds_max,
        })

    # ---- one-shot environmental scare beats ----
    raw_scares = level.get("scares", [])
    if not isinstance(raw_scares, list):
        fail("scares must be an array")
    scares_out = []
    seen_scares = set()
    for index, raw in enumerate(raw_scares):
        if not isinstance(raw, dict):
            fail(f"scares[{index}] must be an object")
        scare_id = need_identifier(raw.get("id"), f"scares[{index}].id")
        if scare_id in seen_scares:
            fail(f"duplicate scare id: {scare_id}")
        required_item = raw.get("required_item", "")
        after_scare = raw.get("after_scare", "")
        sound = raw.get("sound", default_scare_sound())
        if not isinstance(required_item, str):
            fail(f"scares[{index}].required_item must be a string")
        if required_item and not any(
                p["id"] == required_item and p["kind"] in ("key", "flashlight") for p in pickups_out):
            fail(f"scare {scare_id} requires a missing or non-inventory item {required_item}")
        if not isinstance(after_scare, str):
            fail(f"scares[{index}].after_scare must be a string")
        if after_scare and after_scare not in seen_scares:
            fail(f"scare {scare_id} must depend on an earlier scare: {after_scare}")
        seen_scares.add(scare_id)
        if sound not in scare_sound_names():
            fail(f"scares[{index}].sound is not a supported scare cue")
        trigger_min = need_vec3(raw.get("trigger_min"), f"scares[{index}].trigger_min")
        trigger_max = need_vec3(raw.get("trigger_max"), f"scares[{index}].trigger_max")
        source_pos = need_vec3(raw.get("source_pos"), f"scares[{index}].source_pos")
        if any(trigger_min[axis] >= trigger_max[axis] for axis in range(3)):
            fail(f"scares[{index}] trigger bounds must have positive volume")
        noise_radius = raw.get("noise_radius")
        volume = raw.get("volume", 1.0)
        duration_ticks = raw.get("duration_ticks", 96)
        flicker_strength = raw.get("flicker_strength", 1.0)
        if not is_num(noise_radius) or not (0.0 < noise_radius <= 100.0):
            fail(f"scares[{index}].noise_radius must be in (0, 100]")
        if not is_num(volume) or not (0.0 <= volume <= 1.0):
            fail(f"scares[{index}].volume must be in 0..1")
        if (not is_num(duration_ticks) or duration_ticks != int(duration_ticks) or
                not (12 <= duration_ticks <= 600)):
            fail(f"scares[{index}].duration_ticks must be an integer in 12..600")
        if not is_num(flicker_strength) or not (0.0 <= flicker_strength <= 1.0):
            fail(f"scares[{index}].flicker_strength must be in 0..1")
        scares_out.append({
            "id": scare_id,
            "required_item": required_item,
            "after_scare": after_scare,
            "sound": sound,
            "trigger_min": [round_out(v) for v in trigger_min],
            "trigger_max": [round_out(v) for v in trigger_max],
            "source_pos": [round_out(v) for v in source_pos],
            "noise_radius": round_out(noise_radius),
            "volume": round_out(volume),
            "duration_ticks": int(duration_ticks),
            "flicker_strength": round_out(flicker_strength),
        })

    # ---- views ----
    views_out = []
    seen_views = set()
    for index, raw in enumerate(level.get("views", [])):
        if not isinstance(raw, dict):
            fail(f"views[{index}] must be an object")
        vname = need_str(raw.get("name"), f"views[{index}].name")
        if vname in seen_views:
            fail(f"duplicate view name: {vname}")
        seen_views.add(vname)
        pos = need_vec3(raw.get("pos"), f"views[{index}].pos")
        raw_yaw = raw.get("yaw", 0.0)
        raw_pitch = raw.get("pitch", 0.0)
        if not is_num(raw_yaw) or not is_num(raw_pitch):
            fail(f"views[{index}] has an invalid angle")
        yaw = float(raw_yaw)
        pitch = float(raw_pitch)
        flashlight = need_bool(raw.get("flashlight", False), f"views[{index}].flashlight")
        ui = raw.get("ui", "none")
        if ui not in ("none", "menu", "overlay", "failed", "note", "plan"):
            fail(f"views[{index}].ui must be none, menu, overlay, failed, note or plan")
        views_out.append({
            "name": vname,
            "pos": [round_out(v) for v in pos],
            "yaw": round_out(yaw),
            "pitch": round_out(pitch),
            "flashlight": flashlight,
            "ui": ui,
        })
    if not views_out:
        fail("level needs at least one view")

    # ---- level exits ----
    raw_exits = level.get("exits", [])
    if not isinstance(raw_exits, list):
        fail("exits must be an array")
    exits_out = []
    seen_exits = set()
    for index, raw in enumerate(raw_exits):
        if not isinstance(raw, dict):
            fail(f"exits[{index}] must be an object")
        exit_id = need_identifier(raw.get("id"), f"exits[{index}].id")
        if exit_id in seen_exits:
            fail(f"duplicate exit id: {exit_id}")
        seen_exits.add(exit_id)
        destination = need_identifier(raw.get("destination"), f"exits[{index}].destination")
        if destination == name:
            fail(f"exit {exit_id} cannot target its own map")
        destination_path = os.path.join(os.path.dirname(os.path.abspath(args.level)), destination + ".json")
        if not os.path.isfile(destination_path):
            fail(f"exit {exit_id} destination source does not exist: {destination_path}")
        exit_min = need_vec3(raw.get("min"), f"exits[{index}].min")
        exit_max = need_vec3(raw.get("max"), f"exits[{index}].max")
        if any(exit_min[axis] >= exit_max[axis] for axis in range(3)):
            fail(f"exit {exit_id} must have positive bounds on every axis")
        center = ((exit_min[0] + exit_max[0]) * 0.5,
                  (exit_min[1] + exit_max[1]) * 0.5,
                  (exit_min[2] + exit_max[2]) * 0.5)
        if (math.floor(center[0] / GRID), math.floor(center[2] / GRID)) not in room_cells:
            fail(f"exit {exit_id} must be located inside a room")
        for collider in colliders:
            if (exit_min[0] < collider["max"][0] and exit_max[0] > collider["min"][0] and
                    exit_min[1] < collider["max"][1] and exit_max[1] > collider["min"][1] and
                    exit_min[2] < collider["max"][2] and exit_max[2] > collider["min"][2]):
                fail(f"exit {exit_id} overlaps collider {collider['id']}")
        for door in door_meshes:
            door_min = [door["closed_pos"][axis] + door["min"][axis] for axis in range(3)]
            door_max = [door["closed_pos"][axis] + door["max"][axis] for axis in range(3)]
            if (exit_min[0] < door_max[0] and exit_max[0] > door_min[0] and
                    exit_min[1] < door_max[1] and exit_max[1] > door_min[1] and
                    exit_min[2] < door_max[2] and exit_max[2] > door_min[2]):
                fail(f"exit {exit_id} overlaps door {door['id']}")
        exits_out.append({
            "id": exit_id,
            "destination": destination,
            "min": [round_out(v) for v in exit_min],
            "max": [round_out(v) for v in exit_max],
        })

    # ---- UI strings (text lives in data, not code) ----
    strings_out = {}
    shared_path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "data", "ui_strings.json")
    with open(shared_path, "r", encoding="utf-8") as handle:
        shared_strings = json.load(handle)
    level_strings = level.get("strings", {})
    if not isinstance(shared_strings, dict) or not isinstance(level_strings, dict):
        fail("strings must be an object")
    raw_strings = {**shared_strings, **level_strings}  # a level may override shared text
    for key, value in raw_strings.items():
        if not isinstance(key, str) or not key:
            fail("strings keys must be non-empty strings")
        if not isinstance(value, str):
            fail(f"strings[{key!r}] must be a string")
        strings_out[key] = value

    # ---- progression: flags, triggers, objectives ----
    raw_triggers = level.get("triggers", [])
    raw_objectives = level.get("objectives", [])
    if not isinstance(raw_triggers, list) or not isinstance(raw_objectives, list):
        fail("triggers and objectives must be arrays")
    triggers_out = []
    seen_triggers = set()
    for index, raw in enumerate(raw_triggers):
        if not isinstance(raw, dict):
            fail(f"triggers[{index}] must be an object")
        tid = need_identifier(raw.get("id"), f"triggers[{index}].id")
        if tid in seen_triggers:
            fail(f"duplicate trigger id: {tid}")
        seen_triggers.add(tid)
        entry = {"id": tid}
        for bound in ("min", "max"):
            entry[bound] = [round_out(v) for v in need_vec3(raw.get(bound), f"triggers[{index}].{bound}")]
        if any(a > b for a, b in zip(entry["min"], entry["max"])):
            fail(f"trigger {tid} has min above max")
        for field in ("requires_item", "requires_flag", "sets_flag"):
            if raw.get(field):
                entry[field] = need_identifier(raw[field], f"triggers[{index}].{field}")
        item = entry.get("requires_item")
        if item and not any(p["id"] == item and p["kind"] == "key" for p in pickups_out):
            fail(f"trigger {tid} requires missing key item {item}")
        if raw.get("message_key"):
            if raw["message_key"] not in strings_out:
                fail(f"trigger {tid} uses a missing string: {raw['message_key']}")
            entry["message_key"] = raw["message_key"]
        radius = raw.get("noise_radius", 0)
        if not is_num(radius) or not 0 <= radius <= 1000:
            fail(f"trigger {tid} noise_radius must be between 0 and 1000")
        entry["noise_radius"] = radius
        checkpoint = raw.get("checkpoint", False)
        if not isinstance(checkpoint, bool):
            fail(f"trigger {tid} checkpoint must be true or false")
        entry["checkpoint"] = checkpoint
        trigger_sound = raw.get("sound", "")
        if trigger_sound:
            if not isinstance(trigger_sound, str) or trigger_sound not in TRIGGER_SOUND_CUES:
                fail(f"trigger {tid} sound must be one of {', '.join(sorted(TRIGGER_SOUND_CUES))}")
            entry["sound"] = trigger_sound
        lines = raw.get("lines", [])
        if not isinstance(lines, list) or len(lines) > 16:
            fail(f"trigger {tid} lines must be an array with at most 16 entries")
        for line in lines:
            if not isinstance(line, str) or not line or line not in strings_out:
                fail(f"trigger {tid} has an invalid or missing story string: {line!r}")
        line_seconds = raw.get("line_seconds", 3.0)
        if not is_num(line_seconds) or not 0.5 <= line_seconds <= 12.0:
            fail(f"trigger {tid} line_seconds must be between 0.5 and 12")
        if lines:
            entry["lines"] = lines
            entry["line_seconds"] = round_out(line_seconds)
        triggers_out.append(entry)

    objectives_out = []
    for index, raw in enumerate(raw_objectives):
        if not isinstance(raw, dict) or raw.get("text_key") not in strings_out:
            fail(f"objectives[{index}].text_key must name a string")
        flag = need_identifier(raw.get("done_flag"), f"objectives[{index}].done_flag")
        objectives_out.append({"text_key": raw["text_key"], "done_flag": flag})
    raw_plan_notes = level.get("plan_notes", [])
    if not isinstance(raw_plan_notes, list) or len(raw_plan_notes) > 32:
        fail("plan_notes must be an array with at most 32 entries")
    plan_notes_out = []
    plan_note_flags = set()
    for index, raw in enumerate(raw_plan_notes):
        if not isinstance(raw, dict):
            fail(f"plan_notes[{index}] must be an object")
        flag = need_identifier(raw.get("flag"), f"plan_notes[{index}].flag")
        text_key = raw.get("text_key")
        if not isinstance(text_key, str) or text_key not in strings_out:
            fail(f"plan_notes[{index}].text_key must name a string")
        if flag in plan_note_flags:
            fail(f"duplicate plan note flag: {flag}")
        plan_note_flags.add(flag)
        plan_notes_out.append({"flag": flag, "text_key": text_key})

    raw_phones = level.get("phones", [])
    if not isinstance(raw_phones, list) or len(raw_phones) > 32:
        fail("phones must be an array with at most 32 entries")
    phones_out = []
    phone_ids = set()
    answer_flags = set()
    for index, raw in enumerate(raw_phones):
        if not isinstance(raw, dict):
            fail(f"phones[{index}] must be an object")
        phone_id = need_identifier(raw.get("id"), f"phones[{index}].id")
        answer_flag = need_identifier(raw.get("answer_flag"), f"phones[{index}].answer_flag")
        ring_flag = raw.get("ring_flag", "")
        if ring_flag:
            ring_flag = need_identifier(ring_flag, f"phones[{index}].ring_flag")
        lure = raw.get("lure", False)
        if not isinstance(lure, bool):
            fail(f"phones[{index}].lure must be true or false")
        if phone_id in phone_ids or answer_flag in answer_flags:
            fail(f"duplicate phone id or answer flag: {phone_id}")
        phone_ids.add(phone_id)
        answer_flags.add(answer_flag)
        phone_pos = need_vec3(raw.get("pos"), f"phones[{index}].pos")
        if phone_pos[1] < 0.0 or phone_pos[1] > ceiling_height + 1.0:
            fail(f"phones[{index}].pos.y must be between floor and ceiling + 1 m")
        room_rects = [room.get("rect") for room in level.get("rooms", [])
                      if isinstance(room, dict) and isinstance(room.get("rect"), list) and len(room["rect"]) == 4]
        if room_rects and not any(rect[0] - 0.25 <= phone_pos[0] <= rect[2] + 0.25 and
                                  rect[1] - 0.25 <= phone_pos[2] <= rect[3] + 0.25
                                  for rect in room_rects):
            fail(f"phones[{index}].pos must be inside an authored room")
        phones_out.append({"id": phone_id, "pos": [round_out(v) for v in phone_pos],
                           "ring_flag": ring_flag, "answer_flag": answer_flag, "lure": lure})

    validate_progression_graph(pickups_out, triggers_out, doors_out, objectives_out, draft_specs, phones_out, plan_notes_out)

    def cook_enemy(raw_enemy, prefix, enemy_id):
        if not isinstance(raw_enemy, dict):
            fail(f"{prefix} must be an object")
        archetype = raw_enemy.get("archetype", "stalker")
        if archetype not in ("stalker", "crawler", "heavy"):
            fail(f"{prefix}.archetype must be stalker, crawler or heavy")
        spawn = raw_enemy.get("spawn")
        if not isinstance(spawn, dict):
            fail(f"{prefix}.spawn must be an object")
        enemy_pos = need_vec3(spawn.get("pos"), f"{prefix}.spawn.pos")
        enemy_yaw = spawn.get("yaw_degrees", 0.0)
        if not is_num(enemy_yaw):
            fail(f"{prefix}.spawn.yaw_degrees must be a number")
        raw_patrol = raw_enemy.get("patrol")
        if not isinstance(raw_patrol, list) or not raw_patrol:
            fail(f"{prefix}.patrol must be a non-empty array")
        patrol_out = []
        for index, point in enumerate(raw_patrol):
            if not isinstance(point, dict):
                fail(f"{prefix}.patrol[{index}] must be an object")
            pos = point.get("pos")
            if not isinstance(pos, list) or len(pos) != 2 or not all(is_num(v) for v in pos):
                fail(f"{prefix}.patrol[{index}].pos must be [x, z]")
            wait = point.get("wait", 0.0)
            if not is_num(wait) or wait < 0.0:
                fail(f"{prefix}.patrol[{index}].wait must be a non-negative number")
            patrol_out.append({"pos": [round_out(v) for v in pos], "wait": round_out(wait)})
        wake_flag = raw_enemy.get("wake_flag", "")
        if wake_flag:
            wake_flag = need_identifier(wake_flag, f"{prefix}.wake_flag")
        tuning = raw_enemy.get("tuning", {})
        if not isinstance(tuning, dict) or not all(is_num(v) and 0 < v <= 1000 for v in tuning.values()):
            fail(f"{prefix}.tuning must be an object of positive numbers up to 1000")
        result = {
            "id": enemy_id,
            "archetype": archetype,
            "spawn": {"pos": [round_out(v) for v in enemy_pos],
                      "yaw_degrees": round_out(enemy_yaw)},
            "patrol": patrol_out,
        }
        if tuning:
            result["tuning"] = {key: round_out(value) for key, value in sorted(tuning.items())}
        if wake_flag:
            result["wake_flag"] = wake_flag
        return result

    enemy_out = None
    enemies_out = None
    raw_enemy = level.get("enemy")
    raw_enemies = level.get("enemies")
    if raw_enemy is not None and raw_enemies is not None:
        fail("define either enemy or enemies, not both")
    if raw_enemy is not None:
        enemy_out = cook_enemy(raw_enemy, "enemy", "enemy")
    elif raw_enemies is not None:
        if not isinstance(raw_enemies, list) or not 1 <= len(raw_enemies) <= 8:
            fail("enemies must be an array containing between 1 and 8 enemy definitions")
        enemies_out = []
        enemy_ids = set()
        for index, raw in enumerate(raw_enemies):
            if not isinstance(raw, dict):
                fail(f"enemies[{index}] must be an object")
            enemy_id = need_identifier(raw.get("id"), f"enemies[{index}].id")
            if enemy_id in enemy_ids:
                fail(f"duplicate enemy id: {enemy_id}")
            enemy_ids.add(enemy_id)
            enemies_out.append(cook_enemy(raw, f"enemies[{index}]", enemy_id))

    # Slot volumes must remain clear of other authored/gameplay geometry.
    draft_boxes = [draft["box"] for draft in draft_specs]
    active_enemy_defs = ([enemy_out] if enemy_out is not None else (enemies_out or []))
    for draft_index, draft_box in enumerate(draft_boxes):
        draft_id = draft_specs[draft_index]["id"]
        for other_index in range(draft_index):
            if aabb_overlaps(draft_box, draft_boxes[other_index]):
                fail(f"draft wall {draft_id} overlaps draft wall {draft_specs[other_index]['id']}")
        for collider in colliders:
            collider_box = tuple(collider["min"] + collider["max"])
            if aabb_overlaps(draft_box, collider_box):
                fail(f"draft wall {draft_id} overlaps collider {collider['id']}")
        for prop_id, prop_box in static_prop_boxes:
            if aabb_overlaps(draft_box, prop_box):
                fail(f"draft wall {draft_id} overlaps static prop {prop_id}")
        for door in door_meshes:
            swept_box = tuple(min(door["closed_pos"][axis], door["open_pos"][axis]) + door["min"][axis]
                              for axis in range(3)) + tuple(
                              max(door["closed_pos"][axis], door["open_pos"][axis]) + door["max"][axis]
                              for axis in range(3))
            if aabb_overlaps(draft_box, swept_box):
                fail(f"draft wall {draft_id} overlaps door sweep {door['id']}")
        for pickup in pickups_out:
            pos = pickup["pos"]
            pickup_box = tuple(pos[a] + pickup["bounds_min"][a] for a in range(3)) + tuple(
                         pos[a] + pickup["bounds_max"][a] for a in range(3))
            if aabb_overlaps(draft_box, pickup_box):
                fail(f"draft wall {draft_id} overlaps pickup {pickup['id']}")
        for nook in hiding_out:
            for point_name in ("pos", "hide_pos"):
                pos = nook[point_name]
                nook_box = tuple(pos[a] + nook["bounds_min"][a] for a in range(3)) + tuple(
                           pos[a] + nook["bounds_max"][a] for a in range(3))
                if aabb_overlaps(draft_box, nook_box):
                    fail(f"draft wall {draft_id} overlaps hiding spot {nook['id']} {point_name}")
        for exit_box in exits_out:
            if aabb_overlaps(draft_box, tuple(exit_box["min"] + exit_box["max"])):
                fail(f"draft wall {draft_id} overlaps exit {exit_box['id']}")
        player_box = (spawn_pos[0] - 0.3, spawn_pos[1], spawn_pos[2] - 0.3,
                      spawn_pos[0] + 0.3, spawn_pos[1] + 1.75, spawn_pos[2] + 0.3)
        if aabb_overlaps(draft_box, player_box):
            fail(f"draft wall {draft_id} overlaps player spawn")
        for enemy in active_enemy_defs:
            enemy_pos = enemy["spawn"]["pos"]
            enemy_box = (enemy_pos[0] - 0.3, enemy_pos[1], enemy_pos[2] - 0.3,
                         enemy_pos[0] + 0.3, enemy_pos[1] + 1.75, enemy_pos[2] + 0.3)
            if aabb_overlaps(draft_box, enemy_box):
                fail(f"draft wall {draft_id} overlaps enemy spawn {enemy['id']}")
            for patrol in enemy["patrol"]:
                px, pz = patrol["pos"]
                patrol_box = (px - 0.3, 0.0, pz - 0.3, px + 0.3, 1.75, pz + 0.3)
                if aabb_overlaps(draft_box, patrol_box):
                    fail(f"draft wall {draft_id} overlaps enemy patrol point {enemy['id']}")

    ambient_zones_out = []
    raw_ambient_zones = level.get("ambient_zones", [])
    if not isinstance(raw_ambient_zones, list) or len(raw_ambient_zones) > 8:
        fail("ambient_zones must be an array containing at most 8 entries")
    ambient_zone_ids = set()
    for index, raw in enumerate(raw_ambient_zones):
        context = f"ambient_zones[{index}]"
        if not isinstance(raw, dict):
            fail(f"{context} must be an object")
        zone_id = need_identifier(raw.get("id"), f"{context}.id")
        loop = need_identifier(raw.get("loop"), f"{context}.loop")
        if zone_id in ambient_zone_ids:
            fail(f"duplicate ambient zone id: {zone_id}")
        ambient_zone_ids.add(zone_id)
        if loop not in AMBIENT_LOOPS:
            fail(f"{context}.loop must be one of {', '.join(sorted(AMBIENT_LOOPS))}")
        zone_min = need_vec3(raw.get("min"), f"{context}.min")
        zone_max = need_vec3(raw.get("max"), f"{context}.max")
        if any(zone_max[axis] <= zone_min[axis] for axis in range(3)):
            fail(f"{context} bounds must have positive size on all axes")
        volume = raw.get("volume", 0.35)
        fade = raw.get("fade_distance", 2.0)
        if not is_num(volume) or not 0.0 <= volume <= 1.0:
            fail(f"{context}.volume must be between 0 and 1")
        if not is_num(fade) or not 0.1 <= fade <= 50.0:
            fail(f"{context}.fade_distance must be between 0.1 and 50")
        ambient_zones_out.append({
            "id": zone_id, "loop": loop,
            "min": [round_out(v) for v in zone_min],
            "max": [round_out(v) for v in zone_max],
            "volume": round_out(volume), "fade_distance": round_out(fade),
        })

    runtime_map = {
        "version": 1,
        "name": name,
        "title": title,
        "ambient": [round_out(v) for v in ambient],
        "spawn": {"pos": [round_out(v) for v in spawn_pos], "yaw_degrees": round_out(spawn_yaw)},
        "fog": {
            "color": [round_out(v) for v in fog_color],
            "start": round_out(fog_start),
            "end": round_out(fog_end),
        },
        "chunks": chunks_out,
        "colliders": colliders,
        "doors": doors_out,
        "line_stock": line_stock,
        "smudge_seconds": round_out(smudge_seconds),
        "plan_rooms": plan_rooms_out,
        "draft_walls": draft_walls_out,
        "pickups": pickups_out,
        "hiding_spots": hiding_out,
        "scares": scares_out,
        "footstep_zones": footstep_zones_out,
        "ambient_zones": ambient_zones_out,
        "lights": [
            {
                "pos": [round_out(v) for v in pos],
                "color": [round_out(v) for v in color],
                "radius": round_out(radius),
                "intensity": round_out(intensity),
            }
            for (pos, color, radius, intensity) in lights
        ],
        "views": views_out,
        "strings": strings_out,
        "triggers": triggers_out,
        "phones": phones_out,
        "plan_notes": plan_notes_out,
        "objectives": objectives_out,
        "exits": exits_out,
        **({"enemy": enemy_out} if enemy_out is not None else {}),
        **({"enemies": enemies_out} if enemies_out is not None else {}),
    }
    staged_map_path = os.path.join(staging_map_dir, "map.json")
    with open(staged_map_path, "w", encoding="utf-8", newline="\n") as handle:
        json.dump(runtime_map, handle, indent=2)
        handle.write("\n")
    replace_directory_transactionally(staging_map_dir, map_dir)
    map_path = os.path.join(map_dir, "map.json")
    print(f"cooked {name}: {len(chunks_out)} chunks, {len(colliders)} colliders, "
          f"{len(doors_out)} doors, {len(faces)} static faces -> {map_path} ({baker.rays} shadow rays)")
    print(f"shadow grid: {baker.shadow_grid.box_tests} candidate AABB tests, "
          f"{baker.shadow_grid.fallback_rays} brute-force fallbacks")
    if baker.shadow_grid.fallback_examples:
        print(f"shadow grid fallback examples: {baker.shadow_grid.fallback_examples[:2]}")


if __name__ == "__main__":
    main()
