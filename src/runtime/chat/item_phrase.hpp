#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace xiui
{
    namespace item_phrase_detail
    {
        using bytes = std::array<uint8_t, 6>;

        // Windower/Fenestra core/src/unicode.cpp, to_autotranslate_id and decode_autotranslate.
        constexpr auto Encode(const uint32_t id, const bool keyItem, const uint8_t language) -> bytes
        {
            if (id > (keyItem ? 0x7FFDu : 0xFFFDu) || (language != 1 && language != 2)) return {};
            const auto high = static_cast<uint8_t>(id >> 8);
            const auto low = static_cast<uint8_t>(id);
            // The type records which ID bytes are present. Absent bytes use FF, including both for gil.
            const auto variant = high ? (low ? 0 : 3) : (low ? 2 : 1);
            const auto type = static_cast<uint8_t>((keyItem ? 0x13 : 0x07) + variant);
            return {0xFD, type, language, high ? high : uint8_t{0xFF}, low ? low : uint8_t{0xFF}, 0xFD};
        }

        static_assert(Encode(0x1234, false, 2) == bytes{0xFD, 0x07, 2, 0x12, 0x34, 0xFD});
        static_assert(Encode(0x0000, false, 2) == bytes{0xFD, 0x08, 2, 0xFF, 0xFF, 0xFD});
        static_assert(Encode(0x00FF, false, 1) == bytes{0xFD, 0x09, 1, 0xFF, 0xFF, 0xFD});
        static_assert(Encode(0xFF00, false, 1) == bytes{0xFD, 0x0A, 1, 0xFF, 0xFF, 0xFD});
        static_assert(Encode(0x7FFD, true, 2) == bytes{0xFD, 0x13, 2, 0x7F, 0xFD, 0xFD});
        static_assert(Encode(0x0000, true, 1) == bytes{0xFD, 0x14, 1, 0xFF, 0xFF, 0xFD});
        static_assert(Encode(0x0001, true, 1) == bytes{0xFD, 0x15, 1, 0xFF, 0x01, 0xFD});
        static_assert(Encode(0x0100, true, 2) == bytes{0xFD, 0x16, 2, 0x01, 0xFF, 0xFD});
        static_assert(Encode(0x7FFE, true, 2) == bytes{} && Encode(0xFFFE, false, 2) == bytes{});
        static_assert(Encode(1, false, 0) == bytes{} && Encode(1, true, 3) == bytes{});
    }

    inline auto ItemPhraseToken(const uint32_t id, const bool keyItem, const uint8_t language = 2) -> std::string
    {
        const auto token = item_phrase_detail::Encode(id, keyItem, language);
        if (!token.front()) return {};
        return {reinterpret_cast<const char*>(token.data()), token.size()};
    }
}
