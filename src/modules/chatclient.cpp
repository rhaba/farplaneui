/**
 * Game chat palette and Chat Filters.
 *
 * The palette is two client tables. One maps a chat mode to a palette index. The other maps that
 * index to a packed color. A color is scaled so its brightest channel stays against a floor of 128.
 *
 * Filter values are the game's config records. Record stride is 0x2C. The value sits in the third
 * dword. It is kept when the second dword is the record id, the fourth is 4 or 5, and the seventh
 * is 0. Records 0x32 and 0x33 are hide bits. The bit number is the dictionary entry's first byte
 * once that entry's client name is known. Say, shout, yell, tell, party, linkshell, and emote each
 * have one checkbox and two log modes. Own shout is mode 2 and everyone else's shout is mode 10.
 * Until a name binds the checkbox, either bit hides both lines. Record 0x34 is hold, indexed by
 * the entry's second byte. The dictionary fingerprint is the two bytes at table+0x20.
 * Log routing reads Window 1. Record 0xB9 is the Chat mask and 0xBA is For Self, For Others,
 * and System. A set bit shows that row. A mask of 0 is unset and the line stays shown.
 * Speech modes are named below. Any other mode uses the
 * palette slot the client gave it, which is the same id as that row in the font-color menu.
 * A mode with no row stays shown. Window 2 is not consulted.
 */
#include "chatclient.hpp"
#include "../chatcolours.hpp"

#include "../host/host.hpp"

#include <cstdio>
#include <cstring>
#include <unordered_map>

namespace farplaneui
{
    namespace
    {
        auto Image(uintptr_t& base, uintptr_t& size) -> bool
        {
            const HMODULE m = ::GetModuleHandleA("FFXiMain.dll");
            if (m == nullptr)
                return false;
            base            = reinterpret_cast<uintptr_t>(m);
            const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
            const auto* nt  = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + static_cast<uintptr_t>(dos->e_lfanew));
            size            = nt->OptionalHeader.SizeOfImage;
            return size > 4;
        }

        auto Unique(uintptr_t base, uintptr_t size, const char* pattern) -> uintptr_t
        {
            // Code doesn't move while FFXiMain is loaded, so each pattern is searched once per image. The retries
            // after login (filters not ready yet) then only re-read the data, without two full passes over
            // FFXiMain per pattern on the game thread. Keyed by the literal's address; game thread only.
            static uintptr_t cachedBase = 0;
            static std::unordered_map<const char*, uintptr_t> cache;
            if (cachedBase != base)
                cache.clear(), cachedBase = base;
            if (const auto it = cache.find(pattern); it != cache.end())
                return it->second;
            const uintptr_t at  = host::FindPattern(base, size, pattern, 0, 0);
            const uintptr_t one = at != 0 && host::FindPattern(base, size, pattern, 0, 1) == 0 ? at : 0;
            cache.emplace(pattern, one);
            return one;
        }

        auto ReadU32(uintptr_t address, uint32_t& out) -> bool
        {
            if (address == 0)
                return false;
            __try
            {
                out = *reinterpret_cast<const uint32_t*>(address);
                return true;
            }
            __except (EXCEPTION_EXECUTE_HANDLER)
            {
                return false;
            }
        }

        auto ReadU8(uintptr_t address, uint8_t& out) -> bool
        {
            if (address == 0)
                return false;
            __try
            {
                out = *reinterpret_cast<const uint8_t*>(address);
                return true;
            }
            __except (EXCEPTION_EXECUTE_HANDLER)
            {
                return false;
            }
        }

        auto Inside(uintptr_t base, uintptr_t size, uintptr_t address, uintptr_t bytes) -> bool
        {
            return address >= base && bytes <= size && address - base <= size - bytes;
        }

        // The client's colours are D3DCOLOR (0xAARRGGBB: blue in the low byte), at half intensity (0x80 = full).
        // Read with red in the low byte, every chat colour came out with red and blue swapped (yell blue, not coral).
        auto ScaleColor(uint32_t packed) -> Rgba
        {
            const uint32_t b     = packed & 0xFFu;
            const uint32_t g     = (packed >> 8) & 0xFFu;
            const uint32_t r     = (packed >> 16) & 0xFFu;
            uint32_t scale       = 0x80u;
            if (r > scale)
                scale = r;
            if (g > scale)
                scale = g;
            if (b > scale)
                scale = b;
            const auto ch = [scale](uint32_t c) { return static_cast<float>((c * 255u) / scale) / 255.0f; };
            return Rgba{ch(r), ch(g), ch(b), 1.0f};
        }

