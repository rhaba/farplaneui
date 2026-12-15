/**
 * Farplane UI - GearSwap host: finding and replacing gear set definitions in Lua source. See set_source.hpp.
 */

#include "set_source.hpp"

#include "lua.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <vector>

namespace farplaneui::gearswap
{
    namespace
    {
        auto IsIdentStart(char c) -> bool { return std::isalpha(static_cast<unsigned char>(c)) || c == '_'; }
        auto IsIdentChar(char c) -> bool { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

        void SkipSpaces(const std::string& s, size_t& i)
        {
            while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r'))
                ++i;
        }

        // At s[i] == '[': the length of a long bracket opener "[[" / "[==[" (0 if it isn't one).
        auto LongBracketLevel(const std::string& s, size_t i, size_t& open) -> bool
        {
            size_t j = i + 1;
            while (j < s.size() && s[j] == '=')
                ++j;
            if (j < s.size() && s[j] == '[')
            {
                open = j + 1 - i;
                return true;
            }
            return false;
        }

        // Past a long string / comment body starting after its opener of `level` '=' signs.
        auto SkipLongBody(const std::string& s, size_t i, size_t level) -> size_t
        {
            const std::string close = "]" + std::string(level, '=') + "]";
            const size_t at         = s.find(close, i);
            return at == std::string::npos ? s.size() : at + close.size();
        }

        // If s[i] starts a string or comment, the index just past it; otherwise i.
        auto SkipNonCode(const std::string& s, size_t i) -> size_t
        {
            const char c = s[i];
            if (c == '-' && i + 1 < s.size() && s[i + 1] == '-')
            {
                size_t open = 0;
                if (i + 2 < s.size() && s[i + 2] == '[' && LongBracketLevel(s, i + 2, open))
                    return SkipLongBody(s, i + 2 + open, open - 2);
                const size_t nl = s.find('\n', i);
                return nl == std::string::npos ? s.size() : nl; // the newline itself is code (ends statements)
            }
            if (c == '"' || c == '\'')
            {
                size_t j = i + 1;
                while (j < s.size() && s[j] != c && s[j] != '\n')
                {
                    if (s[j] == '\\' && j + 2 < s.size() && s[j + 1] == '\r' && s[j + 2] == '\n')
                        j += 3; // backslash-newline continues the string (CRLF file)
                    else
                        j += (s[j] == '\\' && j + 1 < s.size()) ? 2 : 1;
                }
                return j < s.size() && s[j] == c ? j + 1 : j;
            }
            size_t open = 0;
            if (c == '[' && LongBracketLevel(s, i, open))
                return SkipLongBody(s, i + open, open - 2);
            return i;
        }

        // A quoted Lua string at s[i] ('...' or "..."): its value (simple escapes) and the index past it.
        auto ReadQuoted(const std::string& s, size_t& i, std::string& out) -> bool
        {
            const char q = s[i];
            if (q != '"' && q != '\'')
                return false;
            out.clear();
            size_t j = i + 1;
            while (j < s.size() && s[j] != q)
            {
                if (s[j] == '\n')
                    return false;
                if (s[j] == '\\' && j + 1 < s.size())
                {
                    const char e = s[j + 1];
                    out.push_back(e == 'n' ? '\n' : e == 't' ? '\t' : e);
                    j += 2;
                    continue;
                }
                out.push_back(s[j++]);
            }
            if (j >= s.size())
                return false;
            i = j + 1;
            return true;
        }

        // A chain of keys after "sets" at s[i]: .ident  ['str']  ["str"]  [number]. Appends to keys.
        void ReadChain(const std::string& s, size_t& i, std::vector<std::string>& keys)
        {
            for (;;)
            {
                size_t j = i;
                SkipSpaces(s, j);
                if (j < s.size() && s[j] == '.' && (j + 1 >= s.size() || s[j + 1] != '.'))
                {
                    ++j;
                    SkipSpaces(s, j);
                    if (j >= s.size() || !IsIdentStart(s[j]))
                        return;
                    const size_t a = j;
                    while (j < s.size() && IsIdentChar(s[j]))
                        ++j;
                    keys.push_back(s.substr(a, j - a));
                    i = j;
                    continue;
                }
                if (j < s.size() && s[j] == '[')
                {
                    size_t open = 0;
                    if (LongBracketLevel(s, j, open))
                        return; // [[ ... ]]: not an index
                    ++j;
                    SkipSpaces(s, j);
                    std::string key;
                    if (j < s.size() && (s[j] == '"' || s[j] == '\''))
                    {
                        if (!ReadQuoted(s, j, key))
                            return;
                    }
                    else
                    {
                        // Bare: only a number is a fixed key ([3]); a name ([mode]) is a variable whose value
                        // isn't known here, so the chain stops (it can't be matched to a path).
                        const size_t a = j;
                        while (j < s.size() && (std::isdigit(static_cast<unsigned char>(s[j])) || s[j] == '.' || s[j] == '-'))
                            ++j;
                        key = s.substr(a, j - a);
                        if (key.empty() || (j < s.size() && IsIdentChar(s[j])))
                        {
                            keys.push_back("\x01"); // marks "not a fixed key": never equals a real path key
                            return;
                        }
                    }
                    SkipSpaces(s, j);
                    if (j >= s.size() || s[j] != ']')
                        return;
                    keys.push_back(key);
                    i = j + 1;
                    continue;
                }
                return;
            }
        }

        // The end of the expression starting at s[i] (after '='): at depth 0, the end of the line, a ';'
        // or a comment ends it. Brackets inside strings and comments don't count.
        auto ExpressionEnd(const std::string& s, size_t i) -> size_t
        {
            int depth      = 0;
            size_t lastEnd = i; // just past the last non-space code character
            bool any       = false;
            while (i < s.size())
            {
                const size_t skip = SkipNonCode(s, i);
                if (skip != i)
                {
                    const bool comment = s[i] == '-';
                    if (comment && depth == 0 && any)
                        break;
                    if (!comment)
                        lastEnd = skip, any = true;
                    i = skip;
                    continue;
                }
                const char c = s[i];
                if (depth == 0 && any && (c == '\n' || c == ';'))
                    break;
                if (c == '{' || c == '(' || c == '[')
                    ++depth;
                else if ((c == '}' || c == ')' || c == ']') && depth > 0)
                    --depth;
                if (!std::isspace(static_cast<unsigned char>(c)))
                    lastEnd = i + 1, any = true;
                ++i;
            }
            return lastEnd;
        }

        auto IsWord(const std::string& s, size_t i, const char* word) -> bool
        {
            const size_t n = std::strlen(word);
            if (i + n > s.size() || s.compare(i, n, word) != 0)
                return false;
            if (i > 0 && IsIdentChar(s[i - 1]))
                return false;
            return i + n >= s.size() || !IsIdentChar(s[i + n]);
        }

        auto LuaQuote(const std::string& s) -> std::string
        {
            std::string o = "\"";
            for (const unsigned char c : s)
            {
                if (c == '\\' || c == '"')
                    o.push_back('\\'), o.push_back(static_cast<char>(c));
                else if (c == '\n' || c == '\r')
                    o.push_back(' ');
                else
                    o.push_back(static_cast<char>(c));
            }
            o.push_back('"');
            return o;
        }

        auto IsEmptyItem(const std::string& s) -> bool
        {
            if (s.empty())
                return true;
            std::string lower = s;
            for (char& c : lower)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return lower == "empty";
        }

        // Index of the `function` keyword of the last get_sets (named or `get_sets = function`).
        auto LastGetSetsFunction(const std::string& s) -> size_t
        {
            size_t found = std::string::npos;
            size_t i     = 0;
            while (i < s.size())
            {
                const size_t skip = SkipNonCode(s, i);
                if (skip != i)
                {
                    i = skip;
                    continue;
                }
                if (IsWord(s, i, "function"))
                {
                    size_t j = i + 8;
                    SkipSpaces(s, j);
                    if (IsWord(s, j, "get_sets"))
                        found = i;
                    i += 8;
                    continue;
                }
                if (IsWord(s, i, "get_sets"))
                {
                    size_t j = i + 7;
                    SkipSpaces(s, j);
                    if (j < s.size() && s[j] == '=')
                    {
                        ++j;
                        SkipSpaces(s, j);
                        if (IsWord(s, j, "function"))
                            found = j;
                    }
                    i += 7;
                    continue;
                }
                ++i;
            }
            return found;
        }

        // Index of the `end` that closes the function whose `function` keyword is at `funcAt`.
        auto FunctionEnd(const std::string& s, size_t funcAt) -> size_t
        {
            size_t i     = funcAt;
            int depth    = 0;
            bool started = false;
            while (i < s.size())
            {
                const size_t skip = SkipNonCode(s, i);
                if (skip != i)
                {
                    i = skip;
                    continue;
                }
                const char* hit = nullptr;
                for (const char* w : {"function", "while", "repeat", "until", "for", "if", "do", "end"})
                    if (IsWord(s, i, w))
                    {
                        hit = w;
                        break;
                    }
                if (hit == nullptr)
                {
                    ++i;
                    continue;
                }
                const size_t n = std::strlen(hit);
                if (std::strcmp(hit, "end") == 0 || std::strcmp(hit, "until") == 0)
                {
                    if (depth > 0)
                        --depth;
                    if (started && depth == 0)
                        return std::strcmp(hit, "end") == 0 ? i : std::string::npos;
                    i += n;
                    continue;
                }
                ++depth;
                started = true;
                i += n;
            }
            return std::string::npos;
        }
    } // namespace

