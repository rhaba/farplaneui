#!/usr/bin/env python3
"""Regenerate assets/npcs.dat (shipped as resources\\farplaneui\\npcs.dat) from a Phoenix checkout (phoenixffxi/Phoenix).

Usage: gen_npcs.py PHOENIX_DIR [OUT_FILE]

Reads game facts only:
  scripts/zones/<Zone>/npcs/<Npc>.lua   shop stock (xi.shop.* calls and their stock tables) and trades (onTrade,
                                        and the items its npcUtil.tradeHas* / trade:hasItemQty checks name)
  scripts/globals/shop.lua              stock the shared shop functions build (guild 24/8 stock, curio moogles,
                                        celebratory chests, outposts, regional vendors, Valeriano)
  scripts/data/guild_shops.lua          guild merchants' stock (prices follow the stock level, so they vary)
  scripts/enum/item.lua                 xi.item.* names -> item ids
  scripts/enum/craft_rank.lua           guild rank a 24/8 guild item needs
  sql/zone_settings.sql                 zone ids by script folder
  data/zones/*/npcs.yaml                which NPCs run each script, and the name the client shows
  modules/init.txt + the Lua it loads   Phoenix's overrides of NPC scripts and of guild shop data

Era: Phoenix runs with content restricted to Treasures of Aht Urhgan (modules/init.txt: "Reverts WotG-era changes
while ENABLE_WOTG = 0"), so an override guarded by xi.pre(<expansion>) applies for Wings of the Goddess and later.
Change ERA_LAST_ENABLED if that changes.

Prices: a shop that scales prices by fame (nation shops, and xi.shop.general with a nation, Selbina/Rabao or Norg
fame area) and every guild merchant (prices follow stock) is written with price -1, which the plugin shows as
"prices vary". Items a script adds only under a condition are marked so. Nothing is guessed: a stock row whose
item name is not in item.lua is left out and counted.

Output (UTF-8, tab-separated, one record per NPC, sorted by zone then name):
  FPNPC <version>                         first data line
  N <zone id> <client name>               starts a record
  D <server id> ...                       only when several records share the name in that zone: the NPCs this
                                          one is for (the client's name is the same, e.g. "???")
  S <flags> <region>                      a shop: flags P prices vary, G guild merchant, C some stock is
                                          conditional, R regional vendor (open while its nation holds <region>)
  I <item id> <price or -1> <condition>   a stock row: condition '' always, n1 nation 1st (citizens only),
                                          n2 nation 1st or 2nd, r<rank> guild rank, k needs a key item, c scripted
  T [<item id> ...]                       takes trades; the ids are items its trade checks name
"""
import pathlib, re, sys

FORMAT_VERSION = 1
COMMIT = '978502097031e587dbc618392cc8b868e3cbe3ab'
EXPANSIONS = ['ROTZ', 'COP', 'TOAU', 'WOTG', 'ACP', 'AMK', 'ASA', 'ABYSSEA', 'VOIDWATCH', 'SOA', 'ROV', 'TVR']
ERA_LAST_ENABLED = 'TOAU'
# getPriceRank in shop.lua only moves for these fame areas; any other (Jeuno) stays at rank 11, price x1.00.
FAME_VARIES = {'SANDORIA', 'BASTOK', 'WINDURST', 'SELBINA_RABAO', 'NORG'}
NATION_PLACE = {'1': 'n1', '2': 'n2', '3': ''}


# ---------------------------------------------------------------- Lua text helpers

def long_bracket(s, i):
    """Level of a long bracket ([[, [==[) opening at s[i], or -1."""
    if s[i] != '[':
        return -1
    j = i + 1
    while j < len(s) and s[j] == '=':
        j += 1
    return j - i - 1 if j < len(s) and s[j] == '[' else -1


def strip_comments(s):
    out, i, n = [], 0, len(s)
    while i < n:
        c = s[i]
        if s.startswith('--', i):
            lvl = long_bracket(s, i + 2) if i + 2 < n else -1
            if lvl >= 0:
                end = s.find(']' + '=' * lvl + ']', i)
                i = n if end < 0 else end + lvl + 2
            else:
                end = s.find('\n', i)
                i = n if end < 0 else end
            continue
        if c in '\'"':
            j = i + 1
            while j < n and s[j] != c and s[j] != '\n':
                j += 2 if s[j] == '\\' else 1
            out.append(s[i:j + 1])
            i = j + 1
            continue
        lvl = long_bracket(s, i)
        if lvl >= 0:
            end = s.find(']' + '=' * lvl + ']', i)
            end = n if end < 0 else end + lvl + 2
            out.append(s[i:end])
            i = end
            continue
        out.append(c)
        i += 1
    return ''.join(out)


