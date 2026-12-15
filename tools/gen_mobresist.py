#!/usr/bin/env python3
"""Regenerate assets/mobdb/resist/ (magic resistance ranks per mob) from a Phoenix checkout (phoenixffxi/Phoenix).

Usage: gen_mobresist.py PHOENIX_DIR [OUT_DIR]      (OUT_DIR defaults to assets/mobdb/resist next to this script)

Reads game facts only, the way the map server merges them (src/map/utils/zoneutils.cpp, LoadMOBList):
  data/ecosystems.yaml           ecosystem -> family -> species attributes: resists.rank_element, mods.<element>_meva
  data/zones/*/mobs.yaml         templates (species + overrides) and spawns (server id, level, overrides), with
                                 each module data folder's zones/<zone>/mobs.yaml overlay applied (phoenix_yaml.py:
                                 Phoenix's era layouts, e.g. King Ranperre's Tomb's Tomb Worms over the Locus spawns)
  data/enums/zone.yaml           zone ids by data/zones folder name
  data/skills.yaml               skill caps; a mob's natural magic evasion is the rank C cap at its level
                                 (mobutils::GetMagicEvasion)
  scripts/data/level_correction.lua   zones where a higher-level mob gets the -4% per level (default settings)
Resist ranks merge element by element (ecosystem, family, species, template, spawn; the last one set wins).
Elemental magic evasion comes from the species chain only (mobutils::AddSqlModifiers).
Not covered: ranks a mob's Lua script sets at spawn (setMod ..._RES_RANK), and instance zones (SQL mob_resistances).

Writes (tab separated, one record per line, the target bar reads them through src/mobresist.cpp):
  meva.dat      C  cap(level 0) .. cap(level 99)
  <zone>.dat    L  levelCorrected(0|1)
                P  profile  fire ice wind earth thunder water light dark  (ranks)  fire..dark  (elemental magic evasion)
                E  targetIndex  name  minLevel  maxLevel  profile
Needs PyYAML. Commit: the one in each generated file's header comment.
"""
import pathlib, re, sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import phoenix_yaml  # noqa: E402  (zone mob data with the module overlays applied)
from phoenix_yaml import commit_of, load  # noqa: E402

ELEMENTS = ['fire', 'ice', 'wind', 'earth', 'thunder', 'water', 'light', 'dark']


def overlay(ranks, meva, attributes, with_mods):
    """Applies one layer's resists (and, on the species chain, elemental magic evasion) on top of the last."""
    attributes = attributes or {}
    element = ((attributes.get('resists') or {}).get('rank_element')) or {}
    unknown = set(element) - set(ELEMENTS)
    if unknown:
        raise SystemExit(f'unknown rank_element keys {sorted(unknown)}')
    ranks = dict(ranks, **{k: int(v) for k, v in element.items()})
    if with_mods:
        mods = attributes.get('mods') or {}
        meva = dict(meva, **{k[:-5]: int(v) for k, v in mods.items() if k.endswith('_meva') and k[:-5] in ELEMENTS})
    return ranks, meva


def species_table(root):
    """Species name -> (ranks, elemental meva), merged ecosystem -> family -> species (mobutils::LoadSpeciesData)."""
    table = {}
    for eco in (load(root / 'data/ecosystems.yaml').get('ecosystems') or {}).values():
        er, em = overlay({}, {}, eco.get('attributes'), True)
        for family in (eco.get('families') or {}).values():
            fr, fm = overlay(er, em, family.get('attributes'), True)
            for name, species in (family.get('species') or {}).items():
                if name in table:
                    raise SystemExit(f'data/ecosystems.yaml: species {name} twice')
                table[name] = overlay(fr, fm, species.get('attributes'), True)
    return table


def meva_caps(root):
    caps = (load(root / 'data/skills.yaml').get('skills') or {}).get('caps') or {}
    if sorted(caps) != list(range(1, 100)):
        raise SystemExit('data/skills.yaml: caps should cover levels 1 to 99')
    return [0] + [int(caps[lv]['c']) for lv in range(1, 100)]  # level 0: the server's empty row


