#pragma once

#include "config/text_input.hpp"
#include "controller_input.hpp"
#include "ui/hud_transform.hpp"
#include "design_system.hpp"

namespace xiui::ui { class config_controls; class native_ui_sounds; }
namespace xiui
{
    class chat_module;

    class chat_tab_menu
    {
    public:
        enum class result { none, changed, settings, close, changed_close };
        auto Owner() const -> chat_module* { return this->owner_; }
        auto Valid() const -> bool;
        auto Open(chat_module& chat, int index, float x, float y, const D3DVIEWPORT8& viewport, float scale, ui::native_ui_sounds& sounds) -> void;
        auto ShowPresets(ui::rect anchor = {}) -> void;
        auto NeedsTabAnchor() const -> bool { return this->anchor_new_tab_; }
        auto AnchorNewTab(const ui::design_system& design) -> void;
        auto OpenCurrent(chat_module& chat, const ui::design_system& design, const D3DVIEWPORT8& viewport,
            float scale, ui::native_ui_sounds& sounds) -> void;
        auto Close() -> void;
        auto Pointer(uint32_t message, float x, float y, uint64_t now) -> result;
        auto Navigate(controller_action action, bool repeated) -> result;
        auto Key(WPARAM key, LPARAM flags, HWND window) -> result;
        auto Draw(const ui::design_system& design, const ui::config_controls& controls, uint64_t now) -> void;
        auto OverRow(float x, float y) const -> bool { return this->Hit(x, y).row >= 0; }
        auto CancelPress() -> void { this->pressed_ = {}; }

    private:
        friend struct chat_test;
        enum class command { root, filters, group, toggle, presets, add, windows, window, rename, input, save, cancel, left, right, remove, confirm, settings };
        struct item
        {
            command action{};
            std::string label, accessory;
            size_t index{};
        };
        struct panel
        {
            ui::rect bounds{};
            std::string title;
            std::vector<item> items;
            int selected{};
            auto Row(int index) const -> ui::rect;
        };
        struct hit
        {
            int level{-1}, row{-1};
            auto operator==(const hit&) const -> bool = default;
        };
        chat_module* owner_{};
        ui::native_ui_sounds* sounds_{};
        int tab_{-1}, depth_{};
        ui::hud_transform transform_{};
        ui::rect viewport_{};
        bool left_{}, anchor_new_tab_{};
        std::array<panel, 3> panels_{};
        hit hovered_{}, pressed_{};
        uint64_t hover_at_{};
        ui::text_input name_{};
        static auto ActiveTabBounds(chat_module& chat, const ui::design_system& design) -> ui::rect;
        auto PlaceRoot(ui::rect anchor, command type) -> void;
        auto Fill(panel& out, command type, size_t index = 0) -> void;
        auto UpdateHover(uint64_t now) -> void;
        auto Expand(int level) -> void;
        auto Select(hit at) -> void;
        auto Activate(hit at) -> result;
        auto Hit(float x, float y) const -> hit;
        auto Back() -> result;
    };
}
