# SIGNAL BELOW: agent rules

Read `docs/SPEC.md` in full before changing code. It is the design contract; if this
summary and the spec disagree, the spec wins.

## Current state
M2 enemy/noise/fail gameplay, M3 key/inventory puzzle, and M4 AI polish plus versioned
single-slot save/load are implemented. M5 content/art work is implemented: three
ordered storage/treatment environmental scares, room-specific materials and props, a
Blender `SBMESH` source-import path, and the configurable CRT post pass (curvature,
edge chromatic separation, scanlines and an RGB phosphor grille). The CRT coefficients
now make the default 0.30 visibly distinguishable from 0.00 while keeping 0.00 as a
clean pass. All UI text uses the built-in bitmap font at integer sizes (10 px body,
20 px headings) and integer spacing so glyphs stay crisp, with height-responsive
menu/settings/controls layout that fits both 240 px (720p/4:3) and 216 px (1080p)
internal heights without overlapping rows. Held left/right on Settings rows repeats
value changes in raylib-free `MenuState`/`MenuInput` after a 0.35 s delay at 0.07 s
intervals. Scare order and pulse state persist in saves and are covered by the map
compatibility signature. Keep gameplay ownership and save parsing raylib-free in
`game_core`, preserve seeded determinism, and load saves transactionally against the
current map. Gamepad support is deferred and must not be added unless the user requests
it separately. The Round-2 repository audit backlog has been remediated: preserve
locked-door/inventory invariants, pending scare latches, JSON depth bounds, unique
atomic-write temp files, the canonical sound catalog, the bounded shadow-grid cook path
and the explicit UI render-threshold class. Keep relay-only smoke waypoints documented
until another map is introduced.

## Working rules
- One gate per session: pass it, commit when Git metadata is available, report, stop.
- Never claim something built, passed or ran unless you ran that exact check.
- Don't edit the spec or weaken a test without approval.
- Log minor choices in `DECISIONS.md`.

## Easy to break
- `src/core`, `src/world`, `src/game` and file parsing (`src/assets/{json,cmesh,map}.*`)
  must never include raylib. `src/ui/menu.*`, settings and sound events are also core;
  `src/audio` and `src/ui/draw.*` are raylib. `game_core` must build with
  `SB_BUILD_GAME=OFF`.
- raylib 6.2 is pinned; read the vendored headers. Mesh indices are 16-bit.
- No new dependencies without approval. Python tools use the standard library only.
- Fixed 60 Hz with render interpolation; latch button presses until a tick uses them.
- One flat floor, axis-aligned boxes, sliding doors only.
- Audio emits no state changes: game/UI push sound events; audio only reads them.
  `--noaudio` and `--headless` must never call `InitAudioDevice`.
- Settings and game saves validate every field and write atomically. Corrupt/unknown
  settings fall back to defaults; invalid or map-incompatible game saves are rejected
  without partially mutating the live game.
- Menu draws into the internal target after post; overlay draws at window resolution
  after integer upscale. 4:3 mode is 320x240 integer-scaled and pillarboxed.
- UI text uses integer bitmap sizes and spacing (10 px body / 20 px heading) and
  rounded pixel positions; menu/settings layouts must remain overlap-free at the
  minimum 216 px internal height as well as 240 px. Settings hold-repeat state stays in
  raylib-free `MenuState`/`MenuInput` and is covered by core tests.
- The CRT pass is a single internal-resolution post shader; keep 0.00 a clean pass and
  verify 0.00 vs 0.30 vs 1.00 differences when changing coefficients.
- Blender exports are source assets under `level_assets/blender/`; generated scene
  meshes in `assets/` remain cooked output and must not be hand-edited.
- Never commit build output, cooked assets (`assets/`) or screenshots (`out/`).

## Commands
```
cmake --preset linux-debug && cmake --build --preset linux-debug && ctest --preset linux-debug
cmake --preset core-only && cmake --build --preset core-only && ctest --preset core-only
cmake --build --preset linux-debug --target cook
python3 tools/check_assets.py --self-test
python3 tools/check_views.py --self-test
python3 tools/check_blender_assets.py --project-root .
python3 tools/check_blender_assets.py --self-test
```
Windows and render-check commands are in `README.md`.
