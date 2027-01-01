/// @file
/// @brief Every chat link the archive can give (castlemist/format/chat_link_list.h).

#include "castlemist/format/chat_link_list.h"

#include "castlemist/format/content_map.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <tuple>
#include <unordered_map>

namespace castlemist::chat {

namespace cs = castlemist::cschema;

namespace {

constexpr uint32_t kNone = 0xFFFFFFFF;

// Where an object holds what (measured on the whole archive, 2026-12-29).
constexpr uint32_t kRecipeOutput = 64;    ///< a pointer to the item it makes: all 15,625; the API's output for 167 of 167
constexpr uint32_t kMapPointMap = 56;     ///< a pointer to its map: all 4,244
constexpr uint32_t kMapPointKind = 68;    ///< as the API's type for 2,826 of 2,826
constexpr uint32_t kItemType = 44, kItemRarity = 96, kItemLevel = 116;   ///< as content_schema.h
constexpr uint32_t kItemAbout = 132;      ///< the text of its description, as the game's reader of item links takes it
constexpr uint32_t kItemOwn = 48;         ///< a pointer to what its type adds: an upgrade's has its suffix at +8
constexpr uint32_t kUpgradeItem = 23;

// What a build link's numbers stand for (measured 2026-12-30, against the web API: all 661
// heal, utility and elite skills by palette number, 81 specializations, 67 pets and 8 legends).
constexpr uint32_t kPaletteBlocks = 48, kPaletteCount = 56;   ///< {profession, use, entries, how many}, 24 bytes each
constexpr uint32_t kPaletteEntry = 112;                       ///< a skill, a condition, what the elite or legend must be
constexpr uint32_t kEntryCondition = 8, kEntryState = 36;
constexpr uint32_t kFirstLegendState = 15;
constexpr uint32_t kSpecTraits = 88, kSpecTraitCount = 96;
constexpr uint32_t kPetCreature = 72;
constexpr uint32_t kCreatureType = 67, kCreatureName = 404, kAreaType = 63, kAreaName = 48;
constexpr uint32_t kObjectiveName = 64, kObjectiveMap = 96, kObjectiveArea = 104;

uint64_t place(uint32_t pack, uint32_t offset) { return static_cast<uint64_t>(pack) << 32 | offset; }

int kind_of_type(uint32_t type) {
    const auto& all = link_kinds();
    for (size_t i = 0; i < all.size(); ++i)
        if (all[i].type == type) return static_cast<int>(i);
    return -1;
}

// The things without a list whose names a link's parts need.
bool other_type(uint32_t type) {
    return type == kColorType || type == kGliderType || type == kDoorwayType || type == kSpecializationType || type == cmap::CONTENT_TYPE_MOUNT_SKIN;
}

uint8_t small(uint32_t v) { return static_cast<uint8_t>(std::min<uint32_t>(v, 0xff)); }

} // namespace

const std::array<LinkKind, kLinkKinds>& link_kinds() {
    static constexpr std::array<LinkKind, kLinkKinds> kKinds = {{
        {"Item", "Items", 35, 0x02},
        {"Skill", "Skills", 64, 0x06},
        {"Recipe", "Recipes", 12, 0x09},
        {"Skin", "Skins", 66, 0x0A},
        {"Achievement", "Achievements", 0, 0x0E},
        {"Map point", "Map points", 52, 0x04},
        {"Trait", "Traits", 77, 0x07},
        {"Outfit", "Outfits", 51, 0x0B},
    }};
    return kKinds;
}

int link_kind_of_header(uint8_t header) {
    const auto& all = link_kinds();
    for (size_t i = 0; i < all.size(); ++i)
        if (all[i].header == header) return static_cast<int>(i);
    return -1;
}

int link_kind_called(std::string_view name) {
    const auto plain = [](std::string_view s) {
        std::string out;
        for (char c : s)
            if (c != ' ' && c != '-' && c != '_') out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return out;
    };
    const std::string want = plain(name);
    const auto& all = link_kinds();
    for (size_t i = 0; i < all.size(); ++i)
        if (want == plain(all[i].name) || want == plain(all[i].many)) return static_cast<int>(i);
    return -1;
}

const char* link_mark_name(LinkMark mark) {
    switch (mark) {
    case LinkMark::Used: return "Named, in use";
    case LinkMark::Named: return "Named";
    case LinkMark::Locked: return "Name locked";
    case LinkMark::NoName: return "No name";
    case LinkMark::Test: return "Test or old";
    }
    return "";
}

const char* link_mark_meaning(LinkMark mark) {
    switch (mark) {
    case LinkMark::Used: return "It has a name, and other things in the game files use it.";
    case LinkMark::Named: return "It has a name. Nothing else in the game files points to it.";
    case LinkMark::Locked: return "The game files keep its name locked.";
    case LinkMark::NoName: return "The game files give it no name.";
    case LinkMark::Test: return "The developers marked it as a test, or as old.";
    }
    return "";
}

const char* map_point_name(uint8_t what) {
    static constexpr const char* kNames[] = {"Landmark", "Waypoint", "Unlock point", "Vista"};
    return what < std::size(kNames) ? kNames[what] : nullptr;
}

std::string_view test_folder(std::string_view folder) {
    for (size_t at = 0; at <= folder.size();) {
        const size_t dot = std::min(folder.find('.', at), folder.size());
        const std::string_view part = folder.substr(at, dot - at);
        for (std::string_view word : {"Test", "Testing", "QA", "Deprecated"})
            if (part == word) return part;
        at = dot + 1;
    }
    return {};
}

bool test_name(std::string_view name) {
    for (std::string_view word : {"(Unused)", "DO NOT LOCALIZE"})
        if (name.find(word) != std::string_view::npos) return true;
    return false;
}

int LinkList::find(size_t kind, uint32_t id) const {
    if (kind >= kLinkKinds) return -1;
    const auto begin = rows_.begin() + static_cast<std::ptrdiff_t>(first_[kind]);
    const auto end = rows_.begin() + static_cast<std::ptrdiff_t>(first_[kind + 1]);
    const auto it = std::lower_bound(begin, end, id, [](const LinkRow& r, uint32_t v) { return r.id < v; });
    return it != end && it->id == id ? static_cast<int>(it - rows_.begin()) : -1;
}

std::string LinkList::link(const LinkRow& row) const { return encode_id(link_kinds()[row.kind].header, row.id); }

LinkMark LinkList::mark(const LinkRow& row, std::string_view name) {
    if (row.test || test_name(name)) return LinkMark::Test;
    if (!name.empty()) return row.users ? LinkMark::Used : LinkMark::Named;
    // A recipe has no text of its own: it is called after its item, whose name is locked or missing.
    return row.text ? LinkMark::Locked : LinkMark::NoName;
}

uint32_t item_text_number(const LinkList& list, const LinkFacts& facts, const ItemLink& item, ItemText what) {
    const auto row = [&](uint32_t id) -> const LinkRow* {
        const int at = id ? list.find(kItemLinks, id) : -1;
        return at < 0 ? nullptr : &list.rows()[static_cast<size_t>(at)];
    };
    const auto name = [&](uint32_t id) { return row(id) && row(id)->text != LinkRow::kUnknownText ? row(id)->text : 0u; };
    switch (what) {
    case ItemText::Name: return name(item.item);
    case ItemText::Description: return row(item.item) ? row(item.item)->about : 0u;
    case ItemText::Upgrade1: return name(item.upgrade1);
    case ItemText::Upgrade2: return name(item.upgrade2);
    case ItemText::Suffix:   // of the first upgrade that has one
        for (uint32_t id : {item.upgrade1, item.upgrade2})
            if (const auto it = facts.suffixes.find(id); it != facts.suffixes.end()) return it->second;
    }
    return 0;
}

struct LinkListBuilder {
    std::shared_ptr<LinkList> list = std::make_shared<LinkList>();
    LinkList& l = *list;
    std::unordered_map<uint64_t, uint32_t> row_at;    ///< the objects with a link, by place
    std::unordered_map<uint64_t, uint32_t> map_at;    ///< the maps' ids, by place

