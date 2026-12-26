# SIGNAL BELOW: agent rules

Read `docs/SPEC.md` in full before changing code. It is the design contract; if this
summary and the spec disagree, the spec wins.

## Current state
Gate 3 (sandbox): ~20 x 20 m `relay` level (intake, treatment, storage, L-shaped hall,
three sliding doors, props and lights), synthesized audio, startup title menu and
pause/settings menu with atomic versioned settings files, fullscreen by default,
subtle head bob/flashlight sway, 4:3 mode, and debug keys F1 overlay, F2 collider
boxes, F3 noclip, F4 post presets, F5 asset/map reload.
Stop after Gate 3 unless the user approves M2.

## Working rules
- One gate per session: pass it, commit, report, stop.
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
- Settings load only in windowed runs, validate every field, and write atomically.
  Corrupt or unknown-version files fall back to defaults.
- Menu draws into the internal target after post; overlay draws at window resolution
  after integer upscale. 4:3 mode is 320x240 integer-scaled and pillarboxed.
- Never commit build output, cooked assets (`assets/`) or screenshots (`out/`).

## Commands
```
cmake --preset linux-debug && cmake --build --preset linux-debug && ctest --preset linux-debug
cmake --preset core-only && cmake --build --preset core-only && ctest --preset core-only
cmake --build --preset linux-debug --target cook
python3 tools/check_assets.py --self-test
python3 tools/check_views.py --self-test
```
Windows and render-check commands are in `README.md`.
