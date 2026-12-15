#include "tellpacket.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace
{
    int failures = 0;

    void Expect(bool ok, const char* what)
    {
        if (!ok)
        {
            std::fprintf(stderr, "FAIL: %s\n", what);
            ++failures;
        }
    }

    // Builds packet 0x017 the way the PhoenixXI server does
    // (phoenix-src/src/map/packets/s2c/0x017_chat_std.cpp): a 4-byte header,
    // Kind, Attr, Data (2 bytes), sName[15], then the message, padded to 4 bytes.
    std::vector<uint8_t> ServerChat(uint8_t kind, const std::string& name, const std::string& message)
    {
        std::vector<uint8_t> p(4 + 1 + 1 + 2 + 15 + message.size(), 0);
        p.resize((p.size() + 3) & ~size_t(3), 0);
        p[0] = 0x17;
        p[4] = kind;
        std::memcpy(p.data() + 8, name.data(), name.size() < 15 ? name.size() : 15);
        std::memcpy(p.data() + 8 + 15, message.data(), message.size());
        return p;
    }
}

int main()
{
    using farplaneui::tellpacket::Parse;
    std::string from, text;

    auto p = ServerChat(3, "Windy", "Can I have it? 1k ty");
    Expect(Parse(p.data(), uint32_t(p.size()), from, text), "a tell parses");
    Expect(from == "Windy", "sender name is read whole");
    Expect(text == "Can I have it? 1k ty", "message keeps its first character");

    p = ServerChat(3, "Abcdefghijklmno", "x");                     // 15-character name fills sName with no terminator
    Expect(Parse(p.data(), uint32_t(p.size()), from, text), "a max-length name parses");
    Expect(from == "Abcdefghijklmno", "a 15-character name stops at the field's end");
    Expect(text == "x", "a one-character tell is not empty");

    p = ServerChat(1, "Windy", "hello");                           // say, not a tell
    Expect(!Parse(p.data(), uint32_t(p.size()), from, text), "other chat kinds are ignored");

    p = ServerChat(3, "Windy", "hi");
    Expect(!Parse(p.data(), 0x16, from, text), "a packet too short for its name is rejected");
    Expect(!Parse(nullptr, 64, from, text), "a null packet is rejected");

    if (failures != 0) return EXIT_FAILURE;
    std::puts("Tell packet tests passed");
}
