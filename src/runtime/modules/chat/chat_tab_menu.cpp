#include "chat_tab_menu.hpp"
#include <cmath>
#include "chat_module.hpp"
#include "config/config_controls.hpp"
#include "ui/native_ui_sounds.hpp"

namespace xiui
{
    namespace
    {
        constexpr float width = 190, header = 30, pitch = 26;
        auto Inside(const ui::rect& area, float x, float y) -> bool
        { return x >= area.x && x < area.x + area.width && y >= area.y && y < area.y + area.height; }
    }

    auto chat_tab_menu::panel::Row(int index) const -> ui::rect
    { return {this->bounds.x + 6, this->bounds.y + header + pitch * index, width - 12, pitch}; }

    auto chat_tab_menu::Valid() const -> bool
    {
        return this->owner_ && this->tab_ == this->owner_->EditedTab() && this->tab_ < this->owner_->CustomTabCount();
    }

    auto chat_tab_menu::Open(chat_module& chat, int index, float x, float y, const D3DVIEWPORT8& viewport,
        float scale, ui::native_ui_sounds& sounds) -> void
    {
        this->Close();
        if (index < chat_module::tab_overview || index >= chat.CustomTabCount() || !viewport.Width || !viewport.Height) return;
        this->owner_ = &chat;
        this->sounds_ = &sounds;
        this->tab_ = index;
        this->panels_[0].selected = 0;
        chat.EditTab(index);
        scale = std::min({scale, viewport.Width / (3 * width + 12), viewport.Height / 340.0f});
        this->transform_ = {scale, scale};
        this->viewport_ = {viewport.X / scale + 4, viewport.Y / scale + 4, viewport.Width / scale - 8, viewport.Height / scale - 8};
        this->PlaceRoot({x, y, 0, 0}, command::root);
        sounds.MenuOpened(::GetTickCount64());
    }

    auto chat_tab_menu::PlaceRoot(ui::rect anchor, command type) -> void
    {
        anchor = this->transform_.Inverse(anchor);
        const float right = this->viewport_.x + this->viewport_.width;
        const float bottom = this->viewport_.y + this->viewport_.height;
        const float gap = anchor.height > 0 ? 2.0f : 0.0f;
        auto& root = this->panels_[0];
        this->left_ = anchor.x + width * 3 > right && anchor.x >= this->viewport_.x + width * 2;
        this->Fill(root, type);
        root.bounds.x = this->left_ ? std::min(anchor.x, right - width) : std::clamp(anchor.x, this->viewport_.x, right - width * 3);
        const float below = anchor.y + anchor.height + gap;
        const float above = anchor.y - root.bounds.height - gap;
        const float last = bottom - root.bounds.height;
        root.bounds.y = std::clamp(below <= last ? below : above, this->viewport_.y, last);
    }

    auto chat_tab_menu::ActiveTabBounds(chat_module& chat, const ui::design_system& design) -> ui::rect
    {
        const auto transform = design.Transform(chat.State().transform);
        const auto layout = chat.Layout(design);
        const size_t active = chat.active_tab_;
        return chat.State().transform.Map(active < layout.tabs.size() && layout.tabs[active].width > 0 ?
            layout.tabs[active] : chat.State().bounds);
    }

    auto chat_tab_menu::OpenCurrent(chat_module& chat, const ui::design_system& design, const D3DVIEWPORT8& viewport,
        float scale, ui::native_ui_sounds& sounds) -> void
    {
        const size_t active = chat.active_tab_;
        const auto bounds = ActiveTabBounds(chat, design);
        this->Open(chat, active < chat_module::builtin_tabs ? chat_module::tab_overview :
            static_cast<int>(active - chat_module::builtin_tabs), bounds.x, bounds.y, viewport, scale, sounds);
    }

    auto chat_tab_menu::AnchorNewTab(const ui::design_system& design) -> void
    {
        this->anchor_new_tab_ = false;
        this->PlaceRoot(ActiveTabBounds(*this->owner_, design), command::root);
    }

