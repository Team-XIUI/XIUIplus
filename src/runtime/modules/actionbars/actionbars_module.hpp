#pragma once

#include "action_store.hpp"
#include "action_executor.hpp"
#include "action_import.hpp"
#include "actionbar_slot_style.hpp"
#include "combat/skillchain_source.hpp"
#include "combat/combat_settings.hpp"
#include "controller_visuals.hpp"
#include "modules/module.hpp"
#include "config/text_input.hpp"
#include "config/config_text.hpp"
#include "config/config_scrollbar.hpp"
#include "config/choice_dropdown.hpp"
#include "config/slider_value_input.hpp"
#include "controller_input.hpp"
#include "ui/focus_frame.hpp"
#include "ui/native_ui_sounds.hpp"
#include "input/cursor_renderer.hpp"

#include <optional>
#include <unordered_map>
#include <utility>

namespace xiui
{
    namespace resources { class custom_icon_library; }
    struct actionbar_binding
    {
        uint16_t key{};
        uint8_t modifiers{};
        auto operator==(const actionbar_binding&) const -> bool = default;
    };

    struct actionbar_presentation
    {
        static constexpr size_t previous_palette = action_bar_slots, next_palette = action_bar_slots + 1;
        static constexpr size_t binding_count = action_bar_slots + 2;
        module_state state{false, {-1, -1, 520, 92}, 120, 44};
        float columns{12}, slots{12}, size{36}, gap{4}, gap_y{-1};
        float diamond_spacing{-1}, diamond_gap{-1}, group_spacing{32}, prompt_size{16}, prompt_gap_x{8}, prompt_gap_y{2};
        bool custom_text{}, label_wrap{}, button_icons{true};
        int label_position{}; // 0 below icons, 1 above
        std::array<module_text_profile, 7> text{};
        bool locked{true}, heading{true}, labels{}, bindings{true}, resources{true}, cooldowns{true};
        bool show_number{true}, show_lock{true}, show_menu{true};
        int stack{}, visibility{};
        bool bindings_when_hidden{}, prefer_bindings{};
        bool empty{true}, background{}, solid_black{}, tooltips{true};
        actionbar_slot_style style{};
        std::array<actionbar_binding, binding_count> keys{};
    };

