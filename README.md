# SIGNAL BELOW

A small first-person horror game in a PSX / early-3D style, for Windows and Linux.
C++17 and raylib 6.2. The title is temporary.

**Status:** Gate 3 (sandbox). One ~20 x 20 m cooked level (`relay`) with intake,
treatment and storage rooms off an L-shaped hall, three sliding doors, props,
lights, synthesized audio, a startup main menu and pause/settings menu with saved
settings, fullscreen by default, head bob, 4:3 mode, and F1/F2/F3/F4/F5 debug
controls.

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
  --require-view storage --require-view hall \
  --require-view menu --require-view overlay
```
`cook` generates `assets/textures/*.png` with `tools/gen_textures.py`, synthesizes
`assets/audio/*.wav` with `tools/gen_audio.py`, and cooks every `levels_src/*.json`
into `assets/maps/<name>/map.json` plus `.cmesh` files. The checker verifies every
referenced texture/mesh path component by component with exact case, 64x64 PNG
textures, all six runtime WAVs as 16-bit mono PCM, unique view names and required
views. It and `tools/check_views.py` both have `--self-test` runs in `ctest`.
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
The game starts at the title menu (Start Game, Settings, Controls, Quit to desktop)
with the mouse free; Esc does not dismiss it. Starting the game captures the mouse.
Mouse looks, `W/A/S/D` moves, `Shift` moves faster, `E` interacts (opens/closes a
door under the crosshair within 2 m), `F` or right mouse toggles the flashlight, and
`Esc` pauses and releases the mouse. With the menu open, `W/S` or arrows move, `A/D`
or arrows change values, `Enter`/`Space` confirms, and `Esc` goes back or resumes play.

The pause menu has Resume, Settings, Controls and Quit to desktop; Start Game replaces
Resume on the title menu. Settings cover master volume, mute, mouse sensitivity, invert
Y, FOV, brightness, fullscreen/windowed (fullscreen by default), VSync, head bob/
flashlight sway, vertex snap amount and 4:3 mode. Changes apply immediately and are
saved atomically (temporary file plus replace) as versioned JSON in
`%APPDATA%\SignalBelow\settings.json` on Windows, or
`$XDG_DATA_HOME/signalbelow/settings.json` (else
`~/.local/share/signalbelow/settings.json`) on Linux. A missing file uses defaults; a
corrupt or unknown-version file warns and falls back to defaults.

Debug keys: `F1` toggles the overlay (FPS, frame ms, tick, draw calls, visible
triangles, loaded meshes/textures, player position, map, noclip, post settings);
`F2` toggles static/door/player collider boxes; `F3` toggles noclip (`Space`/`Ctrl` or
`C` for vertical movement); `F4` cycles post presets (default, clean snap, affine warp,
raw); `F5` reloads the cooked map, GPU assets and audio, keeping the player position if
it is still free (else spawn). 4:3 mode renders at 320x240 and integer-scales with
pillarbox bars.

## Audio
`tools/gen_audio.py` writes deterministic 16-bit mono WAVs: an 8 s seamless ambient
drone loop, a 2 s seamless fluorescent buzz loop placed at up to four cold-blue lamps,
and one-shots for door slide, door clunk, footsteps and UI clicks. Master volume and
mute apply to everything; point sounds use distance attenuation (20 m range) and stereo
pan. `--noaudio` and `--headless` never open an audio device; if no device can be opened
the game warns and continues silently.

## Headless smoke test
`--smoke-test` runs scripted input with no window, GL or audio and exits 0 or 1. It walks
into a wall, is stopped by the closed door, opens it with `E`, walks through, tries to
close it while standing in the doorway, toggles the flashlight and reloads the map.
```
./build/linux-debug/bin/signal_below --headless --smoke-test 600 \
  --map assets/maps/relay/map.json --stats
python3 tools/check_smoke.py --binary build/linux-debug/bin/signal_below \
  --map assets/maps/relay/map.json --ticks 600
```
`tools/check_smoke.py` runs the valid smoke test and then a must-fail fixture made by
removing `wall_0` from a temporary copy of the cooked map; that run must exit nonzero.
`ctest` includes the valid smoke test once `assets/` has been cooked (it is skipped before
cooking). On Windows use `build\windows-x64\bin\Release\signal_below.exe`.

## Views and render check (Linux, needs xvfb, libgl1-mesa-dri and Python 3.10+)
The map defines ten views: `lit_doorway`, `lit_doorway_off`, `mixed_light`, `joints`,
`intake`, `treatment`, `storage`, `hall`, `menu` and `overlay`.
```
cmake --build --preset linux-debug --target cook
mkdir -p out
for view in lit_doorway lit_doorway_off mixed_light joints intake treatment storage hall menu overlay; do
  LIBGL_ALWAYS_SOFTWARE=1 ASAN_OPTIONS=detect_leaks=0 \
    xvfb-run -a -s "-screen 0 1280x720x24" \
    ./build/linux-debug/bin/signal_below --view "$view" --noaudio \
    --screenshot "out/$view.png" --screenshot-frame 5 --exit-after 8 \
    --stats > "out/stats_$view.json" 2> "out/render_$view.log"
done
python3 tools/check_views.py out/lit_doorway.png out/lit_doorway_off.png \
  out/mixed_light.png out/joints.png out/intake.png out/treatment.png \
  out/storage.png out/hall.png out/menu.png out/overlay.png \
  --pair out/lit_doorway.png out/lit_doorway_off.png
python3 tools/check_views.py --self-test
python3 tools/check_assets.py --self-test
```
`check_views.py` fails on near-black captures, magenta missing-texture pixels or a
flashlight on/off pair that looks the same. To test 4:3 from startup, write a valid
settings file with `"four_three_mode": true` under a temporary XDG data directory.

## Documents
- Design and milestones: [docs/SPEC.md](docs/SPEC.md)
- Rules for coding agents: [AGENTS.md](AGENTS.md)
- Implementation choices: [DECISIONS.md](DECISIONS.md)
