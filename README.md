# SIGNAL BELOW

A small first-person horror game in a PSX / early-3D style, for Windows and Linux.
C++17 and raylib 6.2. The title is temporary.

**Status:** M10–M17 campaign, enemy, accessibility, content and paper-plan systems are
implemented. M18 adds pencil-noise attraction, locked-door navigation coverage, a
deterministic unreachable-player smudge timer and generated pencil/concrete sounds.
The first-time-player tension decision remains a hands-on playtest gate.
The game retains the PSX-style rendering and content pipeline, deterministic fixed-tick
simulation, environmental scares, hiding and note overlays, and the two connected
generic test maps (`relay` and `annex`). FOV, head bob, crouch and other existing
options remain available; settings are stored as version 5 and migrate versions 1–4. Gamepad support remains deferred. GitHub Actions builds Windows and Linux
release artifacts with cooked assets and shaders.

## Get a build without installing anything
Open the repository's **Actions** tab, pick the latest successful run, and download
`signal-below-windows-x64` or `signal-below-linux-x64` from **Artifacts**. The packages
include the cooked `assets/` and `shaders/` next to the executable.

## Build it yourself
Needs CMake 3.25 or newer and a C++17 compiler. raylib and cJSON are included in
`third_party/`. Python 3.10+ (standard library only) is needed to cook assets and run the
checker tools.

### Windows (Visual Studio with the C++ workload)
```
cmake --preset windows-x64
cmake --build --preset windows-release
ctest --preset windows-release
cmake --build --preset windows-release --target cook
build\windows-x64\bin\Release\signal_below.exe
```

### Linux (Ubuntu or Debian)
```
sudo apt-get install cmake g++ ninja-build python3 libx11-dev libxrandr-dev \
  libxinerama-dev libxcursor-dev libxi-dev libgl1-mesa-dev
cmake --preset linux-release
cmake --build --preset linux-release
ctest --preset linux-release
cmake --build --preset linux-release --target cook
./build/linux-release/bin/signal_below
```

`linux-debug` is the same with AddressSanitizer and UBSan.
`core-only` builds the library and tests without raylib, X11 or OpenGL.

Run the game from the repository root (or put `assets/` and `shaders/` next to the
executable); the data root is the working directory first, then the executable's folder.

## Cooking
```
cmake --build --preset linux-release --target cook
python3 tools/check_assets.py --assets assets \
  --require-view lit_doorway --require-view lit_doorway_off \
  --require-view mixed_light --require-view joints \
  --require-view intake --require-view treatment \
  --require-view storage --require-view storage_door_approach --require-view hall \
  --require-view menu --require-view overlay --require-view failed \
  --require-view enemy --require-view note
```
`cook` generates `assets/textures/*.png` with `tools/gen_textures.py`, synthesizes
`assets/audio/*.wav` with `tools/gen_audio.py`, and cooks every `levels_src/*.json`
into `assets/maps/<name>/map.json` plus `.cmesh` files. Before cooking, the Blender
source checker validates every referenced `.sbmesh.json` file, object name, triangle,
normal, UV and project-relative path. The cooked-asset checker verifies every chunk,
door and pickup texture/mesh path component by component with exact case, 64x64 PNG
textures, all catalogued runtime WAVs as 16-bit mono PCM, unique view names and required
views. These checkers and `tools/check_views.py` have self-tests in `ctest`.
Cooked output is ignored by git; never hand-edit it.

## Options
```
--map <path>              runtime map JSON (default assets/maps/relay/map.json)
--seed <uint>             gameplay PRNG seed (default 1)
--noaudio                 never open an audio device
--headless                no window, GL or audio; simulation only (needs --smoke-test
                          or --exit-after)
--smoke-test <ticks>      scripted headless smoke test, exactly N ticks, exit 0 or 1
--view <name>             fixed camera and UI state from the map's views
--stats                   print one JSON stats line when the run ends
--screenshot <file.png>   save one frame as a PNG
--screenshot-frame <n>    frame to save (default 5)
--exit-after <n>          quit after n frames (or n ticks in headless mode)
--help
```

## Controls and settings
M9 adds switches (`E`), trigger zones, an on-screen objective and sealed doors, all set up in the
level file. The demo content is placeholder. Saves use version 15; **older saves are not loaded**.

