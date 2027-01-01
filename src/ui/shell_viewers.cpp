/// @file
/// @brief The shell's viewer registry (castlemist/ui/shell_viewers.h).
///
/// Phase 1: the existing surfaces of the classic preview pane, one spec each, in
/// the order layout.cpp picks between them (layout_children: video before image,
/// the 3D views, audio, strs, the star map, then text). Their header actions are
/// the File menu's exports that apply to them.

#include "castlemist/ui/shell_viewers.h"

#include <algorithm>

namespace castlemist::ui::shell {
namespace {

const std::vector<std::string> kRaw = {"export.decompressed", "export.compressed"};

std::vector<std::string> with_raw(std::vector<std::string> v) {
    v.insert(v.end(), kRaw.begin(), kRaw.end());
    return v;
}

std::vector<ViewerSpec> build() {
    std::vector<ViewerSpec> v = {
        // The animation viewer (shell_anim.h): the classic 3D surface with the shell's
        // clip list, timeline and graph around it. Above the model viewers, which the
        // same entries would otherwise take (a skeleton file is a model without meshes).
        {"anim.clips", "Animation clips", 98, [](const EntryFacts& f) { return f.loaded && f.anim == 1; },
         ViewerHost::LegacyPane, with_raw({"export.gltf"})},
        {"anim.graph", "Animation graph", 97, [](const EntryFacts& f) { return f.loaded && f.anim == 2; },
         ViewerHost::LegacyPane, with_raw({"view.anim-sequences", "export.gltf"})},
        // The animation document cards (shell_anim_docs.h): the anic file's sequences (its
        // default face; "view.anim-graph" turns to the graph above), the emote file and
        // the bone scale files. Above anim.graph, which takes the anic file otherwise.
        {"anim.sequences", "Animation sequences", 99, [](const EntryFacts& f) { return f.loaded && f.anim_doc == 1; },
         ViewerHost::SlintCard, with_raw({"view.anim-graph"})},
        {"anim.emotes", "Emote animations", 74, [](const EntryFacts& f) { return f.loaded && f.anim_doc == 2; },
         ViewerHost::SlintCard, kRaw},
        {"anim.bone-scales", "Bone scales", 73, [](const EntryFacts& f) { return f.loaded && f.anim_doc == 3; },
         ViewerHost::SlintCard, kRaw},
        // The audio viewers (shell_audio.h): Slint cards with their own lists and player.
        // Above "audio" and "text", which the same entries would otherwise take.
        {"audio.index", "Voice bank index", 72, [](const EntryFacts& f) { return f.loaded && f.audio_doc == 1; },
         ViewerHost::SlintCard, kRaw},
        {"audio.script", "Sound script", 71, [](const EntryFacts& f) { return f.loaded && f.audio_doc == 2; },
         ViewerHost::SlintCard, kRaw},
        {"audio.bank", "Soundbank", 72, [](const EntryFacts& f) { return f.loaded && f.audio_doc == 3; },
         ViewerHost::SlintCard, kRaw},
        // The composite data viewer (shell_composite.h): a Slint card of its own.
        {"composite", "Composite data", 73, [](const EntryFacts& f) { return f.loaded && f.composite_doc; },
         ViewerHost::SlintCard, kRaw},
        // The web browser viewers (shell_web.h): ICU data, resource packs, V8 snapshots
        // and Flash movies, read by their own bytes. Above "text" and "hex".
        {"web.doc", "Web browser file", 70, [](const EntryFacts& f) { return f.loaded && f.web_doc != 0; },
         ViewerHost::SlintCard, kRaw},
        // The font viewers (shell_font.h): an outline font, the bitmap font table and its
        // glyph files, read by their own bytes. Above "text" and "hex".
        {"font.outline", "Font", 69, [](const EntryFacts& f) { return f.loaded && f.font_doc == 1; },
         ViewerHost::SlintCard, kRaw},
        {"font.table", "Bitmap font table", 69, [](const EntryFacts& f) { return f.loaded && f.font_doc == 2; },
         ViewerHost::SlintCard, kRaw},
        {"font.glyphs", "Bitmap font glyphs", 69, [](const EntryFacts& f) { return f.loaded && f.font_doc == 3; },
         ViewerHost::SlintCard, kRaw},
        // The shader viewer (shell_material.h): a Slint card with its techniques and programs.
        {"material.amat", "Shader", 70, [](const EntryFacts& f) { return f.loaded && f.material_doc == 1; },
         ViewerHost::SlintCard, kRaw},
        // A model's collision file (shell_model_collision.h): the classic 3D pane draws it
        // (the entry arrives as a model), under the shell's own bar. Above the model viewers.
        {"collision.model", "Model collision", 96, [](const EntryFacts& f) { return f.loaded && f.model_collision_doc == 1; },
         ViewerHost::LegacyPane, with_raw({"export.gltf"})},
        {"model.game11", "Model (Game 1:1)", 95,
         [](const EntryFacts& f) { return f.loaded && f.kind == PreviewKind::Model && f.has_model && f.game_view; },
         ViewerHost::LegacyPane, with_raw({"export.gltf", "export.gltf-atlas", "export.vrchat", "export.print3d", "export.simple-obj", "export.unity"})},
        {"model.d3d11", "Model", 90,
         [](const EntryFacts& f) { return f.loaded && f.kind == PreviewKind::Model && f.has_model; },
         ViewerHost::LegacyPane, with_raw({"export.gltf", "export.gltf-atlas", "export.vrchat", "export.print3d", "export.simple-obj", "export.unity"})},
        {"video.bink", "Video", 85,
         [](const EntryFacts& f) { return f.loaded && f.kind == PreviewKind::Video && f.video_open; },
         ViewerHost::LegacyPane, kRaw},
        // The cinematic timeline (shell_cinematic.h): a Slint card. Above "video.bink" and
        // "cinematic"; the classic movie player stays one header action away.
        {"cinematic.timeline.movie", "Cinematic timeline", 87, [](const EntryFacts& f) { return f.loaded && f.cinematic_doc == 2; },
         ViewerHost::SlintCard, with_raw({"view.cinematic-movie"})},
        {"cinematic.timeline", "Cinematic timeline", 86, [](const EntryFacts& f) { return f.loaded && f.cinematic_doc == 1; },
         ViewerHost::SlintCard, kRaw},
        {"cinematic", "Cinematic", 84,
         [](const EntryFacts& f) { return f.loaded && f.kind == PreviewKind::Cinematic; },
         ViewerHost::LegacyPane, with_raw({"view.cinematic-timeline"})},
        // The shell's own image viewer (ui/image_view.slint): every image it decodes.
        // The classic specs below stay for the rest (BC6H, 16-bit layouts).
        {"image.atlas.view", "World map atlas", 83,
         [](const EntryFacts& f) { return f.loaded && f.kind == PreviewKind::Image && f.pimg_atlas && f.image_cpu; },
         ViewerHost::SlintCard, with_raw({"export.png"})},
        {"image.view", "Image", 82,
         [](const EntryFacts& f) { return f.loaded && f.kind == PreviewKind::Image && f.image_cpu; },
         ViewerHost::SlintCard, with_raw({"export.png"})},
        {"image.atlas", "World map atlas", 81,
         [](const EntryFacts& f) { return f.loaded && f.kind == PreviewKind::Image && f.pimg_atlas; },
         ViewerHost::LegacyPane, kRaw},
        {"image", "Image", 80, [](const EntryFacts& f) { return f.loaded && f.kind == PreviewKind::Image; },
         ViewerHost::LegacyPane, kRaw},
        {"map", "Map", 75, [](const EntryFacts& f) { return f.loaded && f.kind == PreviewKind::Map; },
         ViewerHost::LegacyPane, with_raw({"go.open-in-map-window", "export.world", "export.skybox", "export.unity"})},
        {"audio", "Audio", 70, [](const EntryFacts& f) { return f.loaded && f.kind == PreviewKind::Audio; },
         ViewerHost::LegacyPane, kRaw},
        // The Game Content Portal viewer and the content database's XML (shell_portal.h),
        // then the content database itself (shell_content.h).
        {"portal", "Game Content Portal", 67, [](const EntryFacts& f) { return f.loaded && f.portal; },
         ViewerHost::SlintCard, kRaw},
        // The table viewers (shell_tables.h): the map list and the collision manifest.
        {"table.maps", "Map list", 67, [](const EntryFacts& f) { return f.loaded && f.table_doc == 1; },
         ViewerHost::SlintCard, kRaw},
        {"table.collision", "Model collision table", 67, [](const EntryFacts& f) { return f.loaded && f.table_doc == 2; },
         ViewerHost::SlintCard, kRaw},
        {"content.tree", "Object tree", 68,
         [](const EntryFacts& f) { return f.loaded && f.kind == PreviewKind::Content && f.content_tree; },
         ViewerHost::SlintCard, with_raw({"view.content-browser", "view.content-xml"})},
        {"content.xml", "Content XML", 66,
         [](const EntryFacts& f) { return f.loaded && f.kind == PreviewKind::Content && f.content_xml; },
         ViewerHost::SlintCard, with_raw({"view.content-browser", "view.content-tree", "shell.save-content-xml"})},
        {"content", "Game content", 65, [](const EntryFacts& f) { return f.loaded && f.kind == PreviewKind::Content; },
         ViewerHost::SlintCard, with_raw({"view.content-tree", "view.content-xml"})},
        {"strings", "String table", 60, [](const EntryFacts& f) { return f.loaded && f.kind == PreviewKind::Strs; },
         ViewerHost::LegacyPane, kRaw},
        {"stars", "Star map", 55, [](const EntryFacts& f) { return f.loaded && f.kind == PreviewKind::StarField && f.star_ok; },
         ViewerHost::LegacyPane, kRaw},
        {"model.summary", "Model (no meshes)", 50,
         [](const EntryFacts& f) { return f.loaded && f.kind == PreviewKind::Model; }, ViewerHost::LegacyPane, kRaw},
        // The shell's own text viewer (ui/text_view.slint): highlighting, wrapping.
        {"text.view", "Text", 21, [](const EntryFacts& f) { return f.loaded && f.text_view; },
         ViewerHost::SlintCard, kRaw},
        {"text", "Text", 20, [](const EntryFacts& f) { return f.loaded; }, ViewerHost::LegacyPane, kRaw},
        {"loading", "Loading", 10, [](const EntryFacts& f) { return f.loading; }, ViewerHost::LegacyPane, {}},
        {"none", "Nothing selected", 0, [](const EntryFacts&) { return true; }, ViewerHost::None, {}},
    };
    std::stable_sort(v.begin(), v.end(), [](const ViewerSpec& a, const ViewerSpec& b) { return a.priority > b.priority; });
    return v;
}

} // namespace

const std::vector<ViewerSpec>& viewers() {
    static const std::vector<ViewerSpec> v = build();
    return v;
}

const ViewerSpec& pick_viewer(const EntryFacts& facts) {
    for (const ViewerSpec& s : viewers())
        if (s.accepts(facts)) return s;
    return viewers().back();
}

const ViewerSpec* find_viewer(const std::string& id) {
    for (const ViewerSpec& s : viewers())
        if (id == s.id) return &s;
    return nullptr;
}

int view_kind_of(const std::string& vid, const EntryFacts& f, bool anim_ok) {
    return (vid == "model.d3d11" || vid == "model.game11") ? 1
           : (vid == "image.view" || vid == "image.atlas.view") ? 20
           : vid == "text.view"                            ? 21
           : (vid == "image" || vid == "image.atlas")      ? 2
           : vid == "audio"                                ? 3
           : vid == "video.bink"                           ? 4
           : vid == "cinematic" && f.video_open            ? 4  // the Movie view: play, pause, seek
           : vid == "map"                                  ? 5
           : vid == "anim.clips" && anim_ok                ? 6
           : vid == "anim.graph" && anim_ok                ? 7
           : vid == "audio.index"                          ? 40
           : vid == "audio.script"                         ? 41
           : vid == "audio.bank"                           ? 44
           : vid == "anim.sequences"                       ? 50
           : vid == "anim.emotes"                          ? 51
           : vid == "anim.bone-scales"                     ? 52
           : vid == "portal"                               ? 60
           : vid == "content.xml"                          ? 61
           : vid == "content"                              ? 65
           : vid == "content.tree"                         ? 68
           : vid.rfind("cinematic.timeline", 0) == 0       ? 42
           : vid == "composite"                            ? 62
           : vid == "collision.model"                      ? 67
           : vid == "web.doc"                              ? 53
           : vid == "table.maps"                           ? 63
           : vid == "table.collision"                      ? 64
           : vid.rfind("font.", 0) == 0                    ? 66
           : vid == "material.amat"                        ? 43
                                                           : 0;
}

} // namespace castlemist::ui::shell
