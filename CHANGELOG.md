# FarplaneUI changelog

What changed in each version, newest first. The installer and the farplane.org guide show the current version's
section under "What's new".

## 3.33

### Fixed

- **The minimap and compass show the right grid square.** They could be one letter or number too high, such as I-8 when
  the game's map put you in H-8.

## 3.32

### Changed

- **Settings are grouped by what they do.** The sidebar has ten groups, from Look & Layout to System, instead of three.
  A new Theme & Layout page holds the colour theme, the Ember Dock options (they were in Chat) and Reset layout (it was
  in Background & mask). Your saved settings stay as they are.

### Fixed

- **Ctrl+E and Ctrl+I freezes.** The first save after installing or updating FarplaneUI still handed every setting
  Ashita hadn't seen to it one by one, hundreds of them after an install, and on some PCs that stopped the game for
  seconds. Saving settings no longer goes through Ashita at all.
- **Ctrl+R replies to a tell with a game menu up.** The key did nothing while the game had a menu open, and the macro
  bar that Ctrl brings up can count as one. Ctrl+S, T, P and L work then too.

## 3.31

### Fixed

- **Walls hide quest markers, nameplates and the target ring with Phoenix Lighting.** In 3.3, with the Phoenix
  Lighting plugin loaded, they showed through walls. They're hidden behind walls again, and nameplate text stays sharp.

## 3.3

### Changed

- **The PhoenixXI launcher loads FarplaneUI.** Turn FarplaneUI on in the launcher to start it with the game. Setup no
  longer adds `/load farplaneui` to `scripts\default.txt`: with the launcher's line too, FarplaneUI was loaded twice.
  When the launcher loads FarplaneUI, Setup removes the line an earlier Setup added.

### Fixed

- **Tell banners show the whole message.** The first character of every tell was missing, and a one-letter tell came
  through blank.
- **Nameplates and the target ring show with Phoenix Lighting.** With the Phoenix Lighting plugin loaded, monsters'
  names vanished within nameplate range and targets had no ring. While it's loaded, nameplates and the ring draw flat
  on the screen, so walls don't hide them.

## 3.2

### New

- **Reset the layout.** `/fpui reset layout`, or Settings, Background & mask, General, Reset layout (click Reset, then
  Confirm), puts every panel back as it ships: shown, docked, in its place, and the layout editor's moves undone. Theme,
  colours and other settings stay. If the Modern theme shows the party in the dock instead of its own frame, or a panel
  floats where it shouldn't, this puts it right.

## 3.1

### New

- **A second look for the dock: Modern.** `/fpui theme modern` (or Settings) switches the dock to the Modern
  theme: navy glass and gold trim cut from the Modern UI art, a compass rose whose letters turn with the camera,
  framed status bars, and its own layout. The party leaves the dock for its own frame at the bottom right, only as
  tall as the party and growing upward as members join, with a "PARTY (n/6)" tab, the leader's star, each member's
  jobs and levels, and HP, MP and TP bars with their values. The equipment grid and gil sit at the dock's right end.
  The COR roll tracker stands on the party frame's top edge. `/fpui theme ember` goes back. In Modern, the layout
  editor and UI scale don't move or resize the dock panels yet.
- **Your own font colours, per theme.** Settings, Chat, Ember Dock sets the text, secondary text and hint colours;
  Settings, Chat, Colors sets each chat line (say, shout, yell, tell, party, linkshell, linkshell 2, emote, battle
  lines and more). Each theme keeps its own. **Game** puts a line back to the game's own colour, including any you
  changed in the game's Config.

### Changed

- Text in the dock is the game's white by default.

### Fixed

- **Renaming a macro book works again.** The chat window took over the game's name field and sent the name to chat.
  Space and / in a game menu now stay the menu's too.

## 2.9

### New

- **`/fpui chat trace` records what the chat window did, for bug reports.** It writes the log keys, Enter and Escape,
  and each step of moving a game input (such as a tell from the search window) into the chat window, with times, to
  `logs\farplaneui_chat_trace.log`. Turn it on, reproduce the problem, turn it off and send the file. It never
  records what you type. `/fpui chat enterlog` still works.
