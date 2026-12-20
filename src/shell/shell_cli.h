/// @file
/// @brief The command line in the browser shell: what stands behind ui/cli.slint
///        (shell_cli.cpp). Help > Command-line reference, the command bar (a
///        leading ">" in the search box), a command's argument form and the Output
///        panel of the runs.
///
/// Everything that decides is castlemist/ui/shell_cli.h (parsing, matching, the
/// form's argument vector, the process runner) over the one command table,
/// castlemist/core/cli_reference.h. This class fills the Cli global's models,
/// answers its callbacks, asks for paths with the native pickers and follows a
/// run. One program runs at a time, started from an argument vector: never a shell.
///
/// Threads: all of it is the UI thread, except Capture, which a run's two pipe
/// readers fill under its mutex; a timer on the UI thread reads it.

#pragma once

#include <windows.h>

#include <chrono>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "shell.h"  // generated from ui/shell.slint

#include "castlemist/ui/shell_cli.h"

namespace castlemist::shell {

namespace cm = castlemist::ui::shell;
class App;

/// A list model that tells its views only about the rows that differ, so a list
/// keeps its scroll position (and a text field its focus) when rows change.
template <class T>
class DiffModel : public slint::Model<T> {
public:
    size_t row_count() const override { return rows_.size(); }
    std::optional<T> row_data(size_t i) const override { return i < rows_.size() ? std::optional<T>(rows_[i]) : std::nullopt; }
    const std::vector<T>& rows() const { return rows_; }
    /// Replaces the rows: the common start and end stay untouched.
    void update(std::vector<T> next) {
        size_t a = 0;
        while (a < rows_.size() && a < next.size() && rows_[a] == next[a]) ++a;
        size_t b = 0;
        while (b < rows_.size() - a && b < next.size() - a && rows_[rows_.size() - 1 - b] == next[next.size() - 1 - b]) ++b;
        const size_t was = rows_.size() - a - b, now = next.size() - a - b;
        rows_ = std::move(next);
        const size_t same = std::min(was, now);
        for (size_t i = 0; i < same; ++i) this->notify_row_changed(a + i);
        if (was > now) this->notify_row_removed(a + same, was - now);
        else if (now > was) this->notify_row_added(a + same, now - was);
    }
    void append(T row) {
        rows_.push_back(std::move(row));
        this->notify_row_added(rows_.size() - 1, 1);
    }

private:
    std::vector<T> rows_;
};

/// What a running program wrote, filled by the pipe readers.
struct Capture {
    std::mutex mutex;
    std::string out, err;
    bool truncated = false;  ///< more than kCaptureLimit arrived: the rest was dropped
    bool done = false;
    int exit_code = 0;
    bool cancelled = false;
    double seconds = 0;
    std::string error;
};

/// One run of the session's history.
struct CliRunState {
    cm::CliForm form;          ///< what ran: Run again starts from it
    std::string title;         ///< "gw2dat_cli lookup"
    std::string line;          ///< the exact command line
    int state = 0;             ///< 0 running, 1 succeeded, 2 failed, 3 cancelled
    int exit_code = 0;
    double seconds = 0;
    std::chrono::steady_clock::time_point started;
    std::shared_ptr<Capture> capture;   ///< while it runs
    size_t out_seen = 0, err_seen = 0;  ///< bytes of the capture already shown
    std::string err_partial;            ///< a stderr line not yet ended
    std::vector<std::string> log;       ///< stderr, by line
    cm::JsonTree tree;                  ///< stdout, once the run ended
    std::vector<cm::JsonRow> shown;     ///< the tree's rows on show
    std::string live_tail;              ///< the end of stdout while it runs
    std::string note;                   ///< appended to the status ("output cut at 32 MB")
    std::wstring reopen_index;          ///< gw2index rebuilt the open index: opened again after
    bool index_held = false;
};

class CliController {
public:
    explicit CliController(App& app);
    ~CliController();

    void wire();
    /// The search box changed. True when the text is the command bar's (a leading
    /// ">"): the list's search then has nothing to do with it.
    bool on_search(const std::string& text);
    /// Ctrl+Shift+P: the search box with ">" typed.
    void open_bar();
    void close_bar();
    void open_reference(const std::string& query = {});
    void toggle_output();
    /// Ends a run still going and waits for it (the event loop has ended).
    void shutdown();

    // What the callbacks do, also driven by the screenshot tour (shell_cli_tour.cpp).
    void open_form(const cm::CliForm& form);
    void run_form();
    /// Runs @p line as typed after ">" when it is complete and writes nothing;
    /// otherwise opens its form. False (with the bar's note saying why) when refused.
    bool run_typed(const std::string& query);
    bool running() const;
    const std::deque<std::unique_ptr<CliRunState>>& history() const { return runs_; }
    cm::CliContext context() const;

private:
    App& app_;
    const Cli& g_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);

    // Reference
    std::shared_ptr<DiffModel<CliGroup>> groups_ = std::make_shared<DiffModel<CliGroup>>();
    std::shared_ptr<DiffModel<CliCard>> cards_ = std::make_shared<DiffModel<CliCard>>();
    std::shared_ptr<DiffModel<CliHook>> hooks_ = std::make_shared<DiffModel<CliHook>>();
    std::vector<const castlemist::cli::Command*> card_commands_;
    std::vector<const castlemist::cli::EnvHook*> hook_rows_;
    std::set<const castlemist::cli::Command*> open_cards_;
    void fill_reference();

    // Bar
    std::shared_ptr<DiffModel<CliMatch>> matches_ = std::make_shared<DiffModel<CliMatch>>();
    std::vector<cm::BarMatch> bar_rows_;
    std::string bar_query_;
    void bar_run(int row);
    void bar_complete(int row);
    void set_bar_note(const std::string& text, bool error);

    // Form
    std::shared_ptr<DiffModel<CliField>> fields_ = std::make_shared<DiffModel<CliField>>();
    std::shared_ptr<DiffModel<slint::SharedString>> warnings_ = std::make_shared<DiffModel<slint::SharedString>>();
    cm::CliForm form_;
    std::vector<std::string> warned_;  ///< the warnings on show when Run was last pressed
    bool armed_ = false;               ///< Run was pressed once with those warnings on show
    void refresh_form(bool fields_too);
    std::vector<std::string> form_warnings() const;
    void close_form();
    void browse(int field);
    bool start(const cm::CliForm& form, std::string& error);

    // Output
    std::shared_ptr<DiffModel<CliRun>> run_items_ = std::make_shared<DiffModel<CliRun>>();
    std::shared_ptr<DiffModel<CliOutRow>> out_rows_ = std::make_shared<DiffModel<CliOutRow>>();
    std::shared_ptr<DiffModel<slint::SharedString>> out_log_ = std::make_shared<DiffModel<slint::SharedString>>();
    std::deque<std::unique_ptr<CliRunState>> runs_;  ///< newest first
    cm::ProcessRun process_;
    slint::Timer poll_timer_;
    int current_ = -1;
    void poll();
    void finish(CliRunState& run);
    void show_run(int index, bool reset_view);
    void refresh_run_items();
    void refresh_output(CliRunState& run);
    void follow_link(int row);
    void copy_output();
    void status(const std::string& text);
};

/// CASTLEMIST_SHELL_TOUR_CLI=<dir>: shows the command-line reference, the command
/// bar with matches, an argument form and a finished run, writes a PNG of each into
/// <dir> with a tour.txt of what happened, and closes the application
/// (shell_cli_tour.cpp).
class CliTour;
std::shared_ptr<CliTour> make_cli_tour(App& app, const std::string& dir);

} // namespace castlemist::shell
