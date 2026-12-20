/// @file
/// @brief Tests for the browser shell's pure parts in the ui layer: the category
///        catalogue (castlemist/ui/shell_catalog.h), the command table and its routing
///        (shell_commands.h), the viewer registry (shell_viewers.h), and the two seams
///        the shell's list reads the classic list through (mft::row_name_of and the
///        redraw and filter observers), and the lists' anchoring (list_anchor.h).
///
/// No Slint here: the shell's Slint side (src/shell/) only presents what these decide.

#include "test_framework.h"

#include "castlemist/ui/list_anchor.h"
#include "castlemist/ui/mft_listview.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/shell_commands.h"
#include "castlemist/ui/shell_controls.h"
#include "castlemist/ui/shell_tree_nav.h"
#include "castlemist/ui/shell_viewers.h"
#include "detail/app_state.h"

#include <commctrl.h>
#include <windows.h>

#include <algorithm>
#include <climits>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

/// CHECK with a message saying which case of a loop failed.
#define CHECK_MSG(expr, msg)     do {         if (!(expr)) ::castlemist::test::fail(__FILE__, __LINE__, std::string(msg));     } while (0)

namespace castlemist::test {
/// Vectors of ids and names, for CHECK_EQ's failure message.
template <typename T>
std::string show(const std::vector<T>& v) {
    std::string s = "[";
    for (size_t i = 0; i < v.size(); ++i) s += (i ? ", " : "") + show(v[i]);
    return s + "]";
}
} // namespace castlemist::test

namespace shell = castlemist::ui::shell;
namespace mft = castlemist::mft;

namespace {

shell::CatalogInput row(uint32_t base, const char* type, const char* container = "", const char* magic = "",
                        bool geom = false, uint64_t size = 0) {
    shell::CatalogInput e;
    e.base_id = base;
    e.type = type;
    e.container = container;
    e.magic = magic;
    e.geom = geom;
    e.size = size;
    return e;
}

/// A row with the facts the index records for the tree (db entry_facts).
shell::CatalogInput fact_row(uint32_t base, const char* type, const char* container, const char* fact,
                             uint32_t w = 0, uint32_t h = 0, const char* magic = "") {
    shell::CatalogInput e = row(base, type, container, magic, std::string(container) == "MODL");
    e.fact = fact;
    e.width = w;
    e.height = h;
    return e;
}

shell::Kind kind_of(const shell::CatalogInput& e) { return shell::classify(e); }

/// A small archive with something in most groups, out of order and with one duplicate.
std::shared_ptr<const shell::Catalog> sample() {
    std::vector<shell::CatalogInput> rows = {
        row(7, "texture", "", "ATEX", false, 700),
        row(1, "packfile", "MODL", "", true, 100),     // mesh
        row(2, "packfile", "MODL", "", false, 200),    // clip (no GEOM)
        row(3, "packfile", "hvkC", "", false, 300),    // per-model collision
        row(4, "packfile", "MODL", "", true, 50),      // mesh
        row(9, "strs", "", "", false, 900),
        row(5, "texture", "", "ATEU", false, 5000),
        row(8, "packfile", "mapc", "", false, 800),
        row(6, "text", "", "<!do", false, 60),
        row(10, "binary", "", "", false, 10),
        row(4, "packfile", "MODL", "", true, 50),      // the duplicate
    };
    std::unordered_map<uint32_t, std::string> paths = {{1, "Creature\\Animal\\Crab\\Crab.amdl2"}, {99, "Nowhere.amdl2"}};
    return shell::build_catalog(std::move(rows), paths, true);
}

int node_by(const shell::Catalog& c, const std::string& path) { return shell::node_by_path(c, path); }

int node_named(const shell::Catalog& c, const std::string& label) {
    for (size_t i = 0; i < c.nodes.size(); ++i)
        if (c.nodes[i].label == label) return static_cast<int>(i);
    return -1;
}

std::vector<uint32_t> bases(const shell::Catalog& c, const std::vector<uint32_t>& rows) {
    std::vector<uint32_t> out;
    for (uint32_t r : rows) out.push_back(c.base_id[r]);
    return out;
}

} // namespace

// ---------------------------------------------------------------- catalogue --

CM_TEST(shell_catalog, classifies_from_the_index_columns) {
    using K = shell::Kind;
    // Without facts (an index from before them): the parent kinds, and the text magics.
    CHECK(kind_of(row(1, "packfile", "MODL", "", true)) == K::Meshes);
    CHECK(kind_of(row(1, "packfile", "MODL", "", false)) == K::Animations);
    CHECK(kind_of(row(1, "packfile", "hvkC")) == K::MapCollision);
    CHECK(kind_of(row(1, "packfile", "ASND")) == K::Packed);
    CHECK(kind_of(row(1, "strs")) == K::Strings);
    CHECK(kind_of(row(1, "text", "", "<htm")) == K::TextHtml);
    CHECK(kind_of(row(1, "text", "", "var ")) == K::TextJavaScript);
    CHECK(kind_of(row(1, "text", "", "hell")) == K::Text);
    CHECK(kind_of(row(1, "binary")) == K::Binary);
    CHECK(kind_of(row(1, "texture", "", "ATEX")) == K::TexGeneric);
    CHECK(kind_of(row(1, "texture", "", "ATEU")) == K::TexUi);
    CHECK(kind_of(row(1, "texture", "", "ATEP")) == K::TexMap);
    CHECK(kind_of(row(1, "texture", "", "ATTX")) == K::TexAttx);
    CHECK(kind_of(row(1, "texture", "", "ZZZZ")) == K::TexOther);
    CHECK(kind_of(row(1, "packfile", "CINP")) == K::Cinematic);
    CHECK(kind_of(row(1, "packfile", "STAR")) == K::StarField);
    CHECK(kind_of(row(1, "packfile", "anic")) == K::AnimSequences);
    CHECK(kind_of(row(1, "packfile", "txtV")) == K::TextPackVariants);
    CHECK(kind_of(row(1, "packfile", "txtm")) == K::TextPackManifest);
    CHECK(kind_of(row(1, "bink")) == K::Bink);
    CHECK(kind_of(row(1, "asnd", "mp3")) == K::RawAsndMp3);
    CHECK(kind_of(row(1, "mp3")) == K::Mp3);
    CHECK(kind_of(row(1, "swf")) == K::Flash);
    CHECK(kind_of(row(1, "packfile", "zzzz")) == K::Unknown);
    CHECK(kind_of(row(1, "never-seen")) == K::Unknown);

    // With facts. A model's parts: meshes with or without animations; without meshes,
    // bones of its own make a skeleton, then animations, then materials; none is empty.
    CHECK(kind_of(fact_row(1, "packfile", "MODL", "gacsm")) == K::MeshAnimated);
    CHECK(kind_of(fact_row(1, "packfile", "MODL", "gasm")) == K::MeshStatic);
    CHECK(kind_of(fact_row(1, "packfile", "MODL", "gbsm")) == K::MeshStatic);
    CHECK(kind_of(fact_row(1, "packfile", "MODL", "afsm")) == K::Skeletons);
    CHECK(kind_of(fact_row(1, "packfile", "MODL", "axm")) == K::AnimSets);
    CHECK(kind_of(fact_row(1, "packfile", "MODL", "aixm")) == K::MeshMaterials);
    CHECK(kind_of(fact_row(1, "packfile", "MODL", "aix")) == K::AnimSets);
    CHECK(kind_of(fact_row(1, "packfile", "MODL", "xm")) == K::MeshMaterials);
    CHECK(kind_of(fact_row(1, "packfile", "MODL", "ax")) == K::AnimSets);
    CHECK(kind_of(fact_row(1, "packfile", "MODL", "-")) == K::MeshEmpty);
    shell::CatalogInput clip = fact_row(1, "packfile", "MODL", "a");
    clip.geom = false;  // no GEOM chunk at all: one animation, whatever the parts say
    CHECK(kind_of(clip) == K::Animations);
    CHECK(kind_of(fact_row(1, "packfile", "ASND", "mp3:1")) == K::PackedMp3);
    CHECK(kind_of(fact_row(1, "packfile", "ASND", "ogg:2")) == K::PackedOgg);
    CHECK(kind_of(fact_row(1, "packfile", "ASND", "?:7")) == K::Packed);
    CHECK(kind_of(fact_row(1, "strs", "", "de")) == K::StringsDe);
    CHECK(kind_of(fact_row(1, "strs", "", "xx")) == K::Strings);
    CHECK(kind_of(fact_row(1, "text", "", "css", 0, 0, "<htm")) == K::TextCss);  // the fact wins
    CHECK(kind_of(fact_row(1, "text", "", "plain", 0, 0, "<htm")) == K::TextPlain);
    shell::CatalogInput glyphs = row(1, "binary");
    glyphs.glyphs = true;
    CHECK(kind_of(glyphs) == K::FontGlyphs);
}

