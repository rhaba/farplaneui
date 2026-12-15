Sculpted Gold Quest Icons (v3), FarplaneUI
==========================================

Original procedural markers for the FarplaneUI quest tracker. The stems,
sizes and atlas layout match the Kxteel/ffxi-journal world-arrow set
(available, progress, completed, locked, repeatable, mission_*, fame).
The style is FF14-inspired polished metal. Nothing is traced or sampled
from the reference.

v3 rims are real height fields: a rolled tube (half-circle profile) with
outer and inner lips and a groove, Sobel normals, a top-left key light,
Blinn-Phong spec, a chrome-horizon env ramp, cavity AO, an inner well
shadow and a warm bottom-right rim light. Glyphs, mission flame plumes,
the fame cloth, rod and star are all beveled and lit the same way.
16 / 24 px use a simplified lighting pass.

  quests     = sculpted gold (steel when locked) pin marker
  missions   = cast-metal flame-burst seal around a recessed well
  fame       = crimson cloth banner, gold rod, faceted gold star

Regenerate with:

  python3 gen_quest_icons.py          # needs Pillow and numpy

Outputs for each stem: 128 (native) and 256 (@2x), plus 16 / 32 and
24 / 48. Also svg/*.svg, quests_atlas.png, quests_atlas@2x.png,
quests_atlas.json, quests_preview.png (4-way rows at 128 / 24 / 16 on
dark and light), quests_compare_v1_v2.png (4-way at 128) and
quests_zoom_available.png (4x rim zoom: reference vs v2 vs v3).

See WIRING.md, section "Quest icons".

Archives and reference (all excluded from ember_dock_wiring.zip):
  _reference/        local study copy of the Journal arrows (do not ship)
  _ember_glass_v1/   v1 navy glass set
  _glossy_gold_v2/   v2 glossy gold set
