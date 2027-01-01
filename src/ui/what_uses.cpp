/// @file
/// @brief What of the game shows a file (detail/what_uses.h).

#include "detail/what_uses.h"

#include "detail/app_state.h"

#include "detail/text_names.h"

#include "castlemist/format/content_map.h"
#include "castlemist/format/content_text_names.h"

#include <set>
#include <utility>

namespace castlemist::ui {

std::vector<std::string> what_uses(const std::vector<uint32_t>& files, bool& waiting) {
    std::vector<std::string> out;
    waiting = content_map_building();
    if (waiting || !content_map_usable()) return out;
    const auto texts = cmap::text_names();
    std::set<std::string> seen;
    std::vector<cmap::ContentRef> ask;
    const auto name_of = [&](const cmap::ContentRef& r) {
        const auto name = content_name_copy(r.type, r.id);
        if (!name) ask.push_back(r);
        return name.value_or(std::string());
    };
    const auto add = [&](std::string line) {
        if (seen.insert(line).second) out.push_back(std::move(line));
    };
    for (uint32_t f : files)
        for (const cmap::ContentRef& r : cmap::users_of(f)) {
            const char* kind = cmap::named_kind(r.type);
            if (!kind || cmap::minor_kind(r.type)) continue;
            const std::string name = name_of(r);
            if (name.empty()) continue;
            std::string line = std::string(kind) + ": " + name;
            for (const cmap::ContentRef& g : cmap::granted_by(r.type, r.id))
                if (const std::string from = name_of(g); !from.empty() && from != name) {
                    line += " (from " + from + ")";
                    break;
                }
            add(std::move(line));
        }
    for (uint32_t f : files)   // gadgets, creatures, map markers
        for (const auto& n : texts->of_file(f)) add(std::string(cmap::named_kind(n.type)) + ": " + texts->text(n));
    if (!ask.empty() && g_app) {
        request_content_names(g_app->hwnd_main, ask);
        waiting = true;
    }
    return out;
}

} // namespace castlemist::ui