CM_TEST(shell_catalog, meshes_inherit_animation_only_from_an_animation_sets_rig) {
    using K = shell::Kind;
    auto model = [](uint32_t base, const char* parts, uint32_t rig) {
        auto e = fact_row(base, "packfile", "MODL", parts);
        e.rig_file_id = rig;
        return e;
    };
    const auto c = shell::build_catalog({model(1, "gxm", 101), model(2, "gbaxm", 202),
                                         model(3, "gxm", 303), model(4, "axm", 101),
                                         model(5, "gacxm", 202), model(6, "as", 303),
                                         model(7, "gxm", 404), model(8, "aixm", 404)}, {}, true);
    CHECK(c->kind_of_row(0) == K::MeshAnimated);
    CHECK(c->kind_of_row(1) == K::MeshStatic);
    CHECK(c->kind_of_row(2) == K::MeshStatic);
    CHECK(c->kind_of_row(3) == K::AnimSets);
    CHECK(c->kind_of_row(4) == K::MeshAnimated);
    CHECK(c->kind_of_row(5) == K::Skeletons);
    CHECK(c->kind_of_row(6) == K::MeshAnimated);
    CHECK(c->kind_of_row(7) == K::MeshMaterials);
}

CM_TEST(shell_catalog, every_kind_has_a_place_and_the_odd_ones_a_note) {
    for (int k = 0; k < static_cast<int>(shell::Kind::Count); ++k) {
        const auto kind = static_cast<shell::Kind>(k);
        CHECK_MSG(*shell::kind_label(kind), "kind " + std::to_string(k));
        CHECK(shell::kind_path(kind).size() >= std::string(shell::kind_label(kind)).size());
    }
    CHECK_EQ(shell::kind_path(shell::Kind::AnimSequences), std::string("Models / Animation / Animation sequences"));
    CHECK_EQ(shell::kind_path(shell::Kind::TexGeneric), std::string("Textures / Generic Textures"));
    CHECK_EQ(shell::kind_path(shell::Kind::StringsZh), std::string("Texts / Strings / Chinese"));
    CHECK_EQ(shell::kind_path(shell::Kind::Bink), std::string("Bink Videos"));
    for (shell::Kind k : {shell::Kind::AnimSets, shell::Kind::Skeletons, shell::Kind::MeshEmpty,
                          shell::Kind::MeshMaterials, shell::Kind::FontGlyphs})
        CHECK(*shell::kind_note(k));
    CHECK_FALSE(*shell::kind_note(shell::Kind::MeshStatic));
    CHECK(std::string(shell::kind_note(shell::Kind::FontGlyphs)).find("UNPROVEN") != std::string::npos);
    CHECK(std::string(shell::kind_note(shell::Kind::MeshAnimated)).find("UNPROVEN") == std::string::npos);
}

CM_TEST(shell_catalog, builds_rows_in_base_id_order_without_duplicates) {
    const auto c = sample();
    CHECK_EQ(c->rows(), 10u);
    for (size_t r = 0; r < c->rows(); ++r) CHECK_EQ(c->base_id[r], static_cast<uint32_t>(r + 1));
    CHECK_EQ(c->row_of_base.at(7), 6u);
    CHECK_EQ(c->size[c->row_of_base.at(5)], 5000u);
    CHECK(c->indexed);
}

CM_TEST(shell_catalog, tree_has_counts_and_leaves_no_empty_node) {
    const auto c = sample();
    CHECK_EQ(c->nodes[0].label, std::string("All entries"));
    CHECK_EQ(c->nodes[0].count, 10u);
    const int models = node_named(*c, "Models");
    CHECK(models > 0);
    CHECK_EQ(c->nodes[models].depth, 0);
    CHECK_EQ(c->nodes[models].count, 3u);  // two meshes, one animation
    const int meshes = node_named(*c, "Meshes");
    CHECK_EQ(c->nodes[meshes].count, 2u);
    CHECK_EQ(c->nodes[meshes].parent, models);
    CHECK_EQ(c->nodes[meshes].depth, 1);
    CHECK_EQ(c->leaf_node[c->leaf[c->row_of_base.at(1)]], static_cast<uint16_t>(meshes));
    const int anim = node_named(*c, "Animations");
    CHECK_EQ(c->nodes[anim].depth, 2);
    CHECK_EQ(c->nodes[c->nodes[anim].parent].label, std::string("Animation"));
    // A node is followed by its children.
    CHECK_EQ(c->nodes[models + 1].parent, models);
    for (size_t i = 1; i < c->nodes.size(); ++i) CHECK(c->nodes[i].parent < static_cast<int>(i));
    // Groups and leaves with no rows are not in the tree.
    CHECK_EQ(node_named(*c, "Sounds"), -1);
    CHECK_EQ(node_named(*c, "Bone scales"), -1);
    // Every row is counted once at the top, and a node counts what is under it.
    size_t top = 0;
    for (const auto& n : c->nodes)
        if (n.depth == 0 && n.parent < 0 && &n != &c->nodes[0]) top += n.count;
    CHECK_EQ(top, c->rows());
    for (size_t i = 1; i < c->nodes.size(); ++i) {
        size_t children = 0, own = 0;
        for (const auto& n : c->nodes)
            if (n.parent == static_cast<int>(i)) children += n.count;
        for (uint32_t r = 0; r < c->rows(); ++r) own += c->leaf_node[c->leaf[r]] == i;
        CHECK_EQ(c->nodes[i].count, children + own);
    }
    CHECK_EQ(c->path_of_row(c->row_of_base.at(3)), std::string("Maps / Model collision (hvkC)"));
    CHECK_EQ(c->path_of_row(c->row_of_base.at(6)), std::string("Texts / Text / HTML"));
    CHECK_EQ(c->node_of_kind(shell::Kind::Map), node_named(*c, "Maps (mapc)"));
    CHECK_EQ(c->node_of_kind(shell::Kind::Banks), 0);
    CHECK_EQ(c->first_row_of_kind(shell::Kind::Meshes), c->row_of_base.at(1));
    CHECK_EQ(c->first_row_of_kind(shell::Kind::Banks), static_cast<uint32_t>(c->rows()));
}

