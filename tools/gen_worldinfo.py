#!/usr/bin/env python3
"""Regenerate src/data/worldinfo_data.cpp from a Phoenix checkout (phoenixffxi/Phoenix).

Usage: gen_worldinfo.py PHOENIX_DIR [OUT_FILE]

Reads game facts only:
  sql/zone_weather.sql             each zone's 2160-day weather calendar (uint16 per day: normal << 10 | common << 5 | rare)
  sql/zone_settings.sql            zone ids by script folder name
  scripts/data/guild_shops.lua     guild merchants' hours and holidays (aliases take their stock owner's)
  scripts/zones/*/npcs/<npc>.lua   which zone each merchant stands in, and its guild (from the script's header)
  data/zones/*/zone.yaml           ship timetables: runs with a door, their cycle, offset and phases
Needs PyYAML. Commit: the one in the generated file's header comment.
"""
import json, pathlib, re, sys

import yaml

DAYS = ['FIRESDAY', 'EARTHSDAY', 'WATERSDAY', 'WINDSDAY', 'ICEDAY', 'LIGHTNINGDAY', 'LIGHTSDAY', 'DARKSDAY']
# Merchants whose script header names no craft guild.
GUILD = {'Achika': 'Tenshodo', 'Chiyo': 'Tenshodo', 'Jirokichi': 'Tenshodo', 'Vuliaie': 'Tenshodo', 'Jabbar': 'Tenshodo',
         'Silver_Owl': 'Tenshodo', 'Tsutsuroon': 'Tenshodo', 'Blabbivix': 'Chips', 'Gaudylox': 'Chips', 'Scavnix': 'Chips',
         'Ilita': 'Linkshell', 'Khel_Pahlhama': 'Linkshell', 'Paunelie': 'Linkshell'}
GUILD_WORDS = [('Fishing', 'Fishing'), ('Woodwork', 'Woodworking'), ('Blacksmith', 'Smithing'), ('Smithing', 'Smithing'),
               ('Goldsmith', 'Goldsmithing'), ('Cloth', 'Clothcraft'), ('Leather', 'Leathercraft'), ('Bone', 'Bonecraft'),
               ('Alchem', 'Alchemy'), ('Cooking', 'Cooking')]
# Passenger runs (a door) by key: group and display name.
ROUTES = {
    'bastok_jeuno_airship': ('Airships', 'Bastok to Jeuno'), 'jeuno_bastok_airship': ('Airships', 'Jeuno to Bastok'),
    'jeuno_kazham_airship': ('Airships', 'Jeuno to Kazham'), 'jeuno_sandoria_airship': ('Airships', "Jeuno to San d'Oria"),
    'jeuno_windurst_airship': ('Airships', 'Jeuno to Windurst'), 'kazham_jeuno_airship': ('Airships', 'Kazham to Jeuno'),
    'sandoria_jeuno_airship': ('Airships', "San d'Oria to Jeuno"), 'windurst_jeuno_airship': ('Airships', 'Windurst to Jeuno'),
    'mhaura_selbina_boat': ('Boats', 'Mhaura to Selbina'), 'mhaura_whitegate_boat': ('Boats', 'Mhaura to Whitegate'),
    'nashmau_whitegate_boat': ('Boats', 'Nashmau to Whitegate'), 'selbina_mhaura_boat': ('Boats', 'Selbina to Mhaura'),
    'whitegate_mhaura_boat': ('Boats', 'Whitegate to Mhaura'), 'whitegate_nashmau_boat': ('Boats', 'Whitegate to Nashmau'),
    'manaclip_bibiki_purgonorgo': ('Manaclipper', 'Bibiki Bay to Purgonorgo Isle'), 'manaclip_bibiki_tours': ('Manaclipper', 'Bibiki Bay tour'),
    'manaclip_purgonorgo_bibiki': ('Manaclipper', 'Purgonorgo Isle to Bibiki Bay'),
    'barge_central_south_day': ('Barge', 'Central Landing to South Landing (day)'),
    'barge_central_south_night': ('Barge', 'Central Landing to South Landing (night)'),
    'barge_north_central': ('Barge', 'North Landing to Central Landing'), 'barge_south_central': ('Barge', 'South Landing to Central Landing'),
    'barge_south_north': ('Barge', 'South Landing to North Landing'),
}
GROUP_ORDER = {'Airships': 0, 'Boats': 1, 'Manaclipper': 2, 'Barge': 3}


def weather(root):
    text = (root / 'sql/zone_weather.sql').read_text(encoding='utf-8')
    calendars, zones = {}, {}
    for zone, blob in re.findall(r'\((\d+),0x([0-9a-fA-F]+)\)', text):
        b = bytes.fromhex(blob)
        assert len(b) == 4320, (zone, len(b))
        days = tuple((i, b[2 * i] | (b[2 * i + 1] << 8)) for i in range(2160) if b[2 * i] | b[2 * i + 1])
        if days:
            zones[int(zone)] = calendars.setdefault(days, len(calendars))
    return sorted(zones.items()), [list(k) for k, _ in sorted(calendars.items(), key=lambda kv: kv[1])]


