#pragma once

#include <cstdint>
#include <cstring>
#include <optional>
#include <span>

namespace xiui
{
    struct mob_check
    {
        uint32_t owner{}, target{}, level{};
        uint16_t index{};
    };

    inline auto ReadMobCheck(std::span<const uint8_t> data) -> std::optional<mob_check>
    {
        if (data.size() < 28) return {};
        uint16_t message{};
        std::memcpy(&message, data.data() + 24, 2);
        message &= 0x7FFF;
        // The check message identifies the result even on servers with different difficulty codes.
        if ((message < 0xAA || message > 0xB2) && message != 0xF9) return {};
        mob_check result{};
        std::memcpy(&result.owner, data.data() + 4, 4);
        std::memcpy(&result.target, data.data() + 8, 4);
        std::memcpy(&result.level, data.data() + 12, 4);
        std::memcpy(&result.index, data.data() + 22, 2);
        if (message == 0xF9 || result.level > 255) result.level = 0;
        return result;
    }
}