/// The tree as the owner's reference groups it: three levels, facts, sizes.
CM_TEST(shell_catalog, the_tree_goes_three_levels_deep_and_splits_textures_by_size) {
    std::vector<shell::CatalogInput> rows = {
        fact_row(1, "packfile", "MODL", "gacsm"), fact_row(2, "packfile", "MODL", "gsm"),
        fact_row(3, "packfile", "MODL", "ax"),   fact_row(4, "strs", "", "en"),
        fact_row(5, "strs", "", "fr"),           fact_row(6, "strs", "", ""),
        fact_row(7, "texture", "", "", 256, 256, "ATEX"), fact_row(8, "texture", "", "", 256, 256, "ATEX"),
        fact_row(9, "texture", "", "", 512, 512, "ATEX"), fact_row(10, "texture", "", "", 0, 0, "ATEX"),
        fact_row(11, "texture", "", "", 64, 64, "CTEU"),  // one size: not split
        fact_row(12, "dds", "", "", 128, 64),
        fact_row(13, "dds", "", "", 128, 64),
    };
    const auto c = shell::build_catalog(std::move(rows), {}, true);
    const int strings = c->node_of_kind(shell::Kind::Strings);
    CHECK_EQ(c->path_of_node(strings), std::string("Texts / Strings"));
    CHECK_EQ(c->nodes[strings].count, 3u);  // two languages and one without
    CHECK_EQ(c->path_of_row(c->row_of_base.at(4)), std::string("Texts / Strings / English"));
    CHECK_EQ(c->path_of_row(c->row_of_base.at(6)), std::string("Texts / Strings"));
    CHECK_EQ(c->path_of_row(c->row_of_base.at(1)), std::string("Models / Meshes / Models with animation"));
    CHECK_EQ(c->path_of_row(c->row_of_base.at(3)), std::string("Models / Animation / Animation sets"));

    const int generic = c->node_of_kind(shell::Kind::TexGeneric);
    CHECK_EQ(c->nodes[generic].count, 4u);
    CHECK(c->nodes[generic].has_children);
    CHECK_EQ(c->path_of_row(c->row_of_base.at(7)), std::string("Textures / Generic Textures / 256\u00D7256"));
    CHECK_EQ(c->nodes[node_by(*c, "Textures / Generic Textures / 256\u00D7256")].count, 2u);
    CHECK_EQ(c->path_of_row(c->row_of_base.at(10)), std::string("Textures / Generic Textures / Unknown size"));
    CHECK_EQ(c->path_of_row(c->row_of_base.at(11)), std::string("Textures / CTEU"));
    CHECK_FALSE(c->nodes[c->node_of_kind(shell::Kind::TexCteu)].has_children);
    // One size and nothing else: not split either.
    CHECK_EQ(c->path_of_row(c->row_of_base.at(12)), std::string("Textures / DDS"));
    // A filter on a node takes everything under it.
    const auto order = shell::sort_rows(*c, shell::SortColumn::BaseId, true, {});
    CHECK_EQ(bases(*c, shell::filter_rows(*c, order, generic, "", 0, {})), (std::vector<uint32_t>{7, 8, 9, 10}));
    CHECK_EQ(bases(*c, shell::filter_rows(*c, order, node_named(*c, "Textures"), "", 0, {})).size(), 7u);
    CHECK_EQ(bases(*c, shell::filter_rows(*c, order, strings, "", 0, {})), (std::vector<uint32_t>{4, 5, 6}));
}

CM_TEST(shell_catalog, a_format_with_many_sizes_keeps_the_commonest) {
    std::vector<shell::CatalogInput> rows;
    uint32_t base = 1;
    // 50 sizes: size i has i + 1 rows, so the 40 largest counts are sizes 10..49.
    for (uint32_t i = 0; i < 50; ++i)
        for (uint32_t k = 0; k <= i; ++k) rows.push_back(fact_row(base++, "png", "", "", 8 + i, 8));
    const auto c = shell::build_catalog(std::move(rows), {}, true);
    const int png = c->node_of_kind(shell::Kind::TexPng);
    size_t sizes = 0;
    for (const auto& n : c->nodes) sizes += n.parent == png;
    CHECK_EQ(sizes, 41u);  // 40 sizes and "Other sizes"
    const int other = node_by(*c, "Textures / PNG / Other sizes");
    CHECK(other > 0);
    CHECK_EQ(c->nodes[other].count, 55u);  // 1 + 2 + ... + 10
    CHECK_EQ(node_by(*c, "Textures / PNG / 9\u00D78"), -1);
    CHECK(node_by(*c, "Textures / PNG / 18\u00D78") > 0);
    // In size order.
    CHECK_EQ(c->nodes[png + 1].label, std::string("18\u00D78"));
}

CM_TEST(shell_catalog, asset_paths_name_rows_by_their_leaf) {
    const auto c = sample();
    const auto& names = c->asset_names;
    CHECK_EQ(names.size(), 1u);  // base 99 is not in the archive
    const auto& crab = names.at(c->row_of_base.at(1));
    CHECK_EQ(crab.text, std::string("Crab"));
    CHECK_EQ(crab.path, std::string("Creature\\Animal\\Crab\\Crab.amdl2"));
    CHECK_FALSE(crab.guess);
}

CM_TEST(shell_catalog, without_an_index_everything_is_in_all_entries) {
    std::vector<shell::CatalogInput> rows = {row(3, ""), row(1, ""), row(2, "")};
    const auto c = shell::build_catalog(std::move(rows), {}, false);
    CHECK_EQ(c->nodes.size(), 1u);
    CHECK_EQ(c->nodes[0].count, 3u);
    CHECK_FALSE(c->indexed);
    CHECK_EQ(c->path_of_row(0), std::string("All entries"));
    CHECK_EQ(c->labels[c->label[0]], std::string());
}

// A catalogue is published only for the archive it was read for and, when read from an
// index, while the same connection answers with the same current change token.
CM_TEST(shell_catalog, a_catalogue_is_published_only_while_its_source_holds) {
    namespace db = castlemist::db;
    shell::CatalogSource plain;
    plain.archive = 4;
    CHECK(shell::catalog_source_holds(plain, 4, {}, {}));
    CHECK_FALSE(shell::catalog_source_holds(plain, 5, {}, {}));  // another archive installed since

    shell::CatalogSource read;
    read.archive = 4;
    read.indexed = true;
    read.connection.connection = 17;
    read.connection.usable = true;
    read.connection.path = L"gw2_index.db";
    read.token = {true, 3};
    db::ConnectionState now = read.connection;
    CHECK(shell::catalog_source_holds(read, 4, now, {true, 3}));
    CHECK_FALSE(shell::catalog_source_holds(read, 5, now, {true, 3}));
    CHECK_FALSE(shell::catalog_source_holds(read, 4, now, {true, 4}));   // a commit since
    CHECK_FALSE(shell::catalog_source_holds(read, 4, now, {false, 3}));  // the connection no longer answers
    // Two equal tokens that are not current do not pass.
    shell::CatalogSource stale = read;
    stale.token = {false, 0};
    CHECK_FALSE(shell::catalog_source_holds(stale, 4, now, {false, 0}));
    // Another connection (a swap), or the same one no longer usable.
    now.connection = 18;
    CHECK_FALSE(shell::catalog_source_holds(read, 4, now, {true, 3}));
    now = read.connection;
    now.usable = false;
    CHECK_FALSE(shell::catalog_source_holds(read, 4, now, {true, 3}));
    // No connection at all, even with matching fields.
    shell::CatalogSource none = read;
    none.connection.connection = 0;
    CHECK_FALSE(shell::catalog_source_holds(none, 4, none.connection, {true, 3}));
}

// Every event carries the archive generation of the moment it was raised: an archive
// swapped since names another one.
CM_TEST(shell_bridge, events_carry_the_archive_generation) {
    std::vector<shell::Event> seen;
    shell::set_event_sink([&](const shell::Event& e) { seen.push_back(e); });
    const uint64_t before = shell::archive_generation();
    shell::Event e{shell::EventKind::EntryOpened};
    e.archive_gen = 999;  // whatever the raiser put there, notify sets it
    shell::notify(e);
    shell::next_archive_generation();
    shell::notify(shell::Event{shell::EventKind::ArchiveInstalled});
    shell::set_event_sink({});
    shell::notify(e);  // no sink: nothing
    CHECK_EQ(shell::archive_generation(), before + 1);
    CHECK_EQ(seen.size(), size_t{2});
    if (seen.size() == 2) {
        CHECK_EQ(seen[0].archive_gen, before);
        CHECK_EQ(seen[1].archive_gen, before + 1);
        CHECK(seen[1].kind == shell::EventKind::ArchiveInstalled);
    }
}

CM_TEST(shell_catalog, sorts_by_each_column_once_per_row) {
    const auto c = sample();
    std::unordered_map<uint32_t, shell::Name> names;
    names[c->row_of_base.at(5)] = {"zebra", false, ""};
    names[c->row_of_base.at(2)] = {"apple", true, ""};   // a guess: after the real names
    names[c->row_of_base.at(9)] = {"Mango", false, ""};

    auto by_id = shell::sort_rows(*c, shell::SortColumn::BaseId, true, names);
    CHECK_EQ(bases(*c, by_id).front(), 1u);
    CHECK_EQ(bases(*c, shell::sort_rows(*c, shell::SortColumn::BaseId, false, names)).front(), 10u);

    const auto by_size = bases(*c, shell::sort_rows(*c, shell::SortColumn::Size, true, names));
    CHECK_EQ(by_size.front(), 10u);  // 10 bytes
    CHECK_EQ(by_size.back(), 5u);    // 5000 bytes

    const auto by_name = bases(*c, shell::sort_rows(*c, shell::SortColumn::Name, true, names));
    CHECK_EQ(by_name[0], 9u);  // Mango (case ignored)
    CHECK_EQ(by_name[1], 5u);  // zebra
    CHECK_EQ(by_name[2], 2u);  // ~ apple, a guess
    CHECK_EQ(by_name[3], 1u);  // then the unnamed, by base id

    const auto by_type = shell::sort_rows(*c, shell::SortColumn::Type, true, names);
    for (size_t i = 1; i < by_type.size(); ++i)
        CHECK(c->labels[c->label[by_type[i - 1]]] <= c->labels[c->label[by_type[i]]]);
}