    auto SplitSetPath(const std::string& path, std::vector<std::string>& keys) -> bool
    {
        keys.clear();
        size_t i = 0;
        if (path.compare(0, 4, "sets") != 0 || (path.size() > 4 && IsIdentChar(path[4])))
            return false;
        keys.push_back("sets");
        i = 4;
        ReadChain(path, i, keys);
        return i == path.size();
    }

    auto FindSetDefinitions(const std::string& s, const std::vector<std::string>& keys) -> std::vector<SetDefinition>
    {
        std::vector<SetDefinition> out;
        size_t i  = 0;
        int line  = 1;
        auto step = [&](size_t to) {
            for (size_t k = i; k < to && k < s.size(); ++k)
                line += s[k] == '\n' ? 1 : 0;
            i = to;
        };
        while (i < s.size())
        {
            const size_t skip = SkipNonCode(s, i);
            if (skip != i)
            {
                step(skip);
                continue;
            }
            const char prev = i > 0 ? s[i - 1] : ' ';
            if (s.compare(i, 4, "sets") == 0 && !IsIdentChar(prev) && prev != '.' && prev != ':' &&
                (i + 4 >= s.size() || !IsIdentChar(s[i + 4])))
            {
                std::vector<std::string> found{"sets"};
                size_t j = i + 4;
                ReadChain(s, j, found);
                size_t k = j;
                SkipSpaces(s, k);
                if (found == keys && k < s.size() && s[k] == '=' && (k + 1 >= s.size() || s[k + 1] != '='))
                {
                    SetDefinition d;
                    d.begin = i;
                    d.line  = line;
                    size_t v = k + 1;
                    SkipSpaces(s, v);
                    d.end = ExpressionEnd(s, v);
                    out.push_back(d);
                    step(d.end);
                    continue;
                }
                step(j);
                continue;
            }
            step(i + 1);
        }
        return out;
    }