def mask_strings(s):
    """Same length as s, string contents replaced by '_' so brackets and keywords inside them don't count."""
    out, i, n = list(s), 0, len(s)
    while i < n:
        c = s[i]
        if c in '\'"':
            j = i + 1
            while j < n and s[j] != c and s[j] != '\n':
                j += 2 if s[j] == '\\' else 1
            for k in range(i + 1, min(j, n)):
                out[k] = '_'
            i = j + 1
            continue
        lvl = long_bracket(s, i)
        if lvl >= 0:
            end = s.find(']' + '=' * lvl + ']', i)
            end = n if end < 0 else end + lvl + 2
            for k in range(i, end):
                out[k] = '_'
            i = end
            continue
        i += 1
    return ''.join(out)


class Lua:
    """Comment-free source plus a string-masked copy for structure."""

    def __init__(self, text):
        self.s = strip_comments(text)
        self.m = mask_strings(self.s)

    def close(self, i, open_ch, close_ch):
        depth = 0
        for j in range(i, len(self.m)):
            if self.m[j] == open_ch:
                depth += 1
            elif self.m[j] == close_ch:
                depth -= 1
                if depth == 0:
                    return j
        raise ValueError(f'unbalanced {open_ch} at {i}')

    def function_end(self, i):
        """i is just past the 'function' keyword; returns the index just past its 'end'."""
        depth = 1
        for k in re.finditer(r'\b(function|if|do|repeat|end|until)\b', self.m[i:]):
            depth += 1 if k.group(1) in ('function', 'if', 'do', 'repeat') else -1
            if depth == 0:
                return i + k.end()
        raise ValueError('function without end')

    def function_at(self, i):
        """Body text of the function literal whose 'function' keyword starts at i."""
        return self.s[i:self.function_end(i + len('function'))]

    def table_children(self, i):
        """Top-level `{...}` children of the table opening at i, as (start, end) spans."""
        end, kids, j = self.close(i, '{', '}'), [], i + 1
        while j < end:
            if self.m[j] == '{':
                k = self.close(j, '{', '}')
                kids.append((j, k + 1))
                j = k + 1
            else:
                j += 1
        return kids


# ---------------------------------------------------------------- game data

def zone_ids(root):
    text = (root / 'sql/zone_settings.sql').read_text(encoding='utf-8')
    return {m.group(2).lower(): int(m.group(1)) for m in
            re.finditer(r"INSERT INTO `zone_settings` VALUES \((\d+),'[^']*',\d+,'([^']+)'\)", text)}


def npc_entities(root):
    """(zone id, script name) -> [(server id, client name)] from data/zones/*/npcs.yaml, with the npcs.yaml patches
    of the module data folders modules/init.txt loads applied by id. A missing display_name shows the script name."""
    dirs = [root / 'data/zones'] + [root / 'modules' / line / 'zones' for line in init_entries(root) if line.endswith('data')]
    by_id = {}
    for d in dirs:
        for path in sorted(d.glob('*/npcs.yaml')):
            text = path.read_text(encoding='utf-8', errors='replace')
            for m in re.finditer(r'^  (\d+):\n((?:    .*\n|\s*\n)*)', text, re.M):
                block = m.group(2)
                script = re.search(r'^    script:\s*(.+?)\s*$', block, re.M)
                shown = re.search(r'^    display_name:\s*(.+?)\s*$', block, re.M)
                old = by_id.get(int(m.group(1)), (None, None))
                script = script.group(1).strip('\'"') if script else old[0]
                shown = shown.group(1).strip('\'"') if shown else old[1]
                if script:
                    by_id[int(m.group(1))] = (script, shown)
    out = {}
    for sid, (script, shown) in sorted(by_id.items()):
        out.setdefault(((sid >> 12) & 0xFFF, script), []).append((sid, shown or script.replace('_', ' ')))
    return out


