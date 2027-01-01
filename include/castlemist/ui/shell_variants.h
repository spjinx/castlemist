/// @file
/// @brief The looks of the model on show (extract/model_looks.h) as one list, and putting one on in the
///        3D views.
///
/// A look by parts is a clip: picking it plays that clip, and the parts follow. A look by materials is
/// another load of the same file. The two do not touch each other: a model can wear its winter materials
/// and hold its red sword. Row 0 is the model as it opens.
/// @ingroup ui

#pragma once

#include "castlemist/extract/model_looks.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace castlemist::ui {
class ToolWorker;
}

namespace castlemist::ui::shell {

/// @brief One line of the Variants list.
struct LookRow {
    enum class Kind { AsItIs, Parts, Materials };
    Kind kind = Kind::AsItIs;
    std::string name;     ///< "Red"
    std::string detail;   ///< the file's own name when it says something else
    std::string tip;
    bool chosen = false;
    bool operator==(const LookRow&) const = default;
};

/// @brief The rows for what a model has; empty when there is nothing to pick. Of @p clip only the look it
///        shows counts. @p with_parts: false for a gadget, whose States are the same clips.
std::vector<LookRow> look_rows(const castlemist::extract::PartLooks& parts, const std::vector<castlemist::extract::MaterialSet>& sets,
                                     int clip, uint64_t material_set, bool with_parts = true);

/// @brief Follows the model on show. UI thread; another set of materials is loaded on a worker.
class VariantFollower {
public:
    VariantFollower();
    ~VariantFollower();
    VariantFollower(const VariantFollower&) = delete;
    VariantFollower& operator=(const VariantFollower&) = delete;

    /// Looks at the model on show; true when the rows, a tick or `busy` are others than before.
    bool refresh(bool with_parts = true);
    const std::vector<LookRow>& rows() const { return rows_; }
    /// Puts row @p row on. The one that is on already: back to as it is, of its kind.
    void pick(int row);
    /// A set of materials is on its way.
    bool busy() const { return wanted_ != kNone; }
    /// Why the last one did not come; "" when it did.
    const std::string& trouble() const { return trouble_; }

private:
    static constexpr uint64_t kNone = ~uint64_t{0};
    void wear(uint64_t token);
    void hold(int look);
    void read(const std::shared_ptr<ModelPreview>& model);

    std::unique_ptr<ToolWorker> worker_;                      ///< made with the first set that is picked
    std::weak_ptr<const ModelPreview> model_;
    castlemist::extract::PartLooks parts_;
    std::vector<castlemist::extract::MaterialSet> sets_;
    std::vector<LookRow> rows_;
    bool with_parts_ = true;
    uint64_t wanted_ = kNone;
    std::shared_ptr<std::atomic<bool>> stop_;                 ///< the load on its way: true = no longer wanted
    std::string trouble_, said_trouble_;
    bool was_busy_ = false;
};

} // namespace castlemist::ui::shell
