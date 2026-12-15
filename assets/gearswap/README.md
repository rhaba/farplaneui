# GearSwap files (third party, unmodified)

FarplaneUI runs these with its own Lua host (`src/gearswap`). Copy this folder to
`<Ashita>\resources\farplaneui\gearswap\` with the rest of `assets\`.

| Folder | Source | Licence |
|---|---|---|
| `addons/GearSwap/` | [Windower/Lua](https://github.com/Windower/Lua) `addons/GearSwap`, commit in `.lua_sha` | BSD 3-clause, Byrthnoth (notice in each file) |
| `addons/libs/` | Windower/Lua `addons/libs` (only what GearSwap needs), same commit | BSD 3-clause, Windower (notice at the end of each file) |
| `res/` | [Windower/Resources](https://github.com/Windower/Resources) `resources_data`, commit in `.res_sha`; `item_descriptions` and `items_grammar` left out (6 MB, unused) | BSD 3-clause, Windower (notice in each file) |

Not included: Mote's libraries (`Mote-Include.lua` and friends). They carry no licence notice, so
FarplaneUI doesn't redistribute them; players copy them from their own Windower install into
`<Ashita>\config\farplaneui\gearswap\libs\`.

Do not edit these files. Differences from Windower are handled in the host instead (see
`docs/plan-gearswap.md`); updating means re-downloading at a newer commit and re-running
`tools/test_gearswap.cpp`.
