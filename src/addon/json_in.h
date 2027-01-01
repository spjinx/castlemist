/// @file
/// @brief Reading JSON that somebody else's program wrote.
#pragma once

#include <nlohmann/json.hpp>

#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace castlemist::addon {

/// @p text as JSON, nested at most 32 deep (what walks it may then call itself). Never throws.
inline std::optional<nlohmann::json> read_json(std::string_view text, std::string& error) {
    using json = nlohmann::json;
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
    try {
        return json::parse(text.begin(), text.end(), [](int depth, json::parse_event_t, json&) {
            if (depth > 32) throw std::runtime_error("nested too deeply");
            return true;
        });
    } catch (const json::parse_error& e) {
        error = "it is not valid JSON (at byte " + std::to_string(e.byte) + ")";
    } catch (const std::exception& e) {
        error = std::string("it is not valid JSON (") + e.what() + ")";
    }
    return std::nullopt;
}

} // namespace castlemist::addon
