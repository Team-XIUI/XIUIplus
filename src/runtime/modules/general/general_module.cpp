#include "general_module.hpp"
#include "ui/icon_themes.hpp"
#include "config/clipboard.hpp"
#include <shellapi.h>

#include <algorithm>
#include <cmath>

namespace xiui
{
    namespace
    {
        struct style_option { const char* key; const char* label; const char* description; };
        constexpr style_option style_options[]{
            {"windows", "Window style", "Choose the background and frame artwork for windows."},
            {"controls", "Control style", "Choose the palette, buttons and other controls."},
            {"meters", "Bar artwork", "Choose the default artwork for bars. Individual bar styles can override it."},
            {"text", "HUD text style", "Choose the default HUD font and text effects. Explicit font choices are kept."},
            {"player", "Player style", "Choose the layout of your HP, MP and TP display."},
            {"party", "Party style", "Choose the party list layout and resource labels."},
            {"alliance1", "Alliance 1 style", "Choose the layout of the first alliance list."},
            {"alliance2", "Alliance 2 style", "Choose the layout of the second alliance list."},
            {"target", "Target style", "Choose the target header, HP layout and default target of target placement."},
            {"target_cast", "Target cast style", "Choose a cast bar below HP or a compact cast in the name row."},
            {"cast", "Cast bar style", "Choose the layout and artwork for your own cast bar."},
            {"chat", "Chat style", "Choose chat tabs, input styling and message colors for both chat windows."}};
        static_assert(std::size(style_options) == static_cast<size_t>(ui::style_part::count));
    }

    auto general_module::ResetDefaults(const ui::theme& theme) -> void
    {
        this->requested_window_type_ = -1;
        this->custom_window_type_ = -1;
        this->follow_game_window_type_ = true;
        this->dark_backing_opacity_ = 1.0f;
        this->xiv1_background_opacity_ = .4f;
        this->appearance_theme_ = ui::native_appearance;
        this->styles_ = {};
        this->hud_scale_ = 1;
        this->follow_moved_module_settings_ = true;
        this->inventory_enabled_ = true;
        this->party_enabled_ = true;
        this->grid_ = {};
        this->global_text_ = {};
        this->config_text_ = {};
        this->controller_focus_.Reset(theme.colors.control_selected);
        this->visibility_.Reset();
        this->health_feedback_ = {};
        if (this->hide_nameplates_) this->nameplates_request_ = false;
        this->hide_nameplates_ = false;
        this->input_mode_ = 0;
        this->status_icon_theme_ = this->job_icon_theme_ = 0;
    }

    auto general_module::Load(const settings_store& store) -> void
    {
        this->requested_window_type_ = -1;
        this->follow_game_window_type_ = store.ReadBool("appearance", "follow_game_window_type", true);
        this->custom_window_type_ = std::clamp(store.ReadInt("appearance", "window_type", -1), -1, 7);
        if (!this->follow_game_window_type_) this->window_type_ = this->custom_window_type_ = std::max(0, this->custom_window_type_);
        this->dark_backing_opacity_ = std::clamp(store.ReadFloat("appearance", "dark_backing_opacity", 1.0f), 0.0f, 1.0f);
        this->xiv1_background_opacity_ = std::clamp(store.ReadFloat("appearance", "xiv1_background_opacity", .4f), 0.0f, 1.0f);
        this->appearance_theme_ = ui::AppearanceTheme(store.ReadInt("appearance", "theme", ui::native_appearance));
        for (size_t i = 0; i < this->styles_.choices.size(); ++i)
        {
            const int choice = store.ReadInt("appearance.styles", style_options[i].key, 0);
            this->styles_.choices[i] = choice == 1 || choice == 2 ? choice : 0;
        }
        this->inventory_enabled_ = store.ReadBool("modules", "inventory", true);
        this->party_enabled_ = store.ReadBool("modules", "party", true);
        this->hud_scale_ = std::clamp(store.ReadFloat("appearance.hud", "scale", 1), .5f, 2.0f);
        this->menu_scale_ = std::clamp(store.ReadInt("session.config", "menu_scale", 0), 0, 4);
        this->follow_moved_module_settings_ = store.ReadBool("general", "follow_moved_module_settings", true);
        this->global_text_.Load(store);
        this->config_text_.Load(store);
        this->controller_focus_.Load(store);
        this->visibility_.Load(store);
        this->health_feedback_.Load(store);
        const bool hideNames = store.ReadBool("visibility", "hide_nameplates", false);
        if (hideNames || this->hide_nameplates_) this->nameplates_request_ = hideNames;
        this->hide_nameplates_ = hideNames;
        this->status_icon_theme_ = store.ReadInt("appearance.icons", "status_theme", 0);
        this->job_icon_theme_ = store.ReadInt("appearance.icons", "job_theme", 0);
        this->input_mode_ = std::clamp(store.ReadInt("input.presentation", "mode", 0), 0, 2);
        this->grid_.visible = store.ReadBool("layout.grid", "visible", true);
        this->grid_.snap_grid = store.ReadBool("layout.grid", "snap_grid", false);
        this->grid_.snap_elements = store.ReadBool("layout.grid", "snap_elements", true);
        const auto read = [&](const char* key, const float fallback, const float minimum, const float maximum) {
            const float value = store.ReadFloat("layout.grid", key, fallback);
            return std::isfinite(value) ? std::clamp(value, minimum, maximum) : fallback;
        };
        this->grid_.amount = std::round(read("amount", 6, 1, 20));
        this->grid_.spacing = std::round(read("spacing", 20, 4, 128));
        this->grid_.opacity = read("opacity", 0.25f, 0, 1);
    }

