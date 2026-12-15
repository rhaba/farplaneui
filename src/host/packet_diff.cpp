/**
 * Packet comparison (comparison builds): Ashita hands the plugin each packet together with the
 * whole buffer ("chunk") it arrived in. Split that buffer with Tsunagi's own splitter and check
 * that the packet Ashita reports is one of the packets we find: same id, same size, same bytes.
 * Read-only: nothing is hooked, blocked or changed.
 *
 * It also records what is not known yet about Ashita's side: whether the chunk starts with the
 * game's 28-byte buffer header or at the first packet, whether the packet pointer points into
 * the chunk, how injected and blocked packets show up, in what order the packets of a chunk are
 * reported, and whether a packet the game sends again is reported again. A summary per direction is written at unload,
 * and the first few packets that do not match are logged in detail.
 */
#include "host.hpp"

#if FARPLANEUI_HOST_DIFF

#include "packets/chunk.hpp" // Tsunagi

#include <cstdio>
#include <cstring>
#include <span>
#include <string>
#include <unordered_map>

namespace host
{
    namespace
    {
        constexpr unsigned kDetailLines = 6;

        struct Tally
        {
            unsigned long long packets{0};
            unsigned long long found{0};          // the packet is one of ours in the chunk
            unsigned long long notFound{0};
            unsigned long long injected{0};       // flagged injected by Ashita
            unsigned long long injectedFound{0};  // ... and still present in the chunk
            unsigned long long blocked{0};
            unsigned long long noChunk{0};        // Ashita gave no chunk
            unsigned long long withHeader{0};     // matched when the chunk is read as header + packets
            unsigned long long withoutHeader{0};  // matched when the chunk is read as packets only
            unsigned long long pointsInto{0};     // the packet pointer lies inside the chunk
            unsigned long long unclean{0};        // our split of the chunk stopped at a packet that did not fit
            unsigned long long sizeMismatch{0};   // Ashita's size differs from the size in the packet's own header
            unsigned detailed{0};
            std::size_t largestChunk{0};
            unsigned mostPackets{0};

            // Per chunk: how many packets it holds against how many of them are reported, and in what order.
            std::uint64_t chunkKey{0};
            int lastIndex{-1};
            unsigned long long chunks{0};
            unsigned long long chunkPackets{0};   // packets in all chunks, by our split
            unsigned long long outOfOrder{0};     // reported at a position before the previous one in the same chunk
            unsigned long long olderInChunks{0};  // packets in chunks whose sequence is not the chunk's newest (sent again)
            unsigned long long reportedOlder{0};  // reported packets whose sequence is not the chunk's newest
            unsigned long long reportedAgain{0};  // reported packets seen before (same id, sequence and bytes)
            unsigned flaggedDetailed{0};
            unsigned againDetailed{0};
            std::unordered_map<std::uint64_t, unsigned long long> seen; // packet -> the chunk number it was first reported in
        };

        struct State
        {
            std::string logPath;
            Tally in, out;
        };
        State g_packets;

        void Note(const std::string& text)
        {
            FILE* f = nullptr;
            if (g_packets.logPath.empty() || ::fopen_s(&f, g_packets.logPath.c_str(), "a") != 0 || f == nullptr)
                return;
            std::fputs(("packets: " + text + "\n").c_str(), f);
            std::fclose(f);
        }

        auto Hex(const std::uint8_t* data, const std::size_t size) -> std::string
        {
            static const char digits[] = "0123456789abcdef";
            std::string out;
            for (std::size_t i = 0; i < size; ++i)
            {
                out += digits[data[i] >> 4];
                out += digits[data[i] & 0xF];
            }
            return out;
        }

        auto Hash(const std::uint8_t* data, const std::size_t size, std::uint64_t h = 1469598103934665603ull) -> std::uint64_t
        {
            for (std::size_t i = 0; i < size; ++i)
                h = (h ^ data[i]) * 1099511628211ull;
            return h;
        }

        // The newest sequence number among a chunk's packets (they wrap at 16 bits).
        auto Newest(const tsunagi::packets::Split& split) -> std::uint16_t
        {
            std::uint16_t newest = split.packets.empty() ? std::uint16_t{0} : split.packets.front().sequence;
            for (const auto& p : split.packets)
                if (static_cast<std::uint16_t>(p.sequence - newest) < 0x8000)
                    newest = p.sequence;
            return newest;
        }

