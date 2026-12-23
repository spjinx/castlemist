#include "castlemist/extract/content_names.h"

#include "castlemist/extract/content_types.h"
#include "castlemist/extract/name_guess.h"
#include "castlemist/format/content_map.h"

#include <algorithm>

namespace castlemist::extract {
namespace {

constexpr size_t kLabelLimit = 128;

bool upper(char c) { return c >= 'A' && c <= 'Z'; }
bool lower(char c) { return c >= 'a' && c <= 'z'; }
bool letter(char c) { return upper(c) || lower(c); }
bool digit(char c) { return c >= '0' && c <= '9'; }
bool identifier(char c) { return letter(c) || digit(c) || c == '_'; }

} // namespace

NamespaceCandidates::NamespaceCandidates(size_t limit)
    : limit_(std::min(limit, cschema::kNamespaceCandidateLimit)) {
    add_word("World");
    add_word("Common");
}

void NamespaceCandidates::add_word(std::string_view word) {
    if (limited_ || word.size() < 2 || word.size() > cschema::kNamespaceSegmentLimit ||
        !std::any_of(word.begin(), word.end(), letter)) return;
    std::u16string wide(word.begin(), word.end());
    if (seen_.contains(wide)) return;
    if (words_.size() == limit_) {
        limited_ = true;
        return;
    }
    seen_.insert(wide);
    words_.push_back(std::move(wide));
}

void NamespaceCandidates::add(std::string_view label) {
    if (limited_ || label.empty() || label.size() > kLabelLimit || is_content_slug(std::string(label)))
        return;

    // During the variant pass, split and join up to four adjacent components
    // from this same label.
    std::vector<std::string_view> parts;
    size_t begin = 0;
    for (size_t i = 0; i <= label.size(); ++i) {
        if (i < label.size() && identifier(label[i])) continue;
        const auto token = label.substr(begin, i - begin);
        begin = i + 1;
        if (!variants_) {
            add_word(token);
            continue;
        }
        if (token.empty()) continue;

        size_t start = 0;
        for (size_t j = 0; j < token.size(); ++j) {
            const char c = token[j];
            const bool boundary = j > start &&
                (c == '_' || token[j - 1] == '_' ||
                 (upper(c) && (lower(token[j - 1]) ||
                  (upper(token[j - 1]) && j + 1 < token.size() && lower(token[j + 1])))));
            if (!boundary) continue;
            if (token[start] != '_') parts.push_back(token.substr(start, j - start));
            start = j;
        }
        if (token[start] != '_') parts.push_back(token.substr(start));
    }
    for (size_t i = 0; i < parts.size() && !limited_; ++i) {
        std::string exact, title;
        for (size_t j = i; j < std::min(parts.size(), i + 4); ++j) {
            exact += parts[j];
            title += parts[j];
            const size_t first = title.size() - parts[j].size();
            if (lower(title[first])) title[first] -= 'a' - 'A';
            add_word(exact);
            add_word(title);
            if (j == i) {
                std::string lowercase = exact;
                for (char& c : lowercase)
                    if (upper(c)) c += 'a' - 'A';
                add_word(lowercase);
            }
        }
    }
}

void NamespaceCandidates::add(std::wstring_view label) {
    if (limited_ || label.size() > kLabelLimit) return;
    std::string ascii;
    ascii.reserve(label.size());
    for (wchar_t ch : label) {
        if (ch < 0x20 || ch > 0x7e) return;
        ascii.push_back(static_cast<char>(ch));
    }
    add(ascii);
}

void NamespaceCandidates::add_devtool_words() {
    // ArenaNet Content Explorer, editor menus and Maya paths (YT1 captures).
    // Keep the displayed labels intact so separators can be tested independently.
    static constexpr std::string_view labels[] = {
        "Playtime Events", "Postern Ward", "Precursor Crafting Content", "Raid", "Rapid Content",
        "Redirectors", "Res Shrines", "Sanctum Harbor", "Season One Recap", "Sectors",
        "Skimmer Update", "Skritt Cave Vendors", "Skyscale Toy Unlock - Volleyball", "Story",
        "Strike Mission", "Sunken Chests", "Traders Forum", "Vistas", "Weekly Events",
        "Western Ward", "White Crane Terrace", "WvW Mount Intro Event 2019", "X06 Story",
        "Ch00A", "Ch01B", "_Dialog", "Spawns",

        "Script Spawn X06 Ch01B Voyage Prep Crew Emote",
        "Script Spawn X06 Ch01B Voyage Prep Allies Shared",
        "Script Spawn X06 Ch01B Voyage Prep Sayida",
        "Spawn X06 Ch01B Voyage Prep Canach", "Spawn X06 Ch01B Voyage Prep Crew",
        "Spawn X06 Ch01B Voyage Prep Crew 02", "Spawn X06 Ch01B Voyage Prep Isgarren",
        "Spawn X06 Ch01B Voyage Prep Rytlock", "Spawn X06 Ch01B Voyage Prep Sayida",
        "Location X06 Ch01B Quest Marker Voyage Prep", "PlacedGadget X06 Ch01B Rowboat Crew Chair",
        "Script Map X06 Ch01B Quest Manager", "VisibilityChannel X06 Ch01B Voyage Prep",
        "EnvZone Global", "EnvZone Global Attack", "EnvZone Halloween",
        "MapDetails Valley Arch Rebuild Post Scarlet", "Script Ambulant Chatter Backward Linear",

        "Coast", "Forest", "Story", "Expansion", "Content", "LocationDef", "SpawnDef",
        "EventDef", "PathDef", "PlacedGadgetDef", "AudioZoneDef",
        "Player", "AsuraMale", "Anim", "SwordGroundCombat",
        "Creature", "QuadCentaur", "HarathiCommander",
    };
    for (const auto label : labels) {
        if (limited_) break;
        add(label); // Usual literal tokens, then case and CamelCase variants on replay.
        if (!variants_) {
            add_word(label);
            continue;
        }

        // Try contiguous phrases including the full object name and the name without
        // its type. Keep mixed-case tokens like WvW intact. A lone dash is punctuation.
        std::vector<std::string_view> parts;
        auto rest = label;
        while (!rest.empty()) {
            const auto word = rest.substr(0, rest.find(' '));
            if (word != "-") parts.push_back(word);
            if (word.size() == rest.size()) break;
            rest.remove_prefix(word.size() + 1);
        }
        for (size_t i = 0; i + 1 < parts.size() && !limited_; ++i) {
            std::string spaced(parts[i]), joined(spaced), underscored(spaced);
            for (size_t j = i + 1; j < parts.size(); ++j) {
                spaced += ' ';
                spaced += parts[j];
                joined += parts[j];
                underscored += '_';
                underscored += parts[j];
                add_word(spaced);
                add_word(joined);
                add_word(underscored);
            }
        }
    }
}

void add_namespace_schema_words(NamespaceCandidates& out,
                                std::span<const cschema::ContentTypeInfo> types) {
    // TypeInfos only carry offsets and flags. Resolve the row number via known type
    // labels where available, and use the checked-in schema's named fields and enums.
    for (size_t i = 0; i < types.size() && !out.limited(); ++i) {
        const auto type = static_cast<uint32_t>(i);
        if (const auto* label = content_type_name(type)) out.add(label);
        if (const auto* kind = cmap::content_kind(type)) {
            out.add(kind->name);
            out.add(kind->api);
        }
    }
    for (const char* field : {"guidOffset", "uidOffset", "dataIdOffset", "nameOffset",
             "trackReferences", "namespaceIndex", "rootIndex", "fileRefs", "localOffsets",
             "externalOffsets", "fileIndices", "stringIndices", "trackedReferences", "content",
             "itemType", "armorSlot", "armorWeightClass", "rarity", "level", "codename", "region",
             "mapDataFileRefIndex", "portal", "image", "audio", "modelVariant", "icon"}) {
        out.add(field);
    }
    const auto add_enum_labels = [&out]<typename Enum>(Enum last) {
        for (uint32_t i = 0; i <= static_cast<uint32_t>(last); ++i) {
            if (const char* label = cschema::to_string(static_cast<Enum>(i))) out.add(label);
        }
    };
    add_enum_labels(cschema::ItemType::Weapon);
    add_enum_labels(cschema::ItemRarity::Legendary);
    add_enum_labels(cschema::ArmorSlot::Shoulders);
    add_enum_labels(cschema::ArmorWeightClass::Heavy);
}

void add_namespace_guess_words(NamespaceCandidates& out) {
    for (const auto word : name_guess_vocabulary()) out.add(word);
}

void add_namespace_string_words(NamespaceCandidates& out, std::span<const std::wstring> strings) {
    for (const auto& label : strings) {
        if (out.limited()) break;
        out.add(label);
    }
}

} // namespace castlemist::extract