    auto general_module::Save(const settings_store& store) const -> void
    {
        store.WriteBool("appearance", "follow_game_window_type", this->follow_game_window_type_);
        store.WriteInt("appearance", "window_type", this->custom_window_type_);
        store.WriteFloat("appearance", "dark_backing_opacity", this->dark_backing_opacity_);
        store.WriteFloat("appearance", "xiv1_background_opacity", this->xiv1_background_opacity_);
        store.WriteInt("appearance", "theme", this->appearance_theme_);
        for (size_t i = 0; i < this->styles_.choices.size(); ++i)
            store.WriteInt("appearance.styles", style_options[i].key, this->styles_.choices[i]);
        store.WriteFloat("appearance.hud", "scale", this->hud_scale_);
        store.WriteInt("session.config", "menu_scale", this->menu_scale_);
        store.WriteBool("general", "follow_moved_module_settings", this->follow_moved_module_settings_);
        this->global_text_.Save(store);
        this->config_text_.Save(store);
        this->controller_focus_.Save(store);
        this->visibility_.Save(store);
        this->health_feedback_.Save(store);
        store.WriteBool("visibility", "hide_nameplates", this->hide_nameplates_);
        store.WriteInt("appearance.icons", "status_theme", this->status_icon_theme_);
        store.WriteInt("appearance.icons", "job_theme", this->job_icon_theme_);
        store.WriteInt("input.presentation", "mode", this->input_mode_);
        store.WriteBool("modules", "inventory", this->inventory_enabled_);
        store.WriteBool("modules", "party", this->party_enabled_);
        store.WriteBool("layout.grid", "visible", this->grid_.visible);
        store.WriteBool("layout.grid", "snap_grid", this->grid_.snap_grid);
        store.WriteBool("layout.grid", "snap_elements", this->grid_.snap_elements);
        store.WriteFloat("layout.grid", "amount", this->grid_.amount);
        store.WriteFloat("layout.grid", "spacing", this->grid_.spacing);
        store.WriteFloat("layout.grid", "opacity", this->grid_.opacity);
    }