        // The other log mode that shares this checkbox. 0 means there is no pair.
        auto SpeechTwin(unsigned mode) -> unsigned
        {
            switch (mode)
            {
                case 1: return 9;
                case 9: return 1;
                case 2: return 10;
                case 10: return 2;
                case 3: return 11;
                case 11: return 3;
                case 4: return 12;
                case 12: return 4;
                case 5: return 13;
                case 13: return 5;
                case 6: return 14;
                case 14: return 6;
                case 7: return 15;
                case 15: return 7;
                default: return 0;
            }
        }

        // Chat mask (record 0) or the For Self / For Others / System mask (record 1).
        // False means this mode has no log row, so the line stays shown.
        auto KnownRow(unsigned mode, unsigned& record, unsigned& bit) -> bool
        {
            record = 0;
            switch (mode)
            {
                case 1: case 9: bit = 0; return true;                 // Say
                case 4: case 12: bit = 1; return true;                // Tell
                case 5: case 13: bit = 2; return true;                // Party
                case 6: case 14: case 205: bit = 3; return true;      // Linkshell
                case 213: case 214: case 217: bit = 4; return true;   // Linkshell 2
                case 211: case 212: bit = 6; return true;             // Unity
                case 7: case 15: bit = 7; return true;                // Emotes
                case 142: case 144: case 152: case 210: bit = 9; return true; // NPC conversations
                case 2: case 10: bit = 10; return true;               // Shout
                case 3: case 11: bit = 11; return true;               // Yell
                case 219: case 220: bit = 12; return true;            // Assist J
                case 221: case 222: bit = 13; return true;            // Assist E
                default: return false;
            }
        }

        // Font-color slot id for a row that is not one of the speech modes above.
        auto SlotRow(unsigned slot, unsigned& record, unsigned& bit) -> bool
        {
            record = 0;
            switch (slot)
            {
                case 0x11: bit = 8; return true; // Messages
                case 0x8E: bit = 9; return true; // NPC conversations
                default: break;
            }
            record = 1;
            switch (slot)
            {
                case 0x1E: bit = 1; return true;  // HP/MP you recover
                case 0x1C: bit = 2; return true;  // HP/MP you lose
                case 0x38: bit = 3; return true;  // Beneficial effects you receive
                case 0x39: bit = 4; return true;  // Detrimental effects you receive
                case 0x3B: bit = 5; return true;  // Effects you resist
                case 0x1D: bit = 6; return true;  // Effects you evade
                case 0x16: bit = 7; return true;  // HP/MP others recover
                case 0x14: bit = 8; return true;  // HP/MP others lose
                case 0x3C: bit = 9; return true;  // Beneficial effects others receive
                case 0x3D: bit = 10; return true; // Detrimental effects others receive
                case 0x3F: bit = 11; return true; // Effects others resist
                case 0x15: bit = 12; return true; // Effects others evade
                case 0x32: bit = 13; return true; // Standard battle messages
                case 0x08: bit = 14; return true; // Calls for help
                case 0x79: bit = 15; return true; // Basic system messages
                default: return false;
            }
        }

        auto HideBit(uint32_t low, uint32_t high, unsigned bit) -> bool
        {
            if (bit < 0x1Eu)
                return ((low >> bit) & 1u) != 0u;
            if (bit - 0x1Eu < 0x20u)
                return ((high >> (bit - 0x1Eu)) & 1u) != 0u;
            return false;
        }

        // 1 = cdecl, 2 = stdcall with two arguments, 0 = not recognized, -1 = unreadable.
        auto NameConv(uintptr_t fn) -> int
        {
            uint8_t code[0x120]{};
            __try
            {
                const auto* p = reinterpret_cast<const uint8_t*>(fn);
                for (int i = 0; i < 0x120; ++i)
                    code[i] = p[i];
            }
            __except (EXCEPTION_EXECUTE_HANDLER)
            {
                return -1;
            }
            for (int i = 0x17; i + 4 < 0x120; ++i)
            {
                if (code[i] == 0x5F && code[i + 1] == 0x5E && code[i + 2] == 0xC3)
                    return 1;
                if (code[i] == 0x5F && code[i + 1] == 0x5E && code[i + 2] == 0xC2 && code[i + 3] == 0x08 && code[i + 4] == 0x00)
                    return 2;
            }
            return 0;
        }

