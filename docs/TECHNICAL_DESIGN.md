# Technical design: Surveyor

Implements [DESIGN.md](DESIGN.md) on the M14 code. Written against `main` at `c733775`.
`SPEC.md` and `AGENTS.md` still govern how the work is done.

## 1. Approach

A pencil wall is a **draft wall**: a slot authored in level data, cooked like a door, and
switched on and off at run time. No mesh is built and no light is baked during play. The
same entity covers the ink wall that closes the entrance, your mother's line and the
finale's three traced sides.

Checked on the baseline (Linux, `SB_BUILD_GAME=OFF`, Release): the core builds, both
levels cook and all 7 CTest tests pass. On the cooked relay map (42x41 nav grid, 131
colliders) `nav_build` takes about 2.5 us and one `nav_find_path` about 6 us, so rebuilding
navigation after every edit is cheap.

Not changed: fixed 60 Hz, one flat floor, axis-aligned boxes, no new dependencies, no
raylib in `game_core`.

## 2. Gaps in the current code this design must close

| Gap | Where | Effect if left |
| --- | --- | --- |
| Retry builds a fresh `GameState` for the current map only | `game_retry`, `src/game/game.cpp` | A death drops inventory, flags and other floors |
| Doors, locked ones included, are not in the nav grid | `world_init`, `src/world/world.cpp` | She paths through a door she cannot open, so "no way to you" is wrong |
| Saves require enemy `active` to match the map | `game_save_to_json`, `src/game/save_game.cpp` | An enemy that arrives later cannot be saved |
| Message triggers show one line each, the last one winning | `game_tick` | A three-line radio call cannot play |
| Exits have no requirement and always load a map | `MapExit`, `src/assets/map.h` | No endings |

## 3. Level data

New optional keys in `levels_src/<level>.json`. A map without them behaves as today.

```json
"line_stock": 3,
"smudge_seconds": 20,
"draft_walls": [
  { "id": "w_fuse", "rect": [6.0, 4.0, 8.0, 4.5], "material": "painted_metal",
    "kind": "pencil", "drawn": true, "set": false, "pair": "",
    "requires_flag": "", "drawn_flag": "", "erased_flag": "" }
],
"plan_goals": [ { "drawn": ["r1", "r2", "r3"], "erased": ["w_old"], "sets_flag": "ward_open",
                  "calm": true, "walk_to": [7, 3] } ],
"plan_notes": [ { "flag": "clue_1", "text_key": "note_1" } ],
"phones": [ { "id": "desk", "pos": [3, 1.3, 4], "ring_flag": "ring_1", "answer_flag": "answered_1", "lure": false } ]
```

| `kind` | Collision | Player can edit | Used for |
| --- | --- | --- | --- |
| `pencil` | While solid | Yes | Ordinary lines; `set: true` marks your mother's line |
| `ink` | While solid | No; appears when `requires_flag` is set | The capped entrance |
| `record` | Never | Yes, once `requires_flag` is set | Her three traced sides |

`set: true` means the line costs nothing while drawn, can never be smudged, and returns
one line to the hand when erased. A wall redrawn there is an ordinary fresh line, so `set`
is run-time state and is saved. `line_stock` is the floor's total, including lines that
start on the plan (a pair counts once, `set` lines not at all). `pair` names a second slot that changes with this one
for the price of one line.

Additions to existing entities:

- `triggers`: `lines` (array of string keys, shown in order), `line_seconds`,
  `checkpoint` (bool), `ending` (`"a"` or `"b"`).
- `exits`: `requires_flag`, `ending`. An exit has either a destination or an ending.
- enemy entries: `wake_flag`. The enemy stays inactive until the flag is set, then
  appears at its spawn.
- `footstep_zones` and `ambient_zones` need nothing new: grating is `metal`, the pump is a
  new ambient loop.

### Cooker (`tools/cook_level.py`)

Emits `draft_walls` (with `parts`, box and probed `tint`, as for doors) and `plan_rooms`
(`id`, `rect`, taken from `rooms`). Each wall records the rooms it touches, derived, not
authored. Wall height is `ceiling_height`, thickness 0.5 m.

It fails the cook when:

