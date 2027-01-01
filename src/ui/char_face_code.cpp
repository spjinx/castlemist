#include "castlemist/ui/char_face_code.h"

#include <algorithm>
#include <filesystem>
#include <fstream>

#include "castlemist/format/composite.h"
#include "castlemist/ripper/face_morphs.h"
#include "castlemist/ripper/saved_look.h"
#include "castlemist/ui/char_editor.h"

namespace castlemist::ui::char_editor {
namespace {

ripper::LookLists lists_of(Editor& editor, const std::vector<face::SliderSet>& sets, const std::string& race) {
    ripper::LookLists l;
    if (const auto comp = editor.composite_file()) l.race = comp->race(race);   // the editor keeps it
    for (const face::SliderSet& s : sets)
        if (s.race == race) l.sliders = &s;
    return l;
}

} // namespace

std::string saved_look_who(const look::SavedLook& look) { return look.usable() ? race_label(look.race_key()) : std::string(); }

std::string face_code_file(const std::wstring& path) {
    constexpr uintmax_t kMost = 64 * 1024;
    std::error_code ec;
    const std::filesystem::path p(path);
    const uintmax_t size = std::filesystem::is_regular_file(p, ec) ? std::filesystem::file_size(p, ec) : 0;
    if (ec || size == 0 || size > kMost) return {};
    std::ifstream in(p, std::ios::binary);
    std::string text(static_cast<size_t>(size), '\0');
    if (!in.read(text.data(), static_cast<std::streamsize>(text.size()))) return {};
    if (text.starts_with("\xFF\xFE")) std::erase(text, '\0');   // Notepad's "Unicode": a code is plain letters
    return text;
}

LookChange with_saved_look(Editor& editor, Gw2Dat& dat, const look::SavedLook& look) {
    LookChange out;
    const std::string race = look.race_key();
    const auto& races = editor.races();
    const auto sets = ripper::face_slider_sets(dat);
    const ripper::LookLists lists = lists_of(editor, *sets, race);
    if (!lists.race || std::find(races.begin(), races.end(), race) == races.end()) {
        out.error = "This race is not in your game files.";
        return out;
    }
    const std::string was = editor.live() && editor.race() >= 0 ? races[static_cast<size_t>(editor.race())] : std::string();
    if (!was.empty()) {
        editor.composed(out.manifest, out.options, &out.outfit);
        Extras x = editor.extras();   // the weapon sets, and how each weapon is held; the head is the look's
        x.head.clear();
        x.hidden.clear();
        x.shown.clear();
        for (const Slot s : {Slot::Hair, Slot::Face}) x.gone.erase(s);
        out.extras = std::make_shared<const Extras>(std::move(x));
    }
    out.manifest.name.clear();
    out.manifest.race = look.race();
    out.manifest.gender = look.gender();
    if (!was.empty() && was != race) {
        // The same armor, as this race has it.
        const auto comp = editor.composite_file();
        size_t gone = 0;
        std::erase_if(out.manifest.pieces, [&](character::ManifestPiece& p) {
            if (p.skin_type != "Armor") return false;
            const composite::CompositeFileData* fd = p.skin_token ? comp->piece(*lists.race, p.skin_token) : nullptr;
            if (!fd || !fd->mesh_base) return ++gone, true;
            p.file_ids = {fd->mesh_base};
            return false;
        });
        if (gone) out.left_out.push_back(gone == 1 ? "a piece of armor this race does not have" : "armor this race does not have");
    }
    ripper::apply_saved_look(out.options, look, lists, &out.left_out);
    return out;
}

std::optional<look::SavedLook> saved_look_on_show(Editor& editor, Gw2Dat& dat, const std::optional<look::SavedLook>& opened,
                                                  std::vector<std::string>& close_to) {
    if (!editor.live() || editor.race() < 0) return std::nullopt;
    const std::string race = editor.races()[static_cast<size_t>(editor.race())];
    const auto sets = ripper::face_slider_sets(dat);
    const ripper::LookLists lists = lists_of(editor, *sets, race);
    if (!lists.race) return std::nullopt;
    character::CharacterManifest worn;
    ripper::AssemblyOptions options;
    editor.composed(worn, options);
    const look::SavedLook base = opened && opened->race_key() == race ? *opened : ripper::a_saved_look(lists);
    return ripper::saved_look_of(options, lists, base, &close_to);
}

std::string words_of(const std::vector<std::string>& things) {
    std::string s;
    for (size_t i = 0; i < things.size(); ++i) s += (i == 0 ? "" : i + 1 == things.size() ? " and " : ", ") + things[i];
    return s;
}

} // namespace castlemist::ui::char_editor
