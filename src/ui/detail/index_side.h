/// @file
/// @brief What the window keeps in memory of the open index, read in one go (index_ui.cpp).

#pragma once

#include "index_columns.h"

#include <atomic>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace castlemist::ui {

/// The words the index has for its models, by base id: some 100,000, so in one string.
struct ModelWords {
    std::vector<std::pair<uint32_t, uint32_t>> at;   ///< base id, where its words start
    std::string text;                                ///< each ends with a zero
    /// Null for a model without words.
    const char* of(uint32_t base) const;
};

/// The open index's words. Empty when none may answer. Any thread.
ModelWords read_model_words();
/// Puts them in the list and the search (window's thread).
void set_model_words(ModelWords words);

struct IndexSide {
    IndexColumns columns;
    std::unordered_map<uint32_t, std::wstring> asset_paths;   ///< model base id -> developer path
    ModelWords words;
};

/// Reads the open index (castlemist::db). Any thread. Ends early, with part of it, once
/// @p stop is set.
IndexSide read_index_side(const std::atomic<bool>* stop = nullptr);

} // namespace castlemist::ui
