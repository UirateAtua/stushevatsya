# Signal Below — M5 Full Audit Remediation (Round 3)

**Date:** 2026-12-27  
**Baseline:** `signal-below-m5-audit-updated.zip` plus the user's `AUDIT_REPORT_M5.md` (Round 2)  
**Scope:** All Round-2 findings H1, M1–M5, and L1–L13; regression coverage; cooker performance; current build/test evidence.

## Executive summary

The Round-2 remediation backlog is implemented. No critical finding remains. The one high-severity render-check defect is addressed with a dedicated fail-screen UI threshold and per-capture metrics. All five medium findings are fixed. Low-priority items are either fixed or explicitly documented as intentional/future-content constraints (relay-specific smoke waypoints and modulo-2^32 event counters).

The shadow-grid cooker is byte-identical to the brute-force reference for all 139 relay output files and is 8.02x faster in a same-process benchmark in this environment. Core tests pass in GCC Debug, GCC Release, GCC ASan/UBSan, and Clang 17 builds.

## Remediation status

| Finding | Status | Change / disposition |
|---|---|---|
| H1 — `failed` view too dark for world threshold | Fixed | `check_views.py` has separate UI thresholds (mean 6.0, lit 3.5%) and reports mean luma, lit fraction, and magenta coverage. CI marks `out/failed.png` as UI. World threshold remains 8.0 / 15%. |
| M1 — enemy opens locked doors | Fixed | `DoorState::locked`, enemy skip, player-only item unlock, direct open-target guard, and save validation prevent keyed-door bypass. |
| M2 — shadow blockers scanned linearly | Fixed | `ShadowBoxGrid` indexes blockers in 2 m XZ cells and traverses ray segments with bounded DDA. Endpoint boundary handling prevents traversal overshoot; cooked output matches brute force byte-for-byte. |
| M3 — scare trigger swallowed during another pulse | Fixed | Trigger volumes latch pending beats; pending state is serialized and validated in save format v3. Scares fire after the active pulse without requiring re-entry. |
| M4 — deeply nested JSON can exhaust stack | Fixed | A quote/escape-aware pre-scan rejects nesting deeper than 128 before calling recursive cJSON; conversion also enforces the same depth cap. Duplicate-key detection now uses a per-object hash set rather than a quadratic scan. |
| M5 — render checker has no dark-scene headroom/metrics | Fixed | World/UI thresholds are class-specific; metrics and active thresholds are printed for every image and appear in CI logs. |
| L1 — cooked-content tests silently skip | Fixed | Optional skips emit an explicit named `SKIP` message. After cooking, the relay integration test runs with no skips. |
| L2 — dead code | Addressed | Unused door-tick wrapper removed. FreeCam math remains only as a documented raylib-free camera utility used by tests. |
| L3 — redundant menu branch | Fixed | Shared main-menu confirm handling is consolidated before title/pause-specific actions. |
| L4 — fixed `.tmp` collision | Fixed | Save/settings writes call `atomic_write_file`, which exclusively creates unique sibling temp files (`O_EXCL` on POSIX, `CREATE_NEW` on Windows), flushes, then atomically replaces. Concurrent-writer regression added. |
| L5 — retry deep-copies RuntimeMap | Fixed | Retry moves the owned map into reinitialization and restores it on failure instead of copying all map vectors. |
| L6 — navigation build scans every obstacle per cell | Fixed | Agent-expanded obstacle AABBs are rasterized directly over covered grid cells. A regression compares output against the naive reference. |
| L7 — leaving noclip can embed player in wall | Fixed | Noclip exit checks collider overlap and recovers to spawn; it refuses to strand the player if even spawn is blocked. |
| L8 — fail screen opens pause menu | Fixed | Escape/pause is ignored while failed; retry remains available through the documented controls. |
| L9 — every pickup uses key geometry | Fixed | Pickup source data supports `key`, `small_box`, and `keycard` shapes with shape-specific geometry and interaction bounds. |
| L10 — scare/audio cue list duplicated | Fixed | `src/game/sound_catalog.def` is the canonical cue/loop list. C++ enums/bank metadata and Python audio/checker/cooker consumers derive from it. |
| L11 — smoke script encodes relay geometry | Deferred by design | Source and decisions explicitly document its relay-specific waypoints/index. Generalization is scheduled when a second playable map exists; no second map currently exists to validate a generic route schema. |
| L12 — uint32 event counters wrap | Documented invariant | Unsigned wrap is intentional and modulo-consistent. The report/decision log warns not to reset `written`, cursors, or ring lookups independently. |
| L13 — tint values too permissive | Fixed | Door and pickup tint channels are range-checked to 0..8 during map parsing. |