CM_TEST(shell_catalog, filters_by_node_allowed_set_and_query) {
    const auto c = sample();
    const auto order = shell::sort_rows(*c, shell::SortColumn::BaseId, true, {});
    std::unordered_map<uint32_t, shell::Name> names = c->asset_names;

    CHECK_EQ(shell::filter_rows(*c, order, 0, "", 0, names).size(), 10u);
    CHECK_EQ(bases(*c, shell::filter_rows(*c, order, node_named(*c, "Meshes"), "", 0, names)),
             (std::vector<uint32_t>{1, 4}));
    CHECK_EQ(bases(*c, shell::filter_rows(*c, order, node_named(*c, "Models"), "", 0, names)),
             (std::vector<uint32_t>{1, 2, 4}));  // per-model collision (3) is filed under Maps
    // The classic filters' result narrows whatever node is picked; {UINT32_MAX} is "nothing".
    CHECK_EQ(bases(*c, shell::filter_rows(*c, order, node_named(*c, "Models"), "", 0, names, {2, 7, 9})),
             (std::vector<uint32_t>{2}));
    CHECK(shell::filter_rows(*c, order, 0, "", 0, names, {UINT32_MAX}).empty());
    // Digits: base id prefixes, and the base id a file id maps to.
    CHECK_EQ(bases(*c, shell::filter_rows(*c, order, 0, "1", 0, names)), (std::vector<uint32_t>{1, 10}));
    CHECK_EQ(bases(*c, shell::filter_rows(*c, order, 0, "123456", 7, names)), (std::vector<uint32_t>{7}));
    // Text: names and asset paths (case ignored), and the classic name search's hits.
    CHECK_EQ(bases(*c, shell::filter_rows(*c, order, 0, "CRAB", 0, names)), (std::vector<uint32_t>{1}));
    CHECK_EQ(bases(*c, shell::filter_rows(*c, order, 0, "animal", 0, names)), (std::vector<uint32_t>{1}));
    CHECK_EQ(bases(*c, shell::filter_rows(*c, order, 0, "dragon", 0, names, {}, {8, 9})),
             (std::vector<uint32_t>{8, 9}));
    CHECK_EQ(bases(*c, shell::filter_rows(*c, order, node_named(*c, "Maps"), "dragon", 0, names, {}, {8, 9})),
             (std::vector<uint32_t>{8}));
    CHECK(shell::is_id_query("12 34"));
    CHECK_FALSE(shell::is_id_query("12a"));
    CHECK_FALSE(shell::is_id_query(""));
}

CM_TEST(shell_catalog, formats_sizes_and_counts) {
    CHECK_EQ(shell::format_size(512), std::string("512 B"));
    CHECK_EQ(shell::format_size(2048), std::string("2.0 KB"));
    CHECK_EQ(shell::format_size(3u * 1024 * 1024), std::string("3.0 MB"));
    CHECK_EQ(shell::format_count(823655), std::string("823,655"));
    CHECK_EQ(shell::format_count(12), std::string("12"));
}

// ----------------------------------------------------------------- commands --

CM_TEST(shell_commands, every_classic_menu_item_has_a_command) {
    HMENU bar = castlemist::ui::build_menu();
    CHECK(bar != nullptr);
    const std::vector<UINT_PTR> ids = shell::menu_command_ids(bar);
    CHECK(ids.size() >= 25u);  // 28 today: File, View (with Theme), Tools
    std::set<UINT_PTR> in_menu(ids.begin(), ids.end());
    for (UINT_PTR id : ids) {
        const shell::Command* c = shell::command_for_menu_id(id);
        CHECK_MSG(c != nullptr, "menu id " + std::to_string(id) + " has no shell command");
        if (c) CHECK_EQ(c->legacy_id, id);
    }
    // ... and no command points at a classic id the menu no longer has.
    for (const shell::Command& c : shell::commands())
        if (c.legacy_id) CHECK_MSG(in_menu.count(c.legacy_id) == 1, std::string("stale command ") + c.id);
    DestroyMenu(bar);
}

CM_TEST(shell_commands, ids_are_unique_and_shell_ids_are_their_own) {
    std::set<std::string> ids;
    std::set<UINT_PTR> menu_ids;
    for (const shell::Command& c : shell::commands()) {
        CHECK_MSG(ids.insert(c.id).second, std::string("duplicate id ") + c.id);
        CHECK_MSG((c.legacy_id == 0) != (c.shell_id == 0), std::string("one route per command: ") + c.id);
        if (c.shell_id) CHECK(c.shell_id >= shell::kShellCommandBase);
        CHECK(menu_ids.insert(c.legacy_id ? c.legacy_id : c.shell_id).second);
    }
}

CM_TEST(shell_commands, routes_classic_and_shell_commands) {
    std::vector<UINT_PTR> legacy;
    std::vector<std::string> own;
    shell::CommandRouter router{
        [&](UINT_PTR id) {
            legacy.push_back(id);
            return true;
        },
        [&](std::string_view id) {
            own.emplace_back(id);
            return true;
        }};
    CHECK(shell::route_command("tools.map-window", router));
    CHECK(shell::route_command("view.particle-browser", router));
    CHECK(shell::route_command("shell.about", router));
    CHECK_FALSE(shell::route_command("no.such.command", router));
    CHECK_EQ(legacy, (std::vector<UINT_PTR>{castlemist::ui::ID_TOOLS_MAP_WINDOW, castlemist::ui::ID_VIEW_PARTICLE_BROWSER}));
    CHECK_EQ(own, (std::vector<std::string>{"shell.about"}));
    // Menu picks: a classic id, a shell id, the status bar's data badge.
    CHECK(shell::route_menu_id(castlemist::ui::ID_TOOLS_CHARACTER, router));
    CHECK(shell::route_menu_id(shell::find_command("shell.palette")->shell_id, router));
    CHECK(shell::route_menu_id(castlemist::ui::ID_DATA_BADGE, router));
    CHECK_FALSE(shell::route_menu_id(0, router));
    CHECK_EQ(legacy.back(), castlemist::ui::ID_TOOLS_DATA_STATUS);
    CHECK_EQ(own.back(), std::string("shell.palette"));
    // A router with no classic side refuses a classic command instead of dropping it.
    CHECK_FALSE(shell::route_command("file.open", shell::CommandRouter{}));
}

CM_TEST(shell_commands, palette_filters_by_words_best_first) {
    CHECK_EQ(shell::filter_commands("").size(), shell::commands().size());
    const auto map = shell::filter_commands("map");
    CHECK(!map.empty());
    CHECK_EQ(std::string(map.front()->id), "tools.map-window");  // the title starts with it
    const auto two = shell::filter_commands("export vrc");
    CHECK_EQ(two.size(), 1u);
    CHECK_EQ(std::string(two.front()->id), "export.vrchat");
    const auto gallery = shell::filter_commands("GALLERY");
    CHECK_EQ(std::string(gallery.front()->id), "view.texture-gallery");
    CHECK(shell::filter_commands("zzzz-nothing").empty());
}

CM_TEST(shell_commands, shortcuts_find_their_commands) {
    CHECK_EQ(std::string(shell::command_for_chord({true, false, false, "O"})->id), "file.open");
    // Ctrl+Shift+P opens the search bar on ">" (the command bar); Ctrl+K stays the palette.
    CHECK_EQ(std::string(shell::command_for_chord({true, true, false, "P"})->id), "shell.command-bar");
    CHECK_EQ(std::string(shell::command_for_chord({true, false, false, "k"})->id), "shell.palette");
    CHECK_EQ(std::string(shell::command_for_chord({false, false, true, "Left"})->id), "go.back");
    CHECK_EQ(std::string(shell::command_for_chord({true, false, false, "3"})->id), "view.tab-hex");
    CHECK_EQ(std::string(shell::command_for_chord({false, false, false, "F1"})->id), "shell.about");
    CHECK(shell::command_for_chord({false, false, false, "O"}) == nullptr);
}

// ------------------------------------------------------------------ viewers --