- **Shadows on your party members.** Turn on Settings, Shadows, Style, Party members (or `/fpui shadows party on`)
  to see each party member's Copy Image count on them, in its own style: pips above the head by default. The game
  shares buffs only for your own party, so alliance members and other players can't be shown.

## 2.8

### Fixed

- **F, F with no effects up no longer opens the game's chat log.** With nothing on you to cancel, a second F (or
  numpad +) used to wake the game's own log over the chat window. It now does nothing, like the game.

## 2.7

### Fixed

- **Sending a tell from the search window goes through the chat window.** Choosing a player in `/sea` results and
  sending a tell opened the game's own input bar, which lagged and was slow to send. FarplaneUI now takes the
  `/tell Name ` the game puts there, closes the game's bar and opens its own input line with it.
- **The chat key trace no longer records what you type.** `/fpui chat enterlog` wrote every key you pressed to its
  log file, including text typed into chat. It now writes only F, numpad + and Enter.
- **The expanded log keeps clear of the chat window when it sits high on the screen.** With the input line open and
  the chat window near the top, the log covered it. The log now goes below the chat window when there is more room
  there.
- The expanded log's opening animation runs at the same speed at low frame rates. Below 20 fps it used to take
  longer.
- With the kill counter off, `/fpui dps kills <n>` and `kills reset` no longer change the hidden count. They tell you
  the counter is off.
- The fishing clip's Change button tooltip shows the clip that actually plays.

## 2.6

### Fixed

- **Monster levels and resistances follow PhoenixXI's own layouts.** Where Phoenix replaced or re-levelled monsters,
  the target bar and nameplates showed nothing or the retail numbers. King Ranperre's Tomb's Tomb Worms (60–62) and
  Dire Bats (62–64), for example, had no levels or resistances at all. Thousands of spawns across the game now use
  the server's levels, and their resistances and drops are matched to the name the game shows.
- The monster details window is titled with the name the game shows.

## 2.5

### New

- **Turn the kill counter off.** The Kills row in the damage meter's side window has a "Count" switch, the damage
  meter settings have a "Kill counter" switch, and `/fpui dps kills off` does the same. Off stops counting and hides
  the count from the meter's header; the side window keeps just the switch. Your count is kept for when you turn it
  back on.

## 2.4

### New

- **Expanded chat log, like the game's.** F then Enter, or numpad + then Enter, opens the full-height log. It grows
  out of the chat window, the rest of the screen dims behind it, and Escape folds it back. Read back through old chat
  with the arrow keys (a line), Page Up / Page Down (a page), Home (the top) and End (the latest line), or the mouse
  wheel. After F, a hint shows what Enter does. The animation and the dim can each be turned off in the Chat
  settings.

### Fixed

- The chat window no longer shows through the expanded log. Opening the input line while the log is expanded puts
  the input below it.

## 2.3

### Fixed

- **Fishing sound cues play out of the box.** The "fish on" and "release it" clips now come with FarplaneUI. Before,
  they were only found if the PhoenixTracker addon was installed, so the cues were silent for most people. The clips
  are from PhoenixTracker, by Skold, Grimwald and Slowed.

## 2.2

### Fixed

- **F, F, Enter cancels a buff again.** With F kept away from the game's chat log, pressing F twice no longer reached
  the status icons. It does again: F, F moves the game's cursor onto your status icons, and Enter cancels the
  selected effect, such as Sneak, Invisible or Utsusemi shadows. F then Enter still opens the expanded log.

## 2.1

### Fixed

- **Ctrl+I / Ctrl+E freezes, for real this time.** 2.0 moved the settings file write to the background, but each
  save still handed all ~630 settings to Ashita one by one, and on some PCs that alone took seconds. Now only the
  settings that changed are passed on, so opening a window hands over one. The performance log (`/fpui perf`)
  shows each part of a save separately.

## 2.0

### Fixed

- **Long freezes when changing a setting or opening a window.** Saving FarplaneUI's settings could stop the game for
  10 seconds or more on some PCs, as the settings file was rewritten once for every setting. It's now written once,
  in the background, so the game doesn't wait for it.

### Changed