def enum(root, rel, name):
    text = (root / rel).read_text(encoding='utf-8')
    body = text[text.index(f'xi.{name} ='):]
    return {k: int(v) for k, v in re.findall(r'^\s*([A-Z0-9_]+)\s*=\s*(\d+)', body, re.M)}


class Stats:
    unknown_items = set()


def item_id(token, items):
    token = token.strip()
    if token.isdigit():
        return int(token)
    m = re.fullmatch(r'xi\.item\.([A-Z0-9_]+)', token)
    if m and m.group(1) in items:
        return items[m.group(1)]
    if m:
        Stats.unknown_items.add(m.group(1))
    return None


def rows_in_table(lua, i, items):
    """Stock rows `{ item, price [, third [, fourth]] }` among the table's children."""
    rows = []
    for a, b in lua.table_children(i):
        fields = [f.strip() for f in lua.s[a + 1:b - 1].split(',')]
        fields = [f for f in fields if f]
        if len(fields) < 2 or not re.fullmatch(r'\d+', fields[1]):
            continue
        iid = item_id(fields[0], items)
        if iid is not None:
            rows.append((iid, int(fields[1]), fields[2:]))
    return rows


# ---------------------------------------------------------------- overrides (modules)

def init_entries(root):
    lines = (root / 'modules/init.txt').read_text(encoding='utf-8').splitlines()
    return [x for x in (line.split('#', 1)[0].strip().rstrip('/') for line in lines) if x]


def module_lua_files(root):
    files = []
    for line in init_entries(root):
        p = root / 'modules' / line
        if p.is_file() and p.suffix == '.lua':
            files.append(p)
        elif p.is_dir():
            files += sorted(p.rglob('*.lua'))
    return files


def era_applies(expansion):
    return EXPANSIONS.index(expansion) > EXPANSIONS.index(ERA_LAST_ENABLED)


def overrides(root):
    """target -> override body, for the overrides this server applies (last loaded wins, as in the loader)."""
    out = {}
    for path in module_lua_files(root):
        lua = Lua(path.read_text(encoding='utf-8', errors='replace'))
        new = re.search(r'Module:new\s*\(', lua.m)
        args = split_args(lua, new.end() - 1) if new else []
        if len(args) > 1:
            terms = [re.fullmatch(r'(not\s+)?xi\.pre\(\s*xi\.expansion\.([A-Z]+)\s*\)', t.strip())
                     for t in re.split(r'\bor\b', args[1])]
            if not all(terms):
                print(f'note: {path.name}: module condition depends on a server setting, its overrides are left out', file=sys.stderr)
                continue
            if not any(era_applies(t.group(2)) != bool(t.group(1)) for t in terms):
                continue
        for m in re.finditer(r"addOverride(ByEra)?\(\s*'([^']+)'\s*,", lua.m):
            target = lua.s[m.start(2):m.end(2)]
            if not m.group(1):
                f = re.match(r'\s*function', lua.m[m.end():])
                if f:
                    out[target] = lua.function_at(m.end() + f.end() - len('function'))
                continue
            t = lua.m.index('{', m.end())
            cases = []
            for c in re.finditer(r'\[xi\.expansion\.([A-Z]+)\]\s*=\s*function', lua.m[t:lua.close(t, '{', '}')]):
                if era_applies(c.group(1)):
                    cases.append((EXPANSIONS.index(c.group(1)), lua.function_at(t + c.end() - len('function'))))
            if cases:
                out[target] = min(cases)[1]  # applied newest-first, so the oldest applicable case is outermost
    return out


# ---------------------------------------------------------------- guild merchants