CM_TEST(shell_viewers, picks_the_classic_surface_for_each_kind) {
    auto pick = [](shell::EntryFacts f) { return std::string(shell::pick_viewer(f).id); };
    shell::EntryFacts f;
    CHECK_EQ(pick(f), "none");
    CHECK(shell::pick_viewer(f).host == shell::ViewerHost::None);
    f.loading = true;
    CHECK_EQ(pick(f), "loading");
    f = {};
    f.loaded = true;
    f.kind = ::PreviewKind::Model;
    CHECK_EQ(pick(f), "model.summary");  // no meshes (a skeleton, say)
    f.has_model = true;
    CHECK_EQ(pick(f), "model.d3d11");
    f.game_view = true;
    CHECK_EQ(pick(f), "model.game11");
    f = {};
    f.loaded = true;
    f.kind = ::PreviewKind::Image;
    CHECK_EQ(pick(f), "image");
    f.pimg_atlas = true;
    CHECK_EQ(pick(f), "image.atlas");
    f = {};
    f.loaded = true;
    f.kind = ::PreviewKind::Video;
    CHECK_EQ(pick(f), "text");  // the stream did not open: its header text
    f.video_open = true;
    CHECK_EQ(pick(f), "video.bink");
    f.kind = ::PreviewKind::StarField;
    CHECK_EQ(pick(f), "text");
    f.star_ok = true;
    CHECK_EQ(pick(f), "stars");
    for (auto [kind, id] : std::vector<std::pair<::PreviewKind, std::string>>{
             {::PreviewKind::Map, "map"},
             {::PreviewKind::Audio, "audio"},
             {::PreviewKind::Content, "content"},
             {::PreviewKind::Strs, "strings"},
             {::PreviewKind::Cinematic, "cinematic"},
             {::PreviewKind::Text, "text"},
             {::PreviewKind::None, "text"}}) {
        shell::EntryFacts g;
        g.loaded = true;
        g.kind = kind;
        CHECK_EQ(pick(g), id);
        CHECK(shell::pick_viewer(g).host == shell::ViewerHost::LegacyPane);
    }
}

CM_TEST(shell_viewers, actions_are_known_commands) {
    int last = INT_MAX;
    for (const shell::ViewerSpec& v : shell::viewers()) {
        CHECK(v.priority <= last);
        last = v.priority;
        for (const std::string& a : v.actions) CHECK_MSG(shell::find_command(a) != nullptr, v.id + (" -> " + a));
    }
    const auto& map = *shell::find_viewer("map");
    CHECK(std::find(map.actions.begin(), map.actions.end(), "go.open-in-map-window") != map.actions.end());
    const auto& model = *shell::find_viewer("model.d3d11");
    CHECK(std::find(model.actions.begin(), model.actions.end(), "export.vrchat") != model.actions.end());
    CHECK(shell::find_viewer("no-such-viewer") == nullptr);
}

// -------------------------------------------------------- the list's seams --

namespace {

LRESULT CALLBACK seam_parent_proc(HWND h, UINT m, WPARAM w, LPARAM l) { return DefWindowProcW(h, m, w, l); }

struct SeamList {
    Gw2Dat dat;
    HWND parent = nullptr;
    HWND list = nullptr;
    explicit SeamList(uint32_t n) {
        INITCOMMONCONTROLSEX icc{sizeof icc, ICC_LISTVIEW_CLASSES};
        InitCommonControlsEx(&icc);
        WNDCLASSW wc{};
        wc.lpfnWndProc = seam_parent_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"cm_test_shell_seams";
        RegisterClassW(&wc);
        parent = CreateWindowExW(0, wc.lpszClassName, L"", WS_POPUP, 0, 0, 400, 300, nullptr, nullptr, wc.hInstance,
                                 nullptr);
        if (parent == nullptr) SKIP_NO_DEVICE("no window");
        list = mft::create(parent, wc.hInstance, 1);
        dat.mft_data_list.resize(n);
        for (uint32_t b = 1; b <= n; ++b) dat.mft_base_id_data_list.push_back({{b + 1000}, b});
        mft::set_source(list, dat);
    }
    ~SeamList() {
        mft::set_redraw_observer({});
        mft::set_filter_observer({});
        if (parent) DestroyWindow(parent);
    }
};

} // namespace

CM_TEST(shell_seams, row_name_of_uses_the_lists_tiers) {
    SeamList s(4);
    const std::wstring crab = L"Creature\\Crab.amdl2";
    mft::set_name_provider(s.list, [](const std::vector<uint32_t>& fids, bool, std::wstring& out) {
        if (fids == std::vector<uint32_t>{1001}) { out = L"Sword"; return true; }
        if (fids == std::vector<uint32_t>{1004}) { out = L"\x2026"; return true; }  // being fetched
        return false;
    });
    mft::set_asset_path_provider(s.list, [&](uint32_t base) -> const std::wstring* {
        return base == 1 || base == 2 ? &crab : nullptr;
    });
    mft::set_guess_provider(
        s.list,
        [](uint32_t base, bool, std::wstring& out) {
            if (base != 3) return false;
            out = L"wolf";
            return true;
        },
        [](uint32_t, const std::vector<uint32_t>&) { return false; });
    std::wstring text, path;
    CHECK(mft::row_name_of(s.list, 1, false, text, &path) == mft::RowNameTier::Api);  // the API name wins
    CHECK(text == L"Sword");
    CHECK(mft::row_name_of(s.list, 2, false, text, &path) == mft::RowNameTier::AssetPath);
    CHECK(text == L"Crab");
    CHECK(path == crab);
    CHECK(mft::row_name_of(s.list, 3, false, text) == mft::RowNameTier::Guess);
    CHECK(text == L"wolf");
    CHECK(mft::row_name_of(s.list, 4, false, text) == mft::RowNameTier::Pending);
    CHECK(text.empty());
    CHECK(mft::row_name_of(s.list, 99, false, text) == mft::RowNameTier::Blank);
}

CM_TEST(shell_seams, observers_see_redraws_and_filters) {
    SeamList s(10);
    int all = 0;
    std::vector<uint32_t> changed, filtered{12345};
    mft::set_redraw_observer([&](HWND, const std::vector<uint32_t>* ids) {
        if (ids) changed = *ids;
        else ++all;
    });
    mft::set_filter_observer([&](HWND, const std::vector<uint32_t>& ids) { filtered = ids; });
    mft::redraw_visible_rows(s.list);
    CHECK_EQ(all, 1);
    mft::redraw_rows_showing(s.list, {3, 4});
    CHECK_EQ(changed, (std::vector<uint32_t>{3, 4}));
    mft::set_filter(s.list, {2, 5});
    CHECK_EQ(filtered, (std::vector<uint32_t>{2, 5}));
    mft::set_filter(s.list, {});
    CHECK(filtered.empty());
}

// ------------------------------------------------------- viewer controls --

namespace {

HWND fake_hwnd(uintptr_t n) { return reinterpret_cast<HWND>(0x10000 + n * 16); }

/// The shell control that stands for the classic control in @p field, found the
/// way the bare layout and the bridge find it: through classic_controls().
shell::Control shell_control_for(const castlemist::ui::AppState& a, HWND field) {
    for (const shell::ClassicControl& k : shell::classic_controls())
        if (k.get(a) == field) return k.shell;
    return shell::Control::Count;  // not listed at all
}

} // namespace

CM_TEST(shell_controls, every_classic_control_maps_or_says_why_not) {
    std::map<int, int> seen;
    for (const shell::ClassicControl& k : shell::classic_controls()) {
        CHECK_MSG(k.get != nullptr && k.classic && *k.classic, "a classic control without a window or a name");
        if (k.shell == shell::Control::None) {
            CHECK_MSG(k.why_none && *k.why_none, std::string(k.classic) + " maps to no shell control and says not why");
            continue;
        }
        const int c = static_cast<int>(k.shell);
        CHECK_MSG(c >= 0 && c < shell::kControlCount, std::string(k.classic) + " maps out of range");
        ++seen[c];
    }
    // Each shell control stands for exactly one classic control, so no classic
    // function is lost and none is reached twice.
    for (int c = 0; c < shell::kControlCount; ++c) {
        const char* label = shell::control_label(static_cast<shell::Control>(c));
        CHECK_MSG(label && *label, "shell control " + std::to_string(c) + " has no label");
        CHECK_MSG(seen[c] == 1, std::string(label) + " stands for " + std::to_string(seen[c]) + " classic controls");
    }
}

