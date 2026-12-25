# SIGNAL BELOW: agent rules

Read `docs/SPEC.md` in full before changing code. It is the design contract; if this
summary and the spec disagree, the spec wins.

## Current state
Gate 1 (the look): one cooked room, procedural textures, baked vertex light, `.cmesh`
loader, world shader (flashlight, fog, snap, affine hook), post pass, free-fly camera,
views and `--stats`. Next is Gate 2 (player, collision, doors, smoke test).

## Working rules
- One gate per session: pass it, commit, report, stop.
- Never claim something built, passed or ran unless you ran that exact check.
- Don't edit the spec or weaken a test without approval.
- Log minor choices in `DECISIONS.md`.

## Easy to break
- `src/core`, `src/world`, `src/game` and file parsing (`src/assets/{json,cmesh,map}.*`)
  never include raylib. `game_core` must build with `SB_BUILD_GAME=OFF`.
- raylib 6.2 is pinned; read the vendored headers. Mesh indices are 16-bit.
- No new dependencies without approval. Python tools use the standard library only.
- Fixed 60 Hz with render interpolation; latch button presses until a tick uses them.
- One flat floor, axis-aligned boxes, sliding doors only.
- Never commit build output, cooked assets (`assets/`) or screenshots (`out/`).

## Commands
```
cmake --preset linux-debug && cmake --build --preset linux-debug && ctest --preset linux-debug
cmake --preset core-only && cmake --build --preset core-only && ctest --preset core-only
cmake --build --preset linux-debug --target cook
```
Windows and render-check commands are in `README.md`.