    auto chat_tab_menu::ShowPresets(ui::rect anchor) -> void
    {
        if (!this->Valid() || this->depth_ != 0) return;
        this->hovered_ = this->pressed_ = {};
        this->hover_at_ = 0;
        this->anchor_new_tab_ = false;
        auto& root = this->panels_[0];
        root.selected = 0;
        if (anchor.height > 0) return this->PlaceRoot(anchor, command::presets);
        this->Fill(root, command::presets);
        const float last = this->viewport_.y + this->viewport_.height - root.bounds.height;
        root.bounds.y = std::clamp(root.bounds.y, this->viewport_.y, last);
    }

    auto chat_tab_menu::Close() -> void
    {
        this->owner_ = nullptr;
        this->anchor_new_tab_ = false;
        this->name_.Cancel();
        this->depth_ = 0;
        this->pressed_ = this->hovered_ = {};
        this->hover_at_ = 0;
    }

    auto chat_tab_menu::Fill(panel& out, command type, size_t index) -> void
    {
        auto& chat = *this->owner_;
        out.items.clear();
        const auto add = [&](command action, const char* label, size_t value = 0, std::string suffix = {}) {
            out.items.push_back({action, i18n::Text(label), std::move(suffix), value});
        };
        const auto arrow = this->left_ ? "<" : ">";
        switch (type)
        {
        case command::root:
            out.title = this->tab_ < 0 ? i18n::Text("Manage tabs") : chat.CustomTabTitle(this->tab_);
            if (this->tab_ >= 0)
            {
                add(command::filters, "Filters", 0, arrow);
                add(command::rename, "Rename");
                if (this->tab_ > 0) add(command::left, "Move left");
                if (this->tab_ + 1 < chat.CustomTabCount()) add(command::right, "Move right");
            }
            add(command::windows, "Window tabs", 0, arrow);
            add(command::settings, "Tab settings");
            if (this->tab_ >= 0) add(command::remove, "Remove tab");
            break;
        case command::filters:
            out.title = i18n::Text("Filters");
            for (size_t i = chat_module::public_chat; i <= chat_module::craft_messages; ++i)
            {
                const auto group = chat.TabOption(i);
                const auto count = std::count(group.button_toggles.begin(), group.button_toggles.end(), true);
                add(command::group, group.label, i, (count ? std::to_string(count) + "  " : "") + arrow);
            }
            break;
        case command::group:
        {
            const auto group = chat.TabOption(index);
            out.title = i18n::Text(group.label);
            for (size_t i = 0; i < group.choice_count; ++i)
                add(command::toggle, group.choices[i], i, i18n::Text(group.button_toggles[i] ? "ON" : "OFF"));
            break;
        }
        case command::windows:
            out.title = i18n::Text("Window tabs");
            for (size_t i = 0; i < 2; ++i)
            {
                const auto option = chat.WindowTabStart() + i;
                const auto tab = chat.Option(option);
                add(command::window, tab.label, option, i18n::Text(*tab.toggle ? "ON" : "OFF"));
            }
            break;
        case command::presets:
        {
            out.title = i18n::Text("New tab");
            const auto presets = chat.TabOption(chat_module::new_preset);
            for (size_t i = 0; i < presets.choice_count; ++i) add(command::add, presets.choices[i], i);
            break;
        }
        case command::rename:
            out.title = i18n::Text("Tab name");
            this->name_.Open(chat.CustomTabTitle(this->tab_), 48);
            add(command::input, "Tab name");
            add(command::save, "Save");
            add(command::cancel, "Cancel");
            break;
        case command::remove:
            out.title = i18n::Text("Remove this tab?");
            add(command::cancel, "Cancel");
            add(command::confirm, "Remove");
            break;
        default: return;
        }
        out.bounds.width = width;
        out.bounds.height = header + pitch * out.items.size() + 7;
    }

    auto chat_tab_menu::Hit(float x, float y) const -> hit
    {
        x = this->transform_.InverseX(x);
        y = this->transform_.InverseY(y);
        for (int i = this->depth_; i >= 0; --i)
        {
            const auto& panel = this->panels_[i];
            if (!Inside(panel.bounds, x, y)) continue;
            const int row = static_cast<int>(std::floor((y - panel.bounds.y - header) / pitch));
            return {i, row >= 0 && row < static_cast<int>(panel.items.size()) ? row : -1};
        }
        return {};
    }

