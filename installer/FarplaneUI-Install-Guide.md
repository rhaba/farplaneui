# FarplaneUI {{VERSION}}

FarplaneUI is a full HUD replacement for Final Fantasy XI on PhoenixXI, built as an Ashita v4 plugin. It replaces the game's party list, target bar, chat log, timers and menus with a modular Ember Glass interface: one dock along the bottom of the screen, plus panels (Loot, Quests, Craft Guide, DPS and more) that open from tabs on the screen edges when you need them.

FarplaneUI is approved for use on PhoenixXI.

**Download:** `{{SETUP_FILE}}` from the members section of farplane.org · Released {{RELEASED}}

---

## Contents

1. [What's new](#whats-new)
2. [Before you install](#before-you-install)
3. [Install](#install)
4. [What gets installed](#what-gets-installed)
5. [XIPivot and the DAT files](#xipivot-and-the-dat-files)
6. [Using FarplaneUI](#using-farplaneui)
7. [Common commands](#common-commands)
8. [Updating and uninstalling](#updating-and-uninstalling)
9. [Troubleshooting](#troubleshooting)
10. [Credits](#credits)

---

## What's new

Changes in {{VERSION}}, then the two versions before it. Every version's changes are in `docs\FarplaneUI\CHANGELOG.md`
in your PhoenixXI folder.

{{CHANGES}}

{{EARLIER_CHANGES}}

---

## Before you install

You need:

| Requirement | Why | Where to get it |
|---|---|---|
| **PhoenixXI**, installed through the PhoenixXI launcher | FarplaneUI is an Ashita v4 plugin and loads inside the PhoenixXI client | The PhoenixXI website |
| **Microsoft Visual C++ Redistributable, x86 (32-bit)** | The plugin is a 32-bit DLL built with Visual C++. Without the runtime it fails to load with **error 126** | **Setup installs it for you** if it's missing |
| **XIPivot** *(only for the DAT files)* | Loads the window frames and the Farplane title screen. **It ships with PhoenixXI already** | See [XIPivot and the DAT files](#xipivot-and-the-dat-files) |

The examples below use `C:\PhoenixXI`, the usual PhoenixXI folder. If yours is somewhere else, Setup finds it, and everything goes into your folder instead.

---

## Install

FarplaneUI comes as a normal Windows installer, `{{SETUP_FILE}}`, from the members section of the Farplane website.

1. **The game can stay open.** If FarplaneUI is loaded, Setup asks you to type `/unload farplaneui` in game first, since it can't replace a plugin that is in use.
2. **Run `{{SETUP_FILE}}`.**
   Windows may show **"Windows protected your PC"**, because the installer isn't signed with a paid certificate. Click **More info**, then **Run anyway**.
3. **Check the folder.** Setup finds your PhoenixXI folder by itself: it reads the folder the PhoenixXI launcher uses, then looks for `PhoenixXI` on each drive. If it can't find it, or you have more than one, click **Browse** and choose the folder that contains `Ashita.dll` and `plugins` (usually `C:\PhoenixXI`).
4. **Click Install.** If the 32-bit Visual C++ runtime is missing, Setup installs it too, and Windows asks for permission first.
5. **Turn FarplaneUI on in the PhoenixXI launcher.** Setup doesn't add FarplaneUI to your startup script; the launcher loads it when the game starts.
6. **Start the game** from the PhoenixXI launcher. The Farplane art replaces the FINAL FANTASY XI logo on the title screen, and the FarplaneUI dock appears once you're in game.
7. In game, type `/fpui status`. It should report **v{{VERSION_SHOWN}}**.

If the dock doesn't appear, check that FarplaneUI is turned on in the launcher, or type `/load farplaneui` in game, and see [Troubleshooting](#troubleshooting).

---

## What gets installed

Setup puts each part where PhoenixXI expects it, and changes one settings file only as far as FarplaneUI needs:

| What | Where | What it is |
|---|---|---|
| `FarplaneUI.dll` | `C:\PhoenixXI\plugins\` | The plugin itself (32-bit Release build) |
| `farplaneui\` | `C:\PhoenixXI\resources\farplaneui\` | Art, fonts, icons, sounds and data the plugin reads: Ember Glass textures, timer icons, monster data, and the bundled GearSwap libraries |
| `EmberGlass\` | `C:\PhoenixXI\polplugins\DATs\EmberGlass\` | The Ember Glass DAT overlay, loaded by XIPivot (see below) |
| `FarplaneUI\` | `C:\PhoenixXI\docs\FarplaneUI\` | This guide and a plain-text readme |
| One line in `pivot.ini` | `C:\PhoenixXI\config\pivot\pivot.ini` | Adds `EmberGlass` to the end of your overlay list and keeps every DAT mod you already have. If you have no `pivot.ini`, Setup creates one |

Setup doesn't add `/load farplaneui` to `C:\PhoenixXI\scripts\default.txt`: the PhoenixXI launcher writes that line when you turn FarplaneUI on there. Earlier versions of Setup added their own line, which loaded FarplaneUI twice once the launcher loaded it too. When the launcher loads FarplaneUI, Setup removes that old line. The launcher's own block is never touched.

FarplaneUI creates its own settings the first time it runs, in `C:\PhoenixXI\config\farplaneui\farplaneui.ini`. Setup never touches that folder, so updating never resets your settings.

Its logs go to `C:\PhoenixXI\logs\farplaneui_*.log`.

---

## XIPivot and the DAT files

### What DAT files are

Final Fantasy XI keeps all of its art, models and interface graphics in numbered `.DAT` files under `SquareEnix\FINAL FANTASY XI\ROM\`. Changing how the game itself draws something, such as the frames around menus or the title screen, means supplying a different copy of one of those files.

### What XIPivot does

XIPivot is a PhoenixXI plugin (`C:\PhoenixXI\polplugins\pivot.dll`) that loads **replacement DAT files from a separate folder** instead of overwriting the game's originals. Each folder of replacements is called an **overlay**. Overlays live in `C:\PhoenixXI\polplugins\DATs\`, and the list of overlays to load is in `C:\PhoenixXI\config\pivot\pivot.ini`.

Because nothing in the game folder is overwritten, removing a DAT mod is as simple as taking its line out of `pivot.ini`.

**XIPivot comes with PhoenixXI.** It must be **switched on** for the DAT files to work. You can check in `C:\PhoenixXI\config\boot\phoenix-launch.ini`: under `[ashita.polplugins]` it should say `pivot = 1`.

### You need XIPivot for the DAT files, not for the plugin

| Without XIPivot | With XIPivot |
|---|---|
| The FarplaneUI plugin works fully: dock, chat, timers, windows, everything drawn by FarplaneUI | Everything on the left, **plus** the Ember Glass frames on the game's own menu windows and the Farplane title screen |
| The game's own menus keep their original frames, and the title screen shows the FINAL FANTASY XI logo | |

### The FarplaneUI DAT files

All of them are in the `EmberGlass` overlay:

| File (inside `polplugins\DATs\EmberGlass\`) | Replaces | What you'll see |
|---|---|---|
| `ROM\0\14.DAT` – `ROM\0\21.DAT` | The game's 8 window frame styles | Brass frame and dark navy glass on the game's own menus (Items, help strip and so on), whichever frame style you picked in the game's config |
| `ROM\119\50.DAT` | The title screen logo | The Farplane art ("Created by" · FARPLANE · Phoenix · Linkshell) in place of the FINAL FANTASY XI logo |
| `ROM\0\2.DAT` | The small lobby logo | The same Farplane art, sized for that slot |

Each file is the game's own file with only the image inside replaced. The size and layout are unchanged, and nothing else is touched. The artwork is original.

### What Setup does to `pivot.ini`

Setup adds **one line** at the end of the `[overlays]` list, using the next free number, and leaves your other DAT mods as they are:

```ini
[overlays]
0=EraDATs
1=XiView-Widescreen
2=EmberGlass
```

If you have no `pivot.ini` yet, Setup creates one that loads only EmberGlass, with `root_path` set to your own `polplugins\DATs` folder. Uninstalling FarplaneUI takes the `EmberGlass` line out again.

### Already using DAT mods?

When two overlays contain the same file, **the lower number wins**. The usual overlays don't replace the same files as EmberGlass, so the order normally doesn't matter. The exception is a title-screen mod: some XiView packs replace `ROM\119\50.DAT` too. If you use one and want the Farplane title screen, give EmberGlass a lower number than that pack.

**After any change to `pivot.ini`, restart the game.** The title screen is read at start-up.

---

## Using FarplaneUI

### The layout

- **The dock** runs along the bottom of the screen: party, target, chat, status, compass and clock, and timers. It's always on.
- **Side tabs** on the left and right screen edges open panels on demand, such as Loot, Quests, Craft Guide, DPS and Tracker. Click a tab to open its panel and click it again to close it. A number or dot on a tab means something new is waiting.
- **Settings:** type `/fpui` to open the settings window, with one page per module.

### Main features

| Feature | What it does |
|---|---|
| **Party and Alliance** | Six-row party list with HP, MP and TP, buffs and party buff timers. Replaces the game's party list |
| **Target Bar** | Target HP, debuffs on the target, resistances and weaknesses, and its drops |
| **Chat** | Full replacement for the game's chat log: tabs, timestamps, colours, copy, and its own input line |
| **Items and Equipment** | **Ctrl+I** opens your bags and **Ctrl+E** your equipment. Drag and drop to move, equip or take off; right-click for Use, Equip, Move or Drop. Works in combat |
| **GearSwap** | Built-in GearSwap. In its set grid, click a slot or drop an item on it to put that piece in the set |
| **Timers** | Your recasts, party members' ability recasts, and party buffs such as songs and Corsair rolls (with the roll's number). The same ability or song on several members shares one row |
| **Nameplates and Ember Glow** | A label over each nearby monster, its name coloured by its /check and whether it will attack you. Your target gets an outline around its model in the same colour; walls still hide both |
| **Combat Text** | Floating damage numbers. Crits, weapon skills, magic bursts and skillchains glow |
| **CrankWatch** | Big on-screen weapon skill damage, coloured by size (BIG HIT, MASSIVE HIT, CRANKED), with your average, a CRITICAL stamp and the skillchain window |
| **Skillchains, Cast Bar, DPS Meter, Treasure Pool, Loot Feed, Quests, Craft Guide, Minimap, Phoenix Tracker** | Each is a module with its own settings page in `/fpui` |
| **Native UI** | Hides the game's own windows that FarplaneUI replaces, and gives them back when you unload |

### Keyboard

| Keys | Action |
|---|---|
| **Space** or **/** | Open the FarplaneUI chat line |
| **Ctrl+S** / **Ctrl+T** / **Ctrl+P** / **Ctrl+L** | Chat line on /say, /tell, /party or /linkshell |
| **Ctrl+R** | Reply to the last tell. Press again to cycle through recent senders |
| **Enter** / **Escape** | Send or cancel the chat line |
| **F**, then **Enter** | Expand the chat log. **Escape** closes it |
| **Ctrl+I** / **Ctrl+E** | Items window / Equipment window |
| **Ctrl+C** | Check your target |
| **Ctrl+Shift+T** / **D** / **R** / **Q** / **C** | Side panels: Treasure pool, DPS meter, Tracker, Quests, Craft guide. Press again to close |
| **Ctrl+Shift+N** / **Ctrl+Shift+B** | Step to the next / previous side panel; past the last one closes them |
| **Ctrl+Shift+X** | Close every side panel. **Escape** closes the newest one |

### Moving things

Most windows can be moved: `/fpui <module> undock` lets you drag and resize a window, and the position is saved. `/fpui <module> dock` puts it back in the dock. `lock` and `unlock` fix it in place or free it. To rearrange the side tabs, open the rail settings in `/fpui`.

---

## Common commands

All commands start with `/fpui`. `/farplane` and `/farplaneui` work too.

| Command | What it does |
|---|---|
| `/fpui` | Open the settings window |
| `/fpui status` | Show the loaded version and module report |
| `/fpui save` | Save settings now |
| `/fpui update` | Check for a new version now, and open the download page when there is one |
| `/fpui <module> show` · `hide` | Show or hide a module (for example `/fpui chat hide`) |
| `/fpui <module> undock` · `dock` · `lock` · `unlock` | Move a window, or put it back in the dock |
| `/fpui items` | Toggle the Items window (Ctrl+I) |
| `/fpui items equipment` | Toggle the Equipment window (Ctrl+E) |
| `/fpui items hotkeys on` · `off` | Turn the Ctrl+I / Ctrl+E shortcuts on or off |
| `/fpui keys` | List the side panel keys. `/fpui keys set quests alt+q` changes one, `none` clears it, `reset` restores them, `off` turns them off |
| `/fpui gearswap on` | Turn on the built-in GearSwap. Your files go in `config\farplaneui\gearswap\data\<YourName>\` |
| `/fpui chat ts on` · `off` | Chat timestamps |
| `/fpui chat copy 20` | Copy the last 20 chat lines to the clipboard |
| `/fpui chat font size 14` | Chat text size |
| `/fpui chat fkey off` | Give the F key back to the game (its log and status-icon navigation) |
| `/fpui recast group off` | Timers: one row per party member instead of grouped |
| `/fpui np glow` · `on` · `off` | Ember Glow outlines. `/fpui np glow who target`, `attackers` or `all` picks which monsters get one |
| `/fpui crankwatch test crit` | Preview CrankWatch (`test`, `test big`, `test massive`, `test sc` also work) |
| `/fpui crankwatch reset` | Reset your weapon skill average |
| `/fpui rail tabs classic` · `large` | Smaller or larger side tabs |
| `/fpui native` | Show which of the game's windows FarplaneUI is hiding |
| `/fpui faults status` | List anything FarplaneUI turned off after an error |
| `/fpui faults reset` | Retry anything that was turned off |

Each module's settings page in `/fpui` lists its options in full.

---

## Updating and uninstalling

**FarplaneUI tells you when there's an update.** Once a day it checks the Farplane website, and when a newer version is out it says so in your chat log. Type `/fpui update` to open the download page (sign in with Discord), or turn the check off on the **Updates** page in `/fpui`.

**To update,** type `/unload farplaneui` in game (or close the game) and run the new Setup. When it's done, type `/load farplaneui`. It finds the folder you used last time and replaces FarplaneUI in place. Your settings in `config\farplaneui\` and your `pivot.ini` overlays are kept.

**To uninstall,** type `/unload farplaneui` in game (or close the game), then open Windows **Settings > Apps > Installed apps**, find **FarplaneUI** and choose **Uninstall**. That removes the plugin, its art, the EmberGlass DAT files, this guide, the `EmberGlass` line in `pivot.ini` and any `/load farplaneui` line an earlier Setup added. Turn FarplaneUI off in the PhoenixXI launcher as well, so it stops trying to load it.

Your settings and GearSwap files in `C:\PhoenixXI\config\farplaneui\` are kept in case you reinstall. Delete that folder if you want them gone.

The game's own windows come back automatically when FarplaneUI unloads.

---

## Troubleshooting

| Problem | Fix |
|---|---|
| **"Windows protected your PC" when running Setup** | The installer isn't signed with a paid certificate. Click **More info**, then **Run anyway** |
| **Setup can't find PhoenixXI** | Click **Browse** and choose the folder that contains `Ashita.dll` and `plugins` |
| **"Failed to load plugin" or error 126** | The 32-bit Visual C++ runtime is missing. Run Setup again, or install <https://aka.ms/vc14/vc_redist.x86.exe> (the x86 one), then restart the game |
| **The dock doesn't appear** | Type `/load farplaneui`. If that works but it doesn't load on its own next time, turn FarplaneUI on in the PhoenixXI launcher |
| **The title screen still shows the FINAL FANTASY XI logo, or the menus keep their old frames** | Check that `pivot = 1` is set under `[ashita.polplugins]` in `config\boot\phoenix-launch.ini`, that `pivot.ini` lists `EmberGlass`, and that the files are in `polplugins\DATs\EmberGlass\ROM\`. Restart the game after any change. If another title-screen mod is listed with a lower number, move EmberGlass above it |
| **A FarplaneUI module stopped working** | Type `/fpui faults status` to see what was turned off and why, and `/fpui faults reset` to retry. If it keeps happening, send us the `logs\farplaneui_*.log` files |
| **A game window I want is hidden** | `/fpui native` lists what FarplaneUI hides. Each one can be turned off on the **Native UI** page in `/fpui` |
| **The F key no longer scrolls the game's log** | That's on purpose: F is kept away from the game so its log doesn't cover the FarplaneUI chat. F then Enter opens FarplaneUI's expanded log, and F, F still reaches your status icons. `/fpui chat fkey off` gives F back |

---

## Credits

FarplaneUI is made by the Farplane linkshell on PhoenixXI.

It builds on work by others:

- **CrankWatch** is rebuilt from VelnerXI's CrankWatch for Windower (twitch.tv/VelnerXI).
- **Timer durations and gear bonuses** come from tTimers by Thorny (MIT licence).
- **Hiding the native party and target frames** uses the method from atom0s's official Ashita addon `hideparty`.
- **Hiding the native chat log** uses the method from FancyChat by ariel-logos (GPL-3).
- **GearSwap** is the Windower GearSwap addon and its libraries, hosted inside the plugin.
- **XIPivot** is by Renee Koecher (HealsCodes).
- **Fishing sound cues** (the "fish on" and "release it" clips) are from the PhoenixTracker addon by Skold, Grimwald and Slowed; the credit is also in `resources\farplaneui\sounds\fishing\`.
- **Ember Glow** outlines are inspired by the HeadsUp plugin by Subligar (no code used).
- **Ready Check thumbs** are from Phosphor Icons (phosphoricons.com, © 2023 Phosphor Icons), MIT licence; the licence text is in `resources\farplaneui\ember_dock\textures\readycheck\`.
- **Fonts:** Cinzel, Inter and Oxanium, all under the SIL Open Font License; the licence texts are in `resources\farplaneui\fonts\`.

Final Fantasy XI is a registered trademark of Square Enix Co., Ltd. FarplaneUI is a fan-made project and is not affiliated with Square Enix.
