# Gamepad adapter

Engine-side glue for the [fallout-gamepad](https://github.com/0x537711/fallout-gamepad) library.
New files here are MPL-2.0; edits inside existing engine files stay under the engine's license.

- `FALLOUT_GAMEPAD=ON` (default) fetches the library (`third_party/fallout-gamepad/CMakeLists.txt`,
  pinned to a commit) and links `fallout_gamepad::sdl2`. `OFF` compiles the entry points in
  `gamepad_adapter.h` as empty inline functions and does not fetch or link anything.
- Bump the library pin by editing `GIT_TAG` in `third_party/fallout-gamepad/CMakeLists.txt`.

## Local development against a library checkout

```sh
WS=~/workspace/FO-1-2-controller
cmake -B build -DCMAKE_BUILD_TYPE=Release \
  -DFETCHCONTENT_SOURCE_DIR_FALLOUT_GAMEPAD=$WS/fallout-gamepad
cmake --build build -j$(nproc)
```

## UI enumeration and screen tags (E03)

- `windowManagerVisit()` (window_manager.cc) walks the window list top-down; `gamepad_ui.cc` builds
  the library's `enum_windows`/`enum_elements` callbacks on it (absolute logical rects, `FGP_EL_*`
  flags, hovered button, tags `mainmenu` and `ifacebar`).
