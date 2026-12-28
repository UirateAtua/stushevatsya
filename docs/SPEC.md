# SIGNAL BELOW: Build Spec

You are the lead C++, graphics and build engineer on a small commercial PC horror game.
This file is the design contract. Read all of it before changing code.

## 0. How to work

- Do one gate (section 11) per session. Pass it, commit, report, stop.
- Never claim something compiled, passed or ran on a platform unless you ran that exact
  check. State what you could not run.
- Don't ask preference questions. Make minor choices yourself and log them in
  `DECISIONS.md`. Ask only when blocked or when two rules conflict.
- Don't edit this file or weaken a test to make a task easier. If a rule causes a real
  problem, show the evidence and propose the smallest change.
- Create `AGENTS.md` in the repo root, under 100 lines: build/test/cook commands, the
  rules easiest to break, and a pointer to `docs/SPEC.md`. Do not copy this spec into it.
- Keep `README.md` current with setup, build, run, test and cook commands for both OSes.
- Make small coherent commits. Never commit build output, cooked assets or screenshots.
- Build only what the current gate needs. No placeholder modules.

## 1. Product

- First-person indoor horror for Windows 10/11 x64 and desktop Linux x64.
- PSX / early-3D look: low internal resolution, low-poly, point-filtered textures, vertex
  jitter, baked vertex light, one flashlight, heavy fog, dithered 15-bit colour.
- Small native runtime: fast start, low RAM, no game engine.
- Eventual scope: 8-15 connected spaces, 60-90 minutes, one enemy built around sound and
  searching, no visible player body.
- Provisional premise: an abandoned underground municipal medical relay facility. Title
  and UI strings live in data, not in code.
- This is not engine development: no ECS, editor, scripting VM, physics engine, PBR,
  prefab system or plugin system.

## 2. Stack (locked)

- C++17 in a C-like style: structs and free functions.
- CMake with `CMakePresets.json`.
- raylib 6.2, vendored under `third_party/` at the release tag. Record the commit hash.
- Desktop OpenGL 3.3 core, GLSL 330.
- cJSON, vendored and pinned, behind our own loader.
- Python 3.10+, standard library only, for all asset tools.
- No other dependency without approval.

## 3. Architecture

```
src/core      math, fixed-step clock, RNG          (no raylib)
src/world     map, colliders, raycasts, doors      (no raylib)
src/game      player, interaction, game state      (no raylib)
src/platform  window, input, user-data paths
src/render    meshes, shaders, render targets, post
src/assets    file parsing, validation, GPU upload
src/audio     playback
src/ui        menu, HUD, debug overlay
src/main.cpp
shaders/gl330/  tools/  levels_src/  tests/  third_party/  .github/workflows/
```

- `core`, `world`, `game` and all file parsing/validation form a `game_core` library that
  links into tests with no window and no raylib.
- OS-specific calls appear only in `src/platform` and the build files.
- Input seam: the platform layer fills a `PlayerInput` struct (move, look, buttons). The
  game reads only that, so keyboard/mouse and scripted tests are interchangeable. A
  gamepad adapter is deferred and is not part of the current roadmap.
- Output seam: render and audio read game state and never write it. The game emits sound
  cues as events.

## 4. World and simulation

- 1 unit = 1 m. +Y up, -Z forward, right-handed. Unit-test the camera basis.
- One flat floor level. No gravity, jumping, stairs or ramps. Collision is 2D (XZ)
  against boxes.
- Architecture is axis-aligned on a 0.5 m grid. Props rotate in 90 degree steps.
- Player: 0.6 x 0.6 m box, 1.75 m tall, eye at 1.60 m (values in config). Resolve X, then
  Z, with a small skin width. Assert that movement per tick stays below half the
  thinnest collider.
- Doors slide. No swinging doors, because a rotating door is not an AABB. A door's
  collider is a box local to the door and moves with it. A closing door that would
  overlap the player stops and reopens.
- Interaction: camera ray, 2 m reach, nearest hit wins, so walls block it.
- Raycasts return hit, distance, point, normal and collider id.
- Fixed 60 Hz with an accumulator. Clamp frame delta to 0.25 s.
- Render by interpolating between the previous and current tick. Apply mouse look every
  frame, not per tick.
