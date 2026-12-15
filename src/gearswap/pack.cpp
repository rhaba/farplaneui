/**
 * Farplane UI - GearSwap host: Windower's string.pack / string.unpack.
 *
 * Windower 4 ships a native `pack` library (lpack with Windower changes) that GearSwap and the
 * Windower `packets` library depend on. This is our own implementation of the formats they use:
 *
 *   b<n>  unsigned bit field, n bits (1-32), least significant bit first  (Windower)
 *   q     one bit as a boolean                                             (Windower)
 *   B     one byte as a boolean                                            (Windower)
 *   C c   unsigned / signed 8-bit     H h  16-bit     I i L l  32-bit      (little endian)
 *   f d   float / double
 *   z     zero-terminated string
 *   S<n>  n-byte string, cut at the first zero byte                        (Windower)
 *   A<n>  n raw bytes ('A' or 'A*' alone: the rest of the data)
 *
 * A count after a numeric code repeats it ('H2' = two values, '*' = until the end). A byte-sized
 * code after bit fields starts at the next whole byte.
 *
 *   string.unpack(data, fmt [, pos [, bit]])  pos is the 1-based byte, bit the 1-based bit in it.
 *                                             Returns only the values (no trailing position);
 *                                             stops early when the data runs out.
 *   string.pack(fmt, ...)                     returns the packed string.
 */

#include "lua.hpp"

#include <cstdint>
#include <cstring>
#include <string>

namespace farplaneui::gearswap
{
    namespace
    {
        struct Token
        {
            char code{0};
            int count{-1}; // -1 = none given, -2 = '*'
        };

        // Reads the next format token; returns false at the end of the string.
        auto NextToken(lua_State* L, const char*& f, Token& t) -> bool
        {
            while (*f == ' ')
                ++f;
            if (*f == 0)
                return false;
            t.code  = *f++;
            t.count = -1;
            if (*f == '*')
            {
                t.count = -2;
                ++f;
            }
            else if (*f >= '0' && *f <= '9')
            {
                int n = 0;
                while (*f >= '0' && *f <= '9')
                {
                    n = n * 10 + (*f - '0');
                    if (n > 0x100000)
                        luaL_error(L, "pack: count too large in format");
                    ++f;
                }
                t.count = n;
            }
            return true;
        }

        auto ByteSize(char code) -> int
        {
            switch (code)
            {
                case 'C': case 'c': case 'B': return 1;
                case 'H': case 'h': return 2;
                case 'I': case 'i': case 'L': case 'l': case 'f': return 4;
                case 'd': return 8;
                default: return 0;
            }
        }

        // --- unpack ---------------------------------------------------------------------------

