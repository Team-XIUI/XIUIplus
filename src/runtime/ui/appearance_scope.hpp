#pragma once

#include "container_renderer.hpp"

namespace xiui::ui
{
    // Apply one module's choice for layout, drawing and hit testing, then restore the HUD defaults.
    class appearance_scope
    {
    public:
        appearance_scope(design_system& design, container_renderer& containers, const int choice)
            : design_(design), containers_(containers), active_(choice == 1 || choice == 2)
        {
            if (!this->active_) return;
            this->design_theme_ = design.IsXiv1Theme() ? xiv1_appearance : native_appearance;
            this->container_theme_ = containers.AppearanceTheme();
            this->styles_ = design.Styles();
            this->background_ = containers.BackgroundColor();
            const int theme = choice == 2 ? xiv1_appearance : native_appearance;
            containers.SetAppearanceTheme(theme);
            design.SetWindowPalette(containers.BackgroundColor());
            design.SetAppearanceTheme(theme);
        }

        ~appearance_scope(void)
        {
            if (!this->active_) return;
            this->containers_.SetAppearanceTheme(this->container_theme_);
            this->design_.SetWindowPalette(this->background_);
            this->design_.SetAppearanceTheme(this->design_theme_, this->styles_);
        }
        appearance_scope(const appearance_scope&) = delete;
        auto operator=(const appearance_scope&) -> appearance_scope& = delete;
    private:
        design_system& design_;
        container_renderer& containers_;
        bool active_{};
        int design_theme_{}, container_theme_{};
        appearance_styles styles_{};
        D3DCOLOR background_{};
    };
}
