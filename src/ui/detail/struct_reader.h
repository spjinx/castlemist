/// @file
/// @brief Reads an entry for the Structure tab on a background thread.
///
/// The tab used to load the struct template and walk the whole entry on the UI
/// thread: 10 s frozen on the largest map shadow. Here the template load and
/// ParsedFile::open run on one worker (detail/latest_job.h). Only the newest
/// read is wanted: an older one is not started, or its result is not handed
/// over, and current() tells the receiver whether a result that did arrive is
/// still the one asked for. Nothing waits for the worker, when another read
/// starts or when the reader goes away.

#pragma once

#include "latest_job.h"

#include "castlemist/format/struct_template.h"
#include "castlemist/native/BinaryParser.h"

#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace castlemist::ui {

/// What one read gave: the file, or why there is none.
struct StructRead {
    uint64_t generation = 0;
    std::shared_ptr<ParsedFile> file;  ///< Set when the entry was read.
    bool no_template = false;          ///< No struct template could be loaded.
    std::string error;                 ///< Why the entry could not be read with the template.
};

class StructReader {
public:
    /// Takes a finished read. Called on the worker thread.
    using Deliver = std::function<void(std::unique_ptr<StructRead>)>;
    /// The struct template, loading it when it is not loaded yet; null when there is none.
    using Template = std::function<std::shared_ptr<const nlohmann::json>()>;

    explicit StructReader(Deliver deliver, Template tpl = [] { return castlemist::tpl::get_or_auto_load(); })
        : deliver_(std::move(deliver)), template_(std::move(tpl)) {}

    /// Starts reading @p bytes and returns the read's generation. A read asked for
    /// earlier is dropped: its result is not delivered, or current() is false for it.
    uint64_t start(std::shared_ptr<const std::vector<uint8_t>> bytes) {
        const uint64_t generation = ++generation_;
        runner_.submit(generation, [deliver = deliver_, tpl = template_, bytes = std::move(bytes),
                                    generation](const LatestJobRunner::Token& token) {
            auto read = std::make_unique<StructRead>();
            read->generation = generation;
            try {
                const std::shared_ptr<const nlohmann::json> t = tpl ? tpl() : nullptr;
                if (token.superseded()) return;
                if (!t) {
                    read->no_template = true;
                } else {
                    read->file = ParsedFile::open(bytes, t, read->error);
                    if (!read->file && read->error.empty()) read->error = "The file could not be read.";
                }
            } catch (const std::exception& e) {
                read->file.reset();
                read->error = e.what();
            } catch (...) {
                read->file.reset();
                read->error = "The file could not be read.";
            }
            if (token.superseded()) return;
            deliver(std::move(read));
        });
        return generation;
    }

    /// No read is wanted now: one that is waiting is dropped, one that is running is
    /// not delivered, and one already delivered is no longer current().
    void cancel() { runner_.cancel(++generation_); }

    /// For the end of the app (LatestJobRunner::finish).
    bool finish(int ms) { return runner_.finish(ms); }

    /// True when @p read is the one asked for last. Call it where start() is called.
    bool current(const StructRead& read) const { return read.generation == generation_; }

private:
    Deliver deliver_;
    Template template_;
    uint64_t generation_ = 0;
    LatestJobRunner runner_;
};

} // namespace castlemist::ui
