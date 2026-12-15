/**
 * Headless test for the GearSwap host (src/gearswap).
 *
 * Loads the bundled, unmodified GearSwap (assets/gearswap) against a fake level 75 Hume WHM, then
 * checks what it does: the user file loads, `/gs equip <set>` produces the exact equip packets
 * (0x050 for one or two pieces, 0x051 for three or more), the Windower console emulation (wait /
 * input / lua invoke), coroutine.schedule, and Windower's pack and bit libraries.
 *
 * Build and run (x86):
 *   cmake --build --preset x86-Release --target test_gearswap
 *   out\build\x86-Release\test_gearswap.exe
 * Exit code 0 = all checks passed. Lists any windower.* names GearSwap asked for that we lack.
 */

#include "gearswap/command_gate.hpp"
#include "gearswap/lua.hpp"
#include "gearswap/runtime.hpp"
#include "gearswap/set_source.hpp"
#include "gearswap/vanatime.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

using namespace farplaneui::gearswap;

namespace
{
    int failures = 0;
    int checks   = 0;

    void Check(bool ok, const std::string& what)
    {
        ++checks;
        if (!ok)
        {
            ++failures;
            std::printf("FAIL: %s\n", what.c_str());
        }
    }

    auto Hex(const std::string& s) -> std::string
    {
        std::string out;
        char b[4];
        for (unsigned char c : s)
        {
            std::snprintf(b, sizeof(b), "%02X ", c);
            out += b;
        }
        return out;
    }

    // Item ids from assets/gearswap/res/items.lua.
    constexpr uint16_t kMapleWand    = 17049; // WHM can wear, level 1, main
    constexpr uint16_t kHealersCap   = 13855; // WHM only, level 54, head
    constexpr uint16_t kBrassRing    = 13465; // all jobs, level 7, either ring
    constexpr uint16_t kWalahra      = 15270; // all jobs, level 75, head
    constexpr uint16_t kLeatherVest  = 12568; // not WHM
    constexpr uint16_t kMobIndex     = 1500;
    constexpr uint32_t kMobId        = 0x010005DC;
    constexpr uint16_t kCure         = 1;  // res.spells
    constexpr uint16_t kDia          = 23;

    // Writes count bits of v at bit pos (LSB first), as FFXI packs action packets.
    void PutBits(std::string& d, uint32_t pos, uint32_t count, uint32_t v)
    {
        for (uint32_t i = 0; i < count; ++i, ++pos)
            if ((v >> i) & 1u)
                d[pos / 8] = static_cast<char>(static_cast<uint8_t>(d[pos / 8]) | (1u << (pos % 8)));
    }

    // An incoming 0x028: actor finished category `cat` with `param` on one target, one action.
    auto ActionPacket(uint32_t actor, uint32_t cat, uint32_t param, uint32_t target, uint32_t message) -> std::string
    {
        std::string d(64, '\0');
        PutBits(d, 0, 9, 0x028);
        PutBits(d, 9, 7, 64 / 4);
        PutBits(d, 40, 32, actor);
        PutBits(d, 72, 6, 1);      // target count
        PutBits(d, 82, 4, cat);
        PutBits(d, 86, 16, param);
        PutBits(d, 150, 32, target);
        PutBits(d, 182, 4, 1);     // action count
        PutBits(d, 186 + 27, 17, 50);      // action param (e.g. HP healed)
        PutBits(d, 186 + 44, 10, message); // action message
        return d;
    }

    class FakeBackend final : public Backend
    {
    public:
        double now{1000.0};
        uint8_t status{0};
        int16_t weather{0}; // -1 = unknown
        std::vector<std::pair<uint16_t, std::string>> outgoing;
        std::vector<std::string> commands, chat, log;
        ItemsData items{};

        FakeBackend(void)
        {
            auto& inv   = items.bags[0];
            inv.enabled = true;
            inv.max     = 80;
            inv.items.resize(80);
            inv.items[0] = ItemData{kMapleWand, 1, 0, 0, std::string(24, '\0')};
            inv.items[1] = ItemData{kHealersCap, 1, 0, 0, std::string(24, '\0')};
            inv.items[2] = ItemData{kBrassRing, 1, 0, 0, std::string(24, '\0')};
            inv.items[3] = ItemData{kBrassRing, 1, 0, 0, std::string(24, '\0')};
            inv.items[4] = ItemData{kLeatherVest, 1, 0, 0, std::string(24, '\0')};
            auto& wr     = items.bags[8]; // wardrobe
            wr.enabled   = true;
            wr.max       = 80;
            wr.items.resize(80);
            wr.items[9] = ItemData{kWalahra, 1, 0, 0, std::string(24, '\0')}; // slot 10
            for (int b : {1, 2, 4, 5, 6, 7, 9, 10})
                items.bags[static_cast<size_t>(b)].enabled = true, items.bags[static_cast<size_t>(b)].max = 80;
        }

        void Chat(int, const std::string& text) override { chat.push_back(text); }
        void Log(const std::string& line) override { log.push_back(line); }
        void InjectOutgoing(uint16_t id, const std::string& data) override { outgoing.emplace_back(id, data); }
        void InjectIncoming(uint16_t, const std::string&) override {}
        void GameCommand(const std::string& text) override { commands.push_back(text); }

        std::vector<KeyBind> binds;
        int unbindAll{0};
        void Bind(const KeyBind& b) override
        {
            Unbind(b);
            binds.push_back(b);
        }
        void Unbind(const KeyBind& k) override
        {
            for (auto it = binds.begin(); it != binds.end();)
                it = it->SameKey(k) ? binds.erase(it) : it + 1;
        }
        void UnbindAll(void) override
        {
            ++unbindAll;
            binds.clear();
        }

        auto Player(PlayerData& p) -> bool override
        {
            p.id = 0x01000001;
            p.index = 1024;
            p.name = "Tester";
            p.mainJob = 3;
            p.mainJobLevel = 75;
            p.subJob = 5;
            p.subJobLevel = 37;
            p.status = status;
            p.hp = p.maxHp = 1000;
            p.mp = p.maxMp = 800;
            p.hpp = p.mpp = 100;
            p.jobLevels[3] = 75;
            p.jobLevels[5] = 37;
            return true;
        }
        auto MobByIndex(uint16_t index, MobData& m) -> bool override
        {
            if (index == kMobIndex) // a monster in front of us: <t>
            {
                m.id        = kMobId;
                m.index     = kMobIndex;
                m.name      = "Goblin Pathfinder";
                m.isNpc     = true;
                m.spawnType = 16;
                m.hpp       = 100;
                m.distance  = 25.0f; // 5 yalms (squared)
                return true;
            }
            if (index != 1024)
                return false;
            m.id = 0x01000001;
            m.index = 1024;
            m.name = "Tester";
            m.race = 1; // Hume male
            m.hpp = 100;
            m.status = status;
            m.spawnType = 13;
            return true;
        }
        auto MobById(uint32_t id, MobData& m) -> bool override
        {
            if (id == kMobId)
                return MobByIndex(kMobIndex, m);
            return id == 0x01000001 && MobByIndex(1024, m);
        }
        auto MobByTarget(const std::string& key, MobData& m) -> bool override
        {
            if (key == "t")
                return MobByIndex(kMobIndex, m);
            return key == "me" && MobByIndex(1024, m);
        }
        void MobArray(std::vector<MobData>& out) override
        {
            out.clear();
            MobData m;
            if (MobByIndex(1024, m))
                out.push_back(m);
            if (MobByIndex(kMobIndex, m))
                out.push_back(m);
        }
        auto Info(InfoData& i) -> bool override
        {
            i.loggedIn = true;
            i.zone     = 230; // Southern San d'Oria
            i.weather  = weather;
            i.day      = 0;
            return true;
        }
        auto Party(PartyData& pd) -> bool override
        {
            PartyMemberData me;
            me.key = "p0";
            me.name = "Tester";
            me.id = 0x01000001;
            me.index = 1024;
            me.hpp = me.mpp = 100;
            me.zone = 230;
            pd.members = {me};
            pd.partyLeader[0] = 0x01000001;
            pd.partyCount[0] = 1;
            return true;
        }
        auto Items(ItemsData& out) -> bool override
        {
            out = items;
            return true;
        }
        // One ability on cooldown (seconds) and one spell (1/60 s). Everything else is absent.
        void AbilityRecasts(std::vector<std::pair<int, double>>& out) override { out = {{48, 12.5}}; }
        void SpellRecasts(std::vector<std::pair<int, double>>& out) override { out = {{1, 180.0}}; }
        auto Now(void) -> double override { return now; }
    };