    class actionbars_module final : public hud_module
    {
    public:
        actionbars_module();
        auto Id(void) const -> const char* override { return "hotbar"; }
        auto DisplayName(void) const -> const char* override { return "Action Bars"; }
        auto State(void) -> module_state& override { return this->bars_[0].state; }
        auto State(void) const -> const module_state& override { return this->bars_[0].state; }
        auto Initialize(IAshitaCore*, action_store*, action_executor*) -> void;
        auto SetSounds(ui::native_ui_sounds* value) -> void { this->sounds_ = value; }
        auto SetCustomIcons(resources::custom_icon_library* icons) -> void { this->custom_icons_ = icons; this->custom_icon_revision_ = UINT64_MAX; }
        auto SetSkillchains(const skillchain_source* source) -> void { this->skillchains_ = source; }
        auto SkillchainPredictionsEnabled(void) const -> bool { return this->skillchain_predictions_; }
        auto SetCombatSettings(combat_settings* settings) -> void { this->combat_settings_ = settings; }
        auto SkillchainRules(void) const -> server_rules { return this->CombatSettings().Rules(); }
        auto SetFocusStyle(const ui::focus_frame_style& value) -> void { this->focus_style_ = value; }
        auto SetConfigText(const ui::config_text_settings* value) -> void { this->config_text_ = value; }
        auto UpdateControllerStatus(const controller_status& value) -> void { this->controller_status_ = value; }
        auto ResolveStacks(float width, float height, float scale) -> void;
        auto StackAnchor(size_t index) const -> size_t { return this->stack_anchors_[index]; }
        auto SetSurfaceAvailability(const std::array<bool, action_bar_count + 1>& value) -> void { this->available_ = value; }
        auto SetHotbarPreview(bool editing) -> void { this->hotbar_preview_ = editing; }
        auto SetWorkspaceScale(float scale) -> void { this->workspace_scale_ = scale; }
        auto SetPreview(bool value) -> void { this->crossbar_preview_ = value || (this->dialog_ != dialog::none || this->browsing_) && this->selected_.surface == action_surface::crossbar; }
        auto ControllerBindings(void) const -> const controller_crossbar_settings& { return this->controller_settings_; }
        auto BarState(size_t index) -> module_state& { return this->bars_[std::min(index, action_bar_count)].state; }
        auto BarState(size_t index) const -> const module_state& { return this->bars_[std::min(index, action_bar_count)].state; }
        auto ConfigScaleState(void) -> module_state& override { return this->BarState(this->SelectedBar()); }
        auto ConfigScaleEditable(void) const -> bool override { return this->SelectedBar() <= action_bar_count; }
        auto BarVisible(size_t) const -> bool;
        auto PreviewActions(bool enabled) -> void { this->preview_actions_ = enabled; }
        auto RenderBar(size_t, const module_render_context&) -> void;
        auto RenderOverlay(const module_render_context&) -> void;
        auto Update(uint64_t now) -> void;
        auto SuspendInput(void) -> void;
        auto SuspendCrossbarInput(void) -> bool;
        auto BeginControllerBrowse(bool crossbar = false) -> void;
        auto EndControllerBrowse(void) -> void { if (this->browsing_) this->SuspendInput(); }
        auto HandleControllerAction(controller_action, bool repeated) -> bool;
        auto HandleCrossbarEvent(const controller_event&) -> bool;
        auto HandleMouse(uint32_t, WPARAM, float x, float y, bool blocked, bool editing = false) -> bool;
        // blocked: Ashita or an earlier plugin already claimed the key.
        auto HandleKey(WPARAM, LPARAM, bool blocked = false, bool typingKey = false) -> bool;
        auto ReplacesNativeMacroKey(WPARAM) const -> bool;
        auto ReplaceNativeMacros(void) const -> bool { return this->allow_native_keys_; }
        auto ObserveNativeMacroKey(WPARAM, LPARAM, bool claimed = false) -> void;
        auto NativeMacroKeysOwned(void) const -> bool { return this->native_macro_modifiers_ != 0; }
        auto KeyboardFocused(void) const -> bool { return this->input_.Focused() || this->binding_capture_ || this->setup_value_input_.Focused(); }
        auto InputFocused(void) const -> bool { return this->browsing_ || this->KeyboardFocused() || this->dialog_ != dialog::none && (!this->IsWindowDialog(this->dialog_) || this->window_focused_) || this->WindowDragging() || this->WindowResizing(); }
        auto DialogOpen(void) const -> bool { return this->dialog_ != dialog::none; }
        auto ModalDialogOpen(void) const -> bool { return this->dialog_ != dialog::none && !this->IsWindowDialog(this->dialog_); }
        auto FloatingWindowOpen(void) const -> bool { return this->WindowDialog() != dialog::none; }
        auto WindowFocused(void) const -> bool { return this->window_focused_; }
        auto KeyboardCapture(void) const -> bool { return this->KeyboardFocused() || this->setup_choice_input_.Opened() || this->navigation_focus_ || this->dialog_ != dialog::none && !this->IsWindowDialog(this->dialog_); }
        auto AssignmentDragging(void) const -> bool { return this->library_drag_.has_value() || this->dragging_; }
        // awaitRelease discards the gesture's pending release; pass false when that release was lost.
        auto CancelPointerGesture(bool awaitRelease = true) -> void;
        auto SetWindowFocused(bool) -> void;
        auto WindowBounds(void) const -> ui::rect;
        auto WindowConfigView(void) const -> size_t;
        auto LibraryStatus(void) const -> std::string;
        auto WindowResizeEdgesAt(float x, float y) const -> uint8_t;
        auto WindowDragging(void) const -> bool { return this->window_gesture_ == window_gesture::move; }
        auto WindowResizing(void) const -> bool { return this->window_gesture_ == window_gesture::resize; }
        auto PointerDown(void) const -> bool { return this->pointer_down_; }
        auto PointerOwns(float, float) const -> bool;
        auto WindowPointerOwns(float, float) const -> bool;
        auto PointerCursor(float, float) const -> cursor_renderer::shape;
        auto SetHover(float x, float y) -> void { this->hover_x_ = x; this->hover_y_ = y; }
        auto TakeSettingsChanged(void) -> bool;
        auto OpenEditor(bool crossbar = false, size_t bar = 0, size_t slot = 0) -> void;
        auto OpenLibrary(bool crossbar = false, size_t bar = 0, size_t slot = action_bar_slots) -> void;
        auto OpenPalettes(bool crossbar = false, size_t bar = 0) -> void;
        auto OpenSetup(void) -> void;
        auto OpenKeybinds(bool crossbar = false, size_t bar = 0) -> void;
        auto OpenKeybindsSection(size_t section) -> bool;
        auto OpenImport(void) -> void;
        // Live keyboard checks (/xiuiplus actionbars test): a focused macro line or Hotbar 1 key capture.
        auto BeginKeyboardTest(bool capture, size_t slot) -> void;
        auto EndKeyboardTest(void) -> void;
        auto KeyboardTestReport(void) const -> std::string;
        auto SelectedBar(void) const -> size_t { return this->view_; }
        auto TakeConfigurationRequest(void) -> std::optional<size_t> { return std::exchange(this->configuration_request_, {}); }
        auto TakeMagicBurstSettingsRequest(void) -> bool { return std::exchange(this->magic_burst_settings_request_, false); }
        auto ConfigViews(void) const -> std::span<const char* const> override;
        auto ConfigView(void) const -> size_t override { return this->view_; }
        auto SelectConfigView(size_t value) -> void override;
        auto ConfigSections(void) const -> std::span<const module_config_section> override;
        auto ContentConfigSectionContains(size_t, size_t) -> bool override;
        auto ContentOptionCount(void) const -> size_t override { return base_options + text_profile_option_count; }
        auto ContentOption(size_t) -> module_option override;
        auto NativeKeysOptionIndex(void) const -> size_t { return native_keys; }
        auto OnContentOptionChanged(size_t) -> void override;
        auto ApplyTextDefaults(const ui::theme&) -> void override;
        auto VisitTextSettings(const text_settings_visitor& visitor) -> void override
        { VisitTextProfiles(visitor, this->text_); VisitTextProfiles(visitor, this->global_.text); for (auto& bar : this->bars_) VisitTextProfiles(visitor, bar.text); for (auto& bar : this->local_visuals_) VisitTextProfiles(visitor, bar.text); this->ApplyGlobalVisuals(); }
        auto ResetDefaults(const ui::theme&) -> void override;
        auto ResetSettingsFrom(const hud_module& defaults, const ui::theme&) -> void override;
        auto Load(const settings_store&) -> void override;
        auto Save(const settings_store&) const -> void override;
        auto ShouldRender(const hud_snapshot&) const -> bool override { return this->BarVisible(0); }
        auto Render(const hud_snapshot&, const module_render_context& context) -> void override { this->RenderBar(0, context); }

