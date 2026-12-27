#!/usr/bin/env python3
"""Check rendered view captures for the Gate 1 render rules.

Fails if a capture is near-black, shows raylib's magenta missing-texture colour,
or if a flashlight on/off pair looks the same. Standard library only.
"""
import argparse
import os
import shutil
import struct
import sys
import tempfile
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from check_screenshot import read_png  # noqa: E402

# Thresholds are on 8-bit sRGB bytes, computed from the linearised-luma-free
# values: dark scenes here average ~20-40, so 8 still catches black frames.
MIN_MEAN_LUMA = 8.0
MIN_LIT_FRACTION = 0.15        # world views: pixels with luma >= 10
MIN_UI_MEAN_LUMA = 6.0         # full-screen UI may deliberately dim the 3D scene
MIN_UI_LIT_FRACTION = 0.035    # fail UI keeps a mostly-black overlay by design
MAX_MAGENTA_FRACTION = 0.002   # pixels close to (255, 0, 255)
MIN_PAIR_DIFF_FRACTION = 0.03  # pixels changed by the flashlight
MIN_PAIR_MEAN_DIFF = 1.5       # mean |dr| + |dg| + |db|
PAIR_PIXEL_DIFF = 24           # |dr| + |dg| + |db| counts as changed


def is_magenta(r, g, b):
    return r >= 170 and b >= 170 and g <= 90 and abs(r - b) <= 80


def analyze(width, height, channels, rows):
    total = width * height
    luma_sum = 0.0
    lit = 0
    magenta = 0
    for row in rows:
        for x in range(0, width * channels, channels):
            r, g, b = row[x], row[x + 1], row[x + 2]
            luma = 0.2126 * r + 0.7152 * g + 0.0722 * b
            luma_sum += luma
            if luma >= 10.0:
                lit += 1
            if is_magenta(r, g, b):
                magenta += 1
    return {
        "width": width,
        "height": height,
        "mean_luma": luma_sum / total,
        "lit_fraction": lit / total,
        "magenta_fraction": magenta / total,
    }


def check_image(path, ui_view=False):
    """Return (errors, metrics) for one capture; UI-only views use dark-safe thresholds."""
    try:
        width, height, channels, rows = read_png(path)
        metrics = analyze(width, height, channels, rows)
    except (OSError, ValueError, zlib.error) as error:
        return [f"{path}: {error}"], None
    errors = []
    min_mean = MIN_UI_MEAN_LUMA if ui_view else MIN_MEAN_LUMA
    min_lit = MIN_UI_LIT_FRACTION if ui_view else MIN_LIT_FRACTION
    if metrics["mean_luma"] < min_mean:
        errors.append(f"{path}: near-black (mean luma {metrics['mean_luma']:.2f} < {min_mean:.2f})")
    if metrics["lit_fraction"] < min_lit:
        errors.append(
            f"{path}: near-black (lit pixels {metrics['lit_fraction'] * 100:.1f}% < {min_lit * 100:.0f}%)")
    metrics["ui_view"] = ui_view
    metrics["min_mean_luma"] = min_mean
    metrics["min_lit_fraction"] = min_lit
    if metrics["magenta_fraction"] > MAX_MAGENTA_FRACTION:
        errors.append(
            f"{path}: magenta missing-texture pixels {metrics['magenta_fraction'] * 100:.2f}% > "
            f"{MAX_MAGENTA_FRACTION * 100:.1f}%")
    return errors, metrics


def check_pair(on_path, off_path):
    """Return (errors, metrics) comparing a flashlight-on and flashlight-off capture."""
    try:
        w_on, h_on, ch_on, on_rows = read_png(on_path)
        w_off, h_off, ch_off, off_rows = read_png(off_path)
    except (OSError, ValueError, zlib.error) as error:
        return [f"pair {on_path} / {off_path}: {error}"], None
    if (w_on, h_on) != (w_off, h_off):
        return [f"pair {on_path} / {off_path}: sizes differ ({w_on}x{h_on} vs {w_off}x{h_off})"], None
    total = w_on * h_on
    changed = 0
    diff_sum = 0
    for y in range(h_on):
        on_row = on_rows[y]
        off_row = off_rows[y]
        for x in range(w_on):
            a = x * ch_on
            b = x * ch_off
            diff = (abs(on_row[a] - off_row[b])
                    + abs(on_row[a + 1] - off_row[b + 1])
                    + abs(on_row[a + 2] - off_row[b + 2]))
            diff_sum += diff
            if diff >= PAIR_PIXEL_DIFF:
                changed += 1
    metrics = {"diff_fraction": changed / total, "mean_diff": diff_sum / total}
    errors = []
    if metrics["diff_fraction"] < MIN_PAIR_DIFF_FRACTION or metrics["mean_diff"] < MIN_PAIR_MEAN_DIFF:
        errors.append(
            f"pair {on_path} / {off_path}: flashlight makes no clear difference "
            f"({metrics['diff_fraction'] * 100:.2f}% pixels changed, mean diff {metrics['mean_diff']:.2f})")
    return errors, metrics


def encode_png(width, height, pixel):
    """Minimal RGB PNG writer; `pixel(x, y)` returns (r, g, b)."""
    raw = bytearray()
    for y in range(height):
        raw.append(0)
        for x in range(width):
            raw.extend(pixel(x, y))

    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)

    return (b"\x89PNG\r\n\x1a\n"
            + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(bytes(raw)))
            + chunk(b"IEND", b""))


