/// @file
/// @brief Name codes and parent-anchored recovery for a cntc namespace table.
#pragma once

#include "castlemist/format/content_schema.h"

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace castlemist::cschema {

/// First five base64 characters of the client's folded SHA-256 (UTF-16LE input).
std::u16string mangle_name(std::u16string_view full);

inline constexpr size_t kNamespaceCandidateLimit = 32'768;
inline constexpr size_t kNamespaceSegmentLimit = 64;

struct NamespaceVerification {
    std::vector<std::u16string> names;  ///< Indexed by namespace row. Empty means unverified.
    std::vector<bool> has_verified_child;  ///< Indexed by namespace row.
    size_t attempts = 0;
    size_t ambiguous_rows = 0;
    double expected_incidental_matches = 0.0;  ///< Sum of attempts times sibling codes / 2^30.
    bool candidate_limit_reached = false;
    bool attempt_budget_limited = false;
    bool name_length_limited = false;
};

/// Locate the unique parentless row matching root, then try candidate segments under each
/// verified parent in breadth-first, row order. Duplicate sibling codes or multiple matching
/// spellings leave those rows blank. A parent is searched only if all its eligible candidates fit
/// the remaining work budget. The candidate list is capped before deduplication.
NamespaceVerification verify_namespace_names(std::span<const ContentNamespace> rows,
                                             std::u16string_view root,
                                             std::span<const std::u16string> candidates,
                                             size_t max_attempts = 3'000'000);

} // namespace castlemist::cschema