def guild_shops(root, items):
    """Merchant -> item ids, with Phoenix's era_guild_shops patches applied; aliases resolved."""
    shops = {}

    def read_defs(lua, text_start, text_end):
        pat = re.compile(r"\[\s*'([^']+)'\s*\]\s*=\s*\{")
        pos = text_start
        while (m := pat.search(lua.m, pos, text_end)):
            name, t = lua.s[m.start(1):m.end(1)], m.end() - 1
            end = lua.close(t, '{', '}')
            body = lua.s[t:end + 1]
            shared = re.search(r"sharedStock\s*=\s*'([^']+)'", body)
            ids = [item_id(x, items) for x in re.findall(r'\bid\s*=\s*(xi\.item\.[A-Z0-9_]+|\d+)', body)]
            shops[name] = {'shared': shared and shared.group(1), 'items': [i for i in ids if i is not None]}
            pos = end + 1

    base = Lua((root / 'scripts/data/guild_shops.lua').read_text(encoding='utf-8'))
    start = base.m.index('xi.data.guildShops =')
    read_defs(base, base.m.index('{', start) + 1, base.close(base.m.index('{', start), '{', '}'))

    era = root / 'modules/phoenix/lua/data/era_guild_shops.lua'
    if era in module_lua_files(root):
        lua = Lua(era.read_text(encoding='utf-8'))
        stmt = re.compile(r"xi\.data\.guildShops\['([^']+)'\]\s*=\s*\{|table\.insert\(xi\.data\.guildShops\['([^']+)'\]\.stock\s*,"
                          r"|removeStock\('([^']+)'\s*,\s*(xi\.item\.[A-Z0-9_]+)\)")
        pos = lua.s.index("addOverride('xi.server.onServerStart'")
        while (m := stmt.search(lua.s, pos)):
            if m.group(1):
                t = m.end() - 1
                end = lua.close(t, '{', '}')
                one = Lua("x = {['%s'] = %s}" % (m.group(1), lua.s[t:end + 1]))
                read_defs(one, 0, len(one.m))
                pos = end + 1
            elif m.group(2):
                end = lua.close(m.start() + len('table.insert'), '(', ')')
                args = lua.s[m.end():end]
                at = re.match(r'\s*(\d+)\s*,', args)
                iid = item_id(re.search(r'\bid\s*=\s*([^,}]+)', args).group(1), items)
                if iid is not None:
                    lst = shops[m.group(2)]['items']
                    lst.insert(int(at.group(1)) - 1 if at else len(lst), iid)
                pos = end + 1
            else:
                iid = item_id(m.group(4), items)
                if iid in shops[m.group(3)]['items']:
                    shops[m.group(3)]['items'].remove(iid)
                pos = m.end()

    resolved = {}
    for name, v in shops.items():
        owner = v['shared'] or name
        resolved[name] = shops[owner]['items'] if owner in shops else []
    return resolved


# ---------------------------------------------------------------- shared shop functions (shop.lua)

class ShopLib:
    def __init__(self, root, items, over):
        self.lua = Lua((root / 'scripts/globals/shop.lua').read_text(encoding='utf-8'))
        self.items, self.over = items, over
        self.ranks = enum(root, 'scripts/enum/craft_rank.lua', 'craftRank')

    def table(self, name):
        i = self.lua.m.index('{', re.search(r'(?:local\s+)?' + re.escape(name) + r'\s*=\s*\n?\s*\{', self.lua.m).start())
        return i

    def keyed(self, name):
        """[key] = { rows } children of a keyed table, as key text -> table start."""
        t, out = self.table(name), {}
        end = self.lua.close(t, '{', '}')
        for m in re.finditer(r'\[\s*([^\]]+?)\s*\]\s*=\s*\{', self.lua.m[t + 1:end]):
            start = t + 1 + m.end() - 1
            if self.lua.close(start, '{', '}') < end and self.depth(t, start) == 1:
                out[self.lua.s[t + 1 + m.start(1):t + 1 + m.end(1)]] = start
        return out

    def depth(self, t, i):
        return self.lua.m[t:i].count('{') - self.lua.m[t:i].count('}')

    def function(self, name):
        if 'xi.shop.' + name in self.over:
            return self.over['xi.shop.' + name]
        m = re.search(r'xi\.shop\.' + name + r'\s*=\s*function', self.lua.m)
        return self.lua.function_at(m.end() - len('function'))

    def guild_stock(self, skill):
        t = self.keyed('xi.shop.generalGuildStock').get('xi.skill.' + skill)
        if t is None:
            return []
        out = []
        for iid, price, rest in rows_in_table(self.lua, t, self.items):
            rank = re.fullmatch(r'xi\.craftRank\.([A-Z]+)', rest[0]) if rest else None
            out.append((iid, price, 'r%d' % self.ranks[rank.group(1)] if rank else ''))
        return out

    def curio_stock(self, zone_enum):
        out = []
        for t in self.keyed('xi.shop.curioVendorMoogleStock').values():
            for iid, price, rest in rows_in_table(self.lua, t, self.items):
                if len(rest) > 1 and rest[1] != 'xi.zone.' + zone_enum:
                    continue
                out.append((iid, price, 'k'))
        return out

    def regional(self, npc):
        lua = self.lua
        t = self.table('regionalVendorTable')
        m = re.search(r"\['" + re.escape(npc) + r"'\s*\]\s*=\s*\{\s*xi\.region\.([A-Z_]+)\s*,", lua.s[t:lua.close(t, '{', '}')])
        if not m:
            return None, []
        region = m.group(1)
        stock = self.keyed('regionalStockTable').get('xi.region.' + region)
        rows = rows_in_table(lua, stock, self.items) if stock is not None else []
        return region.replace('_', ' ').title(), [(i, -1, '') for i, _, _ in rows]


