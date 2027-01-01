/// @file
/// @brief The "Filters" panel over the browser's list: its rows, and the list they leave.
///
/// The rules are db/fact_filter.h's. Here is which facts fit a category, what the panel's
/// rows say, and the filtering and sorting of a list view, which runs on the list's worker.
#pragma once

#include "castlemist/db/fact_filter.h"
#include "castlemist/ui/shell_catalog.h"

#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace castlemist::ui::shell {

namespace db = castlemist::db;

/// The facts of the open index, read the first time a list asks and again for another index.
class FactSource {
public:
    /// Null, with @p why, without an index to read. Call on a worker: the first call reads for a while.
    std::shared_ptr<const db::FactTable> table(std::string* why);

private:
    std::mutex m_;
    std::shared_ptr<const db::FactTable> table_;
    uint64_t connection_ = 0;
    int64_t version_ = 0;
};

/// What the list is asked for.
struct FactQuery {
    std::vector<db::FactFilter> filters;
    std::optional<db::Fact> sort;
    bool most_first = true;
    bool any() const { return !filters.empty() || sort; }
    bool operator==(const FactQuery&) const = default;
};

/// What came of it.
struct FactOutcome {
    std::shared_ptr<const db::FactTable> table;
    std::optional<db::Fact> column;   ///< the list is sorted by it, and shows it
    size_t unread = 0;                ///< files that may fit but could not be read
    bool stale = false;               ///< the index lacks a fact: the list is empty until it is updated
    std::string trouble;              ///< why there is no table
};

/// Leaves in @p view (rows of @p c) what fits, in its order or by the fact.
FactOutcome apply_facts(const Catalog& c, const FactQuery& q, std::shared_ptr<const db::FactTable> table,
                        std::vector<uint32_t>& view);

/// Whether files of tree node @p node have facts of @p group.
bool fact_group_fits(const Catalog& c, int node, db::FactGroup group);

/// The panel's rows. A row without a number yet filters nothing.
class FactPanel {
public:
    struct Row {
        db::Fact fact = db::Fact::Triangles;
        db::FactOp op = db::FactOp::AtLeast;
        std::string text;            ///< the number as typed, or the format
        bool yes = true;
        /// It has a value that can be read.
        std::optional<db::FactFilter> filter() const;
        /// Something is typed that is no number.
        bool bad() const;
    };

    /// The category of the list.
    void set_place(const Catalog* c, int node);
    /// The facts that fit it, in the panel's order.
    const std::vector<db::Fact>& offered() const { return offered_; }
    /// Those of them that are numbers: what the list can be sorted by.
    std::vector<db::Fact> sorts() const;
    bool fits(db::Fact f) const;

    const std::vector<Row>& rows() const { return rows_; }
    /// A row with the first fact that no row has yet.
    void add();
    void remove(size_t row);
    void clear();                                  ///< the rows and the order
    void set_fact(size_t row, db::Fact f);
    void set_op(size_t row, db::FactOp op);
    void set_text(size_t row, std::string text);
    void set_yes(size_t row, bool yes);

    std::optional<db::Fact> sort;
    bool most_first = true;

    /// What the list is asked for: the rows and the order that fit the category.
    FactQuery query() const;

private:
    std::vector<Row> rows_;
    std::vector<db::Fact> offered_;
};

/// "1,234 matches", "1 match", "No matches".
std::string matches_text(size_t count);
/// What stands under the rows: files left out, or why nothing can be listed. "" for nothing to say.
std::string fact_note(const FactOutcome& o, const FactQuery& q);

} // namespace castlemist::ui::shell
