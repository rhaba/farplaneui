"""Generate the in-game comparison of Tsunagi's game-state readers against Ashita's.

For every getter a Tsunagi reader offers (read from its header), one line is generated that calls
the same-named method on Ashita's interface and on Tsunagi's reader and hands both results to the
CMP macro in src/host/state_diff.cpp. Indexed getters are compared over their whole valid range.
About 370 getters are covered; writing those lines by hand would hide mistakes.

A getter with parameters must have its index range listed in RANGES below, or generation stops:
comparing out of range would report differences that are not real.

Output (committed; regenerate when a reader gains or loses getters):
  src/host/generated/state_compare.generated.inc

Usage, from the repo root, with Tsunagi checked out beside it:  python tools/gen_state_compare.py
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TSUNAGI = os.path.normpath(os.path.join(ROOT, '..', 'tsunagi', 'src', 'game'))
OUT = os.path.join(ROOT, 'src', 'host', 'generated', 'state_compare.generated.inc')

# (header, reader class, Ashita interface, area name in the log)
READERS = [
    ('party.hpp', 'Party', 'IParty', 'party'),
    ('entity.hpp', 'Entity', 'IEntity', 'entity'),
    ('player.hpp', 'Player', 'IPlayer', 'player'),
    ('target.hpp', 'Target', 'ITarget', 'target'),
    ('castbar.hpp', 'CastBar', 'ICastBar', 'castbar'),
    ('inventory.hpp', 'Inventory', 'IInventory', 'inventory'),
    ('recast.hpp', 'Recast', 'IRecast', 'recast'),
]

K = 'tsunagi::game::'
# Index ranges. Per class: 'default' for a single index parameter, then per-method overrides.
# A value is one bound, or a tuple of bounds for a getter with two parameters.
# 'LIVE' means "each entity slot that is in use" (the list is built once per pass).
RANGES = {
    'Party': {
        'default': K + 'Party::kMembers',
        'GetStatusIconsServerId': K + 'Party::kIconEntries',
        'GetStatusIconsTargetIndex': K + 'Party::kIconEntries',
        'GetStatusIconsBitMask': K + 'Party::kIconEntries',
        'GetStatusIcons': K + 'Party::kIconEntries',
        'GetMemberTreasureLot': (K + 'Party::kMembers', '10'),
    },
    'Entity': {
        'default': 'LIVE',
        'GetAttachment': ('LIVE', K + 'Entity::kAttachments'),
        'GetAnimation': ('LIVE', K + 'Entity::kAnimations'),
    },
    'Player': {
        'GetStat': K + 'Player::kStats',
        'GetStatModifier': K + 'Player::kStats',
        'GetResist': K + 'Player::kResists',
        'GetCombatSkill': K + 'Player::kCombatSkills',
        'GetCraftSkill': K + 'Player::kCraftSkills',
        'GetCapacityPoints': K + 'Player::kJobs',
        'GetJobPoints': K + 'Player::kJobs',
        'GetJobPointsSpent': K + 'Player::kJobs',
        'GetAbilityRecast': K + 'Player::kAbilities',
        'GetAbilityRecastCalc1': K + 'Player::kAbilities',
        'GetAbilityRecastCalc2': K + 'Player::kAbilities',
        'GetAbilityRecastTimerId': K + 'Player::kAbilities',
        'GetJobLevel': K + 'Player::kJobLevels',
        'GetJobMasterLevel': K + 'Player::kJobLevels',
        'HasKeyItem': K + 'Player::kKeyItems',
        'HasSpell': K + 'Player::kSpellIds',
        'HasAbility': K + 'Player::kAbilityIds',
        'HasWeaponSkill': K + 'Player::kAbilityIds',
        'HasPetCommand': K + 'Player::kAbilityIds',
        'HasTrait': K + 'Player::kAbilityIds',
    },
    'Target': {
        'default': K + 'Target::kEntries',
        'GetTargetPosF': K + 'Target::kPositions',
        'GetWindowAnkShape': K + 'Target::kAnkShapes',
    },
    'CastBar': {},
    'Recast': {
        'default': K + 'Recast::kAbilitySlots',
        'GetSpellTimer': K + 'Recast::kSpells',
    },
    'Inventory': {
        'GetContainerItem': (K + 'Inventory::kContainers', K + 'Inventory::kItemsPerContainer'),
        'GetContainerCountMax': K + 'Inventory::kContainers',
        'GetContainerCount': K + 'Inventory::kContainers',
        'GetTreasurePoolItem': K + 'Inventory::kTreasureSlots',
        'GetEquippedItem': K + 'Inventory::kEquipmentSlots',
        'GetCheckEquippedItem': K + 'Inventory::kEquipmentSlots',
    },
}
# Getters that exist only on our side (no Ashita method of that name), so there is nothing to compare with.
SKIP = {
    'Party': set(), 'Entity': set(), 'Player': set(), 'Target': set(), 'CastBar': set(), 'Inventory': set(), 'Recast': set(),
}

METHOD = re.compile(r'auto\s+((?:Get|Has)\w+)\(([^)]*)\)\s*const\s*->\s*([^;{]+?)\s*[;{]')


def class_body(text, cls):
    start = re.search(r'\bclass\s+' + cls + r'\b[^;{]*\{', text)
    if not start:
        raise SystemExit('class %s not found' % cls)
    depth, i = 1, start.end()
    while depth and i < len(text):
        depth += text[i] == '{'
        depth -= text[i] == '}'
        i += 1
    return text[start.end():i]


def bounds_for(cls, name, count):
    table = RANGES[cls]
    value = table.get(name, table.get('default') if count == 1 else None)
    if value is None:
        raise SystemExit('no index range listed for %s::%s (%d parameter(s)): add it to RANGES' % (cls, name, count))
    value = value if isinstance(value, tuple) else (value,)
    if len(value) != count:
        raise SystemExit('%s::%s has %d parameter(s) but %d range(s) listed' % (cls, name, count, len(value)))
    return value


def main():
    lines = ['// GENERATED by tools/gen_state_compare.py from Tsunagi\'s reader headers. Do not edit.',
             '// Included by src/host/state_diff.cpp, which defines CMP(area, getter, index, ashita value, tsunagi value).', '']
    total = 0
    for header, cls, iface, area in READERS:
        body = class_body(open(os.path.join(TSUNAGI, header), encoding='utf-8').read(), cls)
        seen, plain, by_loop = set(), [], {}
        for name, params, _ret in METHOD.findall(body):
            key = (name, params)
            if key in seen or name in SKIP[cls]:
                continue
            seen.add(key)
            count = 0 if params.strip() in ('', 'void') else params.count(',') + 1
            if count == 0:
                plain.append(name)
            else:
                by_loop.setdefault(bounds_for(cls, name, count), []).append(name)
            total += 1

        live = any('LIVE' in b for b in by_loop)
        lines.append('static void Compare%s(%s* a, const %s%s& t%s)' % (cls, iface, K, cls, ', const std::vector<std::uint32_t>& live' if live else ''))
        lines.append('{')
        for name in plain:
            lines.append('    CMP("%s", %s, -1, a->%s(), t.%s());' % (area, name, name, name))
        for bounds, names in by_loop.items():
            first = bounds[0]
            lines.append('    for (const std::uint32_t i : live)' if first == 'LIVE' else '    for (std::uint32_t i = 0; i < %s; ++i)' % first)
            lines.append('    {')
            if len(bounds) == 1:
                for name in names:
                    lines.append('        CMP("%s", %s, static_cast<int>(i), a->%s(i), t.%s(i));' % (area, name, name, name))
            else:
                lines.append('        for (std::uint32_t j = 0; j < %s; ++j)' % bounds[1])
                lines.append('        {')
                for name in names:
                    lines.append('            CMP("%s", %s, static_cast<int>(i), a->%s(i, j), t.%s(i, j));' % (area, name, name, name))
                lines.append('        }')
            lines.append('    }')
        lines.append('}')
        lines.append('')
        print('%-10s %3d getters (%d plain, %d indexed)' % (cls, len(seen), len(plain), sum(len(v) for v in by_loop.values())))

    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, 'w', encoding='utf-8', newline='\n') as f:
        f.write('\n'.join(lines))
    print('%d getters in total' % total)


if __name__ == '__main__':
    sys.exit(main())
