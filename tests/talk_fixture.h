/// @file
/// @brief A small content database with three spoken dialogs, and the text file they name.

#pragma once

#include "content_pack_fixture.h"

#include "castlemist/format/talks.h"

#include <string>
#include <utility>
#include <vector>

namespace castlemist::test {

/// Dialog 7 (Story, in Gw2.World.Tyria.Jade.City): Taimi says a line, creature 500 one of two (the
/// second is locked), the player's character the same words in ten voices. Dialog 3 (Battle, in a
/// folder without a known name): three locked lines of a speaker with a locked name, then a line
/// without a text of a voice without a name. Dialog 9 has no lines and an unknown kind.
struct TalkContent {
    enum Row : uint32_t { Story, Battle, Empty, Taimi, Lone, Player, Hidden, Voice, ChatA, ChatB, ChatP, ChatV, RoleA, RoleB, RoleP, FirstLine };
    struct Said {
        uint32_t pack, line, slot;   ///< rows; the slot is in pack 0
    };

    static PackObject dialog(uint32_t id, uint32_t folder, uint32_t kind, const std::vector<std::vector<Said>>& turns) {
        PackObject o;
        o.type = talk::kDialogType, o.uid = id, o.data_id = 100, o.folder = folder;
        o.words = {{52, kind}, {112, static_cast<uint32_t>(turns.size())}};
        if (turns.empty()) return o;
        const uint32_t self = id == 7 ? Story : Battle;
        o.pointers.push_back({104, 0, self, 200});   // the lists lie behind the dialog's own fields
        uint32_t line = 200 + 72 * static_cast<uint32_t>(turns.size());
        for (uint32_t t = 0; t < turns.size(); ++t) {
            const uint32_t at = 200 + 72 * t;
            o.pointers.push_back({at + 16, 0, self, line});
            o.words.push_back({at + 24, static_cast<uint32_t>(turns[t].size())});
            for (const Said& s : turns[t]) {
                o.pointers.push_back({line, s.pack, s.line});
                o.pointers.push_back({line + 24, 0, s.slot});
                line += 88;
            }
        }
        return o;
    }
    static PackObject slot(uint32_t type, uint32_t name, uint32_t chatter) {
        PackObject o;
        o.type = type;
        o.pointers = {{40, 0, chatter}};
        o.words = {{72, name}};
        return o;
    }
    static PackObject chatter(uint32_t role) {
        PackObject o;
        o.type = 140;
        if (role) o.pointers = {{72, 0, role}};
        return o;
    }
    static PackObject role(uint32_t id, uint32_t race, uint32_t sex) {
        PackObject o;
        o.type = 420, o.uid = id, o.data_id = race;
        o.words = {{44, sex}};
        return o;
    }
    static PackObject line(uint32_t text) {
        PackObject o;
        o.type = 141;
        o.words = {{16, text}};
        return o;
    }
    static PackObject creature(uint32_t id, uint32_t name, uint32_t chatter) {
        PackObject o;
        o.type = 67, o.data_id = id;
        o.pointers = {{616, 0, chatter}};
        o.words = {{404, name}};
        return o;
    }
    static std::vector<PackObject> first() {
        std::vector<Said> yes;
        for (uint32_t i = 0; i < 10; ++i) yes.push_back({0, FirstLine + 5 + i, Player});
        PackObject story = dialog(7, 4, 5, {{{1, 3, Taimi}}, {{0, FirstLine, Lone}, {0, FirstLine + 1, Lone}}, yes});
        story.words.push_back({60, 0x43960000});   // 300 seconds
        story.words.push_back({64, 0x43B40000});   // 360
        const PackObject battle = dialog(3, 5, 2, {{{0, FirstLine + 1, Hidden}, {0, FirstLine + 2, Hidden}, {0, FirstLine + 3, Hidden}}, {{0, FirstLine + 4, Voice}}});
        std::vector<PackObject> all = {story, battle, dialog(9, 0, 9, {}), slot(176, 1, ChatA), slot(176, 0, ChatB), slot(175, 0, ChatP), slot(176, 2, ChatA), slot(177, 0, ChatV),
                                       chatter(RoleA), chatter(RoleB), chatter(RoleP), chatter(0), role(41, 0, 1), role(50, 23, 0), role(60, 2, 0),
                                       line(11), line(12), line(13), line(14), line(0)};
        for (uint32_t i = 0; i < 10; ++i) all.push_back(line(20 + i));
        return all;
    }
    std::vector<uint8_t> root = pack(0).write(first(), {{u"Gw2", std::nullopt}, {u"Gw2.World", 0}, {u"Gw2.World.Tyria", 1}, {u"Gw2.World.Tyria.Jade", 2}, {u"Gw2.World.Tyria.Jade.City", 3}, {u"weocd", 2, true}}, 500);
    std::vector<uint8_t> second = pack(1).write({creature(500, 3, ChatB), creature(501, 3, ChatA), creature(502, 3, ChatA), line(10)}, {});

    std::vector<uint8_t> read(uint32_t file_id) const {
        if (file_id == cschema::CONTENT_ROOT_FILE_ID) return root;
        if (file_id == cschema::CONTENT_ROOT_FILE_ID + 1) return second;
        return {};
    }
    talk::Talks load() const {
        return talk::load_talks([this](uint32_t id) { return read(id); });
    }

    /// All in one file of 64 texts; 2, 12, 13 and 14 are packed, so only the running game has their keys.
    static cmap::TextSource texts() {
        cmap::TextSource s;
        s.manifest.per_file = 64;
        s.manifest.languages = {{70}};
        s.read = [](uint32_t) {
            std::vector<uint8_t> b{'s', 't', 'r', 's'};
            for (size_t i = 0; i < 30; ++i) {
                const bool locked = i == 2 || (i >= 12 && i <= 14);
                const std::wstring t = i == 1    ? L"Taimi[s]"
                                       : i == 3  ? L"Rox"
                                       : i == 10 ? L"Hello, %str1%!<br>Look at <c=@flavor>that</c>."
                                       : i == 11 ? L"A big one."
                                       : i >= 20 ? L"Yes."
                                                 : L"locked";
                const size_t len = 6 + t.size() * 2;
                for (const size_t v : {len & 255, len >> 8, size_t{0}, size_t{0}, locked ? size_t{5} : size_t{16}, size_t{0}}) b.push_back(static_cast<uint8_t>(v));
                for (const wchar_t c : t) b.push_back(static_cast<uint8_t>(c)), b.push_back(static_cast<uint8_t>(c >> 8));
            }
            return b;
        };
        return s;
    }

private:
    static PackWriter pack(uint32_t at) {
        PackWriter w;
        w.object_bytes = 2048;
        w.pack = at;
        return w;
    }
};

} // namespace castlemist::test
