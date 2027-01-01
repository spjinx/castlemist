/// @file
/// @brief The looks of the model on show (castlemist/ui/shell_variants.h).

#include "castlemist/ui/shell_variants.h"

#include "detail/app_state.h"
#include "detail/tool_worker.h"

#include "castlemist/format/struct_template.h"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/ui/shell_anim.h"

#include <algorithm>
#include <utility>

namespace castlemist::ui::shell {
namespace ex = castlemist::extract;
namespace r = castlemist::render;
namespace gv = castlemist::gw2bgfxview;

namespace {

/// The file's name where the words say something else: "Off" says "off" already.
std::string own_name(const std::string& words, const std::string& name) {
    return _stricmp(words.c_str(), name.c_str()) == 0 ? std::string() : name;
}

int look_of(const ex::PartLooks& parts, int clip) {
    for (size_t i = 0; i < parts.looks.size() && clip >= 0; ++i)
        if (std::count(parts.looks[i].clips.begin(), parts.looks[i].clips.end(), clip)) return static_cast<int>(i);
    return -1;
}

/// The model on show when it is a file's own: no animation file's stand-in, and none made here.
std::shared_ptr<ModelPreview> plain_model() {
    if (!g_app || !anim_model_on_show(nullptr) || anim_entry_kind() || g_app->anim_host_base || !g_app->made_title.empty() || r::scene_shown())
        return nullptr;
    return g_app->current_entry().model;
}

} // namespace

std::vector<LookRow> look_rows(const ex::PartLooks& parts, const std::vector<ex::MaterialSet>& sets, int clip, uint64_t material_set,
                                     bool with_parts) {
    std::vector<LookRow> rows;
    if ((!with_parts || parts.looks.empty()) && sets.empty()) return rows;
    const int look = with_parts ? look_of(parts, clip) : -1;
    const bool wears = std::any_of(sets.begin(), sets.end(), [&](const ex::MaterialSet& s) { return s.token == material_set; });
    rows.push_back({LookRow::Kind::AsItIs, "As it is", "", "The model as it opens", look < 0 && !wears});
    if (with_parts)
        for (size_t i = 0; i < parts.looks.size(); ++i) {
            const ex::PartLook& l = parts.looks[i];
            rows.push_back({LookRow::Kind::Parts, l.name, own_name(l.name, l.detail), l.name + ": other parts, by the clip \"" + l.detail + "\"",
                            static_cast<int>(i) == look});
        }
    for (const ex::MaterialSet& s : sets)
        rows.push_back({LookRow::Kind::Materials, s.name, own_name(s.name, s.detail),
                        s.name + (s.other_parts ? ": other materials and parts" : ": other materials"), s.token == material_set});
    return rows;
}

VariantFollower::VariantFollower() = default;
VariantFollower::~VariantFollower() {
    if (stop_) *stop_ = true;
}

void VariantFollower::read(const std::shared_ptr<ModelPreview>& model) {
    model_ = model;
    parts_ = model ? ex::part_looks(*model) : ex::PartLooks{};
}

bool VariantFollower::refresh(bool with_parts) {
    const std::shared_ptr<ModelPreview> model = plain_model();
    if (model_.lock() != model) {
        if (stop_) *stop_ = true;   // it was for another one
        stop_.reset();
        wanted_ = kNone;
        trouble_.clear();
        read(model);
        const auto tpl = castlemist::tpl::get();
        sets_ = model && tpl ? ex::material_sets(g_app->current_entry().decompressed, *tpl) : std::vector<ex::MaterialSet>();
    }
    with_parts_ = with_parts;
    std::vector<LookRow> rows =
        model ? look_rows(parts_, sets_, r::current_animation(), g_app->material_set, with_parts) : std::vector<LookRow>();
    const bool changed = rows != rows_ || busy() != was_busy_ || trouble_ != said_trouble_;
    rows_ = std::move(rows);
    was_busy_ = busy();
    said_trouble_ = trouble_;
    return changed;
}

void VariantFollower::pick(int row) {
    refresh(with_parts_);   // the model may have gone since the list was made
    if (row < 0 || static_cast<size_t>(row) >= rows_.size()) return;
    const LookRow to = rows_[static_cast<size_t>(row)];
    const auto looks = static_cast<int>(std::count_if(rows_.begin(), rows_.end(), [](const LookRow& v) { return v.kind == LookRow::Kind::Parts; }));
    switch (to.kind) {
    case LookRow::Kind::AsItIs:
        if (look_of(parts_, r::current_animation()) >= 0) hold(-1);
        wear(0);
        break;
    case LookRow::Kind::Parts: hold(to.chosen ? -1 : row - 1); break;
    case LookRow::Kind::Materials: wear(to.chosen ? 0 : sets_[static_cast<size_t>(row - 1 - looks)].token); break;
    }
}

void VariantFollower::hold(int look) {
    if (look >= 0) {
        const r::ClipRun run{{parts_.looks[static_cast<size_t>(look)].clip}, true};
        r::play_clip_run(run);
        if (gv::has_model()) gv::play_clip_run(run);
    } else {
        r::set_animation(-1);
        r::set_playing(false);
        gv::set_animation(-1);
        gv::set_playing(false);
    }
    g_app->anim_seek_dragging = false;
    sync_anim_timer();   // the clip chooser and Play follow
    for (const HWND view : {g_app->hwnd_model, g_app->bgfx_view_active ? g_app->hwnd_model_bgfx : nullptr})
        if (view) InvalidateRect(view, nullptr, FALSE);
}

void VariantFollower::wear(uint64_t token) {
    if (stop_) *stop_ = true;
    stop_.reset();
    wanted_ = kNone;
    trouble_.clear();
    if (token == g_app->material_set) return;
    wanted_ = token;
    stop_ = std::make_shared<std::atomic<bool>>(false);
    if (!worker_) worker_ = std::make_unique<ToolWorker>();
    const std::string dat = g_app->dat_loaded ? g_app->data_gw2.file_info.file_path : std::string();
    worker_->post(1, "", [this, token, dat, stop = stop_, of = model_, bytes = g_app->current_entry().decompressed](Gw2Dat*) -> ToolWorker::Done {
        std::shared_ptr<ModelPreview> made;
        try {
            if (!*stop) made = ex::load_with_materials(bytes, dat, token, [stop] { return stop->load(); });
        } catch (const std::exception&) {
            made = nullptr;
        }
        return [this, token, stop, of, made] {
            if (*stop || of.lock() != plain_model()) return;
            wanted_ = kNone;
            stop_.reset();
            if (made && show_with_materials(made, token)) read(made);
            else trouble_ = "These materials could not be loaded.";
        };
    });
}

} // namespace castlemist::ui::shell
