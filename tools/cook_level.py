#!/usr/bin/env python3
"""Cook one levels_src/<name>.json into runtime map JSON and .cmesh meshes.

Python standard library only. Output is deterministic: no timestamps, stable
ordering, and explicit little-endian .cmesh writing. Geometry and collision come
from the same source, and the baker checks the cooked result for common errors.
"""
import argparse
import itertools
import json
import math
import os
import shutil
import struct
import sys

GRID = 0.5
EPS = 1e-7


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
    return isinstance(value, (int, float)) and not isinstance(value, bool) and math.isfinite(value)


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


def exact_exists(root, relpath):
    """Return the real path if every path component exists with exact case."""
    current = root
    for part in relpath.split("/"):
        try:
            names = os.listdir(current)
        except OSError:
            return None
        if part not in names:
            return None
        current = os.path.join(current, part)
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


def ray_hits_segment(origin, direction, boxes):
    """True if the segment origin -> origin+direction is blocked by any box."""
    ox, oy, oz = origin
    dx, dy, dz = direction
    # Segment bounding box cheap rejection.
    sx0, sx1 = sorted((ox, ox + dx))
    sy0, sy1 = sorted((oy, oy + dy))
    sz0, sz1 = sorted((oz, oz + dz))
    for bmin, bmax in boxes:
        if bmax[0] < sx0 or bmin[0] > sx1:
            continue
        if bmax[1] < sy0 or bmin[1] > sy1:
            continue
        if bmax[2] < sz0 or bmin[2] > sz1:
            continue
        tmin, tmax = 0.0, 1.0
        hit = True
        for axis, o, d in ((0, ox, dx), (1, oy, dy), (2, oz, dz)):
            lo, hi = bmin[axis], bmax[axis]
            if abs(d) < 1e-12:
                if o < lo or o > hi:
                    hit = False
                    break
                continue
            inv = 1.0 / d
            t1 = (lo - o) * inv
            t2 = (hi - o) * inv
            if t1 > t2:
                t1, t2 = t2, t1
            if t1 > tmin:
                tmin = t1
            if t2 < tmax:
                tmax = t2
            if tmin > tmax:
                hit = False
                break
        if hit and tmin < 1.0 - 1e-4 and tmax > 1e-4:
            return True
    return False


