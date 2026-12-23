/// @file
/// @brief Tests for the shared entry taxonomy (castlemist/db/entry_kind.h): the file
///        extension of every index type, the rows classified together, and the
///        sniffer's magic and chunk walk the index and the command-line tools share.
///        (classify() itself is tested where the catalogue is: test_ui_shell.cpp.)

#include "test_framework.h"

#include "castlemist/db/entry_kind.h"
#include "castlemist/db/sniff.h"

#include <cstdint>
#include <string>
#include <vector>

namespace db = castlemist::db;

namespace {

db::CatalogInput entry(const char* type, const char* container = "", const char* magic = "", const char* fact = "") {
    db::CatalogInput e;
    e.type = type;
    e.container = container;
    e.magic = magic;
    e.fact = fact;
    return e;
}

std::string ext(const char* type, const char* container = "", const char* magic = "", const char* fact = "") {
    return db::file_extension(entry(type, container, magic, fact));
}

std::vector<uint8_t> bytes(const std::string& s) { return std::vector<uint8_t>(s.begin(), s.end()); }

} // namespace

// One line per type the sniffer names (sniff.h): none is left without an extension.
CM_TEST(entry_kind, every_index_type_has_its_extension) {
    CHECK_EQ(ext("bink", "", "KB2i"), std::string(".bk2"));
    CHECK_EQ(ext("bink", "", "BIKi"), std::string(".bik"));
    CHECK_EQ(ext("mp3"), std::string(".mp3"));
    CHECK_EQ(ext("ogg"), std::string(".ogg"));
    CHECK_EQ(ext("asnd", "mp3", "asnd"), std::string(".asnd"));  // the bytes are a raw asnd, not an MP3
    CHECK_EQ(ext("png"), std::string(".png"));
    CHECK_EQ(ext("jpeg"), std::string(".jpg"));
    CHECK_EQ(ext("webp"), std::string(".webp"));
    CHECK_EQ(ext("riff"), std::string(".riff"));
    CHECK_EQ(ext("dds"), std::string(".dds"));
    CHECK_EQ(ext("strs"), std::string(".strs"));
    CHECK_EQ(ext("exe"), std::string(".exe"));
    CHECK_EQ(ext("dll"), std::string(".dll"));
    CHECK_EQ(ext("ttf", "", "...."), std::string(".ttf"));
    CHECK_EQ(ext("ttf", "", "OTTO"), std::string(".otf"));
    CHECK_EQ(ext("woff", "", "wOFF"), std::string(".woff"));
    CHECK_EQ(ext("woff", "", "wOF2"), std::string(".woff2"));
    CHECK_EQ(ext("eot"), std::string(".eot"));
    CHECK_EQ(ext("swf"), std::string(".swf"));
    CHECK_EQ(ext("pak"), std::string(".pak"));
    CHECK_EQ(ext("icu"), std::string(".dat"));
    CHECK_EQ(ext("v8"), std::string(".bin"));
    CHECK_EQ(ext("binary"), std::string(".bin"));
    CHECK_EQ(ext("empty"), std::string(".bin"));
    CHECK_EQ(ext(""), std::string(".bin"));
    CHECK_EQ(ext("something new"), std::string(".bin"));
}

CM_TEST(entry_kind, a_text_file_is_named_by_its_kind) {
    CHECK_EQ(ext("text", "", "", "javascript"), std::string(".js"));
    CHECK_EQ(ext("text", "", "", "css"), std::string(".css"));
    CHECK_EQ(ext("text", "", "", "html"), std::string(".html"));
    CHECK_EQ(ext("text", "", "", "json"), std::string(".json"));
    CHECK_EQ(ext("text", "", "", "xml"), std::string(".xml"));
    CHECK_EQ(ext("text", "", "", "php"), std::string(".php"));
    CHECK_EQ(ext("text", "", "", "actionscript"), std::string(".as"));
    CHECK_EQ(ext("text", "", "", "plain"), std::string(".txt"));
    CHECK_EQ(ext("text", "", "", "license"), std::string(".txt"));
    CHECK_EQ(ext("text", "", "", "documentation"), std::string(".txt"));
    CHECK_EQ(ext("text"), std::string(".txt"));  // an index without the fact
}

CM_TEST(entry_kind, textures_and_packfiles_are_named_by_their_fourcc) {
    CHECK_EQ(ext("texture", "", "ATEX"), std::string(".atex"));
    CHECK_EQ(ext("texture", "", "CTEU"), std::string(".cteu"));
    CHECK_EQ(ext("texture"), std::string(".atex"));
    CHECK_EQ(ext("packfile", "MODL"), std::string(".modl"));
    CHECK_EQ(ext("packfile", "ASND", "PF..", "mp3:1"), std::string(".asnd"));  // a packfile, whatever is inside
    CHECK_EQ(ext("packfile", "txtV"), std::string(".txtv"));
    CHECK_EQ(ext("packfile", "ab.d"), std::string(".pf"));  // not a name: no stray characters in a file name
    CHECK_EQ(ext("packfile"), std::string(".pf"));
}

