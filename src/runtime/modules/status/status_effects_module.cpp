#include "localization/localization.hpp"
#include "status_effects_module.hpp"
#include "ui/status_classification.hpp"

#include <algorithm>
#include <cmath>

namespace xiui
{
    status_effects_module::status_effects_module(const bool debuffs) : debuffs_(debuffs)
    {
        if (debuffs) this->state_.bounds.y = 376;
        this->settings_.size = 32;
        this->settings_.columns = 8;
    }

    auto status_effects_module::ApplyTextDefaults(const ui::theme& theme) -> void
    {
        this->text_ = {module_text_profile{theme.title_text}, module_text_profile{theme.caption_text}, module_text_profile{theme.body_text}};
        for (auto& profile : this->text_) profile.style.scale = 0.85f;
    }

    auto status_effects_module::ResetDefaults(const ui::theme& theme) -> void
    {
        const auto bounds = this->state_.bounds;
        const auto* source = this->source_;
        auto* buffs = this->buffs_module_;
        *this = status_effects_module{this->debuffs_};
        this->state_.bounds = bounds;
        this->source_ = source;
        this->buffs_module_ = buffs;
        this->ApplyTextDefaults(theme);
    }

    auto status_effects_module::TextSection(const size_t index) const -> const char*
    {
        static constexpr const char* sections[2][3]{{"text.buffs.heading", "text.buffs.timers", "text.buffs.tooltip"},
            {"text.debuffs.heading", "text.debuffs.timers", "text.debuffs.tooltip"}};
        return sections[this->debuffs_ ? 1 : 0][index];
    }

    auto status_effects_module::Load(const settings_store& store) -> void
    {
        this->EndControllerBrowse();
        const auto* section = this->Section();
        this->settings_.Load(store, section);
        this->preview_ = store.ReadBool(section, "preview", false);
        this->follow_buffs_ = this->debuffs_ && store.ReadBool(section, "follow_buffs", false);
        this->combine_ = !this->debuffs_ && store.ReadBool(section, "combine_debuffs", false);
        this->focus_tooltips_ = store.ReadBool(section, "focus_tooltips", this->settings_.tooltips);
        this->tooltips_above_ = store.ReadBool(section, "tooltips_above", false);
        this->settings_.fixed_grid = store.ReadBool(section, "fixed_grid", false);
        this->settings_.minutes_seconds = store.ReadBool(section, "minutes_seconds", false);
        this->state_.enabled = this->settings_.enabled;
        this->settings_.enabled = true;
        this->state_.bounds = store.ReadRect(this->LayoutSection(), this->state_.bounds);
        this->state_.content_bounds = {};
        this->heading_ = store.ReadBool(section, "heading", true);
        this->background_ = store.ReadBool(section, "background", false);
        const auto number = [&](const char* key, const float fallback, const float minimum, const float maximum) {
            const auto value = store.ReadFloat(section, key, fallback);
            return std::clamp(std::isfinite(value) ? value : fallback, minimum, maximum);
        };
        this->settings_.size = number("size", 32, 12, 48);
        this->settings_.columns = number("columns", 8, 0, 32);
        this->container_.opacity = number("container_opacity", 1, 0, 1);
        this->container_.padding = number("padding", 6, 0, 24);
        this->selected_text_ = std::clamp(store.ReadInt(section, "selected_text", 0), 0, 2);
        for (size_t index = 0; index < this->text_.size(); ++index)
            this->text_[index] = LoadTextProfile(store, this->TextSection(index), this->text_[index]);
        this->container_.solid_black = store.ReadBool(this->Section(), "solid_black", false);
    }