- Latch button presses until a tick consumes them. At 144 Hz many frames run no tick.
- All gameplay randomness comes from one seeded PRNG.
- Later pathfinding: grid A* on a walkability grid built from colliders.

## 5. Rendering

Frame: scene -> internal target -> post pass (internal size) -> integer nearest upscale.

### Internal resolution
- `N = max(1, floor(window_height / 216))`; internal size = window size / N, rounded
  down; leftover pixels are black border. 720p gives 426x240, 1080p gives 384x216, 1440p
  gives 426x240. Every game pixel is the same size on screen.
- Optional 4:3 mode: 320x240, integer-scaled and pillarboxed.
- No MSAA, no mipmaps. FOV setting is vertical.

### Materials and geometry
- One 64x64 PNG per material with repeat wrap. No atlas. UVs come from world position,
  one repeat per metre.
- Merge static geometry per (chunk, material). Props that never move are merged into
  chunks at cook time.
- Cull chunks by frustum and by distance beyond fog end.
- Cut every floor, wall and ceiling along a world-aligned 0.5 m lattice. This gives
  vertex lighting enough resolution, limits warping, and makes neighbouring surfaces
  share vertex positions so snapping cannot open cracks.

### Baked light (offline)
- Ambient + sum over point lights of N dot L x inverse-square falloff windowed to zero
  at the light radius x box shadow test.
- Offset each shadow ray origin off the surface and slightly toward the face centre,
  otherwise corners bake black. Doors do not occlude baked light.
- Cull lights by radius and shadow boxes by spatial grid; pure Python gets slow.
- Gamma space throughout. Vertex RGB stores 0-2x (the shader doubles it) so lamps can
  overbright. Vertex alpha is reserved for later light flicker and is never opacity.

### World shader
- Flashlight per fragment, at the camera position: inner/outer cone, distance
  attenuation, N dot L, no shadow maps. Its range is shorter than fog end.
- Fog per fragment by radial distance, not view depth. Colour, start and end from map.
- Vertex snap:

```glsl
vec4 clip = mvp * vec4(vertexPosition, 1.0);
if (clip.w > 0.05) {
    vec2 grid = internalSize * 0.5 / snapCoarseness;  // 1.0 = one internal pixel
    vec2 snapped = floor(clip.xy / clip.w * grid + 0.5) / grid * clip.w;
    clip.xy = mix(clip.xy, snapped, snapAmount);
}
gl_Position = clip;
```

- Affine texture warp: mix a `noperspective` UV with the perspective-correct UV by
  `affineAmount`. Default 0; include it in the F4 presets so it can be judged by eye.

### Post pass
- Runs at internal size so one dither cell is one game pixel. Apply brightness/gamma,
  then `q = floor(c * 31.0 + bayer) / 31.0` with `bayer = (M4x4 + 0.5) / 16.0`, then
  `out = mix(c, q, quantizeAmount)`.
- Optional subtle vignette, off by default.
- HUD and menu draw into the internal target after the post pass. The debug overlay
  draws at window resolution.

Not allowed: PBR, normal maps, SSAO, shadow maps, deferred, bloom, volumetrics.

### Budgets (ceilings, not targets)
- At most 80k visible triangles and 150 draw calls; peak RAM under 300 MB; no per-frame
  heap allocation in render or collision hot paths.
- 60 fps at 1080p on an Intel UHD 620 class integrated GPU. Software-rendered CI timings
  are not performance data.

## 6. Assets

### One source of truth
`levels_src/<name>.json` holds rooms (grid rectangles with materials), openings, doors,
props, lights, spawn, fog and named camera views. `tools/cook_level.py` generates meshes,
colliders and the runtime map from it, so visuals and collision cannot disagree. Never
hand-edit cooked output. Cooking is a CMake target and is deterministic.

The runtime loads only `.cmesh`, JSON, PNG and WAV/OGG. Never OBJ, FBX or glTF.

### `.cmesh` version 1
Little-endian, written field by field (never `fwrite` a struct):
- `"CMES"`, u32 version = 1, u32 vertex_count (1..65535), u32 index_count (multiple of 3)
- vertices: f32 pos[3], f32 normal[3], f32 uv[2], u8 rgba[4] (36 bytes each)
- indices: u16. raylib mesh indices are 16-bit, so the cooker splits larger meshes.
- File size must equal `16 + 36*V + 2*I`. Reject bad magic, version, counts, size,
  non-finite floats and out-of-range indices before any GPU call.

