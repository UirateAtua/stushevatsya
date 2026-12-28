#!/usr/bin/env python3
"""Generate the 64x64 procedural material textures (Python standard library only).

Every texture is deterministic, tileable, dark and muted, and has no baked
directional light. Run with --out <dir>; files are written as 8-bit RGB PNGs.
"""
import argparse
import math
import os
import random
import struct
import zlib

SIZE = 64


def clamp_byte(value):
    return max(0, min(255, int(round(value))))


def write_png(path, rows):
    width, height = SIZE, SIZE
    raw = bytearray()
    for row in rows:
        raw.append(0)  # filter type: none
        for r, g, b in row:
            raw.extend((clamp_byte(r), clamp_byte(g), clamp_byte(b)))

    def chunk(kind, data):
        body = kind + data
        return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)

    header = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    blob = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b"")
    with open(path, "wb") as handle:
        handle.write(blob)


class Noise:
    """Tileable value noise grids on [0, 1) sampled with wrap."""

    def __init__(self, seed):
        self.grids = {}
        for cells in (4, 8, 16, 32):
            rng = random.Random(seed * 1009 + cells)
            self.grids[cells] = [[rng.random() for _ in range(cells)] for _ in range(cells)]

    def sample(self, x, y, cells, px=SIZE, py=SIZE):
        grid = self.grids[cells]
        u = x * cells / px
        v = y * cells / py
        x0 = int(math.floor(u)) % cells
        y0 = int(math.floor(v)) % cells
        x1 = (x0 + 1) % cells
        y1 = (y0 + 1) % cells
        tx = u - math.floor(u)
        ty = v - math.floor(v)
        tx = tx * tx * (3.0 - 2.0 * tx)
        ty = ty * ty * (3.0 - 2.0 * ty)
        a = grid[y0][x0] * (1.0 - tx) + grid[y0][x1] * tx
        b = grid[y1][x0] * (1.0 - tx) + grid[y1][x1] * tx
        return a * (1.0 - ty) + b * ty

    def fbm(self, x, y, weights=(0.5, 0.3, 0.15, 0.05), cells=(4, 8, 16, 32)):
        total = 0.0
        norm = 0.0
        for weight, cell in zip(weights, cells):
            total += weight * self.sample(x, y, cell)
            norm += weight
        return total / norm


def make_stained_concrete():
    n = Noise(11)
    fine = Noise(12)
    rows = []
    for y in range(SIZE):
        row = []
        for x in range(SIZE):
            broad = n.fbm(x, y, (0.55, 0.3, 0.15), (4, 8, 16))
            grit = fine.sample(x, y, 32) - 0.5
            stain = max(0.0, n.fbm(x, y, (0.7, 0.3), (4, 8)) - 0.56) * 2.6
            value = 66.0 + (broad - 0.5) * 46.0 + grit * 15.0 - stain * 26.0
            row.append((value + 4.0, value + 2.0, value - 3.0))
        rows.append(row)
    return rows


def make_dirty_tile():
    n = Noise(21)
    rows = []
    tile_deltas = [[random.Random(100 + ty * 8 + tx).uniform(-9.0, 9.0) for tx in range(4)] for ty in range(4)]
    for y in range(SIZE):
        row = []
        for x in range(SIZE):
            lx, ly = x % 16, y % 16
            tx, ty = x // 16, y // 16
            if lx == 0 or ly == 0:
                base = (34.0, 37.0, 32.0)
                speck = (n.sample(x, y, 32) - 0.5) * 8.0
                row.append((base[0] + speck, base[1] + speck, base[2] + speck))
                continue
            edge = min(lx, 16 - lx, ly, 16 - ly)
            edge_dirt = max(0.0, 1.0 - edge / 3.0) * 0.65
            mottle = (n.fbm(x, y, (0.6, 0.4), (8, 16)) - 0.5) * 24.0
            stain = max(0.0, n.fbm(x, y, (0.6, 0.4), (4, 8)) - 0.58) * 160.0
            base_r = 112.0 + tile_deltas[ty][tx] + mottle
            base_g = 121.0 + tile_deltas[ty][tx] + mottle
            base_b = 110.0 + tile_deltas[ty][tx] * 0.8 + mottle
            dirt = edge_dirt * 44.0 + stain * 0.45
            # a few chipped tile corners
            chip = ((tx * 7 + ty * 5) % 5 == 0) and edge == 1 and (lx + ly) % 3 != 0
            if chip:
                dirt += 42.0
            row.append((base_r - dirt, base_g - dirt * 1.05, base_b - dirt * 0.9))
        rows.append(row)
    return rows


