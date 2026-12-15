/**
 * Farplane UI - action packet (0x028) decoder, shared by every module.
 *
 * The host decodes each 0x028 once (plugin::HandleIncomingPacket) and passes the result to the modules
 * through Context::action, instead of every module walking the bits itself.
 *
 * Bit 0 = first bit of the packet (including its 4-byte header). Fields are LSB first.
 *   header   actor @40 (32)  target count @72 (6)  category @82 (4)  param @86 (16)  recast @118 (32)
 *   targets  from @150: id (32), action count (4), then that many actions
 *   action   reaction 5, animation 12, effect 7, stagger 3, param 17, message 10, unknown 31,
 *            additional-effect flag 1 [+ kind 10 (low 6 bits used), param 17, message 10],
 *            spikes flag 1 [+ kind 10, param 14, message 10]
 * The walk stops a target / action as soon as its start lies past the end of the packet; fields that
 * run past the end read as 0. This matches what the modules did with their own copies.
 *
 * For categories 7 (TP move "readies") and 8 (spell) the header param says what happened:
 *   24931 = started, 28787 = interrupted.
 */

#ifndef FARPLANEUI_ACTION_HPP_INCLUDED
#define FARPLANEUI_ACTION_HPP_INCLUDED

#if defined(_MSC_VER) && (_MSC_VER >= 1020)
#pragma once
#endif

#include <cstdint>
#include <cstring>

namespace farplaneui::action
{
    constexpr uint32_t kStart       = 24931;
    constexpr uint32_t kInterrupted = 28787;

    enum Category : uint8_t
    {
        kMeleeAttack = 1,
        kRangedFinish = 2,
        kWeaponSkill = 3,
        kSpellFinish = 4,
        kItemFinish  = 5,
        kJobAbility  = 6,
        kTpMoveStart = 7, // weapon skill / monster TP move "readies"
        kSpellStart  = 8,
        kItemStart   = 9,
        kMobTpFinish = 11,
        kPetFinish   = 13, // pet / avatar move
    };
    // Categories that end a cast or TP move started with category 7 / 8: a spell, a monster TP move, a player or
    // trust weapon skill (7 start, 3 finish) and a pet / avatar move.
    constexpr auto EndsCast(uint32_t category) -> bool
    {
        return category == kSpellFinish || category == kMobTpFinish || category == kWeaponSkill || category == kPetFinish;
    }

    constexpr uint32_t kMaxTargets = 64; // the count is 6 bits
    constexpr uint32_t kMaxActions = 16; // per target; the count is 4 bits

    struct Action
    {
        uint8_t reaction{0};
        uint16_t animation{0};
        uint8_t effect{0};
        uint8_t stagger{0};
        uint32_t param{0};
        uint16_t message{0};
        bool hasAdd{false};      // additional effect (proc, skillchain, ...)
        uint8_t addKind{0};      // low 6 bits of its 10-bit kind field
        uint32_t addParam{0};
        uint16_t addMessage{0};
        bool hasSpikes{false};
        uint16_t spikesKind{0};
        uint16_t spikesParam{0};
        uint16_t spikesMessage{0};
    };

    struct Target
    {
        uint32_t id{0};           // server id
        uint8_t declared{0};      // action count in the packet
        uint8_t count{0};         // actions actually decoded (fewer if the packet ends early)
        uint16_t first{0};        // index of its first action in Packet::actions
    };

    struct Packet
    {
        uint32_t actor{0};        // server id
        uint8_t targetCount{0};   // as the header says
        uint8_t category{0};
        uint16_t param{0};        // 16 bits at 86: spell / ability / weapon skill id, or start / interrupted
        uint32_t paramWide{0};    // 17 bits at 86, as mod_castbar / mod_party / mod_recast / mod_shadows read it
        uint32_t recast{0};       // 32 bits at 118

        // The first target and its first action read at their fixed offsets (150 / 186), whatever the
        // counts say: mod_castbar, mod_crankwatch, mod_party, mod_shadows and mod_skillchain read these.
        uint32_t firstTargetId{0};
        Action firstAction{};

        uint8_t targetsDecoded{0};
        Target targets[kMaxTargets]{};
        uint16_t actionsDecoded{0};
        Action actions[kMaxTargets * kMaxActions]{};

        auto ActionOf(const Target& t, const uint32_t i) const -> const Action& { return actions[t.first + i]; }
    };

    // count (<= 32) bits at pos, LSB first; bytes past the end read as 0.
    inline auto ReadBits(const uint8_t* data, const uint32_t size, const uint32_t pos, const uint32_t count) -> uint32_t
    {
        const uint32_t byte  = pos >> 3;
        const uint32_t shift = pos & 7u;
        uint64_t v           = 0;
        if (size >= 8 && byte <= size - 8)
            std::memcpy(&v, data + byte, 8); // fast path: one unaligned load (x86 is little-endian)
        else
        {
            const uint32_t need = (shift + count + 7u) >> 3; // at most 5 bytes
            for (uint32_t i = 0; i < need && byte + i < size; ++i)
                v |= static_cast<uint64_t>(data[byte + i]) << (8u * i);
        }
        v >>= shift;
        return count >= 32 ? static_cast<uint32_t>(v) : static_cast<uint32_t>(v & ((1ull << count) - 1ull));
    }

