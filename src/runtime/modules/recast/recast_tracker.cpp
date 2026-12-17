#include "recast_tracker.hpp"

#include <algorithm>
#include <cmath>
#include <charconv>
#include <cstdio>

namespace xiui
{
    auto recast_entry::Remaining(const uint64_t now) const -> float
    { return this->ready || now >= this->expires ? 0 : static_cast<float>(this->expires - now) / 1000; }

    auto recast_entry::Progress(const uint64_t now) const -> float
    { return this->ready ? 1 : this->duration > 0 ? 1 - std::clamp(this->Remaining(now) / this->duration, 0.0f, 1.0f) : 0; }

    auto recast_entry::Visible(const uint64_t now, const float readySeconds) const -> bool
    { return !this->ready || (readySeconds > 0 && now < this->ready_at + static_cast<uint64_t>(readySeconds * 1000)); }

    auto named_timers::Command(std::string_view args, const uint64_t now) -> bool
    {
        while (!args.empty() && args.front() == ' ') args.remove_prefix(1);
        while (!args.empty() && args.back() == ' ') args.remove_suffix(1);
        if (args == "clear") { this->entries_.clear(); return true; }
        const auto at = args.find(' ');
        if (at == std::string_view::npos) return false;
        const auto action = args.substr(0, at);
        auto name = args.substr(at + 1);
        while (!name.empty() && name.front() == ' ') name.remove_prefix(1);
        if (name.empty() || name.size() > 96 || std::any_of(name.begin(), name.end(), [](unsigned char c) { return c < 32; })) return false;

        std::erase_if(this->entries_, [now](const auto& entry) { return entry.expires <= now; });
        auto it = std::find_if(this->entries_.begin(), this->entries_.end(), [&](const auto& entry) { return entry.name == name; });
        if (action == "stop")
        {
            if (it != this->entries_.end()) this->entries_.erase(it);
            return true;
        }
        unsigned seconds{};
        const auto end = action.data() + action.size();
        const auto parsed = std::from_chars(action.data(), end, seconds);
        if (parsed.ec != std::errc{} || parsed.ptr != end || !seconds || seconds > 86400) return false;
        if (it == this->entries_.end())
        {
            if (this->entries_.size() >= 32) return false;
            this->entries_.emplace_back();
            it = this->entries_.end() - 1;
            it->kind = recast_kind::timer; it->name = name;
        }
        it->duration = static_cast<float>(seconds);
        it->started = now;
        it->expires = now + seconds * 1000ULL;
        return true;
    }

    auto recast_tracker::Observe(const recast_sample& sample, const uint64_t now) -> void
    {
        if (!std::isfinite(sample.remaining) || sample.remaining <= 0 || sample.remaining > 86400 || sample.name.empty()) return;
        auto found = std::find_if(this->entries_.begin(), this->entries_.end(), [&](const auto& entry) {
            return entry.kind == sample.kind && entry.id == sample.id;
        });
        if (found == this->entries_.end())
        {
            this->entries_.push_back({});
            found = this->entries_.end() - 1;
            found->kind = sample.kind; found->id = sample.id;
            found->started = now;
        }
        auto& entry = *found;
        const bool restarted = entry.ready || sample.remaining > entry.Remaining(now) + 0.5f;
        if (restarted) { entry.duration = 0; entry.started = now; }
        entry.duration = sample.charge_duration > 0 ? sample.charge_duration : std::max(entry.duration, sample.remaining);
        entry.name = sample.name; entry.charges = sample.charges; entry.maximum_charges = sample.maximum_charges;
        entry.expires = now + static_cast<uint64_t>(std::ceil(sample.remaining * 1000));
        entry.sampled = now; entry.ready = false; entry.ready_at = 0;
    }

    auto recast_tracker::FinishSample(const uint64_t now) -> void
    {
        for (auto& entry : this->entries_)
            if (entry.sampled != now && !entry.ready)
            {
                entry.ready = true; entry.ready_at = now;
                entry.charges = entry.maximum_charges;
            }
        std::erase_if(this->entries_, [now](const auto& entry) { return entry.ready && now >= entry.ready_at + 30000; });
    }

    auto FormatRecastTime(const float seconds, const bool tenths) -> std::string
    {
        const float remaining = std::isfinite(seconds) ? std::max(0.0f, seconds) : 0;
        char text[32]{};
        const auto whole = static_cast<unsigned>(std::ceil(remaining));
        if (whole >= 3600) std::snprintf(text, sizeof(text), "%u:%02u:%02u", whole / 3600, (whole / 60) % 60, whole % 60);
        else if (whole >= 60) std::snprintf(text, sizeof(text), "%u:%02u", whole / 60, whole % 60);
        else if (tenths) std::snprintf(text, sizeof(text), "%.1f", std::ceil(remaining * 10) / 10);
        else std::snprintf(text, sizeof(text), "%u", whole);
        return text;
    }
}
