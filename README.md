# SIGNAL BELOW

A small first-person horror game in a PSX / early-3D style, for Windows and Linux.
C++17 and raylib 6.2. The title is temporary.

**Status:** Gate 2 (play). One cooked room (`relay`) from `levels_src/relay.json`
with the Gate 1 look, plus a first-person player on a fixed 60 Hz simulation with render
interpolation, 2D XZ box collision, raycast interaction, sliding doors, `F2` collider
boxes, `--headless` mode and a scripted smoke test with a must-fail fixture.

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
  --require-view mixed_light --require-view joints
```
`cook` generates `assets/textures/*.png` with `tools/gen_textures.py` and cooks every
`levels_src/*.json` into `assets/maps/<name>/map.json` plus `.cmesh` files. Cooked output
is ignored by git; never hand-edit it.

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

## Player controls (no `--view`)
Mouse looks, `W/A/S/D` moves, `Shift` moves faster, `E` interacts (opens/closes a door
under the crosshair within 2 m), `F` or right mouse toggles the flashlight, `F2` toggles
the collider box view. The flashlight starts on. `Esc` does nothing yet (reserved for the
pause menu in Gate 3); close the window to quit.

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
The map defines four Gate 1 views: `lit_doorway`, `mixed_light`, `joints` and
`lit_doorway_off`.
```
cmake --build --preset linux-debug --target cook
mkdir -p out
LIBGL_ALWAYS_SOFTWARE=1 ASAN_OPTIONS=detect_leaks=0 \
  xvfb-run -a -s "-screen 0 1280x720x24" \
  ./build/linux-debug/bin/signal_below --view lit_doorway \
  --screenshot out/lit_doorway.png --screenshot-frame 5 --exit-after 8 \
  --stats > out/stats_lit_doorway.json 2> out/render_lit_doorway.log
```
Repeat for the other views, then check them:
```
python3 tools/check_views.py out/lit_doorway.png out/mixed_light.png \
  out/joints.png out/lit_doorway_off.png \
  --pair out/lit_doorway.png out/lit_doorway_off.png
python3 tools/check_views.py --self-test
python3 tools/check_assets.py --self-test
```

## Documents
- Design and milestones: [docs/SPEC.md](docs/SPEC.md)
- Rules for coding agents: [AGENTS.md](AGENTS.md)
- Implementation choices: [DECISIONS.md](DECISIONS.md)