    // 57 bits starting at pos (bit 0 of the result = bit pos); bytes past the end read as 0.
    inline auto Window(const uint8_t* data, const uint32_t size, const uint32_t pos) -> uint64_t
    {
        const uint32_t byte = pos >> 3;
        uint64_t v          = 0;
        if (size >= 8 && byte <= size - 8)
            std::memcpy(&v, data + byte, 8);
        else
            for (uint32_t i = 0; i < 8 && byte + i < size; ++i)
                v |= static_cast<uint64_t>(data[byte + i]) << (8u * i);
        return v >> (pos & 7u);
    }

    inline auto Field(const uint64_t w, const uint32_t at, const uint32_t count) -> uint32_t
    {
        return static_cast<uint32_t>((w >> at) & ((1ull << count) - 1ull));
    }

    // One action starting at pos; returns the position after it. Each contiguous run of fields is read
    // with one window: reaction..message (54 bits), the additional effect (1 + 37), the spikes (1 + 34).
    inline auto ReadAction(const uint8_t* d, const uint32_t size, uint32_t pos, Action& a) -> uint32_t
    {
        const uint64_t w = Window(d, size, pos);
        a.reaction       = static_cast<uint8_t>(Field(w, 0, 5));
        a.animation      = static_cast<uint16_t>(Field(w, 5, 12));
        a.effect         = static_cast<uint8_t>(Field(w, 17, 7));
        a.stagger        = static_cast<uint8_t>(Field(w, 24, 3));
        a.param          = Field(w, 27, 17);
        a.message        = static_cast<uint16_t>(Field(w, 44, 10));
        pos += 27 + 17 + 10 + 31;

        const uint64_t add = Window(d, size, pos++);
        a.hasAdd           = (add & 1u) != 0;
        a.addKind          = a.hasAdd ? static_cast<uint8_t>(Field(add, 1, 6)) : 0;
        a.addParam         = a.hasAdd ? Field(add, 11, 17) : 0;
        a.addMessage       = a.hasAdd ? static_cast<uint16_t>(Field(add, 28, 10)) : 0;
        if (a.hasAdd)
            pos += 10 + 17 + 10;

        const uint64_t sp = Window(d, size, pos++);
        a.hasSpikes       = (sp & 1u) != 0;
        a.spikesKind      = a.hasSpikes ? static_cast<uint16_t>(Field(sp, 1, 10)) : 0;
        a.spikesParam     = a.hasSpikes ? static_cast<uint16_t>(Field(sp, 11, 14)) : 0;
        a.spikesMessage   = a.hasSpikes ? static_cast<uint16_t>(Field(sp, 25, 10)) : 0;
        if (a.hasSpikes)
            pos += 10 + 14 + 10;
        return pos;
    }

    // Decodes a whole 0x028 packet into p (data may be null: everything reads as 0).
    inline void Decode(const uint8_t* data, const uint32_t size, Packet& p)
    {
        const uint32_t n = data != nullptr ? size : 0;
        p.actor          = ReadBits(data, n, 40, 32);
        p.targetCount    = static_cast<uint8_t>(ReadBits(data, n, 72, 6));
        p.category       = static_cast<uint8_t>(ReadBits(data, n, 82, 4));
        p.param          = static_cast<uint16_t>(ReadBits(data, n, 86, 16));
        p.paramWide      = ReadBits(data, n, 86, 17);
        p.recast         = ReadBits(data, n, 118, 32);
        p.firstTargetId  = ReadBits(data, n, 150, 32);
        ReadAction(data, n, 186, p.firstAction);

        p.targetsDecoded = 0;
        p.actionsDecoded = 0;
        uint32_t pos     = 150;
        for (uint32_t t = 0; t < p.targetCount && pos / 8 < n; ++t)
        {
            Target& tg  = p.targets[p.targetsDecoded++];
            tg.id       = ReadBits(data, n, pos, 32);
            tg.declared = static_cast<uint8_t>(ReadBits(data, n, pos + 32, 4));
            tg.first    = p.actionsDecoded;
            tg.count    = 0;
            pos += 36;
            for (uint32_t a = 0; a < tg.declared && pos / 8 < n; ++a)
            {
                pos = ReadAction(data, n, pos, p.actions[p.actionsDecoded++]);
                ++tg.count;
            }
        }
    }

} // namespace farplaneui::action

#endif // FARPLANEUI_ACTION_HPP_INCLUDED
