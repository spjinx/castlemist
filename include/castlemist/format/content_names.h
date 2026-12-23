/// @file
/// @brief Name codes and parent-anchored recovery for a cntc namespace table.
#pragma once

#include "castlemist/format/content_schema.h"

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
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
    size_t known_names = 0;           ///< Rows named by the known-name table.
    bool known_table_refused = false; ///< The table was malformed: none of it was used.
};

/// The recovered full names that ship with the program, one dotted name per line
/// (docs/research/gw2-content-namespaces.md says how each was found). A name is only a
/// claim: verify_namespace_names() uses it for a row whose stored code is its hash.
std::string_view known_namespace_table();

/// Split a table into its names. Nullopt (the whole table is refused) when a line is not a
/// dotted name of printable ASCII segments, is longer than 300 units, or there are more
/// than 100,000 lines. Blank lines and a final newline are allowed; "\r\n" ends a line too.
std::optional<std::vector<std::u16string>> parse_namespace_table(std::string_view text);

/// Locate the unique parentless row matching root, then try candidate segments under each
/// verified parent in breadth-first, row order. Duplicate sibling codes or multiple matching
/// spellings leave those rows blank. A parent is searched only if all its eligible candidates fit
/// the remaining work budget. The candidate list is capped before deduplication.
///
/// The names of @p known_table are tried first, each only under its own parent once that
/// parent is verified, and outside the budget: a spent budget stops the candidates, not the
/// table. A table name that does not hash to a child's code names nothing.
NamespaceVerification verify_namespace_names(std::span<const ContentNamespace> rows,
                                             std::u16string_view root,
                                             std::span<const std::u16string> candidates,
                                             size_t max_attempts = 3'000'000,
                                             std::string_view known_table = known_namespace_table());

/// Name code -> verified full name (UTF-8) for every row the known-name table names. A
/// code two rows share is left out.
std::unordered_map<std::string, std::string> known_namespace_names_by_code(
    std::span<const ContentNamespace> rows, std::u16string_view root = u"Gw2");

} // namespace castlemist::cschema
