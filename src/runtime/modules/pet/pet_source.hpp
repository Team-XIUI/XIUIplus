#pragma once

#include "combat/combat_source.hpp"
#include "mob_check.hpp"
#include "world/entity_name_colors.hpp"
#include <string_view>
#include <algorithm>

namespace xiui
{
    enum class pet_kind : size_t { avatar, jug, charm, wyvern, automaton, count };
    inline constexpr size_t pet_kind_count = static_cast<size_t>(pet_kind::count);
    inline constexpr const char* pet_kind_names[]{"Avatar / spirit", "Jug pet", "Charmed pet", "Wyvern", "Automaton"};
    inline constexpr const char* pet_kind_keys[]{"avatar", "jug", "charm", "wyvern", "automaton"};
    auto PetKind(uint8_t mainJob, uint8_t subJob, uint32_t spawnFlags, std::string_view name) -> pet_kind;
    auto PetRecast(uint32_t timer, pet_kind kind) -> bool;

    struct pet_entity
    {
        uint32_t id{}, index{}, hp{};
        float distance{};
        bool distance_known{};
        std::string name{};
        D3DCOLOR color{0xFFFFFFFF};
    };
    struct pet_snapshot
    {
        pet_entity pet{}, target{};
        uint32_t owner{}, zone{}, tp{};
        uint8_t main_job{}, sub_job{}, mp_percent{};
        pet_kind kind{pet_kind::count};
        bool ready{}, mp_known{}, tp_known{};
        uint64_t observed_since{}, estimated_expires{}, stay_recovery{};
        float pet_x{}, pet_y{};
        uint8_t bst_level{};
        bool engaged{};
        std::array<combat_status, 32> statuses{};
        size_t status_count{};
    };
    class pet_source
    {
    public:
        auto Clear(void) -> void { this->state_ = {}; this->next_update_ = 0; this->charm_ = {}; this->recent_check_ = {}; this->stay_ = {}; }
        auto SetRules(server_rules value) -> void { if (this->rules_ != value) { this->Clear(); this->rules_ = value; } }
        auto SetBonusCharisma(float value) -> void { this->bonus_charisma_ = std::clamp(value, 0.0f, 500.0f); }
        auto SetCharmChecks(bool enabled) -> void { this->charm_checks_ = enabled; }
        auto HandlePacket(IAshitaCore* core, uint16_t id, std::span<const uint8_t> data, uint64_t now, const combat_action_packet* action) -> bool;
        auto HandleOutgoingPacket(IAshitaCore* core, uint16_t id, std::span<const uint8_t> data, uint64_t now, bool injected) -> void;
        auto Update(IAshitaCore* core, const combat_source& combat, uint64_t now) -> void;
        auto State(void) const -> const pet_snapshot& { return this->state_; }
        auto Resources(void) const -> IResourceManager* { return this->resources_; }
    private:
#if defined(XIUI_ENABLE_PARITY_TESTS)
        friend struct pet_hud_test;
#endif
        pet_snapshot state_{};
        uint64_t next_update_{};
        IResourceManager* resources_{};
        server_rules rules_{};
        float bonus_charisma_{};
        bool charm_checks_{};
        struct stay_observation
        {
            uint64_t next{}, interval{};
            uint32_t hp{};
            float x{}, y{};
        } stay_{};
        auto ObserveStay(const combat_action& action, uint64_t now) -> void;
        auto UpdateStay(pet_snapshot& sample, bool same, uint64_t now) -> void;
        struct charm_observation
        {
            uint32_t target{}, index{}, owner{}, zone{}, level{}, gear{};
            uint8_t main_job{}, sub_job{};
            int player_level{}, charisma{};
            float bonus_charisma{};
            uint64_t attempted{}, started{}, familiar_bonus{};
            bool check_pending{}, check_owned{};
        } charm_{};
        struct recent_check
        {
            mob_check mob{};
            uint32_t zone{};
            uint64_t at{};
        } recent_check_{};
        auto RecentLevel(uint32_t owner, uint32_t zone, uint32_t target, uint32_t index, uint64_t now) const -> uint32_t;
        auto BeginCharm(IAshitaCore* core, uint32_t target, uint32_t index, uint64_t now, bool confirmed = false) -> bool;
        auto ObserveAction(const combat_action& action, uint64_t now) -> void;
        auto ObserveCheck(std::span<const uint8_t> data, uint64_t now) -> bool;
        auto Publish(pet_snapshot sample, uint64_t now) -> void;
    };
}
