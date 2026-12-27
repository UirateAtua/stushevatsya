# Signal Below — M5 repository audit

**Audit date:** 2026-12-27  
**Starting point:** `signal-below-m5-complete.zip`

## Scope and review method

The starting archive contains 270 files: 86 project-authored files and 184
vendored dependency files. The first-party files were reviewed individually
across application source, headers, tests, build configuration, CI, shaders,
level data, asset-generation tools, Blender interchange, documentation, and
licensing records. The vendored tree was inventoried by component and version,
and its top-level and embedded license notices were checked; no upstream
vendored source was modified.

The audit covered correctness, malformed-input handling, path containment,
resource limits, deterministic behavior, build reliability, test coverage,
asset cooking, and maintainability. Changes were made where a concrete issue
could be demonstrated and regression-tested. No broad algorithm rewrite was
made without profiling evidence.

## Fixed findings

### Critical / correctness

- `tools/blender/export_sbmesh.py`: `export_object()` used `transform` before
  defining it. It now initializes the object's world 3x3 transform before
  determinant, inverse-transpose normal, and vertex calculations. The static
  Blender-source checker verifies this ordering even when Blender is absent.
- `tools/cook_level.py`: identifiers used in generated asset filenames are now
  restricted to a filename-safe alphabet and length. This covers map, room,
  opening, prop, door, pickup, scare, and material identifiers.
- `tools/cook_level.py`: level and asset paths are checked after real-path
  resolution, rejecting symlink escapes outside the project tree.
- `tools/cook_level.py`: room generation has a 50,000-cell budget; JSON numeric
  inputs reject booleans, non-finite values, huge integers, and out-of-range
  values before float conversion.
- `tools/cook_level.py`: map generation now uses a staging directory. A new map
  replaces the previous cooked map only after all mesh parts and `map.json`
  have been written successfully. This avoids destroying a known-good map on a
  failed cook.

### High: resource bounds and malformed inputs

- `src/assets/json.cpp` and `src/assets/map.cpp`: 64 MiB file limits are checked
  before allocating full file buffers; parsed map scalars and float conversions
  are finite and range-bounded.
- `src/assets/cmesh.cpp`: cooked mesh parsing, file reads, and serialization
  reject assets larger than 16 MiB.
- `src/game/settings.cpp`: the 64 KiB settings-file cap is enforced before
  allocating and reading the file; JSON numbers must fit in the float range.
- `src/world/navigation.cpp`: navigation grids are limited to 4,194,304 cells;
  non-finite and extreme world coordinates no longer risk unsafe float-to-int
  conversion when mapped to grid coordinates.
- `tools/check_assets.py` and `tools/check_blender_assets.py`: referenced files
  are checked for exact case, file type, size, and symlink containment. Blender
  mesh input has a 16 MiB cap.

### Build portability

- Removed an unused `kDegToRad` constant found by the Clang 17 strict-warning
  build. GCC and Clang now both pass the core `-Werror` configuration.
- Added regression tests for unsafe IDs, symlink escapes, large files, invalid
  numeric values, navigation-grid limits, Blender-export source ordering, and
  transactional cooked-map replacement.

## File groups reviewed

- Root/project metadata: `.gitignore`, `AGENTS.md`, `README.md`, `DECISIONS.md`,
  `LICENSES.md`, `asset_licenses.csv`.
- Build and CI: `CMakeLists.txt`, `CMakePresets.json`, `cmake/utf8.manifest`,
  `.github/workflows/ci.yml`.
- Runtime C++: all files under `src/` (core, assets, game, world, platform,
  audio, rendering, UI, and application entry point).
- Tests: `tests/test_main.cpp` and Python checker self-tests.
- Tools: all scripts under `tools/`, including texture/audio generation,
  level cooking, asset/view/smoke checks, and Blender export/build scripts.
- Content: `levels_src/relay.json`, the Blender interchange under
  `level_assets/`, and all five GLSL shaders under `shaders/gl330/`.
- Third-party: 184 files under `third_party/`; raylib 6.2.0 and cJSON 1.7.19
  were confirmed from their version headers. License notices are collected in
  `LICENSES.md` and the dependency license files.

## Verification performed

- GCC  Debug core build: passed.
- GCC Release core build: passed.
- GCC AddressSanitizer + UndefinedBehaviorSanitizer core build: passed.
- Clang 17 strict-warning core build: passed.
- CTest: 6/6 passed in all four build configurations.
- Unit executable: 1,072 checks, 0 failures in Debug, Release, ASan/UBSan,
  and Clang builds.
- All renderer/client C++ translation units passed strict syntax-only checks
  with `-Wall -Wextra -Wpedantic -Werror`.
- Python tool syntax checks and cooker, Blender-source, and asset-checker
  self-tests passed.
- Fresh `cook` target regenerated textures, WAVs, and the relay map.
- Asset checker validated all 138 map parts and all 11 required views.
- The staged cooker replacement path passed its regression self-test.

## Remaining verification limits and follow-ups

1. **Graphical build/render:** this environment lacks the Linux XRandR
   development headers, so the full raylib application could not be linked or
   launched here. Renderer/client C++ syntax checks passed, but that is not a
   substitute for a real OpenGL run. CI installs the X11/XRandR/OpenGL packages
   and has a screenshot-render job; run that job before release.
2. **Blender execution:** Blender is not installed in this environment. The
   exporter passed Python syntax and AST/source checks, and the checked-in
   Blender interchange passed validation and cooking, but the exporter has not
   been run inside Blender here.
3. **Shader compilation:** no standalone GLSL compiler is installed here. The
   five shader files were reviewed, but actual driver compilation is still
   best verified by the CI render job on the target platforms.
4. **Concurrent settings/save writes:** the two atomic-save call sites still
   use a fixed sibling `.tmp` filename. A second game instance writing the same
   file at the same time can collide with that temporary path. A follow-up
   should move both call sites to unique, exclusively-created temporary files
   (and optionally enforce a single-instance lock).
5. **Performance profiling:** the audit added resource ceilings and avoided
   speculative algorithm rewrites. Frame-time, memory, and asset-load profiling
   on representative target hardware is still needed before claiming a runtime
   performance optimization.
6. **Imported art licensing:** current runtime textures/audio are generated
   procedurally, so `asset_licenses.csv` is only a header. Add a source, author,
   and license record for every externally sourced texture, model, sound, or
   font introduced later.

## Dependency and CI notes

The project currently vendors raylib 6.2.0 and cJSON 1.7.19. The CI workflow's
`actions/checkout@v7` and `actions/upload-artifact@v7` references are valid
upstream major versions as of this audit. Dependency code was not patched.
