#include "chat_module.hpp"
#include "chat_theme.hpp"
#include "localization/localization.hpp"

namespace
{
    using namespace xiui;
    using enum chat_topic;

    // Values 1–7 also identify the old Extra tab presets.
    constexpr const char* presets[]{"Blank", "All", "Chat", "Party", "Linkshell", "Tell", "Combat", "System", "Social", "Loot", "Crafting"};
    constexpr uint32_t shells = TopicBit(ls1) | TopicBit(ls2);
    constexpr uint32_t preset_topics[]{0, all_topics, conversation_topics, TopicBit(party), shells, TopicBit(tell),
        TopicBit(combat), TopicBit(chat_topic::system), shells | TopicBit(party) | TopicBit(tell), loot_topics, crafting_topics};
    static_assert(std::size(preset_topics) == std::size(presets));

    auto TabKey(size_t index, const char* field) -> std::string
    {
        return "tab_" + std::to_string(index + 1) + "_" + field;
    }
}

namespace xiui
{
    auto chat_module::TabTitle(size_t index) const -> const char*
    {
        if (index < builtin_tabs) return i18n::Text(chat_tab_names[index]);
        const auto& tab = this->custom_tabs_[index - builtin_tabs];
        if (!tab.name.empty()) return tab.name.c_str();
        return tab.preset == 0 ? i18n::Text("New tab") : i18n::Text(presets[tab.preset]);
    }

    auto chat_module::EditTab(int index) -> void
    {
        this->edit_tab_ = index;
        this->SyncTabEditor();
    }

    auto chat_module::SyncTabEditor(void) -> void
    {
        if (this->edit_tab_ < 0 || this->edit_tab_ >= this->CustomTabCount()) this->edit_tab_ = tab_overview;
        const auto topics = this->edit_tab_ == tab_overview ? 0u : this->custom_tabs_[this->edit_tab_].topics;
        for (size_t i = 0; i < this->selected_topics_.size(); ++i)
            this->selected_topics_[i] = (topics & (1u << i)) != 0;
    }

    auto chat_module::LoadTabs(const settings_store& store) -> void
    {
        this->custom_tabs_.clear();
        this->tab_changed_ = false;
        this->new_preset_ = 8;
        this->edit_tab_ = tab_overview;
        const auto count = store.ReadInt(this->Id(), "custom_tab_count", -1);
        int active = store.ReadInt(this->Id(), "custom_tab_active", -1);
        if (count < 0)
        {
            const auto first = store.ReadInt(this->Id(), "extra_tab_1", 0);
            const auto second = store.ReadInt(this->Id(), "extra_tab_2", 0);
            for (const auto preset : { first, second == first ? 0 : second })
            {
                if (preset < 1 || preset > 7) continue;
                if (this->active_tab_ == preset - 1)
                {
                    active = static_cast<int>(this->custom_tabs_.size());
                    this->SelectSource(this->secondary_ ? 1 : 0);
                }
                this->custom_tabs_.push_back({{}, preset, preset_topics[preset]});
            }
        }
        else
        {
            for (int i = 0; i < count; ++i)
            {
                const int mask = store.ReadInt(this->Id(), TabKey(i, "filters").c_str(), -1);
                if (mask < 0) break;
                const auto preset = std::clamp(store.ReadInt(this->Id(), TabKey(i, "preset").c_str(), 0), 0, static_cast<int>(std::size(presets)) - 1);
                auto name = store.ReadString(this->Id(), TabKey(i, "name").c_str());
                this->custom_tabs_.push_back({std::move(name), preset, static_cast<uint32_t>(mask) & all_topics});
            }
        }
        this->tabs_.assign(builtin_tabs + this->custom_tabs_.size(), {});
        if (active >= 0 && static_cast<size_t>(active) < this->custom_tabs_.size())
        {
            this->active_tab_ = static_cast<int>(builtin_tabs) + active;
        }
        this->SyncTabEditor();
    }