### Runtime map JSON, version 1
- `name`, `spawn {pos, yaw_degrees}`, `fog {color, start, end}`
- `chunks [{id, bounds_min, bounds_max, parts [{texture, mesh}]}]`
- `colliders [{id, min, max, kind}]`
- `doors [{id, parts, closed_pos, open_pos, box_min, box_max, speed, tint}]`
  (box is local to the door)
- `lights [{pos, color, radius, intensity}]`
- `views [{name, pos, yaw, pitch, flashlight, ui: none|menu|overlay}]`

Moving objects (doors, later pickups) can't use baked vertex light. The cooker samples
one light probe per instance and stores it as `tint`.

### Content
- Procedural textures: stained concrete, dirty ceramic tile, painted metal, rust, dark
  wood, ceiling panel, grime variants. Dark, muted, tileable, readable at 64x64, no baked
  directional light. Write PNGs with `zlib` and `struct`.
- Synthesized WAV: ambient drone loop, fluorescent buzz, door slide/clunk, footsteps, UI
  click. Loops must be seamless.
- Asset paths use forward slashes and exact case. A tool run in CI checks every
  referenced path.
- `asset_licenses.csv` (path, origin, licence, ai_generated, tool) records everything not
  generated by our scripts. `LICENSES.md` covers third-party code.

## 7. Audio, UI, settings

- Master volume and mute; distance attenuation and stereo pan for point sounds.
  `--noaudio` never opens a device.
- Controls: WASD, mouse, Shift to move faster, E interact, F or right mouse for the
  flashlight, Esc to pause and release the mouse, Esc again to resume.
- Settings: volume, mouse sensitivity, invert Y, FOV, brightness, fullscreen/windowed,
  vsync, head bob, vertex snap amount, 4:3 mode.
- Settings file is versioned, written atomically, and stored in the user data directory
  (`%APPDATA%\SignalBelow`; `$XDG_DATA_HOME/signalbelow`, else
  `~/.local/share/signalbelow`). A corrupt or unknown version falls back to defaults.
- Head bob and flashlight sway are subtle and can be turned off.

## 8. Debug tools and CLI

Keys: F1 overlay, F2 collider boxes, F3 noclip, F4 snap/post presets, F5 reload cooked map
and assets (keep the player position if it is still free, else use spawn). The overlay
shows FPS, frame ms, tick, draw calls, visible triangles, loaded meshes and textures,
player position, map name and post settings.

```
--map <path>   --seed <uint>   --noaudio
--headless               no window, GL or audio; simulation only
--smoke-test <ticks>     scripted input, exactly N ticks, check invariants, exit 0 or 1,
                         no wall-clock sleeps
--view <name>            fixed camera and UI state from the map's views
--screenshot <path>      with --screenshot-frame <n> and --exit-after <n>
--stats                  one JSON line: frame ms avg/max, draw calls, triangles, load ms,
                         collider count, errors, GL renderer string
```

## 9. Tests, CI, release

Use a tiny self-contained test harness, not a framework.

- Unit tests: math and camera basis; ray/box (hit, miss, parallel, inside, normals); a
  long seeded random walk never penetrates; accumulator, clamp and latched presses; RNG
  reproducibility; `.cmesh` round trip and corrupt/truncated files; map validation;
  exact-case paths; settings round trip and corrupt file.
- Cooker checks that fail the build: T-junctions in architecture, missing references,
  oversized mesh, spawn inside a collider, open door still blocking its doorway.
- Headless smoke test: walk into a wall; be stopped by a closed door; open it with E;
  walk through; try to close it while in the doorway; toggle the flashlight; reload the
  map. Prove it can fail: a fixture with a missing wall collider must exit nonzero.
- Render checks (Linux): capture every view; fail if an image is near-black, shows the
  magenta missing-texture colour, or looks the same with the flashlight on and off.
- Compiler warnings are errors in our code (`-Wall -Wextra -Werror`, `/W4 /WX`);
  `third_party` is excluded.