    auto ReplaceRange(const std::string& source, size_t begin, size_t end, const std::string& text) -> std::string
    {
        if (begin > end || end > source.size())
            return source;
        return source.substr(0, begin) + text + source.substr(end);
    }

    auto IsValidUtf8(const std::string& s) -> bool
    {
        size_t i = 0;
        while (i < s.size())
        {
            const auto c = static_cast<unsigned char>(s[i]);
            if (c < 0x80)
            {
                ++i;
                continue;
            }
            // The in-game text box (ImGui, 16-bit characters) keeps U+0000..U+FFFF only: no 4-byte
            // sequences, and no overlong forms or surrogates, which it would rewrite.
            size_t n = 0; // continuation bytes
            if (c >= 0xC2 && c <= 0xDF)
                n = 1;
            else if (c >= 0xE0 && c <= 0xEF)
                n = 2;
            else
                return false;
            if (i + n >= s.size())
                return false;
            const auto c1 = static_cast<unsigned char>(s[i + 1]);
            if ((c == 0xE0 && c1 < 0xA0) || (c == 0xED && c1 >= 0xA0))
                return false;
            for (size_t k = 1; k <= n; ++k)
                if ((static_cast<unsigned char>(s[i + k]) >> 6) != 0x2)
                    return false;
            i += n + 1;
        }
        return true;
    }

