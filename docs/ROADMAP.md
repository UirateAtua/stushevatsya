# Roadmap (proposal, not yet approved)

`SPEC.md` ends at M5. This is the suggested order for what comes after. None of it
needs a story to be decided. Change the order freely.

## Where the game is
M18 closes the first systemic tension loop: pencil edits make noise, locked doors stop
enemy pathing, and a player who stays unreachable risks losing the newest pencil line.
M19 adds validated death checkpoints, reliable audio after retry, and physical collision
for the authored floor-standing props. The final subjective go/no-go still depends on a
first-time-player session.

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

### M13: feel and content tools — implemented
Hiding/exit camera transitions now interpolate position and look, with a duck/stand
motion and a movement lock until leaving is complete. Room floor materials cook into
non-overlapping concrete/tile/metal/wood footstep zones with separate crouch/walk/sprint
noise radii and distinct one-shot timbres. Authored 3D ambient zones stream pipe, drip
or ventilation loops with distance fade and wall transmission.

Expanded the Y-up low-poly source library from 53 to 66 models: a faceless default
workwear character, maintenance/patient variants, improved creature source meshes and
reusable industrial/medical props. Selected new geometry is placed in both generic test
maps and passes the same source-asset validation/cook pipeline.

The defaults are initial authored values; real Windows/Linux play sessions should still
tune detection, hide-search chance, battery life, footstep radii and ambient balance.

### M14: character and geometry quality — implemented
Rebuilt the faceless default workwear, maintenance and patient figures with shaped low-poly
geometry rather than a stack of boxes. The source generator now supports faceted
ellipsoids, tapered tubes and bounded convex polygon meshes. Added worn-cloth, pale-skin,
scuffed-leather and aged-medical-plastic textures, and made both generator and Blender
source validation check the shared material catalog.

The library now contains 70 models / 820 primitive entries. Four new medical/facility
props (bed, oxygen console, overhead pipe tray and crash cart) are placed in the Relay
and Annex fixtures. Stalker/crawler source meshes also gain more organic volumes and
tapered appendages. Static character source meshes remain set dressing; live enemy rigs
remain procedural, and the first-person player remains invisible by design.

### M19: checkpoints, retry audio and physical set dressing — implemented

The active death checkpoint is captured at game start, after a level transition and when
a marked trigger fires. Retry restores the validated floor/campaign snapshot, preserves
inventory and plan edits, and respawns authored enemies at their spawn points. Save format
moves from version 12 to 13. The live sound-event ring is retained across retry, while
audio and caption cursors recover from queue resets and overruns. The Relay fixture drops
four loose decor meshes and gives the remaining floor-standing props static AABB collision;
the Annex bed and crash cart are also collidable.

### M20: phones, story events, plan notes and enemy wake — implemented

The first five minutes are playable in the new grey-box prologue. Answer the night-desk
phone, hear the caller's line and disconnect, then the foreman's three approved radio
lines in order. The plan reveals the city-plan note after the call. Erase the drawn
reception partition, cross into the corridor and draw it back from the far side; the
inked stair cap rises, a two-hit knock fires and the dormant stalker wakes. Phone, line,
trigger-sound, plan-note and wake-flag fields are validated by the cooker and runtime.
Story queues and their active timer round-trip in save version 15. A standard-library
puzzle checker searches room movement and pencil-wall states and runs in CTest and CI.

The grey-box prologue is the opening gameplay slice, not the finished floor art pass.
The relay, annex and plan-test maps remain technical fixtures, not story canon.

## Surveyor (M15 onward): implementation in progress

The game is now designed: see `DESIGN.md`. Milestones M15-M28, each with their pass test,
are in section 14 of `TECHNICAL_DESIGN.md`. M18 remains the subjective go/no-go point.

## Housekeeping, between updates
- Play on a real Windows PC and check frame rate, mouse feel and readability.
- Split `game.cpp`, `save_game.cpp` and `test_main.cpp` by system.
- Content-dependent CTest cases emit explicit named skip reasons before cooking and
  execute after the cook step in CI.
- File-by-file source and content audit through M14 completed on 2026-12-28; see
  `AUDIT_REPORT.md` for findings, fixed issues and remaining verification limits.

## Decisions for the owner
- Should an enemy that watched you hide almost always find you? It does now.
- The creature variants are fairly specific designs, and `AGENTS.md` bans themed
  monsters until the story exists. Keep them as placeholders, or simplify?
- Story: decided on 2026-12-29, see `DESIGN.md`.
