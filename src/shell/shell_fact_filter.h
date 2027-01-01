/// @file
/// @brief The "Filters" panel over the file list (FactFilters in ui/fact_filter.slint).
///
/// UI thread. The rows and the rules are castlemist/ui/shell_fact_filter.h's; the list's
/// worker does the filtering (ListWorker::run()).

#pragma once

#include "castlemist/ui/shell_fact_filter.h"

#include <memory>

namespace castlemist::shell {

class App;

class FactFilterPanel {
public:
    /// CASTLEMIST_SHELL_FILTERS_TOUR=<dir> walks it with a picture of each step, then quits.
    explicit FactFilterPanel(App& app);
    ~FactFilterPanel();
    FactFilterPanel(const FactFilterPanel&) = delete;

    /// What the list about to be asked for has to fit: the rows that go with the category.
    castlemist::ui::shell::FactQuery ask();
    /// The facts have to be there, filters or not: the open panel offers the formats.
    bool wants_table() const;
    std::shared_ptr<castlemist::ui::shell::FactSource> source() const;
    /// The list came, with @p shown rows. True when it answers other filters than the last one.
    bool heard(const castlemist::ui::shell::FactOutcome& o, size_t shown);
    /// A click on a column's header. True when it was all about the order by a fact.
    bool header_clicked(int column);
    /// An index update started or ended: the note offers it, or says that it runs.
    void index_build_changed();

private:
    struct Impl;
    std::unique_ptr<Impl> i_;
};

} // namespace castlemist::shell