    struct Use {
        uint64_t target;
        uint32_t row;    ///< in rows_, once known
        LinkUser user;
    };
    std::vector<Use> uses;       ///< of an object of this pack, or of a pack not read yet
    std::vector<std::pair<uint32_t, uint64_t>> targets;   ///< row, what its own pointer names
    std::unordered_map<uint32_t, uint16_t> folder_of;     ///< by namespace row

    // What the facts are made of: places, until every pack is read.
    std::shared_ptr<LinkFacts> facts = std::make_shared<LinkFacts>();
    struct Named {
        size_t at;          ///< in the facts' list
        uint64_t target;
        uint32_t part = 0;  ///< a trait's place; an objective: 0 its map, 1 its area
    };
    std::vector<Named> skill_places, trait_places, pet_places, objective_places;
    std::unordered_map<uint64_t, uint32_t> text_at;       ///< the names' texts of creatures and areas, by place

    using Places = std::unordered_map<uint32_t, uint64_t>;   ///< the pointers of one object: at -> target

    // One palette number: for each profession the skill it stands for.
    void add_palette(std::span<const uint8_t> bytes, uint32_t object, uint32_t pack, uint32_t id, const Places& to) {
        const auto word = [&](uint64_t at) {
            uint32_t v = 0;
            if (at + 4 <= bytes.size()) std::memcpy(&v, bytes.data() + at, 4);
            return v;
        };
        // A pointer to a part of this very object: where in it. kNone: to anything else.
        const auto part = [&](uint64_t at) -> uint64_t {
            const auto it = to.find(static_cast<uint32_t>(at));
            if (it == to.end() || it->second < place(pack, object) || it->second - place(pack, object) >= bytes.size()) return kNone;
            return it->second - place(pack, object);
        };
        const uint64_t blocks = part(kPaletteBlocks);
        if (blocks == kNone || id > 0xffff) return;
        for (uint64_t b = blocks; b < blocks + 24ull * std::min<uint32_t>(word(kPaletteCount), 64); b += 24) {
            const uint64_t entries = part(b + 8);
            if (entries == kNone || word(b) > 9) continue;
            // The last one without a condition is what the web API names; a revenant has one for each legend.
            std::array<uint64_t, kLegends + 1> found{};
            for (uint64_t e = entries; e < entries + uint64_t{kPaletteEntry} * std::min<uint32_t>(word(b + 16), 256); e += kPaletteEntry) {
                const auto skill = to.find(static_cast<uint32_t>(e));
                if (skill == to.end() || to.contains(static_cast<uint32_t>(e + kEntryCondition))) continue;
                found[0] = skill->second + 1;
                if (const uint32_t state = word(e + kEntryState); word(b) == 9 && state >= kFirstLegendState && state < kFirstLegendState + kLegends)
                    found[state - kFirstLegendState + 1] = skill->second + 1;
            }
            // The rest are weapon and profession skills: no build link has them.
            const uint32_t use = word(b + 4);
            if (use != uint32_t(LinkFacts::Use::Elite) && use != uint32_t(LinkFacts::Use::Heal) && use != uint32_t(LinkFacts::Use::Utility)) continue;
            for (size_t i = 0; i < found.size(); ++i) {
                if (!found[i]) continue;
                LinkFacts::Skill s;
                s.palette = static_cast<uint16_t>(id);
                s.profession = static_cast<uint8_t>(word(b));
                s.legend = static_cast<uint8_t>(i);
                s.use = static_cast<LinkFacts::Use>(use);
                skill_places.push_back({facts->skills.size(), found[i] - 1});
                facts->skills.push_back(s);
            }
        }
    }

