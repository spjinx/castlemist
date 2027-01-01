/// @file
/// @brief Tools > Add-ons for the shell: viewers other people made, their switches, and one run at a time.
/// @ingroup ui
///
/// The work is castlemist/addon. This is the controller behind two windows
/// (src/shell/addons_window.cpp): the list, and the answer of the add-on that ran last. It also
/// says which add-ons the main window offers for the file on show.
///
/// Nothing here starts an add-on by itself: start() is called for a click on its name, and only
/// one that is on, with the very files it was switched on with, runs.
///
/// UI thread only; the work is done on others.

#pragma once

#include "castlemist/addon/folders.h"
#include "castlemist/addon/run.h"
#include "castlemist/ui/shell_text.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

struct ModelPreview;
namespace castlemist::ui { class ToolWorker; }

namespace castlemist::ui::shell {

/// Where the add-ons lie: "addons" in the folder of Castlemist's settings; and the switches beside it.
std::filesystem::path default_addons_folder();
std::filesystem::path default_addon_switches_file();

/// What switching one on means, in one plain sentence.
extern const char* const kAddonWarning;

/// A model of an answer as the 3D views draw it; null when it has no triangle.
std::shared_ptr<const ModelPreview> addon_model(const addon::Model& model);
/// A table as it is copied: a tab between cells, a line for each row.
std::string addon_table_text(const addon::Table& table);

/// The file on show, for an add-on. It holds the bytes as long as it runs.
struct AddonFile {
    std::string title;
    std::shared_ptr<const std::vector<uint8_t>> bytes;
    uint32_t base_id = 0;
    std::vector<uint32_t> file_ids;
};

/// The bytes of the entry on show, as it was read; null while there is none.
std::shared_ptr<const std::vector<uint8_t>> bytes_on_show();

/// One part of an answer, ready to draw.
struct AddonPart {
    addon::Part::Kind kind = addon::Part::Kind::Text;
    std::string name;
    std::shared_ptr<const TextDocument> text;
    TextLayout rows;                 ///< of `text`
    addon::Table table;
    std::vector<int> widths;         ///< of its columns, in characters
    addon::Picture picture;
    std::shared_ptr<const ModelPreview> model;
    std::string note;                ///< what was left out
};

/// The run on show.
struct AddonRun {
    std::string id, name, author, file;
    bool running = false;
    std::string error;               ///< one plain sentence
    std::string said;                ///< what it printed, when it failed
    std::vector<AddonPart> parts;
    std::string notes;               ///< files of its answer that were left out
    double seconds = 0;
};

class AddonTool {
public:
    enum Changed : unsigned { Rows = 1, Answer = 2 };
    struct Host {
        std::filesystem::path folder, switches;
        addon::Limits limits;
        std::filesystem::path temp;   ///< empty: the user's temp folder
    };
    static Host app_host();

    struct Row {
        std::string id, name, by, about, files;
        bool on = false, can_switch = false;
        std::string trouble;          ///< why it cannot be used, why it is off again, or its last error
    };
    struct Offer {
        std::string id, name;
    };

    explicit AddonTool(Host host);
    ~AddonTool();
    AddonTool(const AddonTool&) = delete;
    AddonTool& operator=(const AddonTool&) = delete;

    std::function<void(unsigned changed)> on_change;

    /// Reads the folder again.
    void look();
    bool looking() const { return looking_ > 0; }
    bool looked() const { return looked_; }
    std::vector<Row> rows() const;
    const std::filesystem::path& folder() const { return host_.folder; }
    std::filesystem::path folder_of(const std::string& id) const;

    /// The user read kAddonWarning and said yes. It is switched on only when it still is the one
    /// the list shows.
    void switch_on(const std::string& id);
    void switch_off(const std::string& id);

    bool any_on() const;
    /// The add-ons that are on and are for such a file.
    std::vector<Offer> offers(const addon::FileFacts& file) const;

    /// Runs one that is on. One that still runs is stopped first.
    void start(const std::string& id, AddonFile file);
    void stop();
    const AddonRun& run() const { return run_; }
    /// How long it has been running, in seconds.
    double running_for() const;

    void wait_idle();   ///< for the tests

private:
    void emit(unsigned changed);
    const addon::Listed* find(const std::string& id) const;
    void took(std::vector<addon::Listed> list);

    Host host_;
    std::vector<addon::Listed> list_;
    std::map<std::string, std::string> errors_;   ///< the last one of each, by id
    int looking_ = 0;
    bool looked_ = false;
    unsigned look_gen_ = 0, run_gen_ = 0;
    AddonRun run_;
    std::shared_ptr<std::atomic<bool>> stop_;
    std::chrono::steady_clock::time_point started_{};
    std::unique_ptr<ToolWorker> worker_;   // last: its results use the rest
};

} // namespace castlemist::ui::shell
