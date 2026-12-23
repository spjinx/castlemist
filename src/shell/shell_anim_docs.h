/// @file
/// @brief The shell's animation document cards (ui/anim_docs.slint): the anic file's
///        sequences, the emote file and the bone scale files.
///
/// One AnimDocsViewer per App. It owns the reading session
/// (castlemist/ui/shell_anim_docs.h, AnimDocsSession: one worker thread), turns its
/// state into what the AnimDocsView global shows, and answers the cards' clicks: a
/// variant's "Play in 3D" turns the anic entry to the animation viewer's graph
/// (shell_anim.h) and plays the variant there; an emote's model id opens the model; a
/// click on an emote variant's bar plays it on the card (shell_emote_play.h); a bone scale
/// file shows on its model, with sliders (shell_bone_play.h).
///
/// UI thread throughout; the session's results arrive on it through
/// slint::invoke_from_event_loop.

#pragma once

#include <memory>
#include <string>
#include <vector>

#include "shell.h"  // generated from ui/shell.slint (AnimDocsView and its structs)

#include "castlemist/ui/shell_anim_docs.h"

#include "shell_bone_play.h"
#include "shell_emote_play.h"

namespace castlemist::shell {

namespace cm = castlemist::ui::shell;
class App;

class AnimDocsViewer {
public:
    explicit AnimDocsViewer(App& app);
    ~AnimDocsViewer();

    /// Another entry started loading: let go of the one on show; the anic file opens
    /// on its sequence cards again. A loose file comes with no such event: the App
    /// calls this before it applies one.
    void entry_opened();
    /// The classic pane applied an entry: open it here if it is one of the documents.
    /// Every applied file is a new document, even with the same base id (loose files
    /// all have base 0).
    void entry_applied(uint32_t base);
    /// The anic file's face: false its sequence cards, true the animation graph and
    /// its 3D view. Picks the viewer again.
    void show_graph(bool graph);
    void shutdown();

    // ---- what the AnimDocsView callbacks do (also driven by the tour) ----
    void set_filter(const std::string& text);
    void click_item(int row);
    void play_card(int card);
    void open_emote_row(int row);
    void play_emote_row(int row);

    /// Keeps the emote card's 3D view in its place (App::sync_host).
    void place_view();
    /// The anic file's proposed blend tree in the animation viewer, for the sequence on show.
    void open_tree();

    // ---- state, for the tour ----
    const cm::AnimDocsState* state() const;
    bool settled() const;
    const std::vector<cm::SeqListRow>& seq_rows() const { return seq_rows_; }
    const std::vector<cm::EmoteListRow>& emote_rows() const { return emote_rows_; }
    const std::vector<cm::SeqCard>& cards() const { return cards_; }
    const std::vector<cm::EmoteVariantRow>& emote_variants() const { return emote_variants_; }
    const std::vector<cm::BoneScaleRow>& bone_rows() const { return bone_rows_; }
    EmotePlayer& emote_player() { return *emote_player_; }

private:
    void wire();
    void open_current();
    void sync();
    void rebuild_list();
    void show_item(int row);
    bool can_play() const;
    std::string kind_of_file(uint32_t fileId) const;

    App& app_;
    std::unique_ptr<cm::AnimDocsSession> session_;
    std::unique_ptr<EmotePlayer> emote_player_;
    std::unique_ptr<BonePlayer> bone_player_;
    std::shared_ptr<const nlohmann::json> tpl_;  ///< the struct template loaded with it
    std::string dat_path_;   ///< the archive the open document came with
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    uint64_t seen_ = 0;
    uint64_t doc_ = 0;       ///< grows with every applied file
    std::string filter_;
    int shown_ = -1;         ///< the sequence or emote on show (index into the document), -1 none
    int playing_card_ = -1;  ///< the card last sent to the 3D view
    slint::Timer move_rest_;
    int pending_row_ = -1;

    std::vector<cm::SeqListRow> seq_rows_;
    std::vector<cm::EmoteListRow> emote_rows_;
    std::vector<cm::SeqCard> cards_;
    std::vector<cm::EmoteVariantRow> emote_variants_;
    std::vector<cm::BoneScaleRow> bone_rows_;

    std::shared_ptr<slint::VectorModel<AnimDocListItem>> items_ = std::make_shared<slint::VectorModel<AnimDocListItem>>();
    std::shared_ptr<slint::VectorModel<AnimDocVariant>> card_model_ = std::make_shared<slint::VectorModel<AnimDocVariant>>();
    std::shared_ptr<slint::VectorModel<AnimDocEmoteRow>> emote_model_ = std::make_shared<slint::VectorModel<AnimDocEmoteRow>>();
    std::shared_ptr<slint::VectorModel<AnimDocBoneRow>> bone_model_ = std::make_shared<slint::VectorModel<AnimDocBoneRow>>();
};

/// CASTLEMIST_SHELL_TOUR_ANIMDOCS=<dir>: opens the anic file's sequence cards, a
/// variant in the 3D view, the emote file, a bone scale file and an animation set,
/// writes a PNG of each into <dir> with tour.txt, and closes the application
/// (shell_anim_docs_tour.cpp).
std::shared_ptr<void> make_anim_docs_tour(App& app, const std::string& dir);

} // namespace castlemist::shell
