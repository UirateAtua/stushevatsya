# SIGNAL BELOW: agent rules

Read `docs/SPEC.md` in full before changing code. It is the design contract; it wins
if this summary and the spec disagree.

## Current implementation (M14)
Fixed-tick first-person movement, doors, pickups/inventory, flashlight batteries,
deterministic thrown bottles, three enemy archetypes, awareness/perception, hiding
nooks, readable notes, one-shot triggers, progress flags, objectives, flag-sealed doors,
authored multi-map exits, multiple enemies and adaptive patrol pacing are implemented.
Campaign state carries inventory and flags, retains each visited map's progress, and
saves the active map plus checkpoints. Directional sound captions, validated keyboard
rebinding and brightness calibration are available. Hiding camera transitions, room-based
footstep surface/noise zones and spatial ambient loops are implemented. The source asset library contains 70 generic PSX-style models with faceted character
meshes and medical/facility props. The offline asset generator supports ellipsoids,
tapered tubes and bounded polygon meshes; generated textures are the material catalog. Game saves are version 10; settings are
version 4 and migrate versions 1–3. The relay and annex are replaceable test fixtures,
not established story canon.

## Story and design are undecided
Never invent plot, names, lore, dialogue, documents, puzzle solutions, factions,
characters, an ending or a final setting. Do not author new player-facing text,
level identifiers, patrol routes or puzzle order in C++ or tests. Only the shipped
fixture and its smoke route are existing exceptions. Placeholder labels describe
objects (for example, KEY), not story. Avoid setting-specific art, words and logos.

## Architecture and implementation rules
- Keep `src/core`, `src/world`, `src/game` and `src/assets/{json,cmesh,map}.*`
  raylib-free. `game_core` must build with `SB_BUILD_GAME=OFF`.
- Gameplay/save parsing belong in `game_core`; rendering/audio are consumers.
  Audio emits no gameplay state changes. `--noaudio` and `--headless` never init audio.
- Preserve fixed 60 Hz simulation, render interpolation and seeded determinism.
  Random gameplay uses only `game.rng`; AI uses only perceived sight/noise/memory.
- Keep map parsing strict and cooker/runtime validation consistent. New item kinds,
  triggers, fields and tuning require validation and regression tests in both layers.
- Every mutable gameplay field is saved, range-checked and round-trip tested.
  Loads are transactional and map-compatible. Bump `kSaveGameVersion` for format
  changes; record compatibility decisions in `DECISIONS.md`.
- Settings validate and write atomically. Preserve older settings-file loading.
- No gamepad support unless specifically requested. No new dependencies without
  approval. Python tooling uses the standard library only.
- Windows is a target. Avoid MSVC-deprecated APIs without an `_MSC_VER` branch.
- Raylib 6.2 is pinned; inspect vendored headers. Mesh indices are 16-bit.
- Keep budgets at 80k visible triangles, 150 draw calls and 300 MB RAM.

## Content and assets
- Shared UI strings live in `data/ui_strings.json`; level text and item labels live
  in `levels_src/<level>.json`. Enemy spawn, patrol and tuning live in level data.
- Procedural and Blender source assets live under `level_assets/blender/`; regenerate
  with `tools/gen_asset_library.py`. Generated `assets/` are cooked output.
- Never hand-edit cooked assets or commit build output, `assets/` or screenshots in `out/`.

## Required checks
- Build warning-free, cook, run `ctest`, then `python3 tools/check_smoke.py`.
- Also run cooker, asset/view/Blender self-tests and platform build/render checks in
  `README.md` and `.github/workflows/ci.yml`.
- After pushing, inspect every GitHub Actions job and report the actual result.
- Do not weaken tests or edit `docs/SPEC.md` without approval.

## Easy-to-break systems
- One flat floor, axis-aligned boxes and sliding doors only.
- Enemy chase speed stays below the player's sprint speed.
- Nook search uses a 32-bit mask: maps may define at most 32 hiding spots.
- A UI-only screenshot must be passed to `check_views.py` as `--ui-image`.
- Menu draws into the internal target after post; overlay draws at window resolution
  after integer upscale. Keep 216 px and 240 px layouts overlap-free.
- CRT amount 0.00 remains a clean pass; test 0.00, 0.30 and 1.00 when changing it.
- One gate per session: pass it, commit when Git metadata is available, report and stop.

## GitHub milestone workflow
- Start each milestone from the latest `main`; never continue from a stale or divergent milestone branch.
- Keep milestone PRs focused and target `main`.
- A push or open PR is not integration: mark a milestone complete only after it is merged into `main` and CI passes on the merged result.
- Before starting another milestone, verify the current `main` SHA and the latest Actions result.