- **Update without closing the game.** Setup no longer asks you to close Final Fantasy XI. If FarplaneUI is loaded,
  it asks you to type `/unload farplaneui` first, then you type `/load farplaneui` when it's done.

## 1.9

### New

- **Kill counter on the DPS meter.** The meter's side window has a Kills row: type a number to start from, and each
  monster you (or your pet) defeat adds one. Turn on "Party kills" to count your party's kills too. The count is kept
  across log-outs. `/fpui dps kills 250` sets it from chat, and `/fpui dps kills reset` clears it. The docked meter
  shows the count in small text next to its buttons.

### Changed

- **Party and alliance frames name the zone.** A member in another zone shows the zone they're in, such as "Port
  Jeuno", instead of "other zone".

## 1.8

### Fixed

- **Items window: Sort works like the game's.** Sort merges partial stacks and lists the bag in the game's own
  order: crystals first, then everything else by item. Before, only the stacks were merged, so the button often seemed to do nothing. New items
  go at the end until you sort again, and every bag is sorted again after a zone.

## 1.7

### Fixed

- **Auto-translate list and the arrow keys.** With the list of phrases open in the chat line, Down and Up now move
  through it (as Tab and Shift+Tab do) instead of bringing back earlier lines.
- **The auto-translate list stays in front.** It could open behind the chat log, out of sight.

## 1.6

### Changed

- **Songs: who missed the recast.** When a song is recast and someone was out of range, they get a row of their own
  on the Timers panel, such as "Mage's Ballad II · Duck", and the refreshed row shows the new time. Before, the one
  shared row kept counting down their old song, so it looked as if the recast hadn't taken.

## 1.5

### Changed

- **Ready Check redesign.** Thumbs up / thumbs down buttons replace Yes / No, and a close X in the top right replaces
  the Close bar. Your answer stays lit and you can still change it. Members sit in fixed columns, so "Not ready" no
  longer runs into the job. For macros: `/fpui ready up`, `/fpui ready down`, `/fpui ready close` (closing doesn't
  answer). Still compatible with XIUI over party chat.

### Fixed

- **XP strip reset button.** Clicking it now asks to confirm, and Shift-click resets straight away; before, neither did
  anything. Every reset now says so in chat.

## 1.4

### New

- **Corsair rolls on the Timers panel.** Every Phantom Roll on each party member gets a timer with the number it's on,
  such as "Chaos Roll (11)", so a Corsair can keep track of more than two rolls across the party. Hover a row for the
  roll's effect at that number. A Double-Up starts the timer over and a bust removes it.
- **Roll job bonus.** When the roll's job is in your party (a Warrior for Fighter's Roll, a Samurai for Samurai Roll, and so
  on), the Corsair panel and the roll timers include the bonus, such as "+17% Dbl Atk  WAR+6". Hover a roll to see
  whether it applied, or what that job would add.
- **Ember Glow.** Your target gets an outline around its own model, in its nameplate's colour, with a softer outline
  for the sub-target. Monsters attacking you (or, if you choose, every monster nearby) get a faint one. Walls still hide
  it. `/fpui np glow` turns it on or off. `/fpui np glow who target|attackers|all`, `width`, `bloom`, `quality`,
  `alpha`, `range`, `text` and `color` adjust it, and the Nameplates settings have the same options. The ground ring
  isn't drawn under a monster the outline is on; if the outline can't draw on your setup, the ring stays.

- **Update notice in the alerts window.** When a newer FarplaneUI is out, a banner says so once for that version, as
  well as the chat line. It has its own on/off, sound and time under Alerts in the settings, or `/fpui alerts update off`.

### Changed

- **Nameplates hide behind walls and floors**, like the quest pins, instead of showing through them.
- **No doubled target info.** When your target has a nameplate, the name pill, resist chips and HP readout under its
  ring are left out, since the plate shows them. Targets without a plate (players, NPCs, out of plate range) keep them.
- **Lighter nameplates.** The box behind the name is gone. The name has a soft glow instead, so it stays readable
  without covering the scene.

## 1.3

### New