    auto general_module::ContentOption(const size_t index) -> module_option
    {
        if (index == this->MenuScaleOption())
        {
            static constexpr const char* scales[]{"100%", "125%", "150%", "175%", "200%"};
            auto option = module_option::Dropdown("Menu Scale (%)", "Scale the entire configuration window, including controls, spacing, text and dialogs. Independent of HUD scale; saved for this installation.",
                &this->menu_scale_, scales, std::size(scales)).VerbatimChoices().Ordered(90, true);
            option.group = module_option_group::appearance;
            return option;
        }
        if (index == this->FollowGameWindowTypeOption())
            return module_option::Toggle("Follow game", "Use the game's Window Type for XIUI+. Turn off to choose a separate type without changing native game windows.",
                &this->follow_game_window_type_, module_option_group::appearance).Ordered(-39);
        if (index == this->Xiv1BackgroundOpacityOption())
            return module_option::Slider("XIV 1.0 background opacity", "Opacity of all XIV 1.0 window backgrounds. Combines with each module's opacity; frames and text retain their own settings.",
                &this->xiv1_background_opacity_, 0, 1, .05f, module_option_group::appearance).Ordered(449).VisibleWhen(this->WindowStyle() == ui::xiv1_appearance);
        if (index >= this->StylesStart() && index < this->ContentOptionCount())
        {
            const auto i = index - this->StylesStart();
            const auto& option = style_options[i];
            return module_option::Choice(option.label, option.description, &this->styles_.choices[i], ui::style_choices,
                std::size(ui::style_choices), module_option_group::appearance).Ordered(200 + static_cast<int>(i), i % 2 == 0);
        }
        if (index == this->ExtraSettingsStart())
            return module_option::Toggle("Follow moved module settings", "Automatically select a module's settings when clicking or resizing it in edit mode. Turn off to keep the current settings page while arranging the HUD.", &this->follow_moved_module_settings_).Ordered(91);
        if (index == this->AppearanceThemeOption())
            return module_option::Choice("Theme", "Global XIUI+ artwork and HUD presentation. XIV1.0 Theme uses navy windows, aged metal frames, copper gauges and serif text. Saved positions and styling are preserved.", &this->appearance_theme_, ui::appearance_themes, std::size(ui::appearance_themes), module_option_group::appearance).Ordered(-50);
        if (index >= this->HudScaleStart())
        {
            if (index == this->HudScaleStart()) { auto option = module_option::Slider("Global Scale (%)", "Scale all XIUI+ HUD elements. Each element keeps its own scale and saved placement.", &this->hud_scale_, .5f, 2, .01f).Ordered(-200); option.display_scale = 100; return option; }
            if (index == this->HudScaleStart() + 1) return module_option::Action("Reset global scale", "Restore Global Scale to 100%.", "Reset").Ordered(-199);
            const auto preset = this->HudPresetFromOption(index);
            if (!preset) return {};
            auto option = module_option::Action(ui::hud_presets[*preset].name, "Restore this complete HUD preset, including settings, enabled modules, positions, scales and theme.", "Apply");
            option.card = true; option.display_order = 2002 + static_cast<int>(*preset);
            option.confirmation = "Restore this complete HUD setup?\nSettings, enabled modules, positions and scales will change.\nYour saved profiles and local input-device settings are kept.";
            return option;
        }
        if (index >= this->GameHudStart()) return this->game_hud_module_ != nullptr ? this->game_hud_module_->Option(index - this->GameHudStart()) : module_option{};
        if (index == this->NameplatesOption())
            return module_option::Toggle("Hide overhead names", "Hide native names above players, NPCs and enemies. Turn off to show them again. Uses the game's name-display setting.", &this->hide_nameplates_).Ordered(-90);
        if (index >= this->FeedbackStart() && index < this->NameplatesOption()) return this->health_feedback_.Option(index - this->FeedbackStart());
        if (index == this->HideAllUiOption())
        {
            auto option = module_option::Action("Hide all UI", "Warning: also hides chat and configuration. Restore: /xiuiplus show.", "Hide all").Ordered(-100);
            option.warning = true;
            option.confirmation = "Warning: XIUI+ and native HUD will hide.\n"
                "Chat and configuration will disappear.\n"
                "To restore: press /, type xiui show,\n"
                "then press Enter. Typing will be invisible.\n"
                "Your settings and positions are kept.";
            return option;
        }
        if (index >= this->IconThemesStart() && index < this->HideAllUiOption())
            return index == this->IconThemesStart() ?
                module_option::Choice("Status icon theme", "Global status artwork. Lists can follow this choice or use their own theme; missing effects use native artwork.", &this->status_icon_theme_, ui::status_icon_themes, std::size(ui::status_icon_themes)).Ordered(110) :
                module_option::Choice("Job icon theme", "Global Party and Ready Check job artwork. Missing jobs retain XIVParty icons.", &this->job_icon_theme_, ui::job_icon_themes, std::size(ui::job_icon_themes)).Ordered(111);
        if (index >= this->VisibilityStart() && index < this->IconThemesStart())
            return this->visibility_.Option(index - this->VisibilityStart());
        if (index >= this->FocusStart() && index < this->VisibilityStart())
            return this->controller_focus_.Option(index - this->FocusStart());
        if (index >= this->InputStart() && index < this->FocusStart())
        {
            const auto& status = this->controller_status_;
            if (index == this->InputStart()) return module_option::Dropdown("Input mode", "Changes prompts and navigation presentation. Both devices remain available; layouts stay in place.", &this->input_mode_, input_modes, std::size(input_modes));
            const auto info = [](const char* label, const char* help, const char* value) {
                auto option = module_option::Action(label, help, value); option.available = false; return option;
            };
            switch (index - this->InputStart())
            {
            case 1: return info("FFXI gamepad", "Enable the gamepad in FFXI Config if you want native controller input. XIUI+ does not change this setting.", status.configuration_known ? (status.gamepad_enabled ? "Enabled" : "Disabled") : "Unknown");
            case 2: return info("Ashita enumeration", "Controller enumeration must be enabled in your Ashita boot configuration. XIUI+ leaves that policy unchanged.", status.enumeration_disabled ? "Disabled" : "Available");
            case 3: return info("Controller connection", "Connection and received input are separate checks. An emulated button call alone does not establish a connected device.", status.connection_known ? (status.connected ? "Connected" : "Disconnected") : "Unknown");
            case 4: return info("Observed input", "Becomes active after the host receives a real controller callback.", status.received_input ? "Received" : "Waiting");
            case 5: return info("Controller mapping", "Confirm and Cancel follow verified effective bindings. Use the XIUI+ focus command to enter without claiming a gameplay button.", status.bindings_known ? "Resolved" : "Unresolved");
            case 6: return info("Input backend", "Reports the last controller backend observed by the host.", status.backend == controller_backend::xinput ? "XInput" : status.backend == controller_backend::direct_input ? "DirectInput" : "Waiting");
            }
        }
        if (index >= this->ConfigTextStart() && index < this->InputStart())
            return this->config_text_.Option(index - this->ConfigTextStart());
        if (index >= this->GlobalTextStart() && index < this->ConfigTextStart())
            return this->global_text_.Option(index - this->GlobalTextStart());
        if (index >= this->AshitaStart() && index < this->GlobalTextStart())
        {
            const auto offset = index - this->AshitaStart();
            const auto& credit = ui::ashita_credits[offset];
            auto option = module_option::Action(credit.project, credit.credit, offset == 0 ? "Website" : "GitHub");
            option.card = true;
            return option;
        }
        if (index >= this->ContributorsStart() && index < this->AshitaStart())
        {
            const auto& contributor = ui::xiui_contributors[index - this->ContributorsStart()];
            auto option = module_option::Action(contributor.name, contributor.url != nullptr ? contributor.url : "No linked GitHub account in upstream history.",
                contributor.url != nullptr ? "GitHub" : "No profile");
            option.action_icon = ui::icon_glyph::github;
            option.available = contributor.url != nullptr;
            return option;
        }
        if (index >= this->GridStart() && index < this->ContributorsStart())
        {
            switch (index - this->GridStart())
            {
            case 0: return module_option::Toggle("Show grid", "Screen-wide grid behind all XIUI+ elements in edit mode. Independent of snapping.", &this->grid_.visible).Ordered(-50);
            case 1: return module_option::Toggle("Snap to grid", "Catch nearby grid lines while moving an element. Works with the grid hidden.", &this->grid_.snap_grid).Ordered(-40);
            case 2: return module_option::Toggle("Snap to elements", "Align edges and centers with other visible previews and the screen.", &this->grid_.snap_elements).Ordered(-39);
            case 3: return module_option::Slider("Snap amount", "Distance in pixels for catching grid lines or another element. Smaller values give finer control.", &this->grid_.amount, 1, 20, 1).Ordered(111).VisibleWhen(this->grid_.snap_grid || this->grid_.snap_elements);
            case 4: return module_option::Slider("Grid spacing", "Distance in pixels between grid lines; also sets the grid snapping positions.", &this->grid_.spacing, 4, 128, 1).Ordered(110, true).VisibleWhen(this->grid_.visible || this->grid_.snap_grid);
            case 5: return module_option::Slider("Grid opacity", "Visibility of the background grid. Alignment guides remain visible while snapping.", &this->grid_.opacity, 0, 1, 0.05f).Ordered(450).VisibleWhen(this->grid_.visible);
            }
        }
        if (index >= this->AttributionStart() && index < this->GridStart())
        {
            const auto& credit = ui::attributions[index - this->AttributionStart()];
            return module_option::Action(credit.project, credit.credit, this->copied_credit_ == index ? "Copied" : "Copy link");
        }
        if (index >= enabled_modules_option && index < this->AttributionStart())
        {
            auto& module = *this->modules_[index - enabled_modules_option];
            if (&module == this->party_module_)
            {
                auto result = module_option::Toggle("Party", "Individual list visibility is set in Party settings.", &this->party_enabled_);
                result.submodules = "Alliance 1, Alliance 2";
                return result;
            }
            if (&module == this->inventory_module_)
            {
                auto result = module_option::Toggle("Inventory", "Individual visibility is set in Inventory settings.", &this->inventory_enabled_);
                result.submodules = "Satchel, Locker, Safe, Storage, Wardrobes";
                return result;
            }
            const auto enabled = module.Option(0);
            return module_option::Toggle(module.DisplayName(), enabled.description, enabled.toggle);
        }
        if (index == dark_backing_opacity_option)
            return module_option::Slider("Dark backing opacity", "Dark fill behind XIUI+ windows, borders and themed bars.",
                &this->dark_backing_opacity_, 0.0f, 1.0f, 0.05f, module_option_group::appearance).Ordered(450);
        if (index == window_theme_option)
        {
            static constexpr const char* types[]{"Type 1", "Type 2", "Type 3", "Type 4", "Type 5", "Type 6", "Type 7", "Type 8"};
            auto result = module_option::Choice("Window Type", "Choose window artwork for XI Theme. With Follow game enabled, this changes the game's Window Type; otherwise it changes only XIUI+.", &this->window_type_, types, std::size(types), module_option_group::appearance).Ordered(-40);
            result.available = !this->follow_game_window_type_ || this->window_type_available_;
            if (!result.available) result.description = "Unavailable on this client.";
            return result;
        }
        return {};
    }

