# In-game Options menu: reverse-engineering notes (SNCP8P)

Phase 0 of the in-game Options menu work: the game's own Options menu, the title-side
code that opens it, and the pause menu, found statically from the decomp asm
(`../sonic2010-sncp8p/build/SNCP8P/asm`) and `main.dol` strings. Names are in
`tools/game_addrs.txt` (section "In-game Options menu"). Nothing here was checked at
runtime yet. Items marked **check** need a logging override or Dolphin breakpoint.

## UI system

Menus are Sega CSD scenes: `ui_option.gncp` + `ui_option.tls` from `ui/ui_option.arc`,
`ui_pause.gncp` + `ui_pause.tls` for the pause menu. Both menu classes derive from the
same task base (same vtable shape, same `+0x34` owner, `+0x50` scene, `+0x54…` cast
handles). `fn_805E9CE8` resolves a cast handle, `fn_805EA53C` plays an animation by
name, `fn_805EB154` finds a child cast by name, and `fn_805E7CD8(scene, dt)` steps the scene.

Controller input goes through `UiPadPressed` (`fn_802E85AC(pad, player, mask, 1, 0xF)`),
true on the frame a button is pressed. The pad helper sits at `+0x178` (Options) or
`+0xB8` (pause), stepped by `fn_802E85BC(pad, dt)`. Masks seen:

| Mask | Use |
|---|---|
| `0x1` / `0x2` | up / down (pause rows) |
| `0x4` / `0x8` | left / right (Options tabs and values) |
| `0x400` | decide |
| `0x800` | back (Options) |
| `0x900` | back or resume (pause; `0x100` is probably the pause button) |

Sounds: `UiPlaySe` (`fn_802CD694(&handle, owner, name, volume)`), then
`fn_801233FC(&handle, -1)` releases the handle. The Options sound names are at
`lbl_80778938`: `sys_slct_decide`, `sys_slct_cursor`, `sys_slct_cansel`,
`sys_slct_ng` and `sys_slct_unlock`. The pause sound names are at `lbl_8075D398`:
`sys_actstg_titlebar`, `sys_actstg_pausecansel`, `sys_actstg_pausedecide` and
`sys_actstg_pausecursor`.

## Options menu

Object: 0x18C bytes, vtable `lbl_80778988`.

| Function | Address | Notes |
|---|---|---|
| `OptionMenuCreate` | `8027E100` | `(holder*, parent task, arg)`: allocates the object, calls the ctor, stores it in `holder`, and adds it to the task tree (`fn_80015A0C`) |
| `OptionMenuCtor` | `8027E2DC` | `arg` goes to `+0xFC` (start tab) |
| `OptionMenuInit` | `8027EC28` | vtable slot: requests `ui/ui_option.arc` and `ui/ui_resident.arc` (`fn_8027EB04`), reads unlock flags 7 → `+0x120` and 9 → `+0x121` (`fn_8015ED0C`), and loads the values (`OptionMenuLoadValues`) |
| `OptionMenuSetup` | `8027E4EC` | builds the CSD scene once the arcs are loaded |
| `OptionMenuUpdate` | `8027F04C` | `(this, float* dt)`, last vtable slot |
| `OptionMenuPollDone` | `8027E198` | called by the owner each frame once `+0x8C == 5`: frees the menu |

State at `+0x8C`:

| State | Meaning |
|---|---|
| 0 | waiting for the arcs, then `OptionMenuSetup` |
| 1 | intro animation |
| 2 | inside a tab's page (`OptionMenuPageUpdate`, `fn_80280AB8`, called while state < 3) |
| 3 | top level: tab cursor `+0xFC`, `0x4` / `0x8` move it, `0x400` opens the tab (state 2), `0x800` starts the fade-out (`fn_80216224(…, 3)` into `+0x184`) and goes to state 4 |
| 4 | waiting for the fade (`fn_802CD620`, `fn_80216550`) |
| 5 | done: the owner frees it |

There are two tabs, or four when `+0x188` is set. The tab captions are `option_text_0..3`.
Each tab has its own page handler:

| Tab | Icon | Handler | Contents (seen in game, 19 Dec) |
|---|---|---|---|
| 0 | wrench | `8027F638` (`OptionMenuGamePage`) | the six game options below |
| 1 | film | `8027FDEC` | movie theater: `MOVIE ‹ No. 01 ›`, A plays |
| 2 | Mii | `802803E0` | profile: icon and name, "Change Mii or Icon", "Change Name" |
| 3 | signal | `80280910` | records: high score per act of each world, friend code |

The tabs are round icons at the top right, with the selected one in yellow. The page is a
framed panel in the middle, and the bottom bar has button prompts (MOVE CURSOR, A CONFIRM /
CHOOSE / PLAY, B BACK).

### The six game options

They live in the save data at `GameOptionsBlock(save) = save + 0x195C0` (the save handle
comes from `fn_80160C10` → `fn_80160D84` → `fn_8015FA18`). While the menu is open they are
copied to `+0x108[0..5]`, written back by `OptionMenuStoreValues` when a value is confirmed,
and shown by `fn_80280D88(this, i)` with the CSD cast `choice_*`.

