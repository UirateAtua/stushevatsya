# Decisions

Small implementation choices and why. Locked design rules live in `docs/SPEC.md`.

- 2026-12-25: The spec is kept in `docs/SPEC.md` and `AGENTS.md` stays a short summary,
  so agents don't load the whole design twice.
- 2026-12-25: raylib 6.2 is vendored from tag `6.2`, commit
  `02566453880e06bec97f5b8160fa6fe1e98397ca`, unmodified (only `src`, `cmake` and the
  top-level build and licence files).
- 2026-12-25: The window title is the CMake variable `SB_GAME_TITLE` until the JSON
  loader arrives at Gate 1; then it moves to data.
- 2026-12-25: cJSON is not vendored yet. Gate 0 reads no JSON.
- 2026-12-25: `--screenshot` without `--exit-after` saves the frame and keeps running.
- 2026-12-25: Screenshots are checked on real OpenGL only. raylib's software backend
  returned them with red and blue swapped.
