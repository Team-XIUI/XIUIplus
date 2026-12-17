#pragma once

#include "modules/module.hpp"
#include "chat/chat_colors.hpp"
#include "chat/chat_text.hpp"

namespace xiui
{
    // Emphasis stays bold; a saved text weight replaces the chat body weight.
    inline auto ChatRunWeight(const ui::design_system& design, const bool emphasis, const ui::text_style& style = {}) -> ui::font_weight
    {
        if (emphasis) return ui::font_weight::bold;
        if (style.weight_choice != ui::text_weight_default) return style.ChosenWeight();
        return design.IsXiv1Theme(ui::style_part::text) ? ui::font_weight::medium : ui::font_weight::regular;
    }

    inline auto ChatThemeStyle(const ui::design_system& design, const ui::text_style& style, const bool tab = false) -> ui::text_style
    {
        auto result = design.ResolveHudText(style);
        if (design.IsXiv1Theme(ui::style_part::text))
        {
            result.font = style.ThemeFont(tab ? ui::xiv1_italic_font : ui::xiv1_font);
            if (style.theme_text) result.letter_spacing += .4f;
            result.theme_text = false;
        }
        return result;
    }

    inline auto ChatThemeTracking(const ui::text_style& style) -> float
    { return style.letter_spacing * ui::TextPixelScale(style.scale); }

    inline auto ChatInputStyle(const ui::design_system& design, const ui::text_style& style) -> ui::text_style
    {
        auto result = ChatThemeStyle(design, style);
        result.weight = ChatRunWeight(design, false, style);
        return result;
    }

    inline auto ChatThemeProfile(const ui::design_system& design, module_text_profile profile) -> module_text_profile
    { profile.style = ChatThemeStyle(design, profile.style); return profile; }

    inline auto ChatBodyProfile(const ui::design_system& design, module_text_profile profile) -> module_text_profile
    {
        if (!design.IsXiv1Theme(ui::style_part::chat)) return profile;
        const auto brighten = [](const D3DCOLOR color) {
            const auto lift = [](const uint32_t value) { return (value * 3 + 257) / 4; };
            return (color & 0xFF000000) | (lift((color >> 16) & 255) << 16) |
                (lift((color >> 8) & 255) << 8) | lift(color & 255);
        };
        profile.style.top_color = brighten(profile.style.top_color);
        profile.style.bottom_color = brighten(profile.style.bottom_color);
        return profile;
    }

    inline auto DrawThemedChatText(const module_render_context& context, const std::string_view text,
        const ui::rect& bounds, const module_text_profile& profile) -> void
    { DrawChatText(context, text, bounds, ChatThemeProfile(context.Design(), profile)); }

    inline auto ChatTabProfile(const ui::design_system& design, module_text_profile source) -> module_text_profile
    {
        source.style = ChatThemeStyle(design, source.style, design.IsXiv1Theme(ui::style_part::chat));
        source.style.alignment = ui::text_alignment::center;
        return source;
    }

    inline auto XivChatTabHeight(const ui::design_system& design, const ui::text_style& style) -> float
    { return std::max(22.0f, design.TextHeight(style) + 6); }

    inline auto DrawChatTab(const module_render_context& context, const ui::rect& bounds, const char* title,
        const bool selected, const module_text_profile& profile, const bool hovered = false) -> void
    {
        const auto& design = context.Design();
        if (!design.IsXiv1Theme(ui::style_part::chat)) { context.DrawButton(bounds, title, selected, profile); return; }

        const float slope = std::min(3.5f, bounds.height * 0.17f);
        const auto top = selected ? 0xB5646462u : hovered ? 0xA34B4C4Cu : 0x99212325u;
        const auto bottom = selected ? 0xB71A1B1Cu : hovered ? 0xAB17191Bu : 0x830A0C0Fu;
        design.GradientTrapezoid(bounds, slope, top, bottom);
        if (selected || hovered)
        {
            const auto rim = selected ? 0x66F7F4E9u : 0x32F7F4E9u;
            design.GradientRect({bounds.x + slope + 1, bounds.y, bounds.width - 2 * (slope + 1), 2},
                {rim, rim, rim & 0x00FFFFFF, rim & 0x00FFFFFF});
        }
        const auto label = selected ? profile : TintTextProfile(profile, hovered ? 0xF0DADADA : 0xDFAAAAAA);
        context.DrawText(title, bounds, bounds, label);
    }
}