class Baker:
    def __init__(self, ambient, lights, boxes):
        self.ambient = ambient
        self.lights = lights
        self.boxes = boxes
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
            if ray_hits_segment(origin, delta, self.boxes):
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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--level", required=True, help="levels_src/<name>.json")
    parser.add_argument("--out", required=True, help="assets output directory")
    args = parser.parse_args()

    try:
        with open(args.level, "r", encoding="utf-8") as handle:
            level = json.load(handle)
    except (OSError, json.JSONDecodeError) as error:
        fail(f"could not read {args.level}: {error}")
    if not isinstance(level, dict):
        fail("level root must be an object")
    if level.get("version") != 1:
        fail("unsupported level version")
    name = need_str(level.get("name"), "name")
    title = level.get("title", "")
    if not isinstance(title, str):
        fail("title must be a string")
    if level.get("grid") != GRID:
        fail(f"grid must be {GRID}")
    ceiling_height = float(level.get("ceiling_height", 0.0))
    if not is_num(ceiling_height) or ceiling_height <= 0:
        fail("ceiling_height must be positive")
    hk = on_grid(ceiling_height, "ceiling_height")
    if abs(hk * GRID - ceiling_height) > 1e-6:
        fail("ceiling_height must be a multiple of grid")
    chunk_size = float(level.get("chunk_size", 4.0))
    if not is_num(chunk_size) or chunk_size <= 0:
        fail("chunk_size must be positive")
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
        if not isinstance(material, str) or not material:
            fail(f"{what} must be a non-empty material name")
        path = os.path.join(textures_dir, material + ".png")
        if exact_exists(textures_dir, material + ".png") is None:
            fail(f"missing material texture for {what}: {path}")
        unknown_materials.add(material)

    for index, raw in enumerate(level.get("rooms", [])):
        if not isinstance(raw, dict):
            fail(f"rooms[{index}] must be an object")
        rid = need_str(raw.get("id"), f"rooms[{index}].id")
        if not isinstance(raw.get("rect"), list) or len(raw["rect"]) != 4 or not all(is_num(v) for v in raw["rect"]):
            fail(f"rooms[{index}].rect must be [x0, z0, x1, z1]")
        x0, z0, x1, z1 = (float(v) for v in raw["rect"])
        ix0 = on_grid(x0, f"rooms[{index}].rect[0]")
        iz0 = on_grid(z0, f"rooms[{index}].rect[1]")
        ix1 = on_grid(x1, f"rooms[{index}].rect[2]")
        iz1 = on_grid(z1, f"rooms[{index}].rect[3]")
        if ix1 <= ix0 or iz1 <= iz0:
            fail(f"rooms[{index}].rect is empty")
        floor = need_str(raw.get("floor"), f"rooms[{index}].floor")
        wall = need_str(raw.get("wall"), f"rooms[{index}].wall")
        ceiling = need_str(raw.get("ceiling"), f"rooms[{index}].ceiling")
        check_material(floor, f"rooms[{index}].floor")
        check_material(wall, f"rooms[{index}].wall")
        check_material(ceiling, f"rooms[{index}].ceiling")
        room = {
            "id": rid, "ix0": ix0, "iz0": iz0, "ix1": ix1, "iz1": iz1,
            "floor": floor, "wall": wall, "ceiling": ceiling,
        }
        for ix in range(ix0, ix1):
            for iz in range(iz0, iz1):
                if (ix, iz) in room_cells:
                    fail(f"rooms overlap at cell ({ix}, {iz})")
                room_cells[(ix, iz)] = room
        rooms.append(room)
    if not rooms:
        fail("level needs at least one room")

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
        oid = need_str(raw.get("id"), f"openings[{index}].id")
        lo = need_vec2(raw.get("min"), f"openings[{index}].min")
        hi = need_vec2(raw.get("max"), f"openings[{index}].max")
        ix0 = on_grid(lo[0], f"openings[{index}].min[0]")
        iz0 = on_grid(lo[1], f"openings[{index}].min[1]")
        ix1 = on_grid(hi[0], f"openings[{index}].max[0]")
        iz1 = on_grid(hi[1], f"openings[{index}].max[1]")
        if ix1 <= ix0 or iz1 <= iz0:
            fail(f"openings[{index}] is empty")
        height = float(raw.get("height", ceiling_height))
        if not is_num(height) or height <= 0 or height > ceiling_height + 1e-9:
            fail(f"openings[{index}].height is out of range")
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

    # ---- lights ----
    lights = []
    for index, raw in enumerate(level.get("lights", [])):
        if not isinstance(raw, dict):
            fail(f"lights[{index}] must be an object")
        pos = need_vec3(raw.get("pos"), f"lights[{index}].pos")
        color = need_vec3(raw.get("color"), f"lights[{index}].color")
        if any(c < 0 for c in color):
            fail(f"lights[{index}].color must not be negative")
        radius = float(raw.get("radius", 0.0))
        intensity = float(raw.get("intensity", 0.0))
        if not is_num(radius) or radius <= 0 or not is_num(intensity) or intensity < 0:
            fail(f"lights[{index}] has an invalid radius or intensity")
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

    # ---- props ----
    prop_boxes = []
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
        pid = need_str(raw.get("id"), f"props[{index}].id")
        lo = need_vec3(raw.get("min"), f"props[{index}].min")
        hi = need_vec3(raw.get("max"), f"props[{index}].max")
        if any(lo[a] >= hi[a] for a in range(3)):
            fail(f"prop {pid} has empty bounds")
        material = need_str(raw.get("material"), f"props[{index}].material")
        check_material(material, f"props[{index}].material")
        collide = need_bool(raw.get("collide", True), f"props[{index}].collide")
        box = (lo[0], lo[1], lo[2], hi[0], hi[1], hi[2])
        prop_boxes.append(box)
        add_box_faces(faces, box, material,
                      keep_face=lambda point, normal: point_in_air(point), lattice=False)
        if collide:
            collide_box("prop_" + pid, box, "prop")

    # ---- spawn and fog ----
    spawn_raw = level.get("spawn")
    if not isinstance(spawn_raw, dict):
        fail("spawn must be an object")
    spawn_pos = need_vec3(spawn_raw.get("pos"), "spawn.pos")
    spawn_yaw = float(spawn_raw.get("yaw_degrees", 0.0))
    if not is_num(spawn_yaw):
        fail("spawn.yaw_degrees must be a finite number")
    spawn_cell = (math.floor(spawn_pos[0] / GRID), math.floor(spawn_pos[2] / GRID))
    if spawn_cell not in room_cells:
        fail("spawn is not inside a room")
    fog_raw = level.get("fog")
    if not isinstance(fog_raw, dict):
        fail("fog must be an object")
    fog_color = need_vec3(fog_raw.get("color"), "fog.color")
    fog_start = float(fog_raw.get("start", 0.0))
    fog_end = float(fog_raw.get("end", 0.0))
    if not is_num(fog_start) or not is_num(fog_end) or fog_start < 0 or fog_end <= fog_start:
        fail("fog.start/end are invalid")

    # ---- doorways and doors ----
    door_meshes = []
    for index, raw in enumerate(level.get("doors", [])):
        if not isinstance(raw, dict):
            fail(f"doors[{index}] must be an object")
        did = need_str(raw.get("id"), f"doors[{index}].id")
        closed_pos = need_vec3(raw.get("closed_pos"), f"doors[{index}].closed_pos")
        open_pos = need_vec3(raw.get("open_pos"), f"doors[{index}].open_pos")
        size = need_vec3(raw.get("size"), f"doors[{index}].size")
        if size[0] <= 0 or size[1] <= 0 or size[2] <= 0:
            fail(f"door {did} size must be positive")
        speed = float(raw.get("speed", 0.0))
        if not is_num(speed) or speed <= 0:
            fail(f"door {did} speed must be positive")
        material = need_str(raw.get("material"), f"doors[{index}].material")
        check_material(material, f"doors[{index}].material")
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
        door_meshes.append({
            "id": did,
            "min": local_min,
            "max": local_max,
            "material": material,
            "closed_pos": closed_pos,
            "open_pos": open_pos,
            "speed": speed,
            "probe": v_add(closed_pos, (0.0, size[1] * 0.5, 0.0)),
        })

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

    shutil.rmtree(map_dir, ignore_errors=True)
    os.makedirs(map_dir, exist_ok=True)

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
                for corner in face["corners"]:
                    light = baker.shade(corner, face["normal"], face["center"])
                    colors.append(encode_color(light))
                    uvs.append(face_uv(corner, face["normal"]))
                builder = builders[-1]
                if len(builder.vertices) + 4 > 65535:
                    builder = CmeshBuilder()
                    builders.append(builder)
                builder.add_quad(face["corners"], face["normal"], uvs, colors)
            for part_index, builder in enumerate(builders):
                suffix = f"_p{part_index + 1}" if len(builders) > 1 else ""
                mesh_rel = f"{map_dir_rel}/chunk_{cix}_{ciz}_{material}{suffix}.cmesh"
                with open(os.path.join(out_dir, mesh_rel), "wb") as handle:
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
        with open(os.path.join(out_dir, mesh_rel), "wb") as handle:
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
        yaw = float(raw.get("yaw", 0.0))
        pitch = float(raw.get("pitch", 0.0))
        if not is_num(yaw) or not is_num(pitch):
            fail(f"views[{index}] has an invalid angle")
        flashlight = need_bool(raw.get("flashlight", False), f"views[{index}].flashlight")
        ui = raw.get("ui", "none")
        if ui not in ("none", "menu", "overlay"):
            fail(f"views[{index}].ui must be none, menu or overlay")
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

    # ---- UI strings (text lives in data, not code) ----
    strings_out = {}
    raw_strings = level.get("strings", {})
    if not isinstance(raw_strings, dict):
        fail("strings must be an object")
    for key, value in raw_strings.items():
        if not isinstance(key, str) or not key:
            fail("strings keys must be non-empty strings")
        if not isinstance(value, str):
            fail(f"strings[{key!r}] must be a string")
        strings_out[key] = value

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
    }
    map_path = os.path.join(map_dir, "map.json")
    with open(map_path, "w", encoding="utf-8", newline="\n") as handle:
        json.dump(runtime_map, handle, indent=2)
        handle.write("\n")
    print(f"cooked {name}: {len(chunks_out)} chunks, {len(colliders)} colliders, "
          f"{len(doors_out)} doors, {len(faces)} static faces -> {map_path} ({baker.rays} shadow rays)")


if __name__ == "__main__":
    main()
