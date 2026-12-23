/// @file
/// @brief The browser shell's viewer registry: which viewer shows an entry, where
///        it is hosted, and which header actions it offers.
/// @ingroup ui
///
/// Each format plugs in one way: one ViewerSpec. The shell asks pick_viewer() for
/// the entry's facts and shows the winner's host; a new viewer is one more spec,
/// never an edit to layout.cpp or preview.cpp (UI1 §3.4). Phase 1 registers the
/// existing surfaces, all hosted in the embedded classic pane
/// (docs/superpowers/plans/2026-12-18-slint-shell.md §3.2). Pure and tested headless.

#pragma once

#include <string>
#include <vector>

#include "castlemist/extract/entry_extractor.h"

namespace castlemist::ui::shell {

/// What the registry needs to know about the entry on show: cheap facts, read
/// once the preview's extraction has finished.
struct EntryFacts {
    bool loaded = false;           ///< an extraction finished for this entry
    bool loading = false;          ///< one is in flight
    PreviewKind kind = PreviewKind::None;
    bool has_model = false;        ///< ExtractedEntry::model is set
    bool star_ok = false;          ///< a STAR field that read
    bool video_open = false;       ///< the Bink stream opened
    bool pimg_atlas = false;       ///< a composed PIMG atlas
    bool has_clips = false;        ///< audio clips to play
    bool game_view = false;        ///< the "Game 1:1" bgfx surface is the active 3D view
    /// The animation viewer's entries (shell_anim.h anim_entry_kind): 1 an animation
    /// file (a MODL with clips and no geometry), 2 the animation graph (anic); 0 neither.
    int anim = 0;
    /// The image's preview payload is one the shell's own image viewer decodes
    /// (shell_image.h image_decodable); else the classic Direct3D view shows it.
    bool image_cpu = false;
    /// A text the shell's own text viewer shows (shell_text.h): kind Text.
    bool text_view = false;
    /// The audio viewers' documents (shell_audio.h audio_doc_kind): 1 a voice bank
    /// index (ABIX), 2 a sound script (AMSP), 3 a soundbank (ABNK); 0 none.
    int audio_doc = 0;
    /// The animation document cards (shell_anim_docs.h anim_doc_kind): 1 the anic file's
    /// sequences, 2 the emote file (emoc), 3 a bone scale file; 0 none.
    int anim_doc = 0;
    /// A Game Content Portal file (prlt): the portal viewer (shell_portal.h).
    bool portal = false;
    /// A content pack shown as XML instead of in the content browser (shell_portal.h
    /// content_xml_view).
    bool content_xml = false;
    /// A content pack shown as the object tree (shell_content_tree.h content_tree_view);
    /// above content_xml.
    bool content_tree = false;
    /// The cinematic timeline (shell_cinematic.h cinematic_doc): 1 a CINP it shows,
    /// 2 one that also has a movie the classic player plays; 0 neither.
    int cinematic_doc = 0;
    /// The character Composite (cmpc), for the composite data viewer (shell_composite.h).
    bool composite_doc = false;
    /// A model's collision file (hvkC) that read (shell_model_collision.h): 1, else 0.
    int model_collision_doc = 0;
    /// The web browser viewers' documents (shell_web.h WebDoc): 1 ICU data, 2 a Chromium
    /// resource pack, 3 a V8 startup snapshot, 4 a Flash movie; 0 none.
    int web_doc = 0;
    /// The font viewers' documents (shell_font.h FontDoc): 1 an outline font, 2 the
    /// bitmap font table, 3 one of its glyph files; 0 none.
    int font_doc = 0;
    /// The material viewer's document (shell_material.h material_doc_kind): 1 an AMAT.
    int material_doc = 0;
    /// The table viewers' documents (shell_tables.h table_doc_kind): 1 the map list
    /// (mMet), 2 the model collision manifest (cmaC); 0 neither.
    int table_doc = 0;
};

/// Where a viewer is drawn.
enum class ViewerHost {
    None,        ///< nothing to show (no selection)
    LegacyPane,  ///< the embedded classic preview pane (native D3D/bgfx/GDI surfaces)
    SlintCard,   ///< a Slint card in the preview body (phase 4 on)
};

struct ViewerSpec {
    const char* id;                    ///< "model.d3d11"
    const char* label;                 ///< "Model"
    int priority;                      ///< higher wins among those that accept
    bool (*accepts)(const EntryFacts&);
    ViewerHost host;
    std::vector<std::string> actions;  ///< command ids for the preview header, in order
};

/// Every registered viewer, highest priority first.
const std::vector<ViewerSpec>& viewers();
/// The viewer for @p facts: the highest priority that accepts. Never null (the
/// "none" and "hex" fallbacks accept everything).
const ViewerSpec& pick_viewer(const EntryFacts& facts);
/// A viewer by id, or null.
const ViewerSpec* find_viewer(const std::string& id);

/// Which chrome the shell gives viewer @p id (ui/viewer.slint, App::view_kind): 1
/// model, 2/20 image, 3 audio and 4 video (the media bar), 5 map, 6/7 an animation's
/// host, 21 text, 67 a model's collision (the 3D pane under the shell's bar), 40+ the
/// Slint cards; 0 the classic pane with no chrome of the
/// shell's. @p anim_ok: the classic animation controls were found. The classic
/// "cinematic" viewer playing its movie (@p f video_open) gets the video bar.
int view_kind_of(const std::string& id, const EntryFacts& f, bool anim_ok);

} // namespace castlemist::ui::shell