- **Keys for the side panels**, for playing without the mouse. **Ctrl+Shift+T** Treasure pool, **D** DPS meter,
  **R** Tracker, **Q** Quests, **C** Craft guide (press again to close). **Ctrl+Shift+N** and **Ctrl+Shift+B** step
  through the panels, **Ctrl+Shift+X** closes them all, and **Escape** closes the newest. The keys only work while the
  chat line is closed. `/fpui keys` lists them and `/fpui keys set quests alt+q` changes one.

### Changed

- **Nameplates are on by default**, in FarplaneUI's own fonts, replacing the game's monster names. `/fpui nameplates off`
  turns them off, and that choice is kept.

## 1.2

### Fixed

- With the HeadsUp plugin loaded, FarplaneUI couldn't move the game's command menu, so it stayed in the game's spot
  over the chat box. It now goes where you put it again, whichever plugin loads first.

## 1.1

### New

- **Windows installer.** FarplaneUI now installs with a normal Setup program instead of a zip. It finds your PhoenixXI
  folder by itself (or lets you browse to it), sets up the DAT overlay in XIPivot, adds the load line, and installs the
  Visual C++ runtime if it's missing. Uninstall from Settings > Apps puts everything back.
- **Update notice.** Once a day FarplaneUI asks farplane.org whether a newer version is out and tells you in chat.
  `/fpui update` opens the download page; `/fpui update off` turns the check off.
- **World Info, redesigned.** Click the weather icon at the right end of the clock pill (or type `/fpui world`):
  - **Weather:** your zone's next five days, and every zone that can roll an element today or tomorrow, with an
    "Open zones only" filter.
  - **Guilds:** every guild shop's hours, open or closed, and when that changes; today's guild point turn-ins grouped
    by rank, with yours highlighted.
  - **Travel:** every airship, boat, manaclipper and barge, boarding first, with departure times in Vana'diel and your
    own clock.
  - **Calendar:** Vana'diel time, the moon, race-specific gear this week and next, conquest and daily resets, and
    your home point.
- **World Info in chat:** `/fpui world where ice`, `next jeuno`, `shop smithing`, `rse`, `moon`, `conquest`, `time`,
  `homepoint`.
- **Home point** in the zone pill's tooltip.
- **Time to level** on the points strip, after XP/hr: "lvl in 1:25".
- **Respawn timers.** When a placeholder dies near you (anyone's kill), the Timers panel counts down to its respawn
  window and shows which NM it can pop. `/fpui recast respawns on|off|clear`.
- **Fishing bar.** With the game's party window hidden, its fatigue gauge was hidden too. FarplaneUI now shows its own
  in the cast bar's place while a fish is on the line: the fish's live stamina, time left, and gold arrows.
  `/fpui fishbar on|off|status`.
- **The compass folds while you fish**, like the game's, and opens again when you can cast.
- **Magic land chance on the target bar.** Targeting a monster shows how its resistances change your odds per
  element, such as "Fire +12%" or "Ice -20%", or "Dark resists" when it auto-resists. Hover a badge for the details.
  It compares against a neutral monster and doesn't account for your gear.
- **NPC details.** Target a shopkeeper or an NPC that takes trades and press **Details** to see what they sell, with
  prices (or "prices vary" where fame or nation rank sets them), and which items they take in trade.
- **Nameplates.** Labels over the monsters around you, coloured by what they'll do: red will attack you, green won't,
  orange or gold for notorious monsters, purple for placeholders. Each shows its level and a mark for linking or true
  sight, and they replace the game's own monster names. Turn them on with `/fpui nameplates on`.
- **The target ring takes the nameplate's colour** for an unclaimed monster, so you can see at a glance whether it
  will attack.

### Changed

- The clock pill's separate World Info button is gone; the weather icon opens World Info instead, which gives long
  zone names their room back.
- World Info scales with your screen resolution, and its buttons and tabs are bigger and easier to hit.
- `/fpui worldinfo` is now `/fpui world` (the old name still works).

### Fixed

- Clicking through World Info's tabs could crash the game on the Guilds tab.
- Guild turn-ins sometimes paired the wrong normal and high-quality items.
- Unloading FarplaneUI could freeze the game for up to half a minute when a website was slow to answer.