    void add_facts(const cs::ContentPackRows& p, uint32_t pack, std::span<const uint8_t> content, const std::vector<uint32_t>& starts,
                   const std::vector<cs::ContentObjectLink>& links) {
        const auto first = [&](uint32_t row) { return std::lower_bound(links.begin(), links.end(), row, [](const auto& k, uint32_t v) { return k.row < v; }); };
        for (uint32_t i = 0; i < p.rows.size(); ++i) {
            const cs::ContentObjectRow& r = p.rows[i];
            const bool upgrade = r.type == link_kinds()[kItemLinks].type;
            if (!upgrade && r.type != kPaletteType && r.type != kSpecializationType && r.type != kPetType && r.type != kObjectiveType &&
                r.type != kCreatureType && r.type != kAreaType)
                continue;
            if (r.offset >= content.size()) continue;
            const auto next = std::upper_bound(starts.begin(), starts.end(), r.offset);
            const size_t end = next == starts.end() ? content.size() : std::min<size_t>(*next, content.size());
            const std::span<const uint8_t> bytes = content.subspan(r.offset, end - r.offset);
            const auto word = [&](uint64_t at) {
                uint32_t v = 0;
                if (at + 4 <= bytes.size()) std::memcpy(&v, bytes.data() + at, 4);
                return v;
            };
            if (r.type == kCreatureType || r.type == kAreaType) {
                if (const uint32_t t = word(r.type == kCreatureType ? kCreatureName : kAreaName)) text_at.emplace(place(pack, r.offset), t);
                continue;
            }
            if (!r.data_id || !*r.data_id || (upgrade && word(kItemType) != kUpgradeItem)) continue;
            Places to;
            for (auto k = first(i); k != links.end() && k->row == i; ++k) to.emplace(k->at, place(k->pack, k->offset));
            const auto target = [&](uint32_t at) {
                const auto it = to.find(at);
                return it == to.end() ? ~uint64_t(0) : it->second;
            };
            if (upgrade) {
                const uint64_t own = target(kItemOwn);
                if (own >> 32 == pack && own + 12 <= place(pack, static_cast<uint32_t>(content.size()))) {
                    uint32_t t = 0;
                    std::memcpy(&t, content.data() + static_cast<uint32_t>(own) + 8, 4);
                    if (t) facts->suffixes.emplace(*r.data_id, t);
                }
            } else if (r.type == kPaletteType) {
                add_palette(bytes, r.offset, pack, *r.data_id, to);
            } else if (r.type == kSpecializationType) {
                const uint64_t traits = target(kSpecTraits);
                if (traits < place(pack, r.offset) || traits - place(pack, r.offset) >= bytes.size() || word(kSpecTraitCount) != 9) continue;
                for (uint32_t t = 0; t < 9; ++t)
                    if (const uint64_t at = target(static_cast<uint32_t>(traits - place(pack, r.offset)) + 8 * t); at != ~uint64_t(0))
                        trait_places.push_back({facts->specializations.size(), at, t});
                facts->specializations.push_back({*r.data_id, {}});
            } else if (r.type == kPetType) {
                pet_places.push_back({facts->pets.size(), target(kPetCreature)});
                facts->pets.push_back({*r.data_id, 0});
            } else {
                objective_places.push_back({facts->objectives.size(), target(kObjectiveMap), 0});
                objective_places.push_back({facts->objectives.size(), target(kObjectiveArea), 1});
                facts->objectives.push_back({*r.data_id, 0, word(kObjectiveName), 0});
            }
        }
    }