    auto chat_module::SaveTabs(const settings_store& store) const -> void
    {
        const int active = this->active_tab_ - static_cast<int>(builtin_tabs);
        store.WriteInt(this->Id(), "custom_tab_active", std::max(-1, active));
        store.WriteInt(this->Id(), "custom_tab_count", static_cast<int>(this->custom_tabs_.size()));
        for (size_t i = 0; i < this->custom_tabs_.size(); ++i)
        {
            const auto& tab = this->custom_tabs_[i];
            store.WriteString(this->Id(), TabKey(i, "name").c_str(), tab.name);
            store.WriteInt(this->Id(), TabKey(i, "preset").c_str(), tab.preset);
            store.WriteInt(this->Id(), TabKey(i, "filters").c_str(), static_cast<int>(tab.topics));
        }
    }

    auto chat_module::TabOption(const size_t index) -> module_option
    {
        const bool editing = this->edit_tab_ != tab_overview;
        if (index == new_preset)
            return module_option::Dropdown("Start with", "Starting filters for the next tab. Existing tabs stay unchanged.",
                &this->new_preset_, presets, std::size(presets)).Ordered(10, true).VisibleWhen(!editing);
        if (index == add_tab)
            return module_option::Action("New tab", "Add a tab to this window using the selected preset.", "+ Add tab").Ordered(11).VisibleWhen(!editing);

        if (index == tab_name)
            return module_option::Text("Tab name", "Leave blank for the preset name.",
                editing ? &this->custom_tabs_[this->edit_tab_].name : nullptr, 48).Ordered(20, true).VisibleWhen(editing);
        if (index == move_left || index == move_right)
        {
            auto option = index == move_left ?
                module_option::Action("Move left", "Move this tab one place to the left.", "Move left") :
                module_option::Action("Move right", "Move this tab one place to the right.", "Move right");
            option.available = editing && (index == move_left ? this->edit_tab_ > 0 : this->edit_tab_ + 1 < this->CustomTabCount());
            return option.Ordered(index == move_left ? 80 : 81, index == move_left).VisibleWhen(option.available);
        }
        if (index == remove_tab)
        {
            auto option = module_option::Action("Remove tab", "Remove the selected tab from this window.", "Remove");
            option.warning = true;
            option.confirmation = "Remove this tab? Chat history will be kept.";
            return option.Ordered(100).VisibleWhen(editing);
        }
        static constexpr const char* public_types[]{"Say", "Shout", "Yell", "Emotes"};
        static constexpr const char* social_types[]{"Party", "Tell", "LS1", "LS2"};
        static constexpr const char* channels[]{"Unity", "Assist E", "Assist J", "Other chat"};
        static constexpr const char* logs[]{"Combat", "System", "NPC dialogue"};
        static constexpr const char* battle[]{"Damage", "Healing", "Magic", "Abilities"};
        static constexpr const char* loot[]{"Drops", "Treasure pool", "Gil"};
        static constexpr const char* crafting[]{"Synthesis", "Gathering"};
        const auto group = [&](const char* title, const char* help, chat_topic first, std::span<const char* const> labels) {
            auto flags = std::span{this->selected_topics_}.subspan(static_cast<size_t>(first), labels.size());
            return module_option::ToggleButtons(title, help, flags, labels).Ordered(40 + static_cast<int>(index)).VisibleWhen(editing);
        };
        switch (index)
        {
        case public_chat: return group("Public chat", "Includes the selected channels from both game windows.", chat_topic::say, public_types);
        case conversations: return group("Conversations", "Party includes alliance chat. Each linkshell can be selected separately.", chat_topic::party, social_types);
        case community: return group("Community", "Additional chat channels from both game windows.", chat_topic::unity, channels);
        case general_logs: return group("Full logs", "Includes all messages in each selected category. System includes NPC dialogue.", chat_topic::combat, logs);
        case battle_messages: return group("Battle details", "Also include matching English or Japanese battle messages.", chat_topic::damage, battle);
        case loot_messages: return group("Loot", "Also include matching English or Japanese loot messages.", chat_topic::drops, loot);
        default: return group("Crafting", "Also include matching English or Japanese crafting and gathering messages.", chat_topic::synthesis, crafting);
        }
    }