    auto MakeTempDir(void) -> std::string
    {
        char base[MAX_PATH]{};
        ::GetTempPathA(MAX_PATH, base);
        // <temp>\fpui_gearswap_test\gearswap\ : the runtime also creates ..\libs, which then stays in here.
        const std::string root = std::string(base) + "fpui_gearswap_test\\";
        const std::string dir  = root + "gearswap\\";
        ::CreateDirectoryA(root.c_str(), nullptr);
        ::CreateDirectoryA(dir.c_str(), nullptr);
        ::CreateDirectoryA((dir + "data").c_str(), nullptr);
        return dir;
    }

    void WriteFile(const std::string& path, const std::string& text)
    {
        std::ofstream f(path, std::ios::binary | std::ios::trunc);
        f << text;
    }

    // Runs a Lua chunk in a bare state with our pack / bit libraries; returns "" or the error.
    auto RunLua(const char* code) -> std::string
    {
        lua_State* L = luaL_newstate();
        luaL_openlibs(L);
        OpenPack(L);
        lua_pushcfunction(L, OpenBit);
        lua_call(L, 0, 0);
        std::string err;
        if (luaL_dostring(L, code) != 0)
            err = lua_tostring(L, -1) != nullptr ? lua_tostring(L, -1) : "?";
        lua_close(L);
        return err;
    }

