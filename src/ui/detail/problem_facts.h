/// @file
/// @brief What the problem report knows only in the program: the open archive and the view.
///        The command line writes its report without them, so it needs no windows.
#pragma once

#include "castlemist/db/data_status.h"
#include "castlemist/ui/shell_problem.h"

#include <cstddef>
#include <string>

namespace castlemist::ui::shell {

struct BrowserFacts {
    std::string viewer;                        ///< the lines about the window and the view
    bool archive_open = false;
    db::DatFingerprint archive{};
    size_t entries = 0;
    std::string revision;
    db::Freshness template_state = db::Freshness::Unknown;
};

/// @p browser is null for the command line.
ProblemReport make_problem_report(ReportFiles files, unsigned scale, const BrowserFacts* browser);

} // namespace castlemist::ui::shell
