/// @file
/// @brief The shell's composite data viewer (ui/composite.slint): the character
///        Composite (cmpc), its races, parts, variants and atlas layouts, with a part
///        preview drawn on a worker.
///
/// One CompositeViewer per App. It owns the loading session
/// (castlemist/ui/shell_composite.h, CompositeSession: one worker thread), turns its
/// state into what the CompositeView global shows, and puts the part preview into two
/// slots of the pane's image hub. The parts list is a model of its own that builds a
/// row only when the list draws it (a race has up to 4,455 parts).
///
/// UI thread throughout; the session's results arrive on it through
/// slint::invoke_from_event_loop.

#pragma once

#include <memory>
#include <string>
#include <vector>

#include "shell.h"  // generated from ui/shell.slint (CompositeView and its structs)

#include "castlemist/ui/shell_composite.h"

namespace castlemist::shell {

namespace cm = castlemist::ui::shell;
class App;
class CompositePartModel;

class CompositeViewer {
public:
    explicit CompositeViewer(App& app);
    ~CompositeViewer();

    /// Another entry started loading: let go of the one on show.
    void entry_opened();
    /// The classic pane applied an entry: open it here if it is the Composite.
    void entry_applied(uint32_t base);
    /// The loop is ending: stop the timers and the worker.
    void shutdown();

    // ---- what the CompositeView callbacks do (also driven by the tour) ----
    void select_race(int race);          ///< -1: the file's overview
    void select_tab(int tab);            ///< 0 overview, 1 parts, 2 variants
    void set_filter(const std::string& text);
    void click_part(int row);
    void click_variant(int row);
    void open_file(uint32_t fileId);
    void show_part(int part);            ///< by its index in doc.parts[race]

    // ---- state, for the tour ----
    const cm::CompositeState* state() const;
    /// Nothing is loading and the worker has nothing in hand.
    bool settled() const;
    int race() const { return race_; }
    const std::vector<int>& part_rows() const { return part_rows_; }
    const std::vector<cm::OverviewSection>& sections() const { return sections_; }
    const std::vector<cm::VariantRow>& variant_rows() const { return variant_rows_; }

private:
    void wire();
    void ensure_session(const std::string& dat_path);
    void close();
    void sync();
    void rebuild_doc();
    void rebuild_race();
    void rebuild_parts();
    void rebuild_variants();
    void push_preview();
    void push_counts();

    App& app_;
    std::unique_ptr<cm::CompositeSession> session_;
    std::string dat_path_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    int mesh_slot_ = -1, texture_slot_ = -1;

    std::shared_ptr<slint::VectorModel<CompositeRaceItem>> races_ = std::make_shared<slint::VectorModel<CompositeRaceItem>>();
    std::shared_ptr<slint::VectorModel<CompositeAtlasItem>> atlases_ = std::make_shared<slint::VectorModel<CompositeAtlasItem>>();
    std::shared_ptr<slint::VectorModel<CompositeSection>> section_items_ = std::make_shared<slint::VectorModel<CompositeSection>>();
    std::shared_ptr<CompositePartModel> part_model_;
    std::shared_ptr<slint::VectorModel<CompositeVariantItem>> variant_items_ = std::make_shared<slint::VectorModel<CompositeVariantItem>>();
    std::shared_ptr<slint::VectorModel<CompositeSection>> detail_items_ = std::make_shared<slint::VectorModel<CompositeSection>>();

    // What was last pushed, so a state change only redoes what it touched.
    const void* doc_seen_ = nullptr;
    uint64_t preview_seen_ = 0;
    bool loading_seen_ = false;
    std::string error_seen_;

    int race_ = -1;
    int tab_ = 0;
    std::string filter_;
    std::vector<cm::OverviewSection> sections_;
    std::vector<int> part_rows_;          ///< indices into doc.parts[race_]
    int part_row_ = -1;
    std::vector<cm::VariantRow> variant_rows_;
    int variant_row_ = -1;
    slint::Timer race_rest_, part_rest_;
    int pending_race_ = -2;
    int pending_part_ = -1;               ///< the part (doc index) the rest timer draws
};

/// CASTLEMIST_SHELL_TOUR_COMPOSITE=<dir>: opens the Composite, photographs its
/// overview, a race's overview, its parts with a part drawn, a filtered list and its
/// variants, writes a PNG of each into <dir> with tour.txt, and closes the
/// application (shell_composite_tour.cpp).
std::shared_ptr<void> make_composite_tour(App& app, const std::string& dir);

} // namespace castlemist::shell