    auto chat_tab_menu::Expand(int level) -> void
    {
        auto& parent = this->panels_[level];
        const auto& item = parent.items[parent.selected];
        auto& child = this->panels_[level + 1];
        child.selected = 0;
        this->Fill(child, item.action, item.index);
        child.bounds.x = parent.bounds.x + (this->left_ ? -width : width);
        child.bounds.y = std::clamp(parent.Row(parent.selected).y - header, this->viewport_.y,
            this->viewport_.y + this->viewport_.height - child.bounds.height);
        this->depth_ = level + 1;
    }

    auto chat_tab_menu::Select(hit at) -> void
    {
        if (at.level < this->depth_) this->name_.Cancel();
        this->depth_ = at.level;
        this->panels_[at.level].selected = at.row;
        this->hover_at_ = 0;
    }

    auto chat_tab_menu::Back() -> result
    {
        if (!this->depth_) return result::close;
        this->name_.Cancel();
        --this->depth_;
        this->hovered_ = {};
        this->hover_at_ = 0;
        return result::none;
    }

    auto chat_tab_menu::Activate(hit at) -> result
    {
        this->Select(at);
        this->sounds_->Select(::GetTickCount64());
        auto& chat = *this->owner_;
        auto& root = this->panels_[0];
        const auto& item = this->panels_[at.level].items[at.row];
        switch (item.action)
        {
        case command::toggle:
        {
            auto& groups = this->panels_[1];
            const auto group = groups.items[groups.selected].index;
            if (!chat.TabOption(group).ToggleButton(item.index)) return result::none;
            chat.ChangeTabOption(group);
            this->Fill(groups, command::filters);
            this->Fill(this->panels_[2], command::group, group);
            return result::changed;
        }
        case command::window:
        {
            const auto tab = chat.Option(item.index);
            *tab.toggle = !*tab.toggle;
            chat.OnOptionChanged(item.index);
            this->Fill(this->panels_[1], command::windows);
            return result::changed;
        }
        case command::input: this->name_.SelectAll(); return result::none;
        case command::save:
            *chat.TabOption(chat_module::tab_name).text = this->name_.Editor().Text();
            chat.ChangeTabOption(chat_module::tab_name);
            this->Back();
            this->Fill(root, command::root);
            return result::changed;
        case command::add:
            chat.new_preset_ = static_cast<int>(item.index);
            chat.ChangeTabOption(chat_module::add_tab);
            this->tab_ = chat.EditedTab();
            this->hovered_ = {};
            this->hover_at_ = 0;
            root.selected = 0;
            this->Fill(root, command::root);
            // Selecting a new filter can resize chat or switch pages on the next layout.
            this->anchor_new_tab_ = true;
            return result::changed;
        case command::left:
        case command::right:
            chat.ChangeTabOption(item.action == command::left ? chat_module::move_left : chat_module::move_right);
            return result::changed_close;
        case command::confirm:
            chat.ChangeTabOption(chat_module::remove_tab);
            return result::changed_close;
        case command::settings: return result::settings;
        case command::cancel: return this->Back();
        default: this->Expand(at.level); return result::none;
        }
    }

    auto chat_tab_menu::Pointer(uint32_t message, float x, float y, uint64_t now) -> result
    {
        const auto at = this->Hit(x, y);
        if (message == WM_MOUSEMOVE && at != this->hovered_)
        {
            this->hovered_ = at;
            this->hover_at_ = at.row < 0 ? 0 : now + 140;
            if (at.row >= 0) this->sounds_->Play(ui::native_ui_sound::hover);
        }
        if (message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK)
        {
            this->hover_at_ = 0;
            this->pressed_ = at;
            if (at.level < 0) return result::close;
        }
        if (message == WM_LBUTTONUP)
        {
            const auto pressed = std::exchange(this->pressed_, hit{});
            if (at == pressed && at.row >= 0) return this->Activate(at);
        }
        if (message == WM_RBUTTONDOWN || message == WM_RBUTTONDBLCLK) return result::close;
        return result::none;
    }

