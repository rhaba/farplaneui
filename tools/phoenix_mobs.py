"""
Corrects FarplaneUI's monster data (assets/mobdb/<zone>.dat, from tools/gen_mobdb.cpp) with PhoenixXI's own mob
tables, for monsters Phoenix renamed or re-levelled.

The mobdb addon's monster list is retail / upstream LandSandBoat. Phoenix lays its era zones out in
modules/<entry>/zones/<zone>/mobs.yaml overlays (entries from modules/init.txt; see phoenix_yaml.py), and the client
shows Phoenix's era DAT names. Example: King Ranperre's Tomb's Tomb Worms (60-62) and Dire Bats (62-64) reuse the
retail Locus spawns (131-135), so the addon has no entry under either name and the level it does have is wrong.

Keyed by spawn, like gen_mobresist.py: a mob's target index is its server id's low 12 bits, and MobDb::Find tries
"i<index>" entries before names. For every placed spawn on the server this compares what Find would return today
with the server's name (the spawn's script, else its template) and level range, and:
  - fixes the levels of an existing "i" entry that disagrees;
  - otherwise, when no entry under that name has a level range covering the spawn's, adds an "i" entry for the spawn: the server's
    levels, aggro / link / job / respawn from the template, and damage modifiers, detection and immunities from the
    addon's entry for the same monster (its name, then its template's display_name), else from the addon's most
    common entry for that species;
  - renames a T (server template) line that carries the template's display_name, so its drops match the name the
    client shows;
  - puts a second header comment in every .dat it checks, naming this tool and the Phoenix commit.

    python tools/phoenix_mobs.py <Phoenix checkout> [assets/mobdb] [--dry-run]

Run it after gen_mobdb.exe (which rewrites the .dat files). Needs PyYAML.
"""
import argparse
import os
import pathlib
import sys
from collections import Counter, defaultdict

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import phoenix_yaml  # noqa: E402

JOBS = ['war', 'mnk', 'whm', 'blm', 'rdm', 'thf', 'pld', 'drk', 'bst', 'brd', 'rng', 'sam', 'nin', 'drg', 'smn', 'blu',
        'cor', 'pup', 'dnc', 'sch', 'geo', 'run']
F_NM, F_AGGRO, F_LINK = 1, 2, 4
SERVER_ID_BASE = 0x1000000
MARK = '# Checked against PhoenixXI\'s mob tables by tools/phoenix_mobs.py (Phoenix, GPL-3.0, commit {}).'


def spoken(key):
    return str(key).replace('_', ' ').replace('\t', ' ').strip()


def name_key(s):
    """MobDb::NameKey: letters and digits only, lower case."""
    return ''.join(c.lower() for c in s if c.isalnum())


class DatFile:
    """One <zone>.dat, line order kept."""

    def __init__(self, path):
        self.path = path
        raw = open(path, 'rb').read().decode('utf-8')
        self.crlf = '\r\n' in raw
        self.lines = raw.replace('\r\n', '\n').split('\n')
        self.trailing = bool(self.lines) and self.lines[-1] == ''
        if self.trailing:
            self.lines.pop()

    def rows(self, kind):
        return [(i, l.split('\t')) for i, l in enumerate(self.lines) if l.startswith(kind + '\t')]

    def mark(self, line):
        """Puts line just after the header comment (gen_mobdb's), replacing an earlier mark. Returns whether it changed."""
        prefix = MARK.split('{}')[0]
        for i, l in enumerate(self.lines):
            if l.startswith(prefix):
                if l == line:
                    return False
                self.lines[i] = line
                return True
        at = 1 if self.lines and self.lines[0].startswith('#') else 0
        self.lines.insert(at, line)
        return True

    def save(self):
        text = '\n'.join(self.lines) + ('\n' if self.trailing else '')
        if self.crlf:
            text = text.replace('\n', '\r\n')
        with open(self.path, 'wb') as f:
            f.write(text.encode('utf-8'))