def make_painted_metal():
    n = Noise(31)
    rows = []
    for y in range(SIZE):
        row = []
        for x in range(SIZE):
            broad = n.fbm(x, y, (0.6, 0.4), (4, 8)) - 0.5
            streak = n.sample(x // 2, y, 32, px=32) - 0.5
            speck = n.sample(x, y, 32) - 0.5
            base_r = 56.0 + broad * 28.0 + streak * 10.0 + speck * 6.0
            base_g = 84.0 + broad * 30.0 + streak * 12.0 + speck * 6.0
            base_b = 78.0 + broad * 26.0 + streak * 10.0 + speck * 6.0
            row.append([base_r, base_g, base_b])
        rows.append(row)

    rng = random.Random(301)
    # Thin scratches, wrapped across the tile edge.
    for _ in range(14):
        x0 = rng.randrange(SIZE)
        y0 = rng.randrange(SIZE)
        length = rng.randint(4, 13)
        horizontal = rng.random() < 0.65
        shade = rng.uniform(10.0, 24.0)
        for step in range(length):
            x = (x0 + step) % SIZE if horizontal else (x0 + (step // 4)) % SIZE
            y = y0 if horizontal else (y0 + step) % SIZE
            pixel = rows[y][x]
            pixel[0] += shade
            pixel[1] += shade * 1.05
            pixel[2] += shade
    # Paint chips showing dark rust.
    for _ in range(10):
        cx = rng.randrange(SIZE)
        cy = rng.randrange(SIZE)
        radius = rng.randint(1, 2)
        for dy in range(-radius, radius + 1):
            for dx in range(-radius, radius + 1):
                if dx * dx + dy * dy <= radius * radius:
                    x = (cx + dx) % SIZE
                    y = (cy + dy) % SIZE
                    rows[y][x] = [74.0, 46.0, 30.0]
    # Rivets on a 32 px pattern, flat value (no highlight direction).
    for cy in (16, 48):
        for cx in (16, 48):
            for dy in range(-3, 4):
                for dx in range(-3, 4):
                    dist = dx * dx + dy * dy
                    if dist <= 6:
                        x = (cx + dx) % SIZE
                        y = (cy + dy) % SIZE
                        if dist >= 4:
                            rows[y][x] = [38.0, 54.0, 50.0]
                        else:
                            rows[y][x] = [64.0, 90.0, 84.0]
    return [[tuple(pixel) for pixel in row] for row in rows]


def make_rust():
    n = Noise(41)
    rows = []
    for y in range(SIZE):
        row = []
        for x in range(SIZE):
            patch = n.fbm(x, y, (0.55, 0.3, 0.15), (4, 8, 16))
            grain = n.sample(x, y, 32) - 0.5
            dark = 46.0 + patch * 38.0
            ochre = 104.0 + (patch - 0.5) * 52.0
            r = dark + (ochre - dark) * max(0.0, patch - 0.35) * 1.3 + grain * 16.0
            g = dark * 0.56 + (ochre * 0.62 - dark * 0.56) * max(0.0, patch - 0.35) * 1.3 + grain * 9.0
            b = dark * 0.34 + (ochre * 0.28 - dark * 0.34) * max(0.0, patch - 0.35) * 1.3 + grain * 5.0
            row.append((r, g, b))
        rows.append(row)
    return rows


def make_dark_wood():
    n = Noise(51)
    rows = []
    grain_phase = Noise(52)
    for y in range(SIZE):
        row = []
        for x in range(SIZE):
            plank = x // 16
            lx = x % 16
            if lx == 0:
                row.append((28.0, 20.0, 15.0))
                continue
            drift = (grain_phase.sample(x // 2, y, 8) - 0.5) * 7.0
            wave = math.sin((x * 0.8 + y * 0.11 + plank * 3.1 + drift) * 1.2)
            wave2 = math.sin((x * 1.9 + y * 0.07 + plank) * 0.9)
            fine = n.sample(x, y, 32) - 0.5
            value = 46.0 + plank * 2.0 + wave * 5.0 + wave2 * 3.0 + (n.sample(x, y, 8) - 0.5) * 18.0 + fine * 8.0
            row.append((value + 12.0, value + 2.0, value - 7.0))
        rows.append(row)
    return rows


def make_ceiling_panel():
    n = Noise(61)
    rows = []
    panel_delta = [[random.Random(200 + ty * 4 + tx).uniform(-8.0, 8.0) for tx in range(2)] for ty in range(2)]
    for y in range(SIZE):
        row = []
        for x in range(SIZE):
            lx, ly = x % 32, y % 32
            tx, ty = x // 32, y // 32
            if lx == 0 or ly == 0:
                speck = (n.sample(x, y, 32) - 0.5) * 6.0
                row.append((34.0 + speck, 35.0 + speck, 31.0 + speck))
                continue
            edge = min(lx, 32 - lx, ly, 32 - ly)
            edge_dirt = max(0.0, 1.0 - edge / 4.0) * 0.5
            mottle = (n.fbm(x, y, (0.6, 0.4), (8, 16)) - 0.5) * 20.0
            stain = max(0.0, n.fbm(x, y, (0.7, 0.3), (4, 8)) - 0.57) * 120.0
            pinhole = 1.0 if n.sample(x, y, 32) > 0.87 else 0.0
            base = 104.0 + panel_delta[ty][tx] + mottle
            dirt = edge_dirt * 30.0 + stain * 0.5 + pinhole * 20.0
            row.append((base + 4.0 - dirt, base + 2.0 - dirt, base - 9.0 - dirt * 0.8))
        rows.append(row)
    return rows


def make_grime():
    n = Noise(71)
    rows = []
    for y in range(SIZE):
        row = []
        for x in range(SIZE):
            broad = n.fbm(x, y, (0.55, 0.3, 0.15), (4, 8, 16))
            streak = n.sample(x, y // 3, 16, py=16) - 0.5
            speck = n.sample(x, y, 32) - 0.5
            r = 40.0 + broad * 22.0 + streak * 10.0 + speck * 8.0
            g = 48.0 + broad * 24.0 + streak * 9.0 + speck * 8.0
            b = 34.0 + broad * 16.0 + streak * 7.0 + speck * 6.0
            row.append((r, g, b))
        rows.append(row)
    return rows


def make_faded_enamel():
    n = Noise(81)
    fine = Noise(82)
    rows = []
    for y in range(SIZE):
        row = []
        for x in range(SIZE):
            broad = n.fbm(x, y, (0.65, 0.35), (4, 8))
            grit = fine.sample(x, y, 32) - 0.5
            edge = min(x % 16, 16 - (x % 16), y % 16, 16 - (y % 16))
            wear = max(0.0, 0.52 - broad) * 55.0
            chips = 1.0 if n.sample(x, y, 32) > 0.91 else 0.0
            value = (93.0 + (broad - 0.5) * 24.0 + grit * 9.0 - wear - chips * 24.0)
            if edge <= 1:
                value -= 4.0
            row.append((value * 0.92, value * 1.08, value * 0.98))
        rows.append(row)
    return rows


def make_warning_yellow():
    n = Noise(91)
    rows = []
    for y in range(SIZE):
        row = []
        for x in range(SIZE):
            stripe = ((x + y // 2) // 10) % 2 == 0
            grain = (n.fbm(x, y, (0.6, 0.4), (8, 16)) - 0.5) * 18.0
            if stripe:
                base = 104.0 + grain
                row.append((base, base * 0.78, base * 0.30))
            else:
                base = 24.0 + grain * 0.35
                row.append((base, base * 0.95, base * 0.82))
        rows.append(row)
    return rows


def make_sterile_linen():
    n = Noise(101)
    rows = []
    for y in range(SIZE):
        row = []
        for x in range(SIZE):
            weave = 3.5 * math.sin(2.0 * math.pi * x / 3.0) + 2.5 * math.sin(2.0 * math.pi * y / 4.0)
            mottle = (n.fbm(x, y, (0.55, 0.3, 0.15), (4, 8, 16)) - 0.5) * 20.0
            stain = max(0.0, n.fbm(x, y, (0.7, 0.3), (4, 8)) - 0.61) * 38.0
            value = 81.0 + weave + mottle - stain
            row.append((value * 0.88, value * 0.94, value * 0.82))
        rows.append(row)
    return rows


def make_rubber():
    n = Noise(111)
    rows = []
    for y in range(SIZE):
        row = []
        for x in range(SIZE):
            rib = 5.0 if y % 8 in (0, 1) else -2.0
            grit = (n.sample(x, y, 32) - 0.5) * 11.0
            broad = (n.fbm(x, y, (0.6, 0.4), (4, 8)) - 0.5) * 12.0
            value = 29.0 + rib + grit + broad
            row.append((value * 0.88, value * 0.94, value))
        rows.append(row)
    return rows


def make_monitor_glass():
    n = Noise(121)
    rows = []
    for y in range(SIZE):
        row = []
        for x in range(SIZE):
            scan = 3.0 if y % 4 == 0 else 0.0
            speck = (n.sample(x, y, 32) - 0.5) * 4.0
            glow = 4.0 * math.exp(-((y - 28.0) / 18.0) ** 2)
            row.append((9.0 + speck + scan, 23.0 + speck + scan + glow,
                        25.0 + speck + scan + glow))
        rows.append(row)
    return rows


def make_wilted_foliage():
    n = Noise(131)
    fine = Noise(132)
    rows = []
    for y in range(SIZE):
        row = []
        for x in range(SIZE):
            broad = n.fbm(x, y, (0.55, 0.30, 0.15), (4, 8, 16))
            grain = fine.sample(x, y, 32) - 0.5
            dry = max(0.0, broad - 0.66) * 34.0
            shade = (broad - 0.5) * 24.0 + grain * 9.0
            row.append((31.0 + shade + dry * 0.35,
                        43.0 + shade - dry * 0.15,
                        27.0 + shade * 0.72 - dry * 0.12))
        rows.append(row)
    return rows


def make_paper():
    n = Noise(141)
    fine = Noise(142)
    rows = []
    for y in range(SIZE):
        row = []
        for x in range(SIZE):
            # Aged sheet: faint horizontal rules, fibre grain and damp spots.
            rule = 2.2 if y % 12 == 0 else 0.0
            fibre = (fine.sample(x, y, 32) - 0.5) * 7.0
            broad = (n.fbm(x, y, (0.5, 0.28), (4, 8)) - 0.5) * 9.0
            damp = max(0.0, n.fbm(x, y, (0.65, 0.35), (4, 8)) - 0.68) * 26.0
            value = 186.0 + rule * 0.4 + fibre + broad - damp
            row.append((value * 0.97, value * 0.94, value * 0.78))
        rows.append(row)
    return rows


def make_worn_cloth():
    """Tileable, coarse workwear weave with worn directional fibres."""
    broad = Noise(151)
    fine = Noise(152)
    rows = []
    for y in range(SIZE):
        row = []
        for x in range(SIZE):
            warp = 3.2 if x % 4 == 0 else (-1.0 if x % 4 == 1 else 0.0)
            weft = 2.4 if y % 4 == 0 else (-0.8 if y % 4 == 1 else 0.0)
            mottle = (broad.fbm(x, y, (0.65, 0.35), (4, 8)) - 0.5) * 17.0
            fibre = (fine.sample(x, y, 32) - 0.5) * 9.0
            abrasion = max(0.0, broad.fbm(x, y, (0.7, 0.3), (4, 8)) - 0.70) * 22.0
            value = 48.0 + warp + weft + mottle + fibre - abrasion
            row.append((value * 0.94, value * 1.02, value * 0.86))
        rows.append(row)
    return rows


def make_pale_skin():
    """Desaturated, sickly skin tone; low-contrast mottle, no baked highlights."""
    broad = Noise(161)
    fine = Noise(162)
    rows = []
    for y in range(SIZE):
        row = []
        for x in range(SIZE):
            mottle = (broad.fbm(x, y, (0.55, 0.30, 0.15), (4, 8, 16)) - 0.5) * 15.0
            pore = (fine.sample(x, y, 32) - 0.5) * 5.0
            cool = math.sin((x * 0.7 + y * 0.19) * 0.22) * 1.8
            value = 83.0 + mottle + pore
            row.append((value * 1.02 + 1.0, value * 0.91 + cool, value * 0.82 + cool * 1.3))
        rows.append(row)
    return rows


def make_scuffed_leather():
    """Dark work-boot leather with wrapped grain, scuffs and tiny scratches."""
    broad = Noise(171)
    fine = Noise(172)
    rows = []
    for y in range(SIZE):
        row = []
        for x in range(SIZE):
            grain = broad.fbm(x, y, (0.55, 0.30, 0.15), (4, 8, 16))
            scratches = fine.sample(x, y, 32) - 0.5
            crease = math.sin((y * 0.28 + math.sin(x * 0.11) * 1.7) * 2.0) * 2.2
            worn = max(0.0, grain - 0.64) * 28.0
            value = 37.0 + (grain - 0.5) * 20.0 + scratches * 7.0 + crease + worn
            row.append((value * 1.22, value * 0.91, value * 0.70))
        rows.append(row)
    return rows


def make_medical_plastic():
    """Aged grey-green moulded plastic with dirt in seams and subtle scratches."""
    broad = Noise(181)
    fine = Noise(182)
    rows = []
    for y in range(SIZE):
        row = []
        for x in range(SIZE):
            edge = min(x % 16, 16 - x % 16, y % 16, 16 - y % 16)
            dirt = max(0.0, 1.0 - edge / 3.0) * 8.0
            mottle = (broad.fbm(x, y, (0.6, 0.4), (4, 8)) - 0.5) * 17.0
            scratch = (fine.sample(x, y, 32) - 0.5) * 5.0
            chip = 13.0 if broad.sample(x, y, 16) > 0.90 else 0.0
            value = 91.0 + mottle + scratch - dirt - chip
            row.append((value * 0.96, value * 1.02, value * 0.89))
        rows.append(row)
    return rows


TEXTURES = {
    "stained_concrete": make_stained_concrete,
    "dirty_tile": make_dirty_tile,
    "painted_metal": make_painted_metal,
    "rust": make_rust,
    "dark_wood": make_dark_wood,
    "ceiling_panel": make_ceiling_panel,
    "grime": make_grime,
    "faded_enamel": make_faded_enamel,
    "warning_yellow": make_warning_yellow,
    "sterile_linen": make_sterile_linen,
    "rubber": make_rubber,
    "monitor_glass": make_monitor_glass,
    "wilted_foliage": make_wilted_foliage,
    "paper": make_paper,
    "worn_cloth": make_worn_cloth,
    "pale_skin": make_pale_skin,
    "scuffed_leather": make_scuffed_leather,
    "medical_plastic": make_medical_plastic,
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", default="assets/textures", help="output directory")
    args = parser.parse_args()
    os.makedirs(args.out, exist_ok=True)
    for name in sorted(TEXTURES):
        rows = TEXTURES[name]()
        write_png(os.path.join(args.out, name + ".png"), rows)
        print(f"wrote {os.path.join(args.out, name + '.png')}")


if __name__ == "__main__":
    main()
