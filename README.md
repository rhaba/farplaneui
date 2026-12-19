# Farplane UI

Holistic refined/ornate UI replacement for Final Fantasy XI (Ashita v4 C++ plugin).

Players: get the installer from the Farplane portal at https://farplane.org. This repository is the source.

## What this repository leaves out

The installer ships some files this repository doesn't carry, because they come from the game or from other
people's add-ons rather than from this project:

- the Ember Glass DAT overlay (`installer\payload\polplugins\DATs\EmberGlass\ROM\`): modified game files
- the spell and ability icons for the timers (`assets\ttimers\abilities\`, `assets\ttimers\spells\`)
- the mob info icons and buttons (`assets\mobdb\icons\`, `assets\mobdb\btn\`)
- the mob, magic resistance and NPC data (`assets\mobdb\<zone>.dat`, `assets\mobdb\resist\`, `assets\npcs.dat`),
  generated from the PhoenixXI server data by `tools\gen_mobdb.cpp`, `tools\gen_mobresist.py` and
  `tools\gen_npcs.py` (see below)
- the fishing cue sounds (`assets\sounds\fishing\`), from the PhoenixTracker add-on

The plugin builds and its tests run without them; the features that use them stay empty until they are in place.

## License

MIT, see `LICENSE`. Bundled third-party code, fonts and icons keep their own licenses: see `THIRD_PARTY_NOTICES.md`.

## Prerequisites

- Visual Studio 2022 with the **Desktop development with C++** workload (includes MSVC, CMake and Ninja).
- Ashita v4 installed. Set a user environment variable `ASHITA4_SDK_PATH` to your Ashita `plugins\sdk`
  folder (the one containing `Ashita.h`), e.g. `C:\Ashita\plugins\sdk`. Restart Visual Studio after setting it.
  (PowerShell: `setx ASHITA4_SDK_PATH "C:\Ashita\plugins\sdk"`)

## Building in Visual Studio

1. **File > Open > Folder...** and pick this folder (the one containing `CMakeLists.txt`). Do not use "Open Project/Solution".
2. In the configuration dropdown on the toolbar, pick **x86 Release** (or **x86 Debug**). These come from `CMakePresets.json`
   and force a 32-bit (Win32) MSVC build. Do not pick an x64 configuration; CMake will stop with
   "Ashita plugins must be compiled as 32bit (x86) modules!".
3. Wait for "CMake generation finished" in the Output window. If it says it failed to locate the Ashita SDK, `ASHITA4_SDK_PATH` is missing or wrong
   (delete the `out` folder or use Project > Delete Cache and Reconfigure after fixing it).
4. **Build > Build All** (Ctrl+Shift+B).
5. The DLL lands at `bin\FarplaneUI.dll` inside this folder.
6. Copy `FarplaneUI.dll` into your Ashita `plugins` folder and in game run `/load FarplaneUI`
   (or add it to your startup script). The game PC needs the x86 Visual C++ runtime listed under Installing.
   `/farplane` toggles the settings window.

Command line alternative (from an **x86 Native Tools Command Prompt for VS 2022**):

```
cmake --preset x86-Release
cmake --build --preset x86-Release
```

To build and run every test from any shell: `pwsh -File tools/check.ps1`. A pre-commit hook runs the same check on
the files being committed (unstaged changes are set aside while it runs). Turn it on once per clone with
`git config core.hooksPath tools/hooks`.

`pwsh -File tools/analyze.ps1` builds the plugin with MSVC code analysis (`/analyze`, CMake option `FARPLANEUI_ANALYZE`)
in its own folder and lists any finding in FarplaneUI's code. It is slower than the check, so the hook leaves it out.

## Installing

Players install with `FarplaneUI-Setup-<version>.exe` from farplane.org, which puts the plugin, its resources and
the Visual C++ runtime in place. The steps below are the manual install, for a development build.

FarplaneUI is a 32-bit plugin. Each machine that loads it needs the 32-bit Visual C++ runtime. Install the latest [Visual C++ v14 x86 redistributable](https://aka.ms/vc14/vc_redist.x86.exe) (Visual Studio 2015–2022). The x64 installer does not provide the DLLs this plugin loads. The download page is [Latest supported Visual C++ Redistributable](https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist).

If `/load FarplaneUI` reports `LoadLibraryA failed. (Error: 126)` and `The specified module could not be found`, that runtime is missing. Install the x86 package and load the plugin again.

Give players an **x86 Release** DLL. A Debug build asks for Visual Studio's debug runtime (`MSVCP140D.dll`, `VCRUNTIME140D.dll`, `ucrtbased.dll`). This installer does not include those, so a Debug DLL fails with the same error 126 on a machine that does not have Visual Studio.

1. Build the **Win32 / Release** config. The DLL lands in `<project>\bin\FarplaneUI.dll`.
2. Copy `bin\FarplaneUI.dll` to `<Ashita>\plugins\FarplaneUI.dll`.
3. Copy **everything** in `assets\` to `<Ashita>\resources\farplaneui\` and keep the subfolders:
   ```
   resources\farplaneui\*.png            (mask textures)
   resources\farplaneui\artkit\*.png     (art kit: panel/bar/minimap frames)
   resources\farplaneui\fonts\*.ttf      (Play, Cabin - SIL OFL)
   resources\farplaneui\sounds\fishing\  (fish-on / release cues, from PhoenixTracker)
   resources\farplaneui\maps\<zone>.png  (optional minimap images, you supply)
   ```
4. In game: `/unload farplaneui` (if loaded), then `/load farplaneui`. The load report in chat lists
   every texture as OK or MISSING, and reports the art kit count. `/fpui status` repeats it.

Settings: `<Ashita>\config\farplaneui\farplaneui.ini`, one `[section]` per module (named as in `/fpui <module>`),
plus `[settings]` for the mask and `[layout]`.

## Layout

All windows dock into the bottom UI mask by default, from left to right:
`[chat][minimap][bags] ... [party][equip]`. The gap between bags and party is reserved for buff
icons, which will flow left from the party. Every window supports `/fpui <module> undock`
(drag/resize, saved), `dock`, `lock`/`unlock` and `show`/`hide`. `/fpui chatwidth <percent>` sets
the docked chat width. The mask's top edge is a clean rail, with no crest or center ornament.

## Commands (`/fpui`, `/farplane` or `/farplaneui`)

| Command | Effect |
|---|---|
| `/fpui` | Settings window (one tab per module) |
| `/fpui status` / `save` | Load report / save now |
| `/fpui on` `off` `lines <n>` `bottom <px\|auto>` `top <px>` `layer [under\|over]` `setup` `theme <name>` | UI mask |
| `/fpui theme ember\|modern` | The dock's look (`[layout] dockTheme`, default **ember**; also Settings > Theme & Layout > Ember Dock > Dock theme). Modern: deeper blue glass, pale brass, crystal blue, orange / blue / teal HP / MP / TP. Art in `resources\farplaneui\modern_dock\` replaces Ember's piece by piece; `python tools/gen_modern_dock.py` makes it from Ember's chrome (glass, frames, tabs, buttons). `/fpui theme ember on\|off` still turns the dock on or off |
| `/fpui chat show\|hide\|dock\|undock\|lock\|unlock` | Chat window placement |
| `/fpui chat hidenative [on\|off]` | Hide the game's own chat log (default **on**, see below) |
| `/fpui chat ts [on\|off]`, `/fpui chat ts format [%H:%M:%S]` | Timestamps (strftime format) |
| `/fpui chat opacity <0-1>` | Chat background opacity over the mask |
| `/fpui chat font <file.ttf\|default>`, `/fpui chat font size <n>` | Font from `resources\farplaneui\fonts\` |
| `/fpui chat scroll [lock\|unlock\|auto]` | Scroll lock / auto-scroll toggle / jump to bottom |
| `/fpui chat copy [n]` | Copy the last n lines of the current tab to the clipboard (right-click also works) |
| `/fpui chat clear`, `/fpui chat history <n>` | Clear / ring-buffer size (100-20000) |
| `/fpui chat tab list\|add <name> <cats\|*>\|set <name> <cats>\|del <name>\|reset` | User tabs |
| `/fpui chat color <cat> <RRGGBB>` | Per-category color (also editable in the settings) |
| `/fpui chat frame` | Toggle the art-kit frame |
| `/fpui chat fkey [on\|off]` | Keep F (and numpad +) from the game's log (default **on**, see below) |
| `/fpui chat expand` | Open or close the expanded log (what F then Enter does) |
| `/fpui chat trace [on\|off]` | Chat trace to `logs\farplaneui_chat_trace.log`: F, numpad + and Enter, the input line's Enter / Escape paths, the Ctrl+R / S / T / P / L chords (and why one was left alone), and each redirect step with its time. Never what you type (other keys are not written; a sent line is logged as its length). `enterlog` is the older name |
| `/fpui dps kills [n\|reset\|on\|off\|party on\|off]` | Kill counter in the DPS meter (`[dps] kills_on`, default **on**; also the "Kill counter" setting and the side window's **Count** switch). `n` starts the count at n. Off stops counting and hides the count; the count is kept, and can't be changed until it is back on. `party on` counts your party's kills too |
| `/fpui minimap ... zoom <x>` | Minimap |
| `/fpui inventory bag <name>` | Toggle a tracked bag (inventory, safe, safe2, storage, locker, satchel, sack, case, wardrobe..wardrobe8) |
| `/fpui equip size <px>` | Equip viewer cell size (undocked) |
| `/fpui items [toggle\|show\|hide]` | Items window (Ctrl+I): every bag as a tab. Double-click uses or equips; right-click for Use, Equip, Move to, Sort, Drop. Drag an item onto a bag tab to move it, onto an equipment slot to wear it. Drop always asks; Rare/Ex needs a second tick. Mog House bags are read-only here |
| `/fpui items equipment [show\|hide]` | Equipment window (Ctrl+E): click a slot to list what you carry that fits; right-click takes it off; drag a worn piece onto the Items window to take it off. The docked equipment grid takes the same clicks and drops. In GearSwap's set grid, a click or a drop puts that piece in the set's file instead (a `.bak` is kept and GearSwap reloads) |
| `/fpui items hotkeys on\|off` | Bind or release Ctrl+I / Ctrl+E (Ashita binds, only while the chat line is closed) |
| `/fpui keys [list\|on\|off\|set <panel> <key>\|reset]` | Side panel keys (Ashita binds, only while the chat line is closed; `[panelkeys]`, default **on**): Ctrl+Shift+T treasure pool, D DPS meter, R tracker, Q quests, C craft guide toggle a panel; Ctrl+Shift+N / B step to the next / previous panel in rail order (past the end closes); Ctrl+Shift+X closes them all; Esc closes the newest. Panels: `treasure`, `dps`, `tracker`, `quests`, `craft`, `next`, `prev`, `close`. Keys are written `ctrl+shift+q`, `alt+t` or `f9`; a letter or digit needs Ctrl or Alt, and Ctrl+I / Ctrl+E are kept for the Items keys. A key given to a second panel leaves the first |
| `/fpui rail next\|prev` | Open the next / previous side panel in rail order (what Ctrl+Shift+N / B do) |
| `/fpui points reset` | Points strip: clear XP/hr, CP/hr and the chain timers. While you earn XP (not in limit-point mode) the strip shows `lvl in H:MM` after XP/hr, the time to your next level at the current rate. It hides when there is no rate yet, when the answer is over 99 hours, and after a reset |
| `/fpui recast group [on\|off]` | Timers: party abilities and party buffs grouped by name, one row each ("Mage's Ballad ×5"), timed by the member it ends or comes back for first; hover a row for every member's time. Off: one row per member |
| `/fpui pbuffs [show\|hide\|clear]` | Party buff timers (the Timers panel's **Party buffs** group): songs and enhancing magic on each member, and Corsair rolls (setting `rolls` under `[pbuffs]`, default **on**). A Phantom Roll or Double-Up that lands on a member starts that roll over for them, named with its number ("Chaos Roll (11)"; hover for the effect and lucky / unlucky), so a Corsair can see rolls still running on members who were out of range of newer ones. A bust removes it, and a roll the member no longer shows (a third roll evicted it) goes. Your rolls take the game's time from your own buff, and the members they hit with you get the same; other Corsairs' rolls use Phoenix's 5-minute base |
| `/fpui recast respawns [on\|off\|clear]` | Timers: placeholder respawn timers (setting `respawns` under `[timers]`, default **on**). When a known placeholder dies near you, by anyone, a **Respawns** group shows "Rock Lizard → Leaping Lizzy" with a bar to the earliest respawn, then "(open)" and the time left in the window until it closes. NMs with a respawn of their own are timed too. Current zone only; timers last for the session and leave 10 minutes after the window. Respawn times come from the bundled mobdb data. `clear` drops every timer; with no argument it toggles |
| `/fpui rail tabs large\|classic` | Side tabs: **large** (default) is the bigger tab from the design board (24×64, glass with a brass edge, ember when its panel is open); **classic** is the earlier 16×56 textured tab. `/fpui rail list` shows the setting |
| `/fpui shadows party [on\|off\|<style>]` | Shadows on your party members (off by default; style pips by default). A style name also turns them on. Party only: the game shares no buffs for alliance members or other players. Also under Settings, Shadows, Style |
| `/fpui shadows fit [<height> [width]]`, `/fpui shadows fit reset` | Size the shadow effect to your character. With no number it prints your race id, model size and the height in use. Height (0.5-2, 1 = built-in race height) scales every style; width (Holtzman only) moves the shield in or out. Saved per race (Hume, Elvaan, Tarutaru, Mithra, Galka); also under Settings, Shadows, Look |
| `/fpui fishbar [on\|off\|status]` | Fishing fatigue bar in the cast bar's place while a fish is on the line (the game's own gauge is in its party window, which Native UI hides): the fish's live stamina, time left (red under 7 s), gold arrows. Read only. `status` says whether this game client is supported; if not, the bar stays off. Like the game's, the compass folds into its centre while you fish and opens again when you can cast (Settings > Compass / Clock > Fold while fishing) |
| `/fpui world [show\|hide\|toggle\|reset\|refresh]` | World Info panel (`/fpui worldinfo` still works), also opened by clicking the weather icon at the right end of the clock pill. Weather: your zone's next five days, and every zone that can roll an element today or tomorrow ("Open zones only" hides instanced zones). Guilds: each guild shop open, closed or on holiday with its hours and when that changes, and the craft guilds' turn-ins for today grouped by rank (yours highlighted). Travel: every airship, boat, manaclipper and barge, boarding first. Calendar: Vana'diel time and your home point, the moon, RSE this week and next, conquest and daily resets (the clock pill's zone tooltip also names your home point). `reset` puts the window back; `refresh` fetches the turn-ins again |
| `/fpui world weather\|guilds\|travel\|calendar [choice]` | Opens World Info on that tab, e.g. `/fpui world weather ice`, `/fpui world guilds smithing`, `/fpui world travel boats` |
| `/readycheck`, `/fpui ready up\|down\|close` | Ready check, compatible with XIUI over party chat ("Ready Check!", "Yes", "No"). `/readycheck` starts one. The box shows the countdown, the tally and each member in fixed columns (name, job, state), with thumbs up / down to answer; your answer stays lit and can be changed while the check runs. `up` (or `yes`, `ready`, `y`) and `down` (or `no`, `notready`, `n`) answer from a macro, `close` (or `hide`) hides the box without answering, `test` shows a local sample, `reset` puts the box back. The thumbs are Phosphor Icons (MIT License, (c) 2023 Phosphor Icons; licence text in `resources\farplaneui\ember_dock\textures\readycheck\`) |
| `/fpui world where <element>`, `next [place]`, `shop <guild>`, `turnins [guild]`, `rse`, `moon`, `conquest`, `time`, `homepoint` | World Info answers in chat: zones rolling an element today, the next departures, a guild's shops, RSE, the moon, the next tally, the Vana'diel time, your home point |
| `/fpui nameplates [on\|off\|toggle\|range <n>]` | Monster nameplates (`[nameplates]`, default **on**; 1.1 and 1.2 shipped them off, so a saved `show=0` is ignored until you turn them on or off yourself, which writes `showChosen=1`): a label over each monster within `range` yalms (5-50, default 30), its name coloured by what it will do to you: red will attack you, green won't (passive, or you are too strong for it to aggro), orange an NM that will, gold an NM that won't, purple a placeholder, grey not in the mob data. Under it the level range and one mark, true sight or else links. Your target's plate is larger and brighter; far plates shrink and fade (`fade`). Plates sit under game menus. "Too strong" is the server's own rule (Phoenix's /check exp curve, not a level gap) and stops applying while you rest. Settings: `show`, `range`, `scale`, `fade`, `mobsOnly` (off also labels players and NPCs, name only), `hideGame`. With the 3D scene hook up (as for the target ring and quest pins), plates are drawn in the scene, 1.5 yalms toward the camera from the head, so walls and floors hide them; without it they draw flat on top |
| Nameplates: "Hide the game's nameplates" | Setting `hideGame` under `[nameplates]`, default **on**, used only while nameplates are on: the game skips its own name over anything that has a FarplaneUI plate. This changes one call in the game's code (found by two byte patterns that must each match exactly once, and only if no other plugin has changed that call) and puts it back when turned off or unloaded. If the client's code is not found, chat says so and the game's names stay |
| `/fpui np glow [on\|off\|toggle\|status]` | Ember Glow (`[nameplates]` `glow`, default **on**): an outline around a monster's own model in its nameplate colour, strongest on your target, softer on the sub-target, faint on others chosen by `who` (`target`, `attackers` default, `all`) within `range` yalms (5-50, default 15), 8 at most. Walls still hide it. `width` 1-4 px (1.5), `bloom on\|off` (extra wider, fainter rings on target and sub-target), `quality low\|med\|high` (8/12/16 copies per ring), `alpha` 20-100, `text` 0-100 (the glow behind plate names), `color <attacks\|nm\|party\|other\|sub\|ph> <rrggbb\|default>`. Needs stencil bits in the depth buffer; without them chat says so once and only the text glow shows. `status` reports the depth format and last frame's counts |
| `/fpui party ...` | Party placement |
| `/fpui faults [status]` | List anything the crash guard turned off (see below) |
| `/fpui faults reset [name]` | Retry everything that is off, or one module / `draw` / `ring` |
| `/fpui faults test <module> frame\|render\|packet\|text\|command\|settings\|begin\|hook [throw\|av]`, `/fpui faults test draw\|ring [throw\|av]` | Developer test: a deliberate fault on that call |
| `/fpui targetcast [status\|log [on\|off]]` | Diagnostics for the background cast tracker (draws nothing); `log` writes `logs\farplaneui_targetcast.log` |

Chat categories: `say shout yell tell party ls1 ls2 emote unity assist battle npc system error`.

Player/party and alliance HP numbers use discrete warning colors: white above 75%, yellow
at 75% or less, orange at 50% or less, and red at 25% or less. Ember and classic layouts
(including missing-texture fallback) share these thresholds; bar gradients remain separate.
The `test_hptext` target checks the thresholds on both damage and healing.

Chat input: Space or `/` opens FarplaneUI's field; Ctrl+R prefills `/tell <last incoming sender>`
there (or `/tell ` if no sender has been seen since loading). Press Ctrl+R again to cycle
through up to 20 unique recent senders, newest to oldest, wrapping around. Cycling keeps the
message you are typing; a newly opened input starts from the newest sender. Enter submits, Escape cancels.
Enter outside the field remains available to game menus and trades. While the field owns focus,
its keyboard input is suppressed on both the window-message and DirectInput paths.
Chat faults and cutscene hiding release keyboard ownership and allow native-log fallback.
While the chat window is shown and no game menu is open, F and numpad + (no modifiers) are kept from the game, so
the game's own log never wakes over this window. F or numpad + then Enter opens this window's expanded log: it grows
out of the chat window and the rest of the screen dims behind it (chat settings "Expanded log animation" and "Dim
behind the expanded log", `[chat] expand_anim` / `expand_dim`, both default **on**). The arrow keys scroll it a line,
Page Up / Page Down a page, Home to the top and End to the latest line (the keypad still moves your character), as does
the mouse wheel; Escape closes it. With the input line open, the log makes room for the chat window. F, F (or
numpad +, +) still reaches the game's status icons, where Enter cancels the selected effect. `/fpui chat fkey off` (or the chat setting
"F keeps the game's log away") gives F back to the game, for its log and status-icon navigation. `/fpui chat fkey`
also prints the game menu it sees as open.

When the game opens its own input bar while the FarplaneUI line is usable (a search result's "send tell" writes
`/tell Name ` into it), FarplaneUI takes its text, closes it with Escape and opens its own line with that text, so the
tell is typed and sent from the chat window. The SDK has no call that closes the game's bar; if two Escapes don't close
it, it stays open with its text, and the chat window says so.

The game's own input bar can still be opened by other paths (a macro line, another addon), and the SDK
exposes no input close operation. Two things cover that:
- When it opens while the FarplaneUI line is on, the chat window prints what opened it (the last key, and the
  text the game put in it), and shows the game bar's text in its own input row ("Game input ..."); Enter and
  Escape still act on the game's bar.
- `/fpui native inputwatch` (reads only, 2 minutes) prints the game windows that appear when that bar opens;
  `/fpui native inputwin <name>` then hides that window while the FarplaneUI line is usable (`[native]
  inputWindows`, toggle `/fpui native input on|off` or Native UI > "Hide game chat input"). It is given back
  when the chat window or its input line is off, and on unload.

The chat input rules (opening keys, the open line, the expanded log's keys, the close key) are tested headless by
`tools/check.ps1` (`test_chatinput`, `test_chatexpand`, `test_closekey`). They don't exercise live Ashita / ImGui
keyboard delivery: for that, `/fpui chat trace`.

## World Info data

The weather calendars, guild shop hours and ship timetables are game facts taken from Phoenix's server data
(phoenixffxi/Phoenix, GPL-3.0) by `tools/gen_worldinfo.py` into `src/data/worldinfo_data.cpp`; the rules that use them
(`src/worldinfo.hpp`, tested by `tools/test_worldinfo.cpp`) follow the server's own code. The idea for the panel comes from
the HeadsUp plugin (Subligar/headsup, GPL-3.0); none of its code is used. Today's guild point turn-ins exist only on
Phoenix's site, so FarplaneUI fetches `https://api.phoenix-xi.com/api/v1/server/guild-patterns` once per day in Japan,
only while the World Info panel is open, and keeps it in `config\farplaneui\guild_patterns.txt`. It sends nothing else.

## Magic land chance (target bar)

Targeting a monster, the target bar adds a **Magic** group after the damage-taken icons and immunities: one badge per
element whose resistance moves your odds, such as "Fire +12%" (green, lands more often) or "Ice -20%" (red), and
"Dark resists" for an element the monster auto-resists (nukes always land for a quarter, status effects never land).
Neutral elements are hidden; hover a badge for the land chance against this monster and against a neutral one. The numbers
are percentage points **relative to a neutral monster and ignore your gear**, skill, buffs and stats: the baseline is a
caster whose magic accuracy equals the monster's natural magic evasion (75% on a neutral monster), at your main job level against
the top of the monster's level range, with 4 points off per level above you in zones the server level-corrects. Hidden with
**Slim bar**. There is no setting of its own.

The resistance ranks and the formula are Phoenix's (phoenixffxi/Phoenix, GPL-3.0): `tools/gen_mobresist.py PHOENIX_DIR`
reads `data/ecosystems.yaml`, `data/zones/*/mobs.yaml`, `data/skills.yaml` and `scripts/data/level_correction.lua` into
`assets/mobdb/resist/` (installed as `resources\farplaneui\mobdb\resist\`), keyed by zone and target index like the
mobdb data, then by name. `src/magichit.hpp` follows `scripts/combat/basic/magic_hit_rate.lua` and is tested by
`tools/test_magichit.cpp`. Not covered: ranks a monster's own script changes at spawn (some NMs, avatars, elementals,
form-changing families) and instanced content.

Phoenix lays its era zones out in module overlays (`modules/init.txt`); `tools/phoenix_yaml.py` applies them the way the
map server does, for both tools here. After `tools/gen_mobdb.cpp` rewrites `assets/mobdb/<zone>.dat`, run
`tools/phoenix_mobs.py PHOENIX_DIR`: it adds per-spawn entries with the server's levels where the name lookup would be
wrong (re-used retail spawns such as King Ranperre's Tomb's Tomb Worms), and marks each file it checked with the
Phoenix commit. `tools/test_phoenix_yaml.py` checks the overlay merge. `tools/fetch_phoenix.ps1` fetches the Phoenix commit the
data was made from (the one in `assets/mobdb/resist/meva.dat`'s header) into `out\phoenix`, for checking or regenerating.

## NPC details data

Target an NPC that sells something or takes trades and the target bar shows a **Details** button beside its name. It
opens a pop-out with the shop's stock (item icons and names from the game, prices in gil) and the items the NPC takes in
trade. Where the server sets the price itself (nation and fame price ranks, guild merchants whose prices follow their
stock) it says "prices vary" instead of a number. The data is taken from Phoenix's NPC scripts and shop data
(phoenixffxi/Phoenix, GPL-3.0, including the modules Phoenix loads) by `tools/gen_npcs.py` into
`resources\farplaneui\npcs.dat`; the loader is `src/npcdb.cpp`, tested by `tools/test_npcdb.cpp`. The idea comes from
the HeadsUp plugin (Subligar/headsup, GPL-3.0); none of its code is used.

## Nameplates: sources

The aggro colours follow the server's code in Phoenix (phoenixffxi/Phoenix, GPL-3.0, the same commit as World Info): a monster
skips you when `CheckMob` says too weak (`src/map/zone_entities.cpp`, `src/map/utils/charutils.cpp`), from the base exp table
and /check curve in its scripts, copied as data into `src/aggrocolor.hpp` and tested by `tools/test_aggrocolor.cpp`. Levels,
aggro, links, true sight, NMs and placeholders come from the bundled mobdb data. The idea comes from the HeadsUp plugin
(Subligar/headsup, GPL-3.0); the client facts behind "Hide the game's nameplates" (which call draws an entity's name, and
that it takes the actor) were read from its source and checked in our own disassembly. None of its code is used. The Ember Glow outline technique (stencil mark, then shifted flat-colour copies) is likewise inspired by HeadsUp, and so is how it knows whose model the game is drawing (its two model-draw calls, checked in our own disassembly, are sent through a gate of ours that notes the character until the draw returns; put back on unload); no code used.

## Crash guard

The 3D target/cast renderer supports the live `SetRenderTarget` method in Ashita.dll or
an executable D3D8 image, including Windows' system d3d8.dll and loader proxies such as
dgVoodoo. It does not force a particular renderer to load. `logs/farplaneui_ring.log`
records the bootloader DLL's presence separately from loaded renderer modules, the actual
hook owner, and the first scene pass with state capture/restore. `/fpui target debug` reports
whether a recent 3D draw occurred; dots mean the 2D fallback is active.
If a hook cannot be removed at unload, its forwarding code stays loaded. Restart the game
before reinstalling the hook in that case. Renderer checks: build `test_renderhook` and run
CTest outside environments that intercept Windows D3D8 exports.

Combat hitch diagnostics: `/fpui perf` records per-callback peaks for the mask, full incoming
packet callbacks (including action decoding), early Present work, settings saves, profiler
file writes, and the 3D renderer's phases. Phase averages/maxima are milliseconds per call;
nested timings must not be added. The gap at Present frame N follows renderer scene N-1.
Packet byte counts include injected/blocked callbacks and are not network throughput.
Profiler file-write time is reported in the next window because the write follows its report.

Two session-only A/B switches retain the rest of the plugin: `/fpui drawmask off|on|status`
bypasses the mask/dock draw callbacks (also their front-effects callback) while keeping ImGui
panels and camera capture; `/fpui renderer off|on|status` bypasses 3D target/cast/shadow rendering
while retaining safe forwarding to the game. Renderer off restores the dotted target fallback
and changes mask target inspection to its fallback, so this is not a zero-render-cost baseline.
Neither switch is saved. Use similar fights and test one switch at a time; timing alone does
not prove a root cause. The profiler still does not cover every game/plugin/driver path.

An error inside one module no longer takes the game down. Every call from the host into a module
(load, save, frame, render, settings page, commands, chat text, packets, release) runs under
`guard::Run` (`src/guard.hpp`). Each Ashita callback installs Ashita's `ScopedTranslator`, so access
violations are caught too (the build uses `/EHa`). The code that runs inside the game's own Direct3D
calls (the draw-call hooks and the world ring's `SetRenderTarget` hook) uses `guard::RunSeh`, a
plain `__try` / `__except` that is cheap enough for every draw call.

- **What happens:** the module that failed is turned off for the session. Everything else keeps
  running. A fault in the draw hooks stops the mask; a fault in the world ring falls back to the 2D
  target ring. A fault in the game chat hook turns the chat module off; while chat or native is off,
  the game's own chat log is shown again.
- **Unload with hooks on top of ours:** if another addon hooked SetRenderTarget or the chat publish
  after us, FarplaneUI cannot take its hook out, so it stays loaded (pinned) and only passes calls
  through. The ring and chat logs say when this happens.
- **Reporting:** details (module, phase, error code, `FarplaneUI.dll+0x...` address for the PDB) go
  to `<Ashita>\logs\farplaneui_fault.log`. One chat line names the first fault; later faults go to
  the log only until `/fpui faults reset`.
- **Saving:** a module that is turned off is not saved, so the ini keeps its last good values.
  `Release` still runs for it at unload.
- **Not caught, on purpose:** stack overflow, heap corruption and `/GS` buffer overruns. The process
  cannot continue safely after those.
- **Limits:** a module stopped halfway through an update may leave shared per-frame state stale for
  one frame. `reset` is a best-effort retry (Release, reload settings, Initialize, Direct3DInit). If a
  module failed halfway through drawing, we rely on ImGui's `ConfigErrorRecovery` to close the
  windows it left open at the end of the frame. This is not yet confirmed under Ashita's build: check
  with `/fpui faults test party render`.
- **Tests (no game needed):** `tools/test_guard.cpp` (the guard) and `tools/test_action.cpp` (the
  shared action-packet decoder); build lines are at the top of each file.

## Incoming packets

- **Action packets (0x028)** are decoded once by the host (`src/action.hpp`). Modules read the
  result through `Context::action` instead of parsing the bits themselves.
- **Blocked packets** (stopped by another plugin / addon, so the game never sees them) are not passed
  to modules. A module can opt in with `ReadsBlockedPackets()`; none does today.
- **Injected packets** (added by an addon, and processed by the game) are passed on as usual, so the UI
  shows what the game shows. The exception is the modules that count totals, DPS and points
  (`SkipsInjectedPackets()`): a re-injected copy of a real packet would be counted twice.

## GearSwap

FarplaneUI can run Windower's **GearSwap** unmodified, so Windower GearSwap files work on Ashita.
It is off by default: `/fpui gearswap on` (or the GearSwap page in `/fpui`).

- Copy `assets\gearswap\` to `<Ashita>\resources\farplaneui\gearswap\` (part of the normal assets copy).
- Put your files in `<Ashita>\config\farplaneui\gearswap\data\`, named as on Windower
  (`<Name>_<JOB>.lua`, `<JOB>.lua`, ...). Mote-style files also need Mote's libraries from your Windower
  install in `<Ashita>\config\farplaneui\gearswap\libs\`.
- Commands are GearSwap's own: `/gs load <file>`, `/gs reload`, `/gs equip sets.idle`, `/gs c <cmd>`,
  `/gs disable <slot>`, `/gs enable <slot>`, `/gs showswaps` (`/gearswap` works too).
  `/fpui gearswap on|off|status|reload` controls the host.
- Errors and Windower features not provided yet go to `<Ashita>\logs\farplaneui_gearswap.log`.

Works now: loading files, sets, `/gs equip`, slot disable, `send_command` (`wait`, `input`,
`lua invoke`), `coroutine.sleep` / `schedule`, status-change events, and **actions**: a `/ma`, `/ja`,
`/ws`, `/ra`, `/item` or `/pet` command (typed, from a macro, or sent by your file) runs precast, then
GearSwap sends the action itself and runs midcast; the game's action report runs aftercast. Every
command except `/fpui` and `/gs` passes through GearSwap first (Windower's `outgoing text`).
**Key binds**: a file's `send_command('bind ^f9 gs c cycle HybridMode')` becomes an Ashita key bind
(Windower modifiers `^` Ctrl, `!` Alt, `@` Win, `#` Apps, `~` Shift, `%` chat closed, `$` chat open)
that runs the line through GearSwap's console emulation (`/fpgs <line>`). Binds are removed when
GearSwap stops, and a GearSwap bind replaces any other bind on the same key.
**Weather, day, time, moon** are reported to GearSwap (`world.day`, `world.weather_element`,
`world.moon_pct` ...) for obi / elemental logic: weather from game memory, the rest from the PC clock
with the server's arithmetic. **On-screen text** from a file's `texts` objects (e.g. Selindrile's mode
display) is drawn by FarplaneUI at the file's position, with its `\cs(r,g,b)` colours; Windower's
outline is approximated with a 1 px shadow. Subtarget commands (`<st>`, `<stnpc>` ...) are untested in
game.

**Gear Sets** (Settings > GearSwap > Sets, or `/fpui gearswap sets` to open it there): the loaded file's sets
with a filter, one set as the equipment viewer's 4 x 4 icon grid with a slot list beside it (items not
in your inventory / wardrobes in red), **Equip**, and **Edit**: an in-game editor for the Lua that
assigns that set, found in your files (`data\<Name>\`, `data\common\`, `data\`, `libs\`; the loaded file
first). Save checks the file didn't change on disk and still compiles, keeps a `.bak` of the original,
writes atomically and runs `/gs reload`. **Open in editor** opens the file at that line in VS Code,
Notepad++ or Notepad.

How it works: Lua 5.1.5 (`third_party`, patched like Windower's Lua for `'x':format()` syntax) is built
into the DLL; `src\gearswap\runtime.cpp` provides the `windower.*` functions from Ashita data
(`src\modules\mod_gearswap.cpp`). `tools\test_gearswap.cpp` runs the real GearSwap headless against a
fake player: `cmake --build --preset x86-Release --target test_gearswap`, then
`out\build\x86-Release\test_gearswap.exe`.

## Chat replacement: how it works

- **Capture:** `HandleIncomingText` sees every line with its chat mode. If another plugin or addon
  already rewrote the line, its version is used.
- **Decoding** (`src/chatparse.cpp`):
  - Shift-JIS (cp932) is converted to UTF-8.
  - `0x1E/0x1F nn` color codes become colored segments.
  - `0x7F` control pairs are dropped.
  - Auto-translate tokens are expanded with `IChatManager::ParseAutoTranslate` and shown as green `{phrase}`.
  - Element glyphs appear as `[Fire]` etc.
- **Inline colors:** the game's exact inline palette is not reproduced. Highlight codes use art-kit
  colors (gold_hi / orb_cyan). FancyChat's color tables are GPL-3 and were deliberately not copied.
- **Hiding the native log** (`hidenative`, default on): the documented mechanism is returning
  `true` from `HandleIncomingText`, which blocks the line from the game's log. FancyChat's
  `blockAll` does the same thing through Lua `e.blocked`. Safety rules:
  - NPC dialogue modes 150/151 are never blocked.
  - Nothing is blocked while the FarplaneUI chat window is hidden.
  - Chat **input** stays native.
  - Ashita's own messages still reach our window.
- **Fonts:** TTFs load through `IGuiManager::AddFontFromFileTTF` and sizes use `PushFont(font, size)`
  (ImGui 1.92 dynamic fonts). If the file is missing or fails to load, the default ImGui font is
  used at the chosen size, and the settings tab shows why.

## Minimap

The map is the game's own, found the way atom0s's Minimap plugin finds it (closed source; same signatures and field
names in its binary), as documented in source by boussole (https://github.com/loonsies/boussole, src/map.lua,
src/texture.lua):
1. Find the client's map table and floor function.
2. Pick the entry for the current zone and floor.
3. Resolve the map DAT via IResourceManager::GetFilePath (works with XiPivot overlays).
4. Decode the image (bitmap or DXT).
5. Place the player with mapX = X*|scale|/5 - offsetX (and -Y for Y) in 512-unit map space.

Load order:
1. `resources\farplaneui\maps\<zone>_<floor>.png` (same layout as the game map)
2. the game DAT
3. legacy `<zone>.png` with ini calibration:
   ```
   [minimap]
   z<zone>_scale = <texture px per yalm>
   z<zone>_ox    = <texture x of world 0>
   z<zone>_oy    = <texture y of world 0>
   ```
   Mapping is `px = ox + x*scale`, `py = oy - y*scale`.

Commands: `/fpui minimap reload | debug | zoom <x>`.

## Adding a module

1. Declare `class MyModule final : public IModule` (see `src/module.hpp`; every hook has a no-op default).
   - `Name()` is the ini section and the `/fpui <name>` prefix.
   - Implement what you need:
     - `Load`/`Save` read and write your `[section]` via `IConfigurationManager`, using `ui::SetF/SetI/SetB/GetS`.
     - `Direct3DInit` creates textures (`ctx.Art("piece")`, `ctx.textures->File/Memory`).
     - `Render` draws ImGui windows.
     - `RenderSettings` draws your settings tab.
     - `Command` handles your subcommands.
     - `IncomingText` and `IncomingPacket` are the event taps.
2. Use `mod::BeginPanel/EndPanel` (`src/modules/common.hpp`) for a themed, art-framed window that docks into
   a `ctx.layout` slot. Use `mod::DockCommand/DockSettings/LoadDock/SaveDock` for the standard
   dock/undock/lock/show behaviour. Add a `Rect` to `Layout` and fill it in `plugin::ComputeLayout`.
3. Register it in `plugin::plugin()` (`modules_.push_back(std::make_unique<MyModule>())`), add the files to
   `CMakeLists.txt`, and call `ctx.MarkDirty()` whenever a setting changes (saves are debounced).

## Native UI auto-hide

`[native]`, `/fpui native party|target|chat [on|off]`. On load FarplaneUI hides the native elements it replaces and
restores them on unload:
- **Party / alliance list** (default on) and **target bar** (default off): the method of atom0s's Ashita addon
  `hideparty` (https://github.com/AshitaXI/Ashita-v4beta/tree/main/addons/hideparty). Two signatures in FFXiMain.dll
  find the party0/1/2 and target primitive objects; each frame the visibility bytes (prim+0x69/0x6A) are written,
  guarded with VirtualQuery. If a signature isn't found (client update), FarplaneUI warns and leaves that element up.
- **Native chat log** (default on): incoming lines are kept out of the native log while the FarplaneUI chat window is
  shown, and the log window is pinned closed with the method from the FancyChat addon (ariel-logos, GPL-3,
  https://github.com/ariel-logos/Fancychat, lib/lifecycle.lua + lib/render.lua): sig
  `A1????????C64059018B0D????????C6415901C20800`, window slots at sig+0x01 / sig+0x0B, and 0 written every frame to
  the uint32 at obj+0x34 (the window's stay-open timer). Blocking stops while the chat module is hidden; lines
  blocked earlier can't be put back after unload.

## Target ring

`[target]`, `/fpui target [on|off]`, `ring`, `bar`, `size <x>` (ring scale, follows model size), `flip` (height axis,
if the ring floats or sinks), `debug` (camera state, target index, entity and projected screen position). A pale-gold
ground ring and facing arrow under the current target (`GetTargetIndex(GetIsSubTargetActive())`, so sub-targets
count). "Colour ring by aggro" (`aggroRing`, default on): before anyone claims it, a monster's ring takes its
nameplate colour; once claimed, the claim colour. The camera is captured from the game's first perspective draw each
frame (either handedness; small off-screen passes skipped), with the device transforms at Present as the fallback.

## Layering

With `under_ui` (the default), the mask is drawn from the plugin's Direct3D draw-primitive callbacks. It goes in right before the first pre-transformed (XYZRHW) UI draw to the back buffer, after the 3D world has finished. This is the same heuristic the Lua addon uses. If no such draw is seen in a frame, the mask falls back to EndScene, which puts it over the UI. `over_ui` always uses EndScene.
