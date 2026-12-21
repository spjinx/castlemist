/// @file
/// @brief Offline word sources for content namespace verification.
#pragma once

#include "castlemist/format/content_names.h"

#include <cstddef>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace castlemist::extract {

/// Retains unique candidate segments up to a fixed limit, in source insertion order.
/// Add all sources once for literal segments, then optionally replay them for variants.
class NamespaceCandidates {
public:
    explicit NamespaceCandidates(size_t limit = cschema::kNamespaceCandidateLimit);

    /// One ASCII label or phrase. Long and non-ASCII labels are skipped.
    void add(std::string_view label);
    void add(std::wstring_view label);

    /// Preserve spaces in curated editor phrases as well as extracting identifiers.
    void add_devtool_words();

    void begin_variants() { variants_ = true; }

    const std::vector<std::u16string>& words() const { return words_; }
    bool limited() const { return limited_; }

private:
    void add_word(std::string_view word);

    bool variants_ = false;
    size_t limit_;
    bool limited_ = false;
    std::set<std::u16string, std::less<>> seen_;
    std::vector<std::u16string> words_;
};

void add_namespace_schema_words(NamespaceCandidates& out,
                                std::span<const cschema::ContentTypeInfo> type_infos);
void add_namespace_guess_words(NamespaceCandidates& out);
void add_namespace_string_words(NamespaceCandidates& out, std::span<const std::wstring> strings);

} // namespace castlemist::extract