Added in M6: `Left Ctrl` crouch by default (hold, or toggle in settings; controls can be rebound), `R` use a spare battery,
`G` throw a bottle, `Tab`/`I` inventory. Since M7 a thrown bottle is a real projectile:
it flies from the eye along the view direction, arcs under gravity, breaks against the
first wall, prop, door or the floor, and only then emits its noise and the bottle impact
cue where it landed. M8 adds hiding and reading: aim at a hiding nook (the space under
a room table) and press `E` to slip in - the camera dips to the nook's authored eye
height, the view clamps to its look cone, the flashlight is doused and movement locks;
press `E` again to step back out. A hidden player is invisible to the enemy, but a
chasing enemy that reaches the nook still finds them, and entering or leaving makes a
small noise. Note pickups open a paper overlay when read (`E`); notes stay in the world
and can be re-read, and `Esc` closes an open note. The player starts without a flashlight:
collect the flashlight pickup in the intake room to obtain it with a full charge. Press `F` or
right mouse to toggle it; `R` recharges it afterward. Spare batteries can be collected first,
but cannot be used until the flashlight is owned.
Settings are split into Video, Audio and Controls pages, each with a reset row; video adds
window size, render resolution, frame limit, gamma, vignette, a brightness calibration
screen and an FPS counter. Audio includes optional directional sound captions. Use the
main-menu Controls page to rebind gameplay keys; duplicate and reserved keys are rejected.
Settings use file version 5 (versions 1–4 still load). Saves use version 15; **older saves
are not loaded**. A bar at the top of the screen fills as the enemy notices you.

The game starts at the title menu (Start Game, Continue when a valid save exists,
Settings, Controls, Quit to desktop) with the mouse free; Esc does not dismiss it. Starting the game captures the mouse.
Mouse looks, `W/A/S/D` moves, `Shift` moves faster, `E` interacts with the nearest
visible pickup or door under the crosshair within 2 m, `F` or right mouse toggles
the flashlight, and
`Esc` pauses and releases the mouse. With the menu open, `W/S` or arrows move, `A/D`
or arrows change values, `Enter`/`Space` confirms, and `Esc` goes back or resumes play.
Holding `A/D` or left/right on a Settings row repeats the adjustment after a short
delay (0.35 s, then every 0.07 s) until released or clamped.

The pause menu has Resume, Save Game, Load Game, Settings, Controls and Quit to
desktop. Save Game writes the current campaign and active floor to a single versioned
slot; Load Game and title-menu Continue load whichever floor the save records. Start
Game begins a fresh run. Walk into a map-authored exit volume to travel to its
destination; revisiting a floor restores its door, pickup, note, trigger and scare state. Settings cover master volume, mute, mouse
sensitivity, invert Y, FOV, brightness, CRT effect amount, fullscreen/windowed
(fullscreen by default), VSync, head bob/flashlight sway, vertex snap amount and 4:3
mode. Changes apply immediately and are saved atomically (temporary file plus replace)
as versioned JSON in
`%APPDATA%\SignalBelow\settings.json` on Windows, or
`$XDG_DATA_HOME/signalbelow/settings.json` (else
`~/.local/share/signalbelow/settings.json`) on Linux. Missing files use defaults;
settings versions 1–4 migrate with compatible controls/captions (version 4 keeps old bindings and adds the default Plan key while avoiding key conflicts); version 5 stores current bindings; corrupt or unknown-version files warn and fall back to defaults.

Gameplay: `Q` opens the paper plan; use `W/A/S/D` to move its selection, `E` to draw or erase a pencil wall, and `Q` or `Esc` to close it. Only rooms you have visited are revealed. Drawing consumes pencil stock; an erased wall remains blocking until it has fully sunk. Pencil edits make a spatial scratch/concrete-shift sound and alert nearby enemies. If no active enemy can path to you, your newest editable line is automatically smudged after the map's configured delay.

