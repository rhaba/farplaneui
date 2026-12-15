#pragma once

// Treasure-pool clicks and the time an item has left.
// A pool slot lasts 300 seconds from the drop. The found-item packet (0x0D2) carries a stamp at
// +0x18. On a server that sends unix time, expiry is that stamp plus 300 seconds (a stamp already
// in the future is capped at 300 seconds from now). On Phoenix / LandSandBoat the same field is
// server-uptime milliseconds, not unix, so it is not a wall clock by itself. A fresh drop (entry
// 0) starts at five minutes from the moment the packet arrives, and that pair (uptime ms, local
// time) ages later drops. A stamp already past the pool window is not a clock.
// The inventory slot also keeps TimeToLive and DropTime. Those count when they already read as
// seconds left, as milliseconds left, or as a unix time near now. When they do not, the panel
// keeps one five-minute clock per item, and a jittering DropTime does not restart it.

#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace farplaneui::poolact
{
    constexpr int kPoolSeconds = 300;
    constexpr int kUnknown     = -1;
    constexpr uint16_t kPassed = 0xFFFF;

    enum class Click : uint8_t
    {
        None,
        Lot,
        Pass
    };

    // lot 0 has not been decided. A roll, or a pass (0xFFFF), already has. Left wins if both are set.
    inline auto Want(uint16_t lot, bool left, bool right) -> Click
    {
        if (lot != 0)
            return Click::None;
        if (left)
            return Click::Lot;
        if (right)
            return Click::Pass;
        return Click::None;
    }

    struct ClockInput
    {
        uint32_t timeToLive{0};
        uint32_t dropTime{0};
        int64_t now{0};
        int64_t packetExpiry{0}; // 0 when this drop was not seen in 0x0D2
    };

    inline auto Accept(int64_t seconds) -> int
    {
        if (seconds < -2 || seconds > kPoolSeconds + 30)
            return kUnknown;
        return seconds < 0 ? 0 : static_cast<int>(seconds);
    }

    inline auto UnixNear(uint32_t stamp, int64_t now) -> bool
    {
        if (stamp <= 1000000000u || now <= 0)
            return false;
        const int64_t delta = static_cast<int64_t>(stamp) - now;
        const int64_t abs   = delta < 0 ? -delta : delta;
        return abs < 86400 * 2;
    }

    // Seconds left, or kUnknown. Packet expiry wins when it still falls inside the pool window.
    inline auto SecondsLeft(const ClockInput& in) -> int
    {
        if (in.packetExpiry > 0)
            if (const int fromPacket = Accept(in.packetExpiry - in.now); fromPacket != kUnknown)
                return fromPacket;
        if (in.timeToLive > 0 && in.timeToLive <= static_cast<uint32_t>(kPoolSeconds + 60))
            return static_cast<int>(in.timeToLive);
        if (UnixNear(in.dropTime, in.now))
            if (const int fromDrop = Accept(static_cast<int64_t>(in.dropTime) + kPoolSeconds - in.now); fromDrop != kUnknown)
                return fromDrop;
        if (UnixNear(in.timeToLive, in.now))
        {
            if (const int asExpiry = Accept(static_cast<int64_t>(in.timeToLive) - in.now); asExpiry != kUnknown)
                return asExpiry;
            if (!UnixNear(in.dropTime, in.now))
                if (const int asEntry = Accept(static_cast<int64_t>(in.timeToLive) + kPoolSeconds - in.now); asEntry != kUnknown)
                    return asEntry;
        }
        // A countdown stored in milliseconds (1s .. 300s). A value under 1000 is already handled as seconds.
        if (in.timeToLive >= 1000u && in.timeToLive <= 300000u)
            return static_cast<int>((in.timeToLive + 500u) / 1000u);
        return kUnknown;
    }

    // The drop we are already timing. The same item keeps its expiry even when DropTime jitters.
    // A drop stamp of 0 does not wipe one we already learned.
    struct SeenDrop
    {
        uint16_t itemId{0};
        uint32_t dropTime{0};
        int64_t expiry{0};
    };

    inline auto HoldExpiry(SeenDrop& seen, uint16_t itemId, uint32_t dropTime, int64_t now) -> int64_t
    {
        const bool same = seen.itemId == itemId && seen.expiry > 0 && now > 0 && seen.expiry - now >= -2;
        if (same)
        {
            if (seen.dropTime == 0 && dropTime != 0)
                seen.dropTime = dropTime;
            return seen.expiry;
        }
        seen.itemId   = itemId;
        seen.dropTime = dropTime;
        seen.expiry   = now > 0 ? now + kPoolSeconds : 0;
        return seen.expiry;
    }

    // Expiry unix time from a 0x0D2 timestamp, or 0 when the stamp cannot be a pool clock.
    inline auto ExpiryFromDrop(uint32_t timestamp, int64_t now) -> int64_t
    {
        if (now <= 0 || timestamp == 0)
            return 0;
        const int64_t diff = static_cast<int64_t>(timestamp) + kPoolSeconds - now;
        if (diff > kPoolSeconds)
            return now + kPoolSeconds;
        if (diff < -2)
            return 0;
        return static_cast<int64_t>(timestamp) + kPoolSeconds;
    }

    // One fresh drop's uptime stamp, paired with the local time it arrived. Later stamps age from it.
    struct ServerClock
    {
        uint32_t ms{0};
        int64_t local{0};
    };

    inline void NoteFresh(ServerClock& cal, uint32_t stamp, int64_t now)
    {
        if (now <= 0 || stamp < 1000u || UnixNear(stamp, now))
            return;
        cal.ms    = stamp;
        cal.local = now;
    }

    // Expiry from a server-uptime millisecond stamp, or 0 when this client has not seen a fresh drop yet.
    inline auto ExpiryFromServerMs(uint32_t stamp, int64_t now, const ServerClock& cal) -> int64_t
    {
        if (cal.ms == 0 || cal.local <= 0 || stamp < 1000u || now <= 0 || UnixNear(stamp, now))
            return 0;
        const int64_t deltaMs = static_cast<int64_t>(stamp) - static_cast<int64_t>(cal.ms);
        const int64_t drop    = cal.local + deltaMs / 1000;
        const int64_t expiry  = drop + kPoolSeconds;
        const int64_t left    = expiry - now;
        if (left > kPoolSeconds)
            return now + kPoolSeconds;
        if (left < -2)
            return 0;
        return expiry;
    }

    inline void FormatRemaining(int seconds, char* out, size_t n)
    {
        if (out == nullptr || n == 0)
            return;
        if (seconds < 0)
        {
            out[0] = '\0';
            return;
        }
        const int s = seconds > 5999 ? 5999 : seconds;
        ::sprintf_s(out, n, "%d:%02d", s / 60, s % 60);
    }
} // namespace farplaneui::poolact
