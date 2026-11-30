#pragma once

#include "ashita_compat.hpp"

#include <cstdint>

namespace xiui
{
    struct native_target_selection
    {
        bool subtarget{};
        uintptr_t action_callback{}, cancel_callback{};
    };

    inline auto NativeTargetSelectionActive(const native_target_selection& state) -> bool
    {
        // Action flags and IDs can outlive selection; the client clears its callbacks on completion.
        return state.subtarget || state.action_callback != 0 || state.cancel_callback != 0;
    }

    // The client writes the main target index only from a 16-bit entity index and the subtarget flag only as 0 or 1.
    // Other values mean Ashita's target offset does not match this client, so the block is not the client's target.
    inline auto NativeTargetPlausible(const uint32_t index, const uint8_t subtarget) -> bool
    {
        return index <= 0xFFFF && subtarget <= 1;
    }

    template<typename Target>
    inline auto NativeTargetPlausible(const Target& target) -> bool
    {
        return target != nullptr && NativeTargetPlausible(target->GetTargetIndex(0), target->GetIsSubTargetActive());
    }

    // The subtarget or action-target flag of a block the client wrote; guards that refuse input while either is set.
    template<typename Target>
    inline auto NativeTargetFlagsActive(const Target& target) -> bool
    {
        return NativeTargetPlausible(target) && (target->GetIsSubTargetActive() != 0 || target->GetActionTargetActive() != 0);
    }

    template<typename Memory>
    inline auto NativeTargetMismatch(const Memory* memory) -> bool
    {
        const auto target = memory != nullptr ? xiui::ashita::View(memory->GetTarget()) : nullptr;
        return target != nullptr && !NativeTargetPlausible(target);
    }

    // True once per session: the first time after login that the target block fails the check above.
    template<typename Memory>
    inline auto NativeTargetMismatchNoticeDue(const Memory* memory, const bool loggedIn, bool& reported) -> bool
    {
        if (reported || !loggedIn || !NativeTargetMismatch(memory)) return false;
        return reported = true;
    }

    template<typename Memory>
    inline auto NativeTargetSelectionActive(const Memory* memory) -> bool
    {
        const auto target = memory != nullptr ? xiui::ashita::View(memory->GetTarget()) : nullptr;
        if (!NativeTargetPlausible(target)) return false;
        return NativeTargetSelectionActive(native_target_selection{target->GetIsSubTargetActive() != 0,
            target->GetActionCallback(), target->GetCancelCallback()});
    }
}
