/**
 * Farplane UI - GearSwap host: Lua runtime and the `windower` API emulation. See runtime.hpp.
 */

#include "runtime.hpp"

#include "../action.hpp"
#include "lua.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <stdexcept>

namespace farplaneui::gearswap
{
    // =============================================================================================
    // Text helpers
    // =============================================================================================

    namespace
    {
        auto Convert(const std::string& s, UINT from, UINT to) -> std::string
        {
            if (s.empty())
                return s;
            const int wn = ::MultiByteToWideChar(from, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
            if (wn <= 0)
                return s;
            std::wstring w(static_cast<size_t>(wn), L'\0');
            ::MultiByteToWideChar(from, 0, s.data(), static_cast<int>(s.size()), w.data(), wn);
            const int n = ::WideCharToMultiByte(to, 0, w.data(), wn, nullptr, 0, nullptr, nullptr);
            if (n <= 0)
                return s;
            std::string out(static_cast<size_t>(n), '\0');
            ::WideCharToMultiByte(to, 0, w.data(), wn, out.data(), n, nullptr, nullptr);
            return out;
        }

        auto Lower(std::string s) -> std::string
        {
            for (auto& c : s)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return s;
        }

        auto Trim(const std::string& s) -> std::string
        {
            size_t a = 0, b = s.size();
            while (a < b && std::isspace(static_cast<unsigned char>(s[a])))
                ++a;
            while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1])))
                --b;
            return s.substr(a, b - a);
        }

        // Text after the first n words of a line, as typed (keeps quotes).
        auto AfterWords(const std::string& line, size_t n) -> std::string
        {
            size_t i = 0;
            for (size_t w = 0; w < n; ++w)
            {
                while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i])))
                    ++i;
                bool quoted = false;
                while (i < line.size() && (quoted || !std::isspace(static_cast<unsigned char>(line[i]))))
                {
                    if (line[i] == '"')
                        quoted = !quoted;
                    ++i;
                }
            }
            return Trim(line.substr(std::min(i, line.size())));
        }

        constexpr const char* kBagApi[kBagCount] = {"inventory", "safe", "storage", "temporary", "locker", "satchel", "sack", "case",
            "wardrobe", "safe2", "wardrobe2", "wardrobe3", "wardrobe4", "wardrobe5", "wardrobe6", "wardrobe7", "wardrobe8", "recycle"};
        constexpr const char* kSlotApi[kSlotCount] = {"main", "sub", "range", "ammo", "head", "body", "hands", "legs", "feet", "neck",
            "waist", "left_ear", "right_ear", "left_ring", "right_ring", "back"};
        constexpr const char* kJobAbbr[24] = {"NON", "WAR", "MNK", "WHM", "BLM", "RDM", "THF", "PLD", "DRK", "BST", "BRD", "RNG",
            "SAM", "NIN", "DRG", "SMN", "BLU", "COR", "PUP", "DNC", "SCH", "GEO", "RUN", "MON"};
    } // namespace

    auto SjisToUtf8(const std::string& s) -> std::string { return Convert(s, 932, CP_UTF8); }
    auto Utf8ToSjis(const std::string& s) -> std::string { return Convert(s, CP_UTF8, 932); }

    auto WildcardMatch(const char* t, const char* p) -> bool
    {
        // Iterative glob with backtracking on the last '*'.
        const char *star = nullptr, *mark = nullptr;
        while (*t != 0)
        {
            if (*p == '?' || (*p != '*' && std::tolower(static_cast<unsigned char>(*p)) == std::tolower(static_cast<unsigned char>(*t))))
                ++p, ++t;
            else if (*p == '*')
                star = p++, mark = t;
            else if (star != nullptr)
                p = star + 1, t = ++mark;
            else
                return false;
        }
        while (*p == '*')
            ++p;
        return *p == 0;
    }

    auto SplitCommands(const std::string& line) -> std::vector<std::string>
    {
        std::vector<std::string> out;
        std::string cur;
        bool quoted = false;
        for (const char c : line)
        {
            if (c == '"')
                quoted = !quoted;
            if (c == ';' && !quoted)
            {
                if (!Trim(cur).empty())
                    out.push_back(Trim(cur));
                cur.clear();
                continue;
            }
            cur.push_back(c);
        }
        if (!Trim(cur).empty())
            out.push_back(Trim(cur));
        return out;
    }

    auto SplitWords(const std::string& line) -> std::vector<std::string>
    {
        std::vector<std::string> out;
        std::string cur;
        bool quoted = false, any = false;
        for (const char c : line)
        {
            if (c == '"')
            {
                quoted = !quoted;
                any    = true;
                continue;
            }
            if (!quoted && std::isspace(static_cast<unsigned char>(c)))
            {
                if (any)
                    out.push_back(cur);
                cur.clear();
                any = false;
                continue;
            }
            cur.push_back(c);
            any = true;
        }
        if (any)
            out.push_back(cur);
        return out;
    }

    // =============================================================================================
    // Lua plumbing
    // =============================================================================================

    namespace
    {
        auto Self(lua_State* L) -> Runtime* { return static_cast<Runtime*>(lua_touserdata(L, lua_upvalueindex(1))); }

        void SetFn(lua_State* L, Runtime* self, const char* name, lua_CFunction fn)
        {
            lua_pushlightuserdata(L, self);
            lua_pushcclosure(L, fn, 1);
            lua_setfield(L, -2, name);
        }
        void SetNum(lua_State* L, const char* k, lua_Number v)
        {
            lua_pushnumber(L, v);
            lua_setfield(L, -2, k);
        }
        void SetBool(lua_State* L, const char* k, bool v)
        {
            lua_pushboolean(L, v ? 1 : 0);
            lua_setfield(L, -2, k);
        }
        void SetStr(lua_State* L, const char* k, const std::string& v)
        {
            lua_pushlstring(L, v.data(), v.size());
            lua_setfield(L, -2, k);
        }

        auto ArgString(lua_State* L, int i) -> std::string
        {
            size_t n      = 0;
            const char* s = luaL_checklstring(L, i, &n);
            return std::string(s, n);
        }

        // __index for windower / windower.ffxi / ...: logs the first use of a name we don't provide.
        auto MissingIndex(lua_State* L) -> int
        {
            Runtime* self      = Self(L);
            const char* prefix = lua_tostring(L, lua_upvalueindex(2));
            if (lua_type(L, 2) == LUA_TSTRING)
                self->NoteMissing(std::string(prefix) + "." + lua_tostring(L, 2));
            lua_pushnil(L);
            return 1;
        }
        void SetMissingMeta(lua_State* L, Runtime* self, const char* prefix)
        {
            lua_newtable(L);
            lua_pushlightuserdata(L, self);
            lua_pushstring(L, prefix);
            lua_pushcclosure(L, MissingIndex, 2);
            lua_setfield(L, -2, "__index");
            lua_setmetatable(L, -2);
        }

        auto Noop(lua_State*) -> int { return 0; }

        // --- tables matching what Windower's functions return ----------------------------------

        void PushItem(lua_State* L, const ItemData& it, int slot)
        {
            lua_createtable(L, 0, 6);
            SetNum(L, "id", it.id);
            SetNum(L, "count", it.count);
            SetNum(L, "status", it.status);
            SetNum(L, "slot", slot);
            SetNum(L, "bazaar", it.bazaar);
            SetStr(L, "extdata", it.extdata);
        }

        void PushBag(lua_State* L, const BagData& bag)
        {
            lua_createtable(L, static_cast<int>(bag.max), 3);
            uint32_t count = 0;
            static const ItemData kEmpty{};
            for (uint32_t i = 1; i <= bag.max; ++i)
            {
                const ItemData& it = i <= bag.items.size() ? bag.items[i - 1] : kEmpty;
                if (it.id != 0)
                    ++count;
                PushItem(L, it, static_cast<int>(i));
                lua_rawseti(L, -2, static_cast<int>(i));
            }
            SetNum(L, "max", bag.max);
            SetNum(L, "count", count);
            SetBool(L, "enabled", bag.enabled);
        }

        void PushMob(lua_State* L, const MobData& m)
        {
            lua_createtable(L, 0, 24);
            SetStr(L, "name", SjisToUtf8(m.name));
            SetNum(L, "id", m.id);
            SetNum(L, "index", m.index);
            SetNum(L, "x", m.x);
            SetNum(L, "y", m.y);
            SetNum(L, "z", m.z);
            SetNum(L, "distance", m.distance);
            SetNum(L, "facing", m.facing);
            SetNum(L, "hpp", m.hpp);
            SetNum(L, "status", m.status);
            SetNum(L, "race", m.race);
            SetNum(L, "spawn_type", m.spawnType);
            SetBool(L, "is_npc", m.isNpc);
            SetNum(L, "claim_id", m.claimId);
            if (m.petIndex != 0)
                SetNum(L, "pet_index", m.petIndex);
            SetNum(L, "target_index", m.targetIndex);
            SetNum(L, "model_size", m.modelSize);
            SetBool(L, "valid_target", m.validTarget);
            SetBool(L, "in_party", m.inParty);
            SetBool(L, "in_alliance", m.inAlliance);
            SetBool(L, "charmed", m.charmed);
            SetNum(L, "mpp", m.mpp);
            SetNum(L, "tp", m.tp);
        }

        auto ResolveBag(lua_State* L, int i) -> int
        {
            if (lua_type(L, i) == LUA_TNUMBER)
            {
                const int b = static_cast<int>(lua_tonumber(L, i));
                return b >= 0 && b < kBagCount ? b : -1;
            }
            const std::string name = Lower(ArgString(L, i));
            for (int b = 0; b < kBagCount; ++b)
                if (name == kBagApi[b])
                    return b;
            return -1;
        }

        // --- windower.* -------------------------------------------------------------------------

        auto W_Debug(lua_State*) -> int { return 0; }

        auto W_RegisterEvent(lua_State* L) -> int
        {
            Runtime* self = Self(L);
            const int n   = lua_gettop(L);
            luaL_checktype(L, n, LUA_TFUNCTION);
            if (n < 2)
                return luaL_error(L, "register_event: no event name");
            // One id for all the names, so unregister_event(id) removes every one of them.
            int id = 0;
            for (int i = 1; i < n; ++i)
            {
                const std::string name = Lower(ArgString(L, i));
                lua_pushvalue(L, n);
                const int ref = luaL_ref(L, LUA_REGISTRYINDEX);
                id            = self->RegisterEvent(name, ref, id);
            }
            lua_pushnumber(L, id);
            return 1;
        }

        auto W_UnregisterEvent(lua_State* L) -> int
        {
            for (int i = 1, n = lua_gettop(L); i <= n; ++i)
                if (lua_type(L, i) == LUA_TNUMBER)
                    Self(L)->UnregisterEvent(static_cast<int>(lua_tonumber(L, i)));
            return 0;
        }

        // Queued, not run here: Windower runs console commands later, and running them inside the
        // handler that sent them lets a file that sends itself commands recurse until the C stack
        // overflows.
        auto W_SendCommand(lua_State* L) -> int
        {
            Self(L)->QueueConsole(ArgString(L, 1));
            return 0;
        }

        auto W_AddToChat(lua_State* L) -> int
        {
            const int color = static_cast<int>(luaL_checknumber(L, 1));
            Self(L)->GetBackend().Chat(color, luaL_checkstring(L, 2));
            return 0;
        }

        auto W_ToSjis(lua_State* L) -> int
        {
            const std::string s = Utf8ToSjis(ArgString(L, 1));
            lua_pushlstring(L, s.data(), s.size());
            return 1;
        }
        auto W_FromSjis(lua_State* L) -> int
        {
            const std::string s = SjisToUtf8(ArgString(L, 1));
            lua_pushlstring(L, s.data(), s.size());
            return 1;
        }
        auto W_Identity(lua_State* L) -> int
        {
            lua_settop(L, 1);
            return 1;
        }

        auto W_FileExists(lua_State* L) -> int
        {
            const DWORD a = ::GetFileAttributesA(luaL_checkstring(L, 1));
            lua_pushboolean(L, a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) == 0);
            return 1;
        }
        auto W_DirExists(lua_State* L) -> int
        {
            const DWORD a = ::GetFileAttributesA(luaL_checkstring(L, 1));
            lua_pushboolean(L, a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) != 0);
            return 1;
        }
        auto W_CreateDir(lua_State* L) -> int
        {
            lua_pushboolean(L, ::CreateDirectoryA(luaL_checkstring(L, 1), nullptr) != 0 || ::GetLastError() == ERROR_ALREADY_EXISTS);
            return 1;
        }
        auto W_GetDir(lua_State* L) -> int
        {
            std::string dir = ArgString(L, 1);
            if (!dir.empty() && dir.back() != '\\' && dir.back() != '/')
                dir += '\\';
            lua_newtable(L);
            WIN32_FIND_DATAA fd{};
            HANDLE h = ::FindFirstFileA((dir + "*").c_str(), &fd);
            if (h == INVALID_HANDLE_VALUE)
                return 1;
            int i = 0;
            do
            {
                if (std::strcmp(fd.cFileName, ".") != 0 && std::strcmp(fd.cFileName, "..") != 0)
                {
                    lua_pushstring(L, fd.cFileName);
                    lua_rawseti(L, -2, ++i);
                }
            } while (::FindNextFileA(h, &fd));
            ::FindClose(h);
            return 1;
        }
        auto W_WcMatch(lua_State* L) -> int
        {
            lua_pushboolean(L, WildcardMatch(luaL_checkstring(L, 1), luaL_checkstring(L, 2)));
            return 1;
        }
        // --- windower.text: on-screen text objects (textfmt.hpp) -------------------------------

        auto TextArg(lua_State* L) -> TextObject* { return Self(L)->FindText(ArgString(L, 1)); }
        auto Byte(lua_State* L, int i) -> uint8_t
        {
            const lua_Number v = luaL_optnumber(L, i, 255);
            if (!(v == v)) // NaN
                return 255;
            return static_cast<uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v));
        }
        // A number from a file for a position / size: finite and within [lo, hi], else `fallback`.
        auto Num(lua_State* L, int i, float fallback, float lo, float hi) -> float
        {
            const lua_Number v = luaL_optnumber(L, i, fallback);
            if (!std::isfinite(v))
                return fallback;
            return static_cast<float>(v < lo ? lo : (v > hi ? hi : v));
        }
        auto ArgColor(lua_State* L) -> Argb { return Argb{Byte(L, 2), Byte(L, 3), Byte(L, 4), Byte(L, 5)}; } // (name, a, r, g, b)

        auto T_Create(lua_State* L) -> int
        {
            Self(L)->CreateText(ArgString(L, 1));
            return 0;
        }
        auto T_Delete(lua_State* L) -> int
        {
            Self(L)->DeleteText(ArgString(L, 1));
            return 0;
        }
        auto T_SetText(lua_State* L) -> int
        {
            if (auto* t = TextArg(L))
                t->text = lua_isstring(L, 2) ? ArgString(L, 2) : std::string();
            return 0;
        }
        auto T_SetVisibility(lua_State* L) -> int
        {
            if (auto* t = TextArg(L))
                t->visible = lua_toboolean(L, 2) != 0;
            return 0;
        }
        auto T_SetLocation(lua_State* L) -> int
        {
            if (auto* t = TextArg(L))
            {
                t->x = Num(L, 2, 0, -100000, 100000);
                t->y = Num(L, 3, 0, -100000, 100000);
            }
            return 0;
        }
        auto T_SetColor(lua_State* L) -> int
        {
            if (auto* t = TextArg(L))
                t->color = ArgColor(L);
            return 0;
        }
        auto T_SetBgColor(lua_State* L) -> int
        {
            if (auto* t = TextArg(L))
                t->bg = ArgColor(L);
            return 0;
        }
        auto T_SetStrokeColor(lua_State* L) -> int
        {
            if (auto* t = TextArg(L))
                t->stroke = ArgColor(L);
            return 0;
        }
        auto T_SetBgVisibility(lua_State* L) -> int
        {
            if (auto* t = TextArg(L))
                t->bgVisible = lua_toboolean(L, 2) != 0;
            return 0;
        }
        auto T_SetBgBorder(lua_State* L) -> int
        {
            if (auto* t = TextArg(L))
                t->padding = Num(L, 2, 0, 0, 64);
            return 0;
        }
        auto T_SetStrokeWidth(lua_State* L) -> int
        {
            if (auto* t = TextArg(L))
                t->strokeWidth = Num(L, 2, 0, 0, 16);
            return 0;
        }
        auto T_SetFont(lua_State* L) -> int
        {
            if (auto* t = TextArg(L); t != nullptr && lua_isstring(L, 2))
                t->font = ArgString(L, 2);
            return 0;
        }
        auto T_SetFontSize(lua_State* L) -> int
        {
            if (auto* t = TextArg(L))
                t->size = Num(L, 2, 12, 4, 72); // points
            return 0;
        }
        auto T_SetBold(lua_State* L) -> int
        {
            if (auto* t = TextArg(L))
                t->bold = lua_toboolean(L, 2) != 0;
            return 0;
        }
        auto T_SetItalic(lua_State* L) -> int
        {
            if (auto* t = TextArg(L))
                t->italic = lua_toboolean(L, 2) != 0;
            return 0;
        }
        auto T_SetRight(lua_State* L) -> int
        {
            if (auto* t = TextArg(L))
                t->right = lua_toboolean(L, 2) != 0;
            return 0;
        }
        auto T_SetBottom(lua_State* L) -> int
        {
            if (auto* t = TextArg(L))
                t->bottom = lua_toboolean(L, 2) != 0;
            return 0;
        }
        auto T_GetLocation(lua_State* L) -> int
        {
            const auto* t = TextArg(L);
            lua_pushnumber(L, t != nullptr ? t->x : 0);
            lua_pushnumber(L, t != nullptr ? t->y : 0);
            return 2;
        }
        auto T_GetExtents(lua_State* L) -> int
        {
            const auto* t = TextArg(L);
            lua_pushnumber(L, t != nullptr ? t->extentW : 0);
            lua_pushnumber(L, t != nullptr ? t->extentH : 0);
            return 2;
        }

        auto W_Settings(lua_State* L) -> int
        {
            lua_newtable(L);
            int w = 0, h = 0;
            Self(L)->GetBackend().ScreenSize(w, h);
            if (w <= 0 || h <= 0)
                w = ::GetSystemMetrics(SM_CXSCREEN), h = ::GetSystemMetrics(SM_CYSCREEN);
            SetNum(L, "x_res", w > 0 ? w : 1920);
            SetNum(L, "y_res", h > 0 ? h : 1080);
            SetNum(L, "ui_x_res", w > 0 ? w : 1920);
            SetNum(L, "ui_y_res", h > 0 ? h : 1080);
            SetNum(L, "window_x_pos", 0);
            SetNum(L, "window_y_pos", 0);
            return 1;
        }

        // --- windower.packets -----------------------------------------------------------------

        auto P_InjectOutgoing(lua_State* L) -> int
        {
            const auto id = static_cast<uint16_t>(luaL_checknumber(L, 1));
            Self(L)->GetBackend().InjectOutgoing(id, ArgString(L, 2));
            return 0;
        }
        auto P_InjectIncoming(lua_State* L) -> int
        {
            const auto id = static_cast<uint16_t>(luaL_checknumber(L, 1));
            Self(L)->GetBackend().InjectIncoming(id, ArgString(L, 2));
            return 0;
        }
        auto P_ParseAction(lua_State* L) -> int
        {
            const std::string data = ArgString(L, 1);
            auto p = std::make_unique<action::Packet>();
            action::Decode(reinterpret_cast<const uint8_t*>(data.data()), static_cast<uint32_t>(data.size()), *p);
            lua_createtable(L, 0, 7);
            SetNum(L, "actor_id", p->actor);
            SetNum(L, "target_count", p->targetCount);
            SetNum(L, "category", p->category);
            SetNum(L, "param", p->param);
            SetNum(L, "recast", p->recast);
            SetNum(L, "unknown", 0);
            lua_createtable(L, p->targetsDecoded, 0);
            for (uint32_t t = 0; t < p->targetsDecoded; ++t)
            {
                const auto& tg = p->targets[t];
                lua_createtable(L, 0, 3);
                SetNum(L, "id", tg.id);
                SetNum(L, "action_count", tg.declared);
                lua_createtable(L, tg.count, 0);
                for (uint32_t a = 0; a < tg.count; ++a)
                {
                    const auto& ac = p->ActionOf(tg, a);
                    lua_createtable(L, 0, 18);
                    SetNum(L, "reaction", ac.reaction);
                    SetNum(L, "animation", ac.animation);
                    SetNum(L, "effect", ac.effect);
                    SetNum(L, "stagger", ac.stagger);
                    SetNum(L, "knockback", 0);
                    SetNum(L, "param", ac.param);
                    SetNum(L, "message", ac.message);
                    SetNum(L, "unknown", 0);
                    SetBool(L, "has_add_effect", ac.hasAdd);
                    SetNum(L, "add_effect_animation", ac.addKind);
                    SetNum(L, "add_effect_effect", 0);
                    SetNum(L, "add_effect_param", ac.addParam);
                    SetNum(L, "add_effect_message", ac.addMessage);
                    SetBool(L, "has_spike_effect", ac.hasSpikes);
                    SetNum(L, "spike_effect_animation", ac.spikesKind & 0x3Fu);
                    SetNum(L, "spike_effect_effect", ac.spikesKind >> 6);
                    SetNum(L, "spike_effect_param", ac.spikesParam);
                    SetNum(L, "spike_effect_message", ac.spikesMessage);
                    lua_rawseti(L, -2, static_cast<int>(a + 1));
                }
                lua_setfield(L, -2, "actions");
                lua_rawseti(L, -2, static_cast<int>(t + 1));
            }
            lua_setfield(L, -2, "targets");
            return 1;
        }

        // --- windower.ffxi --------------------------------------------------------------------

        auto F_GetPlayer(lua_State* L) -> int
        {
            PlayerData p;
            if (!Self(L)->GetBackend().Player(p))
            {
                lua_pushnil(L);
                return 1;
            }
            lua_createtable(L, 0, 32);
            SetStr(L, "name", SjisToUtf8(p.name));
            SetNum(L, "id", p.id);
            SetNum(L, "index", p.index);
            SetNum(L, "main_job_id", p.mainJob);
            SetNum(L, "main_job_level", p.mainJobLevel);
            SetNum(L, "sub_job_id", p.subJob);
            SetNum(L, "sub_job_level", p.subJobLevel);
            SetStr(L, "main_job", kJobAbbr[p.mainJob < 24 ? p.mainJob : 0]);
            SetStr(L, "sub_job", kJobAbbr[p.subJob < 24 ? p.subJob : 0]);
            SetNum(L, "item_level", p.itemLevel);
            SetNum(L, "superior_level", 0);
            SetNum(L, "status", p.status);
            SetNum(L, "nation", p.nation);
            SetNum(L, "target_index", p.targetIndex);
            SetBool(L, "in_combat", p.inCombat);
            lua_createtable(L, 0, 7);
            SetNum(L, "hp", p.hp);
            SetNum(L, "mp", p.mp);
            SetNum(L, "max_hp", p.maxHp);
            SetNum(L, "max_mp", p.maxMp);
            SetNum(L, "hpp", p.hpp);
            SetNum(L, "mpp", p.mpp);
            SetNum(L, "tp", p.tp);
            lua_setfield(L, -2, "vitals");
            lua_createtable(L, static_cast<int>(p.buffs.size()), 0);
            for (size_t i = 0; i < p.buffs.size(); ++i)
            {
                lua_pushnumber(L, p.buffs[i]);
                lua_rawseti(L, -2, static_cast<int>(i + 1));
            }
            lua_setfield(L, -2, "buffs");
            // buff_details: {id = n} per buff (Windower also gives the end time; not known here).
            lua_createtable(L, static_cast<int>(p.buffs.size()), 0);
            for (size_t i = 0; i < p.buffs.size(); ++i)
            {
                lua_createtable(L, 0, 1);
                SetNum(L, "id", p.buffs[i]);
                lua_rawseti(L, -2, static_cast<int>(i + 1));
            }
            lua_setfield(L, -2, "buff_details");
            lua_createtable(L, 0, 23);
            for (int j = 1; j < 24; ++j)
                SetNum(L, kJobAbbr[j], p.jobLevels[static_cast<size_t>(j)]);
            lua_setfield(L, -2, "jobs");
            // job_points.<job, lower case> = {capacity_points, jp, jp_spent}
            lua_createtable(L, 0, 23);
            for (int j = 1; j < 24; ++j)
            {
                const auto& jp = p.jobPoints[static_cast<size_t>(j)];
                lua_createtable(L, 0, 3);
                SetNum(L, "capacity_points", jp.capacity);
                SetNum(L, "jp", jp.current);
                SetNum(L, "jp_spent", jp.spent);
                std::string key = kJobAbbr[j];
                lua_setfield(L, -2, Lower(key).c_str());
            }
            lua_setfield(L, -2, "job_points");
            lua_newtable(L);
            lua_setfield(L, -2, "skills");
            lua_newtable(L);
            lua_setfield(L, -2, "merits");
            return 1;
        }

        template <typename F>
        auto MobOrNil(lua_State* L, F&& fetch) -> int
        {
            MobData m;
            if (fetch(m))
                PushMob(L, m);
            else
                lua_pushnil(L);
            return 1;
        }
        auto F_MobByIndex(lua_State* L) -> int
        {
            const auto i = static_cast<uint16_t>(luaL_checknumber(L, 1));
            return MobOrNil(L, [&](MobData& m) { return Self(L)->GetBackend().MobByIndex(i, m); });
        }
        auto F_MobById(lua_State* L) -> int
        {
            const auto id = static_cast<uint32_t>(luaL_checknumber(L, 1));
            return MobOrNil(L, [&](MobData& m) { return Self(L)->GetBackend().MobById(id, m); });
        }
        auto F_MobByTarget(lua_State* L) -> int
        {
            std::string key = Lower(ArgString(L, 1));
            key.erase(std::remove(key.begin(), key.end(), '<'), key.end());
            key.erase(std::remove(key.begin(), key.end(), '>'), key.end());
            return MobOrNil(L, [&](MobData& m) { return Self(L)->GetBackend().MobByTarget(key, m); });
        }

        auto F_GetMobArray(lua_State* L) -> int
        {
            std::vector<MobData> mobs;
            Self(L)->GetBackend().MobArray(mobs);
            lua_createtable(L, 0, static_cast<int>(mobs.size()));
            for (const auto& m : mobs)
            {
                PushMob(L, m);
                lua_rawseti(L, -2, m.index);
            }
            return 1;
        }

        auto F_GetInfo(lua_State* L) -> int
        {
            InfoData i;
            const bool ok = Self(L)->GetBackend().Info(i);
            lua_createtable(L, 0, 12);
            SetBool(L, "logged_in", ok && i.loggedIn);
            SetNum(L, "zone", i.zone);
            if (i.weather >= 0) // unknown: no key, so refresh_ffxi_info doesn't overwrite GearSwap's own value
                SetNum(L, "weather", i.weather);
            SetNum(L, "day", i.day);
            SetNum(L, "moon", i.moon);
            SetNum(L, "moon_phase", i.moonPhase);
            SetNum(L, "time", i.time);
            SetBool(L, "mog_house", i.mogHouse);
            SetNum(L, "server", i.server);
            SetStr(L, "language", i.language == 1 ? "Japanese" : "English");
            SetBool(L, "menu_open", false);
            SetBool(L, "chat_open", i.chatOpen);
            // GearSwap's initialize_arrow_offset reads this for every action aimed at a target id.
            lua_createtable(L, 0, 3);
            SetNum(L, "x", i.arrowX);
            SetNum(L, "y", i.arrowY);
            SetNum(L, "z", i.arrowZ);
            lua_setfield(L, -2, "target_arrow");
            return 1;
        }

        auto F_GetParty(lua_State* L) -> int
        {
            PartyData pd;
            Backend& be = Self(L)->GetBackend();
            lua_newtable(L);
            if (!be.Party(pd))
                return 1;
            for (const auto& m : pd.members)
            {
                lua_createtable(L, 0, 10);
                SetStr(L, "name", SjisToUtf8(m.name));
                SetNum(L, "hp", m.hp);
                SetNum(L, "mp", m.mp);
                SetNum(L, "tp", m.tp);
                SetNum(L, "hpp", m.hpp);
                SetNum(L, "mpp", m.mpp);
                SetNum(L, "zone", m.zone);
                MobData mob;
                if (m.index != 0 && be.MobByIndex(m.index, mob))
                {
                    PushMob(L, mob);
                    lua_setfield(L, -2, "mob");
                }
                lua_setfield(L, -2, m.key.c_str());
            }
            SetNum(L, "party1_leader", pd.partyLeader[0]);
            SetNum(L, "party2_leader", pd.partyLeader[1]);
            SetNum(L, "party3_leader", pd.partyLeader[2]);
            SetNum(L, "alliance_leader", pd.allianceLeader);
            SetNum(L, "party1_count", pd.partyCount[0]);
            SetNum(L, "party2_count", pd.partyCount[1]);
            SetNum(L, "party3_count", pd.partyCount[2]);
            return 1;
        }

        auto F_GetItems(lua_State* L) -> int
        {
            auto items = std::make_unique<ItemsData>();
            if (!Self(L)->GetBackend().Items(*items))
            {
                lua_pushnil(L);
                return 1;
            }
            if (!lua_isnoneornil(L, 1))
            {
                const int b = ResolveBag(L, 1);
                if (b < 0)
                {
                    lua_pushnil(L);
                    return 1;
                }
                const BagData& bag = items->bags[static_cast<size_t>(b)];
                if (lua_isnoneornil(L, 2))
                {
                    PushBag(L, bag);
                    return 1;
                }
                const int slot = static_cast<int>(luaL_checknumber(L, 2));
                if (slot < 1 || static_cast<uint32_t>(slot) > bag.max)
                {
                    lua_pushnil(L);
                    return 1;
                }
                static const ItemData kEmpty{};
                PushItem(L, static_cast<size_t>(slot) <= bag.items.size() ? bag.items[static_cast<size_t>(slot - 1)] : kEmpty, slot);
                return 1;
            }
            lua_createtable(L, 0, kBagCount + 2);
            for (int b = 0; b < kBagCount; ++b)
            {
                PushBag(L, items->bags[static_cast<size_t>(b)]);
                lua_setfield(L, -2, kBagApi[b]);
            }
            lua_createtable(L, 0, kSlotCount * 2);
            for (int s = 0; s < kSlotCount; ++s)
            {
                SetNum(L, kSlotApi[s], items->equipment[static_cast<size_t>(s)].slot);
                SetNum(L, (std::string(kSlotApi[s]) + "_bag").c_str(), items->equipment[static_cast<size_t>(s)].bag);
            }
            lua_setfield(L, -2, "equipment");
            SetNum(L, "gil", items->gil);
            return 1;
        }

        auto F_GetBagInfo(lua_State* L) -> int
        {
            auto items = std::make_unique<ItemsData>();
            const bool ok = Self(L)->GetBackend().Items(*items);
            lua_createtable(L, 0, kBagCount);
            for (int b = 0; b < kBagCount; ++b)
            {
                const BagData& bag = items->bags[static_cast<size_t>(b)];
                uint32_t count     = 0;
                for (const auto& it : bag.items)
                    count += it.id != 0 ? 1u : 0u;
                lua_createtable(L, 0, 3);
                SetNum(L, "max", ok ? bag.max : 0);
                SetNum(L, "count", count);
                SetBool(L, "enabled", ok && bag.enabled);
                lua_setfield(L, -2, kBagApi[b]);
            }
            return 1;
        }

        auto F_EmptyTable(lua_State* L) -> int
        {
            lua_newtable(L);
            return 1;
        }

        // windower.ffxi.get_abilities(): lists of ids. GearSwap checks a job ability or weapon skill
        // against these before anything else and aborts with "You do not have access to ..." when
        // the id is not listed (seen 2026-11-24 with Manafont while both lists were empty).
        // Traits and pet commands are still empty lists.
        auto F_GetAbilities(lua_State* L) -> int
        {
            Backend& be = Self(L)->GetBackend();
            lua_createtable(L, 0, 4);
            using Has = bool (Backend::*)(uint32_t);
            auto pushIds = [&](const char* field, uint32_t limit, Has has) {
                lua_newtable(L);
                for (uint32_t id = 1, n = 0; id < limit; ++id)
                    if ((be.*has)(id))
                    {
                        lua_pushnumber(L, id);
                        lua_rawseti(L, -2, static_cast<int>(++n));
                    }
                lua_setfield(L, -2, field);
            };
            pushIds("job_abilities", 1024, &Backend::HasJobAbility);
            pushIds("weapon_skills", 512, &Backend::HasWeaponSkill);
            for (const char* k : {"job_traits", "pet_commands"})
            {
                lua_newtable(L);
                lua_setfield(L, -2, k);
            }
            return 1;
        }

        auto F_GetSpells(lua_State* L) -> int
        {
            Backend& be = Self(L)->GetBackend();
            lua_createtable(L, 0, 64);
            for (uint32_t id = 1; id < 1024; ++id)
                if (be.HasSpell(id))
                {
                    lua_pushboolean(L, 1);
                    lua_rawseti(L, -2, static_cast<int>(id));
                }
            return 1;
        }

        // Spell recasts match Windower's get_spell_recasts: the unit is 1/60 s, and a missing id is
        // ready (0). User files compare the entry with no nil check ("recasts[id] > latency").
        auto SpellRecastReady(lua_State* L) -> int
        {
            lua_pushnumber(L, 0);
            return 1;
        }
        auto PushRecastTable(lua_State* L, const std::vector<std::pair<int, double>>& v) -> void
        {
            lua_createtable(L, 0, static_cast<int>(v.size()));
            for (const auto& [id, value] : v)
            {
                lua_pushnumber(L, value);
                lua_rawseti(L, -2, id);
            }
        }
        auto F_AbilityRecasts(lua_State* L) -> int
        {
            // get_ability_recasts is seconds, and only the ids sitting in a recast slot. Any other
            // id stays nil. A 0 here would look ready, which is the spell table's rule, not this one.
            std::vector<std::pair<int, double>> v;
            Self(L)->GetBackend().AbilityRecasts(v);
            PushRecastTable(L, v);
            return 1;
        }
        auto F_SpellRecasts(lua_State* L) -> int
        {
            std::vector<std::pair<int, double>> v;
            Self(L)->GetBackend().SpellRecasts(v);
            PushRecastTable(L, v);
            lua_createtable(L, 0, 1);
            lua_pushcfunction(L, SpellRecastReady);
            lua_setfield(L, -2, "__index");
            lua_setmetatable(L, -2);
            return 1;
        }

        // --- globals ----------------------------------------------------------------------------

        // print(...) -> one chat line, like Windower's print in an addon.
        auto G_Print(lua_State* L) -> int
        {
            std::string line;
            lua_getglobal(L, "tostring");
            for (int i = 1, n = lua_gettop(L) - 1; i <= n; ++i)
            {
                lua_pushvalue(L, -1);
                lua_pushvalue(L, i);
                lua_call(L, 1, 1);
                if (i > 1)
                    line += ' ';
                const char* s = lua_tostring(L, -1);
                line += s != nullptr ? s : "";
                lua_pop(L, 1);
            }
            Self(L)->GetBackend().Chat(1, line);
            return 0;
        }

        // coroutine.sleep(seconds): yields to the runtime, which resumes it later.
        auto C_Sleep(lua_State* L) -> int
        {
            const lua_Number s = luaL_optnumber(L, 1, 0);
            lua_settop(L, 0);
            lua_pushnumber(L, s);
            return lua_yield(L, 1);
        }
        // coroutine.schedule(fn, seconds) -> the coroutine.
        auto C_Schedule(lua_State* L) -> int
        {
            luaL_checktype(L, 1, LUA_TFUNCTION);
            const lua_Number s = luaL_optnumber(L, 2, 0);
            // Everything on the calling thread L, which is inside a protected call: running out of
            // memory here is an ordinary Lua error, not a panic.
            lua_State* co = lua_newthread(L);                // L: ... co
            lua_pushvalue(L, -1);                            // L: ... co co
            const int ref = luaL_ref(L, LUA_REGISTRYINDEX); // L: ... co   (anchors co)
            lua_pushvalue(L, 1);
            lua_xmove(L, co, 1);                             // co: fn
            Self(L)->AddSleeper(co, ref, s);
            return 1;                                        // the coroutine
        }
        // coroutine.close(co): cancels a sleeping / scheduled coroutine.
        auto C_Close(lua_State* L) -> int
        {
            if (lua_type(L, 1) == LUA_TTHREAD)
                Self(L)->Cancel(lua_tothread(L, 1));
            return 0;
        }

        // socket / mime: GearSwap requires them; only socket.gettime is ever called by user code.
        auto S_GetTime(lua_State* L) -> int
        {
            FILETIME ft{};
            ::GetSystemTimeAsFileTime(&ft);
            const uint64_t t = (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
            lua_pushnumber(L, static_cast<double>(t - 116444736000000000ull) / 1e7);
            return 1;
        }
        auto OpenSocket(lua_State* L) -> int
        {
            lua_newtable(L);
            lua_pushcfunction(L, S_GetTime);
            lua_setfield(L, -2, "gettime");
            return 1;
        }
        auto OpenMime(lua_State* L) -> int
        {
            lua_newtable(L);
            return 1;
        }

        // Same as lauxlib's allocator, but the user data is the Runtime so the panic handler can
        // reach it.
        auto Alloc(void* ud, void* ptr, size_t osize, size_t nsize) -> void*
        {
            (void)ud;
            (void)osize;
            if (nsize == 0)
            {
                std::free(ptr);
                return nullptr;
            }
            return std::realloc(ptr, nsize);
        }

        // An error outside any protected call. Stock Lua calls exit() here, which would close the
        // game; instead the runtime is marked broken and a C++ exception unwinds to the caller (the
        // plugin's crash guard turns the module off).
        auto Panic(lua_State* L) -> int
        {
            void* ud = nullptr;
            lua_getallocf(L, &ud);
            const char* msg = lua_tostring(L, -1);
            const std::string why = msg != nullptr ? msg : "unprotected Lua error";
            if (ud != nullptr)
                static_cast<Runtime*>(ud)->MarkBroken(why);
            throw std::runtime_error("GearSwap Lua panic: " + why);
        }

        // Most arguments passed to one handler (a /gs line with more words is cut).
        constexpr size_t kMaxArgs = 200;
        // send_command lines waiting at once (more are dropped and logged).
        constexpr size_t kMaxQueued = 512;

        auto Traceback(lua_State* L) -> int
        {
            const char* msg = lua_tostring(L, 1);
            lua_getglobal(L, "debug");
            lua_getfield(L, -1, "traceback");
            lua_pushstring(L, msg != nullptr ? msg : "(error object is not a string)");
            lua_pushnumber(L, 2);
            lua_call(L, 2, 1);
            return 1;
        }

        auto LuaString(lua_State* L, int idx) -> std::string
        {
            if (lua_type(L, idx) != LUA_TSTRING)
                return {};
            size_t n      = 0;
            const char* s = lua_tolstring(L, idx, &n);
            return s != nullptr ? std::string(s, n) : std::string();
        }

        // One Mote / Sel mode table: real fields only, so the metamethods (which include functions) stay uncalled.
        auto ReadMode(lua_State* L, int modeIdx, const std::string& key, Runtime::ModeLine& out) -> bool
        {
            const int top = lua_gettop(L);
            lua_getfield(L, modeIdx, "_track");
            if (!lua_istable(L, -1))
            {
                lua_settop(L, top);
                return false;
            }
            lua_getfield(L, -1, "_class");
            const bool isMode = LuaString(L, -1) == "mode";
            lua_pop(L, 1);
            if (!isMode)
            {
                lua_settop(L, top);
                return false;
            }
            lua_getfield(L, -1, "_description");
            std::string label = LuaString(L, -1);
            lua_pop(L, 1);
            if (label.empty())
                label = key;
            lua_getfield(L, -1, "_type");
            const std::string type = LuaString(L, -1);
            lua_pop(L, 1);
            lua_getfield(L, -1, "_current");
            std::string value;
            if (type == "boolean")
                value = lua_toboolean(L, -1) != 0 ? "on" : "off";
            else if (type == "list")
            {
                const int idx = static_cast<int>(lua_tonumber(L, -1));
                lua_rawgeti(L, modeIdx, idx);
                value = LuaString(L, -1);
                lua_pop(L, 1);
            }
            else if (type == "string" && lua_type(L, -1) == LUA_TSTRING)
            {
                lua_pushvalue(L, -1); // the key ('string' or 'defaultstring')
                lua_rawget(L, modeIdx);
                value = LuaString(L, -1);
                lua_pop(L, 1);
            }
            lua_settop(L, top);
            if (label.empty() || value.empty())
                return false;
            out.label = std::move(label);
            out.value = std::move(value);
            return true;
        }

        void ReadStateModes(lua_State* L, int stateIdx, std::vector<Runtime::ModeLine>& out)
        {
            if (!lua_checkstack(L, 6))
                return;
            lua_pushnil(L);
            while (out.size() < 128 && lua_next(L, stateIdx) != 0)
            {
                if (lua_type(L, -2) == LUA_TSTRING && lua_istable(L, -1))
                {
                    Runtime::ModeLine line;
                    if (ReadMode(L, lua_gettop(L), LuaString(L, -2), line))
                        out.push_back(std::move(line));
                }
                lua_pop(L, 1); // value; the key stays for lua_next
            }
        }

        // upvalue 1: Runtime*. upvalue 2: GearSwap's original equip().
        auto F_EquipWatch(lua_State* L) -> int
        {
            Runtime* self = Self(L);
            const void* setsTable = nullptr;
            lua_getglobal(L, "user_env");
            if (lua_istable(L, -1))
            {
                lua_getfield(L, -1, "sets");
                if (lua_istable(L, -1))
                    setsTable = lua_topointer(L, -1);
                lua_pop(L, 1);
            }
            lua_pop(L, 1);
            std::vector<const void*> args;
            const int n = lua_gettop(L);
            for (int i = 1; i <= n && args.size() < 16; ++i)
                if (lua_istable(L, i))
                    args.push_back(lua_topointer(L, i));
            if (self != nullptr)
                self->NoteEquip(setsTable, args);
            lua_pushvalue(L, lua_upvalueindex(2));
            lua_insert(L, 1);
            if (lua_pcall(L, n, LUA_MULTRET, 0) != 0)
                lua_error(L);
            return lua_gettop(L);
        }
    } // namespace

    // =============================================================================================
    // Runtime
    // =============================================================================================

    Runtime::Runtime(Backend& backend, std::string windowerPath, std::string addonPath)
        : be_(backend), windowerPath_(std::move(windowerPath)), addonPath_(std::move(addonPath))
    {
    }

    Runtime::~Runtime(void) { Stop(); }

    void Runtime::BuildWindowerTable(void)
    {
        lua_State* L = L_;
        lua_newtable(L); // windower
        SetStr(L, "addon_path", addonPath_);
        SetStr(L, "windower_path", windowerPath_);
        SetFn(L, this, "debug", W_Debug);
        SetFn(L, this, "register_event", W_RegisterEvent);
        SetFn(L, this, "unregister_event", W_UnregisterEvent);
        SetFn(L, this, "send_command", W_SendCommand);
        SetFn(L, this, "add_to_chat", W_AddToChat);
        SetFn(L, this, "to_shift_jis", W_ToSjis);
        SetFn(L, this, "from_shift_jis", W_FromSjis);
        SetFn(L, this, "convert_auto_trans", W_Identity);
        SetFn(L, this, "file_exists", W_FileExists);
        SetFn(L, this, "dir_exists", W_DirExists);
        SetFn(L, this, "create_dir", W_CreateDir);
        SetFn(L, this, "get_dir", W_GetDir);
        SetFn(L, this, "wc_match", W_WcMatch);
        SetFn(L, this, "get_windower_settings", W_Settings);

        // On-screen text objects (mode displays such as Selindrile's): kept here, drawn by the plugin.
        lua_newtable(L);
        lua_newtable(L);
        lua_setfield(L, -2, "saved_texts");
        SetFn(L, this, "create", T_Create);
        SetFn(L, this, "delete", T_Delete);
        SetFn(L, this, "set_text", T_SetText);
        SetFn(L, this, "set_visibility", T_SetVisibility);
        SetFn(L, this, "set_location", T_SetLocation);
        SetFn(L, this, "set_color", T_SetColor);
        SetFn(L, this, "set_bg_color", T_SetBgColor);
        SetFn(L, this, "set_bg_visibility", T_SetBgVisibility);
        SetFn(L, this, "set_bg_border_size", T_SetBgBorder);
        SetFn(L, this, "set_stroke_color", T_SetStrokeColor);
        SetFn(L, this, "set_stroke_width", T_SetStrokeWidth);
        SetFn(L, this, "set_font", T_SetFont);
        SetFn(L, this, "set_font_size", T_SetFontSize);
        SetFn(L, this, "set_bold", T_SetBold);
        SetFn(L, this, "set_italic", T_SetItalic);
        SetFn(L, this, "set_right_justified", T_SetRight);
        SetFn(L, this, "set_bottom_justified", T_SetBottom);
        SetFn(L, this, "get_location", T_GetLocation);
        SetFn(L, this, "get_extents", T_GetExtents);
        for (const char* k : {"set_bg_transparency", "set_transparency"})
            SetFn(L, this, k, Noop);
        lua_setfield(L, -2, "text");
        lua_newtable(L);
        for (const char* k : {"create", "delete", "set_visibility", "set_color", "set_position", "set_size", "set_texture", "set_fit_to_texture",
                 "set_repeat", "set_right_justified", "set_bottom_justified"})
            SetFn(L, this, k, Noop);
        lua_setfield(L, -2, "prim");

        lua_newtable(L); // packets
        SetFn(L, this, "inject_outgoing", P_InjectOutgoing);
        SetFn(L, this, "inject_incoming", P_InjectIncoming);
        SetFn(L, this, "parse_action", P_ParseAction);
        SetFn(L, this, "last_incoming", Noop); // nil: not seen since load
        SetFn(L, this, "last_outgoing", Noop);
        SetMissingMeta(L, this, "windower.packets");
        lua_setfield(L, -2, "packets");

        lua_newtable(L); // ffxi
        SetFn(L, this, "get_player", F_GetPlayer);
        SetFn(L, this, "get_mob_by_index", F_MobByIndex);
        SetFn(L, this, "get_mob_by_id", F_MobById);
        SetFn(L, this, "get_mob_by_target", F_MobByTarget);
        SetFn(L, this, "get_mob_array", F_GetMobArray);
        SetFn(L, this, "get_info", F_GetInfo);
        SetFn(L, this, "get_party", F_GetParty);
        SetFn(L, this, "get_items", F_GetItems);
        SetFn(L, this, "get_bag_info", F_GetBagInfo);
        SetFn(L, this, "get_mjob_data", F_EmptyTable);
        SetFn(L, this, "get_sjob_data", F_EmptyTable);
        SetFn(L, this, "get_key_items", F_EmptyTable);
        SetFn(L, this, "get_abilities", F_GetAbilities);
        SetFn(L, this, "get_spells", F_GetSpells);
        SetFn(L, this, "get_ability_recasts", F_AbilityRecasts);
        SetFn(L, this, "get_spell_recasts", F_SpellRecasts);
        SetMissingMeta(L, this, "windower.ffxi");
        lua_setfield(L, -2, "ffxi");

        SetMissingMeta(L, this, "windower");
        lua_setglobal(L, "windower");
    }

    auto Runtime::Start(void) -> bool
    {
        Stop();
        lastError_.clear();
        broken_ = false;
        L_      = lua_newstate(Alloc, this);
        if (L_ == nullptr)
        {
            lastError_ = "could not create the Lua state";
            return false;
        }
        lua_State* L = L_;
        lua_atpanic(L, Panic);
        luaL_openlibs(L);
        OpenPack(L);

        // Modules Windower provides natively.
        lua_getglobal(L, "package");
        lua_getfield(L, -1, "preload");
        lua_pushcfunction(L, OpenBit);
        lua_setfield(L, -2, "bit");
        lua_pushcfunction(L, OpenSocket);
        lua_setfield(L, -2, "socket");
        lua_pushcfunction(L, OpenMime);
        lua_setfield(L, -2, "mime");
        lua_pop(L, 1);
        // require: GearSwap's own files, then Windower's libs, then the user's libs folder.
        const std::string path = windowerPath_ + "addons\\GearSwap\\?.lua;" + windowerPath_ + "addons\\libs\\?.lua;" + addonPath_ + "libs\\?.lua";
        lua_pushstring(L, path.c_str());
        lua_setfield(L, -2, "path");
        lua_pushstring(L, "");
        lua_setfield(L, -2, "cpath");
        lua_pop(L, 1);

        // Windower's logger lib keeps its settings in <addon path>/../libs/logger.xml (on Windower that
        // is Windower/addons/libs); the folder has to exist for the config lib to create the file.
        ::CreateDirectoryA(addonPath_.c_str(), nullptr);
        ::CreateDirectoryA((addonPath_ + "../libs").c_str(), nullptr);
        ::CopyFileA((windowerPath_ + "addons/libs/logger.xml").c_str(), (addonPath_ + "../libs/logger.xml").c_str(), TRUE);
        ::CreateDirectoryA((addonPath_ + "data").c_str(), nullptr);

        BuildWindowerTable();

        lua_newtable(L);
        lua_setglobal(L, "_addon");
        lua_pushlightuserdata(L, this);
        lua_pushcclosure(L, G_Print, 1);
        lua_setglobal(L, "print");
        lua_getglobal(L, "coroutine");
        SetFn(L, this, "sleep", C_Sleep);
        SetFn(L, this, "schedule", C_Schedule);
        SetFn(L, this, "close", C_Close);
        lua_pop(L, 1);
        // GearSwap does `user_coroutine = coroutine; user_coroutine.yield = user_yield`, and
        // user_yield calls coroutine.yield: that only works if the native functions can't be replaced,
        // as on Windower. So `coroutine` is a proxy: native names stay, new names are stored.
        // The runtime understands the yields Windower's scheduler does: (n), ('sleep', n), ('yield').
        //
        // Windower code also sleeps inside pcall (GearSwap runs every user function through pcall),
        // which stock Lua 5.1 refuses ("attempt to yield across metamethod/C-call boundary"). pcall
        // and xpcall therefore run the function in a coroutine of their own and pass its yields up to
        // the runtime, resuming it with whatever comes back.
        if (luaL_dostring(L, R"(
            local native = coroutine
            local create, resume, yield, status, running = native.create, native.resume, native.yield, native.status, native.running
            local raw_pcall, raw_xpcall, dbg = pcall, xpcall, debug
            local traceback = dbg.traceback

            -- Each nested pcall is one more lua_resume on the C stack, and every resume resets
            -- Lua's own C-call limit. Past kMaxNest levels (per chain of coroutines) pcall falls
            -- back to the stock one: deep recursion then ends in a Lua error, not a stack overflow.
            local kMaxNest = 60
            local level = setmetatable({}, {__mode = 'k'})
            local function enter()
                local outer = running()
                if not outer then return nil end
                local depth = (level[outer] or 0) + 1
                if depth > kMaxNest then return nil end
                return depth
            end

            local function step(co, ok, ...)
                if not ok then return false, ... end
                if status(co) == 'dead' then return true, ... end
                return step(co, resume(co, yield(...)))
            end
            function pcall(f, ...)
                local depth = enter()
                if not depth then return raw_pcall(f, ...) end
                local co = create(function(...) return f(...) end)
                level[co] = depth
                return step(co, resume(co, ...))
            end
            function xpcall(f, handler)
                local depth = enter()
                if not depth then return raw_xpcall(f, handler) end
                local co = create(function() return f() end)
                level[co] = depth
                local function finish(ok, ...)
                    if ok then return true, ... end
                    local err = ...
                    if handler == traceback then return false, traceback(co, err) end
                    -- The handler runs after f's coroutine died; while it runs, debug.traceback()
                    -- without a thread describes that coroutine, which is where the error happened.
                    -- Put back whatever was there (a script's own traceback, or an outer xpcall's).
                    local previous = dbg.traceback
                    dbg.traceback = function(a, ...)
                        if type(a) == 'thread' then return traceback(a, ...) end
                        return traceback(co, a, ...)
                    end
                    local hok, res = raw_pcall(handler, err)
                    dbg.traceback = previous
                    if not hok then return false, 'error in error handling' end
                    return false, res
                end
                local function xstep(ok, ...)
                    if not ok or status(co) == 'dead' then return finish(ok, ...) end
                    return xstep(resume(co, yield(...)))
                end
                return xstep(resume(co))
            end

            coroutine = setmetatable({}, {
                __index = native,
                __newindex = function(t, k, v) if native[k] == nil then rawset(t, k, v) end end,
            }))") != 0)
        {
            lastError_ = lua_tostring(L, -1) != nullptr ? lua_tostring(L, -1) : "bootstrap failed";
            lua_close(L);
            L_ = nullptr;
            ResetState();
            return false;
        }

        InfoData info;
        lastLoggedIn_ = be_.Info(info) && info.loggedIn;
        PlayerData pl;
        if (be_.Player(pl))
        {
            lastStatus_ = pl.status;
            lastName_   = pl.name;
        }

        // Load GearSwap's main file.
        lua_pushcfunction(L, Traceback);
        const std::string main = windowerPath_ + "addons\\GearSwap\\gearswap.lua";
        if (luaL_loadfile(L, main.c_str()) != 0 || lua_pcall(L, 0, 0, -2) != 0)
        {
            lastError_ = lua_tostring(L, -1) != nullptr ? lua_tostring(L, -1) : "unknown error";
            be_.Log("GearSwap failed to load: " + lastError_);
            lua_close(L);
            L_ = nullptr;
            ResetState(); // gearswap.lua may have registered events before it failed
            return false;
        }
        lua_pop(L, 1); // traceback
        be_.Log("GearSwap loaded from " + main);
        // Before 'load': refresh_user_env copies the global equip into the user file's environment.
        WatchEquip();
        Fire("load", 0);
        return true;
    }

    void Runtime::Stop(void)
    {
        if (L_ == nullptr)
            return;
        if (!broken_) // after a panic the state can't be trusted to run 'unload'
            Fire("unload", 0);
        be_.UnbindAll(); // keys GearSwap bound must not outlive it
        lua_close(L_);
        L_ = nullptr;
        ResetState();
    }

    void Runtime::ResetState(void)
    {
        events_.clear();
        sleepers_.clear();
        delayed_.clear();
        queued_.clear();
        texts_.clear();
        equipSets_ = nullptr;
        equipArgs_.clear();
        equipSeen_ = false;
    }

    void Runtime::WatchEquip(void)
    {
        if (L_ == nullptr || !lua_checkstack(L_, 4))
            return;
        lua_pushlightuserdata(L_, this);
        lua_getglobal(L_, "equip");
        if (!lua_isfunction(L_, -1))
        {
            lua_pop(L_, 2);
            return;
        }
        lua_pushcclosure(L_, F_EquipWatch, 2);
        lua_setglobal(L_, "equip");
    }

    void Runtime::NoteEquip(const void* setsTable, const std::vector<const void*>& args)
    {
        equipSets_ = setsTable;
        equipArgs_ = args;
        if (equipArgs_.size() > 16)
            equipArgs_.resize(16);
        equipSeen_ = true;
    }

    auto Runtime::FindText(const std::string& name) -> TextObject*
    {
        for (auto& t : texts_)
            if (t.name == name)
                return &t;
        return nullptr;
    }

    void Runtime::CreateText(const std::string& name)
    {
        if (FindText(name) != nullptr)
            return;
        if (texts_.size() >= 256) // a file creating thousands is a bug, not a display
        {
            NoteMissing("more than 256 on-screen text objects (later ones are not shown)");
            return;
        }
        TextObject t;
        t.name = name;
        texts_.push_back(std::move(t));
    }

    void Runtime::DeleteText(const std::string& name)
    {
        for (auto it = texts_.begin(); it != texts_.end(); ++it)
            if (it->name == name)
            {
                texts_.erase(it);
                return;
            }
    }

    void Runtime::SetTextExtent(const std::string& name, float w, float h)
    {
        if (auto* t = FindText(name))
            t->extentW = w, t->extentH = h;
    }

    void Runtime::MarkBroken(const std::string& why)
    {
        broken_    = true;
        lastError_ = why;
        be_.Log("Lua panic (GearSwap stopped): " + why);
    }

    auto Runtime::RegisterEvent(const std::string& name, int ref, int id) -> int
    {
        if (id == 0)
            id = nextEventId_++;
        events_[name].push_back(Handler{id, ref});
        return id;
    }

    auto Runtime::HandlerLive(const std::string& name, int id) const -> bool
    {
        const auto it = events_.find(name);
        if (it == events_.end())
            return false;
        for (const auto& h : it->second)
            if (h.id == id)
                return true;
        return false;
    }

    void Runtime::QueueConsole(const std::string& line)
    {
        if (queued_.size() >= kMaxQueued)
        {
            be_.Log("send_command queue full (512 lines waiting); dropped: " + line);
            return;
        }
        queued_.push_back(line);
    }

    void Runtime::UnregisterEvent(int id)
    {
        for (auto& [name, list] : events_)
            for (auto it = list.begin(); it != list.end();)
                if (it->id == id)
                {
                    luaL_unref(L_, LUA_REGISTRYINDEX, it->ref);
                    it = list.erase(it);
                }
                else
                    ++it;
    }

    void Runtime::NoteMissing(const std::string& name)
    {
        if (missing_.insert(name).second)
        {
            ++stats_.missing;
            be_.Log("not provided yet: " + name);
        }
    }

    void Runtime::ReportError(const std::string& where, const std::string& message)
    {
        ++stats_.errors;
        lastError_ = message;
        be_.Log("error in " + where + ": " + message);
        // Chat gets the line that says what went wrong: GearSwap's errors start with a bare location
        // ("flow.lua:321: ") and a heading, and the real error is the last line before the traceback.
        std::string shown;
        size_t pos = 0;
        while (pos <= message.size())
        {
            const size_t nl         = message.find('\n', pos);
            const std::string line  = Trim(message.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos));
            if (line.rfind("stack traceback", 0) == 0)
                break;
            if (!line.empty() && line.back() != ':')
                shown = line;
            if (nl == std::string::npos)
                break;
            pos = nl + 1;
        }
        if (shown.empty())
            shown = Trim(message.substr(0, message.find('\n')));
        if (reported_.insert(shown).second)
            be_.Chat(167, "GearSwap: " + shown + " (details: logs\\farplaneui_gearswap.log)");
    }

    auto Runtime::Resume(lua_State* co, int nargs, const char* where) -> bool
    {
        // Returns true when the coroutine yielded (it is now sleeping); the caller keeps it alive.
        // After a panic, L_'s stack has been reset (and the panic's exception may have been swallowed
        // by an enclosing lua_resume): touch nothing.
        if (broken_)
            return false;
        const int status = lua_resume(co, nargs);
        if (broken_)
            return false;
        if (status == LUA_YIELD)
        {
            const double secs = lua_isnumber(co, -1) ? lua_tonumber(co, -1) : 0.0;
            lua_settop(co, 0);
            sleepers_.push_back(Sleeper{co, 0, be_.Now() + secs});
            return true;
        }
        if (status != 0)
        {
            // Error: build a traceback of the dead coroutine. Raw lookups only: this runs outside any
            // protected call, so nothing here may run Lua code that can fail (a script could have
            // replaced `debug` or put a metatable on _G).
            const char* msg  = lua_tostring(co, -1);
            std::string text = msg != nullptr ? msg : "(error object is not a string)";
            lua_pushstring(L_, "debug");
            lua_rawget(L_, LUA_GLOBALSINDEX);
            if (lua_istable(L_, -1))
            {
                lua_pushstring(L_, "traceback");
                lua_rawget(L_, -2);
                if (lua_isfunction(L_, -1))
                {
                    lua_pushthread(co);
                    lua_xmove(co, L_, 1);
                    lua_pushstring(L_, text.c_str());
                    if (lua_pcall(L_, 2, 1, 0) == 0 && lua_isstring(L_, -1))
                        text = lua_tostring(L_, -1);
                }
                lua_pop(L_, 1); // traceback result / error / non-function
            }
            lua_pop(L_, 1); // debug
            ReportError(where, text);
        }
        return false;
    }

    auto Runtime::RunInCoroutine(int nargs, const char* where, std::string* text) -> bool
    {
        // L_: ... fn args  ->  co: fn args ; L_: ... co
        lua_State* co = lua_newthread(L_);
        lua_insert(L_, -(nargs + 2));
        // A new thread has room for about 40 values; make room before moving the call over.
        if (!lua_checkstack(co, nargs + 1))
        {
            lua_pop(L_, nargs + 2); // fn, args, co
            ReportError(where, "too many arguments for one call");
            return false;
        }
        lua_xmove(L_, co, nargs + 1);
        const bool slept = Resume(co, nargs, where);
        if (broken_)
            return false; // L_'s stack is gone; don't pop or ref on it
        if (slept)
        {
            Anchor(co, luaL_ref(L_, LUA_REGISTRYINDEX)); // pops co
            return false;
        }
        // Windower: a handler returning true blocks; one returning a string replaces the text
        // ('outgoing text'). Only boolean true blocks: GearSwap returns the unchanged text to pass.
        bool block = false;
        if (lua_status(co) == 0 && lua_gettop(co) > 0)
        {
            if (lua_type(co, 1) == LUA_TBOOLEAN)
                block = lua_toboolean(co, 1) != 0;
            else if (text != nullptr && lua_type(co, 1) == LUA_TSTRING)
            {
                size_t n      = 0;
                const char* s = lua_tolstring(co, 1, &n);
                text->assign(s, n);
            }
        }
        lua_pop(L_, 1); // co
        return block;
    }

    auto Runtime::Fire(const char* name, int nargs) -> bool
    {
        bool block = false;
        auto it    = events_.find(name);
        if (L_ == nullptr || broken_ || it == events_.end() || it->second.empty())
        {
            if (L_ != nullptr)
                lua_pop(L_, nargs);
            return false;
        }
        const int base = lua_gettop(L_) - nargs; // args are base+1..base+nargs
        // Room for the function and a copy of the arguments on top of them.
        if (!lua_checkstack(L_, nargs + 8))
        {
            lua_settop(L_, base);
            ReportError(name, "too many arguments for one event");
            return false;
        }
        const std::string key         = name;
        const std::vector<Handler> hs = it->second; // handlers may (un)register while running
        for (const auto& h : hs)
        {
            // An earlier handler may have unregistered this one: its registry ref is then freed (and
            // possibly reused), so only call handlers that are still registered.
            if (broken_)
                return false; // a panic reset L_'s stack: base is no longer valid
            if (!HandlerLive(key, h.id))
                continue;
            lua_rawgeti(L_, LUA_REGISTRYINDEX, h.ref);
            for (int i = 1; i <= nargs; ++i)
                lua_pushvalue(L_, base + i);
            ++stats_.events;
            block = RunInCoroutine(nargs, name) || block;
        }
        if (broken_)
            return false;
        lua_settop(L_, base);
        return block;
    }

    void Runtime::AddSleeper(lua_State* co, int ref, double seconds) { sleepers_.push_back(Sleeper{co, ref, be_.Now() + seconds}); }

    void Runtime::Anchor(lua_State* thread, int ref)
    {
        // Resume() added the sleeper; other coroutines scheduled during that resume may follow it.
        for (auto& s : sleepers_)
            if (s.thread == thread)
            {
                s.threadRef = ref;
                return;
            }
        luaL_unref(L_, LUA_REGISTRYINDEX, ref);
    }

    void Runtime::Cancel(lua_State* thread)
    {
        for (auto it = sleepers_.begin(); it != sleepers_.end(); ++it)
            if (it->thread == thread)
            {
                luaL_unref(L_, LUA_REGISTRYINDEX, it->threadRef);
                sleepers_.erase(it);
                return;
            }
    }

    void Runtime::Tick(void)
    {
        if (!Running())
            return;
        const double now = be_.Now();

        // send_command lines from the last frame. Lines they queue in turn wait for the next Tick,
        // so a file that sends itself commands repeats once per frame instead of recursing.
        std::vector<std::string> lines;
        lines.swap(queued_);
        for (const auto& line : lines)
            Console(line);
        if (!Running())
            return;

        // Wake coroutines that are due (collected first: resuming can add new ones).
        std::vector<Sleeper> due;
        for (auto it = sleepers_.begin(); it != sleepers_.end();)
            if (it->wakeAt <= now)
            {
                due.push_back(*it);
                it = sleepers_.erase(it);
            }
            else
                ++it;
        for (const auto& s : due)
        {
            if (!Running())
                return;
            if (Resume(s.thread, 0, "coroutine"))
                Anchor(s.thread, s.threadRef); // sleeping again: keep the same anchor
            else if (Running())
                luaL_unref(L_, LUA_REGISTRYINDEX, s.threadRef);
        }
        if (!Running())
            return;

        // Console commands waiting on a `wait`.
        std::vector<Delayed> run;
        for (auto it = delayed_.begin(); it != delayed_.end();)
            if (it->at <= now)
            {
                run.push_back(*it);
                it = delayed_.erase(it);
            }
            else
                ++it;
        for (const auto& d : run)
            Console(d.commands);
        if (!Running())
            return;

        // Login / logout and status changes, which Windower raises as events.
        InfoData info;
        const bool loggedIn = be_.Info(info) && info.loggedIn;
        uint8_t status = 0;
        const bool havePlayer = be_.PlayerStatus(status, nullptr);
        if (loggedIn != lastLoggedIn_)
        {
            lastLoggedIn_ = loggedIn;
            std::string raw = lastName_;
            if (havePlayer)
            {
                std::string name;
                if (be_.PlayerStatus(status, &name))
                    raw = std::move(name);
            }
            const std::string who = SjisToUtf8(raw);
            lua_pushlstring(L_, who.data(), who.size());
            Fire(loggedIn ? "login" : "logout", 1);
            if (havePlayer)
                lastName_ = std::move(raw);
        }
        if (havePlayer)
        {
            if (lastName_.empty())
            {
                std::string name;
                if (be_.PlayerStatus(status, &name))
                    lastName_ = std::move(name);
            }
            if (lastStatus_ >= 0 && status != lastStatus_)
            {
                lua_pushnumber(L_, static_cast<double>(status));
                lua_pushnumber(L_, static_cast<double>(lastStatus_));
                Fire("status change", 2);
            }
            lastStatus_ = status;
        }
    }

    void Runtime::AddonCommand(const std::vector<std::string>& args)
    {
        if (!Running())
            return;
        const size_t n = std::min(args.size(), kMaxArgs);
        if (n < args.size())
            be_.Log("/gs command cut to its first 200 words");
        if (!lua_checkstack(L_, static_cast<int>(n) + 8))
            return;
        for (size_t i = 0; i < n; ++i)
            lua_pushlstring(L_, args[i].data(), args[i].size());
        Fire("addon command", static_cast<int>(n));
    }

    auto Runtime::IncomingChunk(uint16_t id, const uint8_t* data, uint32_t size, bool injected, bool blocked) -> bool
    {
        if (!Running())
            return false;
        lua_pushnumber(L_, id);
        lua_pushlstring(L_, reinterpret_cast<const char*>(data), size);
        lua_pushlstring(L_, reinterpret_cast<const char*>(data), size);
        lua_pushboolean(L_, injected);
        lua_pushboolean(L_, blocked);
        return Fire("incoming chunk", 5);
    }

    auto Runtime::OutgoingChunk(uint16_t id, const uint8_t* data, uint32_t size, bool injected, bool blocked) -> bool
    {
        if (!Running())
            return false;
        // GearSwap itself only reads 0x050 / 0x051 (equip) and 0x100 (job change), through the one
        // handler gearswap.lua registers. Skip the coroutine for every other packet unless something
        // else (a user file, a lib) also registered for outgoing packets.
        if (id != 0x050 && id != 0x051 && id != 0x100)
        {
            const auto it = events_.find("outgoing chunk");
            if (it == events_.end() || it->second.size() <= 1)
                return false;
        }
        lua_pushnumber(L_, id);
        lua_pushlstring(L_, reinterpret_cast<const char*>(data), size);
        lua_pushlstring(L_, reinterpret_cast<const char*>(data), size);
        lua_pushboolean(L_, injected);
        lua_pushboolean(L_, blocked);
        return Fire("outgoing chunk", 5);
    }

    namespace
    {
        // GearSwap's slot names (statics.lua slot_map) -> Windower slot index (res.slots).
        auto SlotOf(const std::string& key) -> int
        {
            static const struct
            {
                const char* name;
                int slot;
            } kSlots[] = {{"main", 0}, {"sub", 1}, {"range", 2}, {"ranged", 2}, {"ammo", 3}, {"head", 4}, {"body", 5}, {"hands", 6},
                {"legs", 7}, {"feet", 8}, {"neck", 9}, {"waist", 10}, {"left_ear", 11}, {"ear1", 11}, {"lear", 11}, {"right_ear", 12}, {"learring", 11}, {"rearring", 12},
                {"ear2", 12}, {"rear", 12}, {"left_ring", 13}, {"ring1", 13}, {"lring", 13}, {"right_ring", 14}, {"ring2", 14},
                {"rring", 14}, {"back", 15}};
            const std::string k = Lower(key);
            for (const auto& s : kSlots)
                if (k == s.name)
                    return s.slot;
            return -1;
        }

        auto IsIdentifier(const std::string& s) -> bool
        {
            if (s.empty() || std::isdigit(static_cast<unsigned char>(s[0])))
                return false;
            for (const char c : s)
                if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_')
                    return false;
            return true;
        }

        constexpr int kMaxSetDepth     = 10;
        constexpr size_t kMaxSetsRead  = 3000;
        constexpr size_t kMaxSetSteps  = 50000; // table entries visited per read (a big non-set table under sets)

        // How GearSwap's parse_set_to_keys (helper_functions.lua) can name this key after a '[':
        // 'k', "k", or k bare (no ']'). It does no unescaping, so a key that fits none of them (or is
        // empty) can't be equipped by name: false then.
        auto BracketKey(const std::string& key, std::string& out) -> bool
        {
            if (key.empty())
                return false;
            if (key.find('\'') == std::string::npos)
                out = "['" + key + "']";
            else if (key.find('"') == std::string::npos)
                out = "[\"" + key + "\"]";
            else if (key.find(']') == std::string::npos)
                out = "[" + key + "]";
            else
                return false;
            return true;
        }

        // The table at `idx` is (part of) a sets tree: record it if it names a slot, then walk into
        // every other table value. `ancestors` stops cycles (a table inside itself); the same table
        // reached by two paths (sets.a = sets.b) is listed under both, as the user can equip either.
        void WalkSets(lua_State* L, int idx, const std::string& path, bool equippable, int depth, std::vector<const void*>& ancestors,
            std::vector<Runtime::GearSet>& out, size_t& steps)
        {
            if (depth > kMaxSetDepth || out.size() >= kMaxSetsRead || steps >= kMaxSetSteps || !lua_checkstack(L, 6))
                return;
            const void* me = lua_topointer(L, idx);
            for (const void* a : ancestors)
                if (a == me)
                    return;
            ancestors.push_back(me);
            Runtime::GearSet set;
            set.path               = path;
            set.equippable         = equippable;
            set.table              = me;
            bool any               = false;
            const size_t firstChild = out.size();
            lua_pushnil(L);
            while (lua_next(L, idx) != 0) // key -2, value -1
            {
                if (++steps > kMaxSetSteps)
                {
                    lua_pop(L, 2); // value and key: stop iterating
                    break;
                }
                const int keyType = lua_type(L, -2);
                std::string key;
                if (keyType == LUA_TSTRING)
                {
                    size_t n      = 0;
                    const char* s = lua_tolstring(L, -2, &n); // a string key: safe for lua_next
                    key.assign(s, n);
                }
                const int slot = keyType == LUA_TSTRING ? SlotOf(key) : -1;
                if (slot >= 0)
                {
                    std::string item;
                    if (lua_type(L, -1) == LUA_TSTRING)
                        item = lua_tostring(L, -1);
                    else if (lua_istable(L, -1))
                    {
                        lua_pushstring(L, "name");
                        lua_rawget(L, -2);
                        if (lua_type(L, -1) == LUA_TSTRING)
                            item = lua_tostring(L, -1);
                        lua_pop(L, 1);
                    }
                    if (!item.empty())
                    {
                        any = true; // a slot set to `empty` (GearSwap's {name="empty"}) is a blank slot
                        if (Lower(item) != "empty")
                            set.items[static_cast<size_t>(slot)] = item;
                    }
                }
                else if (lua_istable(L, -1) && (keyType == LUA_TSTRING || keyType == LUA_TNUMBER))
                {
                    std::string child = path;
                    bool ok           = equippable;
                    if (keyType == LUA_TNUMBER)
                    {
                        char b[40]{};
                        std::snprintf(b, sizeof(b), "[%.17g]", lua_tonumber(L, -2));
                        child += b;
                    }
                    else if (IsIdentifier(key))
                        child += "." + key;
                    else
                    {
                        std::string bracket;
                        ok = BracketKey(key, bracket) && ok;
                        child += !bracket.empty() ? bracket : "[" + key + "]"; // shown, but not equippable
                    }
                    WalkSets(L, lua_gettop(L), child, ok, depth + 1, ancestors, out, steps);
                }
                lua_pop(L, 1); // value; the key stays for lua_next
            }
            ancestors.pop_back();
            if (any && out.size() < kMaxSetsRead)
            {
                set.children = static_cast<uint32_t>(out.size() - firstChild);
                out.push_back(std::move(set));
            }
        }
    } // namespace

    auto Runtime::ReadSets(std::vector<GearSet>& out) const -> bool
    {
        out.clear();
        if (!Running() || !lua_checkstack(L_, 4))
            return false;
        const int top = lua_gettop(L_);
        lua_pushstring(L_, "user_env");
        lua_rawget(L_, LUA_GLOBALSINDEX);
        if (!lua_istable(L_, -1))
        {
            lua_settop(L_, top);
            return false;
        }
        lua_pushstring(L_, "sets");
        lua_rawget(L_, -2);
        if (!lua_istable(L_, -1))
        {
            lua_settop(L_, top);
            return false;
        }
        std::vector<const void*> ancestors;
        size_t steps = 0;
        WalkSets(L_, lua_gettop(L_), "sets", true, 0, ancestors, out, steps);
        lua_settop(L_, top);
        std::sort(out.begin(), out.end(), [](const GearSet& a, const GearSet& b) { return a.path < b.path; });
        return true;
    }

    auto Runtime::ReadGearStatus(void) const -> GearStatus
    {
        GearStatus st;
        if (!Running() || !lua_checkstack(L_, 8))
            return st;
        st.file = GlobalString("current_file");
        const int top = lua_gettop(L_);
        const void* setsNow = nullptr;
        lua_pushstring(L_, "user_env");
        lua_rawget(L_, LUA_GLOBALSINDEX);
        if (lua_istable(L_, -1))
        {
            lua_getfield(L_, -1, "sets");
            if (lua_istable(L_, -1))
                setsNow = lua_topointer(L_, -1);
            lua_pop(L_, 1);
            lua_getfield(L_, -1, "state");
            if (lua_istable(L_, -1))
                ReadStateModes(L_, lua_gettop(L_), st.modes);
            lua_pop(L_, 1);
        }
        lua_settop(L_, top);
        std::sort(st.modes.begin(), st.modes.end(), [](const ModeLine& a, const ModeLine& b) {
            if (a.label != b.label)
                return a.label < b.label;
            return a.value < b.value;
        });
        if (!equipSeen_ || setsNow == nullptr || setsNow != equipSets_)
            return st;
        st.equipped = true;
        std::vector<GearSet> gear;
        ReadSets(gear);
        std::set<std::string> seen;
        for (const void* p : equipArgs_)
        {
            std::vector<std::string> hits;
            for (const auto& g : gear)
                if (g.table == p)
                    hits.push_back(g.path);
            std::sort(hits.begin(), hits.end());
            hits.erase(std::unique(hits.begin(), hits.end()), hits.end());
            std::string group;
            for (const auto& h : hits)
            {
                if (!seen.insert(h).second)
                    continue;
                if (!group.empty())
                    group += " = ";
                group += h;
            }
            if (group.empty())
                continue;
            if (!st.set.empty())
                st.set += " + ";
            st.set += group;
        }
        return st;
    }

    auto Runtime::GlobalTruthy(const char* name) const -> bool
    {
        if (!Running() || !lua_checkstack(L_, 2))
            return false;
        lua_pushstring(L_, name);
        lua_rawget(L_, LUA_GLOBALSINDEX);
        const bool set = lua_toboolean(L_, -1) != 0;
        lua_pop(L_, 1);
        return set;
    }

    auto Runtime::GlobalString(const char* name) const -> std::string
    {
        if (!Running() || !lua_checkstack(L_, 2))
            return std::string();
        lua_pushstring(L_, name);
        lua_rawget(L_, LUA_GLOBALSINDEX);
        std::string out;
        if (lua_type(L_, -1) == LUA_TSTRING)
        {
            size_t n      = 0;
            const char* s = lua_tolstring(L_, -1, &n);
            out.assign(s, n);
        }
        lua_pop(L_, 1);
        return out;
    }

    auto Runtime::OutgoingText(const std::string& text, std::string& replacement) -> TextResult
    {
        if (!Running())
            return TextResult::Pass;
        const auto it = events_.find("outgoing text");
        if (it == events_.end() || it->second.empty() || !lua_checkstack(L_, 16))
            return TextResult::Pass;
        // Windower chains the handlers: each gets the original text, the text as modified by the
        // handlers before it, and whether one of them blocked it.
        std::string modified          = text;
        bool blocked                  = false;
        const std::vector<Handler> hs = it->second;
        for (const auto& h : hs)
        {
            if (broken_)
                return TextResult::Pass;
            if (!HandlerLive("outgoing text", h.id))
                continue;
            lua_rawgeti(L_, LUA_REGISTRYINDEX, h.ref);
            lua_pushlstring(L_, text.data(), text.size());
            lua_pushlstring(L_, modified.data(), modified.size());
            lua_pushboolean(L_, blocked);
            lua_pushboolean(L_, 0); // ffxi: false = not text the game generated itself (GearSwap ignores it)
            ++stats_.events;
            std::string out(1, '\x01'); // sentinel: stays if the handler returned no string
            if (RunInCoroutine(4, "outgoing text", &out))
                blocked = true;
            else if (out.size() != 1 || out[0] != '\x01')
                modified = out;
            if (broken_)
                return TextResult::Pass;
        }
        if (blocked)
            return TextResult::Block;
        if (modified != text)
        {
            replacement = modified;
            return TextResult::Replace;
        }
        return TextResult::Pass;
    }

    void Runtime::Console(const std::string& line)
    {
        if (!Running())
            return;
        auto parts = SplitCommands(line);
        for (size_t i = 0; i < parts.size(); ++i)
        {
            std::string cmd = parts[i];
            while (!cmd.empty() && cmd.front() == '@')
                cmd.erase(cmd.begin());
            const auto words = SplitWords(cmd);
            if (words.empty())
                continue;
            if (Lower(words[0]) == "wait")
            {
                const double secs = words.size() > 1 ? std::atof(words[1].c_str()) : 0.0;
                std::string rest;
                for (size_t j = i + 1; j < parts.size(); ++j)
                    rest += (rest.empty() ? "" : ";") + parts[j];
                if (!rest.empty())
                    delayed_.push_back(Delayed{be_.Now() + secs, rest});
                return;
            }
            RunConsoleCommand(cmd);
        }
    }

    void Runtime::RunConsoleCommand(const std::string& cmd)
    {
        const auto words = SplitWords(cmd);
        const std::string first = Lower(words[0]);
        if (first == "input")
        {
            be_.GameCommand(AfterWords(cmd, 1));
            return;
        }
        if (!cmd.empty() && cmd.front() == '/')
        {
            be_.GameCommand(cmd);
            return;
        }
        if (first == "gs" || first == "gearswap")
        {
            AddonCommand(std::vector<std::string>(words.begin() + 1, words.end()));
            return;
        }
        if (first == "echo")
        {
            be_.Chat(207, AfterWords(cmd, 1));
            return;
        }
        if (first == "bind" || first == "unbind")
        {
            KeyBind bind;
            std::string error;
            const bool ok = first == "bind" ? ParseBind(AfterWords(cmd, 1), bind, error)
                                            : (words.size() > 1 && ParseKey(words[1], bind, error) && GuardChatKey(bind, error));
            if (!ok)
            {
                be_.Log("console: can't " + first + " '" + cmd + "': " + (error.empty() ? "no key" : error));
                return;
            }
            if (bind.guarded && first == "bind")
                be_.Log("console: '" + cmd + "' only fires while the chat line is closed (Enter / Escape are kept for chat)");
            if (first == "bind")
                be_.Bind(bind);
            else
                be_.Unbind(bind);
            return;
        }
        if (first == "lua" && words.size() >= 3)
        {
            const std::string sub   = Lower(words[1]);
            const std::string addon = Lower(words[2]);
            const bool ours         = addon == "gearswap" || addon == "gs";
            if (ours && (sub == "i" || sub == "invoke") && words.size() >= 4)
            {
                InvokeGlobal(words, 3);
                return;
            }
            if (ours && (sub == "c" || sub == "command"))
            {
                AddonCommand(std::vector<std::string>(words.begin() + 3, words.end()));
                return;
            }
        }
        if ((first == "unload" || first == "lua") && cmd.find("spellcast") != std::string::npos)
            return; // GearSwap asks Windower to unload Spellcast; nothing to do here
        NoteMissing("console: " + cmd);
    }

    void Runtime::InvokeGlobal(const std::vector<std::string>& tokens, size_t from)
    {
        // Raw lookup: this runs outside a protected call (see Resume).
        lua_pushlstring(L_, tokens[from].data(), tokens[from].size());
        lua_rawget(L_, LUA_GLOBALSINDEX);
        if (!lua_isfunction(L_, -1))
        {
            lua_pop(L_, 1);
            NoteMissing("lua invoke target: " + tokens[from]);
            return;
        }
        const size_t count = std::min(tokens.size() - from - 1, kMaxArgs);
        if (!lua_checkstack(L_, static_cast<int>(count) + 8))
        {
            lua_pop(L_, 1);
            return;
        }
        int n = 0;
        for (size_t i = from + 1; i <= from + count; ++i, ++n)
            lua_pushlstring(L_, tokens[i].data(), tokens[i].size());
        RunInCoroutine(n, tokens[from].c_str());
    }
} // namespace farplaneui::gearswap