    auto CheckLuaSyntax(const std::string& source, const std::string& chunkName) -> std::string
    {
        lua_State* L = luaL_newstate();
        if (L == nullptr)
            return "could not create a Lua state";
        std::string error;
        const std::string name = "@" + chunkName;
        // GearSwap loads files with loadfile, which skips a first line starting with '#' (#!...): do the
        // same, keeping the newline so line numbers in errors still match.
        std::string text = source;
        if (!text.empty() && text[0] == '#')
            text.erase(0, std::min(text.find('\n'), text.size()));
        if (luaL_loadbuffer(L, text.data(), text.size(), name.c_str()) != 0)
            error = lua_tostring(L, -1) != nullptr ? lua_tostring(L, -1) : "syntax error";
        lua_close(L);
        return error;
    }

    auto CanonicalSetPath(const std::string& typed, std::string& path) -> bool
    {
        path.clear();
        std::string s = typed;
        while (!s.empty() && (s.front() == ' ' || s.front() == '\t'))
            s.erase(s.begin());
        while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n'))
            s.pop_back();
        if (s.rfind("sets.", 0) == 0)
            s.erase(0, 5);
        if (s.empty() || s.size() > 48)
            return false;
        std::string built = "sets";
        size_t i          = 0;
        while (i < s.size())
        {
            const size_t dot  = s.find('.', i);
            const std::string part = s.substr(i, dot == std::string::npos ? std::string::npos : dot - i);
            if (part.empty() || !IsIdentStart(part[0]))
                return false;
            for (size_t k = 1; k < part.size(); ++k)
                if (!IsIdentChar(part[k]))
                    return false;
            built += "." + part;
            if (dot == std::string::npos)
                break;
            i = dot + 1;
            if (i >= s.size())
                return false;
        }
        path = std::move(built);
        return true;
    }

    auto FormatSetAssignment(const std::string& path, const std::string slots[16], const std::string& indent) -> std::string
    {
        // The same grouping GearSwap uses for its built-in naked set.
        constexpr int kOrder[16] = {0, 1, 2, 3, 4, 9, 11, 12, 5, 6, 13, 14, 15, 10, 7, 8};
        std::string o            = indent + path + " = {\n";
        for (int row = 0; row < 4; ++row)
        {
            o += indent + "    ";
            for (int col = 0; col < 4; ++col)
            {
                const int slot = kOrder[row * 4 + col];
                const std::string& item = slots[slot];
                o += kSetSlotName[slot];
                o += "=";
                o += LuaQuote(item.empty() ? "empty" : item);
                o += col == 3 ? ",\n" : ", ";
            }
        }
        o += indent + "}\n";
        return o;
    }

    auto InsertSetAssignment(const std::string& source, const std::string& assignment, std::string& out) -> int
    {
        const size_t funcAt = LastGetSetsFunction(source);
        if (funcAt == std::string::npos)
            return 0;
        const size_t endAt = FunctionEnd(source, funcAt);
        if (endAt == std::string::npos)
            return -1;
        std::string body = assignment;
        if (body.empty() || body.back() != '\n')
            body.push_back('\n');
        out = source.substr(0, endAt) + body + source.substr(endAt);
        return 1;
    }

