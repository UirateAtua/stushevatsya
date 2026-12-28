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
compatibility signature. M7 adds the thrown-bottle flight model: `G` releases a
deterministic fixed-tick ballistic bottle from the eye along the view direction
(11 m/s, 9.81 m/s^2 gravity, 7 cm body radius, 5 s flight cap), swept against walls,
props, doors and the floor, whose `Impact` noise and `bottle_impact` cue fire only at
the landing contact. In-flight bottles are saved (save format v5, no migration) with
count/position/velocity/age validation. M8 adds the hiding nooks and readable notes
(see Current systems). Keep gameplay ownership and save parsing
raylib-free in `game_core`, preserve seeded determinism, and load saves
transactionally against the current map. Gamepad support is deferred and must not be
added unless the user requests it separately. The Round-2 repository audit backlog
has been remediated: preserve locked-door/inventory invariants, pending scare
latches, JSON depth bounds, unique atomic-write temp files, the canonical sound
catalog, the bounded shadow-grid cook path and the explicit UI render-threshold
class. Keep relay-only smoke waypoints documented until another map is introduced.

## Story and design are undecided
No story, setting, characters or final design exist yet. Until the user supplies them:

**Never do**
- Invent plot, names, lore, dialogue, documents, puzzle solutions, factions or an ending.
- Write a level name, item/door/scare id, player-facing sentence, patrol route or puzzle
  order in C++. Tests of the shipped fixture and `smoke.cpp` are the only current
  exceptions; do not add more.
- Put shared UI text in a level file, or level-specific text in `data/ui_strings.json`.
- Add setting-specific art (signs with words, logos, a themed monster, branded props).

**Where things go**
| Content | Location |
|---|---|
| Menu, HUD, settings and item-type text | `data/ui_strings.json` |
| Level text, item labels, rooms, doors, pickups, scares | `levels_src/<level>.json` |
| Enemy spawn, patrol, per-level tuning | `enemy` / `enemy.tuning` in the level |
| Engine defaults (speeds, ranges, timers) | `*Config` structs, with a comment giving the unit |

- `relay`, its strings and the title SIGNAL BELOW are a replaceable test fixture.
- Placeholder names must say what the thing is (`KEY`, `BATTERY`), not tell a story.

## How to add things
**Story events** need no C++. In the level file:
- a pickup of kind `switch` (`sets_flag`); any pickup or note may set a flag.
- `triggers`: a floor box with `requires_item`/`requires_flag`, then `sets_flag`,
  `message_key`, `noise_radius`.
- `doors.required_flag` seals a door; `objectives` list `text_key` and `done_flag`.
- Flags are derived from used pickups, read notes and fired triggers. Never store them.
- The cooker and loader reject flags that nothing sets.

**An item kind** (current: `key`, `battery`, `throwable`, `flashlight`): extend the check in
`assets/map.cpp` and `tools/cook_level.py`; add a shape in `PICKUP_SHAPES`; add limits to
`ItemConfig`; handle collect and use in `game.cpp`; validate, save and load it in
`save_game.cpp`; add `item_<kind>` and `item_<kind>_detail` strings; add a unit test.

**An enemy behaviour**: state goes in `EnemyState`, numbers in `EnemyConfig`. It must be
deterministic (only `game.rng`), saved and loaded, and tested on a small map. It may use
only what the enemy could perceive (sight, noise, memory), never the player's position
while unseen. Chase speed must stay below the player's `fast_speed`. To make a number
tunable per level, add it to `enemy_set_tuning`.

**A setting**: field in `Settings` with range check, write and read; bump
`kSettingsVersion` and keep older files loading; add a row to `SettingsRow`,
`settings_rows`, `reset_category`, the label and value in `ui/draw.cpp`, a string, the
code that applies it, and a test. No row may ship that does nothing.

**Saved state**: any field that changes during play is saved, range-checked on load and
covered by a round-trip test. Bump `kSaveGameVersion` when the format changes.

## Every change
- Build with no warnings, run `ctest` after `cook`, and run `tools/check_smoke.py`.
- Windows is a target: no `getenv`, `fopen`, `strncpy` or other calls MSVC deprecates
  without an `_MSC_VER` branch. Say so if Windows was not built.
- A UI-only screenshot view must be passed to `check_views.py` as `--ui-image`.
- After a push, read the GitHub Actions result and report any failing job.
- When behaviour changes on purpose, update the test and say which one and why.
- Keep budgets: 80k visible triangles, 150 draw calls, 300 MB RAM.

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
- Blender/procedural source assets live under `level_assets/blender/`; regenerate the
  PSX kit with `tools/gen_asset_library.py`. Generated meshes in `assets/` remain cooked
  output and must not be hand-edited.
- Never commit build output, cooked assets (`assets/`) or screenshots (`out/`).

## Current systems (M9)
Enemy awareness meter, crouch/light-aware sight, escape prediction and alertness;
crouching; collectible flashlight with battery charge; spare batteries and throwables
with a full deterministic flight model (release, ballistics, surface contact, landing
noise); inventory screen; settings pages for video, audio and controls. Enemy
archetypes (stalker/crawler/heavy) are selected by optional `enemy.archetype` level
data; their perception AI is shared but their rendered rigs, gait cycles and traversal
pace differ. M8 adds hiding nooks (`hiding_spots` level data: stand position, hidden
position, facing yaw, eye height, look cone limits; validated by the cooker and the
runtime parser against colliders, rooms and door boxes; the interaction box stays
below tabletops so notes remain targetable), a hidden sight rule (a hidden player is
invisible unless a chasing enemy is within `hide_find_distance`, tunable per level
via `enemy.tuning`), a look clamp inside the authored cone, and note pickups of kind
`note` whose level-authored `text` opens a modal paper overlay; notes stay in the
world and reading latches per note. M9 adds switches, triggers, objectives and
flag-sealed doors; a searching enemy may check a nook near its last contact
(`hide_check_chance`). Saves are version 7. Proposed next steps: `docs/ROADMAP.md`. The enemy rigs and thrown
bottles render through one dynamic triangle-soup `DrawMesh` in the world shader
instead of ~40 immediate draws. The smoke route hides, proves the clamp and lock,
steps out, and reads/closes the intake note. Two new required views: `enemy`
(captured at frame 150, when the patrol reaches the lit lamp) and `note`. Not yet
built: key rebinding, subtitles, level transitions.

## Commands
```
cmake --preset linux-debug && cmake --build --preset linux-debug && ctest --preset linux-debug
cmake --preset core-only && cmake --build --preset core-only && ctest --preset core-only
cmake --build --preset linux-debug --target cook
python3 tools/check_assets.py --self-test
python3 tools/check_views.py --self-test
python3 tools/gen_asset_library.py --self-test
python3 tools/check_blender_assets.py --project-root .
python3 tools/check_blender_assets.py --self-test
```
Windows and render-check commands are in `README.md`.
