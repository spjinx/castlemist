/// @file
/// @brief The shell's bar over a model's collision file (ui/model_collision.slint, view
///        kind 67): the state list, the blockers, wireframe and model switches.
///
/// One ModelCollisionViewer per App. The 3D picture is the classic model surface (the
/// entry arrives as a model); this owns the session that holds the picks and loads the
/// visual model on its worker (castlemist/ui/shell_model_collision.h), and copies its
/// state into the ModelCollisionView global.
///
/// UI thread throughout; the session's results arrive on it through
/// slint::invoke_from_event_loop.

#pragma once

#include <map>
#include <memory>

#include "shell.h"  // generated from ui/shell.slint (ModelCollisionView)

#include "castlemist/render/model_view.h"
#include "castlemist/ui/shell_model_collision.h"

namespace castlemist::shell {

namespace cm = castlemist::ui::shell;
class App;

class ModelCollisionViewer {
public:
    explicit ModelCollisionViewer(App& app);
    ~ModelCollisionViewer();

    /// Another entry started loading: let go of the one on show.
    void entry_opened();
    /// The classic pane applied an entry and the shell picked view kind @p kind.
    void entry_applied(uint32_t base, int kind);
    /// The loop is ending: stop the worker.
    void shutdown();

    // ---- what the ModelCollisionView callbacks do ----
    void open_state_menu(float x, float y);
    void open_model();

    // ---- state, for tests and tours ----
    const cm::ModelCollisionState* state() const;
    cm::ModelCollisionSession* session() { return session_.get(); }
    bool settled() const;

private:
    void sync();

    App& app_;
    uint32_t base_ = 0;                                       // the entry on show
    std::map<uint32_t, castlemist::render::Camera> cameras_;   // where each was left
    std::unique_ptr<cm::ModelCollisionSession> session_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

} // namespace castlemist::shell