    auto status_effects_module::Save(const settings_store& store) const -> void
    {
        store.WriteBool(this->Section(), "solid_black", this->container_.solid_black);
        const auto* section = this->Section();
        auto settings = this->settings_;
        store.WriteBool(section, "preview", this->preview_);
        if (this->debuffs_) store.WriteBool(section, "follow_buffs", this->follow_buffs_);
        else store.WriteBool(section, "combine_debuffs", this->combine_);
        store.WriteBool(section, "focus_tooltips", this->focus_tooltips_);
        store.WriteBool(section, "tooltips_above", this->tooltips_above_);
        store.WriteBool(section, "fixed_grid", settings.fixed_grid);
        store.WriteBool(section, "minutes_seconds", settings.minutes_seconds);
        settings.enabled = this->state_.enabled;
        settings.Save(store, section);
        store.WriteRect(this->LayoutSection(), this->state_.bounds);
        store.WriteBool(section, "heading", this->heading_);
        store.WriteBool(section, "background", this->background_);
        store.WriteFloat(section, "container_opacity", this->container_.opacity);
        store.WriteFloat(section, "padding", this->container_.padding);
        store.WriteInt(section, "selected_text", this->selected_text_);
        for (size_t index = 0; index < this->text_.size(); ++index)
            SaveTextProfile(store, this->TextSection(index), this->text_[index]);
    }

    auto status_effects_module::ConfigSections(void) const -> std::span<const module_config_section>
    {
        static constexpr module_config_section sections[]{
            {"General", "Your current native status effects and available countdowns.", "general"},
            {"Layout", "Independent group position, wrapping, icon size and spacing.", "layout"},
            {"Appearance", "Native status artwork and optional window background.", "appearance"},
            {"Text", "Heading, countdown and game effect details.", "text"}};
        return sections;
    }

    auto status_effects_module::ContentConfigSectionContains(const size_t section, const size_t index) -> bool
    {
        if (index == black_option) return section == 2;
        if (section >= this->ConfigSections().size() || index >= this->OptionCount()) return false;
        if (index >= preference_options_start) return section == (index == preference_options_start + 4 ? 1 : 0);
        if (index >= text_options_start) return section == 3;
        if (index >= appearance_options_start)
        {
            switch (index - appearance_options_start)
            {
            case 0: return section == 0;
            case 1: case 2: return section == 2;
            case 3: case 4: return section == 1;
            default: return section == 3;
            }
        }
        if (index == 12) return section == 3;
        if (index == 15) return section == 0;
        if (index == 11) return section == 1;
        if (index == 14 || index == 17) return section == 2;
        if ((index >= 1 && index <= 6) || index == 13 || index == 16) return section == 1;
        return section == 0;
    }