    void finish_facts() {
        LinkFacts& f = *facts;
        const auto id_at = [&](uint64_t target, uint8_t kind) {   // 0 when a game update moved the pointer
            const auto it = row_at.find(target);
            return it == row_at.end() || l.rows_[it->second].kind != kind ? 0u : l.rows_[it->second].id;
        };
        const auto text = [&](uint64_t target) {
            const auto it = text_at.find(target);
            return it == text_at.end() ? 0u : it->second;
        };
        for (const Named& n : skill_places) f.skills[n.at].skill = id_at(n.target, kSkillLinks);
        for (const Named& n : trait_places) f.specializations[n.at].traits[n.part] = id_at(n.target, kTraitLinks);
        for (const Named& n : pet_places) f.pets[n.at].text = text(n.target);
        for (const Named& n : objective_places) {
            if (n.part) f.objectives[n.at].area = text(n.target);
            else if (const auto it = map_at.find(n.target); it != map_at.end()) f.objectives[n.at].map = it->second;
        }
        std::erase_if(f.skills, [](const LinkFacts::Skill& s) { return !s.skill; });
        // The first one stands: a palette number, and a profession in it, can come twice.
        const auto key = [](const LinkFacts::Skill& s) { return std::tie(s.palette, s.profession, s.legend); };
        std::stable_sort(f.skills.begin(), f.skills.end(), [&](const auto& a, const auto& b) { return key(a) < key(b); });
        f.skills.erase(std::unique(f.skills.begin(), f.skills.end(), [&](const auto& a, const auto& b) { return key(a) == key(b); }), f.skills.end());
        const auto by_id = [](const auto& a, const auto& b) { return a.id < b.id; };
        std::stable_sort(f.specializations.begin(), f.specializations.end(), by_id);
        std::stable_sort(f.pets.begin(), f.pets.end(), by_id);
        std::stable_sort(f.objectives.begin(), f.objectives.end(), by_id);
    }

    uint16_t folder(uint32_t row, const cs::ContentObjectIndex& index) {
        const auto [it, fresh] = folder_of.try_emplace(row, static_cast<uint16_t>(0));
        if (fresh && l.folders_.size() < 0xffff) {
            it->second = static_cast<uint16_t>(l.folders_.size());
            l.folders_.emplace_back(index.folder(row));
        }
        return it->second;
    }

