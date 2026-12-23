/// @file
/// @brief The shell's animation document cards (shell_anim_docs.h): the AnimDocsView
///        global's data and callbacks.

#include "shell_anim_docs.h"

#include "shell_anim.h"
#include "shell_app.h"

#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_catalog.h"

#include <algorithm>
#include <string_view>

namespace castlemist::shell {
namespace {

using std::chrono::milliseconds;
namespace ex = castlemist::extract;

slint::SharedString ss(const std::string& s) { return slint::SharedString(std::string_view(s)); }

constexpr size_t kChipsPerLine = 5;

const char kSeqNote[] =
    "Times are the stored values read as milliseconds (inferred: they match the clips' lengths). Trigger kinds, "
    "step types and flags are shown as stored: what they mean is UNPROVEN.";
const char kEmoteNote[] =
    "One row per model with its own timing for this emote. Intro, loop and outro in milliseconds; no loop is a "
    "one-shot. The start offset is shown as stored (UNPROVEN). Click a bar to play it below.";
const char kBoneNote[] =
    "A bone changes by its values times its region's value, within its min and max. Assumed: a size that "
    "stays on one bone does not move the bones after it.";

std::string grouped(size_t n) {
    std::string s = std::to_string(n);
    for (int at = static_cast<int>(s.size()) - 3; at > 0; at -= 3) s.insert(static_cast<size_t>(at), ",");
    return s;
}

} // namespace

AnimDocsViewer::AnimDocsViewer(App& app) : app_(app) { wire(); }

AnimDocsViewer::~AnimDocsViewer() { shutdown(); }

void AnimDocsViewer::shutdown() {
    move_rest_.stop();
    emote_player_.reset();
    bone_player_.reset();
    session_.reset();
    alive_.reset();
}

void AnimDocsViewer::wire() {
    const auto& v = app_.ui->global<AnimDocsView>();
    v.set_items(items_);
    v.set_cards(card_model_);
    v.set_emote_rows(emote_model_);
    v.set_bone_rows(bone_model_);
    v.on_filter_edited([this](slint::SharedString t) { set_filter(std::string(t.data(), t.size())); });
    v.on_item_clicked([this](int row) {
        move_rest_.stop();
        click_item(row);
    });
    v.on_item_moved([this](int row) {
        // The keys: show the row once they rest.
        pending_row_ = row;
        move_rest_.start(slint::TimerMode::SingleShot, milliseconds(120), [this] {
            const int row = pending_row_;
            pending_row_ = -1;
            if (row >= 0) click_item(row);
        });
    });
    v.on_card_play([this](int card) { play_card(card); });
    v.on_open_graph([this] { show_graph(true); });
    v.on_emote_open([this](int row) { open_emote_row(row); });
    emote_player_ = std::make_unique<EmotePlayer>(app_);
    v.on_emote_play([this](int row) { play_emote_row(row); });
    v.on_emote_play_toggled([this] { emote_player_->toggle_play(); });
    v.on_emote_loop_toggled([this] { emote_player_->toggle_loop(); });
    v.on_emote_view_reset([this] { emote_player_->reset_view(); });
    bone_player_ = std::make_unique<BonePlayer>(app_);
    v.on_open_tree([this] { open_tree(); });

    cm::AnimDocsSession::Env env = cm::anim_docs_session_env();
    const std::weak_ptr<bool> alive = alive_;
    env.post = [alive](std::function<void()> f) {
        slint::invoke_from_event_loop([alive, f = std::move(f)] {
            if (!alive.expired()) f();
        });
    };
    env.changed = [this] { sync(); };
    session_ = std::make_unique<cm::AnimDocsSession>(std::move(env));
}

const cm::AnimDocsState* AnimDocsViewer::state() const { return session_ ? &session_->state() : nullptr; }

bool AnimDocsViewer::settled() const { return session_ && !session_->state().loading && session_->idle(); }

bool AnimDocsViewer::can_play() const { return app_.ctl_ids_ok && app_.anim != nullptr; }

// ----------------------------------------------------------------- entries --

void AnimDocsViewer::entry_opened() {
    cm::set_anim_sequences_3d(false);
    move_rest_.stop();
    pending_row_ = -1;
    if (emote_player_) emote_player_->leave();
    if (bone_player_) bone_player_->close();
    if (session_) session_->close();
}

void AnimDocsViewer::entry_applied(uint32_t) {
    ++doc_;
    open_current();
}

void AnimDocsViewer::open_current() {
    if (!session_) return;
    const cm::AnimDocEntry e = cm::anim_doc_entry();
    if (!e.kind) {
        session_->close();
        return;
    }
    // Already open: the anic file back from its graph face, read with this template.
    if (cm::anim_doc_is_open(session_->state(), e, doc_)) return;
    move_rest_.stop();
    pending_row_ = -1;
    filter_.clear();
    shown_ = -1;
    playing_card_ = -1;
    dat_path_ = e.dat_path;
    tpl_ = e.tpl;
    const auto& v = app_.ui->global<AnimDocsView>();
    v.set_filter("");
    v.set_current(-1);
    v.set_list_scroll_y(0);
    session_->open(e.kind, e.base, e.bytes, doc_);
}

void AnimDocsViewer::show_graph(bool graph) {
    if (graph && !can_play()) return;
    cm::set_anim_sequences_3d(graph);
    app_.refresh_viewer();
    open_current();
}

// -------------------------------------------------------------------- sync --

void AnimDocsViewer::sync() {
    if (!session_ || !alive_ || app_.quitting) return;
    const cm::AnimDocsState& s = session_->state();
    const auto& v = app_.ui->global<AnimDocsView>();
    v.set_kind(s.kind);
    v.set_loading(s.loading);
    v.set_error(ss(s.error));
    v.set_can_play(can_play());
    if (s.serial == seen_) return;
    seen_ = s.serial;
    shown_ = -1;
    bone_rows_.clear();
    std::vector<AnimDocBoneRow> bones;
    std::string summary;
    if (s.kind == 3 && s.bones && s.bones->ok) {
        bone_rows_ = cm::bone_scale_rows(*s.bones);
        summary = cm::bone_scale_summary(*s.bones);
        for (const cm::BoneScaleRow& r : bone_rows_) {
            AnimDocBoneRow it{};
            it.kind = static_cast<int>(r.kind);
            it.name = ss(r.name);
            it.value = ss(r.value);
            it.range = ss(r.range);
            it.rotate = ss(r.rotate);
            it.scale = ss(r.scale);
            it.translate = ss(r.translate);
            bones.push_back(it);
        }
    }
    if (emote_player_) {
        // The bodies come from the archive and the template this file was read with.
        EmotePlayer::Archive from;
        if (s.kind == 2 && s.emotes && s.emotes->ok) {
            from.dat_path = dat_path_;
            from.tpl = s.tpl;
            for (const castlemist::model::EmoteAnimation& e : s.emotes->emotes)
                for (const castlemist::model::EmoteAnimation::Timing& t : e.timings) from.models.push_back(t.modelFileId);
        }
        emote_player_->open(std::move(from));
    }
    if (bone_player_) {
        if (s.kind == 3 && s.bones && s.bones->ok) bone_player_->open(s.base, *s.bones, dat_path_, tpl_);
        else bone_player_->close();
    }
    bone_model_->set_vector(std::move(bones));
    v.set_summary(ss(summary));
    v.set_note(ss(s.kind == 1 ? kSeqNote : s.kind == 2 ? kEmoteNote : s.kind == 3 ? kBoneNote : ""));
    v.set_filter_placeholder(ss(s.kind == 2 && s.emotes ? "Filter " + grouped(s.emotes->emotes.size()) + " emotes\xE2\x80\xA6"
                                                        : std::string("Filter sequences or variants\xE2\x80\xA6")));
    rebuild_list();
    // The first row on show, as the reference browser opens on one.
    if (s.kind == 1 || s.kind == 2) {
        const size_t n = s.kind == 1 ? seq_rows_.size() : emote_rows_.size();
        if (n) click_item(0);
        else show_item(-1);
    } else {
        show_item(-1);
    }
}

void AnimDocsViewer::rebuild_list() {
    const cm::AnimDocsState& s = session_->state();
    seq_rows_.clear();
    emote_rows_.clear();
    std::vector<AnimDocListItem> items;
    std::string summary;
    if (s.kind == 1 && s.sequences && s.sequences->ok) {
        seq_rows_ = cm::seq_list_rows(*s.sequences, filter_);
        summary = cm::seq_list_summary(*s.sequences, seq_rows_);
        items.reserve(seq_rows_.size());
        for (const cm::SeqListRow& r : seq_rows_) {
            AnimDocListItem it{};
            it.name = ss(r.name);
            it.count = ss(std::to_string(r.variants));
            items.push_back(it);
        }
    } else if (s.kind == 2 && s.emotes && s.emotes->ok) {
        emote_rows_ = cm::emote_list_rows(*s.emotes, filter_);
        size_t timings = 0;
        for (const cm::EmoteListRow& r : emote_rows_) timings += static_cast<size_t>(r.variants);
        summary = grouped(emote_rows_.size()) + " of " + grouped(s.emotes->emotes.size()) + " emotes \xC2\xB7 " +
                  grouped(timings) + " timings \xC2\xB7 anim chunk version " + std::to_string(s.emotes->version);
        items.reserve(emote_rows_.size());
        for (const cm::EmoteListRow& r : emote_rows_) {
            AnimDocListItem it{};
            it.name = ss(r.name);
            it.count = ss(std::to_string(r.variants));
            items.push_back(it);
        }
    }
    items_->set_vector(std::move(items));
    app_.ui->global<AnimDocsView>().set_list_summary(ss(summary));
}

void AnimDocsViewer::set_filter(const std::string& text) {
    // A row the keys picked in the old list names another line in the new one.
    move_rest_.stop();
    pending_row_ = -1;
    filter_ = text;
    const auto& v = app_.ui->global<AnimDocsView>();
    if (v.get_filter() != ss(text)) v.set_filter(ss(text));
    if (!session_) return;
    rebuild_list();
    v.set_list_scroll_y(0);
    // Keep what is on show when the filter still lists it.
    const cm::AnimDocsState& s = session_->state();
    int row = -1;
    if (s.kind == 1)
        for (size_t i = 0; i < seq_rows_.size(); ++i)
            if (seq_rows_[i].sequence == shown_) row = static_cast<int>(i);
    if (s.kind == 2)
        for (size_t i = 0; i < emote_rows_.size(); ++i)
            if (emote_rows_[i].emote == shown_) row = static_cast<int>(i);
    v.set_current(row);
    // The filter hides the emote on show: the page asks for a pick, so nothing plays.
    if (row < 0 && emote_player_) emote_player_->stop();
}

void AnimDocsViewer::click_item(int row) {
    if (!session_) return;
    const cm::AnimDocsState& s = session_->state();
    int item = -1;
    if (s.kind == 1 && row >= 0 && static_cast<size_t>(row) < seq_rows_.size()) item = seq_rows_[static_cast<size_t>(row)].sequence;
    if (s.kind == 2 && row >= 0 && static_cast<size_t>(row) < emote_rows_.size()) item = emote_rows_[static_cast<size_t>(row)].emote;
    if (item < 0) return;
    app_.ui->global<AnimDocsView>().set_current(row);
    show_item(item);
}

void AnimDocsViewer::show_item(int item) {
    const cm::AnimDocsState& s = session_->state();
    const auto& v = app_.ui->global<AnimDocsView>();
    shown_ = item;
    if (emote_player_) emote_player_->stop();
    playing_card_ = -1;
    cards_.clear();
    emote_variants_.clear();
    std::vector<AnimDocVariant> cards;
    std::vector<AnimDocEmoteRow> erows;
    std::string title, subtitle, clips;
    if (s.kind == 1 && s.sequences && item >= 0 && static_cast<size_t>(item) < s.sequences->sequences.size()) {
        const castlemist::model::AnimSequence& q = s.sequences->sequences[static_cast<size_t>(item)];
        cards_ = cm::seq_cards(q);
        title = cm::seq_name(q.sequence);
        subtitle = std::to_string(cards_.size()) + (cards_.size() == 1 ? " variant" : " variants");
        for (const cm::SeqCard& c : cards_) {
            AnimDocVariant it{};
            it.name = ss(c.name);
            it.facts = ss(c.facts);
            it.flags = ss(c.flags);
            it.charge = ss(c.charge);
            std::vector<AnimDocSegment> segs;
            for (const cm::SeqSegment& g : c.segments) {
                AnimDocSegment x{};
                x.start = g.start;
                x.span = g.span;
                x.label = ss(g.label);
                x.move = g.move;
                segs.push_back(x);
            }
            std::vector<AnimDocMarker> marks;
            for (const cm::SeqMarker& m : c.markers) {
                AnimDocMarker x{};
                x.pos = m.pos;
                x.kind = m.kind;
                x.outside = m.outside;
                marks.push_back(x);
            }
            std::vector<AnimDocStep> steps;
            for (const cm::SeqStepRow& r : c.steps) {
                AnimDocStep x{};
                x.index = ss(r.index);
                x.step = ss(r.step);
                x.type = ss(r.type);
                x.duration = ss(r.duration);
                x.speed = ss(r.speed);
                x.velocity = ss(r.velocity);
                x.flags = ss(r.flags);
                steps.push_back(x);
            }
            std::vector<AnimDocChipLine> lines;
            for (size_t k = 0; k < c.chips.size(); k += kChipsPerLine) {
                std::vector<AnimDocChip> chips;
                for (size_t j = k; j < c.chips.size() && j < k + kChipsPerLine; ++j) {
                    AnimDocChip x{};
                    x.text = ss(c.chips[j].text);
                    x.kind = c.chips[j].kind;
                    x.tip = ss(c.chips[j].tip);
                    chips.push_back(x);
                }
                AnimDocChipLine line{};
                line.chips = std::make_shared<slint::VectorModel<AnimDocChip>>(std::move(chips));
                lines.push_back(line);
            }
            it.segments = std::make_shared<slint::VectorModel<AnimDocSegment>>(std::move(segs));
            it.markers = std::make_shared<slint::VectorModel<AnimDocMarker>>(std::move(marks));
            it.steps = std::make_shared<slint::VectorModel<AnimDocStep>>(std::move(steps));
            it.chip_lines = std::make_shared<slint::VectorModel<AnimDocChipLine>>(std::move(lines));
            it.playing = false;
            cards.push_back(it);
        }
    } else if (s.kind == 2 && s.emotes && item >= 0 && static_cast<size_t>(item) < s.emotes->emotes.size()) {
        const castlemist::model::EmoteAnimation& e = s.emotes->emotes[static_cast<size_t>(item)];
        emote_variants_ = cm::emote_variant_rows(e, [this](uint32_t file) { return kind_of_file(file); });
        title = cm::anim_token_name(e.token & 0x0FFFFFFFFFFFFFFFull);
        subtitle = std::to_string(emote_variants_.size()) + (emote_variants_.size() == 1 ? " timing" : " timings") +
                   " (one per model: body type, mount or prop)";
        clips = cm::emote_clip_line(e);
        for (const cm::EmoteVariantRow& r : emote_variants_) {
            AnimDocEmoteRow it{};
            it.file = ss(r.file_label);
            it.kind = ss(r.kind);
            it.intro = r.intro;
            it.loop = r.loop;
            it.outro = r.outro;
            it.total = ss(r.total);
            it.parts = ss(r.parts);
            it.blend = ss(r.blend);
            it.start = ss(r.start);
            it.link = r.file && cm::base_of_file_id(r.file) != 0;
            erows.push_back(it);
        }
    }
    card_model_->set_vector(std::move(cards));
    v.set_cards_scroll_y(0);
    emote_model_->set_vector(std::move(erows));
    v.set_title(ss(title));
    v.set_subtitle(ss(subtitle));
    v.set_clip_line(ss(clips));
}

std::string AnimDocsViewer::kind_of_file(uint32_t fileId) const {
    const uint32_t base = cm::base_of_file_id(fileId);
    if (!base) return "not in this archive";
    const cm::Catalog* cat = app_.cat.get();
    if (!cat || !cat->indexed) return "";
    const auto it = cat->row_of_base.find(base);
    return it == cat->row_of_base.end() ? std::string() : std::string(cm::kind_label(cat->kind_of_row(it->second)));
}

// ------------------------------------------------------------------ clicks --

void AnimDocsViewer::play_card(int card) {
    if (!session_ || card < 0 || static_cast<size_t>(card) >= cards_.size() || !can_play()) return;
    const cm::AnimDocsState& s = session_->state();
    if (s.kind != 1 || !s.sequences || shown_ < 0 || static_cast<size_t>(shown_) >= s.sequences->sequences.size()) return;
    const uint64_t sequence = s.sequences->sequences[static_cast<size_t>(shown_)].sequence;
    const int variant = cards_[static_cast<size_t>(card)].variant;
    playing_card_ = card;
    show_graph(true);
    app_.anim->show_sequence(sequence, variant);
}

void AnimDocsViewer::open_tree() {
    if (!session_ || !can_play()) return;
    const cm::AnimDocsState& s = session_->state();
    if (s.kind != 1 || !s.sequences || shown_ < 0 || static_cast<size_t>(shown_) >= s.sequences->sequences.size()) return;
    const uint64_t sequence = s.sequences->sequences[static_cast<size_t>(shown_)].sequence;
    show_graph(true);
    app_.anim->show_tree(sequence);
}

void AnimDocsViewer::open_emote_row(int row) {
    if (row < 0 || static_cast<size_t>(row) >= emote_variants_.size()) return;
    const uint32_t file = emote_variants_[static_cast<size_t>(row)].file;
    const uint32_t base = file ? cm::base_of_file_id(file) : 0;
    if (base) app_.open_base(base);
}

void AnimDocsViewer::play_emote_row(int row) {
    if (!session_ || !emote_player_ || row < 0 || static_cast<size_t>(row) >= emote_variants_.size()) return;
    const cm::AnimDocsState& s = session_->state();
    if (s.kind != 2 || !s.emotes || shown_ < 0 || static_cast<size_t>(shown_) >= s.emotes->emotes.size()) return;
    const castlemist::model::EmoteAnimation& e = s.emotes->emotes[static_cast<size_t>(shown_)];
    if (static_cast<size_t>(row) >= e.timings.size()) return;
    cm::EmoteAsk ask;
    ask.token = e.token;
    ask.timing = e.timings[static_cast<size_t>(row)];  // a row per timing, in its order
    ask.graph_base = app_.anim ? app_.anim->graph_base() : 0;
    const cm::EmoteVariantRow& r = emote_variants_[static_cast<size_t>(row)];
    emote_player_->play(row, ask, r.intro + r.loop + r.outro);
}

void AnimDocsViewer::place_view() {
    if (emote_player_) emote_player_->place_view();
    if (bone_player_) bone_player_->place_view();
}

} // namespace castlemist::shell
