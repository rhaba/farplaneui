#pragma once

#include <cstdint>

// Bag resync: login and zoning stream the whole inventory into memory. A count
// diff during that stream is not a newly obtained item. Stay quiet until the
// scan itself stops changing.
//
// An empty scan counts as a change, so an early "inventory finished" packet
// cannot open the window before any items have arrived.
//
// The resync ends when:
//   - the server has finished (0x01D flag 1) and the counts have been unchanged
//     for 3 seconds since the last change, or
//   - the counts have been unchanged for 20 seconds and that packet never came, or
//   - 120 seconds have passed, so a stuck load cannot mute real loot for good.

namespace farplaneui::notify
{
    struct Resync
    {
        bool loading{false};
        bool serverFinished{false};
        bool haveSnapshot{false};
        double started{0};
        double stableSince{0};
    };

    struct ResyncDecision
    {
        bool quiet{false};
        const char* done{nullptr}; // set on the call that ends the resync
    };

    inline void Begin(Resync& s, double now)
    {
        s               = {};
        s.loading       = true;
        s.started       = now;
        s.stableSince   = now;
    }

    // Flag 1 means the server has finished sending. It does not end the resync.
    inline void NoteFinish(Resync& s, uint32_t flag)
    {
        if (flag == 1)
            s.serverFinished = true;
    }

    inline auto AcceptTreasure(const Resync& s) -> bool { return !s.loading; }

    // total == 0 counts as a change. haveSnapshot flips only after the quiet decision,
    // so the scan that first sees items does not announce them.
    inline auto Observe(Resync& s, double now, uint32_t total, bool countsDiffer) -> ResyncDecision
    {
        const bool changed = total == 0 || countsDiffer;
        const char* done   = nullptr;
        if (s.loading)
        {
            if (now - s.started > 120.0)
                done = "still loading after 120 s: announcing again";
            else if (changed)
                s.stableSince = now;
            else if (s.serverFinished && now - s.stableSince >= 3.0)
                done = "bags unchanged for 3 s after inventory-finished: taken as complete";
            else if (now - s.stableSince >= 20.0)
                done = "bags unchanged for 20 s: taken as complete";
            if (done != nullptr)
                s.loading = false;
        }
        const bool quiet = s.loading || total == 0 || !s.haveSnapshot;
        s.haveSnapshot   = total > 0;
        return ResyncDecision{quiet, done};
    }
}