def placed_spawns(doc):
    """(server id, spawn, template key, template) for spawns the server places (zoneutils: template and a position)."""
    templates = doc.get('templates') or {}
    for sid, spawn in sorted((doc.get('spawns') or {}).items()):
        spawn = spawn or {}
        key = spawn.get('template')
        if key and any(k in spawn for k in ('at', 'region', 'path', 'circuit')) and key in templates:
            yield int(sid), spawn, key, templates[key] or {}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('server')
    ap.add_argument('mobdb', nargs='?', default=str(pathlib.Path(__file__).resolve().parent.parent / 'assets' / 'mobdb'))
    ap.add_argument('--dry-run', action='store_true')
    a = ap.parse_args()
    root = pathlib.Path(a.server)

    mark = MARK.format(phoenix_yaml.commit_of(root))
    docs = {}
    for zone, folder, doc in phoenix_yaml.zones(root):
        docs[zone] = (folder, doc)
    dats = {z: DatFile(os.path.join(a.mobdb, f'{z}.dat')) for z in docs if os.path.exists(os.path.join(a.mobdb, f'{z}.dat'))}

    # Species -> the addon's most common (detection flags, immunities, modifiers), from monsters it has by name.
    by_species = defaultdict(Counter)
    for zone, (_, doc) in docs.items():
        d = dats.get(zone)
        if d is None:
            continue
        names = {f[2]: f for _, f in d.rows('M') if f[1].startswith('n')}
        for _, spawn, key, t in placed_spawns(doc):
            f = names.get(spoken(spawn.get('script') or key))
            if f is not None and t.get('species'):
                by_species[t['species']][(int(f[3]) & ~(F_NM | F_AGGRO | F_LINK), f[7], tuple(f[9:21]))] += 1

    added = fixed = renamed = marked = 0
    for zone in sorted(docs):
        folder, doc = docs[zone]
        d = dats.get(zone)
        if d is None:
            continue
        m_rows = d.rows('M')
        by_index = {int(f[1][1:]): (i, f) for i, f in m_rows if f[1].startswith('i')}
        by_name = {f[2]: f for _, f in m_rows if f[1].startswith('n')}
        by_key = {name_key(f[2]): f for _, f in m_rows if f[1].startswith('n')}
        changes, new_lines = [], []
        for sid, spawn, key, t in placed_spawns(doc):
            index = sid & 0xFFF
            lv = spawn.get('level') or t.get('level')
            if isinstance(lv, int):
                lv = [lv, lv]
            if not (isinstance(lv, list) and len(lv) == 2 and lv[0]):
                continue
            lo, hi = int(lv[0]), int(lv[1])
            name = spoken(spawn.get('script') or key)
            if index in by_index:
                i, f = by_index[index]
                if (int(f[5]), int(f[6])) != (lo, hi):
                    changes.append(f'i{index} {f[2]}: levels {f[5]}-{f[6]} -> {lo}-{hi}')
                    f[5], f[6] = str(lo), str(hi)
                    d.lines[i] = '\t'.join(f)
                    fixed += 1
                continue
            same = by_name.get(name) or by_key.get(name_key(name))
            if same is not None and int(same[5]) <= lo and hi <= int(same[6]):
                continue  # Find's name lookup already answers this spawn (a name's range spans all its spawns)
            attrs = t.get('attributes') or {}
            beh = attrs.get('behaviors') or {}
            flags = (F_AGGRO if beh.get('aggressive') else 0) | (F_LINK if beh.get('links') else 0)
            jobs = attrs.get('jobs') or []
            job = JOBS.index(jobs[0]) + 1 if jobs and jobs[0] in JOBS else 0
            respawn = int(((attrs.get('spawn') or {}).get('respawn')) or 0)
            dn = spoken(t.get('display_name') or '')
            donor = same if same is not None else (by_name.get(dn) if dn else None)
            if donor is not None:
                flags |= int(donor[3]) & ~(F_AGGRO | F_LINK)
                immun, mods, source = donor[7], donor[9:21], donor[2]
                drops = donor[21] if len(donor) > 21 else ''
            elif t.get('species') in by_species:
                (detect, immun, m), _ = by_species[t['species']].most_common(1)[0]
                flags |= detect
                mods, source, drops = list(m), 'species ' + t['species'], ''
            else:
                immun, mods, source, drops = '0', ['1'] * 12, 'none', ''
            new_lines.append('\t'.join(['M', f'i{index}', name, str(flags), str(job), str(lo), str(hi), immun, str(respawn)]
                                       + list(mods) + [drops]))
            changes.append(f'i{index} {name} {lo}-{hi} added (modifiers: {source})')
            added += 1
        if new_lines:
            m_at = [i for i, l in enumerate(d.lines) if l.startswith('M\t')]
            at = m_at[-1] + 1 if m_at else len(d.lines)  # after the last M line, else at the end
            d.lines[at:at] = new_lines
        # T lines carrying a display_name: the client's name instead, so MobDb::Server matches it.
        t_rows = {f[1]: (i, f) for i, f in d.rows('T')}
        spawn_names = defaultdict(set)
        display_names = defaultdict(set)
        placed = {sid: (spawn, key, t) for sid, spawn, key, t in placed_spawns(doc)}
        for _, f in d.rows('S'):
            got = placed.get(SERVER_ID_BASE | (zone << 12) | int(f[1]))
            if got is not None:
                spawn, key, t = got
                spawn_names[f[2]].add(spoken(spawn.get('script') or key))
                display_names[f[2]].add(spoken(t.get('display_name') or ''))
        for tid, ns in spawn_names.items():
            dns = display_names[tid]
            if len(ns) != 1 or len(dns) != 1 or tid not in t_rows:
                continue  # spawns that disagree on the name or display name: no single name to give the template
            want, display = next(iter(ns)), next(iter(dns))
            i, f = t_rows[tid]
            # Not when the template's name is the display name plus a variant suffix ("Snow Devil war", "Diabolos DN"):
            # the client shows the display name there.
            if (f[2] != want and display and name_key(f[2]) == name_key(display)
                    and not name_key(want).startswith(name_key(f[2]))):
                changes.append(f'server template {tid}: {f[2]} -> {want}')
                f[2] = want
                d.lines[i] = '\t'.join(f)
                renamed += 1
        if changes:
            print(f'{zone} {folder}: {len(changes)} change(s)')
            for c in changes:
                print('   ' + c)
        if d.mark(mark):
            marked += 1
            changes.append('header')
        if changes and not a.dry_run:
            d.save()
    print(f'{added} spawn entries added, {fixed} spawn level ranges corrected, {renamed} server templates renamed, '
          f'{marked} headers marked' + (' (dry run, nothing written)' if a.dry_run else ''))
    return 0


if __name__ == '__main__':
    sys.exit(main())