# ---------------------------------------------------------------- one NPC

SHOP_CALL = re.compile(r'xi\.shop\.(general|nation)\s*\(')
LIB_CALLS = ('celebratory', 'outpost', 'handleValerianoShop')


def split_args(lua, open_paren):
    close = lua.close(open_paren, '(', ')')
    args, depth, start = [], 0, open_paren + 1
    for j in range(open_paren + 1, close):
        c = lua.m[j]
        if c in '({[':
            depth += 1
        elif c in ')}]':
            depth -= 1
        elif c == ',' and depth == 0:
            args.append(lua.s[start:j].strip())
            start = j + 1
    args.append(lua.s[start:close].strip())
    return args


def stock_rows(lua, var, items):
    """Rows of the stock variable `var`: its table literals and table.insert(var, {...}) rows.
    Returns (rows, scripted): scripted when stock is built conditionally."""
    rows, scripted, lits = [], False, []
    for m in re.finditer(r'(?<![\w.])' + re.escape(var) + r'\s*=\s*\{', lua.m):
        lits.append(m.end() - 1)
    for idx, t in enumerate(lits):
        for r in rows_in_table(lua, t, items):
            rows.append((r, len(lits) > 1))
    if len(lits) > 1:
        scripted = True
    for m in re.finditer(r'table\.insert\(\s*' + re.escape(var) + r'\s*,', lua.m):
        scripted = True
        rest = lua.m[m.end():].lstrip()
        if rest.startswith('{'):
            t = m.end() + (len(lua.m[m.end():]) - len(rest))
            # One row: wrap it so rows_in_table sees it as a child.
            one = Lua('{' + lua.s[t:lua.close(t, '{', '}') + 1] + '}')
            rows += [(r, True) for r in rows_in_table(one, 0, items)]
        else:
            # Rows copied from other tables in a loop: take every stock-shaped table in the file.
            for k in re.finditer(r'(?<![\w.])(\w+)\s*=\s*\{', lua.m):
                if k.group(1) != var:
                    rows += [(r, True) for r in rows_in_table(lua, k.end() - 1, items)]
    return rows, scripted


def shops_in(lua, items, npc, lib, guilds, zone_enum):
    """(flags, region, rows) for every shop this NPC's code opens."""
    found = []
    for m in SHOP_CALL.finditer(lua.m):
        args = split_args(lua, m.end() - 1)
        if len(args) < 2:
            continue
        var = args[1]
        if var.startswith('{'):
            continue
        raw, scripted = stock_rows(lua, var, items)
        if not raw:
            continue
        varies = False
        if m.group(1) == 'nation':
            varies = True
        elif len(args) > 2:
            fame = re.fullmatch(r'xi\.fameArea\.([A-Z_]+)', args[2])
            varies = fame is None or fame.group(1) in FAME_VARIES
        rows = []
        for (iid, price, rest), cond in raw:
            c = 'c' if cond else ''
            if m.group(1) == 'nation' and rest:
                c = NATION_PLACE.get(rest[0], 'c') or c
            rows.append((iid, -1 if varies else price, c))
        found.append((('P' if varies else '') + ('C' if scripted else ''), '', rows))
    g = re.search(r'xi\.shop\.generalGuild\s*\(', lua.m)
    if g:
        skill = re.search(r'xi\.skill\.([A-Z_]+)', lua.s)
        rows = lib.guild_stock(skill.group(1)) if skill else []
        if rows:
            found.append(('', '', rows))
    if re.search(r'xi\.shop\.curioVendorMoogle\s*\(', lua.m):
        found.append(('', '', lib.curio_stock(zone_enum)))
    if re.search(r'xi\.shop\.handleRegionalShop\s*\(', lua.m):
        region, rows = lib.regional(npc)
        if rows:
            found.append(('PR', region, rows))
    if re.search(r'xi\.guildShops\.onTrigger\s*\(', lua.m) and guilds.get(npc):
        found.append(('PG', '', [(i, -1, '') for i in guilds[npc]]))
    for name in LIB_CALLS:
        if re.search(r'xi\.shop\.' + name + r'\s*\(', lua.m):
            body = Lua(lib.function(name))
            found += shops_in(body, items, npc, lib, guilds, zone_enum)
    return found


