#include "castlemist/format/content_names.h"

#include "castlemist/core/sha256.h"

#include <algorithm>
#include <array>
#include <unordered_map>

namespace castlemist::cschema {
namespace {

constexpr std::u16string_view kBase64 =
    u"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
constexpr size_t kMaxFullName = 300;
constexpr size_t kMaxTableNames = 100'000;

bool valid_segment(std::u16string_view word) {
    return !word.empty() && word.size() <= kNamespaceSegmentLimit &&
           word.front() != u' ' && word.back() != u' ' &&
           std::none_of(word.begin(), word.end(), [](char16_t ch) { return ch < 0x20 || ch == '.'; });
}

} // namespace

std::optional<std::vector<std::u16string>> parse_namespace_table(std::string_view text) {
    std::vector<std::u16string> names;
    while (!text.empty()) {
        const size_t end = text.find('\n');
        std::string_view line = text.substr(0, end);
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.empty()) continue;
        if (line.size() > kMaxFullName || names.size() == kMaxTableNames) return std::nullopt;
        std::u16string name;
        name.reserve(line.size());
        for (const char c : line) {
            if (c < 0x20 || c > 0x7e) return std::nullopt;
            name.push_back(static_cast<char16_t>(c));
        }
        // Every segment must be one the search itself would accept.
        for (std::u16string_view rest = name;;) {
            const size_t dot = rest.find(u'.');
            if (!valid_segment(rest.substr(0, dot))) return std::nullopt;
            if (dot == std::u16string_view::npos) break;
            rest.remove_prefix(dot + 1);
        }
        names.push_back(std::move(name));
    }
    return names;
}

std::u16string mangle_name(std::u16string_view full) {
    core::Sha256 hash;
    std::array<uint8_t, 64> bytes;
    while (!full.empty()) {
        const size_t count = std::min(full.size(), bytes.size() / 2);
        for (size_t i = 0; i < count; ++i) {
            bytes[2 * i] = static_cast<uint8_t>(full[i]);
            bytes[2 * i + 1] = static_cast<uint8_t>(full[i] >> 8);
        }
        hash.update(bytes.data(), 2 * count);
        full.remove_prefix(count);
    }

    const auto digest = hash.finish();
    uint64_t folded = 0xcbf29ce484222325;
    for (size_t i = 0; i < digest.size(); i += 4) {
        uint32_t word = uint32_t{digest[i]} | (uint32_t{digest[i + 1]} << 8) |
                        (uint32_t{digest[i + 2]} << 16) | (uint32_t{digest[i + 3]} << 24);
        // Each round xors the remaining word, including every bit above its low byte.
        for (int shift = 0; shift < 4; ++shift) {
            folded = (folded ^ word) * 0x100000001b3;
            word >>= 8;
        }
    }

    // Only the first 30 bits of the little-endian byte stream survive base64 truncation.
    const auto a = static_cast<uint8_t>(folded);
    const auto b = static_cast<uint8_t>(folded >> 8);
    const auto c = static_cast<uint8_t>(folded >> 16);
    const auto d = static_cast<uint8_t>(folded >> 24);
    return {kBase64[a >> 2], kBase64[((a & 3) << 4) | (b >> 4)],
            kBase64[((b & 15) << 2) | (c >> 6)], kBase64[c & 63], kBase64[d >> 2]};
}

