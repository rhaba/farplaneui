/**
 * Farplane UI - GearSwap host: Lua 5.1 headers.
 *
 * Lua (third_party/lua-5.1.5) is compiled as C++ (see CMakeLists.txt), so Lua errors are C++
 * exceptions and unwind our destructors. The headers are therefore included without extern "C".
 */

#ifndef FARPLANEUI_GEARSWAP_LUA_HPP_INCLUDED
#define FARPLANEUI_GEARSWAP_LUA_HPP_INCLUDED

#if defined(_MSC_VER) && (_MSC_VER >= 1020)
#pragma once
#endif

#include "lua.h"
#include "lualib.h"
#include "lauxlib.h"

namespace farplaneui::gearswap
{
    // Windower's `pack` extension: string.pack(fmt, ...) and string.unpack(data, fmt [, pos [, bit]]).
    // Installed on the string table, so both 'H':pack(1) and data:unpack('H', 3) work. (pack.cpp)
    void OpenPack(lua_State* L);

    // LuaBitOp-compatible `bit` module (tobit, tohex, bnot, band, bor, bxor, lshift, rshift,
    // arshift, rol, ror, bswap), for require 'bit'. (bitlib.cpp)
    auto OpenBit(lua_State* L) -> int;
} // namespace farplaneui::gearswap

#endif
