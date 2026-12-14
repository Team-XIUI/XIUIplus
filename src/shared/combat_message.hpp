#pragma once

#include <cstdint>
#include <cstring>
#include <optional>
#include <span>

namespace xiui
{
    struct combat_message
    {
        uint32_t actor{}, target{}, parameter{};
        uint16_t message{};
    };

    inline auto ReadCombatMessage(const std::span<const uint8_t> data) -> std::optional<combat_message>
    {
        if (data.size() < 0x1C) return {};
        combat_message result{};
        std::memcpy(&result.actor, data.data() + 4, 4);
        std::memcpy(&result.target, data.data() + 8, 4);
        std::memcpy(&result.parameter, data.data() + 12, 4);
        std::memcpy(&result.message, data.data() + 24, 2);
        result.message &= 0x7FFF;
        return result;
    }

    inline auto IsStatusLoss(const uint32_t message) -> bool
    {
        switch (message) {
        case 64: case 83: case 123: case 159: case 168: case 204: case 206: case 321: case 322: case 341: case 342:
        case 343: case 344: case 350: case 378: case 453: case 531: case 647: case 805: case 806: return true;
        default: return false;
        }
    }
}
