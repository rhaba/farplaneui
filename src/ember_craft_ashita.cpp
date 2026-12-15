// src/ember_craft_ashita.cpp - the only file that touches the Ashita v4 SDK for Craft Guide.
// FarplaneUI does not define EMBER_CRAFT_ALLOW_SEND, so the send lambda below returns false.
// Compile with EMBER_CRAFT_ASHITA defined (the plugin target does). Everything here is marked VERIFY until it has run on the live client.
#ifdef EMBER_CRAFT_ASHITA
#include "Ashita.h"
#include "ember_craft.h"
#include <chrono>
#include <random>

namespace farplaneui::ember::craft {

namespace {
constexpr uint32_t kBag = 0;     // Ashita::FFXI::Container::Inventory (ffxi/enums.h) - the bag a synth reads from
std::mt19937& Rng() { static std::mt19937 r{ std::random_device{}() }; return r; }
}

// `core` is the plugin's IAshitaCore*. Returns an Env that reads live game state.
Env MakeAshitaEnv(IAshitaCore* core, std::function<void(const std::string&)> say) {
    Env e;
    e.now = [] { using namespace std::chrono; return duration<double>(steady_clock::now().time_since_epoch()).count(); };
    e.rand01 = [] { return std::uniform_real_distribution<double>(0.0, 1.0)(Rng()); };
    e.say = std::move(say);

    e.inventory = [core]() {
        Inventory inv; IInventory* iv = core->GetMemoryManager()->GetInventory(); if (!iv) return inv;
        // Convention used by the plugin's mod_inventory: slot 0 holds the gil entry, usable slots are 1..max-1. VERIFY max is 81 (so 80 usable).
        const uint32_t max = iv->GetContainerCountMax(kBag);
        inv.capacity = max > 1 ? (int)max - 1 : kInvUsable;
        for (uint32_t i = 1; i < max && i <= 80; ++i) {
            const Ashita::FFXI::item_t* it = iv->GetContainerItem(kBag, i);
            if (!it || it->Id == 0 || it->Id == 0xFFFF || it->Count == 0) continue;
            Slot s; s.id = it->Id; s.index = (uint8_t)i; s.count = it->Count; inv.slots.push_back(s);   // the packet's TableNo is this container index. VERIFY (== item_t::Index)
        }
        return inv;
    };

    e.item = [core](uint16_t id) {
        ItemInfo info; IItem* it = core->GetResourceManager()->GetItemById(id); if (!it) return info;
        info.stack = it->StackSize ? it->StackSize : 1;
        info.rare = (it->Flags & 0x8000) != 0; info.ex = (it->Flags & 0x4000) != 0;               // VERIFY flag bits against a known Rare item
        return info;
    };

    e.player = [core]() {
        PlayerState ps; IMemoryManager* mm = core->GetMemoryManager(); IPlayer* pl = mm->GetPlayer(); IParty* pt = mm->GetParty(); IEntity* en = mm->GetEntity();
        if (!pl || !pt || !en) return ps;
        const uint32_t idx = pt->GetMemberTargetIndex(0);
        if (idx == 0 || pt->GetMemberIsActive(0) == 0) return ps;
        ps.valid = true; ps.zoning = pl->GetIsZoning() != 0; ps.index = (uint16_t)idx;
        ps.status = (int)en->GetStatus(idx); ps.hpp = (int)en->GetHPPercent(idx);                      // VERIFY: Status 0 idle / 1 engaged / 2-3 dead / 4 event / 33 resting
        for (int c = 0; c < data::kCraftCount; ++c) {
            const Ashita::FFXI::craftskill_t s = pl->GetCraftSkill((uint32_t)c + 1);                  // GetCraftSkill: 0 = Fishing, 1 = Woodworking ... 8 = Cooking (his craftguide.lua)
            ps.skill[c] = s.GetSkill(); ps.rank[c] = s.GetRank(); ps.capped[c] = s.IsCapped();
        }
        return ps;
    };

    e.send = [core](const uint8_t* d, size_t n) {
#if EMBER_CRAFT_ALLOW_SEND
        if (!d || n < 4) return false;
        const uint16_t id = (uint16_t)((d[0] | (d[1] << 8)) & 0x1FF);
        IPacketManager* pm = core->GetPacketManager(); if (!pm) return false;
        std::vector<uint8_t> copy(d, d + n);                                                           // Ashita wants a mutable buffer
        pm->AddOutgoingPacket(id, (uint32_t)n, copy.data());                                           // VERIFY: len is the full packet incl. 4-byte header; sync is filled by Ashita
        return true;
#else
        (void)core; (void)d; (void)n;
        return false;
#endif
    };
    return e;
}

} // namespace
#endif
