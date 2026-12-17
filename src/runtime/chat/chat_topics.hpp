#pragma once

#include <cstdint>

namespace xiui
{
    // Persisted bit positions. Append new filters at the end.
    enum class chat_topic : uint8_t
    {
        say, shout, yell, emotes, party, tell, ls1, ls2, unity, assist_e, assist_j, other_chat,
        combat, system, npc, damage, healing, magic, abilities, drops, treasure, gil, synthesis, gathering, count
    };

    constexpr auto TopicBit(const chat_topic topic) -> uint32_t { return 1u << static_cast<unsigned>(topic); }

    constexpr uint32_t conversation_topics = TopicBit(chat_topic::combat) - 1;
    constexpr uint32_t all_topics = TopicBit(chat_topic::count) - 1;
    constexpr uint32_t loot_topics = TopicBit(chat_topic::drops) | TopicBit(chat_topic::treasure) | TopicBit(chat_topic::gil);
    constexpr uint32_t crafting_topics = TopicBit(chat_topic::synthesis) | TopicBit(chat_topic::gathering);
}