// The owner's list: every control the classic model viewer shows (its toolbar,
// src/ui/layout.cpp, and the transform readout), each reached by its shell control.
CM_TEST(shell_controls, every_classic_model_viewer_control_has_its_shell_control) {
    using C = shell::Control;
    auto a = std::make_unique<castlemist::ui::AppState>();
    struct Want {
        HWND castlemist::ui::AppState::*field;
        C shell;
        const char* name;
    };
    const Want want[] = {
        {&castlemist::ui::AppState::hwnd_mode_full, C::ModeFull, "Full"},
        {&castlemist::ui::AppState::hwnd_mode_plain, C::ModePlain, "Plain"},
        {&castlemist::ui::AppState::hwnd_mode_wire, C::ModeWire, "Wireframe"},
        {&castlemist::ui::AppState::hwnd_mode_shader, C::ModeShader, "Shader"},
        {&castlemist::ui::AppState::hwnd_mode_gw2bgfx, C::ModeGame, "Game 1:1"},
        {&castlemist::ui::AppState::hwnd_model_reset, C::ViewReset, "Reset"},
        {&castlemist::ui::AppState::hwnd_gizmo_grid, C::Grid, "Grid"},
        {&castlemist::ui::AppState::hwnd_skel_toggle, C::Skeleton, "Skeleton"},
        {&castlemist::ui::AppState::hwnd_anim_combo, C::AnimClip, "pose list"},
        {&castlemist::ui::AppState::hwnd_anim_play, C::AnimPlay, "Play"},
        {&castlemist::ui::AppState::hwnd_anim_seek, C::AnimSeek, "scrub bar"},
        {&castlemist::ui::AppState::hwnd_anim_time, C::AnimTime, "time"},
        {&castlemist::ui::AppState::hwnd_submesh_combo, C::Submesh, "submesh list"},
        {&castlemist::ui::AppState::hwnd_lod_combo, C::Lod, "LOD list"},
        {&castlemist::ui::AppState::hwnd_lod_side, C::LodSideBySide, "Side by side"},
        {&castlemist::ui::AppState::hwnd_tex_fullres, C::TexFullRes, "Full-res tex"},
        {&castlemist::ui::AppState::hwnd_tex_reduced, C::TexReduced, "Reduced tex"},
        {&castlemist::ui::AppState::hwnd_uv_map_btn, C::UvMap, "UV Map"},
        {&castlemist::ui::AppState::hwnd_tex_panel, C::TexturesPanel, "Textures"},
        {&castlemist::ui::AppState::hwnd_materials, C::Materials, "Materials"},
        {&castlemist::ui::AppState::hwnd_effects_toggle, C::Effects, "Effects"},
        {&castlemist::ui::AppState::hwnd_cloth_toggle, C::Cloth, "Cloth"},
        {&castlemist::ui::AppState::hwnd_armor_dyes, C::ArmorDyes, "Dyes"},
        {&castlemist::ui::AppState::hwnd_light_toggle, C::LightPrepass, "Light"},
        {&castlemist::ui::AppState::hwnd_light_slider, C::LightIntensity, "light slider"},
        {&castlemist::ui::AppState::hwnd_light_gw2rig, C::LightGw2Rig, "GW2 rig"},
        {&castlemist::ui::AppState::hwnd_light_follow, C::LightFollow, "Follow cam"},
        {&castlemist::ui::AppState::hwnd_light_angle, C::LightAngle, "headlight angle"},
        {&castlemist::ui::AppState::hwnd_gizmo_move, C::GizmoMove, "Move"},
        {&castlemist::ui::AppState::hwnd_gizmo_rotate, C::GizmoRotate, "Rotate"},
        {&castlemist::ui::AppState::hwnd_gizmo_scale, C::GizmoScale, "Scale"},
        {&castlemist::ui::AppState::hwnd_gizmo_reset, C::TransformReset, "Reset XF"},
        {&castlemist::ui::AppState::hwnd_gizmo_readout, C::TransformReadout, "transform readout"},
    };
    uintptr_t n = 1;
    for (const Want& w : want) (*a).*(w.field) = fake_hwnd(n++);
    n = 1;
    for (const Want& w : want) {
        const C got = shell_control_for(*a, fake_hwnd(n++));
        CHECK_MSG(got == w.shell, std::string("classic ") + w.name + " is not reached by its shell control");
    }
    // The light slider's caption is the one classic toolbar item with no control
    // of its own (the shell labels its slider), and it says so.
    a->hwnd_light_label = fake_hwnd(999);
    CHECK(shell_control_for(*a, fake_hwnd(999)) == C::None);
}

CM_TEST(shell_controls, kinds_match_what_the_shell_draws) {
    using C = shell::Control;
    using K = shell::ControlKind;
    CHECK(shell::control_kind(C::ModeFull) == K::Toggle);
    CHECK(shell::control_kind(C::ViewReset) == K::Button);
    CHECK(shell::control_kind(C::AnimClip) == K::Choice);
    CHECK(shell::control_kind(C::AnimSeek) == K::Slider);
    CHECK(shell::control_kind(C::AnimTime) == K::Label);
    CHECK(shell::control_kind(C::LightIntensity) == K::Slider);
    CHECK(shell::control_kind(C::Submesh) == K::Choice);
    CHECK(shell::control_kind(C::ImgR) == K::Toggle);
    CHECK(shell::control_kind(C::VideoTrack) == K::Choice);
    CHECK(shell::control_kind(C::Count) == K::Label);  // out of range: harmless
}

CM_TEST(shell_inspector, splits_the_info_pane_into_sections_of_rows) {
    const std::wstring text =
        L"Archive: G:\\Games\\Gw2.dat\r\n"
        L"=== Selected Entry ===\r\n"
        L"Base ID: 31481\r\n"
        L"File ID: 31482\r\n"
        L"Compressed size: 1,024 bytes\r\n"
        L"\r\n"
        L"=== Index (gw2_index.db) ===\r\n"
        L"Type: model\r\n"
        L"--- Texture metadata ---\r\n"
        L"ATEX  /  DXT5  (format ID 12)\r\n"
        L"512 x 512  |  10 mip levels\r\n"
        L"Mip   Dimensions  Flags     Bytes\r\n"
        L"  0    512x512   0x000    262144\r\n"
        L"=== Empty ===\r\n"
        L"\r\n";
    const std::vector<shell::InfoSection> s = shell::parse_info(text);
    CHECK_EQ(s.size(), static_cast<size_t>(4));  // "Empty" has no rows and is dropped
    if (s.size() != 4) return;
    CHECK(s[0].title == L"Details");             // lines before any heading
    CHECK(s[0].rows.size() == 1 && s[0].rows[0].key == L"Archive" && s[0].rows[0].value == L"G:\\Games\\Gw2.dat");
    CHECK(s[1].title == L"Entry");
    CHECK_EQ(s[1].rows.size(), static_cast<size_t>(3));
    CHECK(s[1].rows[0].key == L"Base ID" && s[1].rows[0].value == L"31481");
    CHECK(s[1].rows[2].key == L"Compressed size" && s[1].rows[2].value == L"1,024 bytes");
    CHECK(s[2].title == L"Index");
    CHECK(s[2].rows.size() == 1 && s[2].rows[0].key == L"Type" && s[2].rows[0].value == L"model");
    CHECK(s[3].title == L"Texture metadata");
    CHECK_EQ(s[3].rows.size(), static_cast<size_t>(4));
    for (const shell::InfoRow& r : s[3].rows) CHECK_MSG(r.key.empty(), "a table line read as key/value");
    CHECK(s[3].rows[1].value == L"512 x 512  |  10 mip levels");
}

CM_TEST(shell_inspector, keeps_long_or_odd_lines_whole) {
    const std::vector<shell::InfoSection> s = shell::parse_info(
        L"=== Notes ===\n"
        L"The preview shows the map's world_summary. Open it with Tools: Map Window\n"
        L"a=b: c\n"
        L"Warnings:\n");
    CHECK_EQ(s.size(), static_cast<size_t>(1));
    if (s.size() != 1) return;
    CHECK_EQ(s[0].rows.size(), static_cast<size_t>(3));
    if (s[0].rows.size() != 3) return;
    CHECK(s[0].rows[0].key.empty());  // the key would be a whole sentence
    CHECK(s[0].rows[1].key.empty());  // '=' is not a key
    CHECK(s[0].rows[2].key == L"Warnings" && s[0].rows[2].value.empty());
    CHECK(shell::parse_info(L"").empty());
}

