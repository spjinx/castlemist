/// @file
/// @brief The model collision viewer below the Slint surface (view kind 67): what an
///        hvkC entry shows, the picks a person makes, and the load of the model that
///        uses the file.
/// @ingroup ui
///
/// The entry itself arrives as a model (ExtractedEntry::collision and ::model, made on
/// the extraction's thread), so the classic 3D pane draws it and orbit, zoom and the
/// glTF export work as for any model. This session holds the picks (state, blockers,
/// wireframe, the model switch), rebuilds the drawn model for them, and loads the
/// visual model on one worker thread. A load's result carries a ticket: one that
/// arrives after another entry was opened is dropped.
///
/// Named "model collision" throughout: the cmaC table viewer owns the plain
/// "collision" names.

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "castlemist/db/index_db.h"
#include "castlemist/extract/collision_preview.h"

namespace castlemist::ui::shell {

/// What the bar and the facts list show. UI thread.
struct ModelCollisionState {
    bool open = false;
    uint64_t serial = 0;               ///< Bumps whenever something below changed.
    /// The state picker's rows: "All parts" first, then one per state of the file.
    std::vector<std::string> states;
    int state_row = 0;
    bool has_blockers = false;
    bool blockers = true;              ///< Blockers are drawn (when the file has any).
    bool wireframe = false;
    std::string summary;               ///< "6 parts · 143,224 triangles · 3 states"
    std::vector<castlemist::extract::CollisionFact> facts;
    /// Nothing to draw: "This file has no collision shapes." Else empty.
    std::string empty_note;
    /// The picked state has nothing solid: "Nothing is solid in this state." Else empty.
    std::string state_note;

    /// The model that uses this file (cmaC). 0: none found.
    uint32_t model_file_id = 0;
    std::string model_path;            ///< The manifest's path for it; may be empty.
    bool model_on = false;             ///< The switch.
    bool model_loading = false;
    bool model_shown = false;          ///< The model is in the picture now.
    bool model_failed = false;         ///< It could not be read.
    /// One line about the model: its name, "Loading...", or why there is none.
    std::string model_note;
};

class ModelCollisionSession {
public:
    struct Env {
        std::function<void(std::function<void()>)> post;   ///< runs the call on the UI thread
        std::function<void()> changed;                     ///< UI thread: the state changed
        /// UI thread: draw @p model in place of the one on show, the camera as it is.
        std::function<void(std::shared_ptr<ModelPreview> model, bool wireframe)> show;
        /// Worker: the model @p file_id, or null. Unset: the session opens the archive
        /// at open()'s dat_path itself (geometry only, no textures).
        std::function<std::shared_ptr<ModelPreview>(uint32_t file_id)> load;
    };
    explicit ModelCollisionSession(Env env);
    ~ModelCollisionSession();
    ModelCollisionSession(const ModelCollisionSession&) = delete;
    ModelCollisionSession& operator=(const ModelCollisionSession&) = delete;

    const ModelCollisionState& state() const;

    /// An hvkC entry was applied. @p link: the model the index names for it; nullopt
    /// with @p links_known false means the index cannot say, for the reason
    /// @p unknown_why. The picks are the ones this entry was left with (@p key, 0 =
    /// none kept), else the defaults (all parts, blockers on, model off, solid). Any
    /// load in flight for an earlier entry is dropped when it lands.
    void open(std::shared_ptr<const castlemist::extract::CollisionDoc> doc,
              std::optional<castlemist::db::CollisionModelLink> link, bool links_known, std::string dat_path,
              uint32_t key = 0, std::string unknown_why = {});
    /// Another entry is on show (or none).
    void close();

    void set_state(int row);        ///< A row of state().states.
    void set_blockers(bool on);
    void set_wireframe(bool on);
    /// The model switch. On: draws the model once it is loaded (the first time starts
    /// the load). Without a model for the file it stays off.
    void set_model_on(bool on);

    /// Waits until the worker has nothing left to do (tests).
    void drain();
    bool idle() const;

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

// ----------------------------------------------------------------- bridge --

/// 1 when the classic pane holds a model collision file that read; else 0.
int model_collision_doc_kind();

struct ModelCollisionEntry {
    std::shared_ptr<const castlemist::extract::CollisionDoc> doc;   ///< null: not such an entry
    std::optional<castlemist::db::CollisionModelLink> link;
    bool links_known = false;   ///< The open index has the manifest's rows.
    std::string unknown_why;    ///< Without them: why.
    std::string dat_path;
};
/// The entry on show, with the model the index names for it.
ModelCollisionEntry model_collision_entry();

/// Env::show for the classic pane: makes @p model the entry's model (so the glTF
/// export writes what is on screen) and draws it solid or as wireframe.
void model_collision_show(std::shared_ptr<ModelPreview> model, bool wireframe);
/// Called once when the entry is applied: solid colours on, the colour-by view off
/// and the move arrows off, the "Game 1:1" surface left. model_collision_leave puts
/// them back for the next model.
void model_collision_enter();
void model_collision_leave();
/// Back to the framed starting view.
void model_collision_reset_view();
/// The archive row of fileId @p file_id (baseId), or 0.
uint32_t model_collision_base_of(uint32_t file_id);

} // namespace castlemist::ui::shell
