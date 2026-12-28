# Roadmap (proposal, not yet approved)

`SPEC.md` ends at M5. This is the suggested order for what comes after. None of it
needs a story to be decided. Change the order freely.

## Where the game is
M10 connects the generic relay and annex test maps. Authored exits load destination
maps; inventory, flags and campaign resources carry over; previously visited floors
retain their doors, pickups, notes, triggers and scares. Version-10 saves record the
active map and other map checkpoints. M9 progression features remain in place.

## Next big updates

### M10: more than one level — done

Implemented authored map exits with safe destinations, campaign inventory/flags,
per-floor state snapshots, active-map save/load and a generic second test floor.
Cooker/runtime validators and headless tests no longer rely on relay-only smoke
waypoints. The A-to-B, save/reload-in-B, return-to-A round trip passes on Linux and
Windows CI.

### M11: a smarter, more readable enemy — done
Implemented multiple enemies per level, persistent enemy modes, awareness/perception
debugging, adaptive patrol pacing, and spatial audio cues for investigating, searching,
and losing sight of the player. Enemy state is retained across campaign saves.

### M12: player options and accessibility — implemented
Keyboard rebinding with duplicate/reserved-key validation, optional directional captions
for important sounds, and a brightness calibration screen. Existing FOV and head-bob
settings remain available. Settings use version 4 and migrate version 1–3 files.

### M13: feel and content tools
- Animations for hiding and leaving a nook; more nook types (locker, under a bed).
- Footstep sound and noise radius by floor material.
- Ambient sound zones.
- Place the unused asset-library props in the test levels.
- Tune timings from real play: detection time, `hide_check_chance`, battery life.

## Housekeeping, between updates
- Play on a real Windows PC and check frame rate, mouse feel and readability.
- Split `game.cpp`, `save_game.cpp` and `test_main.cpp` by system.
- Run unit tests from a folder where cooked content is found. From `ctest` in some
  build layouts the content tests are skipped silently.
- Finish the file-by-file audit that was started and not completed.

## Decisions for the owner
- Should an enemy that watched you hide almost always find you? It does now.
- The creature variants are fairly specific designs, and `AGENTS.md` bans themed
  monsters until the story exists. Keep them as placeholders, or simplify?
- Story one-pager: where, who, what hunts you and why, how long to play.
