FarplaneUI - Ninjutsu shadows orbit (kanji style)
=================================================
Brush-ink kanji orbit the character, one per Utsusemi / Copy Image shadow.
A hit shatters the front glyph into ink smoke; at 0 the orbit fades; a recast inks them in.

Variants: ember (default, charcoal ink + ember edge), native (pale grey-blue, like the
client's cast kanji), indigo (violet ink + violet glow).
Default glyph set "shinobi": 影 忍 蝉 空 身 (slot 1 = 影 breaks last).
Other sets: kage (影 x5), count (壱 弐 参 四 伍), bunshin (影 分 身 空 蝉).

glyphs/<variant>/<name>.png (64) + @2x (128)       idle sprite
inkin/<variant>/<name>_inkin.png (+@2x)             8-frame strip, ink-in
dissolve/<variant>/<name>_dissolve.png (+@2x)       8-frame strip, shatter
mote/<variant>/mote.png (+@2x)                      4 smoke mote shapes, 32 (64)
sigil/<variant>/sigil.png (+@2x)                    optional faint ground ring 256 (512)
kanji.json                                          names, meanings, sets, defaults
mockups/                                            stills on the cast screenshot + GIFs
All PNGs are straight (non-premultiplied) alpha.

Regenerate: python3 gen_shadow_kanji.py && python3 mock_shadow_orbit.py [--scene]
Needs Pillow + numpy. Glyph outlines from Yuji Syuku (SIL OFL 1.1, _font/OFL.txt).
Wiring: WIRING.md -> "# Ninjutsu shadows orbit (kanji style)".