        // 1 = copied a name, 0 = no name, -1 = the call faulted.
        auto CallName(uintptr_t fn, int conv, int id, char* buf, int cap) -> int
        {
            if (buf == nullptr || cap < 2)
                return 0;
            buf[0] = '\0';
            __try
            {
                const char* s = nullptr;
                if (conv == 1)
                    s = reinterpret_cast<const char* (__cdecl*)(int, int)>(fn)(0x0B, id);
                else
                    s = reinterpret_cast<const char* (__stdcall*)(int, int)>(fn)(0x0B, id);
                if (s == nullptr)
                    return 0;
                int n = 0;
                while (n < cap - 1 && s[n] != '\0')
                {
                    buf[n] = s[n];
                    ++n;
                }
                buf[n] = '\0';
                return n > 0 ? 1 : 0;
            }
            __except (EXCEPTION_EXECUTE_HANDLER)
            {
                buf[0] = '\0';
                return -1;
            }
        }

        struct Channel
        {
            const char* name;
            int outgoing;
            int incoming;
        };

        // The client's menu label for that one checkbox, then the two log modes it covers.
        constexpr Channel kChannels[] = {
            {"Say", 1, 9},
            {"Shout", 2, 10},
            {"Yell", 3, 11},
            {"Tell", 4, 12},
            {"Party", 5, 13},
            {"Linkshell", 6, 14},
            {"Emote", 7, 15},
            {"Emotes", 7, 15},
        };

