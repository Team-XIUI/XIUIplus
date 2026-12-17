#include "hud/hud_runtime.hpp"
#include "ashita_compat.hpp"
#include "native_target.hpp"
#include "chat/chat_encoding.hpp"
#include "combat/server_rules.hpp"
#include "input/keyboard_policy.hpp"
#include "config/contributor_list.hpp"
#include "config/option_layout.hpp"
#include "config/config_window_resize.hpp"
#include "ui/sound_choices.hpp"
#include "settings/settings_store.hpp"
#include "settings/storage_paths.hpp"
#include "Memory.h"

#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <utility>
#include <sstream>
#include <stdexcept>

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace
{
    auto GameKeyboardLayout(IAshitaCore* core) -> HKL
    {
        const auto* properties = core != nullptr ? core->GetProperties() : nullptr;
        const auto window = properties != nullptr ? properties->GetFinalFantasyHwnd() : nullptr;
        return window != nullptr ? ::GetKeyboardLayout(::GetWindowThreadProcessId(window, nullptr)) : nullptr;
    }

    auto JapaneseKeyboard(const HKL layout) -> bool
    {
        return PRIMARYLANGID(LOWORD(reinterpret_cast<ULONG_PTR>(layout))) == LANG_JAPANESE;
    }

    auto LoadEmbeddedText(const int id) -> std::string
    {
        const auto module = reinterpret_cast<HMODULE>(&__ImageBase);
        const auto resource = ::FindResourceW(module, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));
        const auto size = resource != nullptr ? ::SizeofResource(module, resource) : 0;
        if (size == 0 || size > 1024 * 1024) return {};
        const auto loaded = ::LoadResource(module, resource);
        const auto* text = loaded != nullptr ? static_cast<const char*>(::LockResource(loaded)) : nullptr;
        return text != nullptr ? std::string{text, size} : std::string{};
    }

    auto SeedEmbeddedFile(const int id, const std::string& path) -> void
    {
        if (::GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES) return;
        const auto text = LoadEmbeddedText(id);
        if (text.empty()) return;
        const HANDLE file = ::CreateFileA(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return;
        DWORD written{};
        const bool saved = ::WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &written, nullptr) != FALSE && written == text.size();
        ::CloseHandle(file);
        if (!saved) ::DeleteFileA(path.c_str());
    }

    auto RemoveExtractedNotices(const xiui::storage_paths& storage) -> void
    {
        constexpr const wchar_t* notices[]{
            L"XIVParty.txt",
            L"XIUI-Notification-Icons.txt",
            L"Kenney-Cursors.txt",
            L"MinHook.txt",
            L"Satchel-Storage-Slips.txt",
            L"Satchel-MIT.txt",
            L"libwebp.txt",
            L"libwebp-PATENTS.txt",
            L"miniz.txt",
            L"ChatMon-Sounds.txt",
            L"Grammara-Font.txt",
            L"HeadsUp-Phoenix-Mob-Data.txt",
            L"HeadsUp-Phoenix-GPL-3.0.txt",
            L"MobDB-Damage-Icons.txt",
            L"XIUI-Blue-Magic.txt",
            L"XIUI-Icon-Themes-GPL-3.0.txt",
            L"XIUI-Icon-Themes.txt",
            L"XIUI-XIV-1.0-Artwork.txt",
            L"XIUI-Pet-Portraits.txt",
            L"XIUI-Minimap.txt",
            L"Remapster-CC-BY-SA-4.0.txt",
            L"XIUI-Action-Bar-Artwork.txt",
            L"Vincerno-Macro-Icons.txt",
            L"Vincerno-GPL-3.0.txt",
            L"XIUI-Skillchains-Magic-Burst.txt",
            L"Phoenix-Rules-Data.txt",
            L"Phoenix-GPL-3.0.txt",
        };
        namespace fs = std::filesystem;
        std::error_code error;
        const auto boundary = fs::weakly_canonical(storage.root, error);
        if (error) return;
        for (const auto& directory : {storage.Licenses(), storage.root / "legacy/xiuinative-licenses", storage.root / "legacy/plugin-licenses"})
        {
            const auto attributes = ::GetFileAttributesW(directory.c_str());
            if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0 || (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) continue;
            const auto relative = fs::weakly_canonical(directory, error).lexically_relative(boundary);
            if (error || relative.empty() || relative.is_absolute() || *relative.begin() == "..") continue;
            for (fs::directory_iterator file{directory, error}, end; !error && file != end; file.increment(error))
            {
                const auto fileAttributes = ::GetFileAttributesW(file->path().c_str());
                if (fileAttributes == INVALID_FILE_ATTRIBUTES || (fileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) != 0) continue;
                const auto name = file->path().filename().wstring();
                for (const auto* filename : notices)
                {
                    const std::wstring original{filename};
                    if (name != original && !(name.starts_with(original + L".") &&
                        name.size() > original.size() + 1 && name.substr(original.size() + 1).find_first_not_of(L"0123456789") == name.npos)) continue;
                    fs::remove(file->path(), error);
                    error.clear(); break;
                }
            }
            error.clear();
            fs::remove(directory, error);
            error.clear();
        }
        const auto legacy = storage.root / "legacy";
        const auto attributes = ::GetFileAttributesW(legacy.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0 && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0)
            fs::remove(legacy, error);
    }

    class render_frame_guard
    {
    public:
        explicit render_frame_guard(xiui::ui::design_system& design) : design_(design) {}
        ~render_frame_guard(void) { this->design_.EndFrame(); }
        render_frame_guard(const render_frame_guard&) = delete;
        auto operator=(const render_frame_guard&) -> render_frame_guard& = delete;

    private:
        xiui::ui::design_system& design_;
    };
}

namespace xiui
{
    hud_runtime::hud_runtime(void)
    {
        this->config_.module = &this->general_;
        this->config_controls_.SetTextSettings(this->general_.ConfigText());
        this->modules_.Add(this->player_);
        this->cast_bar_.SetSource(&this->player_cast_source_);
        this->cast_cost_.SetSource(&this->cast_cost_source_);
        this->modules_.Add(this->cast_bar_);
        this->modules_.Add(this->fishing_);
        this->modules_.Add(this->cast_cost_);
        this->recast_.SetSource(&this->recast_source_);
        this->modules_.Add(this->recast_);
        this->modules_.Add(this->target_);
        this->modules_.Add(this->world_target_scale_);
        this->modules_.Add(this->target_cast_);
        this->modules_.Add(this->target_recipient_);
        this->modules_.Add(this->subtarget_);
        for (auto& group : this->mob_info_groups_) this->modules_.Add(group);
        this->modules_.Add(this->enemy_list_);
        this->pet_.SetSource(&this->pet_source_);
        this->pet_.SetRecasts(&this->recast_source_);
        this->pet_target_.SetOwner(&this->pet_);
        this->modules_.Add(this->pet_);
        this->modules_.Add(this->pet_target_);
        this->pet_config_members_ = {&this->pet_, &this->pet_, &this->pet_, &this->pet_, &this->pet_, &this->pet_target_};
        this->party_.SetSource(&this->party_source_);
        this->alliance_first_.SetSource(&this->party_source_);
        this->alliance_second_.SetSource(&this->party_source_);
        for (auto* party : {&this->party_, &this->alliance_first_, &this->alliance_second_})
            party->SetModuleEnabled(this->general_.PartyEnabledFlag());
        this->modules_.Add(this->party_);
        this->modules_.Add(this->alliance_first_);
        this->modules_.Add(this->alliance_second_);
        this->modules_.Add(this->experience_);
        for (size_t i = 0; i < this->inventory_.size(); ++i)
        {
            this->inventory_[i].SetSource(&this->inventory_source_);
            this->inventory_[i].SetModuleEnabled(this->general_.InventoryEnabledFlag());
            this->inventory_pages_[i] = &this->inventory_[i];
            this->inventory_config_members_[i] = &this->inventory_[i];
            this->modules_.Add(this->inventory_[i]);
        }
        this->equipment_.SetSource(&this->equipment_source_);
        this->modules_.Add(this->equipment_);
        this->modules_.Add(this->satchel_);
        this->actionbars_.Initialize(nullptr, &this->action_store_, &this->action_executor_);
        this->actionbars_.SetCombatSettings(&this->combat_settings_);
        this->target_.SetCombatSettings(&this->combat_settings_);
        this->modules_.Add(this->actionbars_);
        this->actionbar_members_[0] = &this->actionbars_;
        for (size_t index = 0; index < this->actionbar_children_.size(); ++index)
        {
            this->modules_.Add(this->actionbar_children_[index]);
            this->actionbar_members_[index + 1] = &this->actionbar_children_[index];
        }
        this->gil_.SetSource(&this->gil_source_);
        this->modules_.Add(this->gil_);
        this->inventory_config_members_[6] = &this->satchel_;
        this->inventory_config_members_[7] = &this->equipment_;
        this->inventory_config_members_[8] = &this->gil_;
        this->inventory_config_members_[9] = &this->treasure_;
        this->modules_.Add(this->notifications_);
        for (auto& group : this->notification_groups_) this->modules_.Add(group);
        this->blue_magic_.SetSource(&this->party_source_);
        this->phantom_roll_.SetSource(&this->party_source_);
        this->phantom_roll_.SetCombatSettings(&this->combat_settings_);
        this->modules_.Add(this->blue_magic_);
        this->modules_.Add(this->phantom_roll_);
        this->zone_name_.SetSource(&this->party_source_);
        this->modules_.Add(this->zone_name_);
        this->magic_burst_.SetSource(&this->skillchain_source_);
        this->modules_.Add(this->magic_burst_);
        this->chains_.SetSources(&this->skillchain_source_, &this->chains_source_);
        this->modules_.Add(this->chains_);
        this->treasure_.SetSource(&this->treasure_source_);
        this->treasure_.SetSounds(&this->ui_sounds_);
        this->modules_.Add(this->treasure_);
        this->modules_.Add(this->general_);
        this->modules_.Add(this->game_hud_);
        this->chat_.AttachSecondWindow(this->chat_second_);
        this->chat_.SetSounds(&this->ui_sounds_);
        this->chat_second_.SetSounds(&this->ui_sounds_);
        this->chat_.SetNativeFilters(this->chat_filters_);
        this->chat_second_.SetNativeFilters(this->chat_filters_);
        this->modules_.Add(this->chat_);
        this->modules_.Add(this->chat_second_);
        this->chat_bubbles_.SetColors(this->chat_.ColorOverrides());
        this->modules_.Add(this->chat_bubbles_);
        this->modules_.Add(this->compass_);
        this->modules_.Add(this->minimap_);
        this->modules_.Add(this->world_info_);
        for (auto& part : this->world_parts_) this->modules_.Add(part);
        this->modules_.Add(this->commands_);
        this->extras_pages_ = {&this->compass_, &this->world_info_, &this->blue_magic_, &this->phantom_roll_, &this->ready_check_, &this->magic_burst_, &this->fishing_, &this->chains_, &this->zone_name_};
        for (size_t index = 0; index < this->native_windows_.size(); ++index)
        {
            this->native_windows_[index].Initialize(index);
            this->modules_.Add(this->native_windows_[index]);
        }
        this->game_hud_.SetWindows(this->native_windows_);
        this->commands_.SetWindows(std::span{this->native_windows_}.subspan(native_hud_window_count));
        this->ready_check_.SetSource(&this->party_source_);
        this->ready_check_.SetSounds(&this->ui_sounds_);
        this->modules_.Add(this->ready_check_);
        for (auto* effects : {&this->buffs_, &this->debuffs_})
        {
            effects->SetSource(&this->party_source_);
            this->modules_.Add(*effects);
        }
        this->debuffs_.SetBuffsModule(&this->buffs_);
        this->general_.SetInventoryModule(this->inventory_[0]);
        this->general_.SetPartyModule(this->party_);
        this->general_.SetGameHudModule(this->game_hud_);
        this->game_hud_.BindNativeOptions(this->general_, this->general_.NameplatesOption(), this->actionbars_, this->actionbars_.NativeKeysOptionIndex());
        this->party_.SetPresetAlliances(this->alliance_first_, this->alliance_second_);
        this->alliance_first_.SetCopySources(this->party_, this->alliance_second_);
        this->alliance_second_.SetCopySources(this->party_, this->alliance_first_);
        std::vector<hud_module*> configurable;
        for (const auto& page : this->ConfigPages())
            if (page.primary != &this->general_ && page.primary != &this->game_hud_)
                for (size_t index = 0; index < (page.primary == &this->party_ ? 1 : page.SectionCount()); ++index)
                    if (auto* module = page.SectionModule(index); std::find(configurable.begin(), configurable.end(), module) == configurable.end())
                        configurable.push_back(module);
        configurable.push_back(&this->target_recipient_);
        configurable.push_back(&this->subtarget_);
        this->general_.SetModules(configurable);
        this->general_.SetTextModules(this->modules_.All());
        std::vector<hud_module*> visibilityModules;
        for (auto* module : this->modules_.All()) if (this->NativeWindowIndex(*module) == native_window_count) visibilityModules.push_back(module);
        this->general_.SetVisibilityModules(visibilityModules);
        this->player_.SetTiming(&this->timing_source_); this->player_.SetSounds(&this->ui_sounds_);
        this->player_.SetMPPreview(&this->cast_cost_source_);
        this->player_.SetHealPrediction(&this->heal_prediction_source_);
        this->target_.SetHealPrediction(&this->heal_prediction_source_);
        this->player_.SetSource(&this->party_source_);
        this->target_.SetTiming(&this->timing_source_); this->enemy_list_.SetTiming(&this->timing_source_);
        for (auto* group : {&this->party_, &this->alliance_first_, &this->alliance_second_})
        {
            group->SetTiming(&this->party_timing_source_);
            group->SetMPPreview(&this->cast_cost_source_);
            group->SetHealPrediction(&this->heal_prediction_source_);
        }
        for (const auto* module : this->modules_.All()) this->default_module_states_.push_back(module->State());
    }

    hud_runtime::~hud_runtime(void)
    {
        this->Shutdown();
    }

    auto hud_runtime::Initialize(IAshitaCore* core, const char* installPath, const double ashitaInterface) -> void
    {
        if (!ashita::InitializeHost(core, ashitaInterface)) throw std::runtime_error{"Ashita plugin interface is unsupported"};
        this->startup_profile_ = {};
        this->startup_render_recorded_ = false;
        startup_profile::scope total(this->startup_profile_, "initialize total");
        startup_profile::scope phase(this->startup_profile_, nullptr);
        this->core_ = core;
        this->game_icons_.SetResources(core != nullptr ? core->GetResourceManager() : nullptr);
        this->container_renderer_.LoadSkin(core != nullptr ? core->GetResourceManager() : nullptr);
        this->native_assets_.Load(core != nullptr ? core->GetResourceManager() : nullptr);
        phase.Mark("native assets");
        this->window_config_.Initialize();
        this->chat_filters_.Initialize(this->window_config_);
        this->visibility_source_.Initialize();
        this->visibility_context_ = {};
        this->visibility_pointer_release_ = false;
        this->ui_sounds_.Initialize();
        this->chat_input_.Initialize(core);
        this->chat_palette_.Initialize(Ashita::Memory::GetModuleBase("FFXiMain.dll"), Ashita::Memory::GetModuleSize("FFXiMain.dll"));
        this->chat_colors_ = {};
        this->next_chat_palette_update_ = 0;
        if (const auto palette = this->native_assets_.ControlPalette()) this->design_system_.SetControlPalette((*palette)[0], (*palette)[1]);
        this->world_source_.Initialize();
        this->minimap_source_.Initialize();
        this->minimap_.SetSource(this->minimap_source_.State(), this->minimap_maps_);
        this->compass_.Update(this->world_source_.State());
        this->world_info_.Update(this->world_source_.State());
        auto* input = core != nullptr ? core->GetInputManager() : nullptr;
        this->mouse_ = input != nullptr ? input->GetMouse() : nullptr;
        this->player_.ResetDefaults(this->design_system_.GetTheme());
        this->player_.SetMPPreview(&this->cast_cost_source_);
        this->player_.SetHealPrediction(&this->heal_prediction_source_);
        this->target_.SetHealPrediction(&this->heal_prediction_source_);
        this->player_.SetSource(&this->party_source_);
        this->player_cast_source_.Clear();
        this->cast_cost_source_.Initialize();
        this->recast_source_.Clear();
        this->cast_bar_.ResetDefaults(this->design_system_.GetTheme());
        this->fishing_.ResetDefaults(this->design_system_.GetTheme());
        this->cast_cost_.ResetDefaults(this->design_system_.GetTheme());
        this->recast_.ResetDefaults(this->design_system_.GetTheme());
        this->target_.ResetDefaults(this->design_system_.GetTheme());
        this->enemy_list_.ResetDefaults(this->design_system_.GetTheme());
        this->pet_source_.Clear();
        this->pet_.ResetDefaults(this->design_system_.GetTheme());
        this->pet_target_.ResetDefaults(this->design_system_.GetTheme());
        this->combat_source_.Clear();
        this->enemy_list_.SetCombat(&this->combat_source_);
        this->party_source_.Clear();
        this->ready_check_.ResetDefaults(this->design_system_.GetTheme());
        this->buffs_.ResetDefaults(this->design_system_.GetTheme());
        this->debuffs_.ResetDefaults(this->design_system_.GetTheme());
        this->party_.ResetDefaults(this->design_system_.GetTheme());
        this->alliance_first_.ResetDefaults(this->design_system_.GetTheme());
        this->alliance_second_.ResetDefaults(this->design_system_.GetTheme());
        this->experience_ = experience_module{};
        this->inventory_source_.Reset();
        this->satchel_source_.Reset();
        this->satchel_.ResetDefaults(this->design_system_.GetTheme());
        this->satchel_.Initialize(core, &this->satchel_source_, &this->satchel_cache_, &this->satchel_actions_);
        this->satchel_.SetSounds(&this->ui_sounds_);
        this->actionbars_.Initialize(core, &this->action_store_, &this->action_executor_);
        this->action_executor_.SetPhrases([this]() -> const macro_phrases& { return this->chat_.MacroPhrases(this->core_); });
        this->action_executor_.SetMacroResolver([this](const action_slot& slot) { return this->action_store_.ExpandMacro(slot); });
        this->actionbars_.SetSounds(&this->ui_sounds_);
        this->native_macros_.Initialize();
        if (this->native_macros_.Available())
            this->action_executor_.SetNativeRunner([this](const native_macro_ref& ref) { return this->native_macros_.Run(ref); });
        for (auto& inventory : this->inventory_) inventory.ResetDefaults(this->design_system_.GetTheme());
        this->equipment_source_.Reset();
        this->equipment_.ResetDefaults(this->design_system_.GetTheme());
        this->gil_source_ = {};
        this->gil_.ResetDefaults(this->design_system_.GetTheme());
        this->notifications_ = notification_module{};
        this->blue_magic_.ResetDefaults(this->design_system_.GetTheme());
        this->phantom_roll_.ResetDefaults(this->design_system_.GetTheme());
        this->zone_name_.ResetDefaults(this->design_system_.GetTheme());
        this->skillchain_source_.Clear();
        this->magic_burst_.ResetDefaults(this->design_system_.GetTheme());
        this->chains_source_.Clear();
        this->chains_.ResetDefaults(this->design_system_.GetTheme());
        this->treasure_source_.Clear(); this->treasure_.ResetDefaults(this->design_system_.GetTheme());
        this->general_.ResetDefaults(this->design_system_.GetTheme());
        this->game_hud_.ResetDefaults(this->design_system_.GetTheme());
        this->notification_source_.Reset(::GetTickCount64());
        this->config_.module = &this->general_;
        this->interaction_module_ = nullptr;
        this->config_.bounds = {-1.0f, 20.0f, ui::config_layout::default_width, ui::config_layout::default_height};
        this->config_.active_color = nullptr;
        this->config_.active_slider = nullptr;
        this->FinishConfigInput(false);
        this->config_.group = module_option_group::general;
        this->config_.section = 0;
        this->config_.scroll = 0;
        this->layout_initialized_ = false;
        phase.Mark("native sources and defaults");

        const std::string resolvedInstallPath = installPath != nullptr && installPath[0] != '\0'
            ? installPath
            : (core != nullptr && core->GetInstallPath() != nullptr ? core->GetInstallPath() : ".");
        storage_paths storage;
        try { storage = PrepareStorage(resolvedInstallPath); }
        catch (const std::exception& error)
        {
            if (core != nullptr && core->GetChatManager() != nullptr)
                core->GetChatManager()->Writef(1, false, "[XIUI+] Storage migration failed: %s", error.what());
            throw;
        }
        this->ready_check_.SetSoundDirectory(storage.Sounds().string());
        this->game_icons_.CustomIcons().SetDirectory(storage.Icons());
        this->actionbars_.SetCustomIcons(&this->game_icons_.CustomIcons());
        this->settings_path_ = storage.Settings().string();
        this->satchel_cache_.Initialize(storage.Inventories().string());
        this->default_settings_text_ = LoadEmbeddedText(301);
        const auto themePath = storage.Theme().string();
        SeedEmbeddedFile(302, themePath);
        RemoveExtractedNotices(storage);
        this->design_system_.SetThemePath(themePath.c_str());
        for (auto* module : this->modules_.All())
        {
            module->ApplyMeterDefaults(this->design_system_.GetTheme().meter);
            module->ApplyTextDefaults(this->design_system_.GetTheme());
        }
        phase.Mark("theme and embedded files");
        this->LoadSettings();
        phase.Mark("settings load");
        this->profiles_.Initialize(this->settings_path_);
        phase.Mark("profile catalog");
        this->profile_identity_.Initialize();
        this->UpdateCharacterProfile(::GetTickCount64());
        phase.Mark("character profile");
        this->SaveSettings();
        phase.Mark("settings snapshot");
        this->chat_.LoadCompletions(core);
        phase.Mark("chat completions");
    }