    void add_pack(const cs::ContentPackRows& p, const cs::ContentObjectIndex& index, cmap::TextNameScan& texts,
                  const std::array<uint32_t, kLinkKinds>& text_at) {
        const auto pack = static_cast<uint32_t>(l.packs_.size());
        l.packs_.push_back(p.file_id);
        const std::span<const uint8_t> content = cs::content_bytes(p.bytes);
        std::vector<uint32_t> starts;
        starts.reserve(p.rows.size());
        for (const cs::ContentObjectRow& r : p.rows) starts.push_back(r.offset);
        std::sort(starts.begin(), starts.end());

        for (const cs::ContentObjectRow& r : p.rows) {
            if (r.type == kMapType && r.data_id) map_at.emplace(place(pack, r.offset), *r.data_id);
            const int kind = kind_of_type(r.type);
            const bool other = kind < 0 && texts.wants(r.type);
            if ((kind < 0 && !other) || !r.data_id || !*r.data_id || r.offset >= content.size()) continue;
            const auto next = std::upper_bound(starts.begin(), starts.end(), r.offset);
            const size_t end = next == starts.end() ? content.size() : std::min<size_t>(*next, content.size());
            const std::span<const uint8_t> bytes = content.subspan(r.offset, end - r.offset);
            if (other) {
                texts.add(r.type, bytes);
                continue;
            }
            const auto word = [&](uint32_t at) {
                uint32_t v = kNone;
                if (at <= bytes.size() && bytes.size() - at >= 4) std::memcpy(&v, bytes.data() + at, 4);
                return v;
            };
            LinkRow row;
            row.id = *r.data_id;
            row.offset = r.offset;
            row.kind = static_cast<uint8_t>(kind);
            row.pack = static_cast<uint8_t>(pack);
            row.folder = folder(r.namespace_index, index);
            row.test = !test_folder(l.folders_[row.folder]).empty();
            if (const uint32_t at = text_at[static_cast<size_t>(kind)]; at != kNone) {
                texts.add(r.type, bytes);
                if (const uint32_t text = word(at); text != kNone) row.text = text;
            }
            if (kind == kItemLinks) {
                row.what = small(word(kItemType));
                row.rarity = small(word(kItemRarity));
                if (const uint32_t level = word(kItemLevel); level <= 0xff) row.level = static_cast<uint8_t>(level);
                if (const uint32_t about = word(kItemAbout); about != kNone) row.about = about;
            } else if (kind == kMapPointLinks) {
                row.what = small(word(kMapPointKind));
            }
            row_at.emplace(place(pack, r.offset), static_cast<uint32_t>(l.rows_.size()));
            l.rows_.push_back(row);
        }

        const auto links = cs::read_content_object_links(p.bytes, pack);
        if (!links) return;
        add_facts(p, pack, content, starts, *links);
        for (const cs::ContentObjectLink& k : *links) {
            const uint64_t target = place(k.pack, k.offset);
            const cs::ContentObjectRow& from = p.rows[k.row];
            if ((from.type == link_kinds()[kRecipeLinks].type && k.at == kRecipeOutput) ||
                (from.type == link_kinds()[kMapPointLinks].type && k.at == kMapPointMap))
                if (const auto own = row_at.find(place(pack, from.offset)); own != row_at.end())
                    targets.emplace_back(own->second, target);
            if (k.pack <= pack && !row_at.contains(target)) continue;   // it has no link
            const cs::ContentObjectRow& top = from.root_index && *from.root_index < p.rows.size() ? p.rows[*from.root_index] : from;
            if (target == place(pack, top.offset)) continue;            // a part that names its whole
            const bool data_id = top.data_id && *top.data_id;           // 0: it has none
            uses.push_back({target, 0, {top.type, data_id ? *top.data_id : top.uid.value_or(0), data_id}});
        }
    }