        auto ChannelOf(const char* name) -> const Channel*
        {
            if (name == nullptr || name[0] == '\0' || std::strlen(name) > 24)
                return nullptr;
            for (const Channel& c : kChannels)
                if (::_stricmp(name, c.name) == 0)
                    return &c;
            return nullptr;
        }
    } // namespace

    void GameChat::Scan(std::string& report)
    {
        palette_ = false;
        filters_ = false;
        dictOk_  = false;
        records_ = 0;
        has_.fill(0);
        hasIndex_.fill(0);
        hasSwatch_.fill(0);
        hasSlot_.fill(0);
        hasBit_.fill(0);
        dict_.clear();
        dictLog_.clear();
        report.clear();

        if (!Image(image_, imageBytes_))
        {
            report = "FFXiMain.dll is not loaded.\n";
            return;
        }

        int modes = 0;
        int dicts = 0;
        palette_  = ReadPalette(modes);
        filters_  = ReadFilters();
        dictOk_   = ReadDict(dicts);
        int swatches = 0;
        int indexes  = 0;
        for (uint8_t h : hasSwatch_)
            swatches += h != 0 ? 1 : 0;
        for (uint8_t h : hasIndex_)
            indexes += h != 0 ? 1 : 0;

        char line[180]{};
        std::snprintf(line, sizeof(line), "palette %s (%d modes, %d swatches, %d index colors)\n", palette_ ? "found" : "missing", modes, swatches, indexes);
        report += line;
        // Each Font Colors line's colour as read (own mode / incoming mode), to check against the game's menu.
        if (palette_)
        {
            auto hex = [this](int mode) -> std::string {
                Rgba c{};
                if (!Color(mode, c))
                    return "-";
                char h[8]{};
                std::snprintf(h, sizeof(h), "%02X%02X%02X", static_cast<unsigned>(c.r * 255.0f + 0.5f), static_cast<unsigned>(c.g * 255.0f + 0.5f),
                    static_cast<unsigned>(c.b * 255.0f + 0.5f));
                return h;
            };
            report += "font colors:";
            for (const auto& l : chatcolours::kLines)
                report += std::string(" ") + l.key + "=" + hex(l.mode) + (l.other != 0 ? "/" + hex(l.other) : "");
            report += "\n";
        }
        std::snprintf(line, sizeof(line), "filters %s\n", filters_ ? "found" : "missing");
        report += line;
        std::snprintf(line, sizeof(line), "message table %s (%d entries)\n", dictOk_ ? "found" : "missing", dicts);
        report += line;
        if (dictOk_)
        {
            if (hasBit_[2] != 0)
                std::snprintf(line, sizeof(line), "shout checkbox bit %02X\n", bit_[2]);
            else
                std::snprintf(line, sizeof(line), "shout checkbox not named; modes 2 and 10 share a bit\n");
            report += line;
            report += dictLog_;
        }
        else if (!dictLog_.empty())
            report += dictLog_;
        if (filters_)
        {
            uint32_t a = 0, b = 0, h = 0;
            const bool okA = Record(0x32, a);
            const bool okB = Record(0x33, b);
            const bool okH = Record(0x34, h);
            std::snprintf(line, sizeof(line), "hide %08X / %08X  hold %08X\n", okA ? a : 0u, okB ? b : 0u, okH ? h : 0u);
            report += line;
            uint32_t chatMask = 0, selfMask = 0;
            const bool okChat = Record(0xB9, chatMask);
            const bool okSelf = Record(0xBA, selfMask);
            int named = 0;
            for (unsigned m = 0; m < 256; ++m)
            {
                unsigned record = 0, bit = 0;
                if (KnownRow(m, record, bit) || (hasSlot_[m] != 0 && SlotRow(slot_[m], record, bit)))
                    ++named;
            }
            std::snprintf(line, sizeof(line), "log window 1 chat %s %08X  self %s %08X  named %d\n",
                okChat ? "found" : "missing", okChat ? chatMask : 0u,
                okSelf ? "found" : "missing", okSelf ? selfMask : 0u, named);
            report += line;
        }
        report += filters_ ? "Native log hides for lines this window keeps.\n"
                           : "Native log stays up until the filter records are found.\n";
    }

    auto GameChat::Color(int mode, Rgba& out) const -> bool
    {
        const unsigned m = static_cast<unsigned>(mode) & 0xFFu;
        if (!palette_ || has_[m] == 0)
            return false;
        out = color_[m];
        return true;
    }

    auto GameChat::Slot(int mode, uint8_t& out) const -> bool
    {
        const unsigned m = static_cast<unsigned>(mode) & 0xFFu;
        if (!palette_ || hasSlot_[m] == 0)
            return false;
        out = slot_[m];
        return true;
    }

    auto GameChat::Swatch(uint8_t index, Rgba& out) const -> bool
    {
        if (index >= hasSwatch_.size() || hasSwatch_[index] == 0)
            return false;
        out = swatch_[index];
        return true;
    }

    auto GameChat::Index(uint8_t index, Rgba& out) const -> bool
    {
        if (hasIndex_[index] == 0)
            return false;
        out = index_[index];
        return true;
    }

    auto GameChat::Decide(int mode) const -> int
    {
        if (!filters_ || records_ == 0)
            return 0;
        const unsigned m = static_cast<unsigned>(mode) & 0xFFu;
        // 0x33 is the cumulative system level, which needs the line's own level. A named checkbox
        // can still hide a high mode. Anything else above 0x3D has no hide bit.
        if (m == 0x33u || (m > 0x3Du && hasBit_[m] == 0))
            return 0;
        uint32_t low = 0, high = 0, hold = 0;
        if (!Record(0x32, low) || !Record(0x33, high) || !Record(0x34, hold))
            return 0;
        const bool named = hasBit_[m] != 0;
        const unsigned bit = named ? bit_[m] : m;
        bool hidden = HideBit(low, high, bit);
        // One Shout checkbox. Own shout arrives as mode 2 and does not set that bit by itself.
        if (!hidden && !named)
        {
            const unsigned twin = SpeechTwin(m);
            if (twin != 0)
                hidden = HideBit(low, high, twin);
        }
        if (hidden)
            return 1;
        if (!dictOk_)
            return 0;
        if (named)
            return subFor_[m] <= 10 && ((hold >> subFor_[m]) & 1u) != 0u ? 2 : 0;
        int matches = 0;
        uint8_t sub = 0;
        for (const Entry& e : dict_)
        {
            if (e.kind != m)
                continue;
            ++matches;
            sub = e.sub;
        }
        if (matches == 1 && sub <= 10 && ((hold >> sub) & 1u) != 0u)
            return 2;
        return 0;
    }

    auto GameChat::Routed(int mode) const -> bool
    {
        if (!filters_ || records_ == 0)
            return true;
        const unsigned m = static_cast<unsigned>(mode) & 0xFFu;
        unsigned record = 0, bit = 0;
        const bool named = KnownRow(m, record, bit) || (hasSlot_[m] != 0 && SlotRow(slot_[m], record, bit));
        if (!named)
            return true;
        uint32_t value = 0;
        // Window 1. A set bit shows the row. A missing record leaves the line shown.
        // A mask of 0 is the unset log on this client: the game still draws those lines.
        // Treating it as every box off hid incoming tells and says (2026-11-05).
        if (!Record(0xB9u + record, value) || value == 0)
            return true;
        return ((value >> (bit & 31u)) & 1u) != 0u;
    }

    auto GameChat::Record(uint32_t id, uint32_t& value) const -> bool
    {
        if (records_ == 0 || id > 0xFFu)
            return false;
        const uintptr_t at = records_ + static_cast<uintptr_t>(id) * 0x2Cu;
        uint32_t f[8]{};
        for (int i = 0; i < 8; ++i)
            if (!ReadU32(at + static_cast<uintptr_t>(i) * 4u, f[i]))
                return false;
        const uint32_t cap = id == 0x35u ? 3u : (id == 0x47u ? 1u : 0xFFFFFFFFu);
        if (f[1] != id || (f[3] != 4 && f[3] != 5) || f[6] != 0 || f[2] > cap)
            return false;
        value = f[2];
        return true;
    }

    auto GameChat::ReadPalette(int& modes) -> bool
    {
        modes = 0;
        has_.fill(0);
        hasIndex_.fill(0);
        hasSwatch_.fill(0);
        hasSlot_.fill(0);
        const uintptr_t modeFn = Unique(image_, imageBytes_,
            "A1????????33C96685C07418668B542404663BC27411668B048D????????416685C075ED33C0C3");
        const uintptr_t colorFn = Unique(image_, imageBytes_,
            "A0????????33C984C0741A0FBF54240425FF0000003BC274128A04CD????????4184C075EBB880808080C3");
        uint32_t modeTable = 0, colorTable = 0;
        if (modeFn != 0 && colorFn != 0 && ReadU32(modeFn + 1, modeTable) && ReadU32(colorFn + 1, colorTable) &&
            Inside(image_, imageBytes_, modeTable, 4) && Inside(image_, imageBytes_, colorTable, 8))
        {
            for (uintptr_t off = 0; off < 0x800; off += 8)
            {
                if (!Inside(image_, imageBytes_, colorTable + off, 8))
                    break;
                uint32_t id = 0, packed = 0;
                if (!ReadU32(colorTable + off, id) || !ReadU32(colorTable + off + 4, packed))
                    break;
                if (id == 0)
                    break;
                if (id < hasIndex_.size() && hasIndex_[id] == 0)
                {
                    index_[id]    = ScaleColor(packed);
                    hasIndex_[id] = 1;
                }
            }

            for (uintptr_t off = 0; off < 0x400; off += 4)
            {
                if (!Inside(image_, imageBytes_, modeTable + off, 4))
                    break;
                uint32_t rec = 0;
                if (!ReadU32(modeTable + off, rec))
                    break;
                const unsigned mode = rec & 0xFFFFu;
                if (mode == 0)
                    break;
                const unsigned index = (rec >> 16) & 0xFFu;
                if (mode < has_.size() && has_[mode] == 0 && index < hasIndex_.size() && hasIndex_[index] != 0)
                {
                    color_[mode]    = index_[index];
                    has_[mode]      = 1;
                    slot_[mode]     = static_cast<uint8_t>(index);
                    hasSlot_[mode]  = 1;
                    ++modes;
                }
            }
        }

        // 17-entry table used by the 0x1E color escape. A zero entry is left empty.
        const uintptr_t swatchFn = Unique(image_, imageBytes_,
            "0FBF4424049933C22BC283F8117D088B0485????????C389442404E9????????");
        uint32_t swatchTable = 0;
        if (swatchFn != 0 && ReadU32(swatchFn + 0x12, swatchTable) && Inside(image_, imageBytes_, swatchTable, 17u * 4u))
        {
            for (unsigned i = 0; i < hasSwatch_.size(); ++i)
            {
                uint32_t packed = 0;
                if (!ReadU32(swatchTable + static_cast<uintptr_t>(i) * 4u, packed) || packed == 0)
                    continue;
                swatch_[i]    = ScaleColor(packed);
                hasSwatch_[i] = 1;
            }
        }
        bool anySwatch = false;
        bool anyIndex  = false;
        for (uint8_t h : hasSwatch_)
            anySwatch = anySwatch || h != 0;
        for (uint8_t h : hasIndex_)
            anyIndex = anyIndex || h != 0;
        return modes > 0 || anySwatch || anyIndex;
    }

    auto GameChat::ReadFilters(void) -> bool
    {
        const uintptr_t at = Unique(image_, imageBytes_, "8B0D????????85C974108B4424088B5424045052E8????????C383C8FFC3");
        uint32_t global = 0, object = 0, table = 0;
        if (at == 0 || !ReadU32(at + 2, global) || !Inside(image_, imageBytes_, global, 4))
            return false;
        if (!ReadU32(global, object) || object < 0x10000u || !ReadU32(object + 4, table) || table < 0x10000u)
            return false;
        records_ = table;
        uint32_t unused = 0;
        const bool ok = Record(0x32, unused) && Record(0x33, unused) && Record(0x34, unused);
        if (!ok)
            records_ = 0;
        return ok;
    }

    auto GameChat::ReadDict(int& count) -> bool
    {
        count = 0;
        dict_.clear();
        hasBit_.fill(0);
        dictLog_.clear();
        const uintptr_t at = Unique(image_, imageBytes_, "56578B7C240C8BF18A04BD????????3C3375558A04BD????????84C07D1A");
        uint32_t table = 0;
        if (at == 0 || !ReadU32(at + 0x0B, table) || !Inside(image_, imageBytes_, table, 0xDCu))
        {
            dictLog_ = "message table signature missed\n";
            return false;
        }
        // Entry 8, bytes 0 and 1. Four bytes per entry puts that at table+0x20.
        uint8_t fingerA = 0, fingerB = 0;
        if (!ReadU8(table + 0x20, fingerA) || !ReadU8(table + 0x21, fingerB) || fingerA != 3 || fingerB != 5)
        {
            dictLog_ = "message table fingerprint did not match\n";
            return false;
        }

        dict_.reserve(0x37);
        for (int i = 0; i < 0x37; ++i)
        {
            const uintptr_t e = table + static_cast<uintptr_t>(i) * 4u;
            uint32_t rec = 0;
            if (!ReadU32(e, rec))
            {
                dict_.clear();
                dictLog_ = "message table unreadable\n";
                return false;
            }
            const uint8_t kind = static_cast<uint8_t>(rec & 0xFFu);
            const uint8_t sub  = static_cast<uint8_t>((rec >> 8) & 0xFFu);
            const uint16_t id  = static_cast<uint16_t>((rec >> 16) & 0xFFFFu);
            if (kind > 0x33 || static_cast<uint8_t>(sub + 3) > 0x0E || (kind != 0x33 && static_cast<int8_t>(sub) < 0) || id >= 0x1000)
            {
                dict_.clear();
                char why[80]{};
                std::snprintf(why, sizeof(why), "message table rejected at entry %d\n", i);
                dictLog_ = why;
                return false;
            }
            dict_.push_back(Entry{kind, sub, id});
            ++count;
        }

        const uintptr_t nameFn = Unique(image_, imageBytes_, "56578B7C240C33F6393CF5????????74144683FE1C72F1");
        const int conv = nameFn != 0 ? NameConv(nameFn) : 0;
        bool namesLive = conv == 1 || conv == 2;
        if (nameFn == 0)
            dictLog_ += "message names signature missed\n";
        else if (conv == 0)
            dictLog_ += "message names calling convention not recognized\n";
        else if (conv < 0)
            dictLog_ += "message names unreadable\n";

        for (int i = 0; i < static_cast<int>(dict_.size()); ++i)
        {
            const Entry& e = dict_[static_cast<size_t>(i)];
            char name[64]{};
            if (namesLive)
            {
                const int got = CallName(nameFn, conv, static_cast<int>(e.id), name, static_cast<int>(sizeof(name)));
                if (got < 0)
                {
                    namesLive = false;
                    name[0] = '\0';
                    dictLog_ += "message name call faulted\n";
                }
            }
            const Channel* channel = ChannelOf(name);
            if (channel != nullptr)
            {
                if (hasBit_[static_cast<unsigned>(channel->outgoing)] == 0)
                {
                    bit_[static_cast<unsigned>(channel->outgoing)]    = e.kind;
                    subFor_[static_cast<unsigned>(channel->outgoing)] = e.sub;
                    hasBit_[static_cast<unsigned>(channel->outgoing)] = 1;
                }
                if (hasBit_[static_cast<unsigned>(channel->incoming)] == 0)
                {
                    bit_[static_cast<unsigned>(channel->incoming)]    = e.kind;
                    subFor_[static_cast<unsigned>(channel->incoming)] = e.sub;
                    hasBit_[static_cast<unsigned>(channel->incoming)] = 1;
                }
            }
            char row[160]{};
            std::snprintf(row, sizeof(row), "e%02d kind=%02X sub=%02X id=%04X %s\n", i, e.kind, e.sub, e.id, name);
            dictLog_ += row;
        }
        return true;
    }
} // namespace farplaneui