def merge_shops(found):
    """One shop per NPC: flags unioned, rows deduplicated (a price that differs between calls becomes -1)."""
    flags, region, rows, index = set(), '', [], {}
    for f, r, rs in found:
        flags |= set(f)
        region = region or r
        for iid, price, cond in rs:
            if iid in index:
                k = index[iid]
                if rows[k][1] != price:
                    rows[k] = (iid, -1, rows[k][2])
                    flags.add('P')
                continue
            index[iid] = len(rows)
            rows.append((iid, price, cond))
    return ''.join(sorted(flags)), region, rows


def trade_items(body, items):
    lua, ids = Lua(body), []
    for m in re.finditer(r'npcUtil\.tradeHas\w*\s*\(|trade:hasItemQty\s*\(', lua.m):
        args = split_args(lua, m.end() - 1)
        what = args[0] if m.group(0).startswith('trade:') else (args[1] if len(args) > 1 else '')
        tokens = re.findall(r'xi\.item\.[A-Z0-9_]+', what)
        # A bare number is an item id when it is the argument itself or opens a { item, count } pair.
        tokens += re.findall(r'(?:^|\{)\s*(\d+)\b', what)
        for t in tokens:
            iid = item_id(t, items)
            if iid is not None and iid not in ids:
                ids.append(iid)
    return ids


def is_seasonal_only(body):
    """An onTrade that only hands the trade to a seasonal event (xi.events.*) is not a trade this NPC takes."""
    inner = Lua(body).s
    inner = inner[inner.index(')') + 1:inner.rindex('end')].strip()
    calls = [s.strip() for s in inner.splitlines() if s.strip()]
    return bool(calls) and all(c.startswith('xi.events.') for c in calls)


def entity_functions(lua):
    """entity.<name> = function ... end, as name -> (start, end) span."""
    out = {}
    for m in re.finditer(r'\bentity\.(\w+)\s*=\s*function\b', lua.m):
        start = m.end() - len('function')
        out[m.group(1)] = (start, lua.function_end(m.end()))
    return out


def npc_record(path, zone_folder, items, over, lib, guilds):
    npc = path.stem
    base = Lua(path.read_text(encoding='utf-8', errors='replace')) if path.exists() else Lua('')
    funcs = entity_functions(base)
    prefix = f'xi.zones.{zone_folder}.npcs.{npc}.'
    text, cut = base.s, []
    bodies = {name: base.s[a:b] for name, (a, b) in funcs.items()}
    for target, body in over.items():
        if target.startswith(prefix):
            name = target[len(prefix):]
            if 'super(' not in Lua(body).m and name in funcs:
                cut.append(funcs[name])
            bodies[name] = body + ('\n' + bodies[name] if 'super(' in Lua(body).m and name in bodies else '')
            text += '\n' + body
    for a, b in sorted(cut, reverse=True):
        text = text[:a] + text[b:]
    lua = Lua(text)
    shop = merge_shops(shops_in(lua, items, npc, lib, guilds, zone_folder.upper()))
    trade = None
    if 'onTrade' in bodies:
        body = bodies['onTrade']
        inner = Lua(body).s
        empty = not inner[inner.index(')') + 1:inner.rindex('end')].strip()
        if not empty and not is_seasonal_only(body):
            trade = trade_items(body, items)
    return shop if shop[2] else None, trade