    namespace
    {
        // `block` is "<path> = <value>". True when the value is one { } table with nothing but comments after
        // it; `open` / `close` are its braces. set_combine(...) and other expressions are not tables.
        auto SingleTableValue(const std::string& block, size_t& open, size_t& close) -> bool
        {
            size_t eq = std::string::npos;
            for (size_t i = 0; i < block.size();)
            {
                const size_t skip = SkipNonCode(block, i);
                if (skip != i)
                {
                    i = skip;
                    continue;
                }
                if (block[i] == '=')
                {
                    eq = i;
                    break;
                }
                ++i;
            }
            if (eq == std::string::npos)
                return false;
            size_t i = eq + 1;
            SkipSpaces(block, i);
            if (i >= block.size() || block[i] != '{')
                return false;
            open      = i;
            close     = std::string::npos;
            int depth = 0;
            for (size_t j = i; j < block.size();)
            {
                const size_t skip = SkipNonCode(block, j);
                if (skip != j)
                {
                    j = skip;
                    continue;
                }
                if (block[j] == '{' || block[j] == '(' || block[j] == '[')
                    ++depth;
                else if ((block[j] == '}' || block[j] == ')' || block[j] == ']') && depth > 0)
                {
                    --depth;
                    if (depth == 0 && block[j] == '}')
                    {
                        close = j;
                        break;
                    }
                }
                ++j;
            }
            if (close == std::string::npos)
                return false;
            for (size_t j = close + 1; j < block.size();)
            {
                if (block[j] == ' ' || block[j] == '\t' || block[j] == '\r' || block[j] == '\n')
                {
                    ++j;
                    continue;
                }
                if (block[j] == '-' && j + 1 < block.size() && block[j + 1] == '-')
                {
                    j = SkipNonCode(block, j);
                    continue;
                }
                return false;
            }
            return true;
        }

        // Adds `fields` ("    key=value,\n" lines) before the closing brace of the first table in `out`,
        // putting a comma after the last field when it has none. Edits before the brace can change its
        // position, so it is found again here.
        auto AppendFields(std::string& out, const std::string& fields) -> bool
        {
            size_t brace = std::string::npos;
            int d        = 0;
            for (size_t j = 0; j < out.size();)
            {
                const size_t skip = SkipNonCode(out, j);
                if (skip != j)
                {
                    j = skip;
                    continue;
                }
                if (out[j] == '{')
                    ++d;
                else if (out[j] == '}' && d > 0 && --d == 0)
                {
                    brace = j;
                    break;
                }
                ++j;
            }
            if (brace == std::string::npos)
                return false;
            size_t q = brace;
            while (q > 0 && (out[q - 1] == ' ' || out[q - 1] == '\t' || out[q - 1] == '\r' || out[q - 1] == '\n'))
                --q;
            const bool needComma = q > 0 && out[q - 1] != '{' && out[q - 1] != ',';
            std::string add;
            if (needComma)
                add = ",";
            if (brace > 0 && out[brace - 1] != '\n')
                add += "\n";
            add += fields;
            out.insert(brace, add);
            return true;
        }

        // GearSwap's names for each equipment slot, as runtime.cpp SlotOf reads them (statics.lua slot_map).
        auto SlotOfKey(const std::string& key) -> int
        {
            static const struct
            {
                const char* name;
                int slot;
            } kSlots[] = {{"main", 0}, {"sub", 1}, {"range", 2}, {"ranged", 2}, {"ammo", 3}, {"head", 4}, {"body", 5}, {"hands", 6},
                {"legs", 7}, {"feet", 8}, {"neck", 9}, {"waist", 10}, {"left_ear", 11}, {"ear1", 11}, {"lear", 11}, {"learring", 11},
                {"right_ear", 12}, {"ear2", 12}, {"rear", 12}, {"rearring", 12}, {"left_ring", 13}, {"ring1", 13}, {"lring", 13},
                {"right_ring", 14}, {"ring2", 14}, {"rring", 14}, {"back", 15}};
            std::string k = key;
            for (char& c : k)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            for (const auto& s : kSlots)
                if (k == s.name)
                    return s.slot;
            return -1;
        }

        struct Field
        {
            size_t begin{0}, end{0}; // the value, without surrounding spaces
        };