    void TestPackAndBit(void)
    {
        const char* code = R"(
            local function eq(a, b, what) if a ~= b then error(what .. ': got ' .. tostring(a) .. ', want ' .. tostring(b), 2) end end
            -- header round trip, as packets.lua builds and reads it
            local h = ('b9b7H'):pack(0x51, 0x12, 0x3456)
            eq(#h, 4, 'header size')
            eq(h:byte(1), 0x51, 'header byte 1'); eq(h:byte(2), 0x24, 'header byte 2')
            local id, size, seq = h:unpack('b9b7H')
            eq(id, 0x51, 'id'); eq(size, 0x12, 'size'); eq(seq, 0x3456, 'sequence')
            -- positions are 1-based; bit offset is 1-based within the byte
            local d = string.char(0x00, 0x34, 0x12, 0xFF, 0x80)
            eq(d:unpack('H', 2), 0x1234, 'H at 2')
            eq(d:unpack('b4', 4, 5), 0xF, 'b4 at byte 4 bit 5')
            eq(d:unpack('q', 5, 8), true, 'boolbit')
            eq(d:unpack('C', 9), nil, 'past the end')
            eq(d:unpack('b4', 0x20000001), nil, 'bit field at a huge position (32-bit wrap)')
            eq(d:unpack('q', 0x7FFFFFFF, 8), nil, 'boolbit at the largest position')
            eq(('I'):pack(0xDEADBEEF):unpack('I'), 0xDEADBEEF, 'I round trip')
            eq(('i'):pack(-2):unpack('i'), -2, 'i round trip')
            eq(('h'):pack(-1):unpack('H'), 0xFFFF, 'h wraps')
            eq(('f'):pack(1.5):unpack('f'), 1.5, 'float')
            eq(('z'):pack('abc'), 'abc\0', 'z pack')
            eq(('abc\0def'):unpack('z'), 'abc', 'z unpack')
            eq(('S5'):pack('ab'), 'ab\0\0\0', 'S pads')
            eq(('ab\0\0\0x'):unpack('S5'), 'ab', 'S cuts at zero')
            eq(#(('A3'):pack('abcdef')), 3, 'A truncates')
            local a, b = ('CC'):pack(1, 2):unpack('C2')
            eq(a, 1, 'C2 first'); eq(b, 2, 'C2 second')
            -- bits then a byte field: the byte starts on the next whole byte
            local x = ('b3C'):pack(5, 0xAB)
            eq(#x, 2, 'b3C size'); eq(x:byte(2), 0xAB, 'b3C aligned')
            -- Windower Lua syntax: method calls on literals (third_party/lua-5.1.5/PATCHES.md)
            eq('%d-%s':format(7, 'x'), '7-x', 'string literal method')
            debug.setmetatable(0, {__index = {char = string.char}})
            eq(0:char():rep(3), string.char(0, 0, 0), 'number literal method')
            eq(function() return 5 end(), 5, 'call a function literal')
            eq({a = 2}.a, 2, 'index a table constructor')
            eq(('ok'):upper(), 'OK', 'stock syntax unchanged')
            local bit = require 'bit'
            eq(bit.band(0xFF00, 0x0FF0), 0x0F00, 'band')
            eq(bit.bor(1, 2, 4), 7, 'bor')
            eq(bit.lshift(1, 31), -2147483648, 'lshift sign')
            eq(bit.rshift(-1, 28), 15, 'rshift')
            eq(bit.tohex(255, 4), '00ff', 'tohex')
        )";
        const std::string err = RunLua(code);
        Check(err.empty(), "pack / bit: " + err);
    }

    // Finding and replacing a set's definition in Lua source (set_source.hpp).
    void TestSetSource(void)
    {
        std::vector<std::string> keys;
        Check(SplitSetPath("sets.midcast['Cure IV']", keys) && keys == std::vector<std::string>{"sets", "midcast", "Cure IV"},
            "SplitSetPath: ['Cure IV']");
        Check(SplitSetPath("sets.precast.WS[\"Rudra's Storm\"]", keys) && keys.size() == 4 && keys[3] == "Rudra's Storm",
            "SplitSetPath: [\"Rudra's Storm\"]");
        Check(SplitSetPath("sets.weapons[3]", keys) && keys.size() == 3 && keys[2] == "3", "SplitSetPath: [3]");
        Check(!SplitSetPath("notsets.x", keys), "SplitSetPath: must start with sets");

        const std::string src =
            "-- sets.precast.FC = {fake} in a comment\n"
            "sets.precast.FC = {\n"
            "    head=\"Walahra Turban\", -- a } in a comment\n"
            "    body=\"Robe }\",\n"
            "}\n"
            "sets.midcast['Cure IV'] = set_combine(sets.precast.FC, {ring1=\"Brass Ring\"}) -- trailing note\n"
            "sets[\"midcast\"][\"Cure IV\"] = {neck=\"x\"}; sets.idle = {}\n"
            "local s = [[ sets.precast.FC = { ]]\n";

        SplitSetPath("sets.precast.FC", keys);
        auto defs = FindSetDefinitions(src, keys);
        Check(defs.size() == 1, "sets.precast.FC: one definition (the comment and the long string don't count)");
        if (defs.size() == 1)
        {
            const std::string text = src.substr(defs[0].begin, defs[0].end - defs[0].begin);
            Check(defs[0].line == 2, "at line 2");
            Check(text.rfind("sets.precast.FC = {", 0) == 0 && text.back() == '}' && text.find("Robe }") != std::string::npos,
                "the whole table, past braces in strings and comments");
        }
        SplitSetPath("sets.midcast['Cure IV']", keys);
        defs = FindSetDefinitions(src, keys);
        Check(defs.size() == 2, "sets.midcast['Cure IV']: written two ways, both found");
        if (defs.size() == 2)
        {
            const std::string a = src.substr(defs[0].begin, defs[0].end - defs[0].begin);
            const std::string b = src.substr(defs[1].begin, defs[1].end - defs[1].begin);
            Check(defs[0].line == 6 && a.back() == ')' && a.find("trailing") == std::string::npos, "set_combine(...) without the comment after it");
            Check(defs[1].line == 7 && b == "sets[\"midcast\"][\"Cure IV\"] = {neck=\"x\"}", "ends at the ';' before the next statement");

            const std::string edited = ReplaceRange(src, defs[1].begin, defs[1].end, "sets[\"midcast\"][\"Cure IV\"] = {neck=\"y\"}");
            Check(edited.find("{neck=\"y\"}; sets.idle = {}") != std::string::npos, "ReplaceRange swaps just that text");
            Check(CheckLuaSyntax(edited, "test.lua").empty(), "the edited source still compiles");
            const std::string broken = ReplaceRange(src, defs[1].begin, defs[1].end, "sets.midcast = {neck=\"y\"");
            Check(!CheckLuaSyntax(broken, "test.lua").empty(), "a broken edit is caught before saving");
        }
        Check(CheckLuaSyntax("x = 'a':upper()", "w.lua").empty(), "Windower syntax ('a':upper()) compiles");

        // Review fixes: a variable index is not a key; backslash-CRLF in a string; #! first line; UTF-8.
        const std::string vars = "sets.engaged[mode] = {head=\"x\"}\nsets.engaged.mode = {head=\"y\"}\n";
        SplitSetPath("sets.engaged.mode", keys);
        defs = FindSetDefinitions(vars, keys);
        Check(defs.size() == 1 && defs[0].line == 2, "sets.engaged[mode] (a variable) isn't taken for sets.engaged.mode");
        const std::string cont = "sets.a = {head=\"one \\\r\ntwo\"}\r\nsets.b = {}\r\n";
        SplitSetPath("sets.a", keys);
        defs = FindSetDefinitions(cont, keys);
        Check(defs.size() == 1 && cont.substr(defs[0].begin, defs[0].end - defs[0].begin).back() == '}',
            "a string continued with backslash-CRLF doesn't swallow the rest of the file");
        Check(CheckLuaSyntax("#!/usr/bin/lua\nx = 1", "s.lua").empty(), "a #! first line is skipped like GearSwap's loadfile");
        Check(IsValidUtf8("Walahra Turban \xE3\x83\xAF") && !IsValidUtf8("Shift-JIS \x83\x8F") && !IsValidUtf8("cut \xE3\x83"),
            "UTF-8 check: valid, Shift-JIS, truncated");
        Check(!IsValidUtf8("emoji \xF0\x9F\x98\x80") && !IsValidUtf8("overlong \xE0\x80\xAF") && !IsValidUtf8("surrogate \xED\xA0\x80"),
            "UTF-8 check: 4-byte, overlong and surrogate text can't go in the text box");

        std::string canon;
        Check(CanonicalSetPath("TP", canon) && canon == "sets.TP", "CanonicalSetPath: TP");
        Check(CanonicalSetPath("  sets.precast.FC ", canon) && canon == "sets.precast.FC", "CanonicalSetPath: strips sets. and spaces");
        Check(!CanonicalSetPath("bad name", canon) && !CanonicalSetPath("a..b", canon) && !CanonicalSetPath("", canon),
            "CanonicalSetPath: rejects spaces, empty pieces and a blank name");

        std::string slots[16];
        slots[0] = "Onion Sword";
        slots[4] = "Rudra's Helm";
        const std::string made = FormatSetAssignment("sets.TP", slots, "    ");
        Check(made.find("    sets.TP = {") == 0 && made.find("main=\"Onion Sword\"") != std::string::npos &&
                  made.find("head=\"Rudra's Helm\"") != std::string::npos && made.find("feet=\"empty\"") != std::string::npos &&
                  made.back() == '\n',
            "FormatSetAssignment: indented table, quotes in names, empty slots");
        Check(CheckLuaSyntax("function get_sets()\n" + made + "end\n", "new.lua").empty(), "FormatSetAssignment compiles inside get_sets");

        const std::string file =
            "function get_sets()\n"
            "    sets.idle = {head=\"x\"}\n"
            "    if true then\n"
            "        sets.mid = {head=\"end\"}\n"
            "    end\n"
            "end\n";
        std::string inserted;
        Check(InsertSetAssignment(file, made, inserted) == 1, "InsertSetAssignment: found get_sets");
        Check(inserted.find("sets.TP = {") != std::string::npos && inserted.find("sets.idle") != std::string::npos, "the new set is in the file");
        const size_t tp = inserted.find("sets.TP");
        const size_t inner = inserted.find("    end\n");
        const size_t outer = inserted.rfind("end");
        Check(tp != std::string::npos && inner != std::string::npos && tp > inner && tp < outer, "inserted before the function end, after the inner end");
        Check(CheckLuaSyntax(inserted, "ins.lua").empty(), "the file still compiles");
        Check(InsertSetAssignment("sets.idle = {}\n", made, inserted) == 0, "no get_sets: caller appends instead");
        Check(InsertSetAssignment("function get_sets()\nsets.a = {\n", made, inserted) == -1, "an unclosed get_sets is not edited");

        const std::string block = "sets.TP = {\n    main=\"empty\",\n    head=\"Cap\",\n}\n";
        std::string worn[16];
        worn[0] = "Onion Sword";
        worn[4] = "Hat";
        worn[5] = "Robe";
        std::string merged;
        Check(MergeEquippedBlock(block, worn, merged), "MergeEquippedBlock: a plain table");
        Check(merged.find("main=\"Onion Sword\"") != std::string::npos && merged.find("head=\"Cap\"") != std::string::npos &&
                  merged.find("body=\"Robe\"") != std::string::npos,
            "empty slots fill, a named piece stays, a missing slot is added");
        Check(CheckLuaSyntax(merged, "m.lua").empty(), "the merged set compiles");
        Check(!MergeEquippedBlock("sets.TP = set_combine(sets.idle, {head=\"Cap\"})\n", worn, merged), "set_combine is left alone");

        // SetSlotInBlock: the Gear Sets grid's click / drag build.
        std::string slotted;
        Check(SetSlotInBlock(block, 4, "Walahra Turban", slotted) && slotted.find("head=\"Walahra Turban\"") != std::string::npos &&
                  slotted.find("Cap") == std::string::npos,
            "SetSlotInBlock replaces a named piece");
        Check(SetSlotInBlock(block, 5, "Robe", slotted) && slotted.find("body=\"Robe\"") != std::string::npos && CheckLuaSyntax(slotted, "s.lua").empty(),
            "SetSlotInBlock adds a missing slot and the set still compiles");
        const std::string augmented = "sets.TP = {head={name=\"Cap\", augments={'STR+1','DEX+2'}}, body=\"Robe\"}\n";
        Check(SetSlotInBlock(augmented, 4, "Hat", slotted) && slotted == "sets.TP = {head=\"Hat\", body=\"Robe\"}\n",
            "SetSlotInBlock replaces an augmented { } entry whole");
        Check(SetSlotInBlock(augmented, 5, "", slotted) && slotted.find("body=empty") != std::string::npos, "an empty name writes empty");
        Check(SetSlotInBlock("sets.x = {ear1=\"A\", ear2=\"B\"}\n", 12, "C", slotted) && slotted == "sets.x = {ear1=\"A\", ear2=\"C\"}\n",
            "ear2 is not mistaken for ear1");
        Check(!SetSlotInBlock("sets.TP = set_combine(sets.idle, {head=\"Cap\"})\n", 4, "Hat", slotted), "SetSlotInBlock leaves set_combine alone");
        Check(SetSlotInBlock("sets.x = {left_ear=\"A\"}\n", 11, "C", slotted) && slotted == "sets.x = {left_ear=\"C\"}\n",
            "an alias (left_ear) is replaced, not joined by ear1");
        Check(SetSlotInBlock("sets.x = {ring1=\"A\", rring=\"B\"}\n", 14, "C", slotted) && slotted == "sets.x = {ring1=\"A\", rring=\"C\"}\n",
            "rring is ring2");
        Check(SetSlotInBlock("sets.x = {head=gear.h}\n", 4, "Hat", slotted) && slotted == "sets.x = {head=\"Hat\"}\n", "a variable value is replaced");

        SplitSetPath("sets.TP", keys);
        const std::string two = "sets.TP = {main=\"x\"}\nsets.other = {head=\"y\"}\n";
        defs = FindSetDefinitions(two, keys);
        Check(defs.size() == 1, "one TP definition");
        if (defs.size() == 1)
        {
            const auto span = StatementSpan(two, defs[0].begin, defs[0].end);
            Check(two.substr(span.first, span.second - span.first) == "sets.TP = {main=\"x\"}\n", "StatementSpan takes the whole line");
        }

        Check(UserFileToLoad("BRD.lua", "Retainer_Brd_Gear.lua") == "BRD.lua",
            "a set in an include reloads the job file, not the include");
        Check(UserFileToLoad("BRD.lua", "BRD.lua") == "BRD.lua", "a set in the loaded file reloads that file");
        Check(UserFileToLoad("", "Retainer_BRD.lua") == "Retainer_BRD.lua", "with nothing loaded, load the file that was written");
    }

    // Windower text colour codes (textfmt.hpp), as Selindrile's Sel-Display writes them.
    void TestTextFormat(void)
    {
        const Argb base{200, 192, 192, 192};
        const auto lines = ParseColoredText("\\cs(255,192,0)Offense: \\cs(255,255,255)Normal\\cr  Idle\nsecond", base);
        Check(lines.size() == 2, "two lines");
        Check(lines.size() == 2 && lines[0].size() == 3, "three coloured segments on line 1");
        if (lines.size() == 2 && lines[0].size() == 3)
        {
            Check(lines[0][0].text == "Offense: " && lines[0][0].color.r == 255 && lines[0][0].color.g == 192 && lines[0][0].color.b == 0,
                "\\cs(255,192,0) switches to yellow");
            Check(lines[0][0].color.a == 200, "the object's alpha is kept");
            Check(lines[0][1].text == "Normal" && lines[0][1].color.g == 255, "second colour");
            Check(lines[0][2].text == "  Idle" && lines[0][2].color.r == 192 && lines[0][2].color.g == 192, "\\cr goes back to the object's colour");
            Check(lines[1].size() == 1 && lines[1][0].text == "second" && lines[1][0].color.r == 192, "colour resets per object, not per line");
        }
        const auto bad = ParseColoredText("a\\cs(1,2b", base);
        Check(bad.size() == 1 && bad[0].size() == 1 && bad[0][0].text == "a\\cs(1,2b", "an unclosed code is kept as text");
        const auto nl = ParseColoredText("\\cs(1,\n2,3)x", base);
        Check(nl.size() == 2, "a code can't swallow a newline");
        const auto distant = ParseColoredText("\\cs( long text with a later )", base);
        Check(distant.size() == 1 && distant[0].size() == 1 && distant[0][0].text == "\\cs( long text with a later )",
            "a ')' far away doesn't make a code");
    }

    // Vana'diel clock (vanatime.hpp) against reference points of the server's arithmetic.
    void TestVanaTime(void)
    {
        constexpr double kEpoch = 1009810800.0; // Vana'diel day 0, Firesday 00:00
        constexpr double kDay   = 86400.0 / 25.0; // one Vana'diel day in real seconds (57.6 min)
        auto t = VanaTimeAt(kEpoch);
        Check(t.weekday == 0 && t.minutes == 0, "epoch: Firesday 00:00");
        // daysmod = (0 + 886*360 + 26) % 84 = 38: waning, round(100 * (1 - 38/42)) = 10%.
        Check(t.moonPct == 10, "epoch: moon 10% (daysmod 38)");
        t = VanaTimeAt(kEpoch + kDay);
        Check(t.weekday == 1 && t.minutes == 0, "one Vana'diel day later: Earthsday 00:00");
        t = VanaTimeAt(kEpoch + 7 * kDay + 2.4 * 90); // 2.4 real seconds per Vana'diel minute
        Check(t.weekday == 7 && t.minutes == 90, "day 7 + 216 s: Darksday 01:30");
        t = VanaTimeAt(kEpoch + 8 * kDay);
        Check(t.weekday == 0, "the week wraps to Firesday");
        // daysmod 42 (new moon, 0%) is 4 days after the epoch; daysmod 0 (full, 100%) is 46 days after.
        t = VanaTimeAt(kEpoch + 4 * kDay + 1);
        Check(t.moonPct == 0 && t.moonPhase == 0, "4 days later: new moon, 0%");
        t = VanaTimeAt(kEpoch + 46 * kDay + 1);
        Check(t.moonPct == 100 && t.moonPhase == 6, "46 days later: full moon, 100%");
        t = VanaTimeAt(kEpoch + 25 * kDay + 1); // daysmod 63: waxing, 50%
        Check(t.moonPct == 50 && t.moonPhase == 3, "daysmod 63: 50%, first quarter");
        t = VanaTimeAt(kEpoch + 67 * kDay + 1); // daysmod 21: waning, 50%
        Check(t.moonPct == 50 && t.moonPhase == 9, "daysmod 21: 50%, last quarter");
    }

    void TestHelpers(void)
    {
        Check(WildcardMatch("Cure IV", "cure*"), "wc_match prefix");
        Check(!WildcardMatch("Cure IV", "cura*"), "wc_match mismatch");
        Check(WildcardMatch("abc", "a?c"), "wc_match ?");
        const auto parts = SplitCommands(R"(@wait 1.5; input /ma "Cure; IV" <me>;gs c x)");
        Check(parts.size() == 3 && parts[1] == R"(input /ma "Cure; IV" <me>)", "SplitCommands keeps quoted ;");
        const auto words = SplitWords(R"(lua i gearswap fn "two words")");
        Check(words.size() == 5 && words[4] == "two words", "SplitWords quotes");
    }

    void TestGearSwap(void)
    {
        const std::string windower = std::string(FARPLANE_SOURCE_DIR) + "\\assets\\gearswap\\";
        const std::string addon    = MakeTempDir();
        WriteFile(addon + "data\\Tester_WHM.lua", R"(
-- The shape Mote / Sel mode tables store (Sel-Modes.lua): _track plus the option fields.
state = {
    OffenseMode = {
        _track = {_class = 'mode', _type = 'list', _current = 2, _description = 'Offense Mode'},
        'Normal', 'Acc',
    },
    AutoFood = {
        _track = {_class = 'mode', _type = 'boolean', _current = false, _description = 'Auto Food'},
    },
    CombatWeapon = {
        _track = {_class = 'mode', _type = 'string', _current = 'string', _description = 'Combat Weapon'},
        string = 'Dagger',
    },
    NotAMode = 'hello',
}
function get_sets()
    sets.idle = {main="Maple Wand", head="Healer's Cap", left_ring="Brass Ring", right_ring="Brass Ring"}
    sets.hat = {head="Walahra Turban"}
    sets.bad = {body="Leather Vest"}
    -- Shapes the Gear Sets window has to read (Runtime::ReadSets).
    sets.precast = {}
    sets.precast.FC = {head="Walahra Turban"}
    sets.midcast = {}
    sets.midcast['Cure'] = {head={name="Healer's Cap", augments={'MND+1'}}, ring1="Brass Ring"}
    sets.midcast['Cure IV'] = {head="Healer's Cap"}
    sets.alias = sets.hat
    sets.precast.WS = {}
    sets.precast.WS["Rudra's Storm"] = {head="Healer's Cap", learring="Brass Ring", neck=empty}
    sets.weird = {}
    sets.weird['a"b\'c]'] = {head="Walahra Turban"}
    sets.loop = {lear="Brass Ring"}
    sets.loop.again = sets.loop
end
-- Phase 2: actions. Precast Walahra (wardrobe), midcast Healer's Cap (inventory), aftercast Walahra.
function precast(spell) if spell.english == 'Cure' then equip(sets.hat) end end
function midcast(spell) if spell.english == 'Cure' then equip({head="Healer's Cap"}) end end
function aftercast(spell) gearswap.fp_after = spell.english equip(sets.hat) end
function fp_fail() error('deep-fail') end
function self_command(cmd)
    local g = gearswap -- GearSwap's own globals (user_env.gearswap)
    if cmd == 'ping' then send_command('input /echo pong') end
    if cmd == 'later' then coroutine.schedule(function() send_command('input /echo later') end, 2) end
    if cmd == 'nap' then coroutine.sleep(1) send_command('input /echo awake') end
    -- review fixes (regression tests)
    if cmd:sub(1, 5) == 'many ' then g.fp_many = select(2, cmd:gsub('%S+', '')) end
    if cmd == 'loop' then
        g.fp_loops = (g.fp_loops or 0) + 1
        if not g.fp_stop then send_command('gs c loop') end
    end
    if cmd == 'stoploop' then g.fp_stop = true end
    if cmd == 'unregtest' then
        local w, idb = g.windower, nil
        w.register_event('status change', function() w.unregister_event(idb) end)
        idb = w.register_event('status change', function() g.fp_b = true end)
    end
    if cmd == 'multitest' then
        local w = g.windower
        local id = w.register_event('status change', 'login', function() g.fp_multi = true end)
        w.unregister_event(id)
    end
    if cmd == 'deep' then
        local function r(n) if n == 0 then return 0 end local ok, v = pcall(r, n - 1) return ok and v + 1 or -1 end
        -- 150 levels: past our 60 coroutine levels, inside stock Lua's 200 C-call limit -> 150.
        -- 5000 levels: stock Lua stops it partway with a clean "C stack overflow" error, no crash.
        g.fp_deep = r(150) .. '/' .. tostring(r(5000) < 5000)
    end
    if cmd == 'xp' then
        local ok, tb = g.xpcall(fp_fail, function(e) return debug.traceback(e) end) -- xpcall isn't in user_env
        -- fp_fail's frame shows as "in function <...Tester_WHM.lua:N>" only if the traceback
        -- describes the coroutine that failed (tail calls lose the name, so match the line).
        local where = 'Tester_WHM.lua:' .. debug.getinfo(fp_fail, 'S').linedefined .. '>'
        g.fp_xp = (not ok) and tb:find('deep-fail', 1, true) ~= nil and tb:find(where, 1, true) ~= nil
    end
    if cmd == 'nodebug' then
        g.windower.register_event('status change', function() error('boom-no-debug') end)
        g.fp_debug, g.debug = g.debug, nil
    end
    if cmd == 'restoredebug' then g.debug = g.fp_debug end
    if cmd == 'texttest' then
        g.fp_box = texts.new()
        g.fp_box:pos(10, 20)
        g.fp_box:size(14)
        g.fp_box:bg_alpha(128)
        g.fp_box:append('\\cs(255,192,0)Offense: \\cs(255,255,255)Normal')
        g.fp_box:show()
    end
    if cmd == 'textwild' then
        g.windower.text.set_font_size(g.fp_box._name, 100000)
        g.windower.text.set_location(g.fp_box._name, 0/0, 1/0)
        g.windower.text.set_color(g.fp_box._name, 0/0, 300, -5, 0/0)
    end
    if cmd == 'texthide' then g.fp_box:hide() end
    if cmd == 'textgone' then g.fp_box:destroy() end
    if cmd == 'wx' then send_command('input /echo ' .. tostring(g.windower.ffxi.get_info().weather)) end
    if cmd == 'custom' then equip({head="Healer's Cap"}) end
    if cmd == 'recast' then
        local ffxi = g.windower.ffxi
        local a, s = ffxi.get_ability_recasts(), ffxi.get_spell_recasts()
        local function cell(v)
            if v == nil then return 'nil' end
            return string.format('%.1f', v)
        end
        -- A missing ability is nil, so a bare compare errors. A missing spell is 0, so it does not.
        local okMiss = pcall(function() return a[99] > 0 end)
        local okSpell, spellHot = pcall(function() return s[2] > 0 end)
        send_command('input /echo ' .. cell(a[48]) .. ' ' .. cell(a[99]) .. ' ' .. cell(s[1]) .. ' ' .. cell(s[2])
            .. ' ' .. tostring(okMiss) .. ' ' .. tostring(okSpell) .. ' ' .. tostring(spellHot))
    end
    if cmd == 'report' then
        send_command('input /echo ' .. table.concat({tostring(g.fp_loops), tostring(g.fp_many), tostring(g.fp_b),
            tostring(g.fp_multi), tostring(g.fp_deep), tostring(g.fp_xp)}, ' '))
    end
end
)");

        FakeBackend be;
        Runtime rt(be, windower, addon);
        const bool started = rt.Start();
        Check(started, "GearSwap loads: " + rt.LastError());
        if (!started)
            return;
        Check(rt.Running(), "runtime running after load");

        // The 'load' event loads Tester_WHM.lua (player name + job).
        bool loadedMsg = false;
        for (const auto& c : be.chat)
            loadedMsg = loadedMsg || c.find("Tester_WHM.lua") != std::string::npos;
        Check(loadedMsg, "user file Tester_WHM.lua reported as loaded");

        // Four pieces -> one 0x051 equipset packet.
        be.outgoing.clear();
        rt.AddonCommand({"equip", "sets.idle"});
        Check(be.outgoing.size() == 1 && be.outgoing[0].first == 0x51, "sets.idle sends one 0x051");
        {
            const auto gear = rt.ReadGearStatus();
            Check(gear.file == "Tester_WHM.lua", "loaded file: " + gear.file);
            Check(gear.equipped && gear.set == "sets.idle", "current set after /gs equip sets.idle: " + gear.set);
            auto hasMode = [&](const char* label, const char* value) {
                for (const auto& m : gear.modes)
                    if (m.label == label && m.value == value)
                        return true;
                return false;
            };
            Check(gear.modes.size() == 3 && hasMode("Offense Mode", "Acc") && hasMode("Auto Food", "off") && hasMode("Combat Weapon", "Dagger"),
                "state modes: list, boolean, and string; a plain field is not a mode");
        }
        if (be.outgoing.size() == 1 && be.outgoing[0].first == 0x51)
        {
            const std::string& p = be.outgoing[0].second;
            Check(p.size() == 0x48, "0x051 is 0x48 bytes");
            Check(static_cast<uint8_t>(p[4]) == 4, "0x051 count = 4");
            // Each entry: inventory slot, equipment slot, bag, 0. Order follows GearSwap's priorities.
            std::vector<int> seen(16, -1);
            for (int i = 0; i < 4; ++i)
            {
                const uint8_t inv = static_cast<uint8_t>(p[8 + i * 4]), slot = static_cast<uint8_t>(p[9 + i * 4]), bag = static_cast<uint8_t>(p[10 + i * 4]);
                Check(bag == 0, "0x051 entry from inventory");
                if (slot < 16)
                    seen[slot] = inv;
            }
            Check(seen[0] == 1, "main = Maple Wand (inventory slot 1)");
            Check(seen[4] == 2, "head = Healer's Cap (slot 2)");
            Check((seen[13] == 3 && seen[14] == 4) || (seen[13] == 4 && seen[14] == 3), "rings = both Brass Rings (slots 3, 4)");
            if (failures != 0)
                std::printf("  0x051: %s\n", Hex(p).c_str());
        }

        // One piece from the wardrobe -> one 0x050.
        be.outgoing.clear();
        rt.AddonCommand({"equip", "sets.hat"});
        Check(be.outgoing.size() == 1 && be.outgoing[0].first == 0x50, "sets.hat sends one 0x050");
        if (be.outgoing.size() == 1)
        {
            const std::string& p = be.outgoing[0].second;
            Check(p.size() == 8 && static_cast<uint8_t>(p[4]) == 10 && static_cast<uint8_t>(p[5]) == 4 && static_cast<uint8_t>(p[6]) == 8,
                "0x050 = wardrobe slot 10 to head: " + Hex(p));
        }

        // Gear the job can't wear is skipped.
        be.outgoing.clear();
        rt.AddonCommand({"equip", "sets.bad"});
        Check(be.outgoing.empty(), "Leather Vest (not WHM) is not equipped");

        // Disabled slot: nothing goes out for it.
        rt.AddonCommand({"disable", "head"});
        be.outgoing.clear();
        rt.AddonCommand({"equip", "sets.hat"});
        Check(be.outgoing.empty(), "disabled head slot is not swapped");
        rt.AddonCommand({"enable", "head"});

        // self_command via /gs c, and the console's input command. send_command is queued like on
        // Windower: it runs on the next Tick.
        be.commands.clear();
        rt.AddonCommand({"c", "ping"});
        Check(be.commands.empty(), "send_command waits for the next frame");
        rt.Tick();
        Check(be.commands.size() == 1 && be.commands[0] == "/echo pong", "gs c ping -> input /echo pong");

        // Ability recasts are seconds and nil when the id is not in a slot. Spell recasts stay 1/60 s
        // and read 0 when the id is missing, so a compare with no nil check still runs.
        be.commands.clear();
        rt.AddonCommand({"c", "recast"});
        rt.Tick();
        const std::string recastEcho = be.commands.size() == 1 ? be.commands[0] : "(no echo)";
        Check(recastEcho == "/echo 12.5 nil 180.0 0.0 false true false", "ability/spell recast units: " + recastEcho);

        // wait: the rest of the line runs later.
        be.commands.clear();
        rt.Console("wait 1.5;input /echo one;input /echo two");
        rt.Tick();
        Check(be.commands.empty(), "wait holds the commands");
        be.now += 2.0;
        rt.Tick();
        Check(be.commands.size() == 2 && be.commands[0] == "/echo one" && be.commands[1] == "/echo two", "wait releases them in order");

        // coroutine.schedule and coroutine.sleep inside a user function.
        be.commands.clear();
        rt.AddonCommand({"c", "later"});
        rt.AddonCommand({"c", "nap"});
        Check(be.commands.empty(), "scheduled / sleeping code has not run yet");
        be.now += 1.2;
        rt.Tick(); // wakes the sleeper, which queues its command
        rt.Tick(); // runs it
        Check(be.commands.size() == 1 && be.commands[0] == "/echo awake", "coroutine.sleep resumes after 1 s");
        be.now += 1.0;
        rt.Tick();
        rt.Tick();
        Check(be.commands.size() == 2 && be.commands[1] == "/echo later", "coroutine.schedule runs after 2 s");

        // lua invoke calls a GearSwap global; the console's gs command reaches the addon.
        const size_t missingBefore = rt.Missing().size();
        rt.Console("lua i gearswap refresh_globals");
        Check(rt.Missing().size() == missingBefore, "lua invoke gearswap refresh_globals found the function");
        be.commands.clear();
        rt.Console("gs c ping");
        rt.Tick();
        Check(be.commands.size() == 1 && be.commands[0] == "/echo pong", "console gs c ping");

        // Review fixes. Values come back through `/gs c report` -> /echo "loops many b multi deep xp".
        auto report = [&]() -> std::vector<std::string> {
            be.commands.clear();
            rt.AddonCommand({"c", "report"});
            rt.Tick();
            return be.commands.empty() ? std::vector<std::string>{} : SplitWords(be.commands.back());
        };

        // 1. A /gs line with far more words than a coroutine's stack holds: cut to 200, no crash.
        {
            std::vector<std::string> words{"c", "many"};
            for (int i = 0; i < 1000; ++i)
                words.push_back("w" + std::to_string(i));
            rt.AddonCommand(words);
            const auto r = report();
            Check(r.size() == 7 && r[2] == "199", "1000-word /gs c is cut to 200 arguments and still runs");
        }

        // 2. A file that sends itself `gs c loop` runs once per frame instead of recursing.
        {
            rt.AddonCommand({"c", "loop"});
            for (int i = 0; i < 5; ++i)
                rt.Tick();
            const auto r = report();
            Check(r.size() == 7 && r[1] == "6", "self-sending command repeats once per Tick (6 after 5 Ticks)");
            rt.AddonCommand({"c", "stoploop"});
            rt.Tick();
            rt.Tick();
        }

        // 3 / 4c. A handler unregisters a later one mid-event; a multi-name registration is removed
        // from every name. Both are checked on the next status change.
        rt.AddonCommand({"c", "unregtest"});
        rt.AddonCommand({"c", "multitest"});

        // 4e. Deep pcall recursion ends normally (past 60 levels pcall is the stock one).
        rt.AddonCommand({"c", "deep"});
        // 4f. An xpcall handler's debug.traceback() describes the function that failed.
        rt.AddonCommand({"c", "xp"});

        // Status change event reaches GearSwap without errors.
        const uint32_t errorsBefore = rt.GetStats().errors;
        be.status = 1; // engaged
        rt.Tick();
        Check(rt.GetStats().errors == errorsBefore, "status change handled without errors");
        {
            const auto r = report();
            Check(r.size() == 7 && r[3] == "nil", "handler unregistered mid-event is not called");
            Check(r.size() == 7 && r[4] == "nil", "unregister_event removes every name of a multi-name registration");
            const std::string got = be.commands.empty() ? std::string("(no report)") : be.commands.back();
            Check(r.size() == 7 && r[5] == "150/true", "150 nested pcalls return; 5000 stop with an error, no crash: " + got);
            Check(r.size() == 7 && r[6] == "true", "xpcall handler traceback shows the failing function: " + got);
        }

        // 4b. An error while `debug` is gone: reported, no panic, runtime keeps running.
        {
            rt.AddonCommand({"c", "nodebug"});
            const uint32_t before = rt.GetStats().errors;
            be.status = 0;
            rt.Tick();
            Check(rt.GetStats().errors > before, "error with debug removed is reported");
            Check(rt.Running(), "runtime still running after it");
            rt.AddonCommand({"c", "restoredebug"});
            be.status = 1;
            rt.Tick();
            be.status = 0;
            rt.Tick();
        }

        // ---- Phase 2: an action typed or sent by a macro goes through 'outgoing text'. ----
        // Ashita reports our own injected packets back as outgoing packets (injected = true); the test
        // replays them the same way. GearSwap ignores injected equips there (it records its own in
        // equip_piece), so this only checks that seeing them changes nothing.
        auto replay = [&]() {
            const auto sent = be.outgoing;
            for (const auto& [id, data] : sent)
                rt.OutgoingChunk(id, reinterpret_cast<const uint8_t*>(data.data()), static_cast<uint32_t>(data.size()), true, false);
        };
        auto dump = [&]() {
            std::string s;
            for (const auto& [id, data] : be.outgoing)
                s += "  " + std::to_string(id) + ": " + Hex(data) + "\n";
            return s;
        };
        auto u16 = [](const std::string& p, size_t at) { return static_cast<uint32_t>(static_cast<uint8_t>(p[at]) | (static_cast<uint8_t>(p[at + 1]) << 8)); };
        auto u32 = [&](const std::string& p, size_t at) { return u16(p, at) | (u16(p, at + 2) << 16); };

        // Not an action: passes untouched.
        {
            std::string rep;
            Check(rt.OutgoingText("/echo hello", rep) == Runtime::TextResult::Pass, "/echo passes through GearSwap");
        }

        // Cure on yourself: precast head, the action packet, midcast head - in that order.
        {
            be.status = 0;
            rt.Tick();
            // Start from the idle set (Healer's Cap on), as GearSwap sees it, so precast has to swap.
            be.outgoing.clear();
            rt.AddonCommand({"equip", "sets.idle"});
            replay();
            be.outgoing.clear();
            std::string rep;
            const auto r = rt.OutgoingText("/ma \"Cure\" <me>", rep);
            Check(r == Runtime::TextResult::Block, "/ma \"Cure\" <me> is blocked (GearSwap sends the action itself)");
            const bool shape = be.outgoing.size() == 3 && be.outgoing[0].first == 0x50 && be.outgoing[1].first == 0x1A && be.outgoing[2].first == 0x50;
            Check(shape, "Cure: 0x050 precast, 0x01A action, 0x050 midcast\n" + dump());
            if (shape)
            {
                const std::string& pre = be.outgoing[0].second;
                const std::string& act = be.outgoing[1].second;
                const std::string& mid = be.outgoing[2].second;
                Check(static_cast<uint8_t>(pre[4]) == 10 && static_cast<uint8_t>(pre[5]) == 4 && static_cast<uint8_t>(pre[6]) == 8, "precast: Walahra (wardrobe 10) to head");
                Check(u32(act, 4) == 0x01000001 && u16(act, 8) == 1024, "action targets you (id, index)");
                Check(u16(act, 10) == 3 && u16(act, 12) == kCure, "action is magic (category 3), spell 1 (Cure)");
                Check(static_cast<uint8_t>(mid[4]) == 2 && static_cast<uint8_t>(mid[5]) == 4 && static_cast<uint8_t>(mid[6]) == 0, "midcast: Healer's Cap (inventory 2) to head");
            }
            replay();

            // The game reports the finished cast: aftercast puts the hat back on.
            be.outgoing.clear();
            const std::string fin = ActionPacket(0x01000001, 4, kCure, 0x01000001, 7);
            rt.IncomingChunk(0x028, reinterpret_cast<const uint8_t*>(fin.data()), static_cast<uint32_t>(fin.size()), false, false);
            Check(be.outgoing.size() == 1 && be.outgoing[0].first == 0x50 && static_cast<uint8_t>(be.outgoing[0].second[4]) == 10,
                "Cure finished (0x028): aftercast equips Walahra\n" + dump());
            replay();
        }

        // Dia on the monster you target: one action packet aimed at it, no gear for this spell.
        {
            be.outgoing.clear();
            std::string rep;
            const auto r = rt.OutgoingText("/ma \"Dia\" <t>", rep);
            Check(r == Runtime::TextResult::Block, "/ma \"Dia\" <t> is blocked");
            const std::string* act = nullptr;
            for (const auto& [id, data] : be.outgoing)
                if (id == 0x1A)
                    act = &data;
            Check(act != nullptr && u32(*act, 4) == kMobId && u16(*act, 8) == kMobIndex && u16(*act, 12) == kDia,
                "Dia: action packet aimed at the monster (id, index, spell 23)\n" + dump());
        }

        // A target given as a server id (macros, and how subtarget casts are replayed) needs
        // get_info().target_arrow: without it GearSwap errors in initialize_arrow_offset.
        {
            const std::string dia = ActionPacket(0x01000001, 4, kDia, kMobId, 2);
            rt.IncomingChunk(0x028, reinterpret_cast<const uint8_t*>(dia.data()), static_cast<uint32_t>(dia.size()), false, false);
            const uint32_t errs = rt.GetStats().errors;
            std::string rep;
            Check(rt.OutgoingText("/ma \"Dia\" " + std::to_string(kMobId), rep) == Runtime::TextResult::Block,
                "/ma \"Dia\" <server id> is handled by GearSwap");
            Check(rt.GetStats().errors == errs, "numeric target: no error (target_arrow provided)");
        }

        // ---- Phase 2 review fixes: the command gate (command_gate.hpp). ----
        Check(CommandGate::IsSubtargetCommand("/ma \"Cure\" <stpc>") && !CommandGate::IsSubtargetCommand("/ma \"Cure\" <t>") &&
                  !CommandGate::IsSubtargetCommand("/check <st>"),
            "IsSubtargetCommand: action commands aimed at <st...> only");
        Check(CommandGate::WithTarget("/ma \"Cure\" <st>", "16777217") == "/ma \"Cure\" 16777217", "WithTarget swaps the last word");
        {
            CommandGate gate(rt, be);
            double now = 5000.0;
            // Finish the Dia cast from above, so GearSwap isn't still mid-action.
            {
                const std::string dia = ActionPacket(0x01000001, 4, kDia, kMobId, 2);
                rt.IncomingChunk(0x028, reinterpret_cast<const uint8_t*>(dia.data()), static_cast<uint32_t>(dia.size()), false, false);
            }

            // A subtarget cast: the command passes, then the game's own 0x01A for the picked target is
            // held back and GearSwap runs it (its own 0x01A + midcast) instead.
            be.outgoing.clear();
            Check(!gate.Command("/ma \"Cure\" <stpc>", now), "<stpc> command passes to the game (it shows the cursor)");
            Check(be.outgoing.empty(), "nothing sent before a target is picked");
            std::string game(28, '\0');
            game[0] = 0x1A;
            game[1] = 0x07;
            const uint32_t me = 0x01000001;
            std::memcpy(&game[4], &me, 4);
            game[8] = static_cast<char>(1024 & 0xFF), game[9] = static_cast<char>(1024 >> 8);
            game[10] = 3, game[12] = static_cast<char>(kCure);
            // An attack (category 2) sent while the Cure subtarget is pending is not taken over.
            {
                std::string attack = game;
                attack[10] = 2, attack[12] = 0;
                Check(!gate.Packet(0x1A, reinterpret_cast<const uint8_t*>(attack.data()), static_cast<uint32_t>(attack.size()), false, now + 0.5),
                    "an attack while a <st> Cure is pending passes untouched");
                Check(be.outgoing.empty(), "and GearSwap sent nothing for it");
            }
            const bool held = gate.Packet(0x1A, reinterpret_cast<const uint8_t*>(game.data()), static_cast<uint32_t>(game.size()), false, now + 1);
            Check(held, "the game's own action for the picked target is held back");
            bool ours = false, midcast = false;
            for (const auto& [id, data] : be.outgoing)
            {
                ours    = ours || (id == 0x1A && u32(data, 4) == me && u16(data, 12) == kCure);
                midcast = midcast || (id == 0x50 && static_cast<uint8_t>(data[4]) == 2);
            }
            Check(ours && midcast, "GearSwap sends its own Cure at the picked target, with midcast gear\n" + dump());
            Check(gate.LastSubtarget() == 1024, "<lastst> remembers the picked target");
            replay();
            const std::string fin = ActionPacket(me, 4, kCure, me, 7);
            rt.IncomingChunk(0x028, reinterpret_cast<const uint8_t*>(fin.data()), static_cast<uint32_t>(fin.size()), false, false);

            // A cancelled subtarget must not make the next action skip its swaps (GearSwap's st_flag).
            Check(!gate.Command("/ma \"Cure\" <st>", now + 2), "<st> command passes");
            be.outgoing.clear();
            Check(gate.Command("/ma \"Cure\" <me>", now + 3), "next cast after a cancelled <st> is handled by GearSwap");
            bool action = false;
            for (const auto& [id, data] : be.outgoing)
                action = action || id == 0x1A;
            Check(action, "and GearSwap sends its action");
            rt.IncomingChunk(0x028, reinterpret_cast<const uint8_t*>(fin.data()), static_cast<uint32_t>(fin.size()), false, false);

            // A <st> line GearSwap passes without waiting for a pick (unknown spell: st_flag not set)
            // leaves nothing pending: the next magic 0x01A from the game is not held or replayed.
            Check(!gate.Command("/ma \"Notaspell\" <st>", now + 4), "<st> with an unknown spell passes");
            {
                const uint32_t seen = rt.GetStats().events;
                be.outgoing.clear();
                Check(!gate.Packet(0x1A, reinterpret_cast<const uint8_t*>(game.data()), static_cast<uint32_t>(game.size()), false, now + 4.5),
                    "the next magic action isn't held when GearSwap wasn't waiting");
                Check(rt.GetStats().events == seen && be.outgoing.empty(), "and nothing was replayed through GearSwap");
            }
            Check(!CommandGate::IsSubtargetCommand("/item \"Potion\" <st>"), "/item <st> isn't handled (items aren't 0x01A)");

            // A target GearSwap can't resolve: it rewrites the command; the rewrite is let through once
            // when it comes back, and forgotten after 2 s.
            be.commands.clear();
            Check(gate.Command("/ma \"Cure\" <bt>", now + 10), "unresolvable <bt> is rewritten (original blocked)");
            const std::string rewritten = be.commands.empty() ? std::string() : be.commands.back();
            Check(!rewritten.empty(), "the rewrite is re-sent");
            Check(!gate.Command(rewritten, now + 10.5), "the re-sent rewrite passes to the game");
            // After 2 s the pass is forgotten: the same text goes through GearSwap again (which returns
            // its own rewrite unchanged, so it passes - no loop).
            const uint32_t seen = rt.GetStats().events;
            Check(!gate.Command(rewritten, now + 15), "a matching command after 2 s passes");
            Check(rt.GetStats().events > seen, "and went through GearSwap, not the stale pass");
            Check(be.commands.size() == 1, "nothing re-sent a second time");

            // Packets GearSwap doesn't read don't run Lua.
            const uint32_t before = rt.GetStats().events;
            const std::string other(8, '\0');
            rt.OutgoingChunk(0x015, reinterpret_cast<const uint8_t*>(other.data()), 8, false, false);
            Check(rt.GetStats().events == before, "outgoing 0x015 (not read by GearSwap) skips Lua");
            rt.OutgoingChunk(0x050, reinterpret_cast<const uint8_t*>(other.data()), 8, false, false);
            Check(rt.GetStats().events == before + 1, "outgoing 0x050 still reaches GearSwap");
        }

        // ---- Gear Sets window: reading the live sets table (Runtime::ReadSets). ----
        {
            std::vector<Runtime::GearSet> sets;
            Check(rt.ReadSets(sets), "ReadSets finds the loaded file's sets");
            auto find = [&](const std::string& p) -> const Runtime::GearSet* {
                for (const auto& s : sets)
                    if (s.path == p)
                        return &s;
                return nullptr;
            };
            const auto* idle = find("sets.idle");
            Check(idle != nullptr && idle->items[0] == "Maple Wand" && idle->items[4] == "Healer's Cap" && idle->items[13] == "Brass Ring",
                "sets.idle: main, head, left ring by slot");
            Check(find("sets.precast.FC") != nullptr && find("sets.precast.FC")->items[4] == "Walahra Turban", "nested sets.precast.FC");
            Check(find("sets.precast") == nullptr, "an empty group is not listed as a set");
            const auto* cure = find("sets.midcast.Cure");
            Check(cure != nullptr && cure->items[4] == "Healer's Cap" && cure->items[13] == "Brass Ring",
                "sets.midcast.Cure: item given as {name=...}, ring1 alias");
            Check(find("sets.midcast['Cure IV']") != nullptr, "a name with a space is written sets.midcast['Cure IV']");
            const auto* rudra = find("sets.precast.WS[\"Rudra's Storm\"]");
            Check(rudra != nullptr && rudra->equippable, "a name with an apostrophe is written with double quotes");
            Check(rudra != nullptr && rudra->items[11] == "Brass Ring", "learring alias");
            Check(rudra != nullptr && rudra->items[9].empty(), "neck=empty is a blank slot, not an item called 'empty'");
            bool weirdOk = true;
            for (const auto& s : sets)
                if (s.path.rfind("sets.weird[", 0) == 0)
                    weirdOk = !s.equippable;
            Check(weirdOk, "a name with both quote kinds and ']' is listed but marked not equippable");
            Check(find("sets.alias") != nullptr && find("sets.alias")->items[4] == "Walahra Turban", "an alias of another set is listed too");
            Check(find("sets.loop") != nullptr && find("sets.loop")->items[11] == "Brass Ring" && find("sets.loop.again") == nullptr,
                "a set inside itself is read once (no endless loop)");
            bool sorted = true;
            for (size_t i = 1; i < sets.size(); ++i)
                sorted = sorted && sets[i - 1].path < sets[i].path;
            Check(sorted, "sets come back sorted by path");
            // The window equips with the path as listed.
            rt.AddonCommand({"equip", "sets.hat"}); // wear Walahra first, so the Healer's Cap set has to swap
            be.outgoing.clear();
            be.chat.clear();
            rt.AddonCommand({"equip", "sets.midcast['Cure IV']"});
            bool missing = false;
            for (const auto& c : be.chat)
                missing = missing || c.find("does not exist") != std::string::npos;
            Check(!missing, "/gs equip sets.midcast['Cure IV'] (bracketed path) finds the set");
            Check(!be.outgoing.empty(), "and equips it");
            // The apostrophe path as the window would send it.
            rt.AddonCommand({"equip", "sets.hat"});
            be.outgoing.clear();
            be.chat.clear();
            const uint32_t errs = rt.GetStats().errors;
            rt.AddonCommand({"equip", "sets.precast.WS[\"Rudra's Storm\"]"});
            missing = false;
            for (const auto& c : be.chat)
                missing = missing || c.find("does not exist") != std::string::npos;
            Check(!missing && rt.GetStats().errors == errs && !be.outgoing.empty(), "/gs equip sets.precast.WS[\"Rudra's Storm\"] equips");
        }

        // ---- Phase 3: on-screen text (Windower texts lib -> windower.text -> Runtime::Texts). ----
        {
            const size_t before = rt.Texts().size();
            rt.AddonCommand({"c", "texttest"});
            const auto& ts = rt.Texts();
            Check(ts.size() == before + 1, "texts.new() creates one text object");
            if (ts.size() == before + 1)
            {
                const auto& t = ts.back();
                Check(t.visible && t.x == 10 && t.y == 20 && t.size == 14, "shown at 10,20, size 14");
                Check(t.bg.a == 128, "background alpha 128");
                Check(t.text.find("Offense: ") != std::string::npos && t.text.find("\\cs(255,192,0)") != std::string::npos,
                    "text kept with its colour codes: " + t.text);
                rt.SetTextExtent(t.name, 120, 18);
            }
            // Numbers from a file are clamped / NaN-checked before they reach ImGui.
            rt.AddonCommand({"c", "textwild"});
            if (!rt.Texts().empty())
            {
                const auto& w = rt.Texts().back();
                Check(w.size == 72, "font size clamped to 72 pt");
                Check(w.x == 0 && w.y == 0, "NaN / infinite position falls back to 0");
                Check(w.color.a == 255 && w.color.r == 255 && w.color.g == 0 && w.color.b == 255, "colour bytes: NaN -> 255, 300 -> 255, -5 -> 0");
            }
            rt.AddonCommand({"c", "texthide"});
            Check(!rt.Texts().empty() && !rt.Texts().back().visible, ":hide() hides it");
            rt.AddonCommand({"c", "textgone"});
            Check(rt.Texts().size() == before, ":destroy() deletes it");
        }

        // ---- Phase 3: weather. Unknown weather is left out of get_info, so GearSwap keeps the value
        // it read from the zone-in packet instead of being reset to clear on every refresh. ----
        {
            be.commands.clear();
            be.weather = 4; // sunshine
            rt.AddonCommand({"c", "wx"});
            rt.Tick();
            Check(!be.commands.empty() && be.commands.back() == "/echo 4", "known weather is reported (4)");
            be.weather = -1;
            rt.AddonCommand({"c", "wx"});
            rt.Tick();
            Check(!be.commands.empty() && be.commands.back() == "/echo nil", "unknown weather leaves the field out");
            be.weather = 0;
        }

        // ---- Phase 3: Windower key binds (binds.hpp), with lines from a Selindrile file. ----
        {
            be.binds.clear();
            auto find = [&](uint32_t dik) -> const KeyBind* {
                for (const auto& b : be.binds)
                    if (b.dik == dik)
                        return &b;
                return nullptr;
            };
            rt.Console("bind !@^f7 gs c toggle AutoWSMode");
            const KeyBind* f7 = find(0x41);
            Check(f7 != nullptr && f7->alt && f7->win && f7->ctrl && !f7->shift && f7->command == "gs c toggle AutoWSMode",
                "bind !@^f7: Alt+Win+Ctrl+F7 runs 'gs c toggle AutoWSMode'");
            rt.Console("bind ^\\\\ input /ma \"Protectra V\" <me>"); // the backslash key, written escaped
            const KeyBind* bs = find(0x2B);
            Check(bs != nullptr && bs->ctrl && bs->command == "input /ma \"Protectra V\" <me>", "bind ^\\\\: Ctrl+backslash keeps the quoted command");
            rt.Console("bind @` gs c cycle ElementalMode");
            Check(find(0x29) != nullptr && find(0x29)->win, "bind @`: Win+grave");
            rt.Console("bind %f9 gs c cycle OffenseMode");
            Check(find(0x43) != nullptr && find(0x43)->inputClosed && !find(0x43)->ctrl, "bind %f9: F9 only while the chat line is closed");
            rt.Console("bind ^@!backspace gs c buffup");
            Check(find(0x0E) != nullptr && find(0x0E)->ctrl && find(0x0E)->win && find(0x0E)->alt, "bind ^@!backspace");
            rt.Console("bind @scrolllock gs c cycle Passive; bind pause gs c update user");
            Check(find(0x46) != nullptr && find(0xC5) != nullptr, "two binds on one line (scrolllock, pause)");
            const size_t before = be.binds.size();
            rt.Console("bind f9 gs c one");
            rt.Console("bind f9 gs c two");
            Check(be.binds.size() == before + 1, "a bind replaces the one on the same key");
            rt.Console("bind notakey gs c x");
            Check(be.binds.size() == before + 1, "an unknown key binds nothing");
            rt.Console("unbind ^\\\\");
            Check(find(0x2B) == nullptr, "unbind ^\\\\ removes it");
            // Enter / Escape stay usable for chat: forced chat-closed-only; chat-open-only refused.
            rt.Console("bind enter gs c x");
            const KeyBind* enter = find(0x1C);
            Check(enter != nullptr && enter->inputClosed, "bind enter only fires while the chat line is closed");
            rt.Console("unbind enter");
            Check(find(0x1C) == nullptr, "unbind enter matches it");
            rt.Console("bind $escape gs c x");
            Check(find(0x01) == nullptr, "bind $escape (chat open only) is refused");
            rt.Console("bind ^enter gs c x");
            Check(find(0x1C) != nullptr && !find(0x1C)->inputClosed, "Ctrl+Enter is a normal bind");
            // A command wrapped in quotes keeps its ';' and loses the quotes.
            rt.Console("bind f10 \"gs c a; gs c b\"");
            Check(find(0x44) != nullptr && find(0x44)->command == "gs c a; gs c b", "a quoted bind command keeps its ';'");
            Check(KeyCode("apps") == 0xDD && KeyCode("lwin") == 0xDB && KeyCode("rwin") == 0xDC, "apps / lwin / rwin keys");
            KeyBind k;
            std::string err;
            Check(!ParseKey("~", k, err), "a lone modifier is not a key");
            Check(KeyCode("NUMPAD5") == 0x4C && KeyCode("F12") == 0x58 && KeyCode("pagedown") == 0xD1, "key names: case-insensitive table");
        }

        rt.AddonCommand({"c", "custom"});
        {
            const auto gear = rt.ReadGearStatus();
            Check(gear.equipped && gear.set.empty(), "an inline equip() table is not a named set");
        }

        rt.Stop();
        Check(!rt.Running(), "runtime stopped");
        Check(be.unbindAll == 1 && be.binds.empty(), "stopping GearSwap removes its key binds");

        std::printf("GearSwap runtime: %u events, %u errors.\n", rt.GetStats().events, rt.GetStats().errors);
        if (!rt.Missing().empty())
        {
            std::printf("Not provided yet (asked for by GearSwap):\n");
            for (const auto& m : rt.Missing())
                std::printf("  %s\n", m.c_str());
        }
        for (const auto& l : be.log)
            if (l.find("error") != std::string::npos)
                std::printf("log: %s\n", l.c_str());
    }
} // namespace

int main(void)
{
    TestPackAndBit();
    TestHelpers();
    TestVanaTime();
    TestTextFormat();
    TestSetSource();
    TestGearSwap();
    std::printf("%d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