        // The position of (id, size, data) in this split, or -1.
        auto IndexOf(const tsunagi::packets::Split& split, const std::uint16_t id, const std::uint32_t size, const std::uint8_t* data) -> int
        {
            for (std::size_t i = 0; i < split.packets.size(); ++i)
                if (split.packets[i].id == id && split.packets[i].bytes.size() == size && std::memcmp(split.packets[i].bytes.data(), data, size) == 0)
                    return static_cast<int>(i);
            return -1;
        }

        // Is (id, size, data) one of the packets in this split?
        auto Contains(const tsunagi::packets::Split& split, const std::uint16_t id, const std::uint32_t size, const std::uint8_t* data) -> bool
        {
            for (const auto& p : split.packets)
                if (p.id == id && p.bytes.size() == size && std::memcmp(p.bytes.data(), data, size) == 0)
                    return true;
            return false;
        }
    } // namespace

    void ComparePacket(Core* core, const bool incoming, const std::uint16_t id, const std::uint32_t size, const std::uint8_t* data, const std::uint32_t sizeChunk,
                       const std::uint8_t* dataChunk, const bool injected, const bool blocked)
    {
        if (core == nullptr || data == nullptr)
            return;
        try
        {
            if (g_packets.logPath.empty())
                g_packets.logPath = std::string(core->GetInstallPath()) + "\\logs\\farplaneui_hostdiff.log";
            Tally& t = incoming ? g_packets.in : g_packets.out;
            ++t.packets;
            t.injected += injected;
            t.blocked += blocked;

            // The packet's own header should say the same id and size Ashita reports.
            if (size >= tsunagi::packets::kPacketHeader)
            {
                const auto word = static_cast<std::uint16_t>(data[0] | data[1] << 8);
                if ((word & tsunagi::packets::kMaxPacketId) != id || static_cast<std::uint32_t>(word >> 9) * 4 != size)
                    ++t.sizeMismatch;
            }
            if (dataChunk == nullptr || sizeChunk == 0)
            {
                ++t.noChunk;
                return;
            }
            const std::span<const std::uint8_t> chunk(dataChunk, sizeChunk);
            const auto asBuffer  = tsunagi::packets::SplitBuffer(chunk);
            const auto asPackets = tsunagi::packets::SplitPackets(chunk);
            const bool inBuffer  = Contains(asBuffer, id, size, data);
            const bool inPackets = Contains(asPackets, id, size, data);
            t.withHeader += inBuffer;
            t.withoutHeader += inPackets;
            t.pointsInto += data >= dataChunk && data + size <= dataChunk + sizeChunk;
            const auto& used = inBuffer || !inPackets ? asBuffer : asPackets;
            t.unclean += !used.clean;
            if (sizeChunk > t.largestChunk)
                t.largestChunk = sizeChunk;
            if (used.packets.size() > t.mostPackets)
                t.mostPackets = static_cast<unsigned>(used.packets.size());
            // Order, repeats and flags, read against the chunk as packets from its start (what the
            // first comparison run showed Ashita's chunk to be).
            const std::uint16_t newest  = Newest(asPackets);
            const std::uint16_t ownSeq  = size >= tsunagi::packets::kPacketHeader ? static_cast<std::uint16_t>(data[2] | data[3] << 8) : std::uint16_t{0};
            const int index             = IndexOf(asPackets, id, size, data);
            const std::uint64_t key     = Hash(dataChunk, sizeChunk);
            if (key != t.chunkKey)
            {
                t.chunkKey  = key;
                t.lastIndex = -1;
                ++t.chunks;
                t.chunkPackets += asPackets.packets.size();
                for (const auto& p : asPackets.packets)
                    t.olderInChunks += p.sequence != newest;
                // The first chunks in full: every packet's id and sequence number, in order.
                if (t.chunks > 40 && t.chunks <= 70)
                {
                    std::string list;
                    for (const auto& p : asPackets.packets)
                        list += " " + std::to_string(p.id) + "/" + std::to_string(p.sequence);
                    Note(std::string(incoming ? "incoming" : "outgoing") + " chunk " + std::to_string(t.chunks) + " (" + std::to_string(sizeChunk) +
                         " bytes), id/sequence:" + list);
                }
            }
            if (index >= 0)
            {
                t.outOfOrder += index < t.lastIndex;
                t.lastIndex = index;
            }
            t.reportedOlder += ownSeq != newest;
            if (const auto [first, added] = t.seen.try_emplace(Hash(data, size, id), t.chunks); !added)
            {
                ++t.reportedAgain;
                if (t.againDetailed++ < 12)
                    Note(std::string(incoming ? "incoming" : "outgoing") + " packet reported a second time: id " + std::to_string(id) + " size " + std::to_string(size) +
                         " sequence " + std::to_string(ownSeq) + " bytes " + Hex(data, size < 24 ? size : 24) + "; first in chunk " + std::to_string(first->second) +
                         ", now in chunk " + std::to_string(t.chunks) + " at position " + std::to_string(index) + " of " + std::to_string(asPackets.packets.size()));
            }
            if ((injected || blocked) && t.flaggedDetailed++ < 12)
                Note(std::string(incoming ? "incoming" : "outgoing") + (injected ? " injected" : "") + (blocked ? " blocked" : "") + " packet: id " + std::to_string(id) +
                     " size " + std::to_string(size) + " sequence " + std::to_string(ownSeq) + " bytes " + Hex(data, size < 16 ? size : 16) + "; chunk of " +
                     std::to_string(asPackets.packets.size()) + " packets, newest sequence " + std::to_string(newest) + ", this packet at position " +
                     std::to_string(index) + (index >= 0 && index + 1 == static_cast<int>(asPackets.packets.size()) ? " (last)" : ""));
            if (inBuffer || inPackets)
            {
                ++t.found;
                t.injectedFound += injected;
                return;
            }
            ++t.notFound;
            if (!injected && t.detailed++ < kDetailLines)
                Note(std::string(incoming ? "incoming" : "outgoing") + " packet not found in its chunk: id " + std::to_string(id) + " size " + std::to_string(size) +
                     (blocked ? " (blocked)" : "") + " bytes " + Hex(data, size < 16 ? size : 16) + "  chunk " + std::to_string(sizeChunk) + " bytes, " +
                     std::to_string(asBuffer.packets.size()) + " packets after a header / " + std::to_string(asPackets.packets.size()) + " without, starts " +
                     Hex(dataChunk, sizeChunk < 40 ? sizeChunk : 40));
        }
        catch (...)
        {
        }
    }