    auto general_module::OnContentOptionChanged(const size_t index) -> void
    {
        if (index == this->FollowGameWindowTypeOption())
        {
            this->requested_window_type_ = -1;
            if (!this->follow_game_window_type_)
            {
                if (this->custom_window_type_ < 0) this->custom_window_type_ = this->window_type_;
                this->window_type_ = this->custom_window_type_;
            }
            return;
        }
        if (index == this->AppearanceThemeOption()) { this->appearance_theme_ = ui::AppearanceTheme(this->appearance_theme_); return; }
        if (index >= this->HudScaleStart())
        {
            if (index == this->HudScaleStart() + 1) this->hud_scale_ = 1;
            else if (const auto preset = this->HudPresetFromOption(index)) this->preset_request_ = *preset;
            return;
        }
        if (index >= this->GameHudStart() && this->game_hud_module_ != nullptr)
        { this->game_hud_module_->OnOptionChanged(index - this->GameHudStart()); return; }
        if (index == this->NameplatesOption()) this->nameplates_request_ = this->hide_nameplates_;
        else if (index == window_theme_option) this->RequestWindowType(this->window_type_);
        else if (index >= this->GlobalTextStart() && index < this->ConfigTextStart())
        {
            const auto property = index - this->GlobalTextStart();
            if (property == static_cast<size_t>(text_property::font)) this->global_text_.style.font_explicit = true;
            this->global_text_.applied[property] = true;
            for (auto* module : this->text_modules_)
                module->VisitTextSettings([&](ui::text_style& style) { this->global_text_.Apply(property, style); });
        }
        else if (index >= this->AshitaStart() && index < this->GlobalTextStart())
        {
            this->open_link_(this->clipboard_owner_, ui::ashita_credits[index - this->AshitaStart()].url);
        }
        else if (index >= this->ContributorsStart() && index < this->AshitaStart())
        {
            const auto& contributor = ui::xiui_contributors[index - this->ContributorsStart()];
            if (contributor.url != nullptr) this->open_link_(this->clipboard_owner_, contributor.url);
        }
        else if (index >= this->AttributionStart() && index < this->GridStart())
        {
            if (ui::CopyClipboardText(this->clipboard_owner_, ui::attributions[index - this->AttributionStart()].url)) this->copied_credit_ = index;
        }
        else if (index >= enabled_modules_option && index < this->AttributionStart() &&
            this->modules_[index - enabled_modules_option] != this->inventory_module_ && this->modules_[index - enabled_modules_option] != this->party_module_)
            this->modules_[index - enabled_modules_option]->OnOptionChanged(0);
    }