- `GamepadScreenScope` tags: `mainmenu`, `charselect`, `elevator`, `dialogbox`, `credits`, `movie`, `endgame`, `calledshot`, `death`, `editor` (creation mode), `editorplay`, `editorage`, `editorsex`, `editoropts`, `perk`.
- Window tags of the dialogue (S-dialog): the control window `gameDialogWindow` is `dialog`, except
  while it holds a party member's Combat Control panel (`partycontrol`) or Custom panel
  (`partycustom`): `gameDialogGamepadPanel()` reads `dialogMode`. Script-made windows are `script`.
  Host JSON block `dialog`: `open`, `panel`, `party_member`, and the speech's paging
  `reply_too_big`, `reply_page`, `reply_pages` (mirrored from `_gdProcess`'s locals).
- Debug aid: `FGP_DEBUG_DUMP_UI=/path/ui.json` writes the enumeration as JSON once the screen tag has
  been stable for 1 s (first dump at the path, later ones as `ui.1.json`, `ui.2.json`, ...).

## Adapter core and hooks (E02)

| Hook | Engine file / function | Adapter entry |
|---|---|---|
| 3 | `input.cc` `inputInit()` / `inputExit()` | `gamepadAdapterInit` / `Exit` |
| 4, 5 | `input.cc` `_GNW95_process_message()`, top of the event loop | `gamepadAdapterHandleEvent` (pad events are consumed; mouse, key, touch and focus events are reported to the library and still reach the engine) |
| 6 | `input.cc` after `touch_process_gesture()` | `gamepadAdapterTick` |
| 7 | `input.cc` `beginTextInput()` / `endTextInput()` | `gamepadAdapterTextInput` |
| 8 | `dbox.cc` `runTextInput()` | `gamepadAdapterTextField` |
| 9 | `mouse.cc` `_mouse_info()` before `_mouse_simulate_input` | `gamepadAdapterFilterMouse` |
| 10 | `mouse.cc` `mouseSampleCursorDrawPosition()` | `gamepadAdapterPointerPosition` |
| 11 | `svga.cc` `renderFrame()` before `SDL_RenderPresent` | `gamepadAdapterRenderOverlay` (overlay + PNG captures) |
| 11a | `svga.cc` `destroyRenderer()` before `SDL_DestroyRenderer` | `gamepadAdapterRendererDestroying` → `fgp_sdl2_render_reset` (the overlay's textures die with the renderer; window size changes and device resets rebuild it, often at the same address) |
| 12-14 | `main.cc` game loop, `combat.cc` `_combat_input()`, `worldmap.cc` `wmWorldMapFunc()` | `gamepadAdapterSafePoint(kGamepadPhase*)` |
| 14a | `combat.cc` `_combat_turn()`, right before and after the player's `_combat_input()` | `gamepadAdapterPlayerTurn(begin)` → `fgp_notify(FGP_N_PLAYER_TURN_BEGIN / _END)` (B3). These tell the library where a turn ends and the next starts (camera recentre, focus re-pick, destination clear), also when no tick ran in between (14b ticks only while the others animate). They also bound the enemy-turn tick (14b). Notification only: no engine state or rule changes. |
| 14b | `combat.cc` `_combat_turn_run()` and `waitForGorisAnimation()`, after `_process_bk()`; `interface.cc` the HP/AC counter animation steps (`interfaceRenderCounterAnimationStep`, the sign step of `interfaceRenderCounter`), before `presentNow()` | `gamepadAdapterCombatWaitTick` (F1): one library tick per frame while the other combatants animate (skipped inside the player's `_combat_input`, guarded by 14a, and outside combat), then `fgp_safe_point(FGP_PHASE_COMBAT_WAIT)` (library API ≥ 4). While it runs, `perform` does only `FGP_CMD_SCROLL_MAP` and `FGP_CMD_SCROLL_PX`, and only while `gmouse_scrolling_is_enabled()` (the mouse's edge scroll works in enemy turns: `gameUiDisable(1)`), everything else is refused; `inject_key` is dropped (`keyboardDisable`). Host JSON `combat.wait {active, ticks, safe_points, frames, scrolls, refused, keys_dropped, turn_ticks, turn_frames}` (`frames`: presents in combat outside the player's input loop; `turn_ticks` / `turn_frames`: the same inside it, for comparison). |

Harness-only host action `window_cycle` (`gamepadHarnessWindowCycle`): steps the window through
fullscreen (desktop), windowed 1:1, fullscreen, windowed 2:1, ...; each step is a window size change,
so the renderer is rebuilt (library script `fo2/overlay-window-toggle.fgps`).

Files: `gamepad_adapter.cc` (lifecycle, hooks), `gamepad_queries.cc` (host state, keys, hotkey
actions, named queries), `gamepad_harness.cc` (log, files, capture, host JSON, exit),
`gamepad_file.cc` (atomic `write_file`: temp + fsync + rename, symlinks resolved; standalone test
`tests/gamepad_atomic_write_test.cc`),
`gamepad_world.cc` (world candidates, C01).

## World candidates (C01)

`gamepad_world.cc` implements `enum_objects`, `query_object`, `query_target`,
`set_object_highlight`, `set_engine_cursor`, and `query_tile.occupant` (`gamepadTileOccupant`;
the rest of `query_tile` and `screen_to_tile` are W01's, in `gamepad_walk.cc`).

- Handles: adapter table entries for one object within one map generation (object address, id,
  pid, elevation; the address is only compared). Object ids repeat on some maps, so the id alone
  is not enough. `resolve()` looks the address up in the elevation's object list; a handle from an
  older generation, or an object picked up or destroyed, resolves to nothing (`query_object` → 0).
- `map_generation` bumps on map/elevation change and on every map load, a loaded save included
  (hook 18: `map.cc` `mapLoad()` → `gamepadAdapterMapChanged`). Highlights are forgotten then.
- Hot point: the first sample, spiralling out from the lower middle of the object's rect, that is
  opaque and that the same hit test as `gameMouseGetObjectUnderCursor` gives back to this object.
  Exit grids use their tile centre and are named "<grid name>: <destination map>".
- Highlights use the engine's outline field (FOCUS: hostile / friendly / item colours, FAINT: the
  paletted variants); the old outline is restored when cleared.
- `query_tile.x/y` is the tile centre: `tileToScreenXY` + (16, 8) (+ iso window origin).
- Engine cursor (hook 19): `set_engine_cursor(0, …)` sets a suppression flag that
  `mouseGetCursorDrawBounds()` (no cursor drawn) and `gameMouseRefresh()` (hex cursor objects kept
  hidden) read. `mouseHideCursor` is not used: it makes `_mouse_info` return early, and pad clicks
  would stop working. Host JSON: `world_active`, `cursor_suppressed`, `hex_cursor{tile,hidden,mode,preview_tile,preview,previews}`.

Environment:

- `FGP_SCRIPT`, `FGP_DUMP_DIR`: harness script and output dir (set by `fo-dev-run -x/-o`). With a
  script the adapter sets `FGP_IF_HARNESS_EXIT | FGP_IF_DISABLE_REAL_DEVICES`; the game exits with
  the script's code (normal `exit()`, `_exit` after 5 s if that hangs; a pending PNG gets up to 2 s).
- `FGP_PRESET`: read by the library. `FGP_DEBUG_OVERLAY`: a `FGP_DBG_*` mask or names
  `focus_graph,candidates,path,state_text,all`.
- `FGP_PROFILE`: overrides the profile; default `fo1in2` when `mods/fo1_base/` exists, else `fo2`.
- `FGP_USER_DIR`: user files (`fallout-gamepad.json`, tuning); default the game dir.

Conditions: every GameMode flag under the names in the library's `data/contexts.json`
(`worldmap`, `dialog`, `options`, `save_game`, `load_game`, `combat`, `preferences`, `help`,
`editor`, `pipboy`, `player_turn`, `inventory`, `automap`, `skilldex`, `use_on`, `loot`, `barter`,
`hero`, `dialog_review`, `counter`, `special`) plus `text_input` and `movie`. Not mapped yet:
`death`, `calledshot`, `perk`, `itempicker`, `townmap`.

Host actions (`resolve_action`) are the hotkeys: `inventory skilldex character pipboy automap
swap_hands attack_mode combat center options help save load quicksave quickload end_turn
end_combat combat_button`. Logical key names: single printable characters, `escape enter tab
space backspace home end page_up page_down insert delete arrow_* minus plus equal ctrl_s ctrl_l
ctrl_q f1..f12`. Named queries: `saves.exist`.

Unfocused input: `inject_key` uses `enqueueInputEvent` and the pointer goes through hook 9; both
were verified with X focus held away from the game window inside Xephyr (host JSON
`"focused": false`).

## Walk primitives (W01)

`gamepad_walk.cc`: `FGP_CMD_MOVE_TO_TILE` / `FGP_CMD_STOP_MOVE` (in `gamepadPerform`), `query_tile`
(centre = `tileToScreenXY` + (16, 8), `walkable` = no `_obj_blocking_at`, `in_scroll_bounds` = EDG
zone when loaded, else the legacy border and scroll blockers), `screen_to_tile`, `query_path`
(`_make_path` with requireEmptyDest, as the hex cursor; `ap_cost` as the cursor's number) and the
player fields of `get_state`. Engine accessors in `animation.cc`: `dudeMoveToTile(tile, run)` (the
move-click path without the mouse), `animationStopAtNextTile(obj)`, `animationGetMoveProgress()`.
Host JSON `walk` adds move progress, the settings that change moves, counters and path query
timings. `query_int "prefs.running"` (T2.2) is `settings.preferences.running` (1/0), the
preference that makes a plain move click run (`game_mouse.cc:1081-1093`); the library runs on it
with `walk.run_source = game_pref`. Findings: library `docs/plan/spikes/W01.md`.

Motion trace (T1.1, read-only; the library's `src/harness/trace.h`): `query_int "player.pose"`
(0 stand, 1 walk, 2 run, 3 other, from `FrmId(gDude).animationType()`: `ANIM_STAND`, `ANIM_WALK`,
`ANIM_RUNNING`), `"player.anim"` (that animation code), `"player.frame"` (`gDude->frame`); none of
them is answered off the hex map (the `hexMapActive` rule). `"frames.presented"` counts
`gamepadAdapterRenderOverlay` calls, once per present (`svga.cc` `renderFrame`); its own counter,
since `framesPresented` resets every second for the FPS display.

Seamless re-issue (T3.1, library `walk.seamless`, API version 3): `MOVE_TO_TILE` reads `arg2` as
`FGP_MOVE_*` bits (`FGP_MOVE_RUN` = the old 1) and calls `dudeMoveToTile(tile, run, seamless)`;
`query_int "move.seamless"` = 1 is the capability. With `seamless`, outside combat and with
`interrupt_walk`, `dudeMoveToTile` finds the running pad move (`ANIM_SAD_PAD_MOVE`, set only on
`dudeMoveToTile` moves next to `ANIM_SAD_KEEP_PATH`), snapshots the dude's tile, offset, rotation,
frame and frame timestamp, sets the engine's own `ANIM_SEQ_NO_STAND` on its sequence and runs the
unchanged clear (`dudeCheckMoveToTile` → `reg_anim_clear`) and registration (`dudeRegisterMove`).
The new path move gets `ANIM_SAD_CONTINUE` and the old move's frame timestamp; its first step in
`_object_move` keeps tile, sub-hex offset and rotation when the heading is kept, and otherwise
places the dude on the hex centre with the new rotation as the vanilla start does. Either way it
takes the new move's art (the engine's walk or run) at the frame index reached (mod the frame
count) and takes an ordinary step from there. Nothing below that changes (doors, `KEEP_PATH`,
per-hex AP, spatial scripts). A `NO_STAND` left on a sequence the clear did not end comes off
again; when the old move ended but no new path move started, the dude gets the stand the clear
would have given (`_dude_stand`). In combat the argument is ignored. `_dude_move` / `_dude_run`
reset the state. A re-issue before the continued move's first step continues from the same
snapshot (`chained`). Host JSON `walk.seamless`: `requested`, `no_move` (no pad move running:
vanilla), `chained`, `continued`, `turned` (new heading within 4 px of the centre), `snapped` (new heading mid-hex),
`lost` (the snapshot no longer matched at the first step: vanilla start), `fallback_stand`,
`ignored_combat`, `refused` (`dudeMoveToTile` returned non-zero).

Run requests (F2, library API version 5): `FGP_PF_CAN_RUN` (`canRun`) is cleared only while
sneaking without Silent Running (a run request would end sneaking in `dudeRegisterMove`). Overloaded
or with a crippled leg the pad asks for a run as a mouse run click does, and
`animationRegisterRunToTile` walks it; overloaded, `reportOverloaded` prints "You are overloaded."
(`misc.msg` 8000). `FGP_MOVE_RUN_REPEAT` marks a run re-issue of the same stick engagement:
`MOVE_TO_TILE` passes it as `dudeMoveToTile(tile, run, seamless, runRepeat)`, which sets
`gDudeRunRepeat` around its `dudeRegisterMove`, and `reportOverloaded` skips the dude's message
while it is set, so the message comes once per push as once per click. Built against a library
older than API 5, the adapter keeps the old rule (crippled and overloaded clear `CAN_RUN`) so the
re-issues never print it. Host JSON `walk.runs`: `requested`, `repeats`,
`overloaded_skipped` (`dudeOverloadedRepeatsSkipped`); `player.encumbered` (`critterIsEncumbered`).

## Camera commands (K01)

`gamepad_camera.cc`: `FGP_CMD_SCROLL_MAP` (arg/arg2 = x/y steps of `mapScroll`'s size, 32 px and
24 px; at most 64) moves the view centre one step at a time with `tileSetCenter(tile, 0)`, the
same limits as `mapScroll` (scroll limiting around the dude, EDG zone bounds, scroll blockers, the
legacy border). A diagonal step blocked on one axis slides along the other. Unlike `mapScroll` it
has no 33 ms rate limit and redraws the iso window once per command. Returns 1 when any step
moved. `FGP_CMD_CENTER_ON` (arg = tile, -1 = the player) is `tileSetCenter(tile,
TILE_SET_CENTER_REFRESH_WINDOW)` (EDG clamps instead of refusing, as on map load). Host JSON
`camera`: centre tile, scroll/centre counters, the last request and how many steps it took.

`FGP_CMD_SCROLL_PX` (library API ≥ 6; arg/arg2 = x/y screen px, positive = right/down) moves the
view through `tile.cc`'s smooth-scroll residual (`tileSmoothScrollSetExternal(true)`, then one
`tileSmoothScrollShift`). Strict limits, per axis: the view stays between the centre's grid
position G and the previous centre O, both positions the engine accepted. Going past an endpoint
first takes the whole step with `scrollStep(..., TILE_SET_CENTER_FLAG_SMOOTH)` (the same limits as
`SCROLL_MAP`; the step is view-neutral, the residual takes the measured jump). A refused step clamps
that axis at the endpoint; the other axis still moves. O is dropped whenever the view sits on G
and whenever a snapping `tileSetCenter` (mouse, keyboard, Home, loads, `CENTER_ON`, `SCROLL_MAP`)
zeroed the residual and ended external mode. A view that ends a command exactly on an O recorded
by a step on the same axis gets the centre stepped onto O (view-neutral SMOOTH step), so a view
on a grid position has residual 0 on that axis. An O made by the other axis' step (an EDG
alignment jump, less than a step) bounds the segment but is never stepped onto. If the engine
refuses the normalising step (scroll limiting follows the dude) the whole-step residual stays;
it is retried on every command while the view rests there, and `px_normalise_refused` counts
each refused try. A normalise can change the centre tile on a command that returns 0 (the view
did not move). Returns 1 when the view moved, 0 when nothing moved. The residual is expected
within a step plus the window's largest EDG alignment offset per axis (±(32 + max x alignment) /
±(24 + max y alignment), `mapEdgeGetMaxTile*Alignment`; ±32 / ±24 without EDG data). That is not
an invariant: a refused normalise next to an EDG alignment jump can pass ±24, so a command that
leaves it past the bound is counted (`px_residual_over`) and logged to debug.log, not asserted.
The request is clamped to ±4096 px; the pending shift is flushed early past 1024 px.
`fgp_host_state.map_offset_x/y` = `tileSmoothScrollGetOffset` (the rounded residual: every world
point is drawn at its grid position plus it). `query_int("camera.scroll_px")` answers 1. Host
JSON `camera` adds `px_scrolls`, `px_refused`, `px_normalised`, `px_normalise_refused`,
`px_cross_jumps` (SMOOTH steps that also moved the other axis; each one is logged to debug.log),
`px_residual_over` (commands that left the residual past the bound above),
`last_px {dx, dy, done_x, done_y}` (px moved) and `residual {x, y, external}`.

## Host notices (T2.4)

`gamepadAdapterNoteNotice(title, body, count)` records the text of a modal box the pad path
skipped: title and body lines trimmed and joined with single spaces into a 256-byte line (engine
codepage), and a counter +1. The library polls `query_int("notice.seq")` (0 before the first
notice) and toasts `query_text("notice.text")` (no answer before the first notice) when the
counter rises. The only producer is `character_editor.cc` `characterEditorShowRefusal()`: with the
pad owning the pointer the skill +/− refusal box ("At maximum level.", "At minimum level.", "Not
enough skill points available.", editor.msg 132-136) is skipped and its text noted instead; the
error sound, the refusal itself and the mouse's box are unchanged. Host JSON `notice`: `seq`,
`text`.

## Combat destination hex (M02)

No new command: the library's destination places the pointer on the hex and calls
`set_engine_cursor(1, FGP_CURSOR_MOVE)`, and A sends `FGP_CMD_MOVE_TO_TILE` at the
`COMBAT_TURN` safe point (`dudeMoveToTile` applies the combat AP rules). For the harness,
`game_mouse.cc` reports the AP text the hex cursor draws (`gamepadAdapterNoteHexPreview`: the
tile and "3" / "X" / ""), shown in the host JSON as `hex_cursor.preview` and `preview_tile`, so a
script can compare the AP a walk spends with the engine's own preview.

## Action wheel and shortcuts (Q01)

`gamepad_world.cc`: `query_object_actions` lists the verbs of the engine's long-click action menu
(`game_mouse.cc`, `_gmouse_handle_event`) for the object, as `fgp_radial_item`s with the library's
`FGP_RADIAL_*` verb in `slot`: the default action (tap A's, `command` 100, label = the hint verb),
Use item on (`INVENTORY`), Use skill on (`USE_SKILL`), Look, Push, Rotate (the player only), and a
second engine "Use" on a talker (party trade with `party_trade_from_menu`, or loot) as
`FGP_RADIAL_EXTRA`. `command` is the `GAME_MOUSE_ACTION_MENU_ITEM_*` value; `FGP_CMD_RADIAL_PICK`
runs the engine's own handling of that entry on the target (Use item on opens
`inventoryOpenUseItemOn`, Use skill on opens `skilldexOpen` and then `actionUseSkill`). `icon` is
the entry's menu art (`InterfaceFrameId`, normal frame); `fetch_icon` returns it as RGBA in the
screen's current palette (index 0 transparent). `query_int("icon.<name>")` answers the
library's data icons (`data/wheels/*.json` `game:<name>`) with an `InterfaceFrameId` that
`fetch_icon` also serves (`kNamedIcons` in `gamepad_world.cc`: menu icons for the verbs, `msef003`
for approach, the INV/CHA/PIP/MAP buttons, the Skill icon for skilldex, `alarmout` for rest,
`drop` and `unload` for the inventory's item wheel).
Host JSON `perk_owed` is `characterEditorGetPerkOwed()`. `query_handle("player")` is the dude's handle (the
wheel with no focus). Host JSON `last_act.arg` is the picked verb.

Host actions added for the shortcuts wheel: `rest` (Z, the Pip-Boy alarm clock) and
`quickload_ask` (a native Yes/No box "Load quick save?", then F7). Named query `player.level_up`
(`DUDE_STATE_LEVEL_UP_AVAILABLE`, the interface bar's LEVEL light) drives Character's badge.

## Use-on targeting (U01)

When the engine waits for a use target (`gameMouseGetMode()` is `USE_CROSSHAIR` or a
`USE_<skill>` mode) the library's `targeting.use` context chooses the target and sends
`FGP_CMD_USE_SKILL_ON` / `FGP_CMD_USE_ITEM_ON` with `arg = -1`. `gamepadUseOn` runs the branch of
`_gmouse_handle_event` for that mode on the object (`actionUseSkill`, or
`_action_use_an_item_on_object` with the combat AP charge), then drops the cursor as the engine
does; a refused skill keeps the mode, as a click does. No hit test, so a target whose hot point
lies in the clipped map-edge area still works (a click there hits nothing). `last_act` in the host
JSON records it (type 6 / 7, arg -1).

- `query_text "use.mode"`: `item` (`USE_CROSSHAIR`), `first_aid`, `doctor`, `lockpick`, `steal`,
  `traps`, `science`, `repair`; `"use.label"`: the skill's name (`skillGetName`) or the active
  item's. Both 0 outside a use mode.
- Host actions `use_active_item` (`_intface_use_item`, the item button: RT) and `cancel_use` (the
  cursor back to `GAME_MOUSE_MODE_MOVE`, as after a use).
- `FGP_Q_SCRIPTED`: scenery that is not usable but has a script (`sid != -1`) is reported as
  `FGP_OBJ_SCENERY_USABLE` with `FGP_OF_SCRIPTED` and no default action (`Kind::ScriptedScenery`),
  only for that filter and `query_object`; `classify()` and everything else are unchanged.
- Harness keys `skilldex_sneak` ... `skilldex_repair` (the Skilldex button codes 501-508) and host
  JSON `game_time` and `messages` {count, last} (`displayMonitorGamepadMessages`, a counter in
  `display_monitor.cc`).

## World map and town map (WM1)

`gamepad_worldmap.cc` over the hook-17 accessor block at the end of `worldmap.cc`
(`wmGamepadView`, `wmGamepadPlaces`, `wmGamepadTravel`, `wmGamepadStopTravel`,
`wmGamepadListIndex`): `query_worldmap` (active = the world map's own loop,
not the town map; view rect, origin, world size, party, travelling), `enum_map_points` (known
areas; x, y = where the place's list button sends the party; `FGP_MP_CURRENT` = the party is on
it). `FGP_CMD_WORLDMAP_TRAVEL` is a map click: travel there (clamped to the world), or, within 5 px
of the party, a pad "enter" that `wmWorldMapFunc` takes like the mouse-up on the party (town map
when visited, else the first map). `FGP_CMD_STOP_MOVE` while the world map is up stops travelling
where the party is. Queries `worldmap.list_index` (position of an area in the location list) and
`townmap.area` (the town whose map is up). The town map is tagged `townmap` (`GamepadScreenScope`
in `wmTownMapFunc`). The harness reaches the world map with S-skilldex's host action `worldmap`.
Host JSON `worldmap`: active, town map, travelling, party, area and the command counters.

## Combat targeting (X01)

`combat.cc` entry points: `combatGamepadAttack(target, forceAim)` (the engine's
`_combat_attack_this`; `forceAim` opens the body-part screen, or shows "You cannot aim this
attack." (`gamepad.msg` 100) when the mode cannot aim), `combatGamepadCanEnd()` (the active-combatant check of
`combatAttemptEnd`, no message, no join scripts) and `combatGamepadEndCombatOrTurn()`
(`combatAttemptEnd`; when the engine refuses, a Space ends the turn instead, so hold Y never does
nothing). Hook `gamepadAdapterNoteAttack(defender, hitLocation)` in `_combat_attack` for the
player's attacks.

- `FGP_CMD_ATTACK` (arg 1 aimed; arg2 1: a Yes/No box "Attack <name>?" first, entry No), in
  combat or in exploration: there `combatAttackThis` starts combat (`_combat` with the player as
  attacker) and the player's first turn makes the attack; aimed sets `gGamepadOpeningAim`, so that
  opening attack opens the body-part screen. The perform returns when that combat is over.
  `FGP_CMD_ATTACK_TILE` is refused (0). Since the library change of 2026-12-21 (owner feedback:
  RT kept attacking doors) the library sends `FGP_CMD_ATTACK` only in combat and only on a living
  critter; out of combat RT is `use_active_item` again. The adapter still accepts the exploration
  and door cases (the crosshair click's rules).
- `query_int "combat.can_end"`, `"combat.tile_attack_legal"` (always 0: `_combat_attack` and
  `_combat_check_bad_shot` need a defender object, the crosshair click picks only a critter or a
  door, a thrown grenade goes at a critter), `"player.attack_ready"` (`interfaceGetCurrentHitMode`
  succeeds: the active hand is in an attack mode, not reload, not a tool or drug; the library no
  longer asks it);
  `query_handle "combat.last_target"`.
- Critters in combat carry `FGP_OF_IN_LOS` when the shot is not blocked
  (`_combat_is_shot_blocked`). `query_target`: hit chance -1 when `_combat_to_hit` refuses;
  in range unless `_combat_check_bad_shot` says out of range.
- Host action `end_combat` in combat → `combatGamepadEndCombatOrTurn`.
- Host JSON `combat`: in_combat, rounds (`_combatNumTurns`, 0 after a load), can_end, attacks,
  target_live, target_tile, target_hp_before, target_hp, target_hp_lost, target_hp_lost_total,
  target_dead, hit_location, cmd {count, aimed, confirm, confirmed, result}.

## Strings

Player-visible glue text lives in `files/ce.dat/text/<language>/game/gamepad.msg` (packed into
`ce.dat` with upstream's `ce.msg`; a separate file so our ids never collide with upstream's).
Player-visible glue text goes through `gamepadAdapterText(id, "<English>")`, never a bare
literal: it loads `game\gamepad.msg` on first use with `messageListLoad` (the game's `language`,
English merged in for missing ids) and returns the compiled-in English when the id or the file is
missing. With `FALLOUT_GAMEPAD=OFF` it is an inline function returning the English.

- Id ranges: 100-199 combat (X01: 100 cannot aim, 110-111 the non-hostile attack confirm),
  200-299 shortcuts (Q01: 200-201 the `quickload_ask` box).
- Only English ships; other languages fall back to it.
- `python3 tests/gamepad_msg_test.py` checks that every call's English equals the file's text, ids
  are unique, translations keep the English printf conversions (110 is a format, `%s`), and the
  glue passes no bare literal to `displayMonitorAddMessage` / `showDialogBox`.

## Item description box

The library's `describe` box (inventory and item picker) asks `query_text "inv.describe"` with a
slot key code (as `inv.pid`: 1000+ list rows, 2600-2602 hands and armour). The answer is what a
mouse examine (arrow-cursor click → `inventoryExamineItem`, `inventory.cc`) gives the stats panel,
one line per string, `\n` between them: `objectGetName`, then whatever `objectExamineFunc`
passes to its callback (description, or message 493 when there is none; a dude's weapon's ammo
line 526; an ammo's lines 510-512), then the weight line 540/541 (`inventoryFormatItemWeight`,
shared with the examine). Built by `inventoryGamepadDescribeItem`: nothing is drawn and no script
runs. `objectExamineFunc` was split (`proto_instance.cc`) so the box and the real examine share
the text code: the real examine still runs the object's `description_p_proc` and the sfall
`HOOK_DESCRIPTIONOBJ` scripts first; `objectExamineFuncNoScripts` skips both, as if neither
overrode. `query_int "inv.describe_scripted"` is 1 when the item has a script (`sid != -1`) or a
description hook is registered (`scriptHooksAnyRegistered`), i.e. when the real examine could print
something else (a script that overrides writes its text to the message window with `display_msg`
and the panel keeps only the name and weight). The panel draws at most 17 lines; the box shows
all of them.

The library's inventory item wheel (hold A) asks `query_int "inv.menu.look|use|unload|drop"` with
a slot key code: the index of that verb in the menu the engine's own press-and-hold click would open
on that slot, or -1 when that menu has no such verb (`inventoryGamepadMenuIndex`, `inventory.cc`).
The menu is chosen by `inventoryContextMenuItems`, split unchanged out of
`inventoryWindowOpenContextMenu` so both read the same `_act_*` table (weapon that can be unloaded:
Look / Unload / Drop; usable: Look / Use / Drop; else Look / Drop; Cancel last). Only the plain
inventory window (`INVENTORY_WINDOW_TYPE_NORMAL`) answers. The library then presses and holds on the
slot with the arrow cursor, as the mouse does, and moves the held pointer until
`query_int "actmenu.index"` (`gameMouseGamepadActionMenuIndex`: the highlighted icon of the open
menu, -1 when none is open) is that index, and lets go: the engine runs the verb itself (Drop of a
stack asks `inventoryQuantitySelect`). Host JSON `inv.ac` is the dude's Armor Class
(`critterGetStat(gDude, STAT_ARMOR_CLASS)`), for the harness.

Host JSON `inv.examined` (the strings the last `inventoryExamineItem` gave the panel, recorded in
`inventoryRenderItemDescription`) and `inv.examine_count`, for the harness comparison
(library `harness-scripts/fo2/describe.fgps`, `tools/describe-compare.py`).
