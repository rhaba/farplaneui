Ember Glass DAT overlay - FarplaneUI
FarplaneUI / Farplane linkshell, PhoenixXI

What it changes
  ROM/0/14.DAT - ROM/0/21.DAT  The game's 8 window frame styles: brass frame, dark navy glass.
  ROM/119/50.DAT               Title screen: the Farplane art in place of the FINAL FANTASY XI logo.
                               The copyright text in that file is unchanged.
  ROM/0/2.DAT                  The small lobby logo: the same art, sized for its slot.
  Only the image data inside each file is replaced; sizes and layouts match the game's own.
  The artwork is original.

Needs XIPivot (ships with PhoenixXI; config\boot\phoenix-launch.ini: pivot = 1 under [ashita.polplugins]).
The FarplaneUI installer puts this folder in <PhoenixXI>\polplugins\DATs\EmberGlass and adds
EmberGlass to <PhoenixXI>\config\pivot\pivot.ini under [overlays]. Restart the game after changes.
Full guide: docs\FarplaneUI\README.md

Uninstalling FarplaneUI (Windows Settings > Apps) removes this folder and its pivot.ini line.
