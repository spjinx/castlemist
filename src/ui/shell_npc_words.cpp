/// @file
/// @brief The words of the NPC window (castlemist/ui/shell_npc_words.h).

#include "castlemist/ui/shell_npc_words.h"

#include "castlemist/format/text_variants.h"
#include "castlemist/format/text_voices.h"

#include <algorithm>
#include <set>

namespace castlemist::ui::shell {

const NpcText* NpcWords::find(uint32_t text) const {
    const auto it = texts.find(text);
    return it == texts.end() ? nullptr : &it->second;
}

NpcVoices::NpcVoices(const std::vector<uint8_t>& voices, const std::vector<uint8_t>& variants) {
    const auto add = [&](uint32_t text, uint32_t voice) {
        if (!text || !voice || by_text_.size() >= kMaxPackLines) return;
        by_text_.emplace_back(text, voice);
        by_voice_.emplace_back(voice, text);
    };
    std::vector<txtv::TextVoice> lines;
    if (txtv::read(voices, lines))
        for (const auto& l : lines) add(l.text_id, l.voice_id);
    std::vector<txtvari::VariantRecord> rows;
    if (txtvari::read(variants, rows))
        for (const auto& r : rows)
            for (uint32_t k = 0; k < std::min(r.count, kMaxPackVariants); ++k) add(r.text_id, txtvari::variant_id(variants, r, k));
    for (auto* v : {&by_text_, &by_voice_}) {
        std::sort(v->begin(), v->end());
        v->erase(std::unique(v->begin(), v->end()), v->end());
    }
}

std::vector<uint32_t> NpcVoices::of(uint32_t text) const {
    std::vector<uint32_t> out;
    for (auto it = std::lower_bound(by_text_.begin(), by_text_.end(), std::pair<uint32_t, uint32_t>(text, 0)); it != by_text_.end() && it->first == text; ++it)
        out.push_back(it->second);
    return out;
}

uint32_t NpcVoices::text_of(uint32_t voice) const {
    const auto it = std::lower_bound(by_voice_.begin(), by_voice_.end(), std::pair<uint32_t, uint32_t>(voice, 0));
    return it != by_voice_.end() && it->first == voice ? it->second : 0;
}

std::vector<NpcSceneLine> npc_scene_lines(const extract::CinematicView& scene, uint32_t file, uint32_t language) {
    std::vector<NpcSceneLine> out;
    std::set<std::pair<uint32_t, std::wstring>> seen;
    for (const extract::CinematicText& t : scene.text) {
        if (out.size() >= kMaxNpcSceneLines) break;
        const std::wstring* text = nullptr;
        for (const uint32_t wanted : {language, 0u})
            for (const auto& e : t.entries)
                if (!text && e.language == wanted && !e.text.empty()) text = &e.text;
        for (const auto& e : t.entries)
            if (!text && !e.text.empty()) text = &e.text;
        NpcSceneLine l{file, t.voiceId, 0, text ? *text : std::wstring()};
        if (l.text.empty() && !l.voice) continue;
        if (seen.emplace(l.voice, l.text).second) out.push_back(std::move(l));
    }
    return out;
}

NpcWords read_npc_words(PackBrowser& pack, const NpcFacts& facts, const NpcVoices& voices, const PackCancel& cancel,
                        const std::vector<uint32_t>& more) {
    NpcWords out;
    std::vector<uint32_t> ids = more;
    for (const NpcFact& f : facts.npcs) {
        ids.push_back(f.name_text);
        ids.push_back(f.about_text);
        ids.insert(ids.end(), f.lines.begin(), f.lines.end());
        for (uint32_t scene : f.scenes) {
            if (cancel()) return out;
            const auto [it, fresh] = out.scenes.try_emplace(scene);
            if (!fresh) continue;
            it->second = npc_scene_lines(extract::read_cinematic(pack.read_file(scene)), scene, pack.language_number());
            // A line without words of its own is one of the game's: its voice tells which.
            for (NpcSceneLine& l : it->second)
                if (l.text.empty() && (l.text_id = voices.text_of(l.voice))) ids.push_back(l.text_id);
        }
    }
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    ids.erase(ids.begin(), std::upper_bound(ids.begin(), ids.end(), 0u));
    std::vector<PackName> texts = pack.texts(ids, cancel);
    out.texts.reserve(ids.size());
    for (size_t i = 0; i < ids.size(); ++i) {
        NpcText t;
        static_cast<PackName&>(t) = std::move(texts[i]);
        t.file = pack.text_file(ids[i]);
        out.texts.emplace(ids[i], std::move(t));
    }
    for (auto& [scene, lines] : out.scenes)
        for (NpcSceneLine& l : lines)
            if (l.text_id)
                if (const NpcText* t = out.find(l.text_id); t && !t->locked) l.text = t->text;
    return out;
}

} // namespace castlemist::ui::shell