    void finish() {
        finish_facts();   // before the rows are put in order
        for (const auto& [row, target] : targets) {
            LinkRow& r = l.rows_[row];
            if (r.kind == kMapPointLinks) {
                if (const auto it = map_at.find(target); it != map_at.end()) r.target = it->second;
            } else if (const auto it = row_at.find(target); it != row_at.end() && l.rows_[it->second].kind == kItemLinks) {
                r.target = l.rows_[it->second].id;
            }
        }
        std::erase_if(uses, [&](Use& u) { return !row_at.contains(u.target); });
        for (Use& u : uses) u.row = row_at.at(u.target);
        std::sort(uses.begin(), uses.end(), [](const Use& a, const Use& b) { return a.row != b.row ? a.row < b.row : a.user < b.user; });
        uses.erase(std::unique(uses.begin(), uses.end(), [](const Use& a, const Use& b) { return a.row == b.row && a.user == b.user; }),
                   uses.end());
        l.users_.reserve(uses.size());
        for (const Use& u : uses) {
            LinkRow& r = l.rows_[u.row];
            if (!r.users++) r.first_user = static_cast<uint32_t>(l.users_.size());
            l.users_.push_back(u.user);
        }
        std::stable_sort(l.rows_.begin(), l.rows_.end(),
                         [](const LinkRow& a, const LinkRow& b) { return a.kind != b.kind ? a.kind < b.kind : a.id < b.id; });
        for (size_t k = 0; k <= kLinkKinds; ++k)
            l.first_[k] = static_cast<size_t>(std::lower_bound(l.rows_.begin(), l.rows_.end(), k, [](const LinkRow& r, size_t v) { return r.kind < v; }) - l.rows_.begin());
        // A recipe is called after its item, so it lacks a name for the item's reason.
        for (size_t i = l.first_[kRecipeLinks]; i < l.first_[kRecipeLinks + 1]; ++i)
            if (const int item = l.find(kItemLinks, l.rows_[i].target); item >= 0) l.rows_[i].text = l.rows_[static_cast<size_t>(item)].text;
    }

    // The types whose field moved.
    void forget_texts(const std::vector<uint32_t>& types) {
        for (LinkRow& r : l.rows_)
            if (std::find(types.begin(), types.end(), link_kinds()[r.kind == kRecipeLinks ? kItemLinks : r.kind].type) != types.end())
                r.text = LinkRow::kUnknownText, r.about = 0;
        if (std::find(types.begin(), types.end(), link_kinds()[kItemLinks].type) != types.end()) facts->suffixes.clear();
    }
};

LinkListLoad load_link_list(const cs::ReadContentPack& read_pack, const std::function<void(size_t)>& progress,
                            const std::function<bool()>& stop, const cmap::TextSource* texts, std::string_view folder_table) {
    LinkListLoad out;
    const auto halted = [&] { return out.stopped = stop && stop(); };
    if (halted()) return out;
    const std::vector<uint8_t> root = read_pack(cs::CONTENT_ROOT_FILE_ID);
    if (root.empty()) {
        out.error = "This archive has no content database.";
        return out;
    }
    const auto metadata = cs::parse_content_metadata(root);
    if (!metadata || !metadata->type_infos || metadata->type_infos->empty() || !metadata->namespaces) {
        out.error = "The first content pack did not read.";
        return out;
    }
    std::array<uint32_t, kLinkKinds> text_at;
    text_at.fill(kNone);
    std::vector<cmap::TextNameField> fields;
    for (const cmap::TextNameField& f : cmap::text_name_fields()) {
        const int kind = kind_of_type(f.type);
        if (kind >= 0) text_at[static_cast<size_t>(kind)] = f.offset;
        if (kind >= 0 || (texts && other_type(f.type))) fields.push_back(f);
    }
    cmap::TextNameScan scan(fields, cmap::text_name_anchors());
    const cs::ContentObjectIndex index(*metadata->namespaces, {}, folder_table);

    LinkListBuilder b;
    size_t done = 0;
    if (!cs::walk_content_packs(root, *metadata, read_pack, [&](cs::ContentPackRows&& p) {
            b.add_pack(p, index, scan, text_at);
            if (progress) progress(++done);
        }, stop) || halted()) {
        out.stopped = true;
        return out;
    }
    b.finish();
    // A game update can move the field with the text's number: then it says nothing.
    std::vector<uint32_t> moved;
    auto names = std::make_shared<cmap::ContentTextNames>(scan.finish(texts ? *texts : cmap::TextSource{}, {}, &moved));
    if (texts) out.names = std::move(names);
    b.forget_texts(moved);
    out.facts = std::move(b.facts);
    out.list = std::move(b.list);
    return out;
}

} // namespace castlemist::chat
