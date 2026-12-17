#pragma once

#include "chat_editor.hpp"
#include "chat_token.hpp"

#include <unordered_map>

namespace xiui
{
    // Macro lines stay editable UTF-8. Only dictionary entries become game tokens at execution.
    class macro_phrases
    {
    public:
        auto Load(const std::vector<chat_completion>& entries) -> void
        {
            this->tokens_.clear();
            this->options_.clear();
            for (const auto& entry : entries)
            {
                if (entry.kind != chat_completion_kind::auto_translate || entry.label.empty() ||
                    entry.label.find("]]") != std::string::npos || entry.value.size() != 6 || !ChatTokenSize(entry.value, 0)) continue;
                const auto tag = "[[AT:" + entry.label + "]]";
                if (this->tokens_.try_emplace(tag, entry.value).second)
                    this->options_.push_back({entry.label, tag, entry.kind});
            }
        }
        auto Options(void) const -> const std::vector<chat_completion>& { return this->options_; }
        auto Expand(std::string& line) const -> bool
        {
            auto start = line.find("[[AT:");
            while (start != std::string::npos)
            {
                const auto end = line.find("]]", start + 5);
                if (end == std::string::npos) return false;
                const auto token = this->tokens_.find(line.substr(start, end + 2 - start));
                if (token == this->tokens_.end()) return false;
                line.replace(start, end + 2 - start, token->second);
                start = line.find("[[AT:", start + token->second.size());
            }
            return true;
        }
    private:
        std::unordered_map<std::string, std::string> tokens_;
        std::vector<chat_completion> options_;
    };
}