| Menu index | CSD cast | Block byte | Getter / setter | Meaning |
|---|---|---|---|---|
| 0 | `choice_level` | `[3]` | `8015F818` / `8015F80C` | NAVIGATOR (Tails' hints; OFF / …) |
| 1 | `choice_onsei` | `[1]` | `8015F800` / `8015F7F4` | SOUND: voice language (English / Japanese) |
| 2 | `choice_jimaku` | `[0]` | `8015F7E8` / `8015F7DC` | TEXT: text language |
| 3 | `choice_vib_1p` | `[6]` | `8015F854(0)` / `8015F844(0, v)` | GameCube controller rumble, 1P (bool) |
| 4 | `choice_vib_2p` | `[7]` | `8015F854(1)` / `8015F844(1, v)` | GameCube controller rumble, 2P |
| 5 | `choice_super` | `[5]` | `8015F830` / `8015F824` | Super Sonic on / off (bool); a padlock until unlocked |

On screen, rows 3 and 4 share one line ("Nintendo GameCube Controller Rumble Feature",
1P / 2P).

Side effects on confirm (in `8027F638` after `OptionMenuStoreValues`):
- Row 1 (voice) calls `fn_801261EC` → `fn_80126924` → `fn_801263B8(…, owner, value)`,
  which probably reloads the voice set. Our menu must make the same calls, not only write
  the byte.
- Row 2 (subtitles) starts a short fade (`fn_802CD584`, `+0x90 = 10`). **check** why.

Not found yet: where the changed block is written to NAND. **check** with the
recomp's NAND write logging, by changing an option and watching for a save.

## Title side: opening Options

`TitleMenuSequenceUpdate` (`fn_8015A8C8`, vtable `lbl_80769D90`) is a state machine. In
its Options state it calls `OptionMenuCreate` once (holder at owner `+0xF0`, arg from
`+0xE4`). Each frame it checks `menu+0x8C == 5`, then sets owner `+0x74 = 2` and calls
`OptionMenuPollDone`. Which title-menu row leads to this state is a **check**.

### Hook: one extra tab (decided 19 Dec)

The game's four tabs (settings, movies, Mii profile, records) stay. Rebuilding them would mean
re-creating movie playback, Mii and name entry. The recomp adds a fifth round icon after the
game's last tab. In 16:9 only one more icon fits at the right edge (icons are 55 units apart),
so that one tab holds Video, Audio and Controls as headed sections of one list.
`runtime/ui/game_menu_hooks.cpp` overrides `OptionMenuUpdate`:

- Game tabs: the original runs. If Right was pressed at the top level on the game's last tab
  (which the game ignores), our tab becomes selected.
- Our tab or page: the original is not called. The hook steps the pad (`UiPadStep`) and the
  scene (`UiSceneStep`) itself, reads the buttons with `UiPadPressed`, and plays the game's
  sounds. Left goes back to the game's last tab, A opens our page, and B replays the game's own
  back-out (the two fades, the transition at `+0x184`, the cancel sound, state 4).
- The page itself, the cursor and every setting change run on the render thread
  (`runtime/ui/game_menu.cpp`, with `settings_model.h`). The hooks only pass button presses
  over and play the sounds the page asks for.

`SCR_GAME_MENU=0` turns all of this off (the game's code only).

## Pause menu

Vtable `lbl_8075D3A8`, init `PauseMenuInit` (`8007447C`), update `PauseMenuUpdate`
(`80074F68`). String pool `lbl_807146BC`: `PauseMenu`, `ui_pause.gncp`, `ui_pause.tls`,
`pause`, `Size_Anim`, ….

State at `+0xA8`:

| State | Meaning |
|---|---|
| 0 | open sound (`sys_actstg_titlebar`) |
| 1 | intro animation |
| 2 | input: rows `+0xA4` 0..2, `0x1` / `0x2` move (cursor sound, highlight via the casts at `+0x98[3]`), `0x400` decides (state 3), `0x900` resumes (cursor reset to 0, cancel sound, state 4) |
| 3 | decide blink for a fixed time |
| 4 | when the outro ends, sends `cursor + 1` to the parent (`fn_80083DE0`, `fn_8053E7CC`) and removes itself (`fn_8001639C`) |

The layout has exactly three rows (`+0x98`, `+0x9C`, `+0xA0`), so a fourth row would need a
changed `ui_pause.gncp` and a larger object. **Decision:** the pause entry is a "VIEW SETTINGS"
prompt drawn by us at the bottom right while the pause menu takes input (state 2). View / Back
(the recomp's own button, otherwise the F1 overlay) then opens the same page as the Options
tab. The override of `PauseMenuUpdate` does not call the original while the page is open. It
steps the pad and the scene itself and uses the pause menu's sounds.

## Assets

The archive and texture formats of `ui/ui_option.arc` and the pause arc are covered by
Phase 2 (`docs/GAME_UI_ASSETS.md`).

## Open checks
1. ~~Name tabs 1–3 and `choice_level`~~ (done from screenshots, 19 Dec).
2. The NAND save of the options block.
3. Which title-menu row reaches the Options state of `TitleMenuSequenceUpdate`, and whether
   the pause menu also leads to Options (probably not: three rows, Continue / Restart / Quit).
4. Confirm the pad mask meanings at runtime (`UiPadPressed` logging).
