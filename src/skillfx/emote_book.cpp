#include "castlemist/skillfx/emote_book.h"

#include "detail/content_reader.h"

#include <algorithm>

namespace castlemist::skillfx {

namespace {

using detail::At;
using detail::Reader;

constexpr uint32_t kSkill = 64, kCreature = 67, kEffect = 183;

template <class T>
const T* by_id(const std::vector<T>& all, uint32_t id) {
    const auto at = std::ranges::lower_bound(all, id, {}, &T::id);
    return at != all.end() && at->id == id ? &*at : nullptr;
}

/// 48 bytes each: the effect, its time, its rule, its place, and who has it. That an effect stays where it began is a
/// flag of the effect itself (SkillPart::stays), not of the rule. Only such a one is moved: from the character's own place,
/// not from its point, and the y of the three floats goes ahead, which is -y of a body (0x14113f3d0).
std::vector<EmoteEffect> emote_effects(const Reader& r, At o) {
    std::vector<EmoteEffect> out;
    const auto list = r.ptr(o, 64);
    const uint32_t n = r.u32(o, 72);
    if (!list || n > detail::kMost) return out;
    for (uint32_t i = 0; i < n; ++i) {
        const At e{list->pack, list->off + 48 * i};
        const auto effect = r.ptr(e, 0);
        if (!r.object(effect, kEffect)) continue;
        SkillPart use;
        use.moment = moment::kCast;
        use.place = place::kBody;
        use.entry = static_cast<uint16_t>(i);
        for (SkillPart& p : detail::read_effect(r, *effect, use)) {
            EmoteEffect one;
            const uint32_t rule = r.u32(e, 16);
            one.held = rule & 1, one.fades = rule & 2;
            if (const uint32_t ms = r.u32(e, 8); ms && !one.held) p.last_ms = ms;
            for (uint32_t k = 0; k < 3 && p.stays; ++k)
                if (const float v = r.f32(e, 20 + 4 * k); std::fabs(v) < 10000 && v != 0) one.from[k] = k < 2 ? -v : v, p.bone = 0;
            one.race = static_cast<uint8_t>(std::min<uint32_t>(r.u32(e, 36), kAllRaces));
            one.sex = static_cast<uint8_t>(std::min<uint32_t>(r.u32(e, 40), kBothSexes));
            one.part = std::move(p);
            out.push_back(std::move(one));
        }
    }
    return out;
}

BookEmote read_emote(const Reader& r, At o, const cntc::Object& object) {
    BookEmote e;
    e.id = r.u32(o, 40), e.flags = r.u32(o, 44);
    e.pack = r.pack_file(o), e.offset = o.off;
    e.folder = object.namespace_index;
    e.text = r.u32(o, 48), e.text_to = r.u32(o, 52), e.unlock_text = r.u32(o, 104);
    e.clip = r.u64(o, 56);
    e.effects = emote_effects(r, o);
    return e;
}

bool same_look(const SkillPart& a, const SkillPart& b) {
    return a.kind == b.kind && a.model == b.model && a.clip == b.clip && a.bone == b.bone && a.delay_ms == b.delay_ms && a.sound == b.sound &&
           a.cues == b.cues && a.picture == b.picture &&
           (a.model || a.sound || a.picture || !a.cues.empty() || (a.pack == b.pack && a.offset == b.offset));
}

BookFinisher read_finisher(const Reader& r, At o) {
    BookFinisher f;
    f.id = r.u32(o, 40);
    f.pack = r.pack_file(o), f.offset = o.off;
    // It stands upright on the point of one who lies there: no entry has a mode that turns with the body.
    // Its own list, 24 bytes each: the effect, and the milliseconds after the first one it starts at.
    SkillPart use;
    use.moment = moment::kByServer;
    use.place = place::kBody;
    std::vector<FinisherEffect> listed;
    const uint32_t n = r.u32(o, 80);
    if (const auto list = r.ptr(o, 72); list && n <= detail::kMost)
        for (uint32_t i = 0; i < n; ++i) {
            const auto effect = r.ptr(*list, 24 * i);
            if (!r.object(effect, kEffect)) continue;
            const float ms = r.f32(*list, 24 * i + 12);
            use.entry = static_cast<uint16_t>(i);
            for (SkillPart& p : detail::read_effect(r, *effect, use)) {
                p.no_turn = true;
                listed.push_back({std::move(p), ms > 0 && ms < 120000 ? static_cast<uint32_t>(ms) : 0, true});
            }
        }
    // The skill has the last word on what shows, the list on when.
    std::vector<FinisherEffect> done;
    if (const auto skill = r.ptr(o, 48); r.object(skill, kSkill)) {
        const BookSkill s = detail::read_one_skill(r, *skill);
        f.skill = s.id;
        f.doer_clip = s.sequence[s.way()];
        for (const SkillPart& p : s.parts) {
            if (!(p.moment & moment::kByServer)) {
                f.on_doer.push_back(p);
                continue;
            }
            if (std::ranges::any_of(done, [&](const FinisherEffect& d) { return same_look(d.part, p); })) continue;
            const auto at = std::ranges::find_if(listed, [&](const FinisherEffect& l) { return same_look(l.part, p); });
            done.push_back({p, at != listed.end() ? at->begin_ms : 0, at != listed.end()});
            done.back().part.place = place::kBody;
            done.back().part.no_turn |= !(p.place & place::kTurns);
        }
    }
    f.effects = done.empty() ? std::move(listed) : std::move(done);
    std::ranges::stable_sort(f.effects, {}, &FinisherEffect::begin_ms);
    return f;
}

}  // namespace

const BookEmote* EmoteBook::emote(uint32_t id) const { return by_id(emotes, id); }
const BookFinisher* EmoteBook::finisher(uint32_t id) const { return by_id(finishers, id); }

EmoteBook read_emote_book(const cntc::PackSet& packs) {
    EmoteBook out;
    const Reader r(packs);
    for (size_t p = 0; p < packs.packs.size(); ++p)
        for (const cntc::Object& o : packs.packs[p].objects) {
            if (o.name_from_owner) continue;
            const At at{p, o.begin};
            if (o.type == kEmoteType) out.emotes.push_back(read_emote(r, at, o));
            else if (o.type == kFinisherType) out.finishers.push_back(read_finisher(r, at));
            else if (o.type == kCreature)
                if (const uint32_t model = r.file(at, 240)) out.bodies.push_back({r.u32(at, 40), model, r.file(at, 224)});
        }
    std::ranges::sort(out.emotes, {}, &BookEmote::id);
    std::ranges::sort(out.finishers, {}, &BookFinisher::id);
    std::ranges::sort(out.bodies, {}, &BookBody::creature);
    return out;
}

}  // namespace castlemist::skillfx
