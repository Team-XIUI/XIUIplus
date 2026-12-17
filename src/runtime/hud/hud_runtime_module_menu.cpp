#include "hud/hud_runtime.hpp"

#include <cstring>
#include <memory>

namespace xiui
{
    auto hud_runtime::ModuleMenuAvailable(const hud_module& module) const -> bool
    {
        return this->visible_ && this->editing_ && module.State().enabled && module.CanMove() && module.HasEditableBounds() &&
            this->ModuleDisplayed(module) && module.PositionBoundsReady();
    }

    auto hud_runtime::OpenModuleMenu(hud_module& module, const rect& anchor) -> bool
    {
        if (!this->ModuleMenuAvailable(module)) return false;
        this->FinishScale(false); this->FinishControllerMove(false); this->FinishConfigResize(false);
        this->FinishInteraction(); this->FinishConfigInput(true, false); this->CloseProfileControls(); this->ReleaseChatInput();
        this->config_.active_color = nullptr; this->config_.header_menu_open = false;
        this->FocusModuleConfig(module);
        static constexpr const char* actions[]{"Reset position", "Reset scale", "Reset settings"};
        static constexpr const char* nativeActions[]{"Reset position", "Reset settings"};
        this->module_menu_target_ = &module; this->module_menu_selection_ = 0; this->module_menu_pressed_.reset();
        this->config_.choice_input.Open(module_option::Choice("Module actions", "", &this->module_menu_selection_,
            module.SupportsScale() ? actions : nativeActions, module.SupportsScale() ? 3 : 2), anchor);
        this->ui_sounds_.MenuOpened(::GetTickCount64());
        return true;
    }

    auto hud_runtime::TryOpenModuleMenu(const D3DVIEWPORT8& viewport) -> bool
    {
        if (this->mouse_buttons_ != 0 || this->interaction_ != interaction::none || this->ChatResizing()) return false;
        const auto x = static_cast<float>(this->mouse_x_), y = static_cast<float>(this->mouse_y_);
        if (this->editing_)
        {
            if (this->config_.choice_input.Opened() || this->ProfileSurface(viewport) || this->config_.header_menu_open ||
                this->config_.search_open || Contains(this->ConfigVisibleBounds(), x, y) ||
                (this->config_.active_color != nullptr && Contains(this->ConfigColorBounds(viewport), x, y))) return false;
            if (const auto toolbar = this->MovementToolbar(viewport); toolbar && Contains(toolbar->bounds, x, y)) return false;
            if (this->actionbars_.DialogOpen() && this->ActionBarsPointerOwns(x, y)) return false;
        }
        if (!this->editing_ || !this->config_.edit_mode)
        {
            if (this->chat_pointer_ || this->HudPointerHeld() || this->HudPointerHovered(x, y) ||
                this->controller_surface_ == controller_surface::picker || this->chat_.ChannelPickerOpen()) return false;
            if (auto* chat = this->ChatAt(x, y))
            {
                const auto appearance = this->ModuleAppearance(*chat);
                if (const auto tab = chat->TabEditorAt(this->design_system_, x, y))
                {
                    if (this->ControllerNativeBusy()) return false;
                    if (this->editing_) this->FinishConfigInput(true, false);
                    this->tab_menu_.Open(*chat, *tab, x, y, viewport, this->ConfigScale(), this->ui_sounds_);
                    return this->tab_menu_.Owner() != nullptr;
                }
            }
            if (!this->editing_) return false;
        }
        if (this->NativeEditMode())
        {
            auto* window = this->NativeWindowAt(x, y);
            return window != nullptr && this->OpenModuleMenu(*window, {x, y, 176, 0});
        }
        const auto& modules = this->modules_.All();
        for (auto at = modules.rbegin(); at != modules.rend(); ++at)
            if (this->ModuleMenuAvailable(**at) && Contains(this->MovementBounds(**at), x, y))
                return this->OpenModuleMenu(**at, {x, y, 176, 0});
        return false;
    }