NamespaceVerification verify_namespace_names(std::span<const ContentNamespace> rows,
                                             std::u16string_view root,
                                             std::span<const std::u16string> candidates,
                                             size_t max_attempts, std::string_view known_table) {
    NamespaceVerification result;
    result.names.resize(rows.size());
    result.has_verified_child.resize(rows.size());
    if (!valid_segment(root)) return result;

    const auto root_code = mangle_name(root);
    size_t root_row = rows.size();
    for (size_t i = 0; i < rows.size(); ++i) {
        if (rows[i].parent_index || rows[i].name_code != root_code) continue;
        if (root_row != rows.size()) return result;
        root_row = i;
    }
    if (root_row == rows.size()) return result;

    std::vector<std::u16string_view> words;
    result.candidate_limit_reached = candidates.size() > kNamespaceCandidateLimit;
    for (const auto& candidate : candidates.first(std::min(candidates.size(),
                                                          kNamespaceCandidateLimit))) {
        if (valid_segment(candidate)) words.push_back(candidate);
    }
    std::sort(words.begin(), words.end());
    words.erase(std::unique(words.begin(), words.end()), words.end());

    // Known names by parent: "A.B.C" is tried as segment "C" once "A.B" is verified.
    const auto table = parse_namespace_table(known_table);
    result.known_table_refused = !table;
    std::unordered_map<std::u16string_view, std::vector<std::u16string_view>> known;
    if (table) {
        for (const std::u16string& name : *table) {
            const size_t dot = name.rfind(u'.');
            if (dot == std::u16string::npos) continue;  // a root: only @p root anchors the walk
            const std::u16string_view view = name;
            known[view.substr(0, dot)].push_back(view.substr(dot + 1));
        }
    }

    std::vector<std::vector<size_t>> children(rows.size());
    for (size_t i = 0; i < rows.size(); ++i) {
        const auto parent = rows[i].parent_index;
        const auto& code = rows[i].name_code;
        if (parent && *parent < rows.size() && code.size() == 5 &&
            code.find_first_not_of(kBase64) == std::u16string::npos) {
            children[*parent].push_back(i);
        }
    }

    struct Match {
        std::u16string_view word;
        bool ambiguous = false;
        bool from_table = false;
    };

    result.names[root_row] = root;
    std::vector<size_t> queue{root_row};
    for (size_t at = 0; at < queue.size(); ++at) {
        const size_t index = queue[at];
        const auto& siblings = children[index];
        if (siblings.empty()) continue;
        const auto known_here = known.find(result.names[index]);
        const bool any_known = known_here != known.end();
        if (!any_known && (words.empty() || result.attempt_budget_limited)) continue;

        std::u16string full = result.names[index] + u'.';
        const size_t prefix = full.size();
        if (prefix >= kMaxFullName) {
            result.name_length_limited = true;
            continue;
        }
        const size_t max_segment = kMaxFullName - prefix;
        size_t eligible = words.size();
        if (max_segment < kNamespaceSegmentLimit) {
            eligible = std::count_if(words.begin(), words.end(), [max_segment](auto word) {
                return word.size() <= max_segment;
            });
            result.name_length_limited |= eligible < words.size();
        }
        // Once a parent's candidates do not fit the budget, no later parent gets any:
        // only the table goes on.
        if (!result.attempt_budget_limited && eligible > max_attempts - result.attempts)
            result.attempt_budget_limited = true;
        const bool try_words = !result.attempt_budget_limited && eligible > 0;
        if (!try_words && !any_known) continue;

        std::unordered_map<std::u16string_view, Match> matches;
        matches.reserve(siblings.size());
        for (size_t child : siblings) {
            auto [it, inserted] = matches.try_emplace(rows[child].name_code);
            if (!inserted) it->second.ambiguous = true;
        }
        const auto try_word = [&](std::u16string_view word, bool from_table) {
            if (word.size() > max_segment) return;
            full.resize(prefix);
            full.append(word);
            if (!from_table) ++result.attempts;
            const auto it = matches.find(mangle_name(full));
            if (it == matches.end()) return;
            auto& match = it->second;
            if (match.word == word) return;  // the table and the candidates agree
            match.ambiguous |= !match.word.empty();
            match.word = word;
            match.from_table = from_table;
        };
        // Each hashed spelling can hit any distinct sibling code by chance.
        if (any_known) {
            result.expected_incidental_matches +=
                static_cast<double>(known_here->second.size()) * matches.size() * 0x1p-30;
            for (const auto word : known_here->second) try_word(word, true);
        }
        if (try_words) {
            result.expected_incidental_matches +=
                static_cast<double>(eligible) * matches.size() * 0x1p-30;
            for (const auto word : words) try_word(word, false);
        }
        for (size_t child : siblings) {
            const auto& match = matches.at(rows[child].name_code);
            if (match.word.empty()) continue;
            if (match.ambiguous) {
                ++result.ambiguous_rows;
                continue;
            }
            result.names[child] = result.names[index] + u'.';
            result.names[child].append(match.word);
            result.has_verified_child[index] = true;
            result.known_names += match.from_table;
            queue.push_back(child);
        }
    }
    return result;
}

std::unordered_map<std::string, std::string> known_namespace_names_by_code(
    std::span<const ContentNamespace> rows, std::u16string_view root) {
    const auto verified = verify_namespace_names(rows, root, {}, 0);
    std::unordered_map<std::string, std::string> out;
    std::unordered_map<std::u16string_view, int> uses;
    for (const auto& row : rows) ++uses[row.name_code];
    for (size_t i = 0; i < rows.size(); ++i) {
        const auto& name = verified.names[i];
        if (name.empty() || uses[rows[i].name_code] != 1) continue;
        out.emplace(std::string(rows[i].name_code.begin(), rows[i].name_code.end()),
                    std::string(name.begin(), name.end()));  // table names are ASCII
    }
    return out;
}

} // namespace castlemist::cschema