        auto Unpack(lua_State* L) -> int
        {
            size_t len         = 0;
            const auto* data   = reinterpret_cast<const uint8_t*>(luaL_checklstring(L, 1, &len));
            const char* f      = luaL_checkstring(L, 2);
            const lua_Integer p = luaL_optinteger(L, 3, 1);
            const lua_Integer b = luaL_optinteger(L, 4, 1);
            if (p < 1 || b < 1 || b > 8)
                return luaL_error(L, "unpack: bad position");
            size_t pos  = static_cast<size_t>(p - 1); // byte
            uint32_t bit = static_cast<uint32_t>(b - 1); // bit inside the byte
            int pushed  = 0;

            auto align = [&]() {
                if (bit != 0)
                {
                    ++pos;
                    bit = 0;
                }
            };
            auto push = [&](auto fn) {
                luaL_checkstack(L, 1, "unpack: too many values");
                fn();
                ++pushed;
            };

            Token t;
            while (NextToken(L, f, t))
            {
                switch (t.code)
                {
                    case 'b':
                    case 'q':
                    {
                        const uint32_t n = t.code == 'q' ? 1u : static_cast<uint32_t>(t.count < 0 ? 1 : t.count);
                        if (n == 0 || n > 32)
                            return luaL_error(L, "unpack: bit field width must be 1-32");
                        // 64-bit: pos * 8 wraps a 32-bit size_t once pos reaches 0x20000000.
                        if (pos >= len || static_cast<uint64_t>(pos) * 8u + bit + n > static_cast<uint64_t>(len) * 8u)
                            return pushed;
                        uint32_t v = 0;
                        for (uint32_t i = 0; i < n; ++i)
                        {
                            v |= static_cast<uint32_t>((data[pos] >> bit) & 1u) << i;
                            if (++bit == 8)
                                bit = 0, ++pos;
                        }
                        if (t.code == 'q')
                            push([&] { lua_pushboolean(L, v != 0); });
                        else
                            push([&] { lua_pushnumber(L, static_cast<lua_Number>(v)); });
                        break;
                    }
                    case 'z':
                    {
                        align();
                        if (pos > len)
                            return pushed;
                        const auto* start = data + pos;
                        const auto* nul   = static_cast<const uint8_t*>(std::memchr(start, 0, len - pos));
                        const size_t n    = nul != nullptr ? static_cast<size_t>(nul - start) : len - pos;
                        push([&] { lua_pushlstring(L, reinterpret_cast<const char*>(start), n); });
                        pos += n + (nul != nullptr ? 1 : 0);
                        break;
                    }
                    case 'S':
                    case 'A':
                    {
                        align();
                        if (pos > len)
                            return pushed;
                        size_t n = len - pos; // A, A*, S*: the rest
                        if (t.count >= 0)
                        {
                            if (pos + static_cast<size_t>(t.count) > len)
                                return pushed;
                            n = static_cast<size_t>(t.count);
                        }
                        else if (t.code == 'S' && t.count == -1)
                            n = pos < len ? 1 : 0;
                        size_t shown = n;
                        if (t.code == 'S')
                        {
                            const auto* nul = static_cast<const uint8_t*>(std::memchr(data + pos, 0, n));
                            if (nul != nullptr)
                                shown = static_cast<size_t>(nul - (data + pos));
                        }
                        push([&] { lua_pushlstring(L, reinterpret_cast<const char*>(data + pos), shown); });
                        pos += n;
                        break;
                    }
                    default:
                    {
                        const int size = ByteSize(t.code);
                        if (size == 0)
                            return luaL_error(L, "unpack: unknown format code '%c'", t.code);
                        align();
                        int reps = t.count == -1 ? 1 : t.count;
                        for (int r = 0; reps == -2 || r < reps; ++r)
                        {
                            if (pos + static_cast<size_t>(size) > len)
                                return pushed;
                            const uint8_t* q = data + pos;
                            switch (t.code)
                            {
                                case 'C': push([&] { lua_pushnumber(L, q[0]); }); break;
                                case 'c': push([&] { lua_pushnumber(L, static_cast<int8_t>(q[0])); }); break;
                                case 'B': push([&] { lua_pushboolean(L, q[0] != 0); }); break;
                                case 'H': { uint16_t v; std::memcpy(&v, q, 2); push([&] { lua_pushnumber(L, v); }); break; }
                                case 'h': { int16_t v; std::memcpy(&v, q, 2); push([&] { lua_pushnumber(L, v); }); break; }
                                case 'I': case 'L': { uint32_t v; std::memcpy(&v, q, 4); push([&] { lua_pushnumber(L, v); }); break; }
                                case 'i': case 'l': { int32_t v; std::memcpy(&v, q, 4); push([&] { lua_pushnumber(L, v); }); break; }
                                case 'f': { float v; std::memcpy(&v, q, 4); push([&] { lua_pushnumber(L, v); }); break; }
                                case 'd': { double v; std::memcpy(&v, q, 8); push([&] { lua_pushnumber(L, v); }); break; }
                                default: break;
                            }
                            pos += static_cast<size_t>(size);
                        }
                        break;
                    }
                }
            }
            return pushed;
        }

        // --- pack -----------------------------------------------------------------------------

        struct Writer
        {
            std::string out;
            uint32_t bit{0}; // bits already used in the last byte (0 = byte aligned)

            void Align(void) { bit = 0; }
            void Bits(uint32_t v, uint32_t n)
            {
                for (uint32_t i = 0; i < n; ++i)
                {
                    if (bit == 0)
                        out.push_back('\0');
                    if ((v >> i) & 1u)
                        out.back() = static_cast<char>(static_cast<uint8_t>(out.back()) | (1u << bit));
                    bit = (bit + 1) & 7u;
                }
            }
            void Bytes(const void* p, size_t n)
            {
                Align();
                out.append(static_cast<const char*>(p), n);
            }
        };

