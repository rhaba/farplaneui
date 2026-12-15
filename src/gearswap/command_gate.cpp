/**
 * Farplane UI - GearSwap host: command gate (rewrites and subtargets). See command_gate.hpp.
 */

#include "command_gate.hpp"

#include "backend.hpp"
#include "runtime.hpp"

#include <cctype>
#include <cstring>

namespace farplaneui::gearswap
{
    namespace
    {
        auto Lower(std::string s) -> std::string
        {
            for (auto& c : s)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return s;
        }

        auto TrimRight(const std::string& s) -> std::string
        {
            size_t n = s.size();
            while (n > 0 && std::isspace(static_cast<unsigned char>(s[n - 1])))
                --n;
            return s.substr(0, n);
        }

        // Commands GearSwap turns into an 0x01A action, with the action category it sends
        // (statics.lua unify_prefix / outgoing_action_category_table): 3 magic, 7 weapon skill,
        // 9 ability, 16 ranged, 25 monster skill. /item is left out: items go out as 0x036 / 0x037.
        auto ActionCategory(const std::string& word) -> uint16_t
        {
            static const struct
            {
                const char* prefix;
                uint16_t category;
            } kPrefixes[] = {{"/ma", 3}, {"/magic", 3}, {"/song", 3}, {"/so", 3}, {"/nin", 3}, {"/ninjutsu", 3}, {"/ws", 7},
                {"/weaponskill", 7}, {"/ja", 9}, {"/jobability", 9}, {"/pet", 9}, {"/bstpet", 9}, {"/ra", 16}, {"/range", 16},
                {"/rangedattack", 16}, {"/shoot", 16}, {"/throw", 16}, {"/ms", 25}, {"/monsterskill", 25}};
            for (const auto& p : kPrefixes)
                if (word == p.prefix)
                    return p.category;
            return 0;
        }

        // The action category of a subtarget command ("/ma "Cure" <stpc>" -> 3); 0 if it isn't one.
        auto SubtargetCategory(const std::string& text) -> uint16_t
        {
            const std::string t = Lower(TrimRight(text));
            const size_t first  = t.find(' ');
            const size_t last   = t.rfind(' ');
            if (first == std::string::npos)
                return 0;
            const std::string target = t.substr(last + 1);
            if (target != "<st>" && target != "<stpc>" && target != "<stnpc>" && target != "<stal>" && target != "<stpt>")
                return 0;
            return ActionCategory(t.substr(0, first));
        }
    } // namespace

    auto CommandGate::IsSubtargetCommand(const std::string& text) -> bool { return SubtargetCategory(text) != 0; }

    auto CommandGate::WithTarget(const std::string& text, const std::string& target) -> std::string
    {
        const std::string t = TrimRight(text);
        const size_t last   = t.rfind(' ');
        return last == std::string::npos ? t : t.substr(0, last + 1) + target;
    }

    void CommandGate::Reset(void)
    {
        passthrough_.clear();
        pendingSt_.clear();
    }

    void CommandGate::FlushSubtarget(void)
    {
        // With st_flag set, GearSwap's next look at the line just clears the flag and passes it.
        // Only replay while it is still set: otherwise the replay would run the whole handler again
        // (and could even set st_flag itself, if GearSwap's state changed since).
        const std::string line = pendingSt_;
        pendingSt_.clear();
        if (!rt_.GlobalTruthy("st_flag"))
            return;
        std::string ignored;
        rt_.OutgoingText(line, ignored);
    }

    auto CommandGate::Command(const std::string& text, double now) -> bool
    {
        if (!rt_.Running() || text.empty() || text[0] != '/')
            return false;
        if (!passthrough_.empty())
        {
            if (now - passthroughAt_ > kPassthroughSeconds)
                passthrough_.clear(); // the rewrite never came back
            else if (text == passthrough_)
            {
                passthrough_.clear(); // our re-sent rewrite: to the game, not GearSwap again
                return false;
            }
        }
        // A subtarget command that never produced an action (cancelled, or the game re-sends the
        // resolved line): clear GearSwap's st_flag before it can swallow this command's swaps.
        if (!pendingSt_.empty())
            FlushSubtarget();

        std::string replacement;
        switch (rt_.OutgoingText(text, replacement))
        {
            case Runtime::TextResult::Block:
                return true; // GearSwap sends the action packet itself at midcast
            case Runtime::TextResult::Replace:
                passthrough_   = replacement;
                passthroughAt_ = now;
                be_.GameCommand(replacement);
                return true;
            case Runtime::TextResult::Pass:
            default:
                // Remember it only if GearSwap is now waiting for the pick (st_flag); a subtarget line it
                // passed for another reason (filtered, disabled, unknown ability) has nothing to replay.
                if (const uint16_t cat = SubtargetCategory(text); cat != 0 && rt_.GlobalTruthy("st_flag"))
                {
                    pendingSt_         = text;
                    pendingStAt_       = now;
                    pendingCategory_   = cat;
                }
                return false;
        }
    }

    auto CommandGate::Packet(uint16_t id, const uint8_t* data, uint32_t size, bool injected, double now) -> bool
    {
        // Only the game's own action packet (0x01A) for a pending subtarget command.
        if (injected || id != 0x01A || pendingSt_.empty() || data == nullptr || size < 14 || !rt_.Running())
            return false;
        if (now - pendingStAt_ > kSubtargetSeconds)
        {
            FlushSubtarget();
            return false;
        }
        uint32_t targetId = 0;
        uint16_t index    = 0;
        uint16_t category = 0;
        std::memcpy(&targetId, data + 4, 4);
        std::memcpy(&index, data + 8, 2);
        std::memcpy(&category, data + 10, 2);
        // Only the kind of action the pending command asked for: an attack or a menu-cast action
        // sent while a subtarget is pending is left alone.
        if (category != pendingCategory_)
            return false;
        if (!rt_.GlobalTruthy("st_flag"))
        {
            pendingSt_.clear(); // GearSwap stopped waiting (reload, disable ...): nothing to replay
            return false;
        }
        lastSt_ = index;

        const std::string line = pendingSt_;
        FlushSubtarget(); // pass 1: clears st_flag
        std::string ignored;
        // Pass 2: the picked target as a number, which runs precast and sends GearSwap's own action.
        if (rt_.OutgoingText(WithTarget(line, std::to_string(targetId)), ignored) == Runtime::TextResult::Block)
            return true;
        return false; // GearSwap didn't take it (no swaps for this action): the game's packet goes out
    }
} // namespace farplaneui::gearswap
