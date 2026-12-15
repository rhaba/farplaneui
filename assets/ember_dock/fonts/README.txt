FarplaneUI fonts (CFG1 + unified style)

Inter (Regular / Medium / SemiBold) — https://github.com/rsms/inter
  Licence: SIL Open Font License 1.1 (see OFL-Inter.txt)
  These are static instances (opsz=16, wght=400/500/600) subset to Latin.
  Use: body text, labels, chat, nav. Inter-Medium = body, Inter-SemiBold = bodyB / emphasis.

Cinzel (Regular / SemiBold) — https://github.com/ndiscover/Cinzel
  Licence: SIL Open Font License 1.1 (see OFL-Cinzel.txt)
  Static instances (wght=400/600) subset to Latin.
  Use: headers only, already-uppercased (FARPLANE UI, DPS, card titles). +8% tracking.
  Cinzel-SemiBold = display / title; Cinzel-Regular = section / group labels.

Oxanium (Medium / SemiBold / Bold) — https://github.com/sevmeyer/oxanium
  Licence: SIL Open Font License 1.1 (see OFL-Oxanium.txt)
  Static instances of the variable font, cut with fontTools instancer.
  Figures are tabular by default (ImGui ignores OpenType `tnum`, so this matters).
  Use: ALL numbers — HP, MP, TP, timers, gil, recasts, DPS, inventory counts, XP.
  Oxanium-SemiBold = num (default); Oxanium-Bold = numB (hero numbers, TP >= 1000, MP < 25%).
  Oxanium-Medium is shipped as a lighter option for dense HUD figures.

Bundle this folder as <addon>/fonts/.

Deploy path (VERIFY against the existing Art() / resourceDir convention in the VS tree):
  resourceDir is <Ashita>\resources\farplaneui\  (trailing backslash).
  CFG1 suggested  resourceDir / "fonts" / file
      = <Ashita>\resources\farplaneui\fonts\
  Other ember_dock textures live under resourceDir / "ember_dock" / ...
      so the matching path is <Ashita>\resources\farplaneui\ember_dock\fonts\

  ember_fonts.cpp::LoadFonts() resolves each face in: ember_dock\fonts\, fonts\ (under resourceDir), then the same two under <Ashita install>\resources\farplaneui\.
  Name tables were made unique (family "Inter Medium", "Oxanium SemiBold", ...) so GDI/Windows installs can tell the weights apart; outlines are unchanged.
  See ../FONT_FIX.md.
  Put this folder in one of those two places (or both). Do not rename the
  Reserved Font Names in derivative files. OFL allows bundling with the plugin.