CM_TEST(shell_map_card, reads_the_world_summary_figures) {
    const std::wstring text =
        L"Map 12345 (mapc/area).\r\n\r\nOpen it with Tools > Map Window...\r\n\r\nworld_summary:\r\n"
        L"{\r\n  \"map\": 12345,\r\n  \"models\": 812,\r\n  \"props\": 15003,\r\n  \"animatedProps\": 41,\r\n"
        L"  \"terrain\": {\"present\": true, \"chunks\": [16, 12], \"resolvedMaterials\": 3},\r\n"
        L"  \"collision\": {\"meshes\": 77, \"instances\": 900},\r\n"
        L"  \"water\": {\"plane\": true, \"planeZ\": 0.5, \"surfaces\": 4, \"rivers\": 2},\r\n"
        L"  \"warnings\": [\"one\", \"two\"]\r\n}\r\n";
    const std::vector<shell::StatTile> t = shell::map_tiles(text);
    std::map<std::wstring, std::wstring> got;
    for (const shell::StatTile& s : t) got[s.label] = s.value;
    CHECK(got[L"Models"] == L"812");
    CHECK(got[L"Props"] == L"15003");
    CHECK(got[L"Animated props"] == L"41");
    CHECK(got[L"Terrain chunks"] == L"16 \u00D7 12");
    CHECK(got[L"Collision meshes"] == L"77");
    CHECK(got[L"Water surfaces"] == L"4");
    CHECK(got[L"Warnings"] == L"2");
    CHECK(got.count(L"Decals") == 0);  // not in this summary: no tile
    CHECK(shell::map_tiles(L"No struct template (gw2_packfile.json) is loaded").empty());
    CHECK(shell::map_tiles(L"world_summary:\r\n{ not json").empty());
}

// ------------------------------------------- list anchoring (list_anchor.h) --
//
// The owner: "when it starts to load in entries, it becomes impossible to catch up
// with the entries that you selected or it pushes them away". Rows here are keys (base
// ids); 10 px rows in a 100 px viewport (ten rows on screen).

namespace {

namespace anchor = castlemist::ui::anchor;

anchor::View at(int64_t scroll) {
    anchor::View v;
    v.scroll = scroll;
    v.row_h = 10;
    v.viewport_h = 100;
    return v;
}

int row_of(const std::vector<uint32_t>& rows, uint32_t key) {
    auto it = std::find(rows.begin(), rows.end(), key);
    return it == rows.end() ? -1 : static_cast<int>(it - rows.begin());
}

std::vector<uint32_t> keys(uint32_t from, uint32_t count) {
    std::vector<uint32_t> v(count);
    for (uint32_t i = 0; i < count; ++i) v[i] = from + i;
    return v;
}

} // namespace

// A streaming load: batches of rows arrive before the selection (at the top and just
// above it) and after it. The selected entry stays selected and stays at the same
// place on screen through every batch, whatever its row number becomes.
CM_TEST(list_anchor, streaming_rows_never_push_the_selection) {
    std::vector<uint32_t> rows = keys(100, 100);   // keys 100..199
    const uint32_t picked = 155;                   // row 55
    anchor::View v = at(500);                      // rows 50..59 on screen: picked 50 px down
    uint32_t next = 1000;
    for (int batch = 0; batch < 12; ++batch) {
        std::vector<uint32_t> after = rows;
        // 7 rows at the top, 3 just above the selection, 5 at the end.
        for (int i = 0; i < 7; ++i) after.insert(after.begin(), next++);
        const int sel = row_of(after, picked);
        for (int i = 0; i < 3; ++i) after.insert(after.begin() + sel, next++);
        for (int i = 0; i < 5; ++i) after.push_back(next++);

        const anchor::Result r = anchor::reanchor(rows, after, picked, v);
        CHECK_EQ(r.selected_row, row_of(after, picked));
        CHECK(r.by == anchor::Result::By::Selection);
        CHECK_EQ(r.selected_row * 10 - r.scroll, int64_t{50});   // same place on screen
        rows = std::move(after);
        v.scroll = r.scroll;
    }
    CHECK_EQ(row_of(rows, picked), 55 + 12 * 10);
}

// Rows arriving after the selection (or below the screen) change nothing at all.
CM_TEST(list_anchor, rows_after_the_view_leave_it_alone) {
    const std::vector<uint32_t> before = keys(100, 100);
    std::vector<uint32_t> after = before;
    for (uint32_t k = 5000; k < 5100; ++k) after.push_back(k);
    const anchor::Result r = anchor::reanchor(before, after, 103, at(0));
    CHECK_EQ(r.selected_row, 3);
    CHECK_EQ(r.scroll, int64_t{0});
}

// The selection off screen (the user scrolled away from it): the first entry on
// screen keeps its place, so the view stays where the user put it and is never sent
// back to the selection. The selection still follows its entry.
CM_TEST(list_anchor, the_user_scrolled_away_view_stays_on_the_top_entry) {
    const std::vector<uint32_t> before = keys(100, 100);
    std::vector<uint32_t> after = before;
    after.insert(after.begin(), {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20});
    // Rows 30..39 on screen, partly scrolled (4 px into row 30); the selection at row 3.
    const anchor::Result r = anchor::reanchor(before, after, 103, at(304));
    CHECK(r.by == anchor::Result::By::TopEntry);
    CHECK_EQ(r.selected_row, 23);
    CHECK_EQ(r.scroll, int64_t{504});        // key 130, now row 50, still 4 px under the top
    // No selection at all: the same.
    const anchor::Result n = anchor::reanchor(before, after, anchor::kNoKey, at(304));
    CHECK_EQ(n.selected_row, -1);
    CHECK_EQ(n.scroll, int64_t{504});
}

// A filter that drops the selected entry: nothing is selected (no other entry takes
// its row), and the view stays on the first entry on screen still listed.
CM_TEST(list_anchor, a_dropped_selection_selects_nothing_else) {
    const std::vector<uint32_t> before = keys(100, 100);
    std::vector<uint32_t> after;
    for (uint32_t k : before)
        if (k % 2 == 0) after.push_back(k);   // the odd keys go: 155 among them
    const anchor::Result r = anchor::reanchor(before, after, 155, at(500));
    CHECK_EQ(r.selected_row, -1);
    CHECK(r.by == anchor::Result::By::TopEntry);
    CHECK_EQ(r.scroll, int64_t{row_of(after, 150) * 10});   // key 150 was at the top: still is
    // Nothing on screen is still listed: the offset is kept, within the new list.
    const std::vector<uint32_t> elsewhere = keys(5000, 30);
    const anchor::Result f = anchor::reanchor(before, elsewhere, 155, at(500));
    CHECK_EQ(f.selected_row, -1);
    CHECK(f.by == anchor::Result::By::Offset);
    CHECK_EQ(f.scroll, int64_t{200});   // 30 rows: the last screenful
}

// A re-sort moves every row (a sort by Name as names resolve): the selected entry keeps
// its place on screen at its new row; near either end the view stops at the list's end.
CM_TEST(list_anchor, a_resort_keeps_the_selection_in_place) {
    const std::vector<uint32_t> before = keys(100, 100);
    const std::vector<uint32_t> reversed(before.rbegin(), before.rend());
    const anchor::Result r = anchor::reanchor(before, reversed, 155, at(500));
    CHECK_EQ(r.selected_row, 44);
    CHECK_EQ(r.scroll, int64_t{440 - 50});
    // The first row, on screen at the top, goes last: the view stops at the bottom.
    const anchor::Result e = anchor::reanchor(before, reversed, 100, at(0));
    CHECK_EQ(e.selected_row, 99);
    CHECK_EQ(e.scroll, int64_t{900});
    CHECK_EQ(e.selected_row * 10 - e.scroll, int64_t{90});   // on screen, in the last row
}