        // The values of every `name = value` field at the top level of the table [open, close] whose name is one of
        // GearSwap's names for `slot`. A value runs to the next top-level ',' or ';', or the closing brace.
        auto SlotFields(const std::string& block, size_t open, size_t close, int slot) -> std::vector<Field>
        {
            std::vector<Field> found;
            int depth = 1;
            for (size_t j = open + 1; j < close;)
            {
                const size_t skip = SkipNonCode(block, j);
                if (skip != j)
                {
                    j = skip;
                    continue;
                }
                const char c = block[j];
                if (c == '{' || c == '(' || c == '[')
                {
                    ++depth;
                    ++j;
                    continue;
                }
                if ((c == '}' || c == ')' || c == ']') && depth > 0)
                {
                    --depth;
                    ++j;
                    continue;
                }
                const bool wordStart = (std::isalpha(static_cast<unsigned char>(c)) != 0 || c == '_') &&
                                       (j == 0 || (std::isalnum(static_cast<unsigned char>(block[j - 1])) == 0 && block[j - 1] != '_' && block[j - 1] != '.'));
                if (depth != 1 || !wordStart)
                {
                    ++j;
                    continue;
                }
                size_t k = j;
                while (k < close && (std::isalnum(static_cast<unsigned char>(block[k])) != 0 || block[k] == '_'))
                    ++k;
                const std::string name = block.substr(j, k - j);
                size_t e = k;
                SkipSpaces(block, e);
                if (SlotOfKey(name) != slot || e >= close || block[e] != '=' || (e + 1 < close && block[e + 1] == '='))
                {
                    j = k;
                    continue;
                }
                ++e;
                SkipSpaces(block, e);
                Field f;
                f.begin  = e;
                int dep  = 0;
                while (e < close)
                {
                    const size_t sk = SkipNonCode(block, e);
                    if (sk != e)
                    {
                        e = sk;
                        continue;
                    }
                    const char v = block[e];
                    if (v == '{' || v == '(' || v == '[')
                        ++dep;
                    else if ((v == '}' || v == ')' || v == ']') && dep > 0)
                        --dep;
                    else if (dep == 0 && (v == ',' || v == ';'))
                        break;
                    ++e;
                }
                f.end = e;
                while (f.end > f.begin && (block[f.end - 1] == ' ' || block[f.end - 1] == '\t' || block[f.end - 1] == '\r' || block[f.end - 1] == '\n'))
                    --f.end;
                if (f.end > f.begin)
                    found.push_back(f);
                j = e;
            }
            return found;
        }
    } // namespace

    auto MergeEquippedBlock(const std::string& block, const std::string slots[16], std::string& out) -> bool
    {
        size_t tableOpen = 0, tableEnd = 0;
        if (!SingleTableValue(block, tableOpen, tableEnd))
            return false;

        // Slot string values at depth 1: the byte range of the quoted text, not including quotes.
        // npos begin = the key was not a string (left alone). Absent from the map = the key is missing.
        struct Hit
        {
            bool string{false};
            size_t begin{0}, end{0}; // inside the quotes
            char quote{'"'};
        };
        Hit hit[16]{};
        bool seen[16]{};
        int depth = 1;
        for (size_t j = tableOpen + 1; j < tableEnd;)
        {
            const size_t skip = SkipNonCode(block, j);
            if (skip != j)
            {
                j = skip;
                continue;
            }
            const char c = block[j];
            if (c == '{' || c == '(' || c == '[')
            {
                ++depth;
                ++j;
                continue;
            }
            if (c == '}' || c == ')' || c == ']')
            {
                if (depth > 0)
                    --depth;
                ++j;
                continue;
            }
            if (depth == 1)
            {
                for (int slot = 0; slot < 16; ++slot)
                {
                    if (!IsWord(block, j, kSetSlotName[slot]))
                        continue;
                    size_t k = j + std::strlen(kSetSlotName[slot]);
                    SkipSpaces(block, k);
                    if (k >= block.size() || block[k] != '=')
                        break;
                    ++k;
                    SkipSpaces(block, k);
                    seen[slot] = true;
                    if (k < block.size() && (block[k] == '"' || block[k] == '\''))
                    {
                        const char q = block[k];
                        size_t t     = k + 1;
                        std::string value;
                        while (t < block.size() && block[t] != q && block[t] != '\n')
                        {
                            if (block[t] == '\\' && t + 1 < block.size())
                            {
                                value.push_back(block[t + 1]);
                                t += 2;
                            }
                            else
                                value.push_back(block[t++]);
                        }
                        if (t < block.size() && block[t] == q)
                        {
                            hit[slot].string = true;
                            hit[slot].begin  = k + 1;
                            hit[slot].end    = t;
                            hit[slot].quote  = q;
                        }
                    }
                    break;
                }
            }
            ++j;
        }

        struct Edit
        {
            size_t begin, end;
            std::string text;
        };
        std::vector<Edit> edits;
        std::string missing;
        for (int slot = 0; slot < 16; ++slot)
        {
            if (slots[slot].empty())
                continue;
            if (!seen[slot])
            {
                missing += "    ";
                missing += kSetSlotName[slot];
                missing += "=";
                missing += LuaQuote(slots[slot]);
                missing += ",\n";
                continue;
            }
            if (!hit[slot].string)
                continue;
            std::string value;
            for (size_t t = hit[slot].begin; t < hit[slot].end; ++t)
            {
                if (block[t] == '\\' && t + 1 < hit[slot].end)
                {
                    value.push_back(block[t + 1]);
                    ++t;
                }
                else
                    value.push_back(block[t]);
            }
            if (!IsEmptyItem(value))
                continue;
            edits.push_back(Edit{hit[slot].begin - 1, hit[slot].end + 1, LuaQuote(slots[slot])});
        }
        if (edits.empty() && missing.empty())
        {
            out = block;
            return true;
        }
        std::sort(edits.begin(), edits.end(), [](const Edit& a, const Edit& b) { return a.begin > b.begin; });
        out = block;
        for (const auto& e : edits)
        {
            if (e.begin > e.end || e.end > out.size())
                return false;
            out.replace(e.begin, e.end - e.begin, e.text);
        }
        if (!missing.empty() && !AppendFields(out, missing))
            return false;
        return true;
    }

