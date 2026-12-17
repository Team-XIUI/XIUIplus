#pragma once

#include "design_system.hpp"

#include <algorithm>

namespace xiui
{
    struct bubble_placement
    {
        ui::hud_transform transform{};
        ui::rect bounds{};
        bool tail{};
    };

    inline auto PlacePinnedDialogue(const ui::rect& viewport, const ui::hud_transform& scale, const float width, const float height,
        const float horizontal, const float vertical) -> bubble_placement
    {
        if (viewport.width <= 8 || viewport.height <= 8 || width <= 0 || height <= 0 || scale.x <= 0 || scale.y <= 0) return {};
        const float fit = std::min({1.0f, (viewport.width - 8) / (width * scale.x), (viewport.height - 8) / (height * scale.y)});
        const float x = viewport.x + 4 + std::max(0.0f, viewport.width - 8 - width * scale.x * fit) * horizontal / 100;
        const float y = viewport.y + 4 + std::min((viewport.height - 8) * vertical / 100,
            std::max(0.0f, viewport.height - 8 - height * scale.y * fit));
        return {ui::hud_transform::At(x, y, scale.x * fit, scale.y * fit), {x, y, width, height}, false};
    }

    inline auto PlaceBubble(const ui::rect& viewport, const ui::hud_transform& scale, const float width, const float height,
        const float headX, const float headY, const float offset, const bool projected, const bool dialogue) -> bubble_placement
    {
        if ((!projected && !dialogue) || viewport.width <= 8 || viewport.height <= 8 || width <= 0 || height <= 0) return {};
        const float x = projected ? headX : viewport.x + viewport.width / 2;
        const float y = projected ? headY : viewport.y;
        const float fit = std::min({1.0f, (viewport.width - 8) / (width * scale.x), (viewport.height - 8) / (height * scale.y)});
        const auto transform = ui::hud_transform::At(x, y, scale.x * fit, scale.y * fit);
        const auto safe = transform.Inverse(ui::rect{viewport.x + 4, viewport.y + 4, viewport.width - 8, viewport.height - 8});
        const float top = y - offset - height;
        if (!dialogue && top < safe.y) return {};
        const auto left = std::clamp(x - width / 2, safe.x, safe.x + std::max(0.0f, safe.width - width));
        const auto clamped = std::clamp(top, safe.y, safe.y + std::max(0.0f, safe.height - height));
        return {transform, {left, clamped, width, height}, projected && clamped == top && width >= 16};
    }
}
