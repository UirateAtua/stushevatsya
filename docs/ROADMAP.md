# Roadmap (proposal, not yet approved)

`SPEC.md` ends at M5. This is the suggested order for what comes after. None of it
needs a story to be decided. Change the order freely.

## Where the game is
One level. Stealth enemy with three body variants, hiding nooks, notes, flashlight and
batteries, thrown bottles, inventory, save/load and settings. M9 adds switches, trigger
zones, objectives and flag-sealed doors, and lets a searching enemy check nooks.

## Next big updates

### M10: more than one level
The biggest blocker for any story: the game can only be one map.
- Exit triggers that load another level; flags and inventory carry over.
- Saves record the level.
- Remove the `relay` waypoints and ids hard-coded in `smoke.cpp` and the tests.
- A second small test level to prove it.
Done when: walk A to B to A, save in B, reload, and both levels keep their state.

### M11: a smarter, more readable enemy
- Debug overlay: vision cone, awareness, current target, last noise.
- A pacing director that sends the patrol nearer after long quiet and away after a chase.
- Sounds that tell the player what it is doing (suspicious, searching, lost you).
- More than one enemy per level.
Done when: a playtester can say why they were caught.

### M12: player options and accessibility
- Key rebinding.
- Captions for important sounds, with direction.
- Brightness calibration screen.
- Field of view and head-bob strength (check which already exist first).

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