    auto SetSlotInBlock(const std::string& block, int slot, const std::string& name, std::string& out) -> bool
    {
        if (slot < 0 || slot >= 16)
            return false;
        size_t open = 0, close = 0;
        if (!SingleTableValue(block, open, close))
            return false;
        const std::string value = name.empty() || IsEmptyItem(name) ? std::string("empty") : LuaQuote(name);
        std::string text = block;
        const auto at    = SlotFields(block, open, close, slot);
        if (!at.empty())
        {
            // Every name GearSwap reads for this slot gets the piece, last first so earlier offsets hold.
            for (size_t n = at.size(); n-- > 0;)
                text.replace(at[n].begin, at[n].end - at[n].begin, value);
        }
        else if (!AppendFields(text, std::string("    ") + kSetSlotName[slot] + "=" + value + ",\n"))
            return false;
        out = std::move(text);
        return true;
    }

    auto StatementSpan(const std::string& source, size_t begin, size_t end) -> std::pair<size_t, size_t>
    {
        if (begin > end || end > source.size())
            return {begin, end};
        size_t b = begin;
        while (b > 0 && source[b - 1] != '\n' && (source[b - 1] == ' ' || source[b - 1] == '\t'))
            --b;
        const bool lineStart = b == 0 || source[b - 1] == '\n';
        size_t k             = end;
        while (k < source.size() && (source[k] == ' ' || source[k] == '\t' || source[k] == '\r'))
            ++k;
        if (k < source.size() && source[k] == ';')
            ++k;
        const size_t after = k;
        while (k < source.size() && (source[k] == ' ' || source[k] == '\t' || source[k] == '\r'))
            ++k;
        if (k + 1 < source.size() && source[k] == '-' && source[k + 1] == '-')
            while (k < source.size() && source[k] != '\n')
                ++k;
        bool restBlank = true;
        for (size_t i = after; i < k; ++i)
            if (source[i] != ' ' && source[i] != '\t' && source[i] != '\r')
                restBlank = false;
        if (lineStart && restBlank)
        {
            if (k < source.size() && source[k] == '\n')
                ++k;
            return {b, k};
        }
        return {begin, after};
    }

    auto UserFileToLoad(const std::string& loaded, const std::string& edited) -> std::string
    {
        if (!loaded.empty())
            return loaded;
        return edited;
    }
} // namespace farplaneui::gearswap