def write_png(path, width, height, pixel):
    with open(path, "wb") as handle:
        handle.write(encode_png(width, height, pixel))


def self_test():
    failures = 0

    def expect(condition, message):
        nonlocal failures
        if not condition:
            failures += 1
            print(f"self-test FAIL: {message}")

    root = tempfile.mkdtemp(prefix="sb_check_views_")
    try:
        width, height = 64, 32

        def textured(x, y):
            return (60 + x, 50 + (y % 4) * 8, 40 + (x + y) % 20)

        def bright_flashlight(x, y):
            # A cone-ish bright patch in the middle, dimmer at the edges.
            dx = (x - width / 2) / 6.0
            dy = (y - height / 2) / 4.0
            spot = max(0.0, 1.0 - (dx * dx + dy * dy) * 0.4)
            r, g, b = textured(x, y)
            return (min(255, int(r + 120 * spot)), min(255, int(g + 110 * spot)), min(255, int(b + 80 * spot)))

        good_a = os.path.join(root, "good_on.png")
        good_b = os.path.join(root, "good_off.png")
        black = os.path.join(root, "black.png")
        magenta = os.path.join(root, "magenta.png")
        write_png(good_a, width, height, bright_flashlight)
        write_png(good_b, width, height, textured)
        write_png(black, width, height, lambda x, y: (1, 2, 2))
        write_png(magenta, width, height, lambda x, y: (255, 0, 255) if (x + y) % 3 == 0 else textured(x, y))

        errors, _ = check_image(good_a)
        expect(errors == [], f"good image rejected: {errors}")
        errors, _ = check_image(good_b)
        expect(errors == [], f"good image without flashlight rejected: {errors}")
        errors, _ = check_image(black)
        expect(errors != [], "near-black image accepted")
        dark_ui = os.path.join(root, "dark_ui.png")
        write_png(dark_ui, width, height, lambda x, y: (3, 5, 5) if (x + y) % 13 else (85, 18, 18))
        errors, ui_metrics = check_image(dark_ui, ui_view=True)
        expect(errors == [], f"dark fail UI rejected by UI threshold: {errors}")
        expect(ui_metrics is not None and ui_metrics["lit_fraction"] < MIN_LIT_FRACTION,
               "dark UI self-test no longer exercises the per-class threshold")
        expect(ui_metrics is not None and ui_metrics["lit_fraction"] > MIN_UI_LIT_FRACTION,
               "dark UI fixture no longer exercises the accepted UI headroom")
        errors, _ = check_image(dark_ui, ui_view=False)
        expect(errors != [], "dark UI unexpectedly met world-view threshold")
        errors, _ = check_image(magenta)
        expect(errors != [], "magenta missing-texture image accepted")
        errors, _ = check_pair(good_a, good_b)
        expect(errors == [], f"real flashlight difference rejected: {errors}")
        errors, _ = check_pair(good_a, good_a)
        expect(errors != [], "identical flashlight pair accepted")
        errors, _ = check_pair(good_b, good_b)
        expect(errors != [], "identical dim flashlight pair accepted")
    finally:
        shutil.rmtree(root, ignore_errors=True)

    print("check_views self-test:", "OK" if failures == 0 else f"{failures} failed")
    return failures == 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs="*", help="captured view PNGs to check")
    parser.add_argument("--pair", nargs=2, action="append", default=[], metavar=("ON", "OFF"),
                        help="flashlight-on and flashlight-off captures that must differ")
    parser.add_argument("--ui-image", action="append", default=[], metavar="PNG",
                        help="mark a full-screen UI-only capture for its dark-scene-safe threshold")
    parser.add_argument("--self-test", action="store_true", help="check that the checker can fail")
    args = parser.parse_args()

    if args.self_test:
        return 0 if self_test() else 1
    if not args.images and not args.pair:
        parser.error("give at least one image or pair, or --self-test")

    errors = []
    ui_images = set(args.ui_image)
    unknown_ui_images = ui_images - set(args.images)
    if unknown_ui_images:
        parser.error("--ui-image must also be listed as a positional image: " + ", ".join(sorted(unknown_ui_images)))
    for path in args.images:
        is_ui = path in ui_images
        image_errors, metrics = check_image(path, ui_view=is_ui)
        errors.extend(image_errors)
        if metrics is not None:
            class_name = "UI" if is_ui else "world"
            print(f"{path}: class {class_name}, mean luma {metrics['mean_luma']:.2f}/min "
                  f"{metrics['min_mean_luma']:.2f}, lit {metrics['lit_fraction'] * 100:.1f}%/min "
                  f"{metrics['min_lit_fraction'] * 100:.1f}%, magenta {metrics['magenta_fraction'] * 100:.3f}%")
    for on_path, off_path in args.pair:
        pair_errors, metrics = check_pair(on_path, off_path)
        errors.extend(pair_errors)
        if metrics is not None:
            print(f"pair {on_path} / {off_path}: changed {metrics['diff_fraction'] * 100:.1f}%, "
                  f"mean diff {metrics['mean_diff']:.2f}")

    for error in errors:
        print(f"check_views: {error}")
    if errors:
        return 1
    print("check_views: OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
