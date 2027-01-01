/// @file
/// @brief The Clips tab's States of a gadget (shell_gadget_states.h).

#include "shell_gadget_states.h"

#include "shell_anim.h"
#include "shell_app.h"
#include "shown_text.h"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace castlemist::shell {
namespace {
slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }
} // namespace

GadgetStatesPanel::GadgetStatesPanel(App& app) : app_(app) {
    app_.ui->global<GadgetStatesView>().on_picked([this](int state) {
        if (!app_.core_ready || app_.quitting) return;
        const auto& states = gadget_.on_show().states;
        if (!file()) gadget_.play(state);
        else if (state >= 0 && static_cast<size_t>(state) < states.size()) app_.anim->play_file_clip(states[static_cast<size_t>(state)].loop);
        app_.refresh_controls();
        refresh();
    });
    app_.ui->global<GadgetStatesView>().on_ring_set([this](int team, int taken) {
        if (!app_.core_ready || app_.quitting) return;
        gadget_.set_ring(static_cast<castlemist::extract::CaptureTeam>(team), taken);
        const auto& view = app_.ui->global<GadgetStatesView>();
        view.set_team(team);
        view.set_taken(gadget_.on_show().taken);
    });
}

const castlemist::extract::AnimFileView* GadgetStatesPanel::file() const {
    const cm::AnimState* s = app_.anim ? app_.anim->state() : nullptr;
    return s && s->kind == 1 ? s->file.get() : nullptr;
}

void GadgetStatesPanel::refresh() {
    const castlemist::extract::AnimFileView* f = file();
    const bool changed = gadget_.refresh(f, f ? app_.anim->file_clip() : -1);
    const cm::GadgetOnShow& g = gadget_.on_show();
    const auto& v = app_.ui->global<GadgetStatesView>();
    if (changed) {
        std::vector<GadgetStateItem> rows;
        for (const castlemist::extract::GadgetState& s : g.states) {
            GadgetStateItem row{};
            row.text = ss(s.label());
            // "Open" says "open" already.
            if (_stricmp(s.label().c_str(), s.name.c_str()) != 0) row.name = ss(s.name);
            row.tip = ss(cm::gadget_state_tip(s));
            rows.push_back(row);
        }
        v.set_label(ss(g.label));
        v.set_ring(g.ring);
        v.set_team(static_cast<int>(g.team));
        v.set_taken(g.taken);
        v.set_states(std::make_shared<slint::VectorModel<GadgetStateItem>>(std::move(rows)));
    }
    if (changed || g.current != current_) {
        current_ = g.current;
        v.set_current(current_);
    }
}

} // namespace castlemist::shell
