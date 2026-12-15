#pragma once

#include <cstdint>
#include <string>

namespace farplaneui::tellpacket
{
    // Server packet 0x017 (chat), as PhoenixXI builds it
    // (phoenix-src/src/map/packets/s2c/0x017_chat_std.h; XiPackets world/server/0x0017):
    //   0x00 header (4)   0x04 Kind   0x05 Attr   0x06 Data (2)
    //   0x08 sName[15], not always NUL-terminated
    //   0x17 Mes, NUL-padded to a 4-byte boundary
    constexpr uint8_t  kKindTell   = 3;
    constexpr uint32_t kNameOffset = 0x08;
    constexpr uint32_t kNameSize   = 15;
    constexpr uint32_t kTextOffset = kNameOffset + kNameSize;   // 0x17

    // True for an incoming tell; fills the sender and the message.
    inline bool Parse(const uint8_t* data, uint32_t size, std::string& from, std::string& text)
    {
        if (data == nullptr || size < kTextOffset || data[0x04] != kKindTell) return false;
        const char* name = reinterpret_cast<const char*>(data + kNameOffset);
        uint32_t nameLen = 0;
        while (nameLen < kNameSize && name[nameLen] != '\0') ++nameLen;
        from.assign(name, nameLen);
        const char* mes = reinterpret_cast<const char*>(data + kTextOffset);
        uint32_t mesLen = 0;
        while (mesLen < size - kTextOffset && mes[mesLen] != '\0') ++mesLen;
        text.assign(mes, mesLen);
        return true;
    }
}
