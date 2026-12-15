# Changes to Lua 5.1.5

Source: https://www.lua.org/ftp/lua-5.1.5.tar.gz
(SHA-256 2640fc56a795f29d28ef15e13c34a47e223960b0240e8cb0a82d9b0738695333), `src/` only, without the
standalone `lua.c`, `luac.c` and `print.c`. Licence: MIT, see `COPYRIGHT`.

Built as C++ by `CMakeLists.txt` (target `farplane_lua`), so Lua errors are C++ exceptions.

## Patch 1: literals take suffixes (`src/lparser.c`)

Windower 4 runs a Lua 5.1 that lets any literal be indexed, called or used for a method call:

```lua
'%d items':format(n)          -- stock Lua 5.1 needs ('%d items'):format(n)
0:char():rep(4)               -- (numbers get a metatable from Windower's maths lib)
cond = cond or true:fn()
local next = function() ... end()
```

GearSwap and Windower's libraries rely on this, so:

- `primaryexp`'s suffix loop (`.name`, `[exp]`, `:name args`, call args) is split out as
  `suffixes()`, and `simpleexp` runs it after every literal (number, string, nil, true, false, table
  constructor, function); `...` is left alone.
- `prefixexp` accepts a string or number literal, so a statement can start with one
  (`'x':print()`).

Every program that stock Lua 5.1 accepts parses the same way, with one exception it shares with
names: a literal at the end of a line followed by a line starting with `(` is now read as a call and
reported as "ambiguous syntax", exactly as `local a = b` followed by `(f)()` already is. All edits are
marked `FarplaneUI patch`.