    auto hud_runtime::Shutdown(void) -> void
    {
        this->profile_transfer_.Stop();
        this->SuspendActionBarsInput();
        this->action_executor_.Cancel();
        this->SuspendSatchelInput();
        this->satchel_cache_.Stop();
        this->ReleaseControllerFocus();
        this->ready_check_.Stop();
        this->ReleaseChatInput();
        this->SetEditing(false);
        this->ui_sounds_.Shutdown();
        if (this->deferred_save_ != 0) this->SaveSettings();
        this->settings_writer_.Stop();
        this->profile_writer_.Stop();
        if ((this->settings_writer_.HasFailed() || this->profile_writer_.HasFailed()) && this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
            this->core_->GetChatManager()->Write(1, false, "[XIUI+] Settings could not be saved before shutdown; check config directory permissions.");
        this->cursor_renderer_.Shutdown();
        this->minimap_maps_.Shutdown();
        this->skillchain_source_.Clear();
        this->chains_source_.Clear();
        this->treasure_source_.Clear(); this->treasure_.EndInput();
        this->game_icons_.Shutdown();
        this->config_.color_picker.Shutdown();
        this->native_assets_.Shutdown();
        this->container_renderer_.Shutdown();
        this->design_system_.Shutdown();
        this->device_ = nullptr;
        this->mouse_ = nullptr;
        this->core_ = nullptr;
    }

    auto hud_runtime::SetDevice(IDirect3DDevice8* device) -> bool
    {
        startup_profile::scope timing(this->startup_profile_, "device resources", device != nullptr && device != this->device_);
        if (device == nullptr) { this->ReleaseControllerFocus(); this->SuspendSatchelInput(); }
        if (device == nullptr)
        {
            this->FinishConfigInput(false);
            if (!this->profile_transfer_.Busy()) this->CloseProfileControls();
        }
        this->device_ = device;
        const bool designReady = this->design_system_.SetDevice(device);
        const bool cursorReady = this->cursor_renderer_.SetDevice(device);
        const bool containersReady = this->container_renderer_.SetDevice(device);
        this->game_icons_.SetDevice(device);
        this->minimap_maps_.SetDevice(device);
        this->native_assets_.SetDevice(device);
        this->config_.color_picker.SetDevice(device);
        return designReady && cursorReady && containersReady;
    }

#if defined(XIUI_ENABLE_TEST_FAULTS)
    auto hud_runtime::SetRenderFaultForTesting(const bool enabled) -> void
    {
        this->raise_after_begin_for_testing_ = enabled;
    }
#endif

    auto hud_runtime::HandleTargetMouse(const uint32_t message, const bool blocked) -> bool
    {
        if (this->hud_target_pressed_)
        {
            if (message == WM_LBUTTONUP) { this->hud_target_pressed_ = false; this->hud_target_module_ = nullptr; return true; }
            if (message == WM_MOUSEMOVE || message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) return true;
        }
        if (this->editing_ || blocked || this->chat_.Focused() || (message != WM_LBUTTONDOWN && message != WM_LBUTTONDBLCLK)) return false;
        const auto* memory = this->core_ != nullptr ? this->core_->GetMemoryManager() : nullptr;
        const auto target = memory != nullptr ? xiui::ashita::View(memory->GetTarget()) : nullptr;
        const auto entity = memory != nullptr ? xiui::ashita::View(memory->GetEntity()) : nullptr;
        if (!NativeTargetPlausible(target) || entity == nullptr || (target->GetIsMenuOpen() != 0 && target->GetActionTargetActive() == 0 && target->GetIsSubTargetActive() == 0)) return false;
        const auto x = static_cast<float>(this->mouse_x_), y = static_cast<float>(this->mouse_y_);
        auto selected = this->ContextVisible(this->enemy_list_) ? this->enemy_list_.HitTarget(x, y, ::GetTickCount64()) : std::pair<uint32_t, uint32_t>{};
        const hud_module* selectedModule = selected.first != 0 ? &this->enemy_list_ : nullptr;
        for (const auto* party : {&this->alliance_second_, &this->alliance_first_, &this->party_})
        {
            if (selected.first != 0) break;
            if (this->ContextVisible(*party)) selected = party->HitTarget(x, y);
            if (selected.first != 0) selectedModule = party;
        }
        const auto [id, index] = selected;
        if (id == 0 || index == 0 || index >= entity->GetEntityMapSize() || entity->GetServerId(index) != id ||
            (entity->GetRenderFlags0(index) & 0x200) == 0 || (entity->GetRenderFlags0(index) & 0x4000) != 0) return false;
        if (!this->SelectHudTarget(id, index)) return false;
        this->hud_target_pressed_ = true;
        this->hud_target_module_ = selectedModule;
        this->SetChatMouseCapture(true);
        return true;
    }

    auto hud_runtime::HandleMouseMessage(const uint32_t message, const WPARAM wParam, const LPARAM lParam, const bool inputBlocked) -> bool
    {
        this->mouse_thread_ = ::GetCurrentThreadId();
        const auto physical = PhysicalMouseButtons();
        const bool leftHeld = (this->mouse_input_.Buttons() & MK_LBUTTON) != 0;
        const auto keys = this->mouse_input_.Normalize(message, wParam, physical, PhysicalMouseModifiers(), ::GetTickCount64());
        if (const auto lost = this->mouse_input_.Lost(); lost != 0) this->CancelLostPointer(lost, "polled release");
        if (const auto repeated = this->mouse_input_.Repeated(); repeated != 0) this->CancelLostPointer(repeated, "repeated press");
        if (message == WM_LBUTTONUP && leftHeld) this->mouse_release_reason_ = "release";
        const bool button = message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK || message == WM_LBUTTONUP ||
            message == WM_RBUTTONDOWN || message == WM_RBUTTONDBLCLK || message == WM_RBUTTONUP;
        if (!button) return this->RouteMouseMessage(message, keys, lParam, inputBlocked);
        const auto cursor = mouse_input::ClientPoint(lParam);
        auto& trace = this->mouse_trace_.Record(message, static_cast<uint32_t>(wParam), static_cast<uint32_t>(keys), physical,
            cursor.x, cursor.y, inputBlocked, this->mouse_down_);
        const bool consumed = this->RouteMouseMessage(message, keys, lParam, inputBlocked);
        trace.owner = this->mouse_route_;
        trace.consumed = consumed;
        trace.config_down_after = this->mouse_down_;
        return consumed;
    }

    auto hud_runtime::RouteMouseMessage(const uint32_t message, const WPARAM wParam, const LPARAM lParam, const bool inputBlocked) -> bool
    {
        this->mouse_route_ = "unclaimed";
        const auto owned = [this](const char* owner) { this->mouse_route_ = owner; return true; };
        const bool blocked = this->PointerInputBlocked(inputBlocked);
        this->UpdateVisibilityContext();
        if (!this->SetupVisible() && this->setup_.pointer_buttons != 0 && this->HandleSetupMouse(message, wParam, blocked, this->hud_viewport_)) return owned("setup-release");
        if (!this->satchel_.PointerDown())
        {
            if (message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) this->satchel_pointer_release_ &= ~MK_LBUTTON;
            if (message == WM_RBUTTONDOWN || message == WM_RBUTTONDBLCLK) this->satchel_pointer_release_ &= ~MK_RBUTTON;
        }
        if (!this->actionbars_.PointerDown())
        {
            if (message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) this->actionbar_pointer_release_ &= ~MK_LBUTTON;
            if (message == WM_RBUTTONDOWN || message == WM_RBUTTONDBLCLK) this->actionbar_pointer_release_ &= ~MK_RBUTTON;
        }
        if ((message == WM_LBUTTONUP || message == WM_RBUTTONUP) && this->actionbar_pointer_release_ != 0 && !this->actionbars_.PointerDown() &&
            this->HandleActionBarsMouse(message, wParam, -1, -1, blocked)) return owned("actionbar-release");
        if ((message == WM_LBUTTONUP || message == WM_RBUTTONUP) && this->satchel_pointer_release_ != 0 && !this->satchel_.PointerDown() &&
            this->HandleSatchelMouse(message, wParam, -1, -1, blocked)) return owned("satchel-release");
        if (this->visibility_pointer_release_)
        {
            if (message == WM_LBUTTONUP) { this->visibility_pointer_release_ = false; return owned("visibility-release"); }
            if (message == WM_MOUSEMOVE || message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) return owned("visibility-release");
        }
        if (!this->visible_ || this->device_ == nullptr)
        {
            this->mouse_route_ = "hidden-or-no-device";
            return false;
        }

        switch (message)
        {
        case WM_MOUSEMOVE:
        case WM_MOUSEWHEEL:
        case WM_MOUSEHWHEEL:
        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK:
        case WM_LBUTTONUP:
        case WM_RBUTTONDOWN:
        case WM_RBUTTONDBLCLK:
        case WM_RBUTTONUP:
        case WM_MBUTTONDOWN:
        case WM_MBUTTONDBLCLK:
        case WM_MBUTTONUP:
        case WM_XBUTTONDOWN:
        case WM_XBUTTONDBLCLK:
        case WM_XBUTTONUP:
            break;
        default:
            return false;
        }

        auto* properties = this->core_ != nullptr ? this->core_->GetProperties() : nullptr;
        const HWND gameWindow = properties != nullptr ? properties->GetFinalFantasyHwnd() : nullptr;
        if (gameWindow == nullptr || ::GetForegroundWindow() != gameWindow)
        { this->mouse_route_ = "foreground"; this->hud_target_pressed_ = false; this->status_pointer_ = nullptr; return false; }

        const auto cursor = mouse_input::ClientPoint(lParam);
        this->mouse_x_ = cursor.x;
        this->mouse_y_ = cursor.y;
        D3DVIEWPORT8 viewport{};
        if (FAILED(this->device_->GetViewport(&viewport))) return false;
        this->EnsureLayout(viewport);
        if (this->HandleSetupMouse(message, wParam, blocked, viewport))
        {
            if (this->setup_.pointer_buttons != 0)
            {
                ::SetCapture(gameWindow);
                if (::GetCapture() == gameWindow) this->mouse_capture_window_ = gameWindow;
            }
            return owned("setup");
        }
        if (this->HandleTabMenuMouse(message, blocked, gameWindow)) return owned("chat-tab-menu");
        const auto captureTabMenu = [&](uint32_t button) {
            this->tab_menu_buttons_ = button;
            if (this->editing_) this->UpdateMouseCapture(viewport, 0);
            else this->SetChatMouseCapture(true);
            ::SetCapture(gameWindow);
            if (::GetCapture() == gameWindow) this->mouse_capture_window_ = gameWindow;
            return owned("chat-tab-menu");
        };
        if (!blocked && (message == WM_RBUTTONDOWN || message == WM_RBUTTONDBLCLK) && this->TryOpenModuleMenu(viewport))
        {
            constexpr uint32_t buttons = MK_LBUTTON | MK_RBUTTON | MK_MBUTTON | MK_XBUTTON1 | MK_XBUTTON2;
            if (this->tab_menu_.Owner()) return captureTabMenu(MK_RBUTTON);
            this->UpdateMouseCapture(viewport, static_cast<uint32_t>(wParam) & buttons);
            ::SetCapture(gameWindow);
            if (::GetCapture() == gameWindow) this->mouse_capture_window_ = gameWindow;
            return owned("module-menu");
        }
        if (this->HandleSatchelMouse(message, wParam, static_cast<float>(cursor.x), static_cast<float>(cursor.y), blocked)) return owned("satchel");
        if (this->HandleActionBarsMouse(message, wParam, static_cast<float>(cursor.x), static_cast<float>(cursor.y), blocked)) return owned("actionbars");
        if (this->HandleTreasureMouse(message, static_cast<float>(cursor.x), static_cast<float>(cursor.y), blocked)) return owned("treasure");
        if (!this->editing_ && this->HandleStatusMouse(message, static_cast<float>(cursor.x), static_cast<float>(cursor.y), blocked)) return owned("status");

        if (this->HandleControllerPointer(message, static_cast<float>(cursor.x), static_cast<float>(cursor.y), viewport))
        {
            if (message == WM_LBUTTONDOWN)
            {
                this->SetChatMouseCapture(true);
                ::SetCapture(gameWindow);
                if (::GetCapture() == gameWindow) this->mouse_capture_window_ = gameWindow;
            }
            return owned("controller-picker");
        }
        if (message == WM_LBUTTONDOWN || message == WM_RBUTTONDOWN || message == WM_MOUSEWHEEL)
        {
            this->FinishControllerMove(false);
            this->FinishConfigResize(false);
            this->controller_presented_ = false;
            this->config_.focus.active = false;
            if (this->editing_) this->controller_surface_ = controller_surface::none;
            if (!this->editing_ && this->controller_surface_ != controller_surface::chat && this->controller_surface_ != controller_surface::chat2)
                this->ReleaseControllerFocus();
        }
        if (this->ContextVisible(this->ready_check_)) this->ready_check_.SetHover(static_cast<float>(cursor.x), static_cast<float>(cursor.y));
        if (!this->editing_ && this->ContextVisible(this->ready_check_) && !this->chat_.SharedHistoryExpanded() && !this->chat_.ChannelPickerOpen() && (this->ready_check_.PointerDown() || (!blocked && this->ready_check_.Contains(static_cast<float>(cursor.x), static_cast<float>(cursor.y)))))
        {
            if (this->ready_check_.HandleMouse(message, static_cast<float>(cursor.x), static_cast<float>(cursor.y), ::GetTickCount64()))
            {
                if (message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) this->chat_.Focus(false);
                this->SetChatMouseCapture(true);
                if ((message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) && ::GetCapture() != gameWindow)
                { ::SetCapture(gameWindow); if (::GetCapture() == gameWindow) this->mouse_capture_window_ = gameWindow; }
                if (message == WM_LBUTTONUP) this->ReleasePointerCapture();
                return owned("ready-check");
            }
        }
        if ((message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) && this->config_.slider_input.Focused() &&
            !Contains(this->ConfigTransform().Map(this->config_.slider_bounds), static_cast<float>(cursor.x), static_cast<float>(cursor.y))) this->FinishConfigInput(true, false);
        if ((message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) && this->config_.text_input.Focused() &&
            !Contains(this->ConfigTransform().Map(this->config_.text_bounds), static_cast<float>(cursor.x), static_cast<float>(cursor.y))) this->FinishConfigInput(true, false);
        if (!this->editing_ && this->hud_target_pressed_)
        { this->mouse_route_ = "hud-target"; return this->HandleTargetMouse(message, blocked); }
        auto* chat = this->chat_pointer_ != nullptr ? this->chat_pointer_ : this->ChatAt(static_cast<float>(cursor.x), static_cast<float>(cursor.y));
        const bool overConfig = this->editing_ && (this->ProfileSurface(viewport) || this->config_.choice_input.Opened() || this->config_.header_menu_open || this->config_.search_open ||
            (this->mouse_captured_ && this->mouse_buttons_ != 0) || Contains(this->ConfigVisibleBounds(), static_cast<float>(cursor.x), static_cast<float>(cursor.y)) ||
            (this->config_.active_color != nullptr && Contains(this->ConfigColorBounds(viewport), static_cast<float>(cursor.x), static_cast<float>(cursor.y))));
        if ((message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) &&
            (chat == nullptr || overConfig)) this->chat_.Focus(false);
        if (chat != nullptr && (!blocked || this->chat_pointer_ != nullptr || this->ChatResizing()) &&
            (!overConfig || this->ChatResizing()))
        {
            bool save{};
            const bool resizing = chat->Resizing();
            const auto appearance = this->ModuleAppearance(*chat);
            if ((message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) && !blocked && !resizing &&
                !this->chat_pointer_ && (!this->editing_ || !this->config_.edit_mode) && this->interaction_ == interaction::none)
            {
                if (const auto add = chat->AddTabButtonAt(this->design_system_, static_cast<float>(cursor.x), static_cast<float>(cursor.y));
                    add && !this->ControllerNativeBusy())
                {
                    this->tab_menu_.Open(*chat, chat->EditedTab(), add->x, add->y + add->height, viewport, this->ConfigScale(), this->ui_sounds_);
                    this->tab_menu_.ShowPresets(*add);
                    return captureTabMenu(MK_LBUTTON);
                }
            }
            const bool consumed = chat->HandleMouse(message, wParam, static_cast<float>(cursor.x), static_cast<float>(cursor.y), this->editing_, this->design_system_,
                {static_cast<float>(viewport.X), static_cast<float>(viewport.Y), static_cast<float>(viewport.Width), static_cast<float>(viewport.Height)}, save,
                this->core_ != nullptr ? this->core_->GetChatManager() : nullptr);
            if (save)
            {
                if (resizing) this->CommitModulePosition(*chat);
                if (message == WM_MOUSEWHEEL) this->SaveSettingsSoon(); else this->SaveSettings();
            }
            if (!this->editing_) this->SetChatMouseCapture(consumed || this->ChatAt(static_cast<float>(cursor.x), static_cast<float>(cursor.y)) != nullptr);
            if (consumed)
            {
                if (message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK)
                {
                    if (this->editing_ && this->general_.FollowMovedModuleSettings()) this->FocusModuleConfig(*chat);
                    this->chat_pointer_ = chat;
                    if (::GetCapture() != gameWindow)
                    { ::SetCapture(gameWindow); if (::GetCapture() == gameWindow) this->mouse_capture_window_ = gameWindow; }
                }
                if (message == WM_LBUTTONUP) { this->chat_pointer_ = nullptr; this->ReleasePointerCapture(); }
                return owned("chat");
            }
            if (resizing) { this->chat_pointer_ = nullptr; this->ReleasePointerCapture(); }
        }
        if (message == WM_MOUSEWHEEL && !blocked && !overConfig && this->interaction_ == interaction::none &&
            this->chat_pointer_ == nullptr && this->ModuleDisplayed(this->minimap_))
        {
            bool save{};
            if (this->minimap_.HandleMouseWheel(static_cast<short>(HIWORD(wParam)), static_cast<float>(cursor.x), static_cast<float>(cursor.y), save))
            {
                if (save) this->SaveSettingsSoon();
                return true;
            }
        }
        if (!this->editing_)
        { this->mouse_route_ = "hud-target"; return this->HandleTargetMouse(message, blocked); }
        constexpr uint32_t buttonMask = MK_LBUTTON | MK_RBUTTON | MK_MBUTTON | MK_XBUTTON1 | MK_XBUTTON2;
        const bool captured = this->ProcessPointerMessage(message, static_cast<uint32_t>(wParam) & buttonMask, viewport);
        this->mouse_route_ = captured ? "config" : "unclaimed";

        if (captured && this->editing_ && (message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) && ::GetCapture() != gameWindow)
        {
            ::SetCapture(gameWindow);
            if (::GetCapture() == gameWindow)
                this->mouse_capture_window_ = gameWindow;
        }
        if (this->mouse_buttons_ == 0)
            this->ReleasePointerCapture();

        if (message == WM_MOUSEWHEEL && captured && (this->config_.choice_input.Opened() || this->profile_name_.Focused() || Contains(this->ConfigVisibleBounds(), static_cast<float>(this->mouse_x_), static_cast<float>(this->mouse_y_))))
        {
            auto& wheel = this->config_.wheel;
            if (this->config_.search_open)
            {
                if (const auto steps = wheel.Steps(wheel_surface::search, wParam))
                    this->MoveSettingsSearch(-steps * 3);
                return true;
            }
            if (this->config_.choice_input.Opened())
            {
                if (const auto steps = wheel.Steps(wheel_surface::choice, wParam))
                    this->config_.choice_input.Scroll(-steps);
                return true;
            }
            if (this->config_.collapsed) return captured;
            if (this->profile_name_.Focused()) return captured;
            if (this->profile_actions_) return captured;
            const bool profiles = this->profile_dropdown_ && Contains(this->ConfigLayout().ProfileMenu(this->profiles_.Entries().size()), this->ConfigMouseX(), this->ConfigMouseY());
            const bool sidebar = !this->config_.basic && Contains(this->ConfigSidebarBounds(), this->ConfigMouseX(), this->ConfigMouseY());
            const int steps = wheel.Steps(profiles ? wheel_surface::profiles : sidebar ? wheel_surface::sidebar : wheel_surface::options, wParam);
            if (!steps) return captured;
            this->FinishConfigInput(true, false);
            if (profiles)
            {
                this->profile_scroll_ = std::clamp(this->profile_scroll_ - steps, 0, std::max(0, static_cast<int>(this->profiles_.Entries().size()) - 7));
                return captured;
            }
            if (sidebar)
            {
                this->config_.sidebar_animation.reveal = false;
                this->config_.sidebar_animation.scroll -= static_cast<float>(steps) * 48;
                this->ConfigSidebarRows();
                return captured;
            }
            if (this->IsExperienceDisplay() && this->experience_display_.Scroll(this->experience_, this->ConfigLayout(),
                this->ConfigMouseX(), this->ConfigMouseY(), steps)) return captured;
            this->config_.scroll -= steps * this->ConfigLayout().Columns();
            this->ClampOptionScroll();
            this->config_.active_color = nullptr;
        }

        return captured;
    }

    auto hud_runtime::ChatAt(const float x, const float y) -> chat_module*
    {
        if (this->ModuleDisplayed(this->chat_) && this->chat_.ChannelPickerOpen()) return &this->chat_;
        const auto hit = [&](const chat_module& chat) {
            const auto appearance = this->ModuleAppearance(chat);
            return chat.HitTest(this->design_system_, x, y);
        };
        if (this->ContextVisible(this->chat_) && this->chat_.HistoryExpanded() && hit(this->chat_)) return &this->chat_;
        if (this->ContextVisible(this->chat_second_) && this->chat_second_.WindowVisible() && hit(this->chat_second_)) return &this->chat_second_;
        if (this->ModuleDisplayed(this->chat_) && hit(this->chat_)) return &this->chat_;
        return nullptr;
    }

    auto hud_runtime::ChatResizeAt(const float x, const float y) -> bool
    {
        if (this->editing_ || this->chat_.HistoryExpanded()) return false;
        const auto* chat = this->ChatAt(x, y);
        return chat != nullptr && Contains(chat->State().transform.Map(chat->Grip(this->design_system_)), x, y);
    }

    auto hud_runtime::MinimapPointerOwns(const float x, const float y) const -> bool
    {
        return this->visible_ && !this->editing_ && this->interaction_ == interaction::none && this->chat_pointer_ == nullptr &&
            !this->chat_.HistoryExpanded() && !this->chat_second_.HistoryExpanded() && this->ContextVisible(this->minimap_) &&
            this->minimap_.ShouldRender({}) && this->minimap_.Contains(x, y);
    }

    auto hud_runtime::PointerInputBlocked(const bool blocked) const -> bool
    {
        if (!blocked) return false;
        // Unwrap XIUI's capture while retaining the mouse state it replaced.
        bool previous = this->chat_mouse_block_saved_ ? this->previous_chat_mouse_blocked_ : blocked;
        if (this->mouse_block_state_saved_ && this->mouse_captured_) previous = this->previous_mouse_blocked_;
        return previous;
    }

    auto hud_runtime::SetChatMouseCapture(const bool capture) -> void
    {
        if (this->mouse_ == nullptr) return;
        if (capture)
        {
            if (!this->chat_mouse_block_saved_)
            {
                this->previous_chat_mouse_blocked_ = this->mouse_->GetBlockInput();
                this->chat_mouse_block_saved_ = true;
            }
            this->mouse_->SetBlockInput(true);
        }
        else if (this->chat_mouse_block_saved_)
        {
            this->mouse_->SetBlockInput(this->previous_chat_mouse_blocked_);
            this->chat_mouse_block_saved_ = false;
        }
    }

    auto hud_runtime::HudPointerHeld(void) const -> bool
    {
        return this->tab_menu_buttons_ || this->tab_menu_.Owner() || this->setup_.pointer_buttons != 0 || this->visibility_pointer_release_ || this->controller_pointer_down_ ||
            this->hud_target_pressed_ || this->status_pointer_ != nullptr || this->ready_check_.PointerDown() ||
            this->actionbars_.PointerDown() || this->actionbar_pointer_release_ != 0 ||
            this->satchel_.PointerDown() || this->satchel_pointer_release_ != 0 || this->treasure_.PointerDown();
    }

    auto hud_runtime::HudPointerHovered(const float x, const float y) const -> bool
    {
        return this->ActionBarsPointerOwns(x, y) || (this->SatchelInputAvailable(true) && this->satchel_.PointerOwns(x, y)) ||
            (this->TreasureInputAvailable(true) && this->treasure_.Contains(x, y)) ||
            (this->ContextVisible(this->ready_check_) && this->ready_check_.Contains(x, y)) ||
            this->MinimapPointerOwns(x, y) || this->StatusPointerOwns(x, y);
    }

    auto hud_runtime::ReleaseChatInput(const bool preserveExpandedHistory) -> void
    {
        if (!this->visible_ || !this->GameWindowFocused())
        {
            this->confirmation_key_release_ = 0;
            this->chat_activation_enter_down_ = false;
        }
        this->ready_check_.CancelPointer();
        this->chat_.Focus(false, preserveExpandedHistory);
        this->chat_second_.Focus(false, preserveExpandedHistory);
        this->chat_native_context_suspended_ = false;
        if (this->ChatResizing()) this->SaveSettings();
        this->chat_.CancelPointer();
        this->chat_second_.CancelPointer();
        this->chat_pointer_ = nullptr;
        const bool live = this->visible_ && !this->window_input_suspended_ && this->GameWindowFocused();
        // Chat cleanup must not release another surface's held gesture.
        const bool otherGesture = live && this->HudPointerHeld();
        const auto x = static_cast<float>(this->mouse_x_), y = static_cast<float>(this->mouse_y_);
        const bool otherHover = live && this->HudPointerHovered(x, y);
        if (!otherGesture && !otherHover) this->SetChatMouseCapture(false);
        if (!this->editing_ && !otherGesture) this->ReleasePointerCapture();
        if (this->controller_surface_ == controller_surface::chat || this->controller_surface_ == controller_surface::chat2)
            this->ReleaseControllerFocus(preserveExpandedHistory);
    }

    auto hud_runtime::FinishConfigInput(const bool apply, const bool keepInvalid) -> bool
    {
        this->CloseSettingsSearch();
        this->CloseChoiceInput();
        if (this->config_.text_input.Focused())
        {
            bool changed{};
            auto* module = this->config_.text_module;
            const auto index = this->config_.text_option;
            if (apply && module != nullptr && module == this->config_.module && index < module->OptionCount())
            {
                const auto option = module->Option(index);
                if (option.available && option.text != nullptr && option.text == this->config_.text_value)
                {
                    changed = *option.text != this->config_.text_input.Editor().Text();
                    if (changed) { *option.text = this->config_.text_input.Editor().Text(); module->OnOptionChanged(index); }
                }
            }
            this->config_.text_input.Cancel();
            this->config_.text_module = nullptr;
            this->config_.text_value = nullptr;
            if (changed) this->SaveSettings();
        }
        if (!this->config_.slider_input.Focused()) return true;
        bool changed = false;
        auto* module = this->config_.slider_module;
        const auto index = this->config_.slider_option;
        if (apply && module != nullptr && module == this->config_.module && index < module->OptionCount())
        {
            const auto option = module->Option(index);
            if (option.available && option.slider == this->config_.slider_input.Option().slider)
            {
                if (const auto value = this->config_.slider_input.Value())
                {
                    changed = *option.slider != *value;
                    if (changed) { *option.slider = *value; module->OnOptionChanged(index); }
                }
                else if (keepInvalid) return false;
            }
        }
        this->config_.slider_input.Cancel();
        this->config_.slider_module = nullptr;
        if (changed) this->SaveSettings();
        return true;
    }

    auto hud_runtime::HandleConfigInputKey(const WPARAM key, const LPARAM flags) -> bool
    {
        if (!this->config_.slider_input.Focused() && !this->config_.text_input.Focused()) return false;
        if ((static_cast<uint32_t>(flags) & 0x80000000u) != 0) return true;
        if (key == VK_ESCAPE) this->FinishConfigInput(false);
        else if (key == VK_RETURN || key == VK_TAB)
        {
            if ((static_cast<uint32_t>(flags) & 0x40000000u) == 0 && this->FinishConfigInput(true))
                this->ui_sounds_.Select(::GetTickCount64());
        }
        else
        {
            const auto* properties = this->core_ != nullptr ? this->core_->GetProperties() : nullptr;
            const auto window = properties != nullptr ? properties->GetFinalFantasyHwnd() : nullptr;
            if (this->config_.text_input.Focused()) this->config_.text_input.HandleKey(key, flags, window);
            else this->config_.slider_input.HandleKey(key, flags, window);
        }
        return true;
    }

    auto hud_runtime::SelectedChatRecipient(void) const -> std::string
    {
        const auto* memory = this->core_ != nullptr ? this->core_->GetMemoryManager() : nullptr;
        const auto target = memory != nullptr ? xiui::ashita::View(memory->GetTarget()) : nullptr;
        const auto entity = memory != nullptr ? xiui::ashita::View(memory->GetEntity()) : nullptr;
        const auto index = NativeTargetPlausible(target) ? target->GetTargetIndex(0) : 0;
        if (entity == nullptr || index == 0 || index >= entity->GetEntityMapSize() || (entity->GetSpawnFlags(index) & 1) == 0) return {};
        const auto* name = entity->GetName(index);
        const std::string_view recipient{name != nullptr ? name : "", name != nullptr ? strnlen_s(name, 64) : 0};
        return IsTellRecipient(recipient) ? std::string{recipient} : std::string{};
    }

    auto hud_runtime::UpdateNativeChatIme(const uint8_t status, const HKL layout) -> bool
    {
        // Taking the native draft resets the IME, including uncommitted candidates.
        this->native_ime_session_ = status == static_cast<uint8_t>(Ashita::ChatInputOpenStatus::OpenedChat) &&
            (this->native_ime_session_ || JapaneseKeyboard(layout));
        return this->native_ime_session_;
    }

    auto hud_runtime::SyncNativeChatInput(IChatManager* manager, const bool nativeMenu, const bool targeting, const bool enterReleased) -> void
    {
        if (!this->ContextVisible(this->chat_)) return;
        if (this->config_.slider_input.Focused() || this->config_.text_input.Focused() || this->config_.choice_input.Opened()) return;
        const auto status = manager != nullptr ? manager->IsInputOpen() : uint8_t{0};
        // A native menu can consume the Enter release before XIUI+ sees it.
        if (enterReleased) this->chat_activation_enter_down_ = false;
        const bool picker = this->visibility_context_.window_focus == native_window_focus::chatmode;
        if (picker != this->chat_.NativeChannelPending() && this->chat_.ObserveNativeChannelMenu(picker, this->chat_input_.SendPrefix()))
            this->SaveSettingsSoon();
        if (this->UpdateNativeChatIme(status, status != 0 ? GameKeyboardLayout(this->core_) : nullptr) ||
            picker || this->chat_.HistoryFocused() || this->chat_second_.HistoryFocused())
        {
            if (status != 0 && this->ChatFocused()) this->ReleaseChatInput();
            return;
        }
        if ((!nativeMenu && !targeting) || !this->chat_.Focused()) this->chat_native_context_suspended_ = false;
        if (nativeMenu && !this->chat_native_context_suspended_ && !targeting && this->core_ != nullptr)
        {
            this->chat_native_menu_recipient_ = this->SelectedChatRecipient();
            this->chat_native_menu_confirmed_at_ = ::GetTickCount64();
        }
        if (this->chat_activation_enter_down_ && status != 0)
        { this->ReleaseChatInput(); return; }
        const auto selectedRecipient = nativeMenu ? this->SelectedChatRecipient() : std::string{};
        if (auto draft = this->chat_input_.TakeInput(manager))
        {
            this->ReleaseControllerFocus();
            const auto recipient = ::GetTickCount64() - this->chat_native_menu_confirmed_at_ <= 1000
                ? this->chat_native_menu_recipient_ : std::string{};
            if (IsTellDraft(draft->text))
                this->chat_.AdoptTell(std::move(*draft), recipient.empty() ? selectedRecipient : recipient);
            else
                this->chat_.AdoptDraft(std::move(*draft));
            this->chat_native_menu_recipient_.clear();
            this->chat_native_context_suspended_ = nativeMenu || targeting;
        }
        else if ((manager != nullptr && manager->IsInputOpen() != 0) ||
            ((nativeMenu || targeting) && !this->chat_native_context_suspended_ && this->ChatFocused()))
            this->ReleaseChatInput();
    }

    auto hud_runtime::UpdateNativeInputExposure(const uint8_t status, const uint64_t now, const bool enterHeld) -> void
    {
        // Delivery recipients and other menu fields have their own editor inside the window.
        const bool chatOpen = status == static_cast<uint8_t>(Ashita::ChatInputOpenStatus::OpenedChat);
        if (!chatOpen || this->visibility_context_.window_focus == native_window_focus::chatmode || enterHeld)
            this->native_input_open_since_ = 0;
        else if (this->native_input_open_since_ == 0) this->native_input_open_since_ = now;
        const bool exposed = (this->UpdateNativeChatIme(status, nullptr) ||
            (this->native_input_open_since_ != 0 && now - this->native_input_open_since_ >= 250)) &&
            (this->game_hud_.HiddenMask() & NativeHudBit(native_hud_element::chat1)) != 0;
        if (exposed && !this->native_input_exposed_)
        {
            this->native_input_exposed_status_ = status;
            this->native_input_exposed_state_ = this->chat_input_.State(this->core_ != nullptr ? this->core_->GetChatManager() : nullptr);
        }
        this->native_input_exposed_ = exposed;
    }

    auto hud_runtime::HandleKey(const WPARAM key, const LPARAM flags, const bool blocked) -> bool
    {
        this->UpdateVisibilityContext();
        if (this->HandleSetupKey(key, flags, blocked)) return true;
        if (this->confirmation_key_release_ == key && key != 0)
        {
            if ((static_cast<uint32_t>(flags) & 0x80000000u) != 0)
            {
                this->confirmation_key_release_ = 0;
                if (key == VK_RETURN) this->chat_activation_enter_down_ = false;
            }
            return true;
        }
        if (key < this->scale_key_release_.size() && this->scale_key_release_[key])
        {
            if ((static_cast<uint32_t>(flags) & 0x80000000u) != 0) { this->scale_key_release_[key] = false; return true; }
            if (this->scale_gesture_.module == nullptr) return true;
        }
        if (this->tab_menu_.Owner())
        {
            if (blocked) return false;
            if ((flags & 0xC0000000u) == 0 && (key == VK_RETURN || key == VK_ESCAPE || key == VK_SPACE))
                this->confirmation_key_release_ = key;
            auto* props = this->core_ != nullptr ? this->core_->GetProperties() : nullptr;
            this->ApplyTabMenuResult(this->tab_menu_.Key(key, flags, props ? props->GetFinalFantasyHwnd() : nullptr));
            return true;
        }
        if (!blocked && (flags & 0xC0000000u) == 0 && (key == VK_APPS || (key == VK_F10 && (::GetKeyState(VK_SHIFT) & 0x8000))) &&
            (this->chat_.HistoryFocused() || this->chat_second_.HistoryFocused()) &&
            this->OpenCurrentTabMenu(this->chat_second_.HistoryFocused() ? this->chat_second_ : this->chat_))
        {
            this->confirmation_key_release_ = key;
            return true;
        }
        if (this->editing_ && this->config_.header_menu_open && !blocked)
        {
            const auto action = key == VK_UP ? controller_action::up : key == VK_DOWN ? controller_action::down :
                key == VK_RETURN ? controller_action::confirm : key == VK_ESCAPE || key == VK_TAB ? controller_action::cancel : controller_action::none;
            if (action != controller_action::none)
            {
                if ((static_cast<uint32_t>(flags) & 0x80000000u) == 0)
                {
                    this->HandleControllerConfig(action, (static_cast<uint32_t>(flags) & 0x40000000u) != 0);
                    if (key < this->scale_key_release_.size()) this->scale_key_release_[key] = true;
                }
                return true;
            }
        }
        if (this->editing_ && this->scale_gesture_.module != nullptr && !blocked)
        {
            const bool released = (static_cast<uint32_t>(flags) & 0x80000000u) != 0;
            const auto action = key == VK_LEFT ? controller_action::left : key == VK_RIGHT ? controller_action::right :
                key == VK_UP ? controller_action::up : key == VK_DOWN ? controller_action::down :
                key == VK_RETURN ? controller_action::confirm : key == VK_ESCAPE ? controller_action::cancel : key == VK_SPACE ? controller_action::actions : controller_action::none;
            if (action != controller_action::none)
            {
                if (!released) { this->HandleScaleAction(action, (static_cast<uint32_t>(flags) & 0x40000000u) != 0); if (key < this->scale_key_release_.size()) this->scale_key_release_[key] = true; }
                return true;
            }
        }
        if (this->editing_ && !blocked && (key == VK_APPS || (key == VK_F10 && (::GetKeyState(VK_SHIFT) & 0x8000) != 0)) &&
            (static_cast<uint32_t>(flags) & 0xC0000000u) == 0 && this->GameWindowFocused() && !this->ControllerNativeBusy() &&
            !this->config_.choice_input.Opened() && !this->profile_name_.Focused() && !this->config_.slider_input.Focused() && !this->config_.text_input.Focused())
        {
            if (auto* module = this->MovementSelectionModule(); module != nullptr &&
                this->OpenModuleMenu(*module, this->ScaleGrip(*module)))
            { this->confirmation_key_release_ = key; return true; }
        }
        if (this->HandleActionBarsKey(key, flags, blocked)) return true;
        if (this->HandleSatchelKey(key, flags, blocked)) return true;
        if (this->HandleTreasureKey(key, flags, blocked)) return true;
        if (this->controller_surface_ == controller_surface::picker && (!this->visible_ || this->ControllerNativeBusy()))
            this->ReleaseControllerFocus();
        if (this->controller_surface_ == controller_surface::picker)
        {
            if (blocked) return false;
            if ((static_cast<uint32_t>(flags) & 0x80000000u) != 0) return true;
            const auto action = key == VK_UP ? controller_action::up : key == VK_DOWN ? controller_action::down :
                key == VK_RETURN ? controller_action::confirm : key == VK_ESCAPE ? controller_action::cancel : controller_action::none;
            if (action != controller_action::none) this->HandleController({action, controller_backend::none, 0, true,
                (static_cast<uint32_t>(flags) & 0x40000000u) != 0, false, ::GetTickCount64()});
            this->controller_presented_ = false;
            return true;
        }
        if (key == VK_UP || key == VK_DOWN || key == VK_LEFT || key == VK_RIGHT || key == VK_ESCAPE || key == VK_TAB)
            this->controller_presented_ = false;
        if (key == VK_RETURN) this->chat_activation_enter_down_ = (static_cast<uint32_t>(flags) & 0x80000000u) == 0;
        if (!this->visible_ || this->device_ == nullptr) return false;
        auto* properties = this->core_ != nullptr ? this->core_->GetProperties() : nullptr;
        if (properties == nullptr || ::GetForegroundWindow() != properties->GetFinalFantasyHwnd())
        { this->SuspendWindowInput(); this->FinishConfigInput(false); return false; }
        if (this->editing_ && !blocked && key == 'F' && (::GetKeyState(VK_CONTROL) & 0x8000) != 0 &&
            (static_cast<uint32_t>(flags) & 0x80000000u) == 0 && !this->profile_name_.Focused() &&
            !this->config_.slider_input.Focused() && !this->config_.text_input.Focused() && !this->ControllerNativeBusy())
        { this->BeginSettingsSearch(); return true; }
        if (this->config_.search_open)
        {
            if (this->ControllerNativeBusy()) { this->CloseSettingsSearch(); return false; }
            return this->HandleSettingsSearchKey(key, flags, properties->GetFinalFantasyHwnd());
        }
        if (this->editing_ && !blocked && key == VK_F9 && (static_cast<uint32_t>(flags) & 0x20000000u) != 0)
        {
            if ((static_cast<uint32_t>(flags) & 0xC0000000u) == 0 && this->MovementSelectionModule() != nullptr)
            { this->BeginScale(*this->MovementSelectionModule(), true); this->scale_key_release_[key] = true; }
            return true;
        }
        if (this->editing_ && !blocked && (this->config_.focus.resizing ||
            (key == VK_F8 && (static_cast<uint32_t>(flags) & 0x20000000u) != 0)))
        {
            const bool released = (static_cast<uint32_t>(flags) & 0x80000000u) != 0;
            const bool repeated = (static_cast<uint32_t>(flags) & 0x40000000u) != 0;
            if (released) return true;
            if (!this->config_.focus.resizing)
            {
                if (!repeated && !this->profile_name_.Focused() && !this->config_.slider_input.Focused() &&
                    !this->config_.text_input.Focused() && !this->config_.choice_input.Opened() && !this->ControllerNativeBusy())
                    this->BeginConfigResize(true);
                return true;
            }
            const auto action = key == VK_LEFT ? controller_action::left : key == VK_RIGHT ? controller_action::right :
                key == VK_UP ? controller_action::up : key == VK_DOWN ? controller_action::down :
                key == VK_RETURN ? controller_action::confirm : key == VK_ESCAPE ? controller_action::cancel :
                key == VK_SPACE ? controller_action::actions : controller_action::none;
            if (action != controller_action::none) this->HandleConfigResize(action, repeated);
            this->controller_presented_ = false;
            return true;
        }
        if (this->editing_ && this->HandleProfileKey(key, flags)) return true;
        if (this->editing_ && this->HandleChoiceKey(key, flags)) return true;
        if (this->editing_ && this->config_.active_color != nullptr && this->config_.color_picker.EditingHex())
        {
            if ((static_cast<uint32_t>(flags) & 0x80000000u) != 0) return true;
            if (key == VK_ESCAPE || key == VK_RETURN || key == VK_TAB)
            {
                if ((static_cast<uint32_t>(flags) & 0x40000000u) != 0) return true;
                this->confirmation_key_release_ = key;
                if (key == VK_ESCAPE) this->config_.color_picker.CancelHex();
                else if (this->config_.color_picker.CommitHex()) { this->ApplyPickedColor(); this->SaveSettings(); }
            }
            else this->config_.color_picker.HexInput().HandleKey(key, flags, properties->GetFinalFantasyHwnd());
            return true;
        }
        const bool replacement = this->chat_capture_available_ && (this->game_hud_.HiddenMask() & NativeHudBit(native_hud_element::chat1)) != 0;
        auto* manager = this->core_->GetChatManager();
        const auto* memory = this->core_->GetMemoryManager();
        const auto target = memory != nullptr ? xiui::ashita::View(memory->GetTarget()) : nullptr;
        const bool targeting = NativeTargetFlagsActive(target);
        if (this->config_.slider_input.Focused() || this->config_.text_input.Focused())
        {
            this->NormalizeConfigSelection();
            if (!this->editing_ || targeting || (manager != nullptr && manager->IsInputOpen() != 0))
            { this->FinishConfigInput(false); return false; }
            if (this->config_.slider_input.Focused() || this->config_.text_input.Focused()) return this->HandleConfigInputKey(key, flags);
        }
        if (key == VK_RETURN && this->chat_activation_enter_down_ && this->native_ui_.menu_visible && !this->chat_.Focused() && !targeting)
        {
            this->chat_native_menu_recipient_ = this->SelectedChatRecipient();
            this->chat_native_menu_confirmed_at_ = ::GetTickCount64();
        }
        if (replacement && !this->editing_ && !blocked)
            this->SyncNativeChatInput(manager, this->native_ui_.menu_visible, targeting);
        return this->HandleChatKey(key, flags, blocked, replacement, targeting, manager != nullptr ? manager->IsInputOpen() : 0);
    }

    auto hud_runtime::HandleChatKey(const WPARAM key, const LPARAM flags, const bool blocked, const bool replacement,
        const bool targeting, const uint8_t nativeInput) -> bool
    {
        if (nativeInput != 0 || (!this->editing_ && this->visibility_context_.window_focus == native_window_focus::chatmode))
        {
            this->ReleaseControllerFocus();
            this->ReleaseChatInput();
            return false;
        }
        auto& history = this->chat_second_.HistoryFocused() ? this->chat_second_ : this->chat_;
        const auto keyFlags = static_cast<uint32_t>(flags);
        // Let the same fresh Escape dismiss the native selector mirrored by XIUI+.
        if (key == VK_ESCAPE && !blocked && (keyFlags & 0xC0000000u) == 0 && this->NativeWindowCancel())
        {
            this->ReleaseControllerFocus();
            return false;
        }
        // Compact layouts cycle windows with F; numpad + cycles them in every layout.
        const bool cycleKey = key == 'F' || key == VK_ADD;
        if (!this->editing_ && !blocked && cycleKey && this->NativeWindowCycle() && !targeting &&
            (::GetKeyState(VK_CONTROL) & 0x8000) == 0 && (::GetKeyState(VK_MENU) & 0x8000) == 0 && (keyFlags & 0x20000000u) == 0)
        { this->controller_presented_ = false; this->keyboard_window_focus_ = true; return false; }
        const bool statusFocused = this->controller_surface_ == controller_surface::buffs || this->controller_surface_ == controller_surface::debuffs;
        const bool compactKeyboard = KeyboardAllowsCharacterShortcuts(this->window_config_.FullKeyboard());
        if (!this->editing_ && !blocked && cycleKey && (keyFlags & 0x80000000u) == 0 &&
            (history.HistoryFocused() || statusFocused || !targeting) &&
            (compactKeyboard || key == VK_ADD || history.HistoryFocused() || statusFocused) &&
            (!this->ControllerNativeMenuOpen() || this->visibility_context_.window_focus == native_window_focus::commands || history.HistoryFocused() || statusFocused) &&
            !this->chat_.Focused() && !history.HistoryExpanded() && (replacement || history.HistoryFocused() || statusFocused) &&
            (::GetKeyState(VK_CONTROL) & 0x8000) == 0 && (::GetKeyState(VK_MENU) & 0x8000) == 0 &&
            (keyFlags & 0x20000000u) == 0 && ((::GetKeyState(VK_SHIFT) & 0x8000) == 0 || history.HistoryFocused() || statusFocused))
        {
            if ((keyFlags & 0x40000000u) != 0) return history.HistoryFocused() || statusFocused;
            if (this->CycleWindowFocus(false))
            {
                this->chat_native_context_suspended_ = targeting || this->native_ui_.menu_visible;
                return true;
            }
        }
        if (!this->editing_ && statusFocused)
        {
            if (blocked || (keyFlags & 0x80000000u) != 0) return false;
            const auto action = key == VK_LEFT ? controller_action::left : key == VK_RIGHT ? controller_action::right :
                key == VK_UP ? controller_action::up : key == VK_DOWN ? controller_action::down :
                key == VK_ESCAPE ? controller_action::cancel : key == VK_RETURN ? controller_action::confirm :
                key == VK_TAB ? ((::GetKeyState(VK_SHIFT) & 0x8000) != 0 ? controller_action::previous_tab : controller_action::next_tab) : controller_action::none;
            if (action == controller_action::none) return false;
            if (this->ControllerNativeBusy()) { this->ReleaseControllerFocus(); return false; }
            if (action == controller_action::confirm)
            {
                if ((keyFlags & 0x40000000u) != 0) return true;
                this->confirmation_key_release_ = key;
            }
            this->keyboard_window_focus_ = true;
            const bool consumed = this->HandleControllerStatus(action);
            this->UpdateControllerFocus();
            this->controller_presented_ = false;
            return consumed;
        }
        if (!this->editing_ && history.HistoryFocused() && this->ContextVisible(history) && history.HandleHistoryKey(key, flags, blocked, replacement, this->design_system_))
        {
            if (history.TakeTabChange()) this->SaveSettingsSoon();
            if (key == VK_RETURN && (keyFlags & 0xC0000000u) == 0)
            {
                this->confirmation_key_release_ = key;
                this->chat_activation_enter_down_ = false;
            }
            this->chat_native_context_suspended_ = targeting || this->native_ui_.menu_visible;
            if (!history.HistoryFocused() && !this->chat_.Focused()) this->ReleaseControllerFocus();
            else
            {
                this->controller_surface_ = &history == &this->chat_second_ ? controller_surface::chat2 : controller_surface::chat;
                this->keyboard_window_focus_ = true; this->controller_presented_ = false;
            }
            return true;
        }
        if (!this->editing_ && history.HistoryFocused()) return false;
        if (!this->ContextVisible(this->chat_)) return false;
        if (replacement && !this->chat_.Focused() && JapaneseKeyboard(GameKeyboardLayout(this->core_))) return false;
        const bool reply = key == 'R' && ((keyFlags & 0x20000000u) != 0 ||
            (::GetKeyState(VK_MENU) & 0x8000) != 0 || (::GetKeyState(VK_CONTROL) & 0x8000) != 0);
        if ((targeting || this->native_ui_.menu_visible) && !this->chat_native_context_suspended_)
        {
            if (!this->chat_.Focused() && (key == VK_OEM_2 || key == VK_DIVIDE || reply) &&
                this->chat_.HandleKey(this->core_, key, flags, blocked, replacement, reply ? this->chat_input_.ReplyTargets() : std::vector<std::string>{}))
            {
                this->chat_native_context_suspended_ = true;
                return true;
            }
            this->ReleaseChatInput();
            return false;
        }
        const bool startTyping = !this->editing_ && !targeting && !this->native_ui_.menu_visible &&
            this->controller_surface_ == controller_surface::none && !this->ControllerNativeBusy() &&
            KeyboardStartsChat(this->window_config_.FullKeyboard(), key, flags);
        const bool consumed = this->chat_.HandleKey(this->core_, key, flags, blocked, replacement,
            reply ? this->chat_input_.ReplyTargets() : std::vector<std::string>{}, startTyping);
        if (this->chat_.TakeChannelSave()) this->SaveSettings();
        if (consumed && key == VK_RETURN && (keyFlags & 0x80000000u) == 0)
        {
            this->confirmation_key_release_ = key;
            this->chat_activation_enter_down_ = false;
        }
        return consumed;
    }

    auto hud_runtime::CycleWindowFocus(const bool controller) -> bool
    {
        const auto available = this->ControllerSurfaces(!controller);
        const auto chat = std::find(available.begin(), available.end(), controller_surface::chat) != available.end() ? controller_surface::chat : controller_surface::chat2;
        const std::array windows{chat, controller_surface::buffs, controller_surface::debuffs};
        const auto current = this->chat_.HistoryFocused() || this->chat_second_.HistoryFocused() ||
            this->controller_surface_ == controller_surface::chat || this->controller_surface_ == controller_surface::chat2 ? chat : this->controller_surface_;
        const auto found = std::find(windows.begin(), windows.end(), current);
        const size_t start = found != windows.end() ? static_cast<size_t>(found - windows.begin()) : windows.size() - 1;
        for (size_t step = 1; step <= windows.size(); ++step)
        {
            const auto surface = windows[(start + step) % windows.size()];
            if (std::find(available.begin(), available.end(), surface) == available.end()) continue;
            if (!controller && (surface == controller_surface::chat || surface == controller_surface::chat2))
            {
                this->ReleaseControllerFocus();
                this->ReleaseChatInput();
                auto& window = surface == controller_surface::chat ? this->chat_ : this->chat_second_;
                if (!window.BeginHistory()) continue;
                this->controller_surface_ = surface;
            }
            else if (!this->BeginControllerFocus(surface)) continue;
            this->keyboard_window_focus_ = !controller;
            this->controller_presented_ = controller;
            return true;
        }
        return false;
    }

    auto hud_runtime::PostNotification(notification_event event) -> void
    {
        this->notifications_.Center().Post(std::move(event), ::GetTickCount64());
    }

    auto hud_runtime::HandleOutgoingPacket(const uint16_t id, const uint8_t* data, const uint32_t size, const bool injected) -> void
    {
        if (data != nullptr) this->pet_source_.HandleOutgoingPacket(this->core_, id, {data, size}, ::GetTickCount64(), injected);
    }

    auto hud_runtime::HandlePacket(const uint16_t id, const uint8_t* data, const uint32_t size) -> bool
    {
        bool consumed{};
        const auto now = ::GetTickCount64();
        if (id == 0x000B && this->profile_tracking_) this->ObserveProfileCharacter("");
        if (id == 0x000A || id == 0x000B)
        {
            this->SuspendSatchelInput();
            this->ReleaseControllerFocus();
            this->treasure_.Close();
            this->target_.ClearCheckedLevels();
            this->minimap_source_.Clear();
            this->party_timing_source_.Clear();
        }
        if (data != nullptr)
        {
            const combat_action_packet actionPacket{{data, size}};
            if (id == 0x29) this->target_.ObserveCheck({data, size}, now);
            if (id == 0xA0) this->minimap_source_.HandlePartyPosition({data, size}, now);
            this->treasure_source_.HandlePacket(id, {data, size}, now);
            this->chat_.ObserveTellPacket(id, {data, size});
            if (id == 0x000A || id == 0x000B) this->chat_bubbles_.Clear();
            this->notification_source_.HandlePacket(this->core_, this->notifications_.Center(), id, {data, size}, now);
            this->experience_.HandlePacket(this->core_, id, {data, size}, now, &actionPacket);
            this->enemy_list_.HandlePacket(this->core_, id, {data, size}, now, &actionPacket);
            this->party_source_.HandlePacket(this->core_, id, {data, size}, now, &actionPacket);
            this->blue_magic_.HandlePacket(this->core_, id, {data, size}, now);
            this->phantom_roll_.HandlePacket(this->core_, id, {data, size}, now, &actionPacket);
            this->combat_source_.SetRules(this->combat_settings_.Rules());
        this->combat_source_.SetSongBonuses(this->combat_settings_.SongBonuses());
            this->combat_source_.HandlePacket(this->core_, id, {data, size}, now, &actionPacket);
            consumed = this->pet_source_.HandlePacket(this->core_, id, {data, size}, now, &actionPacket);
            this->skillchain_source_.SetRules(this->combat_settings_.Rules());
            if (this->magic_burst_.State().enabled || this->chains_.State().enabled || this->actionbars_.SkillchainPredictionsEnabled()) this->skillchain_source_.HandlePacket(this->core_, id, {data, size}, now, &actionPacket);
            else this->skillchain_source_.Clear();
            if (this->chains_.State().enabled)
            {
                if (id == 0x44) this->chains_source_.Update(this->core_, this->skillchain_source_, now);
                this->chains_source_.HandlePacket(id, {data, size});
            }
            if (this->timing_ready_) this->timing_source_.HandlePacket(this->core_, this->combat_source_, id, {data, size}, now, &actionPacket);
            if (this->timing_ready_ && id == 0x0028)
            {
                this->party_timing_source_.Update(this->party_source_.Members(), this->party_source_.Members()[0].id, &this->timing_source_, now);
                if (const auto& action = actionPacket.Action()) this->party_timing_source_.Observe(*action, now);
            }
            this->player_cast_source_.HandlePacket(this->core_, id, {data, size}, now, &actionPacket);
            if (id == 0x000A || id == 0x000B) { this->cast_cost_source_.Clear(); this->heal_prediction_source_.Clear(); }
            if (id == 0x000A || id == 0x000B) this->recast_source_.Clear();
            this->inventory_source_.HandlePacket(id, {data, size});
            this->satchel_source_.HandlePacket(id, {data, size});
            this->satchel_actions_.HandlePacket(id, {data, size});
            this->gil_source_.HandlePacket(id, {data, size});
            this->ready_check_.HandlePacket(this->core_, id, {data, size}, now);
            if (id == 0x000A || id == 0x000B) this->equipment_source_.Reset();
        }
        return consumed;
    }

    auto hud_runtime::HandleCommand(const char* command) -> bool
    {
        if (command != nullptr && this->HandleActionBarsCommand(command)) return true;
        if (command != nullptr && this->HandleSatchelCommand(command)) return true;
        if (command == nullptr)
            return false;
        if (::_stricmp(command, "timer") == 0 || ::_strnicmp(command, "timer ", 6) == 0)
        {
            const auto ok = this->recast_.TimerCommand(FromGameText(command + 5), ::GetTickCount64());
            const auto* notice = !ok ? i18n::Text("[XIUI+] Use /xiuiplus timer <seconds> <name>, timer stop <name> or timer clear.") :
                !this->recast_.State().enabled ? i18n::Text("[XIUI+] Enable Recast to see custom timers.") : nullptr;
            if (notice && this->core_ && this->core_->GetChatManager())
            {
                std::string encoded;
                this->core_->GetChatManager()->Write(1, false, ToGameText(notice, encoded) ? encoded.c_str() : notice);
            }
            return true;
        }
        if (::_stricmp(command, "mouse clear") == 0)
        {
            this->mouse_trace_.Clear();
            this->mouse_input_.ClearStats();
            this->mouse_capture_losses_ = 0;
            this->mouse_release_reason_ = "none";
            if (auto* chat = this->core_ != nullptr ? this->core_->GetChatManager() : nullptr)
                chat->Write(1, false, i18n::Text("[XIUI+] Mouse trace cleared. Try a plain click, then a Shift-click, then /xiuiplus mouse status."));
            return true;
        }
        if (::_stricmp(command, "mouse status") == 0)
        {
            auto* chat = this->core_ != nullptr ? this->core_->GetChatManager() : nullptr;
            if (chat == nullptr) return true;
            const auto version = ashita::HostVersion();
            if (version.Version != 0)
                chat->Writef(1, false, i18n::Text("[XIUI+] Ashita %u.%u.%u.%u; interface %.2f; XIUI+ SDK %.2f."),
                    unsigned(version.Major), unsigned(version.Minor), unsigned(version.Build), unsigned(version.Revision),
                    ashita::HostInterfaceVersion(), ASHITA_INTERFACE_VERSION);
            else chat->Writef(1, false, i18n::Text("[XIUI+] Host version exports unavailable; using plugin interface %.2f; XIUI+ SDK %.2f."),
                ashita::SelectedInterfaceVersion(), ASHITA_INTERFACE_VERSION);
            chat->Writef(1, false, i18n::Text("[XIUI+] Ashita module: %s; legacy SDK routing %u. Mouse events: plain %zu; Shift %zu."),
                ashita::HostModuleName().c_str(), unsigned(ashita::LegacyInterface()), this->mouse_trace_.counts[0], this->mouse_trace_.counts[1]);
            chat->Writef(1, false, i18n::Text("[XIUI+] Mouse: config %u; held %u; buttons 0x%X; capture %u; prior block %u; shared capture %u; prior shared block %u; events %zu."),
                unsigned(this->editing_), unsigned(this->mouse_down_), this->mouse_buttons_, unsigned(this->mouse_captured_),
                unsigned(this->previous_mouse_blocked_), unsigned(this->chat_mouse_block_saved_), unsigned(this->previous_chat_mouse_blocked_), this->mouse_trace_.total);
            const auto& stats = this->mouse_input_.Stats();
            const auto* properties = this->core_->GetProperties();
            const auto window = properties != nullptr ? properties->GetFinalFantasyHwnd() : nullptr;
            chat->Writef(1, false, i18n::Text("[XIUI+] Mouse gestures: last end %s; ignored poll releases %zu; recovered releases %zu; repeated presses %zu; move flags %u; swapped buttons %u; capture losses %zu; threads input %lu, frame %lu, window %lu."),
                this->mouse_release_reason_, stats.ignored_releases, stats.recovered_releases, stats.repeated_presses, unsigned(stats.move_flags),
                unsigned(::GetSystemMetrics(SM_SWAPBUTTON) != 0), this->mouse_capture_losses_, this->mouse_thread_, this->frame_thread_,
                window != nullptr ? ::GetWindowThreadProcessId(window, nullptr) : 0UL);
            for (size_t mode = 0; mode < this->mouse_trace_.events.size(); ++mode)
            {
                const auto& events = this->mouse_trace_.events[mode];
                const auto count = this->mouse_trace_.counts[mode];
                const auto first = count > events.size() ? count - events.size() : 0;
                for (auto index = first; index < count; ++index)
                {
                    const auto& trace = events[index % events.size()];
                    chat->Writef(1, false, i18n::Text("[XIUI+] Mouse #%zu: msg 0x%X; data 0x%X; keys 0x%X; poll 0x%X; pos %d,%d; Shift %u; blocked %u; owner %s; handled %u; config held %u -> %u."),
                        trace.sequence, trace.message, trace.data, trace.keys, trace.physical, trace.x, trace.y, unsigned(trace.shift), unsigned(trace.blocked), trace.owner,
                        unsigned(trace.consumed), unsigned(trace.config_down_before), unsigned(trace.config_down_after));
                }
            }
            return true;
        }
        if (::_stricmp(command, "setup") == 0)
        {
            this->BeginSetup();
            return true;
        }
        if (::_stricmp(command, "toggleui") == 0)
        {
            this->SetVisible(!this->visible_);
            return true;
        }
        if (::_stricmp(command, "startup") == 0)
        {
            if (this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
                for (size_t index = 0; index < this->startup_profile_.count; ++index)
                {
                    const auto& entry = this->startup_profile_.entries[index];
                    this->core_->GetChatManager()->Writef(1, false, "[XIUI+] Startup %s: %.2f ms.", entry.name, entry.milliseconds);
                }
            return true;
        }
        if (this->ControllerCommand(command)) return true;
        for (size_t preset = 0; preset < ui::hud_presets.size(); ++preset)
            if (::_stricmp(command, ui::hud_presets[preset].command) == 0)
            {
                if (!this->ApplyHudPreset(preset)) return false;
                if (this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
                    this->core_->GetChatManager()->Writef(1, false, "[XIUI+] %s full HUD preset applied.", ui::hud_presets[preset].name);
                return true;
            }
        if (::_stricmp(command, "party preset classic") == 0 || ::_stricmp(command, "party preset xiv") == 0)
        {
            const bool classic = ::_stricmp(command, "party preset classic") == 0;
            this->FinishScale(false); this->FinishControllerMove(false); this->FinishConfigInput(false);
            this->CloseChoiceInput(); this->CloseProfileControls();
            this->party_.ApplyPreset(classic ? 0 : 2);
            this->ResolveHudTransforms(this->hud_viewport_); this->SaveSettings();
            if (this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
                this->core_->GetChatManager()->Writef(1, false, "[XIUI+] %s Party preset applied; other modules kept.", classic ? "Classic" : "XIV");
            return true;
        }
        const char* message{};
        if (::_stricmp(command,"rings status")==0)
        {
            if (this->core_ && this->core_->GetChatManager())
                this->core_->GetChatManager()->Writef(1,false,"[XIUI+] %s",this->target_rings_.Status().c_str());
            return true;
        }
        if (::_stricmp(command, "casting") == 0 || ::_stricmp(command, "castbar") == 0 || ::_stricmp(command, "castcost") == 0 || ::_stricmp(command, "recast") == 0)
        {
            this->config_.module = ::_stricmp(command, "recast") == 0 ? static_cast<hud_module*>(&this->recast_) :
                ::_stricmp(command, "castcost") == 0 ? static_cast<hud_module*>(&this->cast_cost_) : &this->cast_bar_;
            this->config_.group = module_option_group::general;
            this->config_.section = 0;
            this->config_.active_color = nullptr; this->config_.scroll = 0;
            this->SetVisible(true); this->SetEditing(true);
            return true;
        }
        else if (::_stricmp(command, "fonts status") == 0)
        {
            if (this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
                this->core_->GetChatManager()->Writef(1, false, "[XIUI+] Fonts: Bahnschrift %s; Segoe UI %s; Tahoma %s; Grammara %s.",
                    this->design_system_.FontAvailable(0) ? "ready" : "unavailable", this->design_system_.FontAvailable(1) ? "ready" : "unavailable",
                    this->design_system_.FontAvailable(2) ? "ready" : "unavailable", this->design_system_.FontAvailable(3) ? "ready" : "unavailable");
            if (this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
            {
                const auto& global = this->general_.GlobalTextStyle();
                const auto& face = ui::FontEntry(global.font);
                this->core_->GetChatManager()->Writef(1, false, "[XIUI+] Font list: %d entries (%d after the XIUI+ faces). Global text: %s (%s), weight %s, italic %s.",
                    ui::FontCount(), ui::FontCount() - ui::builtin_font_count, face.label.c_str(), this->design_system_.FontAvailable(global.font) ? "ready" : "unavailable",
                    ui::text_weight_names[std::clamp(global.weight_choice, 0, 2)], global.italic ? "on" : "off");
            }
            return true;
        }
        else if (::_stricmp(command, "recast status") == 0)
        {
            if (this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
            {
                this->core_->GetChatManager()->Writef(1, false, "[XIUI+] Recast: source %s; %zu tracked cooldowns; icons %s; module %s.",
                    this->recast_source_.Available() ? "native" : "unavailable", this->recast_source_.Entries().size(),
                    this->game_icons_.RecastAtlas() != nullptr ? "embedded" : "unavailable", this->recast_.State().enabled ? "enabled" : "disabled");
                const auto now = ::GetTickCount64();
                for (const auto& entry : this->recast_source_.Entries())
                {
                    std::string name;
                    if (!ToGameText(entry.name, name)) name = entry.name;
                    this->core_->GetChatManager()->Writef(1, false, "[XIUI+] Recast: %s %u \"%s\" %.1fs.",
                        entry.kind == recast_kind::spell ? "spell" : "ability", entry.id, name.c_str(), entry.Remaining(now));
                }
            }
            return true;
        }
        else if (::_stricmp(command, "castbar status") == 0 || ::_stricmp(command, "castcost status") == 0)
        {
            if (this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
            {
                if (::_stricmp(command, "castbar status") == 0)
                    this->core_->GetChatManager()->Writef(1, false, "[XIUI+] Cast Bar: source %s; %s; progress %.0f%%; module %s.",
                        this->player_cast_source_.Available() ? "native" : "unavailable", this->player_cast_source_.State().Active() ? this->player_cast_source_.State().name.c_str() : "idle",
                        this->player_cast_source_.State().progress * 100, this->cast_bar_.State().enabled ? "enabled" : "disabled");
                else
                    this->core_->GetChatManager()->Writef(1, false, "[XIUI+] Cast Cost: native menu support 0x%X (spell=1, ability=2, mount=4); selected %s; module %s.",
                        this->cast_cost_source_.AvailableMask(), this->cast_cost_source_.State().Valid() ? this->cast_cost_source_.State().name.c_str() : "none",
                        this->cast_cost_.State().enabled ? "enabled" : "disabled");
            }
            return true;
        }
        else if (::_stricmp(command, "timing status") == 0)
        {
            const auto timer = this->timing_source_.Player(::GetTickCount64() / 1000.0);
            const auto recovery = this->timing_source_.Recovery().Predict(::GetTickCount64() / 1000.0);
            if (this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
                this->core_->GetChatManager()->Writef(1, false, "[XIUI+] Timing: attack %s, ~%.2fs interval (%s); resting %s; enemy clocks %zu.",
                    timer.active ? "active" : "idle", timer.interval, timer.learned ? "observed" : "modeled", recovery.active ? "active" : "idle", this->timing_source_.Count());
            return true;
        }
        else if (::_stricmp(command, "readycheck") == 0)
        {
            this->config_.module = &this->ready_check_;
            this->config_.group = module_option_group::general;
            this->config_.section = 0;
            this->config_.active_color = nullptr; this->config_.scroll = 0;
            this->SetVisible(true); this->SetEditing(true);
            return true;
        }
        else if (::_strnicmp(command, "readycheck ", 11) == 0)
        {
            std::string action{command + 11};
            std::transform(action.begin(), action.end(), action.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            this->ready_check_.HandleCommand(this->core_, action);
            if (action.starts_with("volume ")) this->SaveSettings();
            return true;
        }
        else if (::_stricmp(command, "save sync") == 0)
        {
            this->FinishInteraction();
            try
            {
                this->FlushSettings();
                char text[112]{};
                std::snprintf(text, sizeof(text), "[XIUI+] Current settings saved (capture %.1f ms, %u file lookups).", this->save_capture_ms_, this->save_file_lookups_);
                message = text;
            }
            catch (const std::exception&) { message = "[XIUI+] Settings save failed; pending settings were retained."; }
        }
        else if (::_stricmp(command, "save") == 0)
        {
            this->FinishInteraction();
            this->SaveSettings();
            message = "[XIUI+] Current settings queued for saving.";
        }
        else if (::_stricmp(command, "layout defaults") == 0)
        {
            if (this->default_settings_text_.empty()) return false;
            this->FinishInteraction();
            auto snapshot = this->CaptureSettings();
            RestoreDefaultLayoutPositions(snapshot, settings_store::FromIniText(this->default_settings_text_));
            this->LoadSettings(snapshot);
            this->SaveSettings();
            message = "[XIUI+] Default positions fitted to the game window. Appearance and actions preserved.";
        }
        else if (::_stricmp(command, "general") == 0 || ::_stricmp(command, "theme") == 0)
        {
            this->config_.module = &this->general_;
            this->config_.group = module_option_group::appearance;
            this->config_.section = 0;
            this->config_.active_color = nullptr; this->config_.scroll = 0;
            this->SetVisible(true); this->SetEditing(true);
            return true;
        }
        else if (::_stricmp(command, "theme xiv1") == 0 || ::_stricmp(command, "theme xi") == 0 || ::_stricmp(command, "theme native") == 0)
        {
            const bool xiv1 = ::_stricmp(command, "theme xiv1") == 0;
            this->general_.SetAppearanceTheme(xiv1 ? ui::xiv1_appearance : ui::native_appearance);
            this->SaveSettings();
            message = xiv1 ? "[XIUI+] XIV 1.0 Theme enabled." : "[XIUI+] XI Theme enabled.";
        }
        else if (::_strnicmp(command, "theme ", 6) == 0 && command[6] >= '1' && command[6] <= '8' && command[7] == '\0')
        {
            this->general_.UpdateWindowType(this->window_config_.Type());
            if (!this->general_.RequestWindowType(command[6] - '1')) message = "[XIUI+] Client Window Type control is unavailable.";
            else { this->SaveSettings(); return true; }
        }
        else if (::_stricmp(command, "party") == 0 || ::_stricmp(command, "alliance1") == 0 || ::_stricmp(command, "alliance2") == 0)
        {
            this->config_.module = ::_stricmp(command, "party") == 0 ? &this->party_ : ::_stricmp(command, "alliance1") == 0 ? &this->alliance_first_ : &this->alliance_second_;
            this->config_.group = module_option_group::general;
            this->config_.section = 0;
            this->config_.active_color = nullptr; this->config_.scroll = 0;
            this->SetVisible(true); this->SetEditing(true);
            return true;
        }
        else if (::_stricmp(command, "party layout") == 0 || ::_stricmp(command, "party compact") == 0)
        {
            if (::_stricmp(command, "party compact") == 0)
            {
                this->party_.UseCompactLayout();
                this->SaveSettings();
            }
            const auto report = this->party_.DescribeLayout();
            if (this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
                this->core_->GetChatManager()->Write(1, false, report.c_str());
            return true;
        }
        else if (::_stricmp(command, "party status") == 0)
        {
            if (this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
                this->core_->GetChatManager()->Writef(1, false, "[XIUI+] Party: %zu/6; alliance: %zu/6, %zu/6; source %s; XIVParty icons %s; module %s.",
                    this->party_source_.Count(0), this->party_source_.Count(1), this->party_source_.Count(2), this->party_source_.Available() ? "live" : "unavailable",
                    this->game_icons_.JobAtlas() != nullptr ? "loaded" : "unavailable", this->party_.State().enabled ? "enabled" : "disabled");
            return true;
        }
        else if (::_stricmp(command, "treasure") == 0 || ::_stricmp(command, "pool") == 0)
        { this->treasure_.Open(); this->SetVisible(true); return true; }
        else if (::_stricmp(command, "treasure settings") == 0)
        { this->SelectConfigModule(&this->treasure_); this->SetVisible(true); this->SetEditing(true); return true; }
        else if (::_stricmp(command, "treasure status") == 0)
        {
            if (this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
                this->core_->GetChatManager()->Writef(1, false, "[XIUI+] Treasure Pool: %s; %zu items. Rewards use Notifications.", this->treasure_source_.Ready() ? "ready" : "loading", this->treasure_source_.Count());
            return true;
        }
        else if (::_stricmp(command, "treasure lotall") == 0 || ::_stricmp(command, "treasure passall") == 0)
        {
            if (this->TreasureInputAvailable())
                this->treasure_.Batch(::_stricmp(command, "treasure passall") == 0);
            return true;
        }
        else if (::_stricmp(command, "rules phoenix") == 0 || ::_stricmp(command, "rules retail") == 0 || ::_stricmp(command, "rules horizon") == 0)
        {
            const auto rules = ::_stricmp(command, "rules phoenix") == 0 ? server_rules::phoenix :
                ::_stricmp(command, "rules horizon") == 0 ? server_rules::horizon : server_rules::retail;
            this->combat_settings_.SetRules(rules);
            this->skillchain_source_.Clear();
            this->chains_source_.Clear();
            this->combat_source_.Clear();
            this->SaveSettings();
            if (this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
                this->core_->GetChatManager()->Writef(1, false, "[XIUI+] Combat rules: %s.", ServerRulesName(this->combat_settings_.Rules()));
            return true;
        }
        else if (::_stricmp(command, "chains status") == 0)
        {
            const auto* window = this->skillchain_source_.Current(::GetTickCount64());
            if (this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
                this->core_->GetChatManager()->Writef(1, false, "[XIUI+] Chains: %s; %s rules; %zu available actions; selected %u; window %s.",
                    this->chains_.State().enabled ? "enabled" : "disabled", ServerRulesName(this->combat_settings_.Rules()),
                    this->chains_source_.Actions().size(), this->skillchain_source_.Target(), window != nullptr ? "active" : "none");
            std::string pets;
            for (const auto& action : this->chains_source_.Actions())
                if (action.group == chains_group::pet) pets += (pets.empty() ? "" : ", ") + action.name + (action.ready ? "" : " (inactive)");
            if (!pets.empty() && this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
                this->core_->GetChatManager()->Writef(1, false, "[XIUI+] Chains pet actions: %s.", pets.c_str());
            return true;
        }
        else if (::_stricmp(command, "phantomroll status") == 0 || ::_stricmp(command, "rolls status") == 0)
        {
            if (auto* chat = this->core_ != nullptr ? this->core_->GetChatManager() : nullptr)
            {
                const auto lines = this->phantom_roll_.StatusLines();
                chat->Writef(1, false, "[XIUI+] Phantom Roll: %s rules; %zu tracked rolls; module %s.", ServerRulesName(this->combat_settings_.Rules()),
                    lines.size(), this->phantom_roll_.State().enabled ? "enabled" : "disabled");
                for (const auto& line : lines) chat->Writef(1, false, "[XIUI+] Phantom Roll: %s.", line.c_str());
            }
            return true;
        }
        else if (::_stricmp(command, "chains") == 0)
        {
            this->SelectConfigModule(&this->chains_);
            this->SetVisible(true); this->SetEditing(true); return true;
        }
        else if (::_stricmp(command, "skillchain status") == 0 || ::_stricmp(command, "magicburst status") == 0)
        {
            const auto* window = this->skillchain_source_.Current(::GetTickCount64());
            if (this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
                this->core_->GetChatManager()->Writef(1, false, "[XIUI+] Skillchains: %s rules; %zu tracked targets; selected %u; chain %s; HUD %s; predictions %s.",
                    ServerRulesName(this->combat_settings_.Rules()), this->skillchain_source_.Count(), this->skillchain_source_.Target(),
                    window != nullptr && window->chain != skillchain_property::none ? SkillchainName(window->chain) : "none",
                    this->magic_burst_.State().enabled ? "enabled" : "disabled", this->actionbars_.SkillchainPredictionsEnabled() ? "enabled" : "disabled");
            return true;
        }
        else if (::_stricmp(command, "skillchain") == 0 || ::_stricmp(command, "magicburst") == 0)
        {
            if (::_stricmp(command, "skillchain") == 0)
            {
                this->SelectConfigModule(&this->actionbars_);
                const auto sections = this->actionbars_.ConfigSections();
                const auto found = std::find_if(sections.begin(), sections.end(), [](const auto& section) { return section.Id() == "skillchains"; });
                if (found != sections.end()) this->config_.section = static_cast<size_t>(found - sections.begin());
            }
            else this->SelectConfigModule(&this->magic_burst_);
            this->SetVisible(true); this->SetEditing(true); return true;
        }
        else if (::_stricmp(command, "minimap status") == 0)
        {
            const auto& state = this->minimap_source_.State();
            if (this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
                this->core_->GetChatManager()->Writef(1, false, "[XIUI+] Minimap: native table %s; zone %u, floor %d; alignment %s; UV %.4f, %.4f; %zu markers; %zu bundled map records; artwork %s.",
                    this->minimap_source_.Available() ? "available" : "unavailable", state.zone, state.floor, state.available ? "available" : "unavailable",
                    state.player.x, state.player.y, state.markers.size(), this->minimap_maps_.Count(), this->minimap_maps_.SourceName());
            return true;
        }
        else if (::_stricmp(command, "zonename preview") == 0)
        {
            this->zone_name_.Replay();
            return true;
        }
        else if (::_stricmp(command, "zonename") == 0)
        {
            this->SetVisible(true); this->SetEditing(true);
            this->SelectConfigModule(&this->zone_name_);
            return true;
        }
        else if (::_stricmp(command, "minimap") == 0 || ::_stricmp(command, "player") == 0)
        {
            // Opening Configuration clears the selected-module preview, so select afterwards.
            this->SetVisible(true); this->SetEditing(true);
            this->SelectConfigModule(::_stricmp(command, "player") == 0 ? static_cast<hud_module*>(&this->player_) : &this->minimap_);
            return true;
        }
        else if (::_stricmp(command, "commands") == 0 || ::_stricmp(command, "menu") == 0 || ::_stricmp(command, "compass") == 0 || ::_stricmp(command, "world") == 0 || ::_stricmp(command, "weather") == 0 || ::_stricmp(command, "clock") == 0)
        {
            this->config_.module = ::_stricmp(command, "commands") == 0 || ::_stricmp(command, "menu") == 0 ? static_cast<hud_module*>(&this->commands_) :
                ::_stricmp(command, "compass") == 0 ? static_cast<hud_module*>(&this->compass_) : &this->world_info_;
            this->config_.group = module_option_group::general;
            this->config_.active_color = nullptr;
            this->config_.scroll = 0;
            this->SetVisible(true); this->SetEditing(true);
            return true;
        }
        else if (::_stricmp(command, "commands status") == 0 || ::_stricmp(command, "theme status") == 0)
        {
            if (this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
                this->core_->GetChatManager()->Writef(1, false, "[XIUI+] Window / bar theme: %s.", ui::appearance_themes[this->general_.AppearanceTheme()]);
            const auto& state = this->native_ui_;
            if (this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
                this->core_->GetChatManager()->Writef(1, false, i18n::Text("[XIUI+] Native UI: Window Type %u (%s); native menu %s; %zu custom positions; movement %s; themed bars %s."),
                    state.window_type + 1, i18n::Text(state.window_type_available ? "Following game" : "Unavailable"), i18n::Text(state.menu_visible ? "Open" : "Closed"),
                    std::count_if(this->native_windows_.begin(), this->native_windows_.end(), [](const auto& window) { return window.Placement().enabled; }),
                    i18n::Text(state.menu_available ? "Available" : "Unavailable"),
                    i18n::Text(this->native_assets_.MeterSkin() && this->container_renderer_.MeterBackground().texture != nullptr ? "Available" : "Unavailable"));
            if (::_stricmp(command, "commands status") == 0 && this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
                for (size_t index = 0; index < this->native_windows_.size(); ++index)
                {
                    const auto& window = this->native_windows_[index];
                    if (!state.windows[index].live && !window.PositionKnown()) continue;
                    const auto& bounds = window.State().bounds;
                    const char* source = window.Placement().enabled ? "custom" : state.windows[index].live ? "native" : window.HasGeometry() ? "captured" : "not open";
                    this->core_->GetChatManager()->Writef(1, false, "[XIUI+] Native %s: %.0f,%.0f %.0fx%.0f (%s).",
                        window.DisplayName(), bounds.x, bounds.y, bounds.width, bounds.height, source);
                }
            return true;
        }
        else if (::_stricmp(command, "world status") == 0 || ::_stricmp(command, "compass status") == 0)
        {
            const auto& state = this->world_source_.State();
            if (this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
                this->core_->GetChatManager()->Writef(1, false, "[XIUI+] Time %s %02u:%02u; weather %s; heading %s %.0f; %zu markers; native assets %s; compass camera %s.",
                    state.time_valid ? "available" : "unavailable", state.time.hour, state.time.minute,
                    state.weather_valid ? weather_names[state.weather] : "unavailable", state.heading_valid ? HeadingName(state.heading) : "unavailable", HeadingDegrees(state.heading),
                    state.markers.size(), this->native_assets_.CompassAvailable() ? "available" : "unavailable", state.compass_rotation_valid ? "available" : "unavailable");
            return true;
        }
        else if (::_stricmp(command, "statuses") == 0 || ::_stricmp(command, "effects") == 0 ||
            ::_stricmp(command, "buffs") == 0 || ::_stricmp(command, "debuffs") == 0)
        {
            this->config_.module = ::_stricmp(command, "debuffs") == 0 ? &this->debuffs_ : &this->buffs_;
            this->config_.section = 0;
            this->config_.scroll = 0;
            this->config_.group = module_option_group::general;
            this->config_.active_color = nullptr;
            this->SetVisible(true);
            this->SetEditing(true);
            return true;
        }
        else if (::_stricmp(command, "chat") == 0)
        {
            this->config_.module = &this->chat_;
            this->config_.group = module_option_group::general;
            this->config_.active_color = nullptr;
            this->config_.scroll = 0;
            this->SetVisible(true);
            this->SetEditing(true);
            return true;
        }
        else if (::_stricmp(command, "chat status") == 0)
        {
            const auto window1 = this->window_config_.ChatFilterValue(185);
            const auto window2 = this->window_config_.ChatFilterValue(187);
            if (this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
            {
                this->core_->GetChatManager()->Writef(1, false, "[XIUI+] Chat: %s; %s; capture %s; %zu messages; game palette %s; tabs %s; second window %s (%s); native filters %s; Window 1 emotes %s.",
                    this->chat_.State().enabled ? "enabled" : "disabled", this->chat_.ViewName(), this->chat_capture_available_ ? "available" : "unavailable", this->chat_.Count(),
                    this->chat_palette_available_ ? "available" : "unavailable", this->chat_.TabsVisible() ? "shown" : "hidden",
                    this->chat_second_.State().enabled ? "enabled" : "disabled", this->chat_second_.ViewName(),
                    this->chat_filters_.Option(1).available ? "ready" : "unavailable", !window1 ? "unavailable" : (*window1 & 0x80) != 0 ? "shown" : "hidden");
                const auto enabled = [](const std::optional<uint32_t> window, const unsigned bit) {
                    return !window ? "unknown" : (*window & (1u << bit)) != 0 ? "on" : "off";
                };
                const auto ls1 = this->chat_.LastLinkshellRoute(false), ls2 = this->chat_.LastLinkshellRoute(true);
                const auto layout = this->chat_.WindowLayout();
                const auto count = this->window_config_.ChatWindowCount();
                this->core_->GetChatManager()->Writef(1, false, "[XIUI+] Native windows %s, layout %s, second log %s.",
                    !count ? "unknown" : *count == 2 ? "two" : "one",
                    !layout ? "custom" : *layout == chat_window_layout::combined ? "combined" : "follow game",
                    this->chat_second_.WindowVisible() ? "active" : "inactive");
                this->core_->GetChatManager()->Writef(1, false, "[XIUI+] LS1/LS2: Window 1 %s/%s, Window 2 %s/%s. Native %u/%u, XIUI+ %u/%u (0 unseen, 1 first, 2 second, 3 both).",
                    enabled(window1, 3), enabled(window1, 4), enabled(window2, 3), enabled(window2, 4),
                    ls1.admitted, ls2.admitted, ls1.displayed, ls2.displayed);
            }
            return true;
        }
        else if (::_strnicmp(command, "exp ", 4) == 0)
        {
            if (!this->experience_.HandleCommand(this->core_, command + 4)) return false;
            this->SaveSettings();
            return true;
        }
        else if (::_stricmp(command, "exp") == 0 || ::_stricmp(command, "experience") == 0 || ::_stricmp(command, "notifications") == 0)
        {
            this->config_.module = ::_stricmp(command, "notifications") == 0 ? static_cast<hud_module*>(&this->notifications_) : &this->experience_;
            this->config_.section = 0;
            this->config_.group = module_option_group::general;
            this->config_.scroll = 0;
            this->config_.active_color = nullptr;
            this->config_.active_slider = nullptr;
            this->SetVisible(true);
            this->SetEditing(true);
            return true;
        }
        else if (::_stricmp(command, "equipment status") == 0)
        {
            auto* chat = this->core_ != nullptr ? this->core_->GetChatManager() : nullptr;
            if (chat == nullptr) return true;
            size_t equipped{}, loaded{};
            const equipped_item* missing{};
            for (const auto& item : this->equipment_source_.Items())
            {
                if (item.id == 0) continue;
                ++equipped;
                if (this->game_icons_.Item(item.id) != nullptr) ++loaded;
                else if (missing == nullptr) missing = &item;
            }
            chat->Writef(1, false, i18n::Text("[XIUI+] Equipment: %zu equipped items; %zu icons loaded."), equipped, loaded);
            if (missing == nullptr) return true;
            auto* resources = this->core_->GetResourceManager();
            const auto* resource = resources != nullptr ? resources->GetItemById(missing->id) : nullptr;
            if (resource == nullptr)
            {
                chat->Writef(1, false, i18n::Text("[XIUI+] Item %u has no Ashita resource data."), unsigned(missing->id));
                return true;
            }
            // Leading bytes identify the bitmap layout this Ashita build provides.
            char header[16 * 3 + 1]{};
            for (size_t i = 0; i < 16; ++i) std::snprintf(header + i * 3, 4, "%02X ", resource->Bitmap[i]);
            header[sizeof(header) - 2] = '\0';
            chat->Writef(1, false, i18n::Text("[XIUI+] Item %u icon unavailable; image size %u; bitmap starts %s."),
                unsigned(missing->id), unsigned(resource->ImageSize), header);
            return true;
        }
        else if (::_stricmp(command, "gil") == 0 || ::_stricmp(command, "equipment") == 0 || ::_stricmp(command, "gear") == 0 || ::_stricmp(command, "extras") == 0)
        {
            this->config_.module = ::_stricmp(command, "gil") == 0 ? static_cast<hud_module*>(&this->gil_) :
                ::_stricmp(command, "extras") == 0 ? static_cast<hud_module*>(&this->compass_) : &this->equipment_;
            this->config_.section = 0;
            this->config_.group = module_option_group::general;
            this->config_.scroll = 0;
            this->config_.active_color = nullptr;
            this->config_.active_slider = nullptr;
            this->SetVisible(true);
            this->SetEditing(true);
            return true;
        }
        else if (::_stricmp(command, "sounds status") == 0)
        {
            if (this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
                this->core_->GetChatManager()->Writef(1, false, "[XIUI+] Native UI sounds: %s.", this->ui_sounds_.Available() ? "ready" : "unavailable on this client");
            return true;
        }
        else if (::_stricmp(command, "features status") == 0)
        {
            const auto& progress = this->experience_.Progression();
            if (this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
                this->core_->GetChatManager()->Writef(1, false, "[XIUI+] Existing modules: progression %s %u/%u; combat records %zu; notifications %zu; party/enemy click targeting active outside edit mode.",
                    progress.Label(), progress.current, progress.needed, this->combat_source_.Count(), this->notifications_.Center().Entries().size());
            return true;
        }
        else if (::_stricmp(command, "party copy-alliance") == 0)
        {
            this->alliance_first_.CopyPreferences(this->party_);
            this->alliance_second_.CopyPreferences(this->party_);
            this->SaveSettings();
            if (this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
                this->core_->GetChatManager()->Writef(1, false, "[XIUI+] Copied current Party settings to Alliance 1 and Alliance 2; positions and visibility preserved.");
            return true;
        }
        else if (::_stricmp(command, "gil reset") == 0 || ::_stricmp(command, "gil status") == 0)
        {
            if (::_stricmp(command, "gil reset") == 0) { this->gil_source_.ResetSession(::GetTickCount64()); this->SaveSettings(); }
            const auto& session = this->gil_source_.Session();
            if (this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
                this->core_->GetChatManager()->Writef(1, false, "[XIUI+] Gil: %u; session %s; rate %s/hr; source %s; DAT icon %s.", session.balance,
                    FormatGil(session.Net(), true).c_str(), FormatGil(session.PerHour(::GetTickCount64()), true).c_str(),
                    session.ready ? "ready" : "loading", this->game_icons_.Item(65535) != nullptr ? "ready" : "unavailable");
            return true;
        }
        else if (::_stricmp(command, "equipment status") == 0)
        {
            size_t equipped{}, ready{};
            for (const auto& item : this->equipment_source_.Items()) { equipped += item.id != 0; ready += item.ready; }
            if (this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
                this->core_->GetChatManager()->Writef(1, false, "[XIUI+] Equipment: %zu/16 equipped; %zu slots ready; source %s; module %s.",
                    equipped, ready, this->equipment_source_.Available() ? "live" : "unavailable", this->equipment_.State().enabled ? "enabled" : "disabled");
            return true;
        }
        else if (::_stricmp(command, "inventory") == 0)
        {
            this->config_.module = &this->inventory_[0];
            this->config_.section = 0;
            this->config_.group = module_option_group::general;
            this->config_.scroll = 0;
            this->config_.active_color = nullptr;
            this->config_.active_slider = nullptr;
            this->SetVisible(true);
            this->SetEditing(true);
            return true;
        }
        else if (::_stricmp(command, "inventory status") == 0)
        {
            if (this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
                for (const auto& inventory : this->inventory_)
                    this->core_->GetChatManager()->Writef(1, false, "[XIUI+] %s.", inventory.Describe().c_str());
            return true;
        }
        else if (::_stricmp(command, "chat recover") == 0)
        {
            const bool recovered = this->chat_input_.Recover(this->core_ != nullptr ? this->core_->GetChatManager() : nullptr);
            if (recovered) this->ReleaseChatInput();
            if (this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
                this->core_->GetChatManager()->Write(1, false, recovered ? "[XIUI+] Native input restored after the tell handoff." : "[XIUI+] Native input does not need this recovery.");
            return true;
        }
        else if (::_stricmp(command, "chat input") == 0)
        {
            if (this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
            {
                const auto* input = this->core_->GetInputManager();
                const auto* keyboard = input != nullptr ? input->GetKeyboard() : nullptr;
                const auto* memory = this->core_->GetMemoryManager();
                const auto target = memory != nullptr ? xiui::ashita::View(memory->GetTarget()) : nullptr;
                const auto layout = this->window_config_.KeyboardLayout();
                const char* layoutName = !layout ? "unavailable" : *layout == native_keyboard_layout::full ? "Full" :
                    *layout == native_keyboard_layout::compact1 ? "Compact 1" : "Compact 2";
                this->core_->GetChatManager()->Writef(1, false, "[XIUI+] Chat input: reply lookup %s; native chat handoff %s; native input status %u; editor %s; keyboard %s; layout %s; destination %s.",
                    this->chat_input_.ReplyAvailable() ? "available" : "unavailable", this->chat_input_.HandoffAvailable() ? "available" : "unavailable",
                    this->core_->GetChatManager()->IsInputOpen(), this->ChatFocused() ? "focused" : "idle",
                    keyboard != nullptr && keyboard->GetBlockInput() ? "blocked" : "available", layoutName, this->chat_.SendChannelLabel().c_str());
                const auto nativeMode = DescribeChatDestination(this->chat_input_.SendPrefix().value_or("")).mode;
                this->core_->GetChatManager()->Writef(1, false, "[XIUI+] Channel setting: %s; native mode %u; native picker %s; XIUI+ picker %s; waiting for Enter release %s.",
                    this->chat_.FollowsGameChannel() ? "Game" : "XIUI+ override", nativeMode,
                    this->visibility_context_.window_focus == native_window_focus::chatmode ? "open" : "closed",
                    this->chat_.ChannelPickerOpen() ? "open" : "closed", this->chat_activation_enter_down_ ? "yes" : "no");
                this->core_->GetChatManager()->Writef(1, false, "[XIUI+] Chat routing: replacement %s; native menu %s; subtarget %u; action target %u; target menu %u; action type %u; action ID %u.",
                    this->chat_capture_available_ && (this->game_hud_.HiddenMask() & NativeHudBit(native_hud_element::chat1)) != 0 ? "enabled" : "disabled",
                    this->native_ui_.menu_visible ? "visible" : "hidden", target != nullptr ? target->GetIsSubTargetActive() : 0,
                    target != nullptr ? target->GetActionTargetActive() : 0, target != nullptr ? target->GetIsMenuOpen() : 0,
                    target != nullptr ? target->GetActionType() : 0, target != nullptr ? target->GetActionId() : 0);
                if (this->native_input_exposed_status_ != 0)
                    this->core_->GetChatManager()->Writef(1, false, "[XIUI+] Native input shown: %s; last unadopted editor status 0x%02X, state %s.",
                        this->native_input_exposed_ ? "now" : "earlier", this->native_input_exposed_status_,
                        this->native_input_exposed_state_ ? std::to_string(*this->native_input_exposed_state_).c_str() : "unreadable");
            }
            return true;
        }
        else if (::_stricmp(command, "chat colors") == 0)
        {
            const auto report = this->chat_.DescribeColors(this->chat_colors_);
            if (this->core_ != nullptr && this->core_->GetChatManager() != nullptr) this->core_->GetChatManager()->Write(1, false, report.c_str());
            return true;
        }
        else if (::_stricmp(command, "chat clear") == 0) { this->chat_.Clear(); return true; }
        // Development: scroll the compact log by rows (positive is older), as the mouse wheel does.
        else if (::_strnicmp(command, "chat scroll ", 12) == 0) { this->chat_.ScrollBy(std::atoi(command + 12)); return true; }
        else if (::_strnicmp(command, "chat timestamps", 15) == 0 && (command[15] == '\0' || command[15] == ' '))
        {
            static constexpr const char* names[]{"follow", "off", "hhmm", "seconds"};
            static constexpr const char* labels[]{"Follow game", "Off", "HH:MM", "HH:MM:SS"};
            auto* chat = this->core_ != nullptr ? this->core_->GetChatManager() : nullptr;
            if (command[15] == ' ')
            {
                const auto found = std::find_if(std::begin(names), std::end(names), [value = command + 16](const char* name) { return ::_stricmp(name, value) == 0; });
                if (found == std::end(names))
                {
                    if (chat != nullptr) chat->Write(1, false, i18n::Text("[XIUI+] Usage: /xiuiplus chat timestamps follow|off|hhmm|seconds"));
                    return true;
                }
                this->chat_.SetTimestampDisplay(static_cast<int>(found - std::begin(names)));
                this->SaveSettings();
            }
            if (chat != nullptr) chat->Writef(1, false, i18n::Text("[XIUI+] Chat timestamps: %s."), i18n::Text(labels[this->chat_.TimestampDisplay()]));
            return true;
        }
        else if (::_strnicmp(command, "chat complete ", 14) == 0)
        {
            const auto report = this->chat_.DescribeCompletions(this->core_, command + 14);
            if (this->core_ != nullptr && this->core_->GetChatManager() != nullptr) this->core_->GetChatManager()->Write(1, false, report.c_str());
            return true;
        }
        else if (::_stricmp(command, "chat show") == 0 || ::_stricmp(command, "chat hide") == 0)
        {
            this->chat_.State().enabled = ::_stricmp(command, "chat show") == 0;
            if (!this->chat_.State().enabled) this->ReleaseChatInput();
            this->SaveSettings();
            return true;
        }
        else if (::_stricmp(command, "enemylist") == 0)
        {
            this->config_.module = &this->enemy_list_;
            this->config_.group = module_option_group::general;
            this->config_.active_color = nullptr;
            this->config_.scroll = 0;
            this->SetVisible(true);
            this->SetEditing(true);
            return true;
        }
        else if (::_stricmp(command, "enemylist status") == 0)
        {
            if (this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
            {
                char text[128]{};
                std::snprintf(text, sizeof(text), "[XIUI+] Enemy list: %zu tracked; %s.", this->enemy_list_.Count(), this->enemy_list_.State().enabled ? "enabled" : "disabled");
                this->core_->GetChatManager()->Write(1, false, text);
            }
            return true;
        }
        else if (::_stricmp(command, "nativeui reset") == 0)
        {
            this->ActivateConfigAction(this->game_hud_, game_hud_module::reset_positions_option);
            message = i18n::Text("[XIUI+] All native window positions reset. Visibility choices kept.");
        }
        else if (::_strnicmp(command, "nativeui move ", 14) == 0 || ::_strnicmp(command, "nativeui restore ", 17) == 0)
        {
            // Development: place or restore one native window by its settings key, e.g. "nativeui move window.iuse 600 300".
            const bool move = ::_strnicmp(command, "nativeui move ", 14) == 0;
            std::istringstream args{command + (move ? 14 : 17)};
            std::string key; float x{}, y{};
            args >> key >> x >> y;
            for (auto& window : this->native_windows_)
            {
                if (::_stricmp(window.Id() + 7, key.c_str()) != 0) continue;
                if (move) { window.State().bounds.x = x; window.State().bounds.y = y; window.OnPositionChanged(); }
                else window.OnContentOptionChanged(4);
                this->SaveSettings();
                break;
            }
            return true;
        }
        else if (::_stricmp(command, "nativeui") == 0 || ::_stricmp(command, "nativeui edit") == 0)
        {
            this->SetVisible(true); this->SetEditing(true); this->SetBasicSettings(false, false);
            this->SelectConfigModule(&this->game_hud_);
            if (::_stricmp(command, "nativeui edit") == 0) this->SetNativeEditMode(true);
            return true;
        }
        else if (::_strnicmp(command, "gamehud", 7) == 0 && (command[7] == '\0' || command[7] == ' '))
        {
            std::istringstream args{command + 7};
            std::string action, key;
            args >> action >> key;
            if (action.empty())
            {
                this->SelectConfigModule(&this->game_hud_);
                this->SetVisible(true);
                this->SetEditing(true);
                return true;
            }
            if (action == "show" && key == "all")
                this->game_hud_.ShowAll();
            else if (action == "hide" && key == "all")
                this->game_hud_.HideAll();
            else if ((action != "show" && action != "hide") || !this->game_hud_.SetShown(key, action == "show"))
                message = "[XIUI+] Use /xiuiplus gamehud or gamehud show|hide <element|all>.";
            if (message == nullptr)
            {
                this->SaveSettings();
                message = "[XIUI+] Native menu visibility updated.";
            }
        }
        else if (::_stricmp(command, "notify test") == 0)
        {
            this->notifications_.Demo(::GetTickCount64());
            message = "[XIUI+] Notification samples queued (XP, item, skill).";
        }
        else if (::_stricmp(command, "notify clear") == 0)
        {
            this->notifications_.Center().Clear();
            message = "[XIUI+] Notifications cleared.";
        }
        else if (::_stricmp(command, "notify status") == 0)
            message = this->notifications_.IsScreenAnchored() ? "[XIUI+] Notifications use a stable screen-space anchor." : "[XIUI+] Notifications use the saved manual position.";
        else if (::_stricmp(command, "container") == 0 || ::_stricmp(command, "container preview") == 0 || ::_stricmp(command, "container show") == 0 || ::_stricmp(command, "container hide") == 0)
        {
            message = i18n::Text("[XIUI+] The container demo has been removed. Configure windows under Global > Appearance > Window.");
        }
        else
            return false;
        if (this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
            this->core_->GetChatManager()->Write(1, false, message);
        return true;
    }

    auto hud_runtime::ToggleEdit(void) -> bool
    {
        return this->SetEditing(!this->editing_);
    }

    auto hud_runtime::ExitEdit(void) -> void
    {
        this->ReleaseChatInput();
        this->SetEditing(false);
    }

    auto hud_runtime::SetVisible(const bool visible) -> void
    {
        this->visible_ = visible;
        if (!visible)
        {
            this->SuspendActionBarsInput();
            this->SuspendSatchelInput();
            if (this->editing_ && this->mouse_down_) this->visibility_pointer_release_ = true;
            this->ReleaseControllerFocus();
            this->hud_target_pressed_ = false;
            this->ReleaseChatInput();
            this->SetEditing(false);
        }
    }

    auto hud_runtime::ReloadSettings(void) -> void
    {
        startup_profile::scope timing(this->startup_profile_, "settings reload");
        this->CloseProfileControls();
        this->FinishConfigInput(false);
        this->FinishInteraction();
        if (!this->DrainSettings())
        {
            if (this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
                this->core_->GetChatManager()->Write(1, false, "[XIUI+] Pending settings could not be saved; reload cancelled.");
            return;
        }
        this->design_system_.ReloadTheme();
        for (auto* module : this->modules_.All())
        {
            module->ApplyMeterDefaults(this->design_system_.GetTheme().meter);
            module->ApplyTextDefaults(this->design_system_.GetTheme());
        }
        const auto selection = settings_store::FromIniText("");
        this->SaveConfigSelection(selection);
        this->LoadSettings();
        this->LoadConfigSelection(selection);
        this->profiles_.Initialize(this->settings_path_);
        if (this->profile_tracking_)
        {
            this->profile_character_ready_ = false;
            this->profile_character_.clear();
            this->profile_observed_character_.clear();
            this->next_profile_identity_update_ = 0;
            this->UpdateCharacterProfile(::GetTickCount64());
        }
        this->CloseProfileControls();
    }

    auto hud_runtime::ResetSettings(void) -> void
    {
        this->combat_settings_.ResetDefaults();
        this->heal_prediction_source_.Load(settings_store::FromIniText(""));
        this->ReleaseControllerFocus();
        this->CloseProfileControls();
        this->FinishConfigInput(false);
        this->ReleaseChatInput();
        this->CloseChoiceInput();
        this->notification_source_.Reset(::GetTickCount64());
        for (size_t index = 0; index < this->modules_.Count(); ++index)
        {
            auto* module = this->modules_.At(index);
            module->ResetDefaults(this->design_system_.GetTheme());
            module->State() = this->default_module_states_[index];
            module->ApplyMeterDefaults(this->design_system_.GetTheme().meter);
            module->ApplyTextDefaults(this->design_system_.GetTheme());
        }
        this->config_.module = &this->general_;
        this->interaction_module_ = nullptr;
        this->interaction_ = interaction::none;
        this->config_.sidebar_scrolling = false;
        this->config_.collapsed = false;
        this->config_.edit_mode = false;
        this->config_.preview_selected = false;
        this->config_.header_menu_open = false;
        this->config_.bounds = {-1.0f, 20.0f, ui::config_layout::default_width, ui::config_layout::default_height};
        this->config_.sidebar_collapsed = false;
        this->config_.active_color = nullptr;
        this->config_.active_slider = nullptr;
        this->config_.group = module_option_group::general;
        this->config_.section = 0;
        this->config_.scroll = 0;
        this->layout_initialized_ = false;
        if (!this->default_settings_text_.empty())
            this->LoadSettings(settings_store::FromIniText(this->default_settings_text_));
        this->SaveSettings();
    }

    auto hud_runtime::FlushSettings(void) const -> void
    {
        this->SaveSettings();
        if (!this->DrainSettings())
            throw std::runtime_error{"XIUI+ settings could not be saved"};
    }

    auto hud_runtime::IsEditing(void) const -> bool
    {
        return this->editing_;
    }

    auto hud_runtime::IsVisible(void) const -> bool
    {
        return this->visible_;
    }

    auto hud_runtime::IsGpuShaderActive(void) const -> bool
    {
        return this->design_system_.IsGpuShaderActive();
    }

    auto hud_runtime::SetEditing(const bool editing, const bool playSound) -> bool
    {
        this->tab_menu_.Close();
        if (!editing && this->config_.restore_basic_after_tabs) this->SetBasicSettings(true, false);
        if (!editing) this->actionbars_.PreviewActions(false);
        if (editing && this->setup_.open) this->FinishSetup();
        this->FinishScale(false);
        if (editing) this->SuspendSatchelInput();
        if (!editing)
            this->cursor_renderer_.ReleaseNativeCursorOnOwnerThread();
        if (this->editing_ == editing)
            return true;
        this->SuspendActionBarsInput(false);
        if (editing && this->mouse_ == nullptr)
            return false;
        this->FinishConfigInput(false);
        this->ReleaseControllerFocus();
        this->ReleaseChatInput();

        this->CloseProfileControls();

        this->config_.collapsed = false;
        this->config_.edit_mode = false;
        this->config_.preview_selected = false;
        this->interaction_ = interaction::none;
        this->hud_target_pressed_ = false;
        this->interaction_module_ = nullptr;
        this->config_.active_color = nullptr;
        this->config_.active_slider = nullptr;
        this->mouse_down_ = false;
        this->ReleasePointerCapture();
        this->mouse_captured_ = false;
        this->mouse_buttons_ = 0;

        if (editing)
        {
            // End hover capture before saving Configuration's external input owner.
            this->SetChatMouseCapture(false);
            this->previous_mouse_blocked_ = this->mouse_->GetBlockInput();
            this->mouse_block_state_saved_ = true;
            this->editing_ = true;
            this->ui_sounds_.MenuOpened(::GetTickCount64(), playSound);
        }
        else
        {
            this->editing_ = false;
            this->ui_sounds_.Hover(0, ::GetTickCount64(), false);
            if (this->mouse_block_state_saved_ && this->mouse_ != nullptr)
            {
                this->mouse_->SetBlockInput(this->previous_mouse_blocked_);
                this->mouse_block_state_saved_ = false;
            }
            if (this->actionbars_.FloatingWindowOpen() && this->ActionBarsInputAvailable(false, true))
                this->actionbars_.SetWindowFocused(true);
            this->SaveSettings();
        }
        return true;
    }

    auto hud_runtime::LoadSettings(void) -> void
    {
        this->skillchain_source_.Clear();
        this->chains_source_.Clear();
        if (this->settings_path_.empty())
            return;

        const auto attributes = ::GetFileAttributesA(this->settings_path_.c_str());
        const auto error = attributes == INVALID_FILE_ATTRIBUTES ? ::GetLastError() : ERROR_SUCCESS;
        this->config_.basic = error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
        const auto local = settings_store::CachedFile(this->settings_path_);
        this->language_ = i18n::ParseLanguage(local.ReadString("session.localization", "language", "en"));
        this->LoadSetup(local, this->config_.basic);
        if (!this->default_settings_text_.empty() && (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND))
        {
            this->LoadSettings(settings_store::FromIniText(this->default_settings_text_));
            this->SaveSettings();
        }
        else
            this->LoadSettings(settings_store::CachedFile(this->settings_path_));
    }

    auto hud_runtime::LoadSettings(const settings_store& source, layout_viewport viewport) -> void
    {
        this->tab_menu_.Close();
        // Captured snapshots lack legacy and marker keys; index their file once instead of one disk parse per key.
        source.IndexFile();
        if (!viewport.Valid() && this->device_ != nullptr)
        {
            D3DVIEWPORT8 actual{};
            if (SUCCEEDED(this->device_->GetViewport(&actual))) viewport = {static_cast<int>(actual.Width), static_cast<int>(actual.Height)};
        }
        this->FinishScale(false);
        const auto defaults = settings_store::FromIniText(this->default_settings_text_);
        const auto store = FitLayoutViewport(source, defaults, viewport);
        this->game_hud_.SetDefaults(defaults);
        this->layout_viewport_ = ReadLayoutViewport(store);
        this->skillchain_source_.Clear();
        this->chains_source_.Clear();
        this->combat_settings_.Load(store);
        this->SuspendActionBarsInput();
        this->action_executor_.Cancel();
        this->action_store_.Load(store);
        this->SuspendSatchelInput();
        this->config_.search_revealed_module = nullptr;
        this->config_.search_highlight_module = nullptr;
        this->CloseSettingsSearch();
        this->heal_prediction_source_.Load(store);
        this->CloseProfileControls();
        ++this->controller_input_revision_;
        this->ReleaseControllerFocus();
        for (auto* module : this->modules_.All()) module->Load(store);
        for (auto* module : this->modules_.All()) module->LoadScale(store);
        this->config_.bounds = store.ReadRect("layout.config", {-1.0f, 20.0f, ui::config_layout::default_width, ui::config_layout::default_height});
        this->config_.sidebar_collapsed = store.ReadBool("layout.config", "sidebar_collapsed", false);
        if (!store.ReadBool("layout.config", "sidebar_labels", false) && this->config_.bounds.width == 680.0f)
            this->config_.bounds.width = ui::config_layout::default_width;
        if (store.ReadInt("layout.config", "width_version", 0) < 1 && this->config_.bounds.width <= 820.0f)
            this->config_.bounds.width = ui::config_layout::default_width;
        if (store.ReadInt("layout.config", "height_version", 0) < 1 && this->config_.bounds.height == 430.0f)
            this->config_.bounds.height = ui::config_layout::default_height;
        this->config_.active_color = nullptr;
        this->config_.active_slider = nullptr;
        this->config_.group = module_option_group::general;
        this->config_.section = 0;
        this->config_.scroll = 0;
        this->layout_initialized_ = false;
        this->LoadConfigSelection(store);
        if (viewport.Valid()) this->pending_layout_settings_.reset();
        else this->pending_layout_settings_ = store;
    }

    auto hud_runtime::CaptureSettings(void) const -> settings_store
    {
        settings_store store{this->settings_path_};
        this->action_store_.Save(store);
        this->heal_prediction_source_.Save(store);
        for (const auto* module : this->modules_.All()) module->Save(store);
        for (const auto* module : this->modules_.All()) module->SaveScale(store);
        if (this->interaction_ == interaction::drag_module && this->interaction_module_ != nullptr)
        {
            // Native windows persist positions in their own native.* section.
            if (const auto* native = this->interaction_module_; this->NativeWindowIndex(*native) < native_window_count)
            {
                if (!store.ReadString(native->Id(), "x").empty())
                {
                    store.WriteFloat(native->Id(), "x", this->drag_origin_.x);
                    store.WriteFloat(native->Id(), "y", this->drag_origin_.y);
                }
            }
            else
            {
                const auto section = std::string{"layout."} + this->interaction_module_->LayoutId();
                store.WriteInt(section.c_str(), "x", static_cast<int>(std::lround(this->drag_origin_.x)));
                store.WriteInt(section.c_str(), "y", static_cast<int>(std::lround(this->drag_origin_.y)));
            }
        }
        if (this->scale_gesture_.module != nullptr)
        {
            const auto section = std::string{"hud.scale."} + this->scale_gesture_.module->Id();
            store.WriteFloat(section.c_str(), "x", this->scale_gesture_.original.x);
            store.WriteFloat(section.c_str(), "y", this->scale_gesture_.original.y);
            store.WriteRect((std::string{"layout."} + this->scale_gesture_.module->LayoutId()).c_str(), this->scale_gesture_.original_bounds);
        }
        this->combat_settings_.Save(store);
        if (this->config_.focus.moving)
            for (const auto* module : this->modules_.All())
                if (this->config_.focus.moving_id == module->Id())
                {
                    store.WriteRect((std::string{"layout."} + module->LayoutId()).c_str(), this->config_.focus.move_original);
                    break;
                }
        store.WriteRect("layout.config", this->config_.bounds);
        if (this->config_.focus.resizing)
            store.WriteRect("layout.config", this->config_.focus.resize_original);
        store.WriteBool("layout.config", "sidebar_labels", true);
        store.WriteBool("layout.config", "sidebar_collapsed", this->config_.sidebar_collapsed);
        store.WriteInt("layout.config", "width_version", 1);
        store.WriteInt("layout.config", "height_version", 1);
        this->SaveConfigSelection(store);
        store.WriteString("session.localization", "language", i18n::language_codes[static_cast<size_t>(this->language_)]);
        store.WriteBool("session.setup", "pending", this->setup_.pending);
        store.WriteInt("session.setup", "step", static_cast<int>(this->setup_.step));
        store.WriteInt("session.setup", "revealed", static_cast<int>(this->setup_.revealed));
        store.WriteInt("session.setup", "version", 1);
        WriteLayoutViewport(store, this->layout_viewport_);
        return store;
    }

    // Coalesces saves for rapid, low-stakes changes such as wheel zoom.
    auto hud_runtime::SaveSettingsSoon(void) const -> void
    {
        if (this->deferred_save_ == 0) this->deferred_save_ = ::GetTickCount64() + 1000;
    }

    auto hud_runtime::SaveSettings(void) const -> void
    {
        this->deferred_save_ = 0;
        if (this->settings_path_.empty()) return;
        LARGE_INTEGER started{}, finished{}, frequency{};
        ::QueryPerformanceCounter(&started);
        const auto lookups = settings_store::FileLookups();
        auto store = this->CaptureSettings();
        if (this->profiles_.Ready())
        {
            const auto& active = this->profiles_.Current();
            store.WriteString("profiles", "active", active.id);
            if (!this->profile_tracking_ || this->profile_character_ready_)
            {
                if (this->profile_character_ready_)
                    store.WriteString("profiles.characters", this->profile_character_.c_str(), active.id);
                auto profile = store.Preferences(active.path);
                profile.WriteString("profile", "name", active.name);
                profile.WriteInt("profile", "version", 1);
                this->profile_writer_.Queue(std::move(profile));
                this->profile_save_skipped_ = false;
            }
            else this->profile_save_skipped_ = true;
        }
        this->settings_writer_.Queue(std::move(store));
        this->save_file_lookups_ = settings_store::FileLookups() - lookups;
        ::QueryPerformanceCounter(&finished); ::QueryPerformanceFrequency(&frequency);
        this->save_capture_ms_ = static_cast<float>(finished.QuadPart - started.QuadPart) * 1000.0f / static_cast<float>(frequency.QuadPart);
    }

    auto hud_runtime::EnsureLayout(const D3DVIEWPORT8& viewport) -> void
    {
        const layout_viewport actual{static_cast<int>(viewport.Width), static_cast<int>(viewport.Height)};
        if (!actual.Valid()) return;
        const bool fitted = this->pending_layout_settings_.has_value();
        if (fitted)
        {
            auto pending = std::move(*this->pending_layout_settings_);
            this->pending_layout_settings_.reset();
            this->LoadSettings(pending, actual);
        }
        if (!this->layout_initialized_)
        {
            if (this->config_.bounds.x < 0.0f)
                this->config_.bounds.x = std::max(8.0f, static_cast<float>(viewport.Width) - this->config_.bounds.width * this->ConfigScale() - 20.0f);
            if (this->chat_.State().AutomaticPosition(this->chat_.State().bounds.y))
                this->chat_.State().bounds.y = std::max(0.0f, static_cast<float>(viewport.Height) - this->chat_.State().bounds.height - 18.0f);
            if (this->compass_.State().AutomaticPosition(this->compass_.State().bounds.x)) this->compass_.State().bounds.x = std::max(0.0f, viewport.Width - this->compass_.State().bounds.width - 24.0f);
            if (this->minimap_.State().AutomaticPosition(this->minimap_.State().bounds.x)) this->minimap_.State().bounds.x = std::max(0.0f, viewport.Width - this->minimap_.State().bounds.width - 24.0f);
            if (this->minimap_.State().AutomaticPosition(this->minimap_.State().bounds.y)) this->minimap_.State().bounds.y = 90;
            if (this->compass_.State().AutomaticPosition(this->compass_.State().bounds.y)) this->compass_.State().bounds.y = std::max(0.0f, viewport.Height - this->compass_.State().bounds.height - 24.0f);
            auto& satchel = this->satchel_.State().bounds;
            if (this->satchel_.State().AutomaticPosition(satchel.x)) satchel.x = std::max(8.0f, (viewport.Width - satchel.width) * 0.5f);
            if (this->satchel_.State().AutomaticPosition(satchel.y)) satchel.y = std::max(8.0f, (viewport.Height - satchel.height) * 0.5f);
            for (size_t i = 0; i <= action_bar_count; ++i)
            {
                auto& bar = this->actionbars_.BarState(i).bounds;
                if (this->actionbars_.BarState(i).AutomaticPosition(bar.x)) bar.x = std::max(8.0f, (viewport.Width - bar.width) * 0.5f);
                if (this->actionbars_.BarState(i).AutomaticPosition(bar.y)) bar.y = std::max(8.0f, viewport.Height * 0.76f - (i % 3) * 52.0f);
            }
            if (this->world_info_.State().AutomaticPosition(this->world_info_.State().bounds.x)) this->world_info_.State().bounds.x = std::max(0.0f, viewport.Width - this->world_info_.State().bounds.width - 24.0f);
            if (this->world_info_.State().AutomaticPosition(this->world_info_.State().bounds.y)) this->world_info_.State().bounds.y = std::max(0.0f, this->compass_.State().bounds.y - this->world_info_.State().bounds.height - 10.0f);
            this->world_info_.InitializeParts();
            for (size_t i = 0; i < this->inventory_.size(); ++i)
            {
                auto& bounds = this->inventory_[i].State().bounds;
                if (this->inventory_[i].State().AutomaticPosition(bounds.x)) bounds.x = std::max(16.0f, viewport.Width - bounds.width - 32);
                if (this->inventory_[i].State().AutomaticPosition(bounds.y)) bounds.y = std::min(80.0f + i * 100.0f, std::max(0.0f, viewport.Height - bounds.height - 16));
            }
            auto& equipment = this->equipment_.State().bounds;
            if (this->equipment_.State().AutomaticPosition(equipment.x)) equipment.x = std::max(16.0f, this->inventory_[0].State().bounds.x - equipment.width - 20);
            if (this->equipment_.State().AutomaticPosition(equipment.y)) equipment.y = this->inventory_[0].State().bounds.y;
            auto& gil = this->gil_.State().bounds;
            if (this->gil_.State().AutomaticPosition(gil.x)) gil.x = std::max(16.0f, viewport.Width - gil.width - 32);
            if (this->gil_.State().AutomaticPosition(gil.y)) gil.y = std::max(16.0f, viewport.Height - gil.height - 150);
            auto& readyCheck = this->ready_check_.State().bounds;
            if (this->ready_check_.State().AutomaticPosition(readyCheck.x)) readyCheck.x = std::max(0.0f, (viewport.Width - readyCheck.width) * 0.5f);
            if (this->ready_check_.State().AutomaticPosition(readyCheck.y)) readyCheck.y = std::max(0.0f, (viewport.Height - readyCheck.height) * 0.4f);
            auto& treasure = this->treasure_.State().bounds;
            if (this->treasure_.State().AutomaticPosition(treasure.x)) treasure.x = std::max(0.0f, viewport.Width - treasure.width - 24);
            if (this->treasure_.State().AutomaticPosition(treasure.y)) treasure.y = std::max(0.0f, viewport.Height * 0.2f);
            auto& blueMagic = this->blue_magic_.State().bounds;
            if (this->blue_magic_.State().AutomaticPosition(blueMagic.x)) blueMagic.x = std::max(0.0f, (viewport.Width - blueMagic.width) * 0.5f);
            if (this->blue_magic_.State().AutomaticPosition(blueMagic.y)) blueMagic.y = std::max(0.0f, (viewport.Height - blueMagic.height) * 0.25f);
            auto& phantomRoll = this->phantom_roll_.State().bounds;
            auto& magicBurst = this->magic_burst_.State().bounds;
            if (this->magic_burst_.State().AutomaticPosition(magicBurst.x)) magicBurst.x = std::max(0.0f, (viewport.Width - magicBurst.width) * 0.5f + 160);
            if (this->magic_burst_.State().AutomaticPosition(magicBurst.y)) magicBurst.y = std::max(0.0f, viewport.Height * 0.45f);
            auto& chains = this->chains_.State().bounds;
            if (this->chains_.State().AutomaticPosition(chains.x)) chains.x = std::max(0.0f, magicBurst.x - chains.width - 24);
            if (this->chains_.State().AutomaticPosition(chains.y)) chains.y = std::max(0.0f, viewport.Height * 0.35f);
            if (this->phantom_roll_.State().AutomaticPosition(phantomRoll.x)) phantomRoll.x = std::max(0.0f, (viewport.Width - phantomRoll.width) * 0.5f);
            if (this->phantom_roll_.State().AutomaticPosition(phantomRoll.y)) phantomRoll.y = std::max(0.0f, (viewport.Height - phantomRoll.height) * 0.65f);
            auto& zoneName = this->zone_name_.State().bounds;
            if (this->zone_name_.State().AutomaticPosition(zoneName.x)) zoneName.x = std::max(0.0f, (viewport.Width - zoneName.width) * 0.5f);
            if (this->zone_name_.State().AutomaticPosition(zoneName.y)) zoneName.y = std::max(0.0f, viewport.Height * 0.18f);
            auto& castBar = this->cast_bar_.State().bounds;
            auto& fishing = this->fishing_.State().bounds;
            if (this->fishing_.State().AutomaticPosition(fishing.x)) fishing.x = std::max(0.0f, (viewport.Width - fishing.width) * 0.5f);
            if (this->fishing_.State().AutomaticPosition(fishing.y)) fishing.y = std::max(0.0f, viewport.Height * 0.6f);
            if (this->cast_bar_.State().AutomaticPosition(castBar.x)) castBar.x = std::max(0.0f, (viewport.Width - castBar.width) * 0.5f);
            if (this->cast_bar_.State().AutomaticPosition(castBar.y)) castBar.y = std::max(0.0f, viewport.Height * 0.68f);
            auto& castCost = this->cast_cost_.State().bounds;
            if (this->cast_cost_.State().AutomaticPosition(castCost.x)) castCost.x = std::max(0.0f, (viewport.Width - castCost.width) * 0.5f);
            if (this->cast_cost_.State().AutomaticPosition(castCost.y)) castCost.y = castBar.y + castBar.height + 16;
            auto& recast = this->recast_.State().bounds;
            if (this->recast_.State().AutomaticPosition(recast.x)) recast.x = std::max(16.0f, viewport.Width - recast.width - 32);
            if (this->recast_.State().AutomaticPosition(recast.y)) recast.y = std::max(16.0f, viewport.Height * 0.35f);
            this->layout_initialized_ = true;
        }
        if (this->chat_second_.WindowVisible())
        {
            this->chat_second_.EnsureWindowDefaults();
            auto& second = this->chat_second_.State().bounds;
            const auto& main = this->chat_.State().bounds;
            if (this->chat_second_.State().AutomaticPosition(second.x)) second.x = main.x;
            if (this->chat_second_.State().AutomaticPosition(second.y))
            {
                second.y = main.y - second.height - 32;
                if (second.y < 0 && main.y + main.height + second.height + 32 <= viewport.Height)
                    second.y = main.y + main.height + 32;
                else if (second.y < 0 && main.x + main.width + second.width + 16 <= viewport.Width)
                { second.x = main.x + main.width + 16; second.y = main.y; }
                second.y = std::max(28.0f, second.y);
            }
        }
        this->ClampLayout(viewport);
        this->layout_viewport_ = actual;
        if (fitted) this->SaveSettings();
    }

    auto hud_runtime::ClampLayout(const D3DVIEWPORT8& viewport) -> void
    {
        const auto clampRect = [&viewport](rect& value, const float minWidth, const float minHeight) {
            value.width = std::clamp(value.width, minWidth, std::max(minWidth, static_cast<float>(viewport.Width)));
            value.height = std::clamp(value.height, minHeight, std::max(minHeight, static_cast<float>(viewport.Height)));
            value.x = std::clamp(value.x, 0.0f, std::max(0.0f, static_cast<float>(viewport.Width) - value.width));
            value.y = std::clamp(value.y, 0.0f, std::max(0.0f, static_cast<float>(viewport.Height) - value.height));
        };
        for (auto* module : this->modules_.All())
            module->State().maximum_width = std::max(module->State().minimum_width, static_cast<float>(viewport.Width));
        this->ResolveHudTransforms(viewport);
        auto visibleConfig = this->ConfigVisibleBounds();
        const auto configScale = this->ConfigScale();
        clampRect(visibleConfig, std::min(this->ConfigLayout().MinimumWidth() * configScale, static_cast<float>(viewport.Width)),
            std::min((this->config_.collapsed ? 32.0f : this->ConfigLayout().MinimumHeight()) * configScale, static_cast<float>(viewport.Height)));
        this->config_.bounds.x = visibleConfig.x; this->config_.bounds.y = visibleConfig.y;
        this->config_.bounds.width = visibleConfig.width / configScale;
        if (!this->config_.collapsed) this->config_.bounds.height = visibleConfig.height / configScale;
    }

    auto hud_runtime::HudSoundTarget(void) -> uint64_t
    {
        if (!this->visible_) return 0;
        const auto x = static_cast<float>(this->mouse_x_), y = static_cast<float>(this->mouse_y_);
        if (const auto* module = this->EditGripAt(x, y)) return 0x600000000ULL | reinterpret_cast<uintptr_t>(module);
        if (this->TreasureInputAvailable(true))
            if (const auto target = this->treasure_.SoundTarget(x, y)) return 0x500000000ULL | target;
        if (!this->editing_ && this->ContextVisible(this->ready_check_) && !this->chat_.HistoryExpanded() && this->ready_check_.Contains(x, y))
        {
            const auto button = this->ready_check_.ButtonAt(x, y);
            return button != 0 ? 0x100000000ULL | button : 0;
        }
        if (const auto* chat = this->ChatAt(x, y))
        {
            const auto appearance = this->ModuleAppearance(*chat);
            const auto target = chat->SoundTarget(this->design_system_, x, y, this->editing_);
            return target != 0 ? (chat == &this->chat_ ? 0x200000000ULL : 0x300000000ULL) | target : 0;
        }
        if (this->ModuleDisplayed(this->equipment_))
            for (size_t index = 0; index < equipment_grid_order.size(); ++index)
                if (Contains(this->equipment_.State().transform.Map(this->equipment_.SlotBounds(index)), x, y)) return 0x400000000ULL | (index + 1);
        if (this->editing_ || this->chat_.Focused()) return 0;
        const auto* memory = this->core_ != nullptr ? this->core_->GetMemoryManager() : nullptr;
        const auto target = memory != nullptr ? xiui::ashita::View(memory->GetTarget()) : nullptr;
        if (!NativeTargetPlausible(target) || (target->GetIsMenuOpen() != 0 && target->GetActionTargetActive() == 0 && target->GetIsSubTargetActive() == 0)) return 0;
        auto selected = this->ContextVisible(this->enemy_list_) ? this->enemy_list_.HitTarget(x, y, ::GetTickCount64()) : std::pair<uint32_t, uint32_t>{};
        for (const auto* party : {&this->alliance_second_, &this->alliance_first_, &this->party_})
        {
            if (selected.first != 0) break;
            if (this->ContextVisible(*party)) selected = party->HitTarget(x, y);
        }
        return selected.first != 0 ? 0x500000000ULL | selected.first : 0;
    }

    auto hud_runtime::UpdateSoundHover(const D3DVIEWPORT8& viewport, const bool active) -> void
    {
        if (this->tab_menu_.Owner()) return;
        uint64_t target{};
        chat_module* hovered{};
        const auto x = static_cast<float>(this->mouse_x_), y = static_cast<float>(this->mouse_y_);
        if (active)
        {
            const bool config = this->editing_ && (this->ProfileSurface(viewport) || this->config_.choice_input.Opened() || Contains(this->ConfigVisibleBounds(), x, y) ||
                (this->config_.active_color != nullptr && Contains(this->ConfigColorBounds(viewport), x, y)));
            if (!config) hovered = this->ChatAt(x, y);
            target = config ? this->ConfigSoundTarget(viewport) : this->HudSoundTarget();
        }
        this->chat_.SetHovered(hovered == &this->chat_, x, y);
        this->chat_second_.SetHovered(hovered == &this->chat_second_, x, y);
        const bool enabled = active && this->interaction_ == interaction::none && !this->mouse_down_ &&
            !this->ready_check_.PointerDown() && this->chat_pointer_ == nullptr && !this->hud_target_pressed_ &&
            (this->mouse_input_.Buttons() & (MK_LBUTTON | MK_RBUTTON)) == 0;
        this->ui_sounds_.Hover(target, ::GetTickCount64(), enabled);
    }

    auto hud_runtime::ProcessInput(const D3DVIEWPORT8& viewport) -> void
    {
        if (this->core_ == nullptr)
            return;

        auto* properties = this->core_->GetProperties();
        const HWND gameWindow = properties != nullptr ? properties->GetFinalFantasyHwnd() : nullptr;
        this->cursor_renderer_.SetNativeWindow(gameWindow);
        if (this->SetupVisible())
        {
            POINT cursor{};
            const bool active = gameWindow != nullptr && ::GetForegroundWindow() == gameWindow &&
                ::GetCursorPos(&cursor) != FALSE && ::ScreenToClient(gameWindow, &cursor) != FALSE;
            if (active) { this->mouse_x_ = cursor.x; this->mouse_y_ = cursor.y; }
            this->SetChatMouseCapture(active);
            this->cursor_renderer_.SetNativeCursorHidden(active);
            uint64_t hover{};
            for (const auto& item : this->SetupItems(viewport))
                if (active && Contains(item.bounds, static_cast<float>(this->mouse_x_), static_cast<float>(this->mouse_y_)))
                    hover = 0x700000000ULL + this->setup_.step * 32 + static_cast<size_t>(item.id);
            this->ui_sounds_.Hover(hover, ::GetTickCount64(), active && this->setup_.pointer_buttons == 0);
            return;
        }
        if (!this->editing_)
        {
            POINT cursor{};
            const bool active = gameWindow != nullptr && ::GetForegroundWindow() == gameWindow &&
                ::GetCursorPos(&cursor) != FALSE && ::ScreenToClient(gameWindow, &cursor) != FALSE;
            if (active) { this->mouse_x_ = cursor.x; this->mouse_y_ = cursor.y; }
            const bool satchel = active && this->SatchelInputAvailable(true);
            const bool actionbars = active && this->ActionBarsInputAvailable(false, true);
            this->actionbars_.SetHover(actionbars ? static_cast<float>(cursor.x) : -1, actionbars ? static_cast<float>(cursor.y) : -1);
            this->satchel_.SetHover(satchel ? static_cast<float>(cursor.x) : -1, satchel ? static_cast<float>(cursor.y) : -1);
            if (!active || !this->ContextVisible(this->ready_check_)) this->ready_check_.CancelPointer();
            if (this->ContextVisible(this->ready_check_)) this->ready_check_.SetHover(static_cast<float>(cursor.x), static_cast<float>(cursor.y));
            this->SetChatMouseCapture(active && (this->HudPointerHeld() || this->HudPointerHovered(static_cast<float>(cursor.x), static_cast<float>(cursor.y)) ||
                this->ChatResizing() || this->chat_pointer_ != nullptr || this->ChatAt(static_cast<float>(cursor.x), static_cast<float>(cursor.y)) != nullptr));
            this->cursor_renderer_.SetNativeCursorHidden(this->chat_mouse_block_saved_);
            this->UpdateSoundHover(viewport, active);
            return;
        }
        if (gameWindow == nullptr || ::GetForegroundWindow() != gameWindow)
        {
            this->config_.header_menu_open = false;
            this->FinishConfigInput(false);
            this->FinishInteraction();
            this->mouse_down_ = false;
            this->ReleasePointerCapture();
            this->mouse_captured_ = false;
            this->mouse_buttons_ = 0;
            this->UpdateSoundHover(viewport, false);
            this->cursor_renderer_.SetNativeCursorHidden(false);
            if (this->mouse_ != nullptr && this->mouse_block_state_saved_)
                this->mouse_->SetBlockInput(this->previous_mouse_blocked_);
            return;
        }

        if (gameWindow != nullptr)
        {
            POINT cursor{};
            if (::GetCursorPos(&cursor) != FALSE && ::ScreenToClient(gameWindow, &cursor) != FALSE)
            {
                this->mouse_x_ = cursor.x;
                this->mouse_y_ = cursor.y;
            }
        }

        const bool actionPointer = this->ActionBarsPointerOwns(static_cast<float>(this->mouse_x_), static_cast<float>(this->mouse_y_));
        this->actionbars_.SetHover(actionPointer ? static_cast<float>(this->mouse_x_) : -1, actionPointer ? static_cast<float>(this->mouse_y_) : -1);
        this->UpdateMouseCapture(viewport, this->mouse_buttons_);
        this->cursor_renderer_.SetNativeCursorHidden(this->mouse_captured_);
        if (!this->actionbars_.PointerDown()) this->UpdateInteraction(viewport);
        this->UpdateSoundHover(viewport, !actionPointer);
    }

    auto hud_runtime::ProcessPointerMessage(const uint32_t message, const uint32_t buttons, const D3DVIEWPORT8& viewport) -> bool
    {
        if (message == WM_MOUSEMOVE && this->mouse_down_ && (buttons & MK_LBUTTON) == 0)
        {
            // Normalized input confirms release without activating a pending button.
            this->FinishScale(false);
            this->mouse_down_ = false;
            this->module_menu_pressed_.reset();
            this->config_.choice_input.CancelScrollPointer();
            this->FinishInteraction();
        }
        const bool captured = this->UpdateMouseCapture(viewport, buttons);
        if ((message == WM_RBUTTONDOWN || message == WM_RBUTTONDBLCLK) && this->module_menu_target_ != nullptr)
        { this->CloseChoiceInput(); return captured; }
        if (message == WM_LBUTTONUP && this->module_menu_target_ != nullptr && this->mouse_down_)
        {
            const auto index = this->config_.choice_input.IndexAt(static_cast<float>(this->mouse_x_), static_cast<float>(this->mouse_y_), viewport);
            const auto pressed = this->module_menu_pressed_;
            this->module_menu_pressed_.reset(); this->mouse_down_ = false;
            this->FinishInteraction();
            if (index && index == pressed) this->SelectChoiceInput(*index);
            return captured;
        }
        if (this->config_.choice_input.HandleScrollPointer(message, this->ChoiceMouseX(), this->ChoiceMouseY(), this->ChoiceViewport(viewport)))
        {
            if (message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) this->mouse_down_ = true;
            else if (message == WM_LBUTTONUP) { this->mouse_down_ = false; this->FinishInteraction(); }
            return captured;
        }
        // Window messages own button transitions; frame polling must never create clicks.
        if ((message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) && !this->mouse_down_)
        {
            const bool preview = this->config_.choice_input.Opened() && this->config_.choice_input.PreviewAt(this->ChoiceMouseX(), this->ChoiceMouseY(), this->ChoiceViewport(viewport));
            if (captured && !preview && this->ConfigSoundTarget(viewport) != 0) this->ui_sounds_.Select(::GetTickCount64());
            this->mouse_down_ = true;
            if (this->ProcessSettingsSearchClick(viewport)) return captured;
            if (this->ProcessChoiceClick(viewport)) return captured;
            if (this->config_.slider_input.Focused() && Contains(this->config_.slider_bounds, this->ConfigMouseX(), this->ConfigMouseY()))
            { this->config_.slider_input.SelectAll(); return captured; }
            if (this->config_.text_input.Focused() && Contains(this->config_.text_bounds, this->ConfigMouseX(), this->ConfigMouseY()))
            { this->config_.text_input.SelectAll(); return captured; }
            this->FinishConfigInput(true, false);
            if (captured && !this->ProcessConfigClick(viewport))
                this->BeginPanelInteraction(viewport);
            else if (!captured)
            {
                this->config_.active_color = nullptr;
            }
        }

        this->UpdateInteraction(viewport);

        if (message == WM_LBUTTONUP && this->mouse_down_)
        {
            const auto closing = this->interaction_;
            const bool activateClose = Contains(this->close_button_, static_cast<float>(this->mouse_x_), static_cast<float>(this->mouse_y_));
            this->mouse_down_ = false;
            this->FinishInteraction();
            if (activateClose)
            {
                if (closing == interaction::close_config) this->SetEditing(false);
                else if (closing == interaction::close_color) this->config_.active_color = nullptr;
                else if (closing == interaction::close_profile) this->CloseProfileControls();
            }
        }
        return captured;
    }

    auto hud_runtime::BeginCloseInteraction(const interaction closing, const rect& button) -> void
    {
        this->interaction_ = closing;
        this->close_button_ = this->ConfigTransform().Map(button);
    }

    auto hud_runtime::FinishInteraction(void) -> void
    {
        if (this->interaction_ == interaction::scale_module) { this->FinishScale(!this->mouse_down_); return; }
        const auto completed = this->interaction_;
        this->config_.sidebar_scrolling = false;
        if (completed == interaction::color_pick) this->config_.color_picker.EndDrag();
        if (completed == interaction::drag_module && this->interaction_module_ != nullptr && this->drag_moved_)
            this->CommitModulePosition(*this->interaction_module_);
        this->interaction_ = interaction::none;
        this->close_button_ = {};
        this->interaction_module_ = nullptr;
        this->config_.active_slider = nullptr;
        this->layout_snap_ = {};
        this->layout_snap_targets_.clear();
        if (completed != interaction::none && completed != interaction::close_config && completed != interaction::close_color &&
            completed != interaction::close_profile && completed != interaction::option_scrollbar)
            this->SaveSettings();
    }

    auto hud_runtime::ReleasePointerCapture(void) -> void
    {
        if (this->mouse_capture_window_ == nullptr)
            return;
        const HWND capturedWindow = this->mouse_capture_window_;
        this->mouse_capture_window_ = nullptr;
        if (::GetCapture() == capturedWindow)
            ::ReleaseCapture();
    }

    auto hud_runtime::CancelLostPointer(const uint32_t buttons, const char* reason) -> void
    {
        // The matching release will never arrive: end held gestures without activating them.
        this->tab_menu_buttons_ &= ~buttons;
        this->tab_menu_.CancelPress();
        this->mouse_buttons_ &= ~buttons;
        this->actionbar_pointer_release_ &= ~buttons;
        this->satchel_pointer_release_ &= ~buttons;
        this->setup_.pointer_buttons &= ~buttons;
        if ((buttons & MK_LBUTTON) != 0)
        {
            this->mouse_release_reason_ = reason;
            this->setup_.pressed = ui::setup_control::none;
            if (this->mouse_down_)
            {
                this->FinishScale(false);
                this->mouse_down_ = false;
                this->module_menu_pressed_.reset();
                this->config_.choice_input.CancelScrollPointer();
                this->FinishInteraction();
            }
            this->hud_target_pressed_ = false; this->hud_target_module_ = nullptr;
            this->controller_pointer_down_ = false; this->visibility_pointer_release_ = false;
            if (this->chat_pointer_ != nullptr || this->ChatResizing())
            {
                if (this->ChatResizing()) this->SaveSettings();
                this->chat_.CancelPointer(); this->chat_second_.CancelPointer(); this->chat_pointer_ = nullptr;
            }
            this->ready_check_.CancelPointer();
            this->treasure_.CancelPointer();
            if (this->satchel_.PointerDown()) this->satchel_.SuspendInput();
            if (this->actionbars_.PointerDown()) this->actionbars_.CancelPointerGesture(false);
        }
        if ((buttons & MK_RBUTTON) != 0) this->status_pointer_ = nullptr;
        if (this->mouse_input_.Buttons() == 0) this->ReleasePointerCapture();
    }

    auto hud_runtime::ObservePointerCapture(void) -> void
    {
        // Capture only extends delivery outside the window; losing it does not end a gesture.
        const bool lost = this->mouse_capture_window_ != nullptr && ::GetCapture() != this->mouse_capture_window_;
        if (lost && !this->mouse_capture_lost_) ++this->mouse_capture_losses_;
        this->mouse_capture_lost_ = lost;
    }

    auto hud_runtime::UpdateMouseCapture(const D3DVIEWPORT8& viewport, const uint32_t buttons) -> bool
    {
        // Keep each button gesture with the UI or game that received its press.
        if (this->mouse_buttons_ == 0)
        {
            const float x = static_cast<float>(this->mouse_x_);
            const float y = static_cast<float>(this->mouse_y_);
            this->mouse_captured_ = this->tab_menu_.Owner() || this->tab_menu_buttons_ || this->satchel_pointer_release_ != 0 || this->actionbar_pointer_release_ != 0 || this->ActionBarsPointerOwns(x, y) ||
                this->ProfileSurface(viewport) || this->config_.choice_input.Opened() || this->config_.header_menu_open || this->config_.search_open || this->interaction_ != interaction::none || Contains(this->ConfigVisibleBounds(), x, y) ||
                (this->config_.active_color != nullptr && Contains(this->ConfigColorBounds(viewport), x, y));
            if (const auto toolbar = this->MovementToolbar(viewport); toolbar && Contains(toolbar->bounds, x, y)) this->mouse_captured_ = true;
            if (this->NativeEditTarget(viewport) != 0) this->mouse_captured_ = true;
            if (this->EditGripAt(x, y) != nullptr) this->mouse_captured_ = true;
            for (const auto* module : this->modules_.All())
                this->mouse_captured_ = this->mouse_captured_ || (module->HasEditableBounds() && this->ModuleDisplayed(*module) && Contains(this->MovementBounds(*module), x, y));
        }
        this->mouse_buttons_ = buttons;
        if (this->mouse_ != nullptr && this->mouse_block_state_saved_)
            this->mouse_->SetBlockInput(this->previous_mouse_blocked_ || this->mouse_captured_);
        return this->mouse_captured_;
    }

    auto hud_runtime::BeginPanelInteraction(const D3DVIEWPORT8& viewport) -> void
    {
        UNREFERENCED_PARAMETER(viewport);
        const float x = static_cast<float>(this->mouse_x_);
        const float y = static_cast<float>(this->mouse_y_);

        const auto tryPanel = [this, x, y](rect& bounds, hud_module* module) -> bool {
            const rect dragArea = module == nullptr ? this->ConfigHeaderDragArea() : this->MovementBounds(*module);
            if (Contains(dragArea, x, y))
            {
                if (module != nullptr)
                {
                    if (this->general_.FollowMovedModuleSettings()) this->FocusModuleConfig(*module);
                    this->ui_sounds_.Select(::GetTickCount64());
                }
                if (module) module = &this->MovementAnchor(*module);
                this->interaction_module_ = module;
                this->interaction_ = module != nullptr ? interaction::drag_module : interaction::drag_config;
                const auto origin = module && &module->StyleOwner() == &this->actionbars_ ? this->MovementBounds(*module) : bounds;
                this->drag_offset_x_ = x - origin.x;
                this->drag_offset_y_ = y - origin.y;
                this->drag_origin_ = {origin.x, origin.y};
                this->drag_moved_ = false;
                this->layout_snap_ = {};
                return true;
            }
            return false;
        };

        if (tryPanel(this->config_.bounds, nullptr))
            return;
        if (this->NativeEditMode())
        {
            if (auto* window = this->NativeWindowAt(x, y)) tryPanel(window->State().bounds, window);
            return;
        }
        auto& modules = this->modules_.All();
        if (auto* module = this->EditGripAt(x, y)) { this->BeginScale(*module); return; }
        for (auto module = modules.rbegin(); module != modules.rend(); ++module)
        {
            if ((*module)->HasEditableBounds() && (*module)->CanMove() && this->ModuleDisplayed(**module) && tryPanel((*module)->State().bounds, *module))
                return;
        }
    }

    auto hud_runtime::UpdateInteraction(const D3DVIEWPORT8& viewport) -> void
    {
        if (this->interaction_ == interaction::none)
            return;
        if (this->interaction_module_ != nullptr && !this->ModuleDisplayed(*this->interaction_module_))
        {
            this->FinishScale(false); this->FinishInteraction();
            return;
        }

        if (this->interaction_ == interaction::scale_module)
        {
            if (this->mouse_down_) this->UpdateScale(static_cast<float>(this->mouse_x_), static_cast<float>(this->mouse_y_));
            return;
        }
        if (this->interaction_ == interaction::resize_config)
        {
            if (this->mouse_down_)
                this->ApplyConfigResize(this->config_resize_original_, this->config_resize_edges_,
                    static_cast<float>(this->mouse_x_) - this->config_resize_pointer_.x,
                    static_cast<float>(this->mouse_y_) - this->config_resize_pointer_.y, viewport);
            return;
        }

        if (this->interaction_ == interaction::option_scrollbar)
        {
            if (this->mouse_down_) this->UpdateConfigScrollbar();
            return;
        }

        if (this->interaction_ == interaction::option_slider)
        {
            if (this->mouse_down_)
                this->SetActiveSliderFromMouse();
            return;
        }

        if (this->interaction_ == interaction::color_pick)
        {
            if (this->mouse_down_)
            {
                this->config_.color_picker.Update(this->ConfigLayout().ColorEditor(this->ConfigViewport(viewport)), this->ConfigMouseX(), this->ConfigMouseY());
                this->ApplyPickedColor();
            }
            return;
        }

        rect* bounds{};
        switch (this->interaction_)
        {
        case interaction::drag_module:
            bounds = this->interaction_module_ != nullptr ? &this->interaction_module_->State().bounds : nullptr;
            break;
        case interaction::drag_config:
            bounds = &this->config_.bounds;
            break;
        default:
            return;
        }

        if (!this->mouse_down_ || bounds == nullptr)
            return;

        const float x = static_cast<float>(this->mouse_x_) - this->drag_offset_x_;
        const float y = static_cast<float>(this->mouse_y_) - this->drag_offset_y_;
        if (this->interaction_ == interaction::drag_module)
        {
            this->drag_moved_ = this->drag_moved_ || std::abs(x - this->drag_origin_.x) >= 2 || std::abs(y - this->drag_origin_.y) >= 2;
            if (!this->drag_moved_) return;
        }
        bounds->x = x; bounds->y = y;
        if (this->interaction_ == interaction::drag_module)
            this->SnapModuleLayout(viewport);
        this->ClampLayout(viewport);
    }

    auto hud_runtime::RenderWorld(const hud_snapshot& snapshot) -> void
    {
        if (!this->visible_ || !this->device_) return;
        this->native_ui_=snapshot.native_ui;
        this->UpdateVisibilityContext();
        if (this->ContextVisible(this->target_) && this->target_.State().enabled)
            this->target_rings_.Draw(this->core_,this->device_,snapshot,this->target_.Settings().rings);
    }

    auto hud_runtime::Render(const hud_snapshot& incoming) -> void
    {
        startup_profile::scope timing(this->startup_profile_, "first HUD frame", !this->startup_render_recorded_ && this->device_ != nullptr);
        if (this->device_ != nullptr) this->startup_render_recorded_ = true;
        this->chat_alerts_ready_ = true;
        this->timing_ready_ = true;
        auto snapshot = incoming;
        this->layout_snapshot_ = snapshot;
        this->native_ui_ = snapshot.native_ui;
        this->UpdateVisibilityContext();
        this->frame_thread_ = ::GetCurrentThreadId();
        this->ObservePointerCapture();
        const bool settingsFailed = this->settings_writer_.HasFailed() || this->profile_writer_.HasFailed();
        if (settingsFailed && !this->settings_error_reported_ && this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
            this->core_->GetChatManager()->Write(1, false, "[XIUI+] Settings save failed; changes will be retried on the next save.");
        this->settings_error_reported_ = settingsFailed;
        const uint64_t now = ::GetTickCount64();
        this->UpdateCharacterProfile(now);
        this->UpdateProfileTransfer();
        if (this->ContextVisible(this->chat_bubbles_)) this->chat_bubbles_.Update(this->core_, this->visibility_context_.dialogue_active, now);
        else this->chat_bubbles_.Clear();
        if (now >= this->next_chat_palette_update_)
        {
            this->chat_colors_ = this->chat_palette_.Read();
            this->chat_filters_.Refresh();
            const auto timestamps = this->window_config_.TimestampMode();
            this->chat_.SetInputContext(this->core_ != nullptr ? this->core_->GetChatManager() : nullptr);
            this->chat_.SetNativeDestination(this->chat_input_.SendPrefix(), this->chat_input_.LastTeller());
            this->chat_.SetNativeTimestamps(timestamps);
            this->chat_second_.SetNativeTimestamps(timestamps);
            this->chat_.SetNativeWindowConfig(this->window_config_.ChatWindow());
            this->chat_second_.SetNativeWindowConfig(this->window_config_.ChatWindow(true));
            if (!this->ControllerNativeBusy() && this->chat_.InitializeNativeWindows(this->window_config_.ChatWindowCount())) this->SaveSettings();
            this->next_chat_palette_update_ = now + 500;
        }
        if (this->chat_colors_.available) snapshot.chat_colors = this->chat_colors_;
        this->notification_source_.Update(this->core_, this->notifications_.Center(), now);
        if (this->hud_target_pressed_ && (this->mouse_input_.Buttons() & MK_LBUTTON) == 0)
        { this->hud_target_pressed_ = false; this->hud_target_module_ = nullptr; }
        this->combat_source_.SetRules(this->combat_settings_.Rules());
        this->combat_source_.SetSongBonuses(this->combat_settings_.SongBonuses());
        this->combat_source_.Update(this->core_, now);
        this->UpdateTreasure(now);
        this->skillchain_source_.SetRules(this->combat_settings_.Rules());
        if (this->magic_burst_.State().enabled || this->chains_.State().enabled || this->actionbars_.SkillchainPredictionsEnabled()) this->skillchain_source_.Update(this->core_, now);
        else this->skillchain_source_.Clear();
        if (this->chains_.State().enabled) this->chains_source_.Update(this->core_, this->skillchain_source_, now);
        else this->chains_source_.Clear();
        this->actionbars_.SetSkillchains(&this->skillchain_source_);
        this->timing_source_.Update(this->core_, this->combat_source_, now);
        this->player_.SetTiming(&this->timing_source_); this->player_.SetSounds(&this->ui_sounds_);
        this->target_.SetTiming(&this->timing_source_); this->enemy_list_.SetTiming(&this->timing_source_);
        const auto completion = this->timing_source_.Recovery().Completion();
        const auto& timers = this->player_.TimingSettings();
        if (completion > this->recovery_completion_ && this->ContextVisible(this->player_) && this->player_.State().enabled && timers.resting &&
            timers.sound > 0 && timers.sound <= static_cast<int>(std::size(ui::sound_values)))
            this->ui_sounds_.Play(ui::sound_values[timers.sound - 1]);
        this->recovery_completion_ = completion;
        this->enemy_list_.Update(this->core_, now);
        this->experience_.Update(this->core_, now);
        this->party_source_.SetUtc(this->experience_.Utc(), now);
        this->party_source_.Update(this->core_, now, &this->combat_source_);
        this->blue_magic_.Update(now, this->ConfigPreview(this->blue_magic_));
        this->phantom_roll_.Update(now, this->ConfigPreview(this->phantom_roll_));
        this->zone_name_.Update(now, this->ConfigPreview(this->zone_name_));
        this->game_icons_.SetThemes(this->general_.StatusIconTheme(), this->general_.JobIconTheme());
        this->party_timing_source_.Update(this->party_source_.Members(), this->party_source_.Members()[0].id, &this->timing_source_, now);
        for (auto* group : {&this->party_, &this->alliance_first_, &this->alliance_second_}) group->SetTiming(&this->party_timing_source_);
        this->UpdateControllerFocus();
        this->player_cast_source_.Update(this->core_, now);
        this->cast_cost_source_.Update(this->core_, now);
        this->heal_prediction_source_.Update(this->core_, this->party_source_, this->player_cast_source_, this->cast_cost_source_, now);
        this->recast_source_.Update(this->core_, now);
        this->pet_source_.SetRules(this->combat_settings_.Rules());
        this->pet_source_.SetCharmChecks(this->pet_.CharmEstimatesShown());
        this->pet_source_.Update(this->core_, this->combat_source_, now);
        this->ready_check_.Update(this->core_, now);
        this->inventory_source_.Update(this->core_, now);
        const auto& inventoryState = this->inventory_source_.State();
        if (this->chat_.State().enabled && inventoryState.available && inventoryState.bags[0].ready)
            this->chat_.ObserveSelectedItem(this->core_, now);
        this->UpdateSatchel(now);
        this->UpdateActionBars(now);
        this->gil_source_.Update(this->core_, now);
        this->equipment_source_.Update(this->core_, this->inventory_source_.State(), now);
        this->target_.Update(this->core_);
        this->target_.UpdateDetails(this->core_, this->combat_source_, this->party_source_, now);
        if (this->experience_.NeedsSave(now) || (this->deferred_save_ != 0 && now >= this->deferred_save_)) this->SaveSettings();
        this->world_source_.Update(this->core_, now);
        if (this->minimap_.State().enabled && this->device_ != nullptr && this->ContextVisible(this->minimap_))
            this->minimap_source_.Update(this->core_, now, this->minimap_.NpcsEnabled(), this->minimap_.DistantPartyEnabled() && this->ContextVisible(this->minimap_) && this->GameWindowFocused() && !this->editing_, this->minimap_.EnemiesEnabled(), this->minimap_.PlayersEnabled(), this->minimap_.MarkerNames());
        else this->minimap_source_.Clear();
        this->notifications_.Expire(now);
        if (!this->target_mismatch_reported_ && this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
        {
            const auto* memory = this->core_->GetMemoryManager();
            const auto player = memory != nullptr ? xiui::ashita::View(memory->GetPlayer()) : nullptr;
            const bool loggedIn = player != nullptr && !player->GetIsZoning() && player->GetLoginStatus() == static_cast<uint8_t>(Ashita::FFXI::Enums::LoginStatus::LoggedIn);
            if (NativeTargetMismatchNoticeDue(memory, loggedIn, this->target_mismatch_reported_))
            {
                const char* notice = i18n::Text("[XIUI+] Ashita is reporting invalid target data. XIUI+ will ignore target selection until the data is valid. Update Ashita to restore targeting.");
                std::string encoded;
                this->core_->GetChatManager()->Write(1, false, ToGameText(notice, encoded) ? encoded.c_str() : notice);
            }
        }
        this->game_hud_.SetAvailable(snapshot.native_hud_available_mask);
        if (const auto hidden = this->general_.TakeNameplatesRequest(); hidden && this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
            this->core_->GetChatManager()->QueueCommand(-1, *hidden ? "/names off" : "/names on");
        if (const auto requested = this->general_.TakeWindowTypeRequest(); requested && !this->window_config_.SetType(*requested))
            if (this->core_ != nullptr && this->core_->GetChatManager() != nullptr)
                this->core_->GetChatManager()->Write(1, false, "[XIUI+] The client could not change Window Type.");
        const auto windowType = this->window_config_.Type();
        this->general_.UpdateWindowType(windowType);
        if (windowType) { this->native_ui_.window_type = *windowType; this->native_ui_.window_type_available = true; }
        this->chat_capture_available_ = snapshot.chat_capture_available;
        this->chat_palette_available_ = snapshot.chat_colors.available;
        auto* properties = this->core_ != nullptr ? this->core_->GetProperties() : nullptr;
        this->general_.SetClipboardOwner(properties != nullptr ? properties->GetFinalFantasyHwnd() : nullptr);
        if ((!this->chat_.State().enabled && (this->chat_.Focused() || this->chat_pointer_ != nullptr)) || (this->chat_pointer_ != nullptr && !this->chat_pointer_->WindowVisible()))
            this->ReleaseChatInput(!this->GameWindowFocused());
        if (!this->visible_ || this->device_ == nullptr)
        {
            this->cursor_renderer_.SetNativeCursorHidden(false);
            return;
        }

        if (!this->setup_.pending && this->ContextVisible(this->chat_) && this->chat_.WindowVisible() && this->chat_capture_available_ &&
            (this->game_hud_.HiddenMask() & NativeHudBit(native_hud_element::chat1)) != 0 && properties != nullptr &&
            ::GetForegroundWindow() == properties->GetFinalFantasyHwnd())
        {
            const auto* memory = this->core_->GetMemoryManager();
            const auto target = memory != nullptr ? xiui::ashita::View(memory->GetTarget()) : nullptr;
            const bool targeting = NativeTargetFlagsActive(target);
            const bool enterReleased = this->chat_activation_enter_down_ && (::GetAsyncKeyState(VK_RETURN) & 0x8000) == 0;
            this->SyncNativeChatInput(this->core_->GetChatManager(), this->native_ui_.menu_visible, targeting, enterReleased);
        }
        const auto* chatManager = this->core_ != nullptr ? this->core_->GetChatManager() : nullptr;
        const auto inputStatus = chatManager != nullptr ? chatManager->IsInputOpen() : uint8_t{0};
        this->UpdateNativeInputExposure(inputStatus, ::GetTickCount64(), inputStatus != 0 && (::GetAsyncKeyState(VK_RETURN) & 0x8000) != 0);

        D3DVIEWPORT8 viewport{};
        if (FAILED(this->device_->GetViewport(&viewport)))
            return;
        this->UpdateNativeWindows(viewport);
        this->container_renderer_.SetAppearanceTheme(this->general_.WindowStyle());
        this->design_system_.SetAppearanceTheme(this->general_.AppearanceTheme(), this->general_.Styles());
        {
            const auto appearance = this->ModuleAppearance(this->target_);
            this->target_.Settings().recipient.ApplyThemeDefaults(this->design_system_.IsXiv1Theme(ui::style_part::target));
        }
        if (!this->general_.FollowGameWindowType()) this->container_renderer_.SelectSkin(this->general_.WindowType());
        else if (this->native_ui_.window_type_available) this->container_renderer_.SelectSkin(this->native_ui_.window_type);
        this->design_system_.SetWindowPalette(this->container_renderer_.BackgroundColor());
        this->EnsureLayout(viewport);
        this->UpdateSetup();
        this->chat_.SetStackPeerVisible(this->ContextVisible(this->chat_second_));
        this->chat_second_.SetStackPeerVisible(this->ContextVisible(this->chat_));
        for (auto* chat : {&this->chat_, &this->chat_second_})
        {
            const auto appearance = this->ModuleAppearance(*chat);
            const auto scope = this->design_system_.Transform(chat->State().transform);
            chat->SetLayoutEditing(this->ConfigPreview(*chat) || (this->SetupVisible() && this->SetupModule() == &this->chat_));
            chat->UpdateCompactLayout(this->design_system_, now);
        }
        this->ResolveHudTransforms(viewport);
        this->ProcessInput(viewport);
        this->ResolveHudTransforms(viewport);
        this->chat_.SetHistoryViewport({static_cast<float>(viewport.X), static_cast<float>(viewport.Y), static_cast<float>(viewport.Width), static_cast<float>(viewport.Height)});
        this->chat_second_.SetHistoryViewport({static_cast<float>(viewport.X), static_cast<float>(viewport.Y), static_cast<float>(viewport.Width), static_cast<float>(viewport.Height)});
        this->design_system_.SetDarkBackingOpacity(this->general_.DarkBackingOpacity());
        this->container_renderer_.SetXiv1BackgroundOpacity(this->general_.Xiv1BackgroundOpacity());

        if (!this->design_system_.BeginFrame())
        {
            this->cursor_renderer_.SetNativeCursorHidden(false);
            return;
        }
        [[maybe_unused]] const render_frame_guard frameGuard{this->design_system_};
        this->game_icons_.UpdateCustomIcons();
#if defined(XIUI_ENABLE_TEST_FAULTS)
        if (this->raise_after_begin_for_testing_)
            throw std::runtime_error{"injected render failure"};
#endif

        const module_render_context context{this->design_system_, &this->container_renderer_, false, &this->game_icons_,
            {static_cast<float>(viewport.X), static_cast<float>(viewport.Y), static_cast<float>(viewport.Width), static_cast<float>(viewport.Height)}, &this->native_assets_, &this->general_.HealthFeedback()};
        const module_render_context previewContext{this->design_system_, &this->container_renderer_, true, &this->game_icons_,
            {static_cast<float>(viewport.X), static_cast<float>(viewport.Y), static_cast<float>(viewport.Width), static_cast<float>(viewport.Height)}, &this->native_assets_, &this->general_.HealthFeedback()};
        if (this->editing_) this->DrawLayoutBackground(context.Viewport());
        this->target_.BeginRenderFrame();
        this->notifications_.BeginRenderFrame();

        for (auto* module : this->modules_.All())
        {
            if (!this->editing_ && module == &this->satchel_) continue;
            if (this->SetupVisible() && module == this->SetupModule()) continue;
            if (module->HasEditableBounds() && this->ModuleDisplayed(*module))
            {
                this->design_system_.BeginContentBounds();
                {
                    const auto appearance = this->ModuleAppearance(*module);
                    const auto transform = this->design_system_.Transform(module->State().transform);
                    module->Render(snapshot, this->ConfigPreview(*module) ? previewContext : context);
                }
                const rect content = this->design_system_.EndContentBounds();
                auto& state = module->State();
                if (this->editing_)
                    state.content_bounds = {content.x - state.bounds.x, content.y - state.bounds.y, content.width, content.height};
                if (this->ModuleEditControlsVisible(*module))
                    this->design_system_.DrawEditFrame(this->MovementBounds(*module));
            }
        }
        if ((!this->editing_ || !this->config_.edit_mode) && this->ContextVisible(this->target_) && this->ContextVisible(this->world_target_scale_) && this->target_.State().enabled) this->target_.RenderWorldBar(snapshot, context);
        const bool floatingActions = this->actionbars_.FloatingWindowOpen() && !this->actionbars_.WindowFocused() && !this->actionbars_.ModalDialogOpen();
        const auto overlay = [&](auto& module) {
            const auto appearance = this->ModuleAppearance(module);
            module.RenderOverlay(context);
        };
        if (floatingActions) overlay(this->actionbars_);
        if (this->editing_)
        {
            this->DrawScaleGrips();
            this->DrawMovementToolbar(viewport);
            this->DrawNativeWindowButtons();
            this->DrawConfig(viewport);
            this->DrawColorEditor(viewport);
            this->DrawProfileOverlay(viewport);
            this->DrawChoiceInput(viewport);
            this->DrawHeaderControls(viewport);
            this->DrawSettingsSearch(viewport);
            this->DrawEditModeSwitcher(viewport);
        }
        if (this->ContextVisible(this->equipment_) && this->equipment_.ShouldRender(snapshot) && !this->ProfileSurface(viewport) && properties != nullptr && ::GetForegroundWindow() == properties->GetFinalFantasyHwnd() &&
            (!this->editing_ || (!Contains(this->ConfigVisibleBounds(), static_cast<float>(this->mouse_x_), static_cast<float>(this->mouse_y_)) &&
                (this->config_.active_color == nullptr || !Contains(this->ConfigColorBounds(viewport), static_cast<float>(this->mouse_x_), static_cast<float>(this->mouse_y_))))))
        {
            const auto appearance = this->ModuleAppearance(this->equipment_);
            this->equipment_.RenderTooltip(context, static_cast<float>(this->mouse_x_), static_cast<float>(this->mouse_y_));
        }
        if (!this->editing_)
            for (auto* chat : {&this->chat_, &this->chat_second_})
                if (this->ContextVisible(*chat) && chat->HistoryExpanded())
                {
                    const auto appearance = this->ModuleAppearance(*chat);
                    chat->RenderHistory(snapshot, context);
                }
        if (this->editing_)
        {
            this->DrawControllerConfig(viewport);
            this->DrawConfigTooltip(viewport);
        }
        if (!this->editing_ && this->ContextVisible(this->notifications_) && this->controller_surface_ == controller_surface::none &&
            !this->ControllerNativeBusy() && !this->chat_.HistoryExpanded() && !this->chat_second_.HistoryExpanded() &&
            this->ChatAt(static_cast<float>(this->mouse_x_), static_cast<float>(this->mouse_y_)) == nullptr)
            if (const auto detail = this->notifications_.DetailAt(static_cast<float>(this->mouse_x_), static_cast<float>(this->mouse_y_)))
                this->config_controls_.Tooltip(this->notifications_.Details(detail->id).c_str(), detail->bounds, viewport);
        this->DrawStatusTooltips(viewport, context);
        if (!this->editing_ && this->ContextVisible(this->satchel_) && this->satchel_.ShouldRender(snapshot))
        {
            const auto appearance = this->ModuleAppearance(this->satchel_);
            const auto transform = this->design_system_.Transform(this->satchel_.State().transform);
            this->satchel_.Render(snapshot, context);
        }
        this->DrawControllerOverlay(viewport, context);
        if (this->SatchelInputAvailable(true)) overlay(this->satchel_);
        if (!floatingActions && (this->ActionBarsInputAvailable(false, true) || this->actionbars_.FloatingWindowOpen())) overlay(this->actionbars_);
        if (this->TreasureInputAvailable(true))
        {
            const auto appearance = this->ModuleAppearance(this->treasure_);
            this->treasure_.RenderOverlay(context, this->general_.ConfigText(), static_cast<float>(this->mouse_x_), static_cast<float>(this->mouse_y_));
        }
        if (!this->editing_ && this->ModuleDisplayed(this->chat_) && this->chat_.ChannelPickerOpen())
        {
            const auto transform = this->design_system_.Transform(this->chat_.State().transform);
            const auto appearance = this->ModuleAppearance(this->chat_);
            this->chat_.RenderChannelPicker(context);
        }
        if (this->tab_menu_.Valid())
        {
            if (this->tab_menu_.NeedsTabAnchor())
            {
                const auto appearance = this->ModuleAppearance(*this->tab_menu_.Owner());
                this->tab_menu_.AnchorNewTab(this->design_system_);
            }
            this->tab_menu_.Draw(this->design_system_, this->config_controls_, ::GetTickCount64());
        }
        this->DrawSetup(snapshot, viewport);
        if (this->editing_ || this->chat_mouse_block_saved_) this->DrawCursor(viewport);
    }

    auto hud_runtime::DrawCursor(const D3DVIEWPORT8& viewport) -> void
    {
        if (!this->mouse_captured_ && !this->ChatResizing() && !this->chat_mouse_block_saved_)
            return;
        const float x = static_cast<float>(this->mouse_x_), y = static_cast<float>(this->mouse_y_);
        if (this->tab_menu_.Owner())
        {
            this->cursor_renderer_.Draw(this->design_system_, this->tab_menu_.OverRow(x, y) ? cursor_shape::hand : cursor_shape::arrow, x, y, false);
            return;
        }
        const bool actionPointer = this->ActionBarsPointerOwns(x, y);
        const auto actionEdges = actionPointer && !this->actionbars_.ModalDialogOpen() ? this->actionbars_.WindowResizeEdgesAt(x, y) : uint8_t{};
        const bool chatResize = !actionPointer && (this->ChatResizing() || (this->interaction_ == interaction::none &&
            !Contains(this->ConfigVisibleBounds(), static_cast<float>(this->mouse_x_), static_cast<float>(this->mouse_y_)) &&
            this->ChatResizeAt(static_cast<float>(this->mouse_x_), static_cast<float>(this->mouse_y_))));
        const auto edges = actionPointer ? actionEdges : this->editing_ ? this->interaction_ == interaction::resize_config ? this->config_resize_edges_ :
            this->ConfigResizeEdges(x, y) : uint8_t{};
        const bool editGrip = this->editing_ && (this->interaction_ == interaction::scale_module ||
            (!Contains(this->ConfigVisibleBounds(), x, y) && this->EditGripAt(x, y) != nullptr));
        const bool mirror = !chatResize && !editGrip &&
            (edges == (ui::resize_left | ui::resize_top) || edges == (ui::resize_right | ui::resize_bottom));
        this->cursor_renderer_.Draw(
            this->design_system_,
            actionPointer ? this->actionbars_.PointerCursor(x, y) : chatResize ? cursor_shape::resize_diagonal : this->editing_ ? this->ResolveCursorShape(viewport) : cursor_shape::arrow,
            x, y, mirror);
    }

    auto hud_runtime::FillRect(const rect& bounds, const D3DCOLOR color) const -> void
    {
        this->design_system_.FillRect(bounds, color);
    }

    auto hud_runtime::GradientRect(const rect& bounds, const D3DCOLOR leftColor, const D3DCOLOR rightColor) const -> void
    {
        this->design_system_.GradientRect(bounds, leftColor, rightColor);
    }

    auto hud_runtime::BorderRect(const rect& bounds, const D3DCOLOR color, const float thickness) const -> void
    {
        this->design_system_.BorderRect(bounds, color, thickness);
    }

    auto hud_runtime::Contains(const rect& bounds, const float x, const float y) -> bool
    {
        return x >= bounds.x && y >= bounds.y && x < bounds.x + bounds.width && y < bounds.y + bounds.height;
    }

} // namespace xiui