    auto status_effects_module::ContentOption(const size_t index) -> module_option
    {
        if (index == 0) return module_option::Toggle("Enabled", "Show this group of your native status effects.", &this->state_.enabled).Ordered(-50);
        if (index == preference_options_start) return module_option::Toggle("Show preview", "Show a few sample effects and countdowns in edit mode only.", &this->preview_).Ordered(-20);
        if (this->debuffs_ && index == preference_options_start + 1)
            return module_option::Toggle("Follow Buffs settings", "Match Buffs icon, timer, text, heading and container settings. Position, width, visibility and preview stay independent.", &this->follow_buffs_).Ordered(-40);
        if (index == preference_options_start + 1)
            return module_option::Toggle("Combine buffs and debuffs", "Show all effects in Buffs in game order. Turn off to restore the separate Debuffs window.", &this->combine_).Ordered(-40);
        auto& style = this->StyleModule();
        const auto inherited = [&](module_option option) {
            if (&style != this)
            {
                option.available = false;
                option.description = "Follows Buffs. Turn off Follow Buffs settings under General to customize Debuffs.";
            }
            return option;
        };
        if (index == black_option) return inherited(module_option::BlackBackground(&style.container_.solid_black)).VisibleWhen(style.background_);
        const bool anyTooltips = style.settings_.tooltips || style.focus_tooltips_;
        if (index == 7)
            return inherited(module_option::Toggle("Status timers", "Show a countdown when the game supplies a remaining duration.", &style.settings_.timers).Ordered(850));
        if (index == 10)
            return inherited(module_option::Toggle("Mouse tooltips", "Show effect details when the pointer is over an icon.", &style.settings_.tooltips).Ordered(870, true));
        if (index == preference_options_start + 2)
            return inherited(module_option::Toggle("Keyboard and controller tooltips", "Show effect details when browsing icons with the keyboard or controller.", &style.focus_tooltips_).Ordered(871));
        if (index == preference_options_start + 3)
            return inherited(module_option::Toggle("Tooltips above icons", "Place details above the group, or below it when there is no room above.", &style.tooltips_above_).Ordered(872)).VisibleWhen(anyTooltips);
        if (index == preference_options_start + 4)
            return inherited(module_option::Toggle("Fixed icon grid", "Reserve a full row so new effects do not move existing icons to the left.", &style.settings_.fixed_grid).Ordered(203));
        if (index == preference_options_start + 5)
            return inherited(module_option::Toggle("Always show minutes and seconds", "Show 90:00 for 90 minutes and 00:30 for 30 seconds. Turn off to use whole hours for long effects.", &style.settings_.minutes_seconds).Ordered(853)).VisibleWhen(style.settings_.timers);
        if (index < appearance_options_start) return inherited(style.settings_.Option(index));
        if (index >= text_options_start) return inherited(TextProfileOption(index - text_options_start, style.text_[this->selected_text_])).VisibleWhen(
            this->selected_text_ == 0 ? style.heading_ : this->selected_text_ == 1 ? style.settings_.enabled : style.settings_.enabled && anyTooltips);
        static constexpr const char* profiles[]{"Heading", "Timers", "Tooltip"};
        switch (index - appearance_options_start)
        {
        case 0: return inherited(module_option::Toggle("Heading", "Show the group's name above its icons.", &style.heading_));
        case 1: return inherited(module_option::Toggle("Container", "Use the shared native window background.", &style.background_, module_option_group::appearance).Ordered(-10));
        case 2: return inherited(module_option::Slider("Container opacity", "Opacity of the native group container.", &style.container_.opacity, 0, 1, 0.05f, module_option_group::appearance).Ordered(450)).VisibleWhen(style.background_);
        case 3: return inherited(module_option::Slider("Padding", "Space around the heading and status icons.", &style.container_.padding, 0, 24, 1).Ordered(402));
        case 4: return ModuleWidthOption(this->state_);
        default: return module_option::Element("Selected text", "Edit heading, timers and tooltip styles separately.", &this->selected_text_, profiles, 3, module_option_group::text);
        }
    }

    auto status_effects_module::Effects(const bool editing) const -> effect_list
    {
        effect_list result;
        if (this->MergedIntoBuffs()) return result;
        if (editing && this->preview_)
        {
            constexpr std::array<uint16_t, 6> buffs{33, 40, 41, 42, 43, 116}, debuffs{2, 3, 4, 5, 6, 7};
            const auto& ids = this->debuffs_ ? debuffs : buffs;
            for (size_t index = 0; index < ids.size(); ++index)
                result.entries[result.count++] = {ids[index], 0, 0, ::GetTickCount64() + (index + 1) * 15000, false};
            if (this->combine_)
                for (const auto id : debuffs) result.entries[result.count++] = {id, 0, 0, ::GetTickCount64() + 30000, false};
            return result;
        }
        if (this->source_ == nullptr) return result;
        const auto& player = this->source_->Members()[0];
        if (!player.active || !player.buffs_known) return result;
        result.player = player.id;
        for (size_t index = 0; index < std::min(player.buff_count, player.buffs.size()); ++index)
        {
            const auto effect = player.buffs[index];
            if (effect == 255 || effect > 1023 || (!this->combine_ && ui::IsDebuffStatus(effect) != this->debuffs_)) continue;
            result.entries[result.count++] = {effect, 0, 0, player.buff_expires[index], false};
        }
        return result;
    }

    auto status_effects_module::ShouldRender(const hud_snapshot&) const -> bool
    { return this->state_.enabled && this->Effects().count != 0; }

    auto status_effects_module::HeadingHeight(void) const -> float
    { const auto& style = this->StyleModule(); return style.heading_ ? std::max(16.0f, style.text_[0].style.scale * 18) + 4 : 0; }

