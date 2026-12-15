#pragma once

#include "action.hpp"

namespace farplaneui::actorcast
{
    enum class Event : uint8_t
    {
        None,
        SpellStart,
        TpStart,
        Interrupted,
        Finished,
    };

    inline auto InterruptMessage(uint16_t message) -> bool
    {
        return message == 16 || message == 84 || message == 106;
    }

    inline auto Classify(const action::Packet& p) -> Event
    {
        const bool start = p.category == action::kSpellStart || p.category == action::kTpMoveStart;
        if (start)
        {
            if (p.param == action::kInterrupted || InterruptMessage(p.firstAction.message))
                return Event::Interrupted;
            if (p.param != action::kStart)
                return Event::None;
            return p.category == action::kSpellStart ? Event::SpellStart : Event::TpStart;
        }
        if (action::EndsCast(p.category))
            return Event::Finished;
        return Event::None;
    }
}
