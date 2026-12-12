#pragma once

#include "action_store.hpp"

#include <algorithm>
#include <charconv>
#include <cstring>
#include <functional>

namespace xiui
{
    enum class palette_result { handled, missing, usage };

    inline auto RunPaletteCommand(action_store& store, std::string argument,
        const std::function<void(action_surface, size_t)>& list) -> palette_result
    {
        argument.erase(argument.find_last_not_of(" \t") + 1);
        enum class target { automatic, hotbar, crossbar, all };
        auto destination = target::automatic;
        size_t bar{};
        if (const auto space = argument.find_last_of(" \t"); space != std::string::npos)
        {
            const auto suffix = argument.substr(space + 1);
            if (::_stricmp(suffix.c_str(), "all") == 0) destination = target::all;
            else if (::_stricmp(suffix.c_str(), "crossbar") == 0 || ::_stricmp(suffix.c_str(), "cb") == 0 ||
                ::_stricmp(suffix.c_str(), "xb") == 0) destination = target::crossbar;
            else if (suffix.find_first_not_of("0123456789") == std::string::npos)
            {
                if (std::from_chars(suffix.data(), suffix.data() + suffix.size(), bar).ec != std::errc{} ||
                    bar < 1 || bar > action_bar_count) return palette_result::usage;
                --bar;
                destination = target::hotbar;
            }
            if (destination != target::automatic) argument.erase(argument.find_last_not_of(" \t", space) + 1);
        }

        // Quotes allow palette names such as "Next" and "Ifrit 2".
        const auto is = [&](const char* verb) { return ::_stricmp(argument.c_str(), verb) == 0; };
        if (argument.empty() || is("help")) return palette_result::usage;
        const bool show = is("list");
        const bool first = is("first") || is("base") || is("reset");
        const int delta = is("next") ? 1 : (is("prev") || is("previous")) ? -1 : 0;
        const bool named = !show && !first && !delta;
        if (argument.size() >= 2 && (argument.front() == '"' || argument.front() == '\'') && argument.back() == argument.front())
            argument = argument.substr(1, argument.size() - 2);

        const auto apply = [&](const action_surface surface, const size_t index) {
            if (show) { list(surface, index); return true; }
            if (delta) { store.Cycle(surface, delta, index); return true; }
            const auto palettes = store.Palettes(surface, index);
            auto found = palettes.begin();
            if (!first)
            {
                found = std::find_if(palettes.begin(), palettes.end(), [&](const auto* p) { return p->name == argument; });
                if (found == palettes.end())
                    found = std::find_if(palettes.begin(), palettes.end(), [&](const auto* p) { return is(p->name.c_str()); });
            }
            return found != palettes.end() && store.Select(surface, (*found)->id, index);
        };

        // Lua targets hotbar 1 for an unqualified name and both surfaces for cycling and listing.
        bool matched = false;
        if (destination != target::crossbar)
        {
            matched = apply(action_surface::hotbar, bar);
            if (named && destination == target::all)
                for (size_t i = 1; i < action_bar_count; ++i) matched |= apply(action_surface::hotbar, i);
        }
        if (destination == target::crossbar || destination == target::all || (!named && destination == target::automatic))
            matched |= apply(action_surface::crossbar, 0);
        return matched ? palette_result::handled : palette_result::missing;
    }
}
