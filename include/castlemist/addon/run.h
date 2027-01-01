/// @file
/// @brief Runs one add-on on one file and reads its answer.
/// @ingroup addon
///
/// The add-on is a process of its own, never code inside Castlemist. For each run a fresh folder
/// is made in the user's temp folder, and deleted at the end:
///
///     addon/         a copy of the add-on's folder; its fingerprint is taken on the way
///     file.bin       the picked file
///     request.json   what the file is
///     answer/        where the add-on leaves its answer
///     temp/          its TEMP
///
/// The copy is what runs, so what runs is what the user switched on, and an add-on does not learn
/// where Castlemist keeps its settings. It is started without a shell, from a full path and a list
/// of arguments (castlemist/core/process_run.h), in a job object that ends it and all it started,
/// with an environment made from a short list of names. It still has the rights of the user:
/// what it does with them, nobody here can limit.

#pragma once

#include "castlemist/addon/answer.h"
#include "castlemist/addon/manifest.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace castlemist::addon {

/// The file an add-on is to show.
struct Request {
    std::span<const uint8_t> bytes;
    uint32_t base_id = 0;                 ///< 0 for a file that is not from the archive
    std::vector<uint32_t> file_ids;
};

struct Limits {
    double seconds = 0;                             ///< 0: what addon.json asks for
    uint64_t written = 256ull << 20;                ///< bytes it may leave in its folder
    size_t files = 5000;
    uint64_t memory = 4ull << 30;
    uint32_t processes = 32;
};

struct Outcome {
    bool ok = false;           ///< `answer` has at least one part
    bool stopped = false;      ///< by the user
    bool changed = false;      ///< its files are not those that were switched on: nothing was started
    std::string error;         ///< one plain sentence, when not ok
    std::string said;          ///< the end of what it printed
    Answer answer;
    double seconds = 0;
};

/// Runs the add-on in @p folder and waits for it. @p switched_on: the fingerprint it was switched
/// on with; "" runs it whatever it is (a writer's own test on the command line). @p stop ends it.
/// @p temp: where the folder of the run is made; empty: the user's temp folder.
Outcome run(const std::filesystem::path& folder, const std::string& switched_on, const Request& request, const Limits& limits = {},
            const std::atomic<bool>* stop = nullptr, const std::filesystem::path& temp = {});

/// @name Its parts
/// @{
/// The environment an add-on gets: of this process's variables only those Windows and the
/// languages need, by a fixed list of names, and TEMP and TMP as @p temp.
std::vector<std::pair<std::string, std::string>> clean_environment(const std::filesystem::path& temp);
/// The program that runs "python", "node", "java" or "dotnet", from the folders of PATH and the
/// usual places; empty when it is not installed. Never from the current folder, and not the
/// Microsoft Store's stand-ins.
std::filesystem::path find_language(const std::string& with);
std::string request_json(const Request& request, const std::filesystem::path& file, const std::filesystem::path& answer);
/// @}

} // namespace castlemist::addon