Debug keys: `F1` toggles the overlay (FPS, frame ms, tick, draw calls, visible
triangles, loaded meshes/textures, player position, map, noclip, post settings including
CRT amount);
`F2` toggles static/door/player collider boxes; `F6` outlines authored draft-wall slots; `F3` toggles noclip (`Space`/`Ctrl` or
`C` for vertical movement); `F4` cycles post presets (default, clean snap, affine warp,
raw); `F5` reloads the cooked map, GPU assets and audio, keeping the player position if
it is still free (else spawn). When caught, the simulation freezes on a fail screen;
press `R` or `Enter` to retry from spawn with closed doors, an empty inventory and a
reset enemy. `Esc` does not open the pause menu while the fail screen is active. The M3
storage key is collected with `E` in the intake room; it appears
in the inventory HUD and unlocks the storage door without being consumed. Map reload
also resets pickups and inventory. 4:3 mode renders at 320x240 and integer-scales
with pillarbox bars.

## M7 thrown-bottle flight

`G` consumes a carried bottle and releases it at the eye (crouch-aware) along the full
view direction at 11 m/s. The bottle is a small spherical body (7 cm radius) flown by the
deterministic 60 Hz `game_core` simulation: gravity is 9.81 m/s^2, each tick sweeps the
flight step as a ray against static colliders and current door boxes, and the implicit
floor is y = 0. Contact with any surface stops the flight - there is no bounce or
shatter model - and emits a spatial `bottle_impact` cue plus the existing enemy-facing
`Impact` noise (12 m hearing radius) at the contact point. A hard flight cap (5 s)
guarantees a landing even in maps without reachable floors. Multiple bottles can be
airborne at once, up to the carried limit of three. The renderer draws an in-flight
bottle procedurally through the world shader, so fog, the flashlight and PSX vertex
snapping apply to it; the flight is presentation-only state and follows the
interpolated tick like every other actor.

In-flight bottles are serialized: saves moved to version 5 and older saves are not
loaded. Save validation binds in-flight count to the collected throwable pickups,
range-checks position, velocity and age, and a mid-flight save/load round trip
reproduces the exact landing tick and position of the uninterrupted flight.

Since M8 the hidden nook and the open note are part of the save as well: a hidden
player saves their nook index, and the exact hidden position, blend and eye height
are re-derived from the nook on load; an open note saves its pickup index and every
read note keeps its latched flag. Version 6 saves with a mismatched hide blend or a
reading note that is not a note pickup are rejected.

Save games use schema version 6 and are stored atomically as JSON at
`%APPDATA%\SignalBelow\save.json`
on Windows, or `$XDG_DATA_HOME/signalbelow/save.json` (else
`~/.local/share/signalbelow/save.json`) on Linux. A save is tied to the current map's
collision/door/pickup/enemy/scare topology; loading against changed authored content is
rejected without disturbing the current run. The expanded M5 scare sequence changes
that signature, so saves made before this update are intentionally rejected; start a
new run. Saves restore the player, doors, pickups/inventory, one-shot scare flags and
active pulse phase, enemy AI memory and path,
deterministic RNG, and pending noise history. The game refuses to
save while caught or in debug noclip. There is one save slot; Save Game overwrites it.

## M8 hiding nooks, readable notes and actor batching

Hiding is authored as `hiding_spots` in the level: a stand position, the hidden
position, a facing yaw, an eye height (0.5 m under the room tables), look cone limits
and a fixed interaction box that stays below the tabletop so aiming at a note never
targets the nook. The cooker and the runtime map parser both reject a nook whose
hidden body volume intersects a collider, a nook outside a room, or one that overlaps
a door box; the hidden position must sit on the floor level. Pressing `E` at the nook
snaps the player into it: the flashlight is doused with its click noise, movement,
throwing and crouching lock, the view clamps to the authored cone, and a small
`hide_rustle` cloth scuffle plus a 1.6 m footstep noise are emitted. The camera dips
to the nook's eye height through an interpolated blend both entering and leaving.

While hidden the enemy cannot see the player at all - the check returns false before
the sight cone - and patrol, investigate and search modes walk straight past, even at
arm's length. The exception is a chasing enemy within `hide_find_distance` (0.9 m,
per-level tunable through `enemy.tuning`): it still finds the hidden player, so hiding
only saves you after sight is broken. Squeezing in or out is a deliberate risk/reward
sound. Stepping out returns the player to the authored stand position.