    private:
        friend class actionbar_module;
#if defined(XIUI_ENABLE_ACTIONBAR_TESTS)
        friend struct actionbars_ui_test;
#endif
        enum option : size_t { enabled, locked, edit, palettes, import, scope, pet_aware, columns, slots, size, gap,
            heading, labels, bindings, resources, cooldowns, empty, background, tooltips, show_number, show_lock, show_menu, opacity, padding,
            bank, setup, crossbar_enabled, native_replace, expanded, double_tap, palette_cycle, inactive,
            prompts, prompt_theme, double_window, native_keys, selected_text, bar_selector, shape,
            slot_frame, slot_radius, slot_border_width, slot_icon_inset, slot_icon_opacity, slot_shadow, slot_sheen,
            slot_fill, slot_empty_fill, slot_border, slot_icon_tint, slot_unavailable_tint, slot_inactive_tint, slot_inactive_opacity,
            slot_hover_highlight, slot_hover_color, slot_press_highlight, slot_pressed_color, slot_activation_flash,
            slot_cooldown_style, slot_cooldown_color, slot_cooldown_text,
            slot_binding_anchor, slot_binding_x, slot_binding_y, slot_count_anchor, slot_count_x, slot_count_y,
            slot_timer_anchor, slot_timer_x, slot_timer_y, slot_mp_cost, slot_cost_anchor, slot_cost_x, slot_cost_y,
            slot_apply_all, slot_reset, crossbar_animations, skillchain_predictions, skillchain_rules, magic_burst_settings, keybinds, shared_expanded, vertical_gap, per_bar_text, label_wrap, label_position, diamond_spacing, diamond_gap, group_spacing, button_icons, prompt_size, prompt_gap_x, prompt_gap_y, visibility_mode, visibility_delay, visibility_fade, use_global, solid_black, stack_group, stack_spacing, hotbar_visibility, bindings_when_hidden, prefer_bindings, base_options };
        enum class dialog : uint8_t { none, picker, editor, palettes, name, delete_palette, delete_macro, import, setup, palette_dropdown, slot_menu, bar_menu, keybinds, icons, share_palettes };
        enum class control_kind : uint8_t { button, field, choice, list, toggle, label, slider, dropdown, icon };
        enum icon_control : int { field_icon_query = 8, command_icon_picker = 566, command_icon_default = 567, command_icon_back = 568,
            command_icon_folder = 572, command_icon_refresh = 573, command_slot_icon = 574, command_share_slot = 575, icon_source_first = 900, icon_first = 100000 };
        enum editor_control : int
        {
            field_query = 1, field_name = 2, field_label = 3, field_target = 4, field_icon = 5, field_path = 6, field_recast = 7,
            line_first = 400, command_cancel = 500, command_save = 501, command_picker = 502, command_clear = 503, command_binding = 504, command_unbind = 505,
            command_previous = 520, command_next = 521, command_more_lines = 522, command_remove_line = 523,
            command_pet = 533, command_kind = 540, command_target = 541, command_equipment = 542, command_native_book = 543, command_native_set = 544,
            command_native_slot = 545, command_native_alt = 546, command_macro_copy = 547, command_macro_delete = 548,
            command_recast = 563, command_available = 564, command_library = 565, command_editor_options = 569, command_editor_recast = 570, command_paste_label = 571
        };
        enum class window_gesture : uint8_t { none, move, resize };
        enum class slot_pass : uint8_t { all, background, content, foreground };
        enum setup_control : int
        {
            close_setup = 500, use_triggers = 600, ordered_banks = 602, double_banks = 603,
            setup_palette_cycle = 604, palette_shoulder = 605, mapping_backend = 606, mapping_preset = 607,
            mapping_first = 620, slot_mapping_first = mapping_first + 3,
            trigger_press = 640, trigger_release = 641, setup_double_window = 642, minimum_hold = 643,
            tab_first = 650, label_first = 8000
        };
        enum keybind_control : int { keybind_bar = 1100, keybind_bank, keybind_key_first = 1200, keybind_clear_first = 1300 };
        struct address
        {
            action_surface surface{};
            size_t bar{}, slot{};
            auto operator==(const address&) const -> bool = default;
        };
        struct library_context
        {
            address selected{};
            action_slot draft{};
            size_t view{};
            int bank{}, control{};
            bool pet{}, library_draft{}, library_edit{}, assignment{};
        };
        struct control
        {
            int id{};
            ui::rect bounds{};
            std::string text{}, hint{};
            control_kind kind{};
            bool enabled{true}, selected{}, danger{};
            float value{}, minimum{}, maximum{}, step{}, label_width{-1};
        };
        static constexpr int page_up = 6, page_down = 7;
        struct hit { address slot{}; ui::rect bounds{}; int header{}; };
        struct inspection { action_availability value{}; uint64_t at{}, revision{}; };
        struct library_metrics
        {
            float name_height{17}, caption_height{15}, nav_height{17}, button_height{17};
            float sidebar_width{136}, filter_width{108}, create_width{108}, search_with_shortcut_width{300};
        };
        struct library_layout
        {
            ui::rect bounds{}, search{}, your_actions{}, all_actions{}, sidebar{}, list{}, scrollbar{}, footer{}, done{};
            std::array<ui::rect, 3> create{};
            float row_pitch{}, row_height{}, column_pitch{}, column_width{}, name_height{}, caption_height{}, nav_pitch{};
            size_t rows{}, columns{2};
        };
        struct icon_picker_layout
        {
            ui::rect search{}, list{}, scrollbar{}, details{}, back{}, defaults{}, folder{}, refresh{};
            size_t rows{}, columns{};
        };
        struct editor_layout
        {
            ui::rect icon{}, type{}, commands{}, recast{}, label{}, footer{};
            size_t rows{};
            float pitch{26};
        };
        struct icon_entry { std::string key, label, category; int source{}; std::string search; };
        std::array<actionbar_presentation, action_bar_count + 1> bars_{};
        static constexpr size_t global_view = action_bar_count + 4;
        actionbar_presentation global_{};
        std::array<actionbar_presentation, action_bar_count> local_visuals_{};
        bool preview_actions_{};
        static constexpr size_t stack_count = action_bar_count / 2;
        std::array<float, stack_count> stack_gaps_{4, 4, 4, 4, 4};
        std::array<size_t, action_bar_count> stack_anchors_{0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
        std::array<bool, action_bar_count> use_global_{}, xiv1_theme_{};
        std::array<size_t, action_bar_count> page_offsets_{};
        auto Xiv1Hotbar(size_t index) const -> bool;
        auto CanPage(size_t index) const -> bool { return this->Xiv1Hotbar(index) && this->bars_[index].show_number; }
        auto ActionRow(action_surface surface, size_t bar) const -> size_t;
        auto ActionRow(const address& slot) const -> size_t { return this->ActionRow(slot.surface, slot.bar); }
        auto ResolveSlot(const address& slot) const -> const action_slot&;
        auto ChangePage(size_t index, int direction) -> void;
        auto PageArrowBounds(size_t index, bool up) const -> ui::rect;
        auto HotbarLead(size_t index) const -> float;
        auto DrawHotbarHeader(size_t index, const module_render_context&) const -> void;
        static auto CopyVisuals(const actionbar_presentation& source, actionbar_presentation& destination) -> void;
        auto ApplyGlobalVisuals(void) -> void;
        auto ConfigPresentation(void) -> actionbar_presentation& { return this->view_ == global_view ? this->global_ : this->bars_[this->view_]; }
        auto SavedPresentation(size_t index) const -> actionbar_presentation;
        auto PresentationOption(size_t) -> module_option;
        static auto VisualOption(size_t) -> bool;
        std::array<bool, action_bar_count + 1> available_{true, true, true, true, true, true, true, true, true, true, true};
        bool hotbar_preview_{};
        size_t binding_row_{};
        auto HotbarShown(size_t index) const -> bool;
        std::array<module_text_profile, 7> text_{};
        ui::container_style container_{1, 5, 8, false};
        ui::focus_frame_style focus_style_{};
        IAshitaCore* core_{};
        HKL binding_layout_{};
        action_store* store_{};
        action_executor* executor_{};
        const skillchain_source* skillchains_{};
        bool skillchain_predictions_{true}, magic_burst_settings_request_{};
        combat_settings local_combat_settings_{};
        combat_settings* combat_settings_{};
        ui::native_ui_sounds* sounds_{};
        const ui::config_text_settings* config_text_{};
        // Use XIUI+ triggers defaults on; routing still requires the crossbar to be enabled.
        controller_crossbar_settings controller_settings_{.enabled = true, .replace_native = true};
        controller_status controller_status_{};
        ui::rect viewport_{};
        float workspace_scale_{1};
        auto WindowTransform(void) const -> ui::hud_transform;
        auto DialogTransform(void) const -> ui::hud_transform;
        auto DialogHover(void) const -> ui::point;
        auto DrawDialog(const module_render_context&) -> void;
        library_metrics library_metrics_{};
        std::array<ui::rect, 5> workspace_bounds_{{{-1, -1, 640, 480}, {-1, -1, 580, 460}, {-1, -1, 720, 548}, {-1, -1, 680, 416}, {-1, -1, 680, 580}}};
        ui::rect window_start_{}, window_original_{};
        window_gesture window_gesture_{};
        uint8_t window_resize_edges_{};
        size_t window_workspace_{};
        bool window_focused_{};
        dialog dialog_{};
        dialog name_return_{};
        std::optional<library_context> library_popup_{};
        address selected_{}, pressed_{};
        std::optional<std::pair<size_t, actionbar_binding>> test_binding_{}; // Hotbar 1 slot restored after a capture test
        action_slot draft_{};
        std::string palette_id_{}, name_value_{}, import_path_{}, message_{}, query_{};
        action_import_preview import_preview_{};
        std::vector<action_slot> results_{};
        std::string icon_query_{};
        std::vector<icon_entry> icon_catalog_{};
        resources::custom_icon_library* custom_icons_{};
        uint64_t custom_icon_revision_{UINT64_MAX};
        bool icon_catalog_game_ready_{};
        int icon_source_{};
        std::vector<size_t> icon_results_{};
        size_t icon_scroll_{};
        std::optional<action_slot> library_drag_{};
        std::optional<size_t> library_pressed_{}, configuration_request_{};
        ui::text_input input_{};
        ui::slider_value_input setup_value_input_{};
        ui::choice_dropdown setup_choice_input_{};
        std::vector<std::pair<int, std::string>> setup_choices_{};
        std::vector<const char*> setup_choice_labels_{};
        int setup_control_{}, setup_choice_index_{}, setup_slider_drag_{}, setup_slider_adjust_{};
        std::optional<int> setup_choice_pressed_{};
        float setup_value_{};
        size_t view_{}, result_scroll_{}, palette_scroll_{}, line_scroll_{}, focused_result_{};
        int selected_bank_{}, selected_text_{}, selected_bar_{}, storage_scope_{}, category_{}, target_{}, editor_kind_{}, editor_equipment_{}, prompt_theme_{}, shape_{};
        int focused_control_{}, editing_field_{}, name_action_{}, setup_step_{}, setup_backend_{}, setup_preset_{}, pressed_control_{}, down_header_{};
        bool storage_pet_{}, browsing_{}, navigation_focus_{}, pointer_down_{}, bar_pointer_down_{}, dragging_{}, shift_drag_{}, discard_pointer_release_{};
        bool shared_expanded_{}, engaged_{};
        int crossbar_visibility_{};
        float crossbar_delay_{5}, crossbar_fade_{0.15f}, crossbar_alpha_{1};
        uint64_t last_trigger_{}, visibility_updated_{};
        bool library_draft_{}, library_edit_{}, library_assignment_{};
        bool editor_options_{}, editor_recast_{}, editor_new_{}, draft_auto_target_{};
        bool settings_changed_{}, binding_capture_{}, inactive_{true}, prompts_{true}, allow_native_keys_{}, only_learned_{true}, draft_pet_{}, scrolling_{};
        bool placing_{}, crossbar_preview_{}, trigger_controls_{true};
        bool crossbar_animations_{true};
        float scroll_grab_{};
        float hover_x_{-1}, hover_y_{-1}, down_x_{}, down_y_{};
        uint64_t now_{}, last_catalog_refresh_{}, store_revision_{}, message_until_{};
        crossbar_bank active_bank_{};
        uint8_t triggers_{};
        uint8_t native_macro_modifiers_{};
        std::array<bool, 256> owned_keys_{};
        std::array<std::optional<address>, 256> pressed_bindings_{};
        std::unordered_map<uint32_t, inspection> inspected_{};
        std::unordered_map<uint32_t, uint64_t> flashes_{};
        std::array<std::array<bool, action_crossbar_slots>, action_crossbar_banks> held_slots_{};
        std::array<crossbar_visuals::press_motion, 2> trigger_motion_{};
        std::array<std::array<crossbar_visuals::press_motion, action_crossbar_slots>, action_crossbar_banks> button_motion_{};
        std::array<crossbar_visuals::bank_motion, 2> bank_motion_{};
        auto Surface(void) const -> action_surface { return this->view_ == action_bar_count ? action_surface::crossbar : action_surface::hotbar; }
        auto CombatSettings(void) -> combat_settings& { return this->combat_settings_ != nullptr ? *this->combat_settings_ : this->local_combat_settings_; }
        auto CombatSettings(void) const -> const combat_settings& { return this->combat_settings_ != nullptr ? *this->combat_settings_ : this->local_combat_settings_; }
        auto ConfigBar(void) const -> size_t { return this->view_ == action_bar_count ? static_cast<size_t>(this->selected_bank_) : std::min(this->view_, action_bar_count - 1); }
        auto Presentation(const address& value) -> actionbar_presentation& { return this->bars_[value.surface == action_surface::crossbar ? action_bar_count : value.bar]; }
        auto Presentation(const address& value) const -> const actionbar_presentation& { return this->bars_[value.surface == action_surface::crossbar ? action_bar_count : value.bar]; }
        auto Layout(size_t) -> void;
        auto SlotBounds(const address&) const -> ui::rect;
        auto ScreenSlotBounds(const address& value) const -> ui::rect
        { return this->bars_[value.surface == action_surface::crossbar ? action_bar_count : value.bar].state.transform.Map(this->SlotBounds(value)); }
        auto HeaderRowBounds(size_t index, int row) const -> ui::rect;
        auto BarNumberBounds(size_t) const -> ui::rect;
        auto LockBounds(size_t) const -> ui::rect;
        auto MenuBounds(size_t) const -> ui::rect;
        auto PaletteBounds(size_t) const -> ui::rect;
        auto BankIndex(crossbar_bank bank) const -> size_t
        { return this->shared_expanded_ && (bank == crossbar_bank::left_right || bank == crossbar_bank::right_left) ? 6 : bank == crossbar_bank::none ? 0 : static_cast<size_t>(bank) - 1; }
        auto TextFor(const address& value) const -> const std::array<module_text_profile, 7>&
        { const auto& bar = this->Presentation(value); return bar.custom_text ? bar.text : this->text_; }
        auto CrossbarHalf(size_t bank) const -> size_t;
        auto CrossbarGroups(void) const -> std::vector<size_t>;
        auto HitTest(float, float) const -> std::optional<hit>;
        auto BarPointerAvailable(float, float) const -> bool;
        auto RememberLibrary(void) -> void;
        auto SwapLibraryContext(library_context&) -> void;
        auto DrawSlotDrag(const module_render_context&) -> void;
        auto Activate(const address&) -> bool;
        auto Inspect(const address&) -> const action_availability&;
        auto DrawSlot(const address&, const ui::rect&, bool active, const module_render_context&, float opacity = 1, float yOffset = 0, bool outgoing = false, int inactive = -1, slot_pass pass = slot_pass::all) -> void;
        auto DrawTooltip(const address&, const ui::rect&, const module_render_context&) -> void;
        auto DialogBounds(void) const -> ui::rect;
        static auto IsWindowDialog(dialog) -> bool;
        auto WindowDialog(void) const -> dialog;
        auto WindowIndex(void) const -> size_t;
        auto WindowTitleBounds(void) const -> ui::rect;
        auto WindowCloseBounds(void) const -> ui::rect;
        auto WindowResizeBounds(void) const -> ui::rect;
        auto WindowMinimum(size_t) const -> ui::point;
        auto BeginWindowGesture(window_gesture, uint8_t edges = 0) -> void;
        auto AdjustWindow(float x, float y) -> void;
        auto FinishWindowGesture(bool) -> void;
        auto AddWindowControls(std::vector<control>&) const -> void;
        auto HandleWindowControl(int) -> bool;
        auto DrawWindowChrome(const module_render_context&) const -> void;
        auto PaletteRows(void) const -> size_t;
        auto Controls(void) const -> std::vector<control>;
        auto EditorLayout(void) const -> editor_layout;
        auto EditorControls(void) const -> std::vector<control>;
        auto RevealEditorLine(size_t line) -> void;
        auto PasteEditorLines(std::string_view text) -> bool;
        auto PasteEditorLabel(std::string_view text) -> bool;
        auto EditorChoices(int id) const -> std::vector<std::pair<int, std::string>>;
        auto EditorChoiceValue(int id) const -> int;
        auto SelectEditorChoice(int id, int value) -> bool;
        auto SetupControls(const ui::rect&) const -> std::vector<control>;
        auto KeybindControls(const ui::rect&) const -> std::vector<control>;
        auto KeybindRows(void) const -> size_t;
        auto ActivateKeybindControl(int, int) -> bool;
        auto MoveKeybindControl(int, int) -> bool;
        auto KeybindMappingLabel(size_t slot) const -> std::string;
        auto ActivateSetupControl(int, int) -> bool;
        auto SetupSliderOption(const control&, float&) const -> module_option;
        auto SetSetupSlider(int, float) -> void;
        auto OpenSetupValue(const control&) -> void;
        auto FinishSetupValue(bool apply, bool keepInvalid = false) -> bool;
        auto OpenSetupChoice(const control&) -> void;
        auto SelectSetupChoice(int) -> void;
        auto CancelSetupControls(void) -> void;
        auto SetupViewport(void) const -> D3DVIEWPORT8;
        auto HandleSetupMouse(uint32_t, WPARAM, float, float) -> bool;
        auto HandleSetupController(controller_action, bool repeated) -> bool;
        auto DrawSetupChoice(const module_render_context&) const -> void;
        auto Scrollbar(void) const -> ui::config_scrollbar;
        auto SetScroll(int) -> void;
        auto ActivateControl(int, int adjustment = 1) -> void;
        auto MoveControl(int, int) -> void;
        auto CloseDialog(void) -> void;
        auto BeginField(int) -> void;
        auto CommitField(void) -> void;
        auto FieldValue(int) const -> std::string;
        auto SetFieldValue(int, std::string) -> void;
        auto OpenPicker(void) -> void;
        auto OpenIconPicker(void) -> void;
        auto CloseIconPicker(void) -> void;
        auto RebuildIconResults(void) -> void;
        auto BuildIconCatalog(void) -> void;
        auto IconPickerLayout(void) const -> icon_picker_layout;
        auto SyncCustomIconCatalog(void) -> void;
        auto ActivateCustomIconControl(int id) -> bool;
        auto IconControls(void) const -> std::vector<control>;
        auto MoveIconControl(int, int) -> bool;
        auto ScrollIcons(int) -> void;
        auto SelectIcon(size_t) -> void;
        auto DrawIconPickerDetails(const module_render_context&) const -> void;
        auto OpenSlotMenu(const address&) -> void;
        auto OpenBarMenu(const address&) -> void;
        auto PrepareAction(action_slot&) const -> void;
        auto AssignAction(const address&, action_slot) -> bool;
        auto MoveAssignment(controller_action) -> void;
        auto CycleShape(size_t) -> void;
        auto PickerRows(void) const -> size_t;
        auto LibraryLayout(void) const -> library_layout;
        auto UpdateLibraryMetrics(const ui::design_system&) -> void;
        auto DrawLibraryIcon(const action_slot&, const ui::rect&, const module_render_context&) const -> void;
        auto RebuildResults(void) -> void;
        auto RebuildResults(std::span<const action_catalog_entry> catalog) -> void;
        auto EditLibraryEntry(size_t index) -> bool;
        auto CloseLibraryEditor(void) -> void;
        auto ChooseResult(size_t) -> void;
        auto NewDraft(action_kind) -> void;
        auto SaveDraft(void) -> void;
        auto NamePalette(int) -> void;
        auto PreviewImport(void) -> void;
        auto Notice(std::string) -> void;
        auto SyncStorage(void) -> void;
        auto Binding(const address&) const -> actionbar_binding;
        auto BindingLabel(actionbar_binding) const -> std::string;
        auto Mapping(void) -> controller_crossbar_mapping&;
        auto Mapping(void) const -> const controller_crossbar_mapping&;
    };

    class actionbar_module final : public hud_module
    {
    public:
        actionbar_module(actionbars_module& owner, size_t index) : owner_(owner), index_(index) {}
        auto StyleOwner(void) const -> const hud_module& override { return this->owner_; }
        auto Id(void) const -> const char* override;
        auto DisplayName(void) const -> const char* override;
        auto State(void) -> module_state& override { return this->owner_.BarState(this->index_); }
        auto State(void) const -> const module_state& override { return this->owner_.BarState(this->index_); }
        auto ResetDefaults(const ui::theme&) -> void override {}
        auto ResetSettingsFrom(const hud_module& defaults, const ui::theme&) -> void override;
        auto Load(const settings_store&) -> void override {}
        auto Save(const settings_store&) const -> void override {}
        auto ContentOptionCount(void) const -> size_t override { return 0; }
        auto ContentOption(size_t) -> module_option override { return {}; }
        auto ShouldRender(const hud_snapshot&) const -> bool override { return this->owner_.BarVisible(this->index_); }
        auto Render(const hud_snapshot&, const module_render_context& context) -> void override { this->owner_.RenderBar(this->index_, context); }
    private:
        actionbars_module& owner_;
        size_t index_{};
    };
}