    auto status_effects_module::StripBounds(void) const -> ui::rect
    {
        const auto inset = this->OuterInset();
        return {this->state_.bounds.x + inset, this->state_.bounds.y + inset + this->HeadingHeight(),
            std::max(1.0f, this->state_.bounds.width - inset * 2), 0};
    }

    auto status_effects_module::Layout(const effect_list& effects, const uint64_t now) const -> ui::status_strip_layout
    {
        const auto& style = this->StyleModule();
        // Keep the icon grid stable when the last timed effect expires.
        return this->design_ != nullptr ? ui::LayoutStatusStrip(effects.Effects(), this->StripBounds(), now, style.text_[1], *this->design_, style.settings_, true) :
            ui::LayoutStatusStrip(effects.count, this->StripBounds(), style.settings_);
    }

    auto status_effects_module::Render(const hud_snapshot&, const module_render_context& context) -> void
    {
        this->design_ = &context.Design();
        const auto now = ::GetTickCount64();
        const auto& style = this->StyleModule();
        const auto effects = this->Effects(context.IsEditing());
        const auto strip = this->Layout(effects, now);
        const auto inset = this->OuterInset();
        const auto emptyHeight = effects.count == 0 && context.IsEditing() ? std::max(16.0f, style.text_[1].style.scale * 18) : 0;
        this->state_.minimum_width = std::max(style.settings_.size, strip.cell_width) + inset * 2;
        this->state_.bounds.width = std::max(this->state_.bounds.width, this->state_.minimum_width);
        this->state_.minimum_height = inset * 2 + this->HeadingHeight() + std::max(emptyHeight,
            ui::StatusStripHeight(strip, style.settings_));
        this->state_.bounds.height = this->state_.minimum_height;
        if (style.background_) context.DrawContainer(this->state_.bounds, style.container_);
        if (style.heading_)
        {
            const ui::rect heading{this->state_.bounds.x + inset, this->state_.bounds.y + inset,
                this->state_.bounds.width - inset * 2, this->HeadingHeight() - 4};
            const auto title = std::string{i18n::Text(this->combine_ ? "Status Effects" : this->DisplayName())} + (context.IsEditing() && this->preview_ ? i18n::Text(" (Preview)") : "");
            context.DrawText(title.c_str(), heading, heading, style.text_[0]);
        }
        ui::DrawStatusStrip(effects.Effects(), this->StripBounds(), now, style.text_[1], context, style.settings_, &strip);
        if (emptyHeight > 0)
        {
            const auto at = this->StripBounds();
            const ui::rect empty{at.x, at.y, at.width, emptyHeight};
            context.DrawText(i18n::Text(this->combine_ ? "No active effects" : this->debuffs_ ? "No active debuffs" : "No active buffs"), empty, empty, style.text_[1]);
        }
        auto measured = this->state_.bounds;
        if (strip.count > 0)
        {
            const auto x = std::min(measured.x, strip.bounds.x), y = std::min(measured.y, strip.bounds.y);
            measured = {x, y, std::max(measured.x + measured.width, strip.bounds.x + strip.bounds.width) - x,
                std::max(measured.y + measured.height, strip.bounds.y + strip.bounds.height) - y};
        }
        this->state_.content_bounds = {measured.x - this->state_.bounds.x, measured.y - this->state_.bounds.y, measured.width, measured.height};
        this->RefreshControllerBrowse();
    }

    auto status_effects_module::ControllerIndex(const effect_list& effects) const -> std::optional<size_t>
    {
        if (!this->controller_browsing_ || !this->state_.enabled || effects.player != this->controller_player_) return std::nullopt;
        size_t occurrence{};
        const auto count = this->Layout(effects).count;
        for (size_t index = 0; index < count; ++index)
            if (effects.entries[index].id == this->controller_effect_ && occurrence++ == this->controller_occurrence_) return index;
        return std::nullopt;
    }

