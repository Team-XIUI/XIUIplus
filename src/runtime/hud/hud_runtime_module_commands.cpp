#include "hud/hud_runtime.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace xiui
{
    namespace
    {
        constexpr std::pair<std::string_view, std::string_view> module_command_aliases[]{{"exp", "experience"}, {"bubbles", "chat.bubbles"}, {"hotbar1", "hotbar"}};

        auto VisibilityVerb(const std::string_view word) -> bool
        {
            return word == "show" || word == "on" || word == "hide" || word == "off" || word == "toggle";
        }

        auto VisibilityShown(const std::string_view word, const bool current) -> bool
        {
            return word == "toggle" ? !current : word == "show" || word == "on";
        }

        auto VisibilityReply(const char* label, const bool shown) -> std::string
        {
            return shown ? i18n::Format("[XIUI+] %s shown.", i18n::Text(label)) : i18n::Format("[XIUI+] %s hidden.", i18n::Text(label));
        }

        auto JoinNames(const std::vector<std::string>& names) -> std::string
        {
            std::string joined;
            for (const auto& name : names) joined += (joined.empty() ? "" : ", ") + name;
            return joined;
        }

        // ASCII only, so the second byte of a Shift-JIS character is left as typed.
        auto Lower(std::string text) -> std::string
        {
            std::transform(text.begin(), text.end(), text.begin(), [](const unsigned char value) { return static_cast<char>(value >= 'A' && value <= 'Z' ? value + ('a' - 'A') : value); });
            return text;
        }
    }

    // Every Enabled Modules row by module id, with Action Bars split into its bars. Satchel is a window command, not a switch.
    auto hud_runtime::ModuleCommandNames(void) const -> std::vector<std::string>
    {
        std::vector<std::string> names;
        for (const auto* module : this->general_.EnabledModules())
            if (module != &this->actionbars_ && module != &this->satchel_) names.emplace_back(module->Id());
        names.emplace_back(this->actionbars_.Id());
        for (const auto& bar : this->actionbar_children_) names.emplace_back(bar.Id());
        return names;
    }

    // /xiuiplus <module> show|hide|toggle and nativeui show|hide|toggle <window>. Returns the reply, or nothing when the line is not one.
    auto hud_runtime::HandleModuleCommand(const std::string_view command, const bool reportUnknown) -> std::optional<std::string>
    {
        // Matching uses a lowered copy; replies echo the words as typed.
        std::istringstream args{std::string{command}};
        std::vector<std::string> typed, words;
        for (std::string word; args >> word;)
        {
            typed.push_back(word);
            words.push_back(Lower(word));
        }
        if (!words.empty() && words[0] == "nativeui" && words.size() >= 2 && VisibilityVerb(words[1]))
        {
            if (words.size() != 3) return std::string{i18n::Text("[XIUI+] Use /xiuiplus nativeui show|hide|toggle <window>.")};
            std::vector<std::string> keys;
            for (size_t index = 0; index < this->native_windows_.size(); ++index)
            {
                const auto& window = this->native_windows_[index];
                keys.emplace_back(Lower(window.Id() + 7));
                if (keys.back() != words[2]) continue;
                // The saved choice, not the Native UI Edit Mode preview; the Edit Mode Show/Hide button's setters, then a save.
                const bool hud = index < native_hud_window_count;
                const bool hidden = hud ? (this->game_hud_.HiddenMask() & (uint32_t{1} << index)) != 0 : window.Hidden();
                const bool shown = VisibilityShown(words[1], !hidden);
                if (this->NativeEditMode()) this->config_.native_edit_hidden[index] = !shown;
                if (shown == hidden)
                {
                    if (hud) this->game_hud_.SetWindowShown(index, shown);
                    else this->native_windows_[index].SetHidden(!shown);
                    this->SaveSettings();
                }
                return VisibilityReply(window.DisplayName(), shown);
            }
            // The many window.<name> dialog keys stay out of the chat line.
            keys.erase(std::remove_if(keys.begin(), keys.end(), [](const std::string& key) { return key.starts_with("window."); }), keys.end());
            return i18n::Format("[XIUI+] Unknown native window: %s. Use one of: %s, or window.<name> for another dialog.", typed[2].c_str(), JoinNames(keys).c_str());
        }
        // "hotbar 2 hide" names the same bar as "hotbar2 hide".
        const bool barNumber = words.size() == 3 && words[0] == "hotbar" && std::all_of(words[1].begin(), words[1].end(), [](const unsigned char value) { return std::isdigit(value) != 0; });
        if (barNumber)
        {
            words[0] += words[1]; typed[0] += " " + typed[1];
            words.erase(words.begin() + 1); typed.erase(typed.begin() + 1);
        }
        if (words.size() != 2 || !VisibilityVerb(words[1])) return std::nullopt;
        std::string_view name = words[0];
        for (const auto& [alias, id] : module_command_aliases) if (name == alias) name = id;
        // Satchel keeps its window commands (open, close, toggle).
        if (name == this->satchel_.Id()) return std::nullopt;
        for (size_t bar = 0; bar <= action_bar_count; ++bar)
        {
            const hud_module& module = bar == 0 ? static_cast<const hud_module&>(this->actionbars_) : this->actionbar_children_[bar - 1];
            if (name != module.Id()) continue;
            // That bar's Enabled switch in Action Bars settings, whichever bar the settings show.
            const bool shown = VisibilityShown(words[1], this->actionbars_.BarState(bar).enabled);
            this->actionbars_.SetBarEnabled(bar, shown);
            this->SaveSettings();
            return VisibilityReply(bar == 0 ? "Hotbar 1" : module.DisplayName(), shown);
        }
        const auto modules = this->general_.EnabledModules();
        for (size_t index = 0; index < modules.size(); ++index)
        {
            if (modules[index] == &this->actionbars_ || name != modules[index]->Id()) continue;
            // The Enabled Modules row's route: its toggle, OnOptionChanged and a save. A module's first settings
            // view holds its own Enabled switch (Pet's last view can be Pet Target), so the row is read there.
            auto& module = *modules[index];
            const auto view = module.ConfigView();
            module.SelectConfigView(0);
            const auto row = general_module::enabled_modules_option + index;
            const auto option = this->general_.Option(row);
            if (option.toggle != nullptr && VisibilityShown(words[1], *option.toggle) != *option.toggle && this->config_.ActivateToggle(option)) this->general_.OnOptionChanged(row);
            module.SelectConfigView(view);
            if (option.toggle == nullptr) return std::nullopt;
            if (modules[index] == &this->chat_ && !*option.toggle) this->ReleaseChatInput();
            this->SaveSettings();
            return VisibilityReply(option.label, *option.toggle);
        }
        if (!reportUnknown && !barNumber) return std::nullopt;
        return i18n::Format("[XIUI+] Unknown module: %s. Use one of: %s.", typed[0].c_str(), JoinNames(this->ModuleCommandNames()).c_str());
    }
}