def corrected_zones(root, zone_ids):
    text = (root / 'scripts/data/level_correction.lua').read_text(encoding='utf-8')
    body = text[text.index('local levelCorrectionZoneList'):]
    body = body[:body.index('\n}')]
    out = set()
    for name in re.findall(r'xi\.zone\.([A-Z0-9_]+)', body):
        if name.lower() not in zone_ids:
            raise SystemExit(f'level_correction.lua: xi.zone.{name} is not in data/enums/zone.yaml')
        out.add(zone_ids[name.lower()])
    return out


def zone_records(path, zone, species, doc):
    templates = doc.get('templates') or {}
    profiles, rows, missing = {}, [], 0
    for sid, spawn in sorted((doc.get('spawns') or {}).items()):
        spawn = spawn or {}
        tname = spawn.get('template')
        placed = any(k in spawn for k in ('at', 'region', 'path', 'circuit'))
        if not tname or not placed:
            continue  # only reserves a target index for scripts (zoneutils: no template or no position)
        if (sid >> 12) & 0xFFF != zone:
            raise SystemExit(f'{path}: spawn {sid} belongs to zone {(sid >> 12) & 0xFFF}')
        t = templates[tname]
        base = species.get(t.get('species'))
        if base is None:
            missing += 1
            base = ({}, {})
        ranks, meva = overlay(base[0], base[1], t.get('attributes'), False)
        ranks, meva = overlay(ranks, meva, spawn.get('attributes'), False)
        key = tuple(ranks.get(e, 0) for e in ELEMENTS) + tuple(meva.get(e, 0) for e in ELEMENTS)
        pid = profiles.setdefault(key, len(profiles))
        level = spawn.get('level') or [0, 0]
        # The server's own name for the mob (zoneutils: the spawn's script name, else the template's). The client shows
        # its DAT name for the entity, which this matches far more often than the template's display_name.
        name = str(spawn.get('script') or tname).replace('_', ' ').replace('\t', ' ')
        rows.append((sid & 0xFFF, name, int(level[0]), int(level[1]), pid))
    return profiles, rows, missing


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 1
    root = pathlib.Path(argv[1])
    out = pathlib.Path(argv[2]) if len(argv) > 2 else pathlib.Path(__file__).resolve().parent.parent / 'assets/mobdb/resist'
    zone_ids = phoenix_yaml.zone_ids(root)
    species = species_table(root)
    corrected = corrected_zones(root, zone_ids)
    commit = commit_of(root)
    header = f'# FarplaneUI magic resistance data. Generated by tools/gen_mobresist.py from Phoenix (GPL-3.0) commit {commit}. Do not edit.\n'
    out.mkdir(parents=True, exist_ok=True)
    for old in out.glob('*.dat'):
        with open(old, encoding='utf-8', errors='replace') as f:
            ours = f.readline().startswith('# FarplaneUI magic resistance data.')
        if ours:
            old.unlink()  # a zone that lost its mobs must not keep a stale file; files we did not write stay
    with open(out / 'meva.dat', 'w', encoding='utf-8', newline='\n') as f:
        f.write(header)
        f.write('C\t' + '\t'.join(str(c) for c in meva_caps(root)) + '\n')
    zones = spawns = missing = 0
    distinct = set()
    for zone, folder, doc in phoenix_yaml.zones(root):
        path = root / 'data/zones' / folder / 'mobs.yaml'
        profiles, rows, miss = zone_records(path, zone, species, doc)
        missing += miss
        if not rows:
            continue
        with open(out / f'{zone}.dat', 'w', encoding='utf-8', newline='\n') as f:
            f.write(header)
            f.write(f'L\t{1 if zone in corrected else 0}\n')
            for key, pid in sorted(profiles.items(), key=lambda kv: kv[1]):
                f.write('P\t' + str(pid) + '\t' + '\t'.join(str(v) for v in key) + '\n')
            for row in rows:
                f.write('E\t%d\t%s\t%d\t%d\t%d\n' % row)
        zones += 1
        spawns += len(rows)
        distinct.update(profiles)
    print(f'{out}: {zones} zones, {spawns} spawns, {len(distinct)} distinct resistance profiles, '
          f'{len(corrected)} level-corrected zones, {missing} spawns whose species has no ecosystem entry')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