    auto status_effects_module::FocusEffect(const effect_list& effects, const size_t index) -> bool
    {
        if (index >= this->Layout(effects).count) return false;
        this->controller_browsing_ = true;
        this->controller_player_ = effects.player;
        this->controller_effect_ = effects.entries[index].id;
        this->controller_index_ = index;
        this->controller_occurrence_ = 0;
        for (size_t previous = 0; previous < index; ++previous)
            if (effects.entries[previous].id == this->controller_effect_) ++this->controller_occurrence_;
        return true;
    }

    auto status_effects_module::BeginControllerBrowse(void) -> bool
    {
        this->EndControllerBrowse();
        return this->state_.enabled && this->FocusEffect(this->Effects(), 0);
    }

    auto status_effects_module::MoveControllerBrowse(const int direction) -> bool
    {
        this->RefreshControllerBrowse();
        const auto effects = this->Effects();
        const auto index = this->ControllerIndex(effects);
        if (!index || direction == 0) return false;
        const auto layout = this->Layout(effects);
        const int next = static_cast<int>(*index) + (direction > 0 ? 1 : -1) * static_cast<int>(layout.columns);
        return next >= 0 && this->FocusEffect(effects, static_cast<size_t>(next));
    }

    auto status_effects_module::MoveControllerBrowseHorizontal(const int direction) -> bool
    {
        this->RefreshControllerBrowse();
        const auto effects = this->Effects();
        const auto index = this->ControllerIndex(effects);
        if (!index || direction == 0) return false;
        const auto columns = this->Layout(effects).columns;
        const int next = static_cast<int>(*index) + (direction > 0 ? 1 : -1);
        if (next < 0 || static_cast<size_t>(next) / columns != *index / columns) return false;
        return this->FocusEffect(effects, static_cast<size_t>(next));
    }

    auto status_effects_module::RefreshControllerBrowse(void) -> void
    {
        if (!this->controller_browsing_) return;
        const auto effects = this->Effects();
        if (const auto index = this->ControllerIndex(effects)) this->controller_index_ = *index;
        else if (!this->state_.enabled || effects.player != this->controller_player_ || this->Layout(effects).count == 0)
            this->EndControllerBrowse();
        else this->FocusEffect(effects, std::min(this->controller_index_, this->Layout(effects).count - 1));
    }

    auto status_effects_module::EndControllerBrowse(void) -> void
    {
        this->controller_browsing_ = false;
        this->controller_player_ = 0;
        this->controller_effect_ = 0;
        this->controller_occurrence_ = 0;
        this->controller_index_ = 0;
    }

    auto status_effects_module::ControllerFocused(void) const -> bool
    { return this->ControllerIndex(this->Effects()).has_value(); }

    auto status_effects_module::ControllerBounds(void) const -> ui::rect
    {
        const auto effects = this->Effects();
        const auto index = this->ControllerIndex(effects);
        return index ? this->state_.transform.Map(this->Layout(effects).Icon(*index)) : ui::rect{};
    }

    auto status_effects_module::ControllerEffect(void) const -> std::optional<uint16_t>
    {
        const auto effects = this->Effects();
        const auto index = this->ControllerIndex(effects);
        return index ? std::optional{effects.entries[*index].id} : std::nullopt;
    }

    auto status_effects_module::ControllerEffectRef(void) const -> std::optional<status_effect_ref>
    {
        const auto effects = this->Effects();
        const auto index = this->ControllerIndex(effects);
        return index ? std::optional{status_effect_ref{effects.player, effects.entries[*index].id, this->controller_occurrence_}} : std::nullopt;
    }

    auto status_effects_module::EffectAt(const float x, const float y) const -> std::optional<status_effect_ref>
    {
        if (!this->state_.enabled) return std::nullopt;
        const auto effects = this->Effects();
        const auto layout = this->Layout(effects);
        const auto localX = this->state_.transform.InverseX(x), localY = this->state_.transform.InverseY(y);
        for (size_t index = 0; index < layout.count; ++index)
        {
            const auto icon = layout.Icon(index);
            if (localX < icon.x || localY < icon.y || localX >= icon.x + icon.width || localY >= icon.y + icon.height) continue;
            const auto id = effects.entries[index].id;
            const auto occurrence = static_cast<size_t>(std::count_if(effects.entries.begin(), effects.entries.begin() + index,
                [id](const combat_status& status) { return status.id == id; }));
            return status_effect_ref{effects.player, id, occurrence};
        }
        return std::nullopt;
    }

