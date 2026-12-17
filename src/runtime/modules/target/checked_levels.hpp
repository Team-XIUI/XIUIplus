#pragma once

#include "mob_check.hpp"
#include <algorithm>
#include <array>

namespace xiui
{
    class checked_levels
    {
        struct entry
        {
            mob_check mob{};
            uint64_t received{};
        };

        std::array<entry, 8> recent_{};
        uint32_t owner_{}, zone_{};

    public:
        template<class Alive>
        auto Update(uint32_t owner, uint32_t zone, uint64_t now, Alive alive) -> void
        {
            if (owner_ != owner || zone_ != zone) recent_ = {};
            owner_ = owner;
            zone_ = zone;
            for (auto& item : recent_)
                if (item.mob.target && (now < item.received || now - item.received >= 30000 || !alive(item.mob.index, item.mob.target)))
                    item = {};
        }

        auto Observe(const mob_check& reply, uint64_t now) -> void
        {
            if (!owner_ || !zone_ || reply.owner != owner_ || !reply.target || !reply.index) return;
            auto* slot = &recent_.front();
            for (auto& item : recent_)
            {
                if (item.mob.index == reply.index || item.mob.target == reply.target)
                {
                    item = {};
                    slot = &item;
                    break;
                }
                if (!item.mob.target || item.received < slot->received) slot = &item;
            }
            if (reply.level) *slot = {reply, now};
        }

        auto Level(uint32_t index, uint32_t id) const -> uint32_t
        {
            for (const auto& item : recent_)
                if (item.mob.index == index && item.mob.target == id) return item.mob.level;
            return 0;
        }
    };
}
