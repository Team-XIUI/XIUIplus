#pragma once

#include <Windows.h>
#include <cstdint>

namespace xiui
{
    enum class wheel_surface { options, sidebar, profiles, search, choice, log, history, completion, channel, bags, grid, picker };

    class wheel_input
    {
    public:
        auto Steps(const wheel_surface surface, const WPARAM value, const uint64_t now = ::GetTickCount64()) -> int
        {
            const int delta = static_cast<short>(HIWORD(value));
            // Trackpads send fractions of a notch. Never carry them across surfaces or gestures.
            if (surface != this->surface_ || now - this->last_ > 500 || this->remainder_ * delta < 0)
                this->remainder_ = 0;
            this->surface_ = surface;
            this->last_ = now;
            const int total = this->remainder_ + delta;
            this->remainder_ = total % WHEEL_DELTA;
            return total / WHEEL_DELTA;
        }

    private:
        wheel_surface surface_{};
        int remainder_{};
        uint64_t last_{};
    };
}