    auto general_module::OpenLink(const HWND owner, const char* url) -> bool
    {
        return reinterpret_cast<INT_PTR>(::ShellExecuteA(owner, "open", url, nullptr, nullptr, SW_SHOWNORMAL)) > 32;
    }

    auto general_module::Enabled(hud_module& module) -> bool
    {
        const auto option = module.Option(0);
        return option.toggle != nullptr && *option.toggle;
    }

    auto general_module::ConfigSections(void) const -> std::span<const module_config_section>
    {
        static constexpr module_config_section sections[]{
            {"Appearance", "Window appearance and global HUD text defaults. Individual text settings can override global changes.", "appearance"},
            {"Enabled Modules", "Disabled modules leave the sidebar. Shared pages remain while any member is enabled.", "enabled-modules"},
            {"Attribution", "Project credits, Ashita and the original XIUI contributors.", "attribution"},
            {"Grid", "Edit-mode grid and shared edge/center snapping for every movable HUD element. Existing positions stay in place until dragged.", "grid"},
            {"Input", "Controller presentation, input readiness and navigation help. Device and gamepad configuration remain unchanged.", "input"},
            {"Visibility", "Shared and per-module event/menu hiding. Temporary hiding preserves enabled modules and saved layouts; edit mode shows their previews.", "visibility"},
            {"Game HUD", "Choose which native game windows are visible.", "game-hud"},
            {"Extra Settings", "Optional configuration and editing behavior.", "extra-settings"}};
        return sections;
    }