    auto chat_tab_menu::Navigate(controller_action action, bool repeated) -> result
    {
        using enum controller_action;
        if (repeated && action != up && action != down) return result::none;
        this->hovered_ = this->pressed_ = {};
        this->hover_at_ = 0;
        auto& current = this->panels_[this->depth_];
        if (action == cancel || action == left) return this->Back();
        if (action == actions) { this->ShowPresets(); return result::none; }
        if (action == up || action == down)
        {
            const int count = static_cast<int>(current.items.size());
            current.selected = (current.selected + (action == up ? count - 1 : 1)) % count;
            this->sounds_->Play(ui::native_ui_sound::hover);
        }
        const auto selected = current.items[current.selected].action;
        if (action == confirm || (action == right && (selected == command::group || selected == command::filters ||
            selected == command::windows || selected == command::rename || selected == command::remove)))
            return this->Activate({this->depth_, selected == command::input ? 1 : current.selected});
        return result::none;
    }

    auto chat_tab_menu::Key(WPARAM key, LPARAM flags, HWND window) -> result
    {
        if (flags & 0x80000000u) return result::none;
        const bool repeated = (flags & 0x40000000u) != 0;
        if (this->name_.Focused() && key != VK_RETURN && key != VK_ESCAPE && key != VK_UP && key != VK_DOWN && key != VK_TAB)
        {
            this->panels_[this->depth_].selected = 0;
            this->name_.HandleKey(key, flags, window);
            return result::none;
        }
        using enum controller_action;
        return this->Navigate(key == VK_LEFT ? left : key == VK_RIGHT ? right : key == VK_UP ? up :
            key == VK_DOWN || key == VK_TAB ? down : key == VK_ESCAPE ? cancel :
            key == VK_ADD || key == VK_OEM_PLUS ? actions : key == VK_RETURN || key == VK_SPACE ? confirm : none, repeated);
    }

    auto chat_tab_menu::UpdateHover(uint64_t now) -> void
    {
        const auto at = this->hovered_;
        if (!this->hover_at_ || now < this->hover_at_ || this->pressed_.row >= 0 || this->name_.Focused()) return;
        this->hover_at_ = 0;
        if (at.level < 0 || at.level > this->depth_ || at.row < 0) return;
        const auto& current = this->panels_[at.level];
        if (at.row >= static_cast<int>(current.items.size()) || (at.level < this->depth_ && current.selected == at.row)) return;
        const auto action = current.items[at.row].action;
        // Hover reveals branches only. A leaf always needs an explicit activation.
        const bool branch = action == command::filters || action == command::group || action == command::windows;
        if (at.level < this->depth_ || branch) this->Select(at);
        if (branch) this->Expand(at.level);
    }

    auto chat_tab_menu::Draw(const ui::design_system& design, const ui::config_controls& controls, uint64_t now) -> void
    {
        this->UpdateHover(now);
        const auto transform = design.Transform(this->transform_);
        auto title = design.GetTheme().accent_text;
        title.alignment = ui::text_alignment::left;
        title.scale = 0.74f;
        for (int level = 0; level <= this->depth_; ++level)
        {
            const auto& current = this->panels_[level];
            const auto& b = current.bounds;
            controls.Panel(b);
            controls.ButtonText(current.title.c_str(), {b.x + 12, b.y + 4, b.width - 24, header - 6}, title);
            design.FillRect({b.x + 9, b.y + header - 1, b.width - 18, 1}, design.GetTheme().colors.border);
            for (int i = 0; i < static_cast<int>(current.items.size()); ++i)
            {
                const auto& row = current.items[i];
                const auto bounds = current.Row(i);
                const bool hovered = this->hovered_ == hit{level, i};
                const bool selected = i == current.selected && (level < this->depth_ || this->hovered_.row < 0);
                if (row.action == command::input) controls.TextInput(bounds, this->name_);
                else if (row.accessory.empty()) controls.NavigationItem(bounds, row.label.c_str(), selected, hovered, true, false);
                else controls.ListItem(bounds, row.label.c_str(), row.accessory.c_str(), selected, hovered);
            }
        }
    }
}