    auto chat_module::ChangeTabOption(const size_t index) -> void
    {
        if (index == new_preset || index == tab_name) return;
        if (index == add_tab)
        {
            const int preset = this->new_preset_;
            this->edit_tab_ = static_cast<int>(this->custom_tabs_.size());
            this->custom_tabs_.push_back({{}, preset, preset_topics[preset]});
            this->tabs_.emplace_back();
            const std::string base = this->TabTitle(this->tabs_.size() - 1);
            auto& name = this->custom_tabs_.back().name;
            for (int suffix = 2; ; ++suffix)
            {
                const auto& title = name.empty() ? base : name;
                bool duplicate{};
                for (int i = 0; i < this->edit_tab_; ++i)
                    if (title == this->TabTitle(builtin_tabs + i)) { duplicate = true; break; }
                if (!duplicate) break;
                name = base + " " + std::to_string(suffix);
            }
            this->SyncTabEditor();
            this->SelectTab(this->tabs_.size() - 1);
            return;
        }
        if (this->edit_tab_ == tab_overview) return;
        const int selected = static_cast<int>(builtin_tabs) + this->edit_tab_;
        if (index == move_left || index == move_right)
        {
            const int next = this->edit_tab_ + (index == move_left ? -1 : 1);
            if (next < 0 || static_cast<size_t>(next) >= this->custom_tabs_.size()) return;
            std::swap(this->custom_tabs_[this->edit_tab_], this->custom_tabs_[next]);
            std::swap(this->tabs_[selected], this->tabs_[builtin_tabs + next]);
            const int destination = static_cast<int>(builtin_tabs) + next;
            if (this->active_tab_ == selected) this->active_tab_ = destination;
            else if (this->active_tab_ == destination) this->active_tab_ = selected;
            this->edit_tab_ = next;
        }
        else if (index == remove_tab)
        {
            this->custom_tabs_.erase(this->custom_tabs_.begin() + this->edit_tab_);
            this->tabs_.erase(this->tabs_.begin() + selected);
            if (this->active_tab_ == selected) this->SelectSource(this->source_);
            else if (this->active_tab_ > selected) --this->active_tab_;
            this->EditTab(std::min(this->edit_tab_, this->CustomTabCount() - 1));
        }
        else if (index >= public_chat && index <= craft_messages)
        {
            auto& mask = this->custom_tabs_[this->edit_tab_].topics;
            mask = 0;
            for (size_t i = 0; i < this->selected_topics_.size(); ++i)
                if (this->selected_topics_[i]) mask |= 1u << i;
            this->tabs_[selected] = {};
            if (this->active_tab_ == selected) this->SelectTab(selected);
        }
        this->cache_revision_ = UINT64_MAX;
    }

    auto chat_module::MatchesTab(size_t index, uint32_t mode, uint32_t windows, uint32_t topics) const -> bool
    {
        if (index < builtin_tabs) return ChatTabMatches(static_cast<chat_tab>(index), mode, windows);
        return windows && (this->custom_tabs_[index - builtin_tabs].topics & topics);
    }

    auto chat_module::Admits(size_t index, const chat_event& event, uint32_t previous) const -> bool
    {
        const auto* line = this->CapturedLine(event.sequence);
        const auto topics = line ? line->topics : 0;
        return this->MatchesTab(index, event.mode, event.windows, topics) && !this->MatchesTab(index, event.mode, previous, topics);
    }