    auto general_module::ContentConfigSectionContains(const size_t section, const size_t index) -> bool
    {
        if (index >= this->OptionCount()) return false;
        if (index == this->NameplatesOption()) return false;
        if (index == this->ExtraSettingsStart()) return section == appearance_section;
        if (index == this->Xiv1BackgroundOpacityOption()) return section == appearance_section;
        if (index >= this->HudScaleStart()) return section == appearance_section;
        if (index >= this->GameHudStart()) return section == game_hud_section;
        if (section == visibility_section) return (index >= this->VisibilityStart() && index < this->IconThemesStart()) || index == this->HideAllUiOption() || index == this->NameplatesOption();
        if (section == input_section) return index >= this->InputStart() && index < this->FocusStart();
        if (section == grid_section) return index >= this->GridStart() && index < this->ContributorsStart();
        if (section == attribution_section) return (index >= this->ContributorsStart() && index < this->GlobalTextStart()) || (index >= this->AttributionStart() && index < this->GridStart());
        return section == appearance_section ? (index >= this->FeedbackStart() && index < this->NameplatesOption()) || index < enabled_modules_option || (index >= this->IconThemesStart() && index < this->HideAllUiOption()) || (index >= this->GlobalTextStart() && index < this->InputStart()) || (index >= this->FocusStart() && index < this->VisibilityStart()) :
            section == enabled_modules_section && index >= enabled_modules_option && index < this->AttributionStart();
    }

    auto general_module::UpdateWindowType(const std::optional<uint8_t> type) -> void
    {
        this->window_type_available_ = type && *type < 8;
        if (this->follow_game_window_type_ && this->window_type_available_ && this->requested_window_type_ < 0) this->window_type_ = *type;
    }

    auto general_module::RequestWindowType(const int type) -> bool
    {
        if ((this->follow_game_window_type_ && !this->window_type_available_) || type < 0 || type > 7) return false;
        this->window_type_ = type;
        if (this->follow_game_window_type_) this->requested_window_type_ = type;
        else this->custom_window_type_ = type;
        return true;
    }

    auto general_module::TakeWindowTypeRequest(void) -> std::optional<uint8_t>
    {
        if (this->requested_window_type_ < 0) return std::nullopt;
        const auto type = static_cast<uint8_t>(this->requested_window_type_);
        this->requested_window_type_ = -1;
        return this->follow_game_window_type_ ? std::optional{type} : std::nullopt;
    }
} // namespace xiui