    auto hud_runtime::OpenCurrentTabMenu(chat_module& chat) -> bool
    {
        if (this->editing_ || this->ControllerNativeBusy() || !chat.WindowVisible() || !this->ContextVisible(chat) ||
            this->chat_.Focused() || chat.HistoryExpanded() || this->ChatResizing()) return false;
        const auto appearance = this->ModuleAppearance(chat);
        this->tab_menu_.OpenCurrent(chat, this->design_system_, this->hud_viewport_, this->ConfigScale(), this->ui_sounds_);
        return this->tab_menu_.Owner() != nullptr;
    }

    auto hud_runtime::ApplyTabMenuResult(chat_tab_menu::result action) -> void
    {
        using enum chat_tab_menu::result;
        if (action == none) return;
        auto* chat = this->tab_menu_.Owner();
        if (action != changed) this->tab_menu_.Close();
        if (action == changed || action == changed_close) this->SaveSettingsSoon();
        if (action == settings && chat) this->OpenChatTabSettings(*chat, chat->EditedTab());
    }

    auto hud_runtime::HandleTabMenuMouse(uint32_t message, bool blocked, HWND window) -> bool
    {
        const uint32_t release = message == WM_LBUTTONUP ? MK_LBUTTON : message == WM_RBUTTONUP ? MK_RBUTTON : 0;
        const bool owned = (this->tab_menu_buttons_ & release) != 0;
        if (!owned && (!this->tab_menu_.Owner() || blocked || release)) return false;
        if (message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) this->tab_menu_buttons_ |= MK_LBUTTON;
        if (message == WM_RBUTTONDOWN || message == WM_RBUTTONDBLCLK) this->tab_menu_buttons_ |= MK_RBUTTON;
        if (this->tab_menu_buttons_ && !release && ::GetCapture() != window)
        {
            ::SetCapture(window);
            if (::GetCapture() == window) this->mouse_capture_window_ = window;
        }
        if (this->tab_menu_.Valid() && !blocked)
            this->ApplyTabMenuResult(this->tab_menu_.Pointer(message, static_cast<float>(this->mouse_x_),
                static_cast<float>(this->mouse_y_), ::GetTickCount64()));
        this->tab_menu_buttons_ &= ~release;
        if (release && !this->tab_menu_buttons_) this->ReleasePointerCapture();
        return true;
    }

    auto hud_runtime::ResetModule(hud_module& module, const bool settings) -> bool
    {
        if (!this->ModuleMenuAvailable(module) || this->default_settings_text_.empty()) return false;
        if (this->NativeWindowIndex(module) < native_window_count)
        {
            if (settings) module.ResetDefaults(this->design_system_.GetTheme());
            else module.OnOptionChanged(4);
            this->SaveSettings();
            return true;
        }
        auto baseline = std::make_unique<hud_runtime>();
        baseline->default_settings_text_ = this->default_settings_text_;
        baseline->LoadSettings(settings_store::FromIniText(this->default_settings_text_),
            {static_cast<int>(this->hud_viewport_.Width), static_cast<int>(this->hud_viewport_.Height)});
        baseline->EnsureLayout(this->hud_viewport_);
        for (const auto* defaults : baseline->modules_.All())
            if (std::strcmp(defaults->Id(), module.Id()) == 0)
            {
                if (settings) module.ResetSettingsFrom(*defaults, ui::theme::CreateDefault());
                else
                {
                    module.State().bounds.x = defaults->State().bounds.x;
                    module.State().bounds.y = defaults->State().bounds.y;
                    module.State().position_initialized = false;
                    module.OnPositionChanged();
                }
                module.State().content_bounds = {};
                this->ResolveHudTransforms(this->hud_viewport_); this->NormalizeConfigSelection(); this->SaveSettings();
                return true;
            }
        return false;
    }

    auto hud_runtime::ConfirmModuleReset(hud_module& module) -> void
    {
        if (!this->ModuleMenuAvailable(module)) return;
        this->FinishConfigInput(true, false); this->CloseProfileControls();
        this->confirmation_module_ = &module;
        this->confirmation_message_ = std::string{"Module: "} + module.DisplayName() + "\nRestore this module's shipped defaults.";
        this->profile_dialog_ = profile_dialog::reset_module;
        this->profile_keyboard_selection_ = 0; this->config_.focus.modal_item = 0;
        this->profile_name_.Open(module.DisplayName());
        this->ui_sounds_.MenuOpened(::GetTickCount64());
    }
}