Readable notes are a new pickup kind, `note`, with level-authored fixture text (no
story prose) and a flat paper mesh using the new `paper` texture. Aiming at one and
pressing `E` opens a paper overlay at internal resolution with the note label, wrapped
body text and a close hint; the note stays in the world and can be re-read. Reading is
modal - movement locks while the sheet is open, `E` or `Esc` closes it, and the enemy
keeps simulating, so reading in the open is risky. The HUD shows `[E] READ` for notes,
`[E] HIDE` at nooks, `[E] LEAVE` while hidden, and a `HIDDEN` indicator. Saves moved to
version 6: the hidden nook index, the open note index and every read-note latch are
serialized and validated on load.

The relay authors three nooks (intake, treatment and storage tables), two notes, a
`paper`-faced notice board and a wide low crate as new library props. Two new capture
views cover the features: `enemy` (the creature rig under the lit hall lamp) and `note`
(the reading overlay).

As a performance pass, the three enemy rigs and the in-flight bottles no longer issue
one raylib `Draw*` call per body part (about 40 immediate draw calls for the stalker);
they are appended into one dynamic triangle-soup mesh that is streamed and drawn with
a single world-shader `DrawMesh`. Fog, the flashlight, PSX vertex snapping and the
per-part colors are unchanged - the captured views are byte-classified by the same
thresholds - and the worst-case frame stays inside the 150-draw-call budget with the
creature on screen.

## Audio
`tools/gen_audio.py` writes deterministic 16-bit mono WAVs: an 8 s ambient drone,
a fluorescent buzz loop, three authored ambient beds (pipe resonance, water drips and
ventilation), and one-shots for doors, footsteps, UI, enemy movement/state changes,
bottles, scares, hiding and note rustle. Surface-specific concrete, tile, metal and wood
footsteps use separate timbres. All catalogued runtime WAVs are checked as 16-bit mono PCM.

Room floor materials select a default footstep surface; a level may override it with
`footstep_surface`. The cooker emits non-overlapping rectangular `footstep_zones` with
separate crouch/walk/sprint noise radii. Authored `ambient_zones` stream one of the three
loop beds inside a 3D box, with smooth distance fade, master-volume control and wall
transmission. The runtime validates these definitions and includes them in the map
compatibility signature. Point sounds retain the 20 m distance cutoff, stereo pan and
wall/door occlusion. `--noaudio` and `--headless` never open an audio device; if no
device can be opened the game warns and continues silently.

## M13 hiding feel
Entering and leaving a nook now eases the first-person camera through its authored
stand/hide positions, including a small duck-under/stand-up dip and smooth yaw/pitch
interpolation. Movement remains locked until the leave animation completes. The
first-person game does not render a player body; character meshes are static set dressing
and future NPC assets, not a visible player model or a skeletal animation system.

## M14 character and geometry quality
The asset generator now supports faceted ellipsoids (32/128 triangle variants), tapered
tubes for limbs and fittings, and bounded custom polygon meshes. The default workwear
figure has a shaped torso, neck/head, separated jacket sleeves, forearms, hands, legs,
boots, collar, pockets, harness and belt details. Maintenance and patient figures share
the same metre-scale proportions but use different clothing and equipment. All remain
featureless/faceless placeholders.

Four tileable materials were added: worn cloth, pale skin, scuffed leather and aged
medical plastic. The model generator and Blender interchange checker use the generated
texture catalog as the material source of truth, so a mesh cannot silently reference a
texture that the cooker does not generate.

The source library now contains 70 models and 820 primitive entries. Four additional
facility assets (medical bed, wall oxygen console, overhead pipe tray and crash cart)
are placed in Relay and Annex. Static stalker/crawler source geometry also gained more
organic faceted volumes and tapered limbs. Live enemy animation continues to use the
existing procedural renderer; these source models are not animated rigs.