## Cooker acceleration evidence

The relay was cooked once with the uniform-grid path and once with the brute-force reference path from the same Python process and identical inputs. All output files were compared byte-for-byte.

| Metric | Grid | Brute force |
|---|---:|---:|
| Shadow rays | 62,421 | 62,421 |
| Candidate AABB tests | 749,407 | all-box scan |
| Brute-force fallback rays | 0 | n/a |
| Cook time | 0.851 s | 6.825 s |
| Output files | 139 | 139 |
| Different files | 0 | 0 |

**Measured speedup: 8.02x.** This is a cooker micro-benchmark on the current environment, not a claim about game frame time. The cooked relay contains 21 chunks, 130 colliders, 3 doors, and 5,596 static faces.

## Verification performed

- GCC 14 Debug core-only build: passed.
- GCC 14 Release core-only build: passed.
- GCC 14 AddressSanitizer + UndefinedBehaviorSanitizer core-only build: passed.
- Clang 17 Debug core-only build: passed.
- CTest: 6/6 passed in each of those four configurations.
- Cooked relay unit integration: **1,974 checks, 0 failures, 0 optional-content skips** in Debug, Release, ASan/UBSan, and Clang build directories.
- All eight graphical/client C++ translation units passed GCC `-Wall -Wextra -Wpedantic -Werror -fsyntax-only` checks.
- `python3 -m py_compile tools/*.py`: passed.
- Blender source validator and self-test: passed (3 interchange mesh references validated).
- Asset checker and self-test: passed; 138 map parts and all 11 required views validated.
- View checker self-test: passed, including fail-UI-vs-world threshold cases.
- Cooker safety self-test: passed, including shadow-grid/brute-force comparisons, endpoint-boundary rays, and zero fallback on its deterministic test set.
- Fresh asset cook: passed; 62,421 rays and zero shadow-grid fallback rays.
- Concurrent atomic-write regression: passed; a concurrent reader observed only complete writer payloads, and no temporary siblings remained.
- Final 273-file ZIP was extracted into a clean directory, configured and built with the core-only preset, then cooked from source. Before cooking, the three content-dependent checks printed explicit named skips; after cooking, CTest passed 6/6 and the unit executable reported 1,979 checks, 0 failures, and 0 skips.

## Verification limits

1. **Graphical link/render was not repeated in this environment.** `cmake --preset linux-debug` stops during GLFW configuration because the container lacks `Xrandr.h` / the XRandR development package. C++ client translation units pass strict syntax-only checks, but this is not a linked graphical build or actual GL/shader render. The CI render job is wired to apply the UI threshold to `failed.png`; run that job to record the new capture metrics.
2. **Blender was not installed.** The source validator and checked-in SBMESH interchange passed validation/cooking, but the Blender exporter has not been executed inside Blender in this environment.
3. **Windows/MSVC was not built here.** The Win32 `CREATE_NEW` / `MoveFileExW` code path is implemented but needs the Windows CI job for toolchain/runtime confirmation.
4. **No CI run was initiated** because this extracted project has no Git metadata or connected repository access.
5. **No representative-hardware game profiling was performed.** The 8.02x result is limited to level baking; do not infer runtime FPS improvements from it.

## Files and areas changed

- Core/world/game: keyed-door state and validation; pending scare persistence; retry map ownership; noclip recovery; fail-screen pause handling; JSON depth and duplicate-key complexity guards; tint bounds; null-checked command-line argument parsing; duplicate smoke-state reset removed.
- Platform/file I/O: exclusive unique temporary files for atomic settings/save writes.
- Cooker/content: 2 m shadow-blocker grid and bounded traversal; data-driven pickup mesh shapes.
- Audio catalog: new canonical `src/game/sound_catalog.def` and Python reader `tools/sound_catalog.py`; updated audio generation and runtime cue/loop metadata.
- Validation/CI/docs: per-class view thresholds and metrics; visible cooked-test skips; workflow/README changes; updated `AGENTS.md`, `DECISIONS.md`, and this report.

No third-party dependency source was modified. The project archive had no `.git` directory, so no Git commit could be created.