- a rect is off the 0.5 m grid, not 0.5 m thick or outside rooms and openings;
- a slot overlaps a static collider, door sweep, prop, pickup, nook, exit, spawn, enemy
  spawn or patrol point, or another slot;
- a `pair` is missing or not mutual, or a flag is unreachable
  (extend `validate_progression_graph`);
- a floor has more than 32 draft walls or 32 plan rooms, or spans more than 24 x 24 m
  (the plan must stay legible at 216 px);
- `line_stock` is below the number of initially drawn non-`set` pencil lines.

`src/assets/map.cpp` repeats the structural checks. Both layers get regression tests.

## 4. World (`src/world`)

```cpp
struct DraftWallState {
    Aabb box;
    float progress = 0.0f;       // 0 sunk .. 1 raised
    float prev_progress = 0.0f;
    bool drawn = false;          // the plan's state; progress follows it
    bool collides = true;        // false for record strokes
    bool set = false;            // old line: free, cannot be smudged
};
// World gains: std::vector<DraftWallState> drafts; std::vector<NavObstacle> static_obstacles;
bool world_draft_solid(const DraftWallState&);   // collides && (drawn || progress > 0)
void world_rebuild_nav(World&);
```

A wall is solid from the tick it is drawn until it has fully sunk. This is deterministic
and needs none of the door's stop-and-reopen logic.

Solid draft walls join: `resolve_axis`, `world_player_overlaps_with_margin`,
`world_raycast`, `world_line_clear`, `world_sound_transmission` and
`world_min_collider_thickness`.

`world_rebuild_nav` feeds `nav_build` the static boxes, solid draft walls and **locked**
doors. It runs when a wall's solidity changes and when a door unlocks. Interior obstacles
do not change the grid's bounds.

`enemy_init` checks patrol reachability, so it runs before initially drawn walls are
applied. The cooker checks them separately.

## 5. Game rules (`src/game/plan.{h,cpp}`, new)

```cpp
struct PlanState {
    bool open = false;
    int cursor = -1;                 // selected draft wall
    int lines_in_hand = 0;
    uint32_t visited_rooms = 0;      // one bit per plan room
    std::vector<uint8_t> order;      // drawn, smudgeable walls, oldest first
    int unreachable_ticks = 0;
};
enum class PlanResult { Drawn, Erased, NotVisited, NoLines, Occupied, NotEditable };
PlanResult plan_toggle_wall(GameState&, int wall, const GameConfig&);
```

`plan_toggle_wall` is the only way a line changes from player input. It checks, in order:
editable kind and flag, a visited adjacent room, stock (to draw), and that neither the
player nor any enemy overlaps either slot of a pair. It then updates `drawn`, stock and
`order`, rebuilds nav, clears every enemy path, emits the sound, and pushes a noise.

`game_tick` gains, in this order:

1. Plan input. While open it behaves like the note overlay: movement, look, flashlight,
   throwing and interaction are locked, and everything else keeps simulating.
2. Mark the player's current room visited.
3. Raise ink walls whose flag has been set.
4. Advance wall progress (1.5 s), rebuild nav when a wall finishes sinking.
5. After enemy ticks: the smudge timer. Every 30 ticks, ask `world_find_path` from each
   active enemy to the player. If none succeeds and `order` is not empty, count up; at
   `smudge_seconds`, erase the last wall in `order`. Any success resets the count.
   A path that ends farther than 1 m from the player counts as failure, because
   `nav_find_path` snaps goals to the nearest walkable cell.
6. `plan_goals`: set the flag once every listed wall is in its state and fully settled.
   A goal with `calm` also ends the hunt: enemies stop sensing and catching, walk to
   `walk_to`, and exits are ignored from then on, so ending B cannot override ending A.

Catching the player, checkpoints and level exits work as now.

## 6. Enemy (`src/game/enemy.cpp`)

- `NoiseKind::Pencil` and `NoiseKind::Phone`, appended after `Impact` so saved values keep
  their meaning. Weights in `noise_weight`: pencil 1.35, phone 1.4.
- A pencil noise is emitted 0.1 m out from the slot face nearest the player. From the
  wall's centre, `world_sound_transmission` would muffle it with the new wall itself.
  Radius 14 m.
