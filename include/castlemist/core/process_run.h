/// @file
/// @brief One child process, started from a program's full path and a list of
///        arguments: no shell, no window, its output streamed, ended together with
///        everything it started.
/// @ingroup core
///
/// Used for Castlemist's own command-line programs (castlemist/ui/shell_cli.h) and
/// for add-ons (castlemist/addon/run.h), which are somebody else's programs: those
/// run with RunOptions::contained and an environment made for them.

#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace castlemist::core {

/// @p arg as it must be written so that the rules Windows programs split a command
/// line by (CommandLineToArgvW) give it back unchanged.
std::string quote_argument(std::string_view arg);
/// The arguments quoted and joined with spaces.
std::string join_command_line(const std::vector<std::string>& argv);

struct RunSink {
    std::function<void(bool is_stderr, std::string bytes)> output;
    /// @p error is set when the run could not be followed to its end.
    std::function<void(int exit_code, bool cancelled, double seconds, std::string error)> done;
};

struct RunOptions {
    /// The program's whole environment, as name and value. Not set: this process's own.
    std::optional<std::vector<std::pair<std::string, std::string>>> environment;
    /// For a program that is not ours. It starts only when it can be put in a job object, so that
    /// cancel() ends all of it. What it left running is ended when it ends, and nobody who holds
    /// its output open can keep the run going. No crash window, and below normal priority.
    bool contained = false;
    uint64_t memory_limit = 0;    ///< bytes, for all its processes together; 0: none. Contained only.
    uint32_t process_limit = 0;   ///< how many processes at once; 0: any number. Contained only.
};

class ProcessRun {
public:
    ProcessRun();
    ~ProcessRun();  ///< cancels a run still going and waits for it
    ProcessRun(const ProcessRun&) = delete;
    ProcessRun& operator=(const ProcessRun&) = delete;

    /// False with @p error when the program could not be started. @p cwd empty:
    /// the current directory. The sink is called on the run's own threads.
    bool start(const std::filesystem::path& exe, const std::vector<std::string>& args, const std::filesystem::path& cwd,
               RunSink sink, std::string& error, const RunOptions& options = {});
    void cancel();
    bool running() const;
    void wait();

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace castlemist::core