// Every kind has a place in the tree, and classify() and file_extension() read the same row.
CM_TEST(entry_kind, every_kind_has_a_place) {
    for (int k = 0; k < static_cast<int>(db::Kind::Count); ++k) {
        const db::Kind kind = static_cast<db::Kind>(k);
        CHECK(db::kind_depth(kind) >= 1 && db::kind_depth(kind) <= 3);
        CHECK(!db::kind_path(kind).empty());
        CHECK(std::string(db::kind_label(kind)) == db::kind_def(kind).path[db::kind_depth(kind) - 1]);
    }
    CHECK_EQ(db::kind_path(db::Kind::Bink), std::string("Bink Videos"));
    CHECK_EQ(db::kind_path(db::Kind::TextJavaScript), std::string("Texts / Text / JavaScript"));
    CHECK(db::classify(entry("bink", "", "KB2i")) == db::Kind::Bink);
    CHECK(db::classify(entry("mp3")) == db::Kind::Mp3);
    CHECK(db::classify(entry("text", "", "", "css")) == db::Kind::TextCss);
}

// classify_rows(): a model whose rig an animation set also uses is filed as animated,
// and says so in the flags.
CM_TEST(entry_kind, rows_classified_together_share_rigs) {
    std::vector<db::CatalogInput> rows(3);
    rows[0] = entry("packfile", "MODL", "PF..", "axm");  // an animation set on rig 77
    rows[0].geom = true;
    rows[0].rig_file_id = 77;
    rows[1] = entry("packfile", "MODL", "PF..", "gxm");  // a mesh on the same rig, no clip of its own
    rows[1].geom = true;
    rows[1].rig_file_id = 77;
    rows[2] = entry("packfile", "MODL", "PF..", "gxm");  // a mesh on a rig no set uses
    rows[2].geom = true;
    rows[2].rig_file_id = 78;
    std::vector<uint8_t> rig;
    const std::vector<db::Kind> kinds = db::classify_rows(rows, db::kModelAnimationClueRevision, &rig);
    CHECK_EQ(kinds.size(), size_t{3});
    CHECK(kinds[0] == db::Kind::AnimSets);
    CHECK(kinds[1] == db::Kind::MeshAnimated);
    CHECK(kinds[2] == db::Kind::MeshStatic);
    CHECK_EQ(rig.size(), size_t{3});
    CHECK(rig[1] == 1 && rig[2] == 0);
    CHECK(db::classify(rows[1], false) == db::Kind::MeshStatic);  // alone, it cannot know
    // An index from before the animation facts keeps its meshes in the parent category.
    std::vector<db::CatalogInput> old = {rows[1]};
    CHECK(db::classify_rows(old, db::kModelAnimationClueRevision - 1)[0] == db::Kind::Meshes);
}

CM_TEST(sniff_payload, the_magic_as_the_index_stores_it) {
    CHECK_EQ(db::payload_magic(bytes("KB2i....")), std::string("KB2i"));
    CHECK_EQ(db::payload_magic(bytes(std::string("\x89PNG\r\n", 6))), std::string(".PNG"));
    CHECK_EQ(db::payload_magic(bytes(std::string("PF\x05\x00", 4))), std::string("PF.."));
    CHECK_EQ(db::payload_magic(bytes("abc")), std::string());
}

CM_TEST(sniff_payload, the_chunk_walk_the_index_stores) {
    // PF header of 12 bytes (its size at bytes 6-7), then GEOM (8 bytes of data, version 3)
    // and ANIM (4 bytes, version 1).
    std::string pf("PF\x05\x00\x00\x00\x0c\x00MODL", 12);
    pf += std::string("GEOM\x08\x00\x00\x00\x03\x00\x00\x00\x00\x00\x00\x00", 16);
    pf += std::string("ANIM\x04\x00\x00\x00\x01\x00\x00\x00", 12);
    const std::vector<db::PayloadChunk> chunks = db::payload_chunks(bytes(pf));
    CHECK_EQ(chunks.size(), size_t{2});
    if (chunks.size() == 2) {
        CHECK_EQ(chunks[0].fourcc, std::string("GEOM"));
        CHECK_EQ(chunks[0].size, 8u);
        CHECK_EQ(chunks[0].version, 3);
        CHECK_EQ(chunks[1].fourcc, std::string("ANIM"));
        CHECK_EQ(chunks[1].version, 1);
    }
    CHECK(db::payload_chunks(bytes("PF\x05")).empty());
}