// The list emptied, then filled again: nothing on screen to keep, and nothing selected
// that is not listed; an entry selected from elsewhere (not in the old rows) is found.
CM_TEST(list_anchor, empty_lists_and_outside_selections) {
    const anchor::Result e = anchor::reanchor(keys(100, 100), {}, 155, at(500));
    CHECK_EQ(e.selected_row, -1);
    CHECK_EQ(e.scroll, int64_t{0});
    const anchor::Result f = anchor::reanchor({}, keys(100, 100), 155, at(0));
    CHECK_EQ(f.selected_row, 55);
    CHECK_EQ(f.scroll, int64_t{0});
    CHECK_EQ(anchor::clamp_scroll(-5, 100, 10, 100), int64_t{0});
    CHECK_EQ(anchor::clamp_scroll(5000, 100, 10, 100), int64_t{900});
    CHECK_EQ(anchor::clamp_scroll(50, 3, 10, 100), int64_t{0});   // shorter than the screen
}

// An index refresh rebuilds the tree, and a node's number may change: the category on
// show is found again by its path, else its nearest ancestor that is still there.
CM_TEST(shell_catalog, the_category_on_show_survives_a_rebuilt_tree) {
    const auto before = sample();
    std::vector<shell::CatalogInput> more = {
        row(1, "packfile", "MODL", "", true, 100),
        row(4, "packfile", "MODL", "", true, 50),
        row(11, "asnd", "", "", false, 10),           // a new group ahead of Models
        row(12, "texture", "", "ATEX", false, 10),
    };
    const auto now = shell::build_catalog(std::move(more), {}, true);
    const int meshes = node_named(*before, "Meshes");
    CHECK_EQ(shell::matching_node(*before, meshes, *now), node_named(*now, "Meshes"));
    CHECK_EQ(shell::matching_node(*before, node_named(*before, "Models"), *now), node_named(*now, "Models"));
    CHECK_EQ(shell::matching_node(*before, 0, *now), 0);
    // Gone from the new tree: its parent Models / Animation is gone too, so Models.
    CHECK_EQ(node_named(*now, "Animations"), -1);
    CHECK_EQ(shell::matching_node(*before, node_named(*before, "Animations"), *now), node_named(*now, "Models"));
    // Nothing of it left: All entries.
    CHECK_EQ(shell::matching_node(*before, node_named(*before, "Maps"), *now), 0);
    CHECK_EQ(shell::matching_node(*before, 999, *now), 0);
}

CM_TEST(shell_catalog, the_rows_on_show_are_the_open_part_of_the_tree) {
    const auto c = sample();
    const int models = node_named(*c, "Models"), animation = node_named(*c, "Animation");
    // Everything closed: All and the top categories.
    std::vector<int> top = shell::visible_nodes(*c, [](int) { return false; });
    for (int n : top) CHECK(c->nodes[n].parent < 0);
    CHECK_EQ(top.front(), 0);
    // Models open: its children follow it, not its grandchildren.
    std::vector<int> open = shell::visible_nodes(*c, [&](int n) { return n == models; });
    CHECK_EQ(open.size(), top.size() + 2);  // Animation and Meshes
    CHECK(std::find(open.begin(), open.end(), animation) != open.end());
    CHECK(std::find(open.begin(), open.end(), node_named(*c, "Animations")) == open.end());
    // A grandchild shows only when every node above it is open.
    std::vector<int> inner = shell::visible_nodes(*c, [&](int n) { return n == animation; });
    CHECK(std::find(inner.begin(), inner.end(), node_named(*c, "Animations")) == inner.end());
    std::vector<int> both = shell::visible_nodes(*c, [&](int n) { return n == animation || n == models; });
    CHECK(std::find(both.begin(), both.end(), node_named(*c, "Animations")) != both.end());
    CHECK(std::is_sorted(both.begin(), both.end()));
    CHECK_EQ(shell::node_by_path(*c, "Models / Animation / Animations"), node_named(*c, "Animations"));
    CHECK_EQ(shell::node_by_path(*c, "Models / Nothing"), -1);
}

// Textures / DDS / 128x128 selected, then Textures closed by its chevron: the selection
// moves to Textures (the list follows it), the arrow keys go on from there, and a
// reload keeps Textures closed (shell_tree_nav.h).
CM_TEST(shell_catalog, closing_the_branch_of_the_selection_selects_the_branch) {
    std::vector<shell::CatalogInput> rows = {
        fact_row(1, "dds", "", "", 128, 128), fact_row(2, "dds", "", "", 128, 128),
        fact_row(3, "dds", "", "", 256, 256), fact_row(4, "png", "", "", 16, 16),
        fact_row(5, "packfile", "MODL", "gsm"),
    };
    const auto c = shell::build_catalog(std::move(rows), {}, true);
    const int textures = node_by(*c, "Textures"), dds = node_by(*c, "Textures / DDS");
    const int size = node_by(*c, "Textures / DDS / 128\u00D7128");
    CHECK(textures > 0 && dds > 0 && size > 0);
    std::vector<bool> open(c->nodes.size(), false);
    open[static_cast<size_t>(textures)] = open[static_cast<size_t>(dds)] = true;
    CHECK(shell::is_within(*c, size, textures));
    CHECK_FALSE(shell::is_within(*c, textures, size));

    // Closing a branch the selection is not in (Models, open) leaves the selection alone.
    std::vector<bool> other = open;
    const int models = node_by(*c, "Models");
    other[static_cast<size_t>(models)] = true;
    shell::TreeStep s = shell::toggle_node(*c, other, models, size);
    CHECK_FALSE(other[static_cast<size_t>(models)]);
    CHECK_EQ(s.toggled, models);
    CHECK_EQ(s.select, -1);
    // Closing Textures by its chevron selects it.
    s = shell::toggle_node(*c, open, textures, size);
    CHECK_FALSE(open[static_cast<size_t>(textures)]);
    CHECK_EQ(s.toggled, textures);
    CHECK_EQ(s.select, textures);
    int selected = s.select;
    const std::vector<int> shown = shell::shown_nodes(*c, open);
    CHECK(std::find(shown.begin(), shown.end(), size) == shown.end());
    CHECK(std::find(shown.begin(), shown.end(), selected) != shown.end());
    // Up goes to the row above Textures (Models), not to All entries; down returns.
    const auto at = std::find(shown.begin(), shown.end(), textures);
    CHECK(at != shown.begin() && at != shown.end());
    const int above = at != shown.begin() && at != shown.end() ? *(at - 1) : -1;
    CHECK_EQ(above, models);
    s = shell::tree_key(*c, open, selected, -1);
    CHECK_EQ(s.select, above);
    selected = s.select;
    s = shell::tree_key(*c, open, selected, 1);
    CHECK_EQ(s.select, textures);
    selected = s.select;
    // A selection left hidden anyway (an older state) moves from its shown ancestor.
    s = shell::tree_key(*c, open, size, -1);
    CHECK_EQ(s.select, above);
    // Right opens Textures again, right again goes to its first child.
    s = shell::tree_key(*c, open, selected, 2);
    CHECK_EQ(s.toggled, textures);
    CHECK_EQ(s.select, -1);
    s = shell::tree_key(*c, open, selected, 2);
    CHECK_EQ(s.select, textures + 1);
    // Left on the size leaf goes to its parent, DDS, and closes nothing.
    s = shell::tree_key(*c, open, size, -2);
    CHECK_EQ(s.select, dds);
    CHECK_EQ(s.toggled, -1);
    CHECK(open[static_cast<size_t>(dds)]);
    // Left on an open node closes it.
    s = shell::tree_key(*c, open, textures, -2);
    CHECK_EQ(s.toggled, textures);
    CHECK_EQ(s.select, -1);

    // A reload keeps Textures closed: what was open, and the ancestors of the selection.
    const auto paths = shell::open_paths(*c, open);
    CHECK(std::find(paths.begin(), paths.end(), "Textures") == paths.end());
    const std::vector<bool> again = shell::initial_expansion(*c, paths, false, textures);
    CHECK_FALSE(again[static_cast<size_t>(textures)]);
    CHECK(again[static_cast<size_t>(dds)]);  // still open inside, as the user left it
    // Had the selection stayed on the hidden size node, the reload would reopen it all.
    const std::vector<bool> reopened = shell::initial_expansion(*c, paths, false, size);
    CHECK(reopened[static_cast<size_t>(textures)]);
    // The first catalogue opens Models and Textures.
    const std::vector<bool> first = shell::initial_expansion(*c, {}, true, 0);
    CHECK(first[static_cast<size_t>(textures)] && first[static_cast<size_t>(models)]);
}
