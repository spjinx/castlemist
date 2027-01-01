#pragma once

#include "castlemist/core/problem_report.h"

namespace castlemist::ui::shell {

// Only the open files in the browser, or paths explicitly selected for the CLI.
struct ReportFiles {
    std::filesystem::path dat, index, cmap, tpl;
};

struct ProblemReport {
    report::Privacy roots;
    std::string details;
    std::string preview(std::wstring_view note) const;
};

/// Of the program: its open files and its view.
ProblemReport problem_report(bool gpu, unsigned scale);
/// Of the command line: the files it was given.
ProblemReport problem_report(const ReportFiles& files, unsigned scale);

} // namespace castlemist::ui::shell
