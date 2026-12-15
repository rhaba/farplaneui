/**
 * Farplane UI - GearSwap host: what the plugin does with each command and the game's own action
 * packets, on top of Runtime::OutgoingText. Kept free of Ashita so tools/test_gearswap.cpp covers it.
 *
 * Rewrites. When GearSwap returns different text (e.g. a target it couldn't resolve), the gate drops
 * the original, sends the new text through Backend::GameCommand and lets that text through once when
 * it comes back. The pass is forgotten after kPassthroughSeconds, so a rewrite that never comes back
 * (blocked by another plugin, GearSwap turned off, a zone) can't swallow a later identical command.
 *
 * Subtargets (<st>, <stpc>, <stnpc>, <stal>, <stpt>). GearSwap lets such a command through, sets its
 * st_flag and expects Windower to show it the line twice more once a target is picked: the first pass
 * clears st_flag, the second (target as a number) runs precast and sends the action. Ashita doesn't
 * do that, so when the game sends its own action packet (0x01A) of the same category as the pending
 * command (magic, ability, weapon skill, ranged, monster skill), the gate holds the packet back and
 * replays both passes, with the picked target's id from the packet. If GearSwap doesn't take the
 * action, the game's packet is sent after all so the action still happens. The gate only does this
 * while GearSwap's st_flag is set. A subtarget command that never produces a packet (cancelled) has
 * st_flag cleared before the next command, so it can't make the next action skip its swaps. /item
 * isn't covered (items are 0x036 / 0x037): an <st> item use simply passes with no swaps.
 */

#ifndef FARPLANEUI_GEARSWAP_COMMAND_GATE_HPP_INCLUDED
#define FARPLANEUI_GEARSWAP_COMMAND_GATE_HPP_INCLUDED

#if defined(_MSC_VER) && (_MSC_VER >= 1020)
#pragma once
#endif

#include <cstdint>
#include <string>

namespace farplaneui::gearswap
{
    class Backend;
    class Runtime;

    class CommandGate
    {
    public:
        static constexpr double kPassthroughSeconds = 2.0;
        static constexpr double kSubtargetSeconds   = 30.0; // longest we wait for a subtarget pick

        CommandGate(Runtime& runtime, Backend& backend) : rt_(runtime), be_(backend) {}

        // A command typed, from a macro or queued by an addon. True = block it.
        auto Command(const std::string& text, double now) -> bool;
        // An outgoing packet. True = block it (a held-back action for a subtarget command).
        auto Packet(uint16_t id, const uint8_t* data, uint32_t size, bool injected, double now) -> bool;
        // Forget pending rewrites and subtargets (GearSwap stopped or restarted).
        void Reset(void);

        // The entity index of the last subtarget picked (Windower's <lastst>); 0 = none yet.
        auto LastSubtarget(void) const -> uint16_t { return lastSt_; }

        // "/ma "Cure" <stpc>" -> true. The target is the last word.
        static auto IsSubtargetCommand(const std::string& text) -> bool;
        // The command with its last word replaced by `target` ("/ma "Cure" 16777217").
        static auto WithTarget(const std::string& text, const std::string& target) -> std::string;

    private:
        void FlushSubtarget(void); // clear GearSwap's st_flag for a subtarget command that was dropped

        Runtime& rt_;
        Backend& be_;
        std::string passthrough_;
        double passthroughAt_{0};
        std::string pendingSt_;
        double pendingStAt_{0};
        uint16_t pendingCategory_{0}; // 0x01A action category the pending command will send
        uint16_t lastSt_{0};
    };
} // namespace farplaneui::gearswap

#endif
