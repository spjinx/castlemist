/// @file
/// @brief What the shell's "Similar models" list asks: the search for one model on a worker
///        (extract/model_similar.h) and the small pictures of what it finds.
/// @ingroup ui

#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

#include "castlemist/extract/model_similar.h"
#include "castlemist/ui/shell_map_props.h"

namespace castlemist::ui::shell {

/// One finished search.
struct SimilarFound {
    uint32_t base_id = 0;
    castlemist::extract::SimilarAnswer answer;
};

/// Searches one model at a time, below normal priority. Destroying it never waits: the
/// thread finishes the search in hand, throws the answer away and ends.
class SimilarSearch {
public:
    SimilarSearch() = default;
    ~SimilarSearch();
    SimilarSearch(const SimilarSearch&) = delete;
    SimilarSearch& operator=(const SimilarSearch&) = delete;
    /// Asks for @p base_id; only the last one asked for is answered.
    void ask(uint32_t base_id);
    /// The answer to the last ask(), once, when it is there.
    std::optional<SimilarFound> take();

private:
    struct State;
    std::shared_ptr<State> s_;
};

/// Which model's list to bring into view once it is there ("Similar models" in a menu, or a
/// click in the list), across the entries that open and load meanwhile.
class SimilarJump {
public:
    /// The user asked for @p base. @p selected is the entry on show or still loading (not the
    /// one that finished last), 0 for none or a loose file. True when @p base must be opened.
    bool ask(uint32_t base, uint32_t selected);
    /// An entry starts to load (0: a loose file, or nothing any more). Another one than was
    /// asked for ends the jump, but not one that was already on its way.
    void entry_opened(uint32_t base);
    /// The list of @p base is on show. True once, when it was the one asked for.
    bool arrived(uint32_t base);

private:
    uint32_t to_ = 0;
    bool opening_ = false;   ///< to_ was opened, and its entry_opened() has not come yet
};

/// A picture maker for the open archive (@p size pixels a side), or null without one. It
/// reads the archive's tables itself with the first picture. UI thread.
std::unique_ptr<MapPropPictures> similar_pictures(int size);

/// The line above the list: "12 similar models. 40 more have the same skeleton.", or why
/// there is none.
std::string similar_title(const castlemist::extract::SimilarAnswer& a);

} // namespace castlemist::ui::shell
