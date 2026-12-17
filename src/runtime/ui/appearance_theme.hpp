#pragma once

#include <array>
#include <cstddef>

namespace xiui::ui
{
    inline constexpr int native_appearance = 0, xiv1_appearance = 1;
    inline constexpr const char* appearance_themes[]{"XI Theme", "XIV 1.0 Theme"};
    inline constexpr auto AppearanceTheme(const int value) -> int
    { return value == xiv1_appearance ? xiv1_appearance : native_appearance; }

    enum class style_part : size_t
    {
        windows, controls, meters, text, player, party, alliance1, alliance2, target, target_cast, cast, chat, count
    };

    inline constexpr const char* style_choices[]{"Theme default", "XI Theme", "XIV 1.0 Theme"};
    struct appearance_styles
    {
        std::array<int, static_cast<size_t>(style_part::count)> choices{};
        auto Resolve(const style_part part, const int theme) const -> int
        {
            const auto choice = this->choices[static_cast<size_t>(part)];
            return choice == 1 ? native_appearance : choice == 2 ? xiv1_appearance : theme;
        }
    };
}
