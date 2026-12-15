# FarplaneUI

FarplaneUI is the ornate HUD for Final Fantasy XI on Ashita. Gear files are a feature of that HUD, not a second product.

## Language

**HUD**:
The ornate interface this plugin draws for the player.
_Avoid_: UI replacement, overlay, addon

**GearSwap**:
The HUD feature that equips gear from the player's existing Windower gear files.
_Avoid_: gear addon, swapper

**Dock theme**:
The look of the HUD's dock and its panels: Ember (warm glass, brass, ember orange) or Modern (deep blue glass, pale brass, crystal blue). Layout and features are the same in both.
_Avoid_: skin, style, palette (the mask's palettes are a different setting)

**Minimap dot**:
A round marker on the minimap for a party member, an alliance member, an NPC, or an enemy. Color is the role: blue, yellow, green, or red. The enemy you have targeted is gold. Every dot is the same size.
_Avoid_: square, blip

**Player arrow**:
The marker for you on the minimap. It shows the direction you face.
_Avoid_: player dot

## Chat

**Chat window**:
FarplaneUI's chat panel, with its tabs, its lines and the input line, docked or not.
_Avoid_: docked window, chat box, chat panel

**Expanded log**:
The chat window's full-height reading view. It also takes the game log's place when the game opens its own log.
_Avoid_: full log, fulllog, wide log

**Game log**:
The game's own chat log.
_Avoid_: native log, fulllog, full log

**Input line**:
FarplaneUI's typing field at the bottom of the chat window, and the only place chat is typed while it's on.
_Avoid_: chat box, our line, FarplaneUI line

**Game input bar**:
The game's own typing field.
_Avoid_: native bar, game chat input

**Redirect**:
Text the game puts in the game input bar, moved into the input line instead.
_Avoid_: hand-off, intercept, capture

**Status icons**:
The game's row of icons for the effects on you. Its cursor can select one, and Enter cancels that effect. With no effects up, there is nothing to select.
_Avoid_: buff menu, status-icon cursor

**Log key**:
F or numpad +. The game's two keys for its game log and its status icons; each does what the other does.
_Avoid_: F key, when either key is meant

**Log key window**:
The moment after a log key press: Enter then opens the expanded log, and a second log key moves the cursor to the status icons.
_Avoid_: armed, F-then-Enter window

## Targets and monsters

**Monster**:
A hostile creature you can fight. The word for player-facing text: the HUD, its settings, the README and the changelog.
_Avoid_: mob (outside code names)

**Target ring**:
The ring and facing arrow on the ground under your target.
_Avoid_: target circle

**Target bar**:
The panel for your target: its name, HP, level, resistances and land chance.
_Avoid_: target frame, target panel

**Game target bar**:
The game's own bar for your target.
_Avoid_: native target bar, target frame

**Aggro colour**:
The colour of a monster's nameplate, and of its target ring before anyone claims it, that says what it will do about you: attack on sight, link, or leave you alone. It is not the game's /check rating.
_Avoid_: aggression colour, con colour, threat colour