- `open_nearby_doors` is unchanged. Locked doors are now nav obstacles, so she no longer
  walks into them.
- `wake_flag`: inactive enemies already skip hearing and ticking. Waking calls
  `enemy_reset_from_map` with the floor's tuning.
- "Later she lingers longer" is per-map `tuning` (`investigate_pause`,
  `search_duration`), no code.
- Lure: a ringing phone with `lure` pushes a `Phone` noise every 3 s. When she comes
  within 1 m it stops ringing.
- Chase tell: while any enemy is in `Chase`, the game emits `LineBusy` at an interval that
  shortens with distance.

## 7. Story events

- **Phones.** A phone rings while `ring_flag` is set and `answer_flag` is not. Answering is
  a new `InteractionKind::Answer` in `game_interaction_target`.
- **Line sequences.** A trigger with `lines` shows them in turn through the existing
  message slot (`GameMessage::Trigger`), then sets `sets_flag`. State: trigger index, line
  index, ticks. Sequences queue, so a later one never cuts off an earlier one. Story lines
  are messages, not sound captions, so the captions setting cannot hide them.
- **Plan notes.** The plan screen prints each `plan_notes` text whose flag is set. No
  state of its own.
- **Triggers on flags.** A "when found" beat is a trigger whose volume is the whole floor
  and whose `requires_flag` is the clue. No new mechanism.
- **Endings.** A trigger or exit with `ending` sets `game.ending` and stops the simulation
  as `failed` does. `main.cpp` draws the ending cards, then the title menu. The save and
  checkpoint are left as they were, so both endings can be tried.

The exit for ending B has no requirement. Ending A comes from the `ward_open` goal, whose
`calm` flag keeps the radio lines safe to play out.

## 8. Checkpoints

```cpp
struct GameCheckpoint {
    CampaignMapState floor;                  // includes draft-wall state
    std::vector<CampaignMapState> others;
    std::vector<std::string> inventory, flags;
    int batteries = 0, throwables = 0;
    bool flashlight_owned = false;
    float battery = 0.0f;
    Vec3 pos;  float yaw = 0.0f;
};
// GameState gains: std::optional<GameCheckpoint> checkpoint;
```

Taken at the end of `game_enter_level`, at `game_start`, and when a trigger with
`checkpoint` fires. `game_retry` initialises the map as now, then applies the checkpoint
with the same validated active-floor restore helper used by `game_enter_level`.
The implementation stores that checkpoint as a standalone versioned save snapshot with
`checkpoint: null`; loading validates the map signature and rejects nested snapshots.
Enemies start from spawn, so a checkpoint can never trap the player in a death loop.

## 9. Saves (M19, `kSaveGameVersion` 12 -> 13)

- `CampaignMapState` gains wall ids, `drawn`, `progress`, the line order, lines in hand,
  visited rooms and answered phones.
- The active floor also saves the smudge count, open sequence, enemy wake state and the
  checkpoint.
- `map_signature` adds draft walls, plan rooms, goals, phones and the new trigger, exit and
  enemy fields.
- Load order: restore walls, rebuild nav, then run the existing player and enemy overlap
  checks.
- Replace the `game.enemy.active != game.map.has_enemy` check with one that allows an
  unwoken enemy.
- The plan is saved closed. M19 stores a separately validated checkpoint snapshot in the
  save; that snapshot must contain `checkpoint: null`, preventing recursive save nesting.
  The existing versioned loader validates it against the active map before accepting it.
  Version 12 saves are rejected, as the loader accepts only the current version. Log it
  in `DECISIONS.md`.

## 10. Input and settings (version 4 -> 5)

- `ControlAction::Plan`, default `Q` (81, unused by the 11 current bindings and accepted
  by `settings_key_bindable`). Migration: if a version 1-4 file already binds 81, give Plan
  the first free letter.
- `PlayerInput` gains `plan` (press), `plan_step_x`, `plan_step_z` (press edges from the
  move keys). `ButtonLatch` latches all three.
- In the plan, a step moves `cursor` to the nearest slot in that direction, north up. `E`
  toggles it. `Q` or `Esc` closes.
