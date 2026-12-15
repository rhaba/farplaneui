/**
 * Farplane UI - GearSwap host: the `bit` module (LuaBitOp API), which Windower provides natively.
 * Operates on 32-bit integers and returns signed results like LuaBitOp does.
 */

#include "lua.hpp"

#include <cstdint>
#include <cstdio>

namespace farplaneui::gearswap
{
    namespace
    {
        auto Arg(lua_State* L, int i) -> uint32_t
        {
            const lua_Number n = luaL_checknumber(L, i);
            return static_cast<uint32_t>(static_cast<int64_t>(n));
        }
        auto Ret(lua_State* L, uint32_t v) -> int
        {
            lua_pushnumber(L, static_cast<lua_Number>(static_cast<int32_t>(v)));
            return 1;
        }

        auto ToBit(lua_State* L) -> int { return Ret(L, Arg(L, 1)); }
        auto BNot(lua_State* L) -> int { return Ret(L, ~Arg(L, 1)); }
        auto BAnd(lua_State* L) -> int
        {
            uint32_t v = Arg(L, 1);
            for (int i = 2, n = lua_gettop(L); i <= n; ++i)
                v &= Arg(L, i);
            return Ret(L, v);
        }
        auto BOr(lua_State* L) -> int
        {
            uint32_t v = Arg(L, 1);
            for (int i = 2, n = lua_gettop(L); i <= n; ++i)
                v |= Arg(L, i);
            return Ret(L, v);
        }
        auto BXor(lua_State* L) -> int
        {
            uint32_t v = Arg(L, 1);
            for (int i = 2, n = lua_gettop(L); i <= n; ++i)
                v ^= Arg(L, i);
            return Ret(L, v);
        }
        auto LShift(lua_State* L) -> int { return Ret(L, Arg(L, 1) << (Arg(L, 2) & 31u)); }
        auto RShift(lua_State* L) -> int { return Ret(L, Arg(L, 1) >> (Arg(L, 2) & 31u)); }
        auto ARShift(lua_State* L) -> int
        {
            return Ret(L, static_cast<uint32_t>(static_cast<int32_t>(Arg(L, 1)) >> (Arg(L, 2) & 31u)));
        }
        auto Rol(lua_State* L) -> int
        {
            const uint32_t v = Arg(L, 1), n = Arg(L, 2) & 31u;
            return Ret(L, n == 0 ? v : (v << n) | (v >> (32u - n)));
        }
        auto Ror(lua_State* L) -> int
        {
            const uint32_t v = Arg(L, 1), n = Arg(L, 2) & 31u;
            return Ret(L, n == 0 ? v : (v >> n) | (v << (32u - n)));
        }
        auto BSwap(lua_State* L) -> int
        {
            const uint32_t v = Arg(L, 1);
            return Ret(L, (v >> 24) | ((v >> 8) & 0xFF00u) | ((v << 8) & 0xFF0000u) | (v << 24));
        }
        auto ToHex(lua_State* L) -> int
        {
            uint32_t v = Arg(L, 1);
            int n      = lua_isnoneornil(L, 2) ? 8 : static_cast<int>(luaL_checknumber(L, 2));
            const bool upper = n < 0;
            if (upper)
                n = -n;
            if (n > 8)
                n = 8;
            if (n < 8)
                v &= (1u << (4 * n)) - 1u;
            char buf[16]{};
            std::snprintf(buf, sizeof(buf), upper ? "%0*X" : "%0*x", n, v);
            lua_pushstring(L, buf);
            return 1;
        }

        const luaL_Reg kFuncs[] = {
            {"tobit", ToBit}, {"bnot", BNot}, {"band", BAnd}, {"bor", BOr}, {"bxor", BXor}, {"lshift", LShift},
            {"rshift", RShift}, {"arshift", ARShift}, {"rol", Rol}, {"ror", Ror}, {"bswap", BSwap}, {"tohex", ToHex},
            {nullptr, nullptr},
        };
    } // namespace

    auto OpenBit(lua_State* L) -> int
    {
        luaL_register(L, "bit", kFuncs);
        return 1;
    }
} // namespace farplaneui::gearswap
