/// @file
/// @brief The gadget on show and its states (castlemist/ui/shell_gadget.h).

#include "castlemist/ui/shell_gadget.h"

#include "detail/app_state.h"

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/format/gadgets.h"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/ui/shell_anim.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_content_tree.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <thread>

namespace castlemist::ui::shell {
namespace ex = castlemist::extract;


std::string gadget_state_tip(const ex::GadgetState& s) {
    std::string tip = s.label();
    if (!s.words.empty()) tip += " (" + s.name + ")";
    if (s.still) return tip + ", a still pose";
    char b[48];
    std::snprintf(b, sizeof b, ", %s, %.1f s", s.repeat ? "loops" : "plays once", static_cast<double>(s.seconds));
    return tip + b;
}

/// Reads one archive's gadgets.
struct GadgetFollower::Reader {
    uint64_t archive = 0;
    castlemist::cschema::GadgetTable table;   ///< the worker's until `done`
    std::atomic<bool> done{false};
    std::jthread worker;

    Reader(uint64_t of, std::unique_ptr<ContentTreeSource> source) : archive(of) {
        worker = std::jthread([this, src = std::move(source)](std::stop_token stop) {
            try {
                table = castlemist::cschema::read_gadgets([&](uint32_t file) { return src->read_pack(file); },
                                                          [&] { return stop.stop_requested(); });
            } catch (const std::exception&) {
                table = {};   // the archive is busy or damaged: no model is called a gadget
            }
            done = true;
        });
    }
};

GadgetFollower::GadgetFollower() = default;
GadgetFollower::~GadgetFollower() = default;

bool GadgetFollower::refresh(const ex::AnimFileView* file, int file_clip) {
    size_t clips = file ? file->clips.size() : 0;
    const void* model = file;
    if (!file && !anim_entry_kind()) model = anim_model_on_show(&clips);
    bool changed = false;
    if (model != model_ || clips != clips_) {
        model_ = model;
        clips_ = clips;
        changed = !on_show_.states.empty();
        on_show_ = {};
        ring_picture_ = ring_sweep_ = {};
        states_ = file    ? ex::gadget_states(*file)
                  : model ? ex::gadget_states(*g_app->current_entry().model)
                          : std::vector<ex::GadgetState>();
        settled_ = states_.empty();
    }
    if (!settled_) {
        if (!reader_ || reader_->archive != archive_generation()) {
            reader_.reset();
            std::unique_ptr<ContentTreeSource> source = content_tree_dat_source();
            if (!source) return changed;
            reader_ = std::make_unique<Reader>(archive_generation(), std::move(source));
        }
        if (reader_->done) {
            settled_ = true;
            for (const uint32_t file : file_ids_of_base(g_app->current_mft_index + 1))
                if (const std::vector<uint32_t>* kinds = reader_->table.find(file)) {
                    on_show_.label = castlemist::cschema::gadget_label(*kinds);
                    on_show_.states = std::move(states_);
                    if (const auto ring = reader_->table.rings.find(file); ring != reader_->table.rings.end())
                        on_show_.ring = decode_texture_full(g_app->data_gw2, ring->second, ring_picture_) &&
                                        decode_texture_full(g_app->data_gw2, ex::kCaptureSweepFile, ring_sweep_);
                    changed = true;
                    break;
                }
        }
    }
    // An animation file's rig comes up after the file, and takes the ring away.
    if (on_show_.ring && (changed || ring_on_ != castlemist::render::model_generation())) draw_ring();
    on_show_.current = -1;
    if (const int clip = file ? file_clip : castlemist::render::current_animation(); clip >= 0)
        for (size_t i = 0; i < on_show_.states.size() && on_show_.current < 0; ++i)
            if (on_show_.states[i].has(clip)) on_show_.current = static_cast<int>(i);
    return changed;
}

void GadgetFollower::set_ring(ex::CaptureTeam team, int taken) {
    on_show_.team = team;
    on_show_.taken = std::clamp(taken, 0, 100);
    draw_ring();
}

void GadgetFollower::draw_ring() {
    if (!on_show_.ring) return;
    ring_on_ = castlemist::render::model_generation();
    castlemist::render::set_ground_picture(
        ring_picture_.width, ex::compose_capture_ring(ring_picture_, ring_sweep_, ex::CaptureTeam::None, on_show_.team,
                                                      static_cast<float>(on_show_.taken) / 100.0f));
    if (g_app->hwnd_model) InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
}

void GadgetFollower::play(int state) {
    namespace r = castlemist::render;
    refresh();   // the model may have gone since the list was made
    r::ClipRun run;
    run.clips = gadget_state_clips(on_show_.states, state, r::current_animation());
    if (!run.on()) return;
    run.repeat = on_show_.states[static_cast<size_t>(state)].repeat;
    r::play_clip_run(run);
    if (castlemist::gw2bgfxview::has_model()) castlemist::gw2bgfxview::play_clip_run(run);
    g_app->anim_seek_dragging = false;
    sync_anim_timer();   // the clip chooser and Play follow
    for (const HWND view : {g_app->hwnd_model, g_app->bgfx_view_active ? g_app->hwnd_model_bgfx : nullptr})
        if (view) InvalidateRect(view, nullptr, FALSE);
}

} // namespace castlemist::ui::shell