## Headless smoke test
`--smoke-test` runs fixed-tick input with no window, GL or audio and exits 0 or 1.
`tools/check_smoke.py` runs each cooked map, follows an authored exit to the next map,
saves and reloads while there, and follows the return exit. It checks campaign
inventory/flags and source-floor pickup/door progress. A second run removes every wall
collider from a temporary map copy and must fail validation.
```
./build/linux-debug/bin/signal_below --headless --smoke-test 900 \
  --map assets/maps/relay/map.json --stats
python3 tools/check_smoke.py --binary build/linux-debug/bin/signal_below \
  --map assets/maps/relay/map.json --ticks 900
```
`tools/check_smoke.py` runs the valid smoke test and then a must-fail fixture made by
removing `wall_0` from a temporary copy of the cooked map; that run must exit nonzero.
`ctest` includes the valid smoke test once `assets/` has been cooked (it is skipped before
cooking). On Windows use `build\windows-x64\bin\Release\signal_below.exe`. The M8 route
also walks to the intake table nook, hides, proves the look clamp and movement lock, steps
back out, reads the intake note and re-closes it before the reload phase.

## Views and render check (Linux, needs xvfb, libgl1-mesa-dri and Python 3.10+)
The map defines fourteen views: `lit_doorway`, `lit_doorway_off`, `mixed_light`, `joints`,
`intake`, `treatment`, `storage`, `storage_door_approach`, `hall`, `menu`, `overlay`,
`failed`, `enemy` and `note`.
```
cmake --build --preset linux-debug --target cook
mkdir -p out
for view in lit_doorway lit_doorway_off mixed_light joints intake treatment storage storage_door_approach hall menu overlay failed note; do
  LIBGL_ALWAYS_SOFTWARE=1 ASAN_OPTIONS=detect_leaks=0 \
    xvfb-run -a -s "-screen 0 1280x720x24" \
    ./build/linux-debug/bin/signal_below --map assets/maps/relay/map.json --view "$view" --noaudio \
    --screenshot "out/$view.png" --screenshot-frame 5 --exit-after 8 \
    --stats > "out/stats_$view.json" 2> "out/render_$view.log"
done
# The enemy rig view waits for the patrol to reach the lit hall lamp.
LIBGL_ALWAYS_SOFTWARE=1 ASAN_OPTIONS=detect_leaks=0 \
  xvfb-run -a -s "-screen 0 1280x720x24" \
  ./build/linux-debug/bin/signal_below --map assets/maps/relay/map.json --view enemy --noaudio \
  --screenshot out/enemy.png --screenshot-frame 150 --exit-after 160 \
  --stats > out/stats_enemy.json 2> out/render_enemy.log
python3 tools/check_views.py out/lit_doorway.png out/lit_doorway_off.png \
  out/mixed_light.png out/joints.png out/intake.png out/treatment.png \
  out/storage.png out/storage_door_approach.png out/hall.png out/menu.png out/overlay.png out/failed.png \
  out/enemy.png out/note.png \
  --ui-image out/failed.png --pair out/lit_doorway.png out/lit_doorway_off.png
python3 tools/check_views.py --self-test
python3 tools/check_assets.py --self-test
```
`check_views.py` reports per-capture mean luma, lit-pixel fraction and missing-texture
coverage. World views retain the 8.0 mean / 15% lit thresholds; the deliberately
near-black fail-screen UI uses a separately tested 6.0 mean / 3.5% lit threshold via
`--ui-image`. The renderer CI workflow uses this classification explicitly. To test
4:3 from startup, write a valid
settings file with `"four_three_mode": true` under a temporary XDG data directory.

## Documents
- Design and milestones: [docs/SPEC.md](docs/SPEC.md)
- Rules for coding agents: [AGENTS.md](AGENTS.md)
- Implementation choices: [DECISIONS.md](DECISIONS.md)

## M20 opening prologue (grey-box)

The default launch opens the approved Surveyor night-desk prologue. The wall phone rings
in the dark reception; answer it with E to hear the caller's line, the disconnect, then
the foreman's three ordered radio lines. The paper plan reveals the city-plan note after
the call. Erase the drawn reception partition, cross into the corridor and draw it back
from the far side. The inked stair cap rises, a two-hit knock sounds, and the dormant
stalker wakes. This is the first-five-minutes grey-box, not the finished floor art pass.

Phone answers, ordered story lines, active dialogue timing, plan notes and enemy wake
flags are validated in the runtime and cooker. The story queue round-trips in save
version 15. Run `python3 tools/check_puzzles.py --project-root .` to search authored
paper-plan puzzle states without launching the game.

## M2 enemy graybox