GitHub Actions. Do not use `ubuntu-22.04`; it is being retired.

1. Windows x64: Debug and Release, unit tests, headless smoke test. Hosted runners have
   no GPU, so report rendering as untested there unless you add Mesa.
2. Linux on `ubuntu-24.04`: Debug with ASan and UBSan, unit tests, headless smoke test,
   render checks under `xvfb-run -a -s "-screen 0 1280x720x24"`.
3. Linux release: build inside the Steam Linux Runtime 4.0 SDK container
   (`registry.gitlab.steamos.cloud/steamrt/steamrt4/sdk`, pinned). These binaries need a
   recent glibc outside Steam. If we also sell outside Steam to older distros, tell me,
   because that needs an older build target.

The Windows release links the static MSVC runtime. Each CI run uploads the playable
Windows and Linux builds (with their assets), screenshots and logs as artifacts.

## 10. Known traps

- Your memory of the raylib API is probably older than 6.2. Read the vendored headers and
  default shaders before calling anything or naming a uniform or attribute.
- Esc closes a raylib window by default: call `SetExitKey(KEY_NULL)`.
- Render textures draw upside down unless the source rectangle height is negative.
- `UnloadMaterial` also unloads its shader and textures. Give shared resources one owner.
- `UnloadMesh` frees the CPU arrays, so allocate them with raylib's `MemAlloc`.
- Windows user folders can contain non-ASCII characters. Use a UTF-8 active code page
  manifest and test a path like that.

## 11. Gates

**Gate 0, skeleton.** Repo, vendored raylib, CMake presets, `game_core` and test binary,
a window that clears to a colour, `--screenshot`, `--exit-after`, all three CI jobs.
Pass: CI green. If you cannot push, pass local checks and tell me exactly what to push.

**Gate 1, the look.** One room cooked from `levels_src`: textures, light bake, `.cmesh`,
loader, world shader, fog, flashlight, post pass, free-fly camera, views, `--stats`.
Pass: capture and open four views (lit doorway with flashlight; mixed coloured light;
close-up of joints and texture repeat; same room with flashlight off). At most four
rounds of visual fixes, then stop for my approval of the look.

**Gate 2, play.** `PlayerInput`, fixed step with interpolation, collision, raycast,
sliding door, collider view, headless smoke test. Pass: unit tests and smoke test,
including the must-fail fixture.

**Gate 3, sandbox.** About 20 x 20 m: intake, treatment and storage rooms plus an
L-shaped hall, at least two doors, trim, columns, pipes, vents, beds, tables, shelves,
lockers; sickly green, warm tungsten and cold blue emergency lamps; audio; pause menu and
saved settings; F1, F4, F5. Pass: all checks, screenshots including menu and overlay,
stats.

Out of scope for gates 0-3: enemy, inventory, puzzles, save games, gamepad, CRT filter,
Blender, story.

## 12. Report after each gate

- What you built.
- Commands you ran and their results, and what is configured but not run.
- Measured stats with the GL renderer string.
- Screenshot paths and an honest critique.
- Deviations, risks, and what I should check by hand (mouse feel, audio, Windows).

## 13. Post-gate-3 milestones

- M2, enemy graybox: noise events, grid A*, patrol/investigate/search/chase, wall-muffled
  audio, fail and retry. The question to answer: is it tense?
- M3: one item/key puzzle with a minimal inventory.
- M4: enemy AI polish, save/load and packaging. Gamepad support is deferred; do not
  implement it unless requested separately.
- M5: pacing, scares, art pass, CRT filter, Blender import.

## 14. Built after M5

Where this section differs from an earlier one, this section wins.

- M6: stealth awareness and crouching; flashlight battery, spare batteries and throwables;
  inventory screen; settings split into video, audio and controls pages.
- M7: thrown bottles fly and make noise where they land.
- M8: hiding nooks, readable notes, enemy body variants and a collectible flashlight.
- M9: switches, trigger zones, objectives and flag-sealed doors, all set in level data;
  a searching enemy may check a nook.

The story and final design are undecided. The premise in section 1 is a replaceable
placeholder; follow the story rules in `AGENTS.md`. Later work is proposed, not yet
approved, in `docs/ROADMAP.md`.
