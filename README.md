# SIGNAL BELOW

A small first-person horror game in a PSX / early-3D style, for Windows and Linux.
C++17 and raylib 6.2. The title is temporary.

**Status:** Gate 0. The program opens a window filled with one colour.

## Get a build without installing anything
Open the repository's **Actions** tab, pick the latest successful run, and download
`signal-below-windows-x64` or `signal-below-linux-x64` from **Artifacts**.

## Build it yourself
Needs CMake 3.25 or newer and a C++17 compiler. raylib is included in `third_party/`.

### Windows (Visual Studio with the C++ workload)
```
cmake --preset windows-x64
cmake --build --preset windows-release
ctest --preset windows-release
build\windows-x64\bin\Release\signal_below.exe
```

### Linux (Ubuntu or Debian)
```
sudo apt-get install cmake g++ ninja-build libx11-dev libxrandr-dev libxinerama-dev \
  libxcursor-dev libxi-dev libgl1-mesa-dev
cmake --preset linux-release
cmake --build --preset linux-release
ctest --preset linux-release
./build/linux-release/bin/signal_below
```

`linux-debug` is the same with AddressSanitizer and UBSan.
`core-only` builds the library and tests without raylib, X11 or OpenGL.

## Options
```
--screenshot <file.png>   save one frame as a PNG
--screenshot-frame <n>    frame to save (default 5)
--exit-after <n>          quit after n frames
--help
```

## Render check (Linux, needs xvfb, libgl1-mesa-dri and Python 3.10+)
```
xvfb-run -a -s "-screen 0 1280x720x24" ./build/linux-release/bin/signal_below \
  --screenshot clear.png --exit-after 10
python3 tools/check_screenshot.py clear.png --size 1280x720 --color 26,38,36
```

Asset cooking does not exist yet; it arrives with Gate 1.

## Documents
- Design and milestones: [docs/SPEC.md](docs/SPEC.md)
- Rules for coding agents: [AGENTS.md](AGENTS.md)
- Implementation choices: [DECISIONS.md](DECISIONS.md)