def guild_shops(root):
    zone_ids = {m.group(2).lower(): int(m.group(1)) for m in
                re.finditer(r"INSERT INTO `zone_settings` VALUES \((\d+),'[^']*',\d+,'([^']+)'\)", (root / 'sql/zone_settings.sql').read_text(encoding='utf-8'))}
    body = (root / 'scripts/data/guild_shops.lua').read_text(encoding='utf-8')
    body = body[body.index('xi.data.guildShops ='):]
    entries, pos = {}, 0
    pat = re.compile(r"\['([^']+)'\]\s*=\s*\{")
    while (m := pat.search(body, pos)):
        j, depth = m.end(), 1
        while depth:
            depth += {'{': 1, '}': -1}.get(body[j], 0)
            j += 1
        entries[m.group(1)], pos = body[m.end():j - 1], j
    shops = {}
    for npc, b in entries.items():
        s = re.search(r"sharedStock\s*=\s*'([^']+)'", b)
        h = re.search(r'hours\s*=\s*\{\s*(\d+),\s*(\d+)', b)
        d = re.search(r'holiday\s*=\s*xi\.day\.(\w+)', b)
        shops[npc] = {'shared': s and s.group(1), 'hours': h and (int(h.group(1)), int(h.group(2))), 'holiday': d and DAYS.index(d.group(1))}
    for v in shops.values():
        if v['shared']:
            v['hours'], v['holiday'] = shops[v['shared']]['hours'], shops[v['shared']]['holiday']
    scripts = sorted((root / 'scripts/zones').glob('*/npcs/*.lua'))
    rows = []
    for npc, v in sorted(shops.items()):
        found = [p for p in scripts if p.stem == npc and 'Pirates' not in p.parent.parent.name]
        assert found, f'{npc} has no script'
        path = found[0]
        guild = GUILD.get(npc)
        if guild is None:
            head = path.read_text(encoding='utf-8')[:400]
            guild = next(name for word, name in GUILD_WORDS if word in head)
        rows.append((guild, npc.replace('_', ' '), zone_ids[path.parent.parent.name.lower()], v['hours'][0], v['hours'][1], v['holiday']))
    return rows


def routes(root):
    out = []
    for path in sorted((root / 'data/zones').glob('*/zone.yaml')):
        y = yaml.safe_load(path.read_text(encoding='utf-8')) or {}
        for key, run in ((y.get('transport') or {}).get('runs') or {}).items():
            if not run.get('door'):
                continue
            group, name = ROUTES[key]
            start, at = 0, {}
            for phase in run['phases']:
                at[phase['state']] = start
                start += phase.get('seconds') or 0
            out.append((group, name, run['every'], run['offset'], at['docked'], at['departing']))
    return sorted(out, key=lambda r: (GROUP_ORDER[r[0]], r[1]))


def c_str(s):
    return '"' + s.replace('\\', '\\\\').replace('"', '\\"') + '"'


def main(argv):
    root = pathlib.Path(argv[1])
    out = pathlib.Path(argv[2] if len(argv) > 2 else pathlib.Path(__file__).resolve().parent.parent / 'src/data/worldinfo_data.cpp')
    zones, calendars = weather(root)
    starts, flat = [], []
    for c in calendars:
        starts.append(len(flat))
        flat += [(day << 16) | v for day, v in c]
    starts.append(len(flat))
    shops, runs = guild_shops(root), routes(root)
    lines = ['// Generated by tools/gen_worldinfo.py from Phoenix (phoenixffxi/Phoenix, GPL-3.0) at commit',
             '// 978502097031e587dbc618392cc8b868e3cbe3ab: sql/zone_weather.sql (weather calendars), scripts/data/guild_shops.lua and the',
             "// guild merchants' scripts (shop hours), data/zones/*/zone.yaml (ship timetables). Game facts only; do not edit by hand.",
             '#include "../worldinfo.hpp"', '', 'namespace farplaneui::worldinfo::data', '{',
             '    // Zone id -> calendar index.', '    const ZoneCalendar kZoneCalendars[] = {']
    lines += ['        {%d, %d},' % z for z in zones]
    lines += ['    };', '    const size_t kZoneCalendarCount = sizeof(kZoneCalendars) / sizeof(kZoneCalendars[0]);',
              '    // Calendar c is kCalendarEntries[kCalendarStart[c] .. kCalendarStart[c + 1]): (first day << 16) | (normal << 10 | common << 5 | rare).',
              '    const uint32_t kCalendarStart[] = {' + ','.join(map(str, starts)) + '};',
              '    const size_t kCalendarCount = %d;' % len(calendars), '    const uint32_t kCalendarEntries[] = {']
    lines += ['        ' + ','.join(map(str, flat[i:i + 24])) + ',' for i in range(0, len(flat), 24)]
    lines += ['    };', '    const GuildShop kGuildShops[] = {']
    lines += ['        {%s, %s, %d, %d, %d, %d},' % (c_str(g), c_str(n), z, o, c, h) for g, n, z, o, c, h in shops]
    lines += ['    };', '    const size_t kGuildShopCount = sizeof(kGuildShops) / sizeof(kGuildShops[0]);', '    const Route kRoutes[] = {']
    lines += ['        {%s, %s, %d, %d, %d, %d},' % (c_str(g), c_str(n), e, o, b, l) for g, n, e, o, b, l in runs]
    lines += ['    };', '    const size_t kRouteCount = sizeof(kRoutes) / sizeof(kRoutes[0]);', '} // namespace farplaneui::worldinfo::data', '']
    out.write_text('\n'.join(lines), encoding='utf-8')
    print(f'{out}: {len(zones)} zones, {len(calendars)} calendars, {len(shops)} shops, {len(runs)} routes')


if __name__ == '__main__':
    main(sys.argv)