def main(argv):
    if len(argv) < 2:
        print(__doc__.splitlines()[2], file=sys.stderr)
        return 2
    root = pathlib.Path(argv[1])
    out = pathlib.Path(argv[2]) if len(argv) > 2 else pathlib.Path(__file__).resolve().parent.parent / 'assets/npcs.dat'
    items = enum(root, 'scripts/enum/item.lua', 'item')
    zones, over = zone_ids(root), overrides(root)
    lib, guilds = ShopLib(root, items, over), guild_shops(root, items)

    scripts = {(p.parent.parent.name, p.stem): p for p in (root / 'scripts/zones').glob('*/npcs/*.lua')}
    for target in over:
        m = re.fullmatch(r'xi\.zones\.([^.]+)\.npcs\.([^.]+)\.\w+', target)
        if m and (m.group(1), m.group(2)) not in scripts:
            scripts[(m.group(1), m.group(2))] = root / 'scripts/zones' / m.group(1) / 'npcs' / (m.group(2) + '.lua')

    entities = npc_entities(root)
    # (zone, client name) -> [(record, server ids)]: one name can belong to several scripts ("???" spots).
    named, unused = {}, 0
    for (folder, npc), path in sorted(scripts.items()):
        zone = zones.get(folder.lower())
        if zone is None:
            continue
        users = entities.get((zone, npc), [])
        if not users:
            unused += 1  # no NPC in the zone runs this script
            continue
        shop, trade = npc_record(path, folder, items, over, lib, guilds)
        if shop is None and trade is None:
            continue
        for shown in sorted({n for _, n in users}):
            ids = [sid for sid, n in users if n == shown]
            group = named.setdefault((zone, shown), [])
            same = next((g for g in group if g[0] == (shop, trade)), None)
            if same:
                same[1].extend(ids)
            else:
                group.append(((shop, trade), ids))

    stats = {'npcs': 0, 'shops': 0, 'vary': 0, 'trades': 0, 'trade_items': 0, 'rows': 0, 'by_id': 0}
    records = []
    for (zone, name), group in sorted(named.items()):
        for (shop, trade), ids in group:
            # Ids only where the name alone can't tell the records apart.
            records.append((zone, name, sorted(ids) if len(group) > 1 else [], shop, trade))
            stats['npcs'] += 1
            stats['by_id'] += len(group) > 1
            if shop:
                stats['shops'] += 1
                stats['rows'] += len(shop[2])
                stats['vary'] += any(p < 0 for _, p, _ in shop[2])
            if trade is not None:
                stats['trades'] += 1
                stats['trade_items'] += bool(trade)

    lines = [f'# Generated by tools/gen_npcs.py from Phoenix (phoenixffxi/Phoenix, GPL-3.0) at commit {COMMIT}:',
             '# NPC scripts, scripts/globals/shop.lua, scripts/data/guild_shops.lua and the modules Phoenix loads.',
             '# Game facts only; do not edit by hand. Format: see tools/gen_npcs.py.',
             f'FPNPC\t{FORMAT_VERSION}']
    for zone, name, ids, shop, trade in records:
        lines.append(f'N\t{zone}\t{name}')
        if ids:
            lines.append('\t'.join(['D'] + [str(i) for i in ids]))
        if shop:
            flags, region, rows = shop
            lines.append(f'S\t{flags}\t{region}')
            lines += [f'I\t{i}\t{p}\t{c}' for i, p, c in rows]
        if trade is not None:
            lines.append('\t'.join(['T'] + [str(i) for i in trade]))
    out.write_bytes(('\n'.join(lines) + '\n').encode('utf-8'))
    print(f"{out}: {stats['npcs']} records ({stats['by_id']} told apart by server id), {unused} scripts no NPC uses,"
          f" {stats['shops']} shops ({stats['rows']} rows, {stats['vary']} with prices that vary), "
          f"{stats['trades']} take trades ({stats['trade_items']} with named items), {out.stat().st_size} bytes")
    if Stats.unknown_items:
        print(f'{len(Stats.unknown_items)} xi.item names not in item.lua were left out: ' + ', '.join(sorted(Stats.unknown_items)[:20]))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