The relay level now includes one patrol route. Player footsteps (walking/sprinting),
flashlight toggles and door movement/clunks enter a deterministic noise log; the enemy
uses wall-muffled hearing, line-of-sight detection, A* patrol/investigate/search/chase,
and opens nearby sliding doors. Enemy movement and the fail/retry state live in
`game_core` and do not depend on raylib. The graybox is intentionally an untextured
gray body; its visibility, approach speed and audio mix still need a hands-on tension
review. `--view failed` captures the fail-screen UI.

## M4 enemy AI improvements

The current AI pass improves how the enemy interprets and remembers information rather
than adding another control scheme. Sprinting and door clunks carry more hearing weight
than ordinary footsteps and flashlight clicks. A recent strong sound resists weaker
noise distractions, and fresh visual contact takes priority over sound while the enemy
is chasing. When sight is lost, the enemy follows its last known position before
investigating newer sounds. Search points are selected from reachable navigation cells,
scored for coverage, and kept apart from points already visited during that search.
The search timer includes its listening pauses. These decisions and timings remain
inside deterministic `game_core`; the same run seed produces the same search choices.

Each level may select the enemy's visual archetype with `enemy.archetype`: `stalker`
(the default), `crawler`, or `heavy`. The stalker uses an upright alternating gait,
the crawler has a low four-limbed diagonal scuttle and faster traversal, and the heavy
variant uses a broad silhouette, slower weighted steps and a longer reach pose. The
crawler's default chase speed is still below the player's sprint. Omit the field in older
maps to retain the stalker. These variants share the same perception, patrol, search,
chase and catch rules; the archetype changes the model, gait and movement pace, not the
enemy's AI decisions.

Gamepad support is deferred and is not on the current roadmap. Versioned Save/Load
is implemented as a single atomic slot. The GitHub Actions workflow already defines
Windows and Linux release artifacts; use a successful CI run to obtain those packages.

## M5 pacing, scares and environmental art

The relay now authors three one-shot scare beats in `levels_src/relay.json`. All are
locked behind the storage key and each later beat names the previous beat in
`after_scare`, so their sequence is controlled by player progression through the space
rather than an uninterruptible wall-clock timer:

1. `storage_pipe_crash`: a heavy pipe crash from inside storage, with a strong enemy-
   attracting noise and a full-strength 60-tick visual pulse.
2. `storage_locker_latch`: a closer metallic locker rattle, gated by the pipe crash,
   with a 72-tick reduced-strength pulse.
3. `treatment_monitor_pop`: an electrical monitor pop in treatment, gated by the locker
   latch, with an 84-tick medium-strength pulse.

Each scare has authored trigger bounds, source position, sound cue, volume, hearing
radius, duration and flicker strength. The same source position drives spatial audio and
the AI noise event. The enemy uses its existing hearing/line-of-sight rules; scares do
not directly force an AI state. One-shot flags and the active pulse phase are persisted
in the save, while the map compatibility signature covers the sequence dependencies
and presentation parameters. A changed scare sequence invalidates an old save rather
than restoring mismatched indices.

The relay art pass adds room-specific enamel, warning-yellow, sterile-linen, rubber and
monitor-glass textures, plus signs, cabinet labels, warning markings, bed details and
wall panels. Three low-poly treatment-room meshes (medical trolley, IV stand and wall
monitor) are authored through the Blender interchange pipeline and merged into the
normal cooked static scene. The two floor props use conservative AABB colliders; the
wall monitor is non-colliding. All runtime rendering continues to use the project's
existing material/mesh path.

### Blender asset workflow

Blender is an authoring tool only; it is not required to build or run the game. The
versioned `SBMESH` JSON interchange stores triangulated geometry, per-face material
names, normals and UVs in game Y-up coordinates. The level JSON supplies each object's
world position and right-angle yaw. `cook_level.py` resolves materials through the
regular generated texture catalog, merges the triangles into chunk `.cmesh` files and
creates optional static AABB colliders. The runtime has no Blender dependency.

Generate the relay prop scene and export its objects with Blender 3.6+ or 4.x:

```sh
blender --background --python tools/blender/build_relay_props.py -- \
  --output level_assets/blender/relay_props.sbmesh.json
python3 tools/check_blender_assets.py --project-root .
cmake --build --preset linux-release --target cook
```

The builder also saves `level_assets/blender/relay_props.blend`. After editing that
scene, re-export the selected mesh objects with:

```sh
blender --background level_assets/blender/relay_props.blend \
  --python tools/blender/export_sbmesh.py -- \
  --output level_assets/blender/relay_props.sbmesh.json
```

The standard-library-only checker and CMake cook target validate source references on
all platforms. The Blender executable is needed only to regenerate or edit `.blend` and
`.sbmesh.json` source assets.

## Procedural low-poly asset library

The library is generated from `level_assets/blender/asset_library.spec.json` by
`tools/gen_asset_library.py` (Python standard library only). It emits the existing
Y-up SBMESH interchange; the normal cooker merges these objects into runtime CMesh
chunks. There is no Blender requirement at runtime.

The first pack includes facility equipment (utility and electrical cabinets, vents,
fans, valves, pipes, barrels, buckets, crates, toolboxes and extinguishers); medical
equipment (privacy screens, oxygen cylinders, sinks, first-aid cases, wheelchairs and
stretchers); furniture and supplies (chairs, desks, cabinets, shelves, clocks, radios
and pallets); modular building/outdoor pieces (window and door frames, ducts, shelters,
barriers, fences, barricades, benches and street lamps); vegetation (potted plants,
dead tree, conifer, broadleaf tree, fern, shrub and stump); and three faceless mannequin
poses for static set dressing.

The library now contains 70 models and 820 source primitive entries. It includes a
rebuilt faceless default workwear character, maintenance and patient variants, richer
stalker/crawler source meshes, lockers, carts, drains, pipe junctions, generators,
stretchers, intercoms, ceiling fixtures, vents, cable coils, a medical bed, an oxygen
console, an overhead pipe tray and a crash cart. Selected pieces are placed in Relay and
Annex and validated through the normal source-asset cooker. The generator provides
faceted ellipsoids, tapered tubes and convex polygon meshes, and the texture catalog
adds worn cloth, pale skin, scuffed leather and medical plastic. These source meshes are
static set dressing/future NPC assets, not a skeleton animation system. Live enemies
remain procedural low-poly rigs assembled at render time. The pack keeps a shared muted
palette, flat-shaded facets and metre-scale proportions.

Regenerate manually with `python3 tools/gen_asset_library.py`. Edit the JSON spec,
not the generated `asset_library.sbmesh.json` file. The generated interchange is
recreated during CMake configure/cook and is ignored by Git.

## M5 CRT post-processing

The post pass now offers an adjustable CRT treatment at internal resolution. The
default `0.30` is clearly visible without overwhelming the image: barrel curvature,
edge-weighted horizontal chromatic separation, alternating scanline attenuation, a
subtle one-pixel RGB phosphor grille and a rounded tube mask. `0.00` is a clean pass and
`1.00` is strong. It does not add bloom, temporal blur or a second full-resolution pass. Use
**Settings → CRT effect** to adjust the amount from `0.00` (off) to `1.00` (strong).
The setting is saved with the other display options. Settings schema v2 reads older
v1 files and assigns the default CRT amount, then writes schema v2 on the next save.
The post filter affects the world image; HUD, menu and debug overlay retain their
existing crisp draw order. UI text draws at integer bitmap sizes/spacing on the
internal target, and menu pages adapt row spacing to the internal height so labels and
hints do not overlap at 240 px (720p and 4:3) or 216 px (1080p) heights.

## M3 minimal inventory and key puzzle

The relay level contains one physical storage key on the intake-room table. Aim at
it from within 2 m and press `E` to collect it; the key mesh disappears and the
inventory HUD changes from `EMPTY` to `STORAGE KEY`. The storage door displays a
locked prompt and cannot open until the key is owned. Its leaf slides into a shallow,
hall-facing recess instead of passing through the adjacent wall. Once acquired, the key remains
in the inventory when the door is opened or closed. The interaction ray respects
world geometry, so walls and closed doors block pickups. Retrying after a catch or
reloading the map resets both the key pickup and inventory.

The item and door requirement are authored in `levels_src/relay.json`. The cooker
writes the key's separate `.cmesh` and runtime interaction bounds; do not hand-edit
cooked output. `game_core` owns item pickup, inventory, door gating, and reset
behavior without raylib. The HUD and pickup mesh visibility are renderer-side views
of this state.