- The controls page gains one row; check the 216 px and 240 px layouts.

## 11. Rendering and UI

- `GpuScene` gains `drafts`, loaded like doors. `world_renderer` draws each with a Y offset
  of `(progress - 1) * height` and skips it at progress 0. The opaque floor hides the rest.
  Interpolate with `prev_progress`.
- Record strokes have no mesh.
- `ui_draw_plan(map, info, width, height)` in `src/ui/draw.cpp` draws into the internal
  target after post, as the note overlay does: ink from colliders of kind `wall`, unlocked
  and locked doors, slots by state, traced sides dimmed, the player arrow, tally marks, the
  reason for the last refusal, and the floor's notes wrapped to the panel.
- Budgets hold: at most 32 extra draws of small boxes.
- Known limit: baked light does not change when a wall moves. Keep lamps away from slots
  and check early.
- Koss reuses the `stalker` rig, darkened, plus a headset and trailing cord in the
  procedural rig.

## 12. Audio

Add to `src/game/sound_catalog.def` and `tools/gen_audio.py`: `pencil_draw`,
`pencil_erase`, `wall_grind`, `phone_ring`, `radio_click`, `knock`, `line_busy`, and loops
`line_hiss` and `concrete_pump`. Each cue gets a caption key in `sound_caption_key` and a
string in `data/ui_strings.json`. Audio stays a consumer only.

## 13. Testing

- **Unit** (`tests/test_main.cpp`; split by system first, as `ROADMAP.md` already lists):
  solidity during rise and sink; movement, rays, sound and nav around a wall; every
  `PlanResult`; pairs; `set` lines; smudge timing and order; goals; locked doors in nav;
  wake; sequences; checkpoint retry keeps earlier floors; save round trip with a wall
  mid-rise; corrupt and out-of-range draft fields; settings migration.
- **Cooker self-test:** one failing fixture per rule in section 3.
- **Puzzle check** (`tools/check_puzzles.py`, standard library only): for each floor,
  search every combination of drawn slots the stock allows, flood-fill from the spawn on
  the 0.5 m grid with visited rooms and flags, and fail if the exit is unreachable or a
  reachable state has no way onward. Finds soft-locks without playing.
- **Smoke:** a new fixture `levels_src/drafting.json` with placeholder labels only. Draw, be
  blocked, erase, pass, save, load, die, retry. Include a must-fail variant.
- **Render:** a `plan` view (`ViewUi::Plan`) added to the CI view checks.
- **By hand, on a real Windows PC:** plan legibility, key feel, whether rising walls look
  right, and sound.

## 14. Milestones

One branch and one pull request each, started from the latest `main`.

| Gate | Builds | Done when |
| --- | --- | --- |
| Paper test | Grid on paper, coins for you and her | Three puzzles make you hesitate before drawing |
| M15 | These documents, `AGENTS.md` pointer | Merged |
| M16 | Level format, cooker, map parser, world, nav, debug key | Tests show a drawn wall blocks and reroutes her |
| M17 | Plan state and screen, settings 5, saves 11 | A scripted run draws, is blocked, erases, passes, survives save and load |
| M18 | Pencil noise, locked-door nav, smudge timer, wall sounds | Automated implementation gate; first-time-player tension judgement still needs a hands-on session. **Go or no-go** |
| M19 | Checkpoints | A death loses nothing from earlier floors |
| M20 | Phones, line sequences, plan notes, wake, puzzle check | The first five minutes play in grey-box |
| M21 | Floor 1 finished | A first-time player learns the pencil unaided |
| M22 | Floor 2 | Plays on from floor 1 with progress kept |
| M23 | Floor 3 | Testers finish three floors and want the fourth |
| M24 | Floor 4 | No switch order strands the player |
| M25 | Floor 5, paired slots | Pairs stay in step through save and load |
| M26 | Floor 6 | Testers finish it unaided |
| M27 | Floor 7, goals, record strokes, endings | Both endings reachable from a fresh save |
| M28 | Tuning and release | First play takes at least 2 hours; CI packages run well on a real PC |

The current relay and annex maps stay as test fixtures.
