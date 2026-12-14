#pragma once

#include "ashita_compat.hpp"

#include <cstdint>

namespace xiui
{
    struct native_target_selection
    {
        bool subtarget{};
        uintptr_t action_callback{}, cancel_callback{};
        bool mismatch{};
    };

    inline auto NativeTargetSelectionActive(const native_target_selection& state) -> bool
    {
        // Action flags and IDs can outlive selection; the client clears its callbacks on completion.
        return state.subtarget || state.action_callback != 0 || state.cancel_callback != 0;
    }

    // A stale Ashita offset can return unrelated data for every target field.
    inline auto NativeTargetPlausible(const uint32_t index, const uint8_t subtarget) -> bool
    {
        return index <= UINT16_MAX && subtarget <= 1;
    }

    template<typename Target>
    inline auto NativeTargetPlausible(const Target& target) -> bool
    {
        return target != nullptr && NativeTargetPlausible(target->GetTargetIndex(0), target->GetIsSubTargetActive());
    }

    struct native_target_indices
    {
        uint32_t main{}, subtarget{};
    };

    template<typename Target>
    inline auto ReadNativeTargetIndices(const Target& target) -> native_target_indices
    {
        if (target == nullptr) return {};
        const auto selecting = target->GetIsSubTargetActive();
        const auto cursor = target->GetTargetIndex(0);
        if (!NativeTargetPlausible(cursor, selecting)) return {};
        if (!selecting) return {cursor, 0};
        // Ashita keeps <t> in slot 1 while the cursor in slot 0 selects <st>.
        const auto main = target->GetTargetIndex(1);
        if (!NativeTargetPlausible(main, selecting)) return {};
        return {main, cursor != main ? cursor : 0u};
    }

    template<typename Target>
    inline auto NativeTargetFlagsActive(const Target& target) -> bool
    {
        if (target == nullptr) return false;
        const auto subtarget = target->GetIsSubTargetActive();
        return NativeTargetPlausible(target->GetTargetIndex(0), subtarget) && (subtarget != 0 || target->GetActionTargetActive() != 0);
    }

    template<typename Memory>
    inline auto NativeTargetMismatch(const Memory* memory) -> bool
    {
        const auto target = memory != nullptr ? xiui::ashita::View(memory->GetTarget()) : nullptr;
        return target != nullptr && !NativeTargetPlausible(target);
    }

    template<typename Memory>
    inline auto NativeTargetMismatchNoticeDue(const Memory* memory, const bool loggedIn, bool& reported) -> bool
    {
        if (reported || !loggedIn || !NativeTargetMismatch(memory)) return false;
        reported = true;
        return true;
    }

    template<typename Target>
    inline auto ReadNativeTargetSelection(const Target& target) -> native_target_selection
    {
        if (target == nullptr) return {};
        const auto subtarget = target->GetIsSubTargetActive();
        if (!NativeTargetPlausible(target->GetTargetIndex(0), subtarget)) return {.mismatch = true};
        return {subtarget != 0, target->GetActionCallback(), target->GetCancelCallback()};
    }

    template<typename Memory>
    inline auto NativeTargetSelectionActive(const Memory* memory) -> bool
    {
        const auto target = memory != nullptr ? xiui::ashita::View(memory->GetTarget()) : nullptr;
        return NativeTargetSelectionActive(ReadNativeTargetSelection(target));
    }
}