    void ComparePacketShutdown(void)
    {
        const auto summary = [](const char* direction, const Tally& t) {
            Note(std::string("summary: ") + direction + " " + std::to_string(t.packets) + " packets, " + std::to_string(t.found) + " found in their chunk, " +
                 std::to_string(t.notFound) + " not found (" + std::to_string(t.injected) + " flagged injected, " + std::to_string(t.injectedFound) +
                 " of those found), " + std::to_string(t.blocked) + " flagged blocked, " + std::to_string(t.noChunk) + " without a chunk, " +
                 std::to_string(t.sizeMismatch) + " whose header disagrees with the reported id or size");
            Note(std::string("         ") + direction + " chunk layout: " + std::to_string(t.withHeader) + " matched after a 28-byte header, " +
                 std::to_string(t.withoutHeader) + " matched with packets from the start; packet pointer inside the chunk " + std::to_string(t.pointsInto) +
                 " times; " + std::to_string(t.unclean) + " chunks did not split cleanly; largest chunk " + std::to_string(t.largestChunk) + " bytes, most packets " +
                 std::to_string(t.mostPackets));
            Note(std::string("         ") + direction + " reporting: " + std::to_string(t.chunks) + " chunks holding " + std::to_string(t.chunkPackets) +
                 " packets (" + std::to_string(t.olderInChunks) + " of them older than their chunk's newest sequence); reported out of chunk order " +
                 std::to_string(t.outOfOrder) + " times; reported with an older sequence " + std::to_string(t.reportedOlder) + " times; reported a second time " +
                 std::to_string(t.reportedAgain) + " times");
        };
        if (!g_packets.logPath.empty())
        {
            summary("incoming", g_packets.in);
            summary("outgoing", g_packets.out);
        }
        g_packets = State{};
    }
} // namespace host

#else

namespace host
{
    void ComparePacket(Core*, bool, std::uint16_t, std::uint32_t, const std::uint8_t*, std::uint32_t, const std::uint8_t*, bool, bool) {}
    void ComparePacketShutdown(void) {}
} // namespace host

#endif