        // Lua numbers are doubles; wrap negatives into the unsigned range like a C cast would.
        auto ToU32(lua_Number n) -> uint32_t
        {
            const auto i = static_cast<int64_t>(n);
            return static_cast<uint32_t>(i);
        }

        auto ArgBool(lua_State* L, int i) -> bool
        {
            if (lua_isboolean(L, i))
                return lua_toboolean(L, i) != 0;
            return luaL_checknumber(L, i) != 0;
        }

        auto Pack(lua_State* L) -> int
        {
            const char* f = luaL_checkstring(L, 1);
            int arg       = 2;
            Writer w;
            Token t;
            while (NextToken(L, f, t))
            {
                switch (t.code)
                {
                    case 'b':
                    {
                        const uint32_t n = static_cast<uint32_t>(t.count < 0 ? 1 : t.count);
                        if (n == 0 || n > 32)
                            return luaL_error(L, "pack: bit field width must be 1-32");
                        const uint32_t v = ToU32(luaL_checknumber(L, arg++));
                        w.Bits(n == 32 ? v : (v & ((1u << n) - 1u)), n);
                        break;
                    }
                    case 'q':
                        w.Bits(ArgBool(L, arg++) ? 1u : 0u, 1);
                        break;
                    case 'z':
                    {
                        size_t n      = 0;
                        const char* s = luaL_checklstring(L, arg++, &n);
                        w.Bytes(s, n);
                        w.out.push_back('\0');
                        break;
                    }
                    case 'S':
                    case 'A':
                    {
                        size_t n      = 0;
                        const char* s = luaL_checklstring(L, arg++, &n);
                        if (t.count >= 0)
                        {
                            const size_t want = static_cast<size_t>(t.count);
                            w.Bytes(s, n < want ? n : want);
                            if (n < want)
                                w.out.append(want - n, '\0');
                        }
                        else
                            w.Bytes(s, n);
                        break;
                    }
                    default:
                    {
                        if (ByteSize(t.code) == 0)
                            return luaL_error(L, "pack: unknown format code '%c'", t.code);
                        int reps = t.count == -1 ? 1 : t.count;
                        if (reps == -2)
                            reps = lua_gettop(L) - arg + 1;
                        for (int r = 0; r < reps; ++r)
                        {
                            switch (t.code)
                            {
                                case 'B': { const uint8_t v = ArgBool(L, arg++) ? 1 : 0; w.Bytes(&v, 1); break; }
                                case 'C': case 'c': { const auto v = static_cast<uint8_t>(ToU32(luaL_checknumber(L, arg++))); w.Bytes(&v, 1); break; }
                                case 'H': case 'h': { const auto v = static_cast<uint16_t>(ToU32(luaL_checknumber(L, arg++))); w.Bytes(&v, 2); break; }
                                case 'I': case 'i': case 'L': case 'l': { const uint32_t v = ToU32(luaL_checknumber(L, arg++)); w.Bytes(&v, 4); break; }
                                case 'f': { const auto v = static_cast<float>(luaL_checknumber(L, arg++)); w.Bytes(&v, 4); break; }
                                case 'd': { const double v = luaL_checknumber(L, arg++); w.Bytes(&v, 8); break; }
                                default: break;
                            }
                        }
                        break;
                    }
                }
            }
            lua_pushlstring(L, w.out.data(), w.out.size());
            return 1;
        }
    } // namespace

    void OpenPack(lua_State* L)
    {
        lua_getglobal(L, "string");
        lua_pushcfunction(L, Pack);
        lua_setfield(L, -2, "pack");
        lua_pushcfunction(L, Unpack);
        lua_setfield(L, -2, "unpack");
        lua_pop(L, 1);
        // require 'pack' just needs to succeed: the functions already live on string.
        lua_getglobal(L, "package");
        lua_getfield(L, -1, "loaded");
        lua_getglobal(L, "string");
        lua_setfield(L, -2, "pack");
        lua_pop(L, 2);
    }
} // namespace farplaneui::gearswap