    auto status_effects_module::CancelEffect(IPacketManager* packets, const IStatusIcon* icon, const uint32_t localPlayer,
        const std::span<const int16_t> active, const status_effect_ref& effect) const -> bool
    {
        if (!this->state_.enabled || packets == nullptr || icon == nullptr || icon->CanCancel != 1 || localPlayer == 0 ||
            effect.player != localPlayer || effect.id == 0 || icon->Index != effect.id || active.size() != 32 || !LocalStatusSnapshotReady(active)) return false;
        // The effect must still be displayed for the same player.
        const auto effects = this->Effects();
        const auto count = this->Layout(effects).count;
        size_t occurrence{};
        bool displayed{};
        for (size_t index = 0; index < count && !displayed; ++index)
            displayed = effects.entries[index].id == effect.id && occurrence++ == effect.occurrence;
        if (effects.player != localPlayer || !displayed ||
            static_cast<size_t>(std::count(active.begin(), active.end(), static_cast<int16_t>(effect.id))) <= effect.occurrence) return false;
        // Native status cancellation request; the server confirms removal.
        std::array<uint8_t, 8> packet{0xF1, 0x04, 0, 0, static_cast<uint8_t>(effect.id), static_cast<uint8_t>(effect.id >> 8), 0, 0};
        packets->AddOutgoingPacket(0x0F1, static_cast<uint32_t>(packet.size()), packet.data());
        return true;
    }

    auto status_effects_module::CancelControllerEffect(IPacketManager* packets, const IStatusIcon* icon,
        const uint32_t localPlayer, const std::span<const int16_t> active) const -> bool
    {
        const auto effect = this->ControllerEffectRef();
        return effect && this->CancelEffect(packets, icon, localPlayer, active, *effect);
    }

    auto status_effects_module::RenderStatusTooltip(const module_render_context& context, IResourceManager* resources,
        const float x, const float y, const bool controller) const -> void
    {
        const auto& style = this->StyleModule();
        if (!this->state_.enabled || !(controller ? style.focus_tooltips_ : style.settings_.tooltips)) return;
        const auto effects = this->Effects(context.IsEditing());
        const auto layout = this->Layout(effects);
        std::optional<ui::status_tooltip> tooltip;
        if (controller)
        {
            const auto index = this->ControllerIndex(effects);
            if (!index) return;
            tooltip = ui::status_tooltip{effects.entries[*index], layout.Icon(*index), effects.player};
        }
        else tooltip = ui::StatusStripHit(effects.Effects(), this->StripBounds(), style.settings_, this->state_.transform.InverseX(x), this->state_.transform.InverseY(y), &layout);
        if (!tooltip) return;
        if (style.tooltips_above_)
        {
            tooltip->bounds.y = layout.bounds.y;
            tooltip->bounds.height = layout.bounds.height;
        }
        if (layout.timer_height > 0)
        {
            const auto first = style.tooltips_above_ ? layout.Icon(0) : tooltip->bounds;
            const auto last = style.tooltips_above_ ? layout.Icon(layout.count - 1) : tooltip->bounds;
            const auto top = ui::StatusTimerBounds(first, style.settings_, style.text_[1], layout.cell_width, layout.timer_height);
            const auto bottom = ui::StatusTimerBounds(last, style.settings_, style.text_[1], layout.cell_width, layout.timer_height);
            const float end = std::max(tooltip->bounds.y + tooltip->bounds.height, bottom.y + bottom.height);
            tooltip->bounds.y = std::min(tooltip->bounds.y, top.y);
            tooltip->bounds.height = end - tooltip->bounds.y;
        }
        tooltip->bounds = this->state_.transform.Map(tooltip->bounds);
        if (resources == nullptr && this->source_ != nullptr) resources = this->source_->Resources();
        ui::DrawStatusTooltip(*tooltip, resources, style.text_[2], context, style.tooltips_above_);
    }
}