    auto chat_module::SelectTab(size_t index) -> void
    {
        if (index < builtin_tabs)
        {
            const auto window1 = static_cast<size_t>(chat_tab::window1);
            this->SelectSource(static_cast<int>(index >= window1 ? index - window1 : index + 2));
            return;
        }
        this->active_tab_ = static_cast<int>(index);
        auto& tab = this->tabs_[index];
        if (!tab.scroll) tab.unread = 0;
        this->message_entrances_.clear();
        this->ResetCollapse();
    }

    auto chat_module::VisibleTabCount(void) const -> size_t
    {
        const size_t native = this->visible_tabs_[0] + this->visible_tabs_[1];
        return this->custom_tabs_.size() + (native || this->custom_tabs_.empty() ? native : 1);
    }

    auto chat_module::VisibleTab(size_t position) const -> size_t
    {
        if (!this->visible_tabs_[0] && !this->visible_tabs_[1])
        {
            // Keep a way back to the original view when both native tabs are hidden.
            if (position == 0) return this->source_ < 2 ? static_cast<size_t>(chat_tab::window1) + this->source_ : this->source_ - 2;
            return builtin_tabs + position - 1;
        }
        for (size_t i = 0; i < this->visible_tabs_.size(); ++i)
        {
            if (!this->visible_tabs_[i]) continue;
            if (!position) return static_cast<size_t>(chat_tab::window1) + i;
            --position;
        }
        return builtin_tabs + position;
    }

    auto chat_module::CycleTab(int direction) -> bool
    {
        const auto count = this->VisibleTabCount();
        if (!count) return false;
        size_t pos{};
        while (pos < count && this->VisibleTab(pos) != static_cast<size_t>(this->active_tab_)) ++pos;
        if (pos == count) pos = direction < 0 ? count - 1 : 0;
        else pos = (pos + (direction < 0 ? count - 1 : 1)) % count;
        this->SelectTab(this->VisibleTab(pos));
        return true;
    }

    auto chat_module::LayoutTabs(layout& result, float frameTop, const ui::design_system& design) const -> void
    {
        const size_t count = this->VisibleTabCount();
        if (!count && (!this->hovered_ || result.content.height <= 0)) return;
        const bool xiv = design.IsXiv1Theme(ui::style_part::chat);
        const auto style = ChatTabProfile(design, this->chrome_).style;
        const float height = xiv ? XivChatTabHeight(design, style) : 24.0f;
        const float gap = xiv ? 1.0f : 2.0f;
        const float padding = xiv ? 18.0f : 22.0f;
        const float tabWidth = 56 + padding;
        // The first + must touch the window to stay visible as the pointer moves onto it.
        const float top = frameTop - height - (!xiv && count ? 4.0f : 0.0f);
        constexpr float button = 24;
        if (!count)
        {
            result.add_button = {result.content.x + result.content.width - button, top, button, height};
            return;
        }
        result.tabs.resize(this->tabs_.size());
        float x = result.content.x;
        float width = std::max(1.0f, result.content.width - button - gap);
        size_t first{}, last = count;
        if (width < count * tabWidth && count > 1)
        {
            const float arrow = std::min(24.0f, width * 0.2f);
            result.prev_tab = {x, top, arrow, height};
            result.next_tab = {result.content.x + result.content.width - arrow, top, arrow, height};
            x += arrow + gap;
            width -= 2 * (arrow + gap);
            const auto capacity = std::max<size_t>(1, static_cast<size_t>(std::max(0.0f, width) / tabWidth));
            for (size_t i = 0; i < count; ++i)
                if (this->VisibleTab(i) == static_cast<size_t>(this->active_tab_)) { first = i / capacity * capacity; break; }
            last = std::min(count, first + capacity);
        }
        const float maximum = std::max(1.0f, (width + gap) / static_cast<float>(last - first) - gap);
        for (size_t i = first; i < last; ++i)
        {
            const auto tab = this->VisibleTab(i);
            const float w = std::min(maximum, design.MeasureText(this->TabTitle(tab), style) + padding);
            result.tabs[tab] = {x, top, w, height};
            x += w + gap;
        }
        result.add_button = {x, top, button, height};
    }
}
