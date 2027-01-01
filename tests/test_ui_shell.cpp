/// @file
/// @brief Tests for the browser shell's pure parts in the ui layer: the category
///        catalogue (castlemist/ui/shell_catalog.h), the command table and its routing
///        (shell_commands.h), the viewer registry (shell_viewers.h), and the two seams
///        the shell's list reads the classic list through (mft::row_name_of and the
///        redraw and filter observers), and the lists' anchoring (list_anchor.h).
///
/// No Slint here: the shell's Slint side (src/shell/) only presents what these decide.

#include "test_framework.h"

#include "audio_view_fixture.h"
#include "cinematic_view_fixture.h"
#include "small_archive_fixture.h"

#include "castlemist/ui/list_anchor.h"
#include "castlemist/ui/mft_listview.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_audio.h"
#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/shell_cinematic.h"
#include "castlemist/ui/shell_commands.h"
#include "castlemist/ui/shell_problem.h"
#include "castlemist/ui/shell_controls.h"
#include "castlemist/ui/shell_tree_nav.h"
#include "castlemist/ui/shell_viewers.h"
#include "detail/app_state.h"
#include "detail/tool_worker.h"
#include "castlemist/media/audio_player.h"

#include <iterator>
#include <cstdio>
#include <commctrl.h>
#include <windows.h>

#include <algorithm>
#include <climits>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <regex>
#include <set>
#include <sstream>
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

CM_TEST(shell_catalog, old_indexes_defer_ambiguous_model_categories_until_rebuilt) {
    using K = shell::Kind;
    auto kind = [](int revision, const char* fact) {
        auto c = shell::build_catalog({fact_row(1, "packfile", "MODL", fact)}, {}, true, revision);
        return static_cast<K>(c->kind.front());
    };
    CHECK(kind(4, "axm") == K::Meshes);
    CHECK(kind(4, "gasm") == K::Meshes);
    CHECK(kind(4, "asm") == K::Skeletons);
    CHECK(kind(4, "ax") == K::AnimSets);
    CHECK(kind(4, "xm") == K::MeshMaterials);
    CHECK(kind(5, "axm") == K::AnimSets);
    CHECK(kind(5, "aixm") == K::MeshMaterials);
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

CM_TEST(shell_catalog, models_on_one_skeleton_are_found_by_its_file) {
    auto model = [](uint32_t base, const char* parts, uint32_t rig) {
        auto e = fact_row(base, "packfile", "MODL", parts);
        e.rig_file_id = rig;
        return e;
    };
    const auto c = shell::build_catalog({model(9, "gxm", 101), model(2, "ax", 101), model(3, "gxm", 303), model(5, "gxm", 102),
                                         model(4, "gxm", 101), model(7, "gs", 0)}, {}, true);
    using V = std::vector<uint32_t>;
    // Meshes first, then the file with only animations; without the one asked from.
    CHECK(shell::models_of_rig(*c, {101}, 0) == V({4, 9, 2}));
    CHECK(shell::models_of_rig(*c, {101}, 9) == V({4, 2}));
    CHECK(shell::models_of_rig(*c, {102, 101}, 9) == V({4, 5, 2}));   // a file with two ids
    CHECK(shell::models_of_rig(*c, {999}, 0).empty());
    CHECK(shell::models_of_rig(*c, {}, 0).empty());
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
    CHECK(std::string(shell::kind_note(shell::Kind::FontGlyphs)).find("UNPROVEN") == std::string::npos);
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

CM_TEST(shell_catalog, plain_list_matches_the_general_builder_with_gaps_and_duplicates) {
    for (const auto& bases : std::vector<std::vector<uint32_t>>{{}, {1, 2, 3}, {UINT32_MAX, 7, 1, 7, 0, 2}}) {
        std::vector<shell::CatalogInput> rows;
        for (uint32_t base : bases) rows.push_back(row(base, ""));
        const auto before = shell::build_catalog(std::move(rows), {}, false);
        const auto plain = shell::plain_catalog(bases);
        CHECK_FALSE(plain->indexed);
        CHECK(plain->base_id == before->base_id);
        CHECK(plain->kind == before->kind);
        CHECK(plain->leaf == before->leaf);
        CHECK(plain->label == before->label);
        CHECK(plain->labels == before->labels);
        CHECK(plain->label_rank == before->label_rank);
        CHECK(plain->size == before->size);
        CHECK(plain->leaf_node == before->leaf_node);
        CHECK(plain->leaf_tone == before->leaf_tone);
        CHECK_EQ(plain->nodes.size(), 1u);
        CHECK(plain->nodes[0].leaves == before->nodes[0].leaves);
        CHECK_EQ(plain->nodes[0].count, before->nodes[0].count);
        for (size_t i = 0; i < plain->rows(); ++i) CHECK_EQ(plain->row_of_base.at(plain->base_id[i]), i);
        CHECK(plain->row_of_base.find(4) == plain->row_of_base.end());
        CHECK(plain->row_of_base.find(UINT32_MAX - 1) == plain->row_of_base.end());
    }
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

    // A content folder comes after the guesses, before the unnamed.
    names[c->row_of_base.at(7)] = {"Aardvark", false, "Gw2.Common.Aardvark", true};
    const auto with_folder = bases(*c, shell::sort_rows(*c, shell::SortColumn::Name, true, names));
    CHECK_EQ(with_folder[2], 2u);
    CHECK_EQ(with_folder[3], 7u);
    CHECK_EQ(with_folder[4], 1u);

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
    // A folder name is found through the classic search only, never by its text or its whole
    // name here: every one of them starts with "Gw2.".
    names[c->row_of_base.at(6)] = {"Effect.MTX", false, "Gw2.Common.Effect.MTX", true};
    CHECK(shell::filter_rows(*c, order, 0, "gw2", 0, names).empty());
    CHECK(shell::filter_rows(*c, order, 0, "mtx", 0, names).empty());
    CHECK_EQ(bases(*c, shell::filter_rows(*c, order, 0, "mtx", 0, names, {}, {6})), (std::vector<uint32_t>{6}));
    // A guess comes after every real name, whatever the order, and never pushes one back.
    names[c->row_of_base.at(2)] = {"dragon wing", true, ""};
    names[c->row_of_base.at(9)] = {"Dragon Banner", false, ""};
    CHECK_EQ(bases(*c, shell::filter_rows(*c, order, 0, "dragon", 0, names, {}, {8}, {1, 8})),
             (std::vector<uint32_t>{8, 9, 1, 2}));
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
    CHECK(ids.size() >= 25u);  // File, View (with Theme), and the windows by subject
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

CM_TEST(shell_commands, help_problem_report_shares_the_safe_preview_with_the_cli) {
    const auto* command = shell::command_for_menu_id(1160);
    CHECK(command != nullptr);
    CHECK_EQ(std::string(command->id), "shell.problem-report");
    CHECK_EQ(std::string(command->menu), "Help");
    shell::ReportFiles files{};
    files.dat = L"X:\\NeverShare\\Local.dat";
    files.index = std::filesystem::temp_directory_path() / L"NeverShare" / L"Missing.db";
    const auto report = shell::problem_report(files, 125);
    const auto text = report.preview(L"NeverShare@example.org");
    CHECK(text.find("NeverShare") == text.npos);
    CHECK(text.find("Local.dat") == text.npos);
    CHECK(text.find("Archive: not open") != text.npos);
    CHECK(text.find("Screen scale: 125%") != text.npos);
    CHECK(text.find("What happened: <hidden>") != text.npos);
    CHECK(text.ends_with(report.details));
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

// An option's "(on / off)" title shows its state in the command list.
CM_TEST(shell_commands, option_title_shows_its_state) {
    for (const char* id : {"export.map-sounds", "export.stars-3d", "export.map-everything", "export.far-copies"}) {
        const auto* c = shell::find_command(id);
        CHECK(c != nullptr);
        if (!c) continue;
        const std::string now = shell::command_title_now(c->id, c->title);
        CHECK(now.find("(on / off)") == std::string::npos);
        CHECK((now.find("(now on)") != std::string::npos) != (now.find("(now off)") != std::string::npos));
    }
    CHECK_EQ(shell::command_title_now("file.open", "Open"), std::string("Open"));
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
    // A content pack has a card of its own (shell_content.h).
    f = {};
    f.loaded = true;
    f.kind = ::PreviewKind::Content;
    CHECK_EQ(pick(f), "content");
    CHECK(shell::pick_viewer(f).host == shell::ViewerHost::SlintCard);
    CHECK_EQ(shell::view_kind_of("content", f, false), 65);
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
    // A picture offers PNG first; one the CPU can't decode has only its bytes.
    CHECK_EQ(shell::find_viewer("image.view")->actions.front(), std::string("export.png"));
    CHECK_EQ(shell::find_viewer("image.atlas.view")->actions.front(), std::string("export.png"));
    CHECK_EQ(shell::find_viewer("image")->actions.front(), std::string("export.decompressed"));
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

// The other viewers write a file's name without the list's marker, so a content folder,
// which names no file, must not reach them.
CM_TEST(shell_seams, viewers_skip_a_folder_name) {
    shell::RowName n;
    n.text = "Story";
    n.path = "Gw2.Common.Story";
    CHECK_EQ(shell::viewer_name(n), std::string("Story"));  // an asset path's name is kept
    n.folder = true;
    CHECK(shell::viewer_name(n).empty());
    // None of them reads the row's text past that check.
    for (const char* f : {"shell_audio.cpp", "shell_cinematic.cpp", "shell_portal.cpp", "shell_anim.cpp", "shell_content.cpp"}) {
        std::ifstream in(std::filesystem::path(CM_SOURCE_DIR) / "src" / "shell" / f, std::ios::binary);
        const std::string src((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        CHECK_MSG(src.find("viewer_name_of_file(") != std::string::npos, f);
        CHECK_MSG(src.find("row_name(") == std::string::npos, f);
    }
    {   // The model facts read the row for its guess mark, and take the name through the check.
        std::ifstream in(std::filesystem::path(CM_SOURCE_DIR) / "src" / "shell" / "shell_model_facts.cpp", std::ios::binary);
        const std::string src((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        CHECK(src.find("viewer_name(n)") != std::string::npos);
        CHECK(src.find("n.text") == std::string::npos);
    }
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
        {&castlemist::ui::AppState::hwnd_color_by, C::ColorBy, "Color by"},
        {&castlemist::ui::AppState::hwnd_alpha_cutoff, C::AlphaCutoff, "alpha cutoff slider"},
        {&castlemist::ui::AppState::hwnd_alpha_cutoff_reset, C::AlphaCutoffReset, "Own cutoff"},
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
        {&castlemist::ui::AppState::hwnd_rig_turn, C::RigTurn, "light turn"},
        {&castlemist::ui::AppState::hwnd_rig_height, C::RigHeight, "light height"},
        {&castlemist::ui::AppState::hwnd_rig_reset, C::RigReset, "Game light"},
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

// A model's sound scripts: the two rows that open a file say which.
CM_TEST(shell_inspector, a_models_sound_scripts_can_be_opened) {
    const std::vector<shell::InfoSection> s = shell::parse_info(
        L"--- Sounds ---\r\nSound script: file 24622, 12 sounds\r\n    bark, growl\r\n"
        L"\r\n--- Shared sounds ---\r\nAlso uses the shared script: rootanims, file 24566, 13 sounds\r\n    step\r\n"
        L"\r\n--- Model ---\r\nMaterials: file 9\r\n");
    CHECK_EQ(s.size(), static_cast<size_t>(3));
    if (s.size() != 3) return;
    CHECK(s[0].title == L"Sounds" && s[1].title == L"Shared sounds");
    CHECK_EQ(s[0].rows.size(), static_cast<size_t>(2));
    CHECK_EQ(s[0].rows[0].file, 24622u);
    CHECK_EQ(s[0].rows[1].file, 0u);
    CHECK_EQ(s[1].rows[0].file, 24566u);
    CHECK(s[1].rows[0].key == L"Also uses the shared script");
    CHECK_EQ(s[2].rows[0].file, 0u);   // only the sound script rows open something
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
        L"Map 12345 (mapc/area).\r\n\r\nOpen it with World > Map Window\r\n\r\nworld_summary:\r\n"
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

// Other words are another list, shown from its top; the same words, or none, keep the view.
CM_TEST(list_anchor, a_new_search_starts_at_the_top) {
    CHECK(anchor::new_search("", "123745"));
    CHECK(anchor::new_search("1237", "123745"));
    CHECK_FALSE(anchor::new_search("123745", "123745"));   // a sort, a filter, names that came
    CHECK_FALSE(anchor::new_search("123745", ""));
    CHECK_FALSE(anchor::new_search("", ""));
}

CM_TEST(shell_bridge, a_filter_chip_does_not_say_its_label_twice) {
    CHECK_EQ(shell::filter_chip_value("Era", "Era: all"), std::string("all"));
    CHECK_EQ(shell::filter_chip_value("Seen", "Seen: baseline only"), std::string("baseline only"));
    CHECK_EQ(shell::filter_chip_value("Era", "~ Heart of Thorns era"), std::string("~ Heart of Thorns era"));
    CHECK_EQ(shell::filter_chip_value("Content", "(any content)"), std::string("(any content)"));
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

// ------------------------------------------------- the shell's chrome and entries --

CM_TEST(shell_viewers, the_movie_view_gets_the_media_bar) {
    shell::EntryFacts f;
    f.loaded = true;
    f.kind = ::PreviewKind::Cinematic;
    f.cinematic_doc = 0;  // the Movie action: the timeline steps aside
    f.video_open = true;
    CHECK_EQ(std::string(shell::pick_viewer(f).id), std::string("cinematic"));
    CHECK_EQ(shell::view_kind_of("cinematic", f, true), 4);   // play, pause, seek
    CHECK_EQ(shell::view_kind_of("cinematic", f, false), 4);
    f.video_open = false;  // no Bink runtime: the classic text, no bar to drive nothing
    CHECK_EQ(shell::view_kind_of("cinematic", f, true), 0);
    // The rest as they were.
    CHECK_EQ(shell::view_kind_of("video.bink", f, true), 4);
    CHECK_EQ(shell::view_kind_of("audio", f, true), 3);
    CHECK_EQ(shell::view_kind_of("cinematic.timeline.movie", f, true), 42);
    CHECK_EQ(shell::view_kind_of("cinematic.timeline", f, true), 42);
    CHECK_EQ(shell::view_kind_of("anim.clips", f, true), 6);
    CHECK_EQ(shell::view_kind_of("anim.clips", f, false), 0);
    CHECK_EQ(shell::view_kind_of("model.game11", f, true), 1);
    CHECK_EQ(shell::view_kind_of("text", f, true), 0);
}

CM_TEST(shell_viewers, a_cards_number_belongs_to_one_viewer) {
    // Two viewers with one number would both be drawn (ui/shell.slint asks by number).
    std::map<int, std::string> owner;
    for (const auto& v : shell::viewers()) {
        const std::string id = v.id;
        const int kind = shell::view_kind_of(id, shell::EntryFacts{}, true);
        if (kind < 40) continue;
        // One card may serve a family of views: the cinematics, and the fonts' table and outlines.
        const std::string name = id.rfind("cinematic.timeline", 0) == 0 ? "cinematic.timeline"
                                 : id.rfind("font.", 0) == 0            ? "font"
                                                                        : id;
        const auto [it, fresh] = owner.emplace(kind, name);
        (void)fresh;
        CHECK_EQ(it->second, name);
    }
}

namespace {

std::string shell_source(const char* relative) {
    std::ifstream in(std::filesystem::path(CM_SOURCE_DIR) / relative, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

/// The body of the function whose definition starts with @p head, braces matched.
std::string body_of(const std::string& src, const std::string& head) {
    const size_t at = src.find(head);
    if (at == std::string::npos) return {};
    const size_t open = src.find('{', at);
    if (open == std::string::npos) return {};
    int depth = 0;
    for (size_t i = open; i < src.size(); ++i) {
        if (src[i] == '{') ++depth;
        else if (src[i] == '}' && --depth == 0) return src.substr(open, i - open + 1);
    }
    return {};
}

} // namespace

// Replacing the archive (clear_entry) or opening another entry closes every viewer an
// entry was fed to: a sound-script clip, a voice line or a load still in flight does
// not outlive the entry it was for.
CM_TEST(shell_app, every_viewer_fed_an_entry_is_closed_with_it) {
    const std::string src = shell_source("src/shell/shell_app.cpp");
    CHECK(!src.empty());
    const std::string applied = body_of(src, "void App::on_entry_applied(");
    const std::string close = body_of(src, "void App::close_viewers(");
    CHECK(!applied.empty());
    CHECK(!close.empty());
    const std::regex fed(R"(if \((\w+)(?: && \w+)?\) \1->entry_applied\()");
    int viewers = 0;
    for (std::sregex_iterator it(applied.begin(), applied.end(), fed), end; it != end; ++it) {
        const std::string m = (*it)[1].str();
        ++viewers;
        CHECK_MSG(close.find("if (" + m + ") " + m + "->entry_opened();") != std::string::npos,
                  "close_viewers does not close " + m);
    }
    // anim, pane_viewers, audio, anim_docs, portal, content, content_tree, cinematic, composite, model_collision,
    // web, fonts, material, tables
    CHECK(viewers >= 14);
    // Closing them stops no sound of its own: these events are drained after a loose
    // file may have been applied, whose clip a stop or unload here would take (the
    // classic side stopped the old clip at the selection or the install).
    for (const char* call : {"stop_audio(", "snd::stop(", "snd::unload(", "stop_classic_audio("}) {
        CHECK_MSG(close.find(call) == std::string::npos, std::string("close_viewers calls ") + call);
    }
    CHECK(body_of(src, "void App::clear_entry(").find("close_viewers();") != std::string::npos);
    CHECK(body_of(src, "void App::on_entry_opened(").find("close_viewers();") != std::string::npos);
}

namespace {

/// Points g_app at a fresh AppState (no windows: every HWND is null) for one test and
/// puts the null back after it, as the other tests expect.
struct ClassicApp {
    std::unique_ptr<castlemist::ui::AppState> state = std::make_unique<castlemist::ui::AppState>();
    ClassicApp() { castlemist::ui::bind_app_state(state.get()); }
    ~ClassicApp() {
        castlemist::snd::unload();
        castlemist::ui::bind_app_state(nullptr);
    }
    castlemist::ui::AppState& operator*() const { return *state; }
    castlemist::ui::AppState* operator->() const { return state.get(); }
};

/// The model toolbar's buttons in a hidden window that counts the commands it gets.
struct ModelButtons {
    static inline int commands = 0;
    HWND parent = nullptr;
    explicit ModelButtons(castlemist::ui::AppState& a) {
        commands = 0;
        parent = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 200, 50, nullptr, nullptr, nullptr, nullptr);
        SetWindowLongPtrW(parent, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(static_cast<WNDPROC>(proc)));
        a.hwnd_mode_full = button(BS_PUSHBUTTON);
        a.hwnd_mode_shader = button(BS_PUSHBUTTON);
        a.hwnd_mode_gw2bgfx = button(BS_AUTOCHECKBOX);
        a.hwnd_gizmo_grid = button(BS_AUTOCHECKBOX);
        a.hwnd_skel_toggle = button(BS_AUTOCHECKBOX);
    }
    ~ModelButtons() { DestroyWindow(parent); }
    HWND button(DWORD style) const {
        return CreateWindowExW(0, L"BUTTON", L"", WS_CHILD | WS_VISIBLE | style, 0, 0, 20, 20, parent, nullptr, nullptr, nullptr);
    }
    static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
        if (m == WM_COMMAND) ++commands;
        return DefWindowProcW(h, m, w, l);
    }
};

} // namespace

CM_TEST(shell_controls, a_click_on_the_display_mode_that_is_on_does_nothing) {
    using C = shell::Control;
    ClassicApp app;
    const ModelButtons buttons(*app);
    app->model_mode = castlemist::render::RenderMode::Full;
    shell::control_click(C::ModeFull);
    CHECK_EQ(ModelButtons::commands, 0);
    shell::control_click(C::ModeShader);
    CHECK_EQ(ModelButtons::commands, 1);
    shell::control_click(C::ModeGame);
    CHECK_EQ(ModelButtons::commands, 2);
    CHECK(shell::control_state(C::ModeGame, false).checked);
    app->bgfx_view_active = true;
    shell::control_click(C::ModeGame);   // stays on
    CHECK_EQ(ModelButtons::commands, 2);
    CHECK(shell::control_state(C::ModeGame, false).checked);
    shell::control_click(C::ModeFull);   // the way out
    CHECK_EQ(ModelButtons::commands, 3);
}

CM_TEST(shell_controls, grid_and_skeleton_are_off_in_game_view_and_come_back) {
    using C = shell::Control;
    ClassicApp app;
    const ModelButtons buttons(*app);
    for (const C c : {C::Grid, C::Skeleton}) {
        app->bgfx_view_active = false;
        shell::control_click(c);
        CHECK(shell::control_state(c, false).checked);
        app->bgfx_view_active = true;
        CHECK_FALSE(shell::control_state(c, false).checked);
        CHECK_FALSE(shell::control_state(c, false).enabled);
        const int before = ModelButtons::commands;
        shell::control_click(c);
        CHECK_EQ(ModelButtons::commands, before);
        app->bgfx_view_active = false;
        CHECK(shell::control_state(c, false).checked);
        CHECK(shell::control_state(c, false).enabled);
    }
}

namespace {

/// MPEG-1 Layer III frames (128 kbit/s, 44.1 kHz, stereo) of silence, 1152 samples a
/// frame: a clip the player decodes, @p frames long.
std::vector<uint8_t> silent_mp3(size_t frames) {
    std::vector<uint8_t> out;
    for (size_t i = 0; i < frames; ++i) {
        const uint8_t hdr[4] = {0xFF, 0xFB, 0x90, 0x00};
        out.insert(out.end(), hdr, hdr + 4);
        out.insert(out.end(), 413, uint8_t(0));
    }
    return out;
}

/// An entry holding one playable sound of @p frames MP3 frames.
ExtractedEntry audio_entry(size_t frames) {
    ExtractedEntry e;
    e.kind = PreviewKind::Audio;
    AudioClipCPU c;
    c.codec = "MP3";
    c.data = silent_mp3(frames);
    e.audio_clips.push_back(std::move(c));
    return e;
}

/// Points the shell's event sink at @p sink for one scope, and back at nothing after it,
/// a failed CHECK included.
struct ScopedEventSink {
    explicit ScopedEventSink(std::function<void(const shell::Event&)> sink) { shell::set_event_sink(std::move(sink)); }
    ~ScopedEventSink() { shell::set_event_sink({}); }
    ScopedEventSink(const ScopedEventSink&) = delete;
    ScopedEventSink& operator=(const ScopedEventSink&) = delete;
};

/// The seconds @p frames silent MP3 frames decode to.
double clip_seconds(size_t frames) {
    const std::vector<uint8_t> mp3 = silent_mp3(frames);
    castlemist::snd::Pcm pcm;
    return castlemist::snd::decode(mp3.data(), mp3.size(), pcm) ? pcm.seconds() : 0.0;
}

/// The UI thread's queue, in place of Slint's: what a session's worker posts waits
/// here until run() delivers it, in the order a test chooses.
struct PostedQueue {
    std::vector<std::function<void()>> jobs;
    std::function<void(std::function<void()>)> poster() {
        return [this](std::function<void()> fn) { jobs.push_back(std::move(fn)); };
    }
    void run() {
        auto batch = std::move(jobs);
        jobs.clear();
        for (auto& fn : batch) fn();
    }
};

/// A sound script whose every file is a sound of 20 silent MP3 frames.
struct ScriptSource final : shell::AudioSource {
    std::vector<uint8_t> read_file(uint32_t) override { return audio_fixture::asnd(silent_mp3(20), 0.52f); }
    std::vector<uint8_t> files_present(const std::vector<uint32_t>& ids) override {
        return std::vector<uint8_t>(ids.size(), 1);
    }
    std::vector<shell::BankLine> bank_lines(const std::vector<uint8_t>&) override { return {}; }
};

/// A scene whose every voice is 20 silent MP3 frames.
struct VoiceSource final : shell::CineSource {
    castlemist::extract::CinematicLookup lookup(const std::vector<uint32_t>&, const std::vector<uint32_t>&) override {
        return {};
    }
    std::vector<uint8_t> voice_audio(uint32_t, std::string& codec, std::string&) override {
        codec = "MP3";
        return silent_mp3(20);
    }
};

/// The audio viewer over a sound script, with the production player (snd) behind it.
struct ScriptViewer {
    PostedQueue posted;
    std::unique_ptr<shell::AudioSession> session;
    ScriptViewer() {
        auto env = shell::audio_session_env("");
        env.open = [] { return std::make_unique<ScriptSource>(); };
        env.tpl = [] { return std::make_shared<const nlohmann::json>(audio_fixture::scriptTemplate()); };
        env.post = posted.poster();
        session = std::make_unique<shell::AudioSession>(std::move(env));
        session->open_script(1, std::make_shared<const std::vector<uint8_t>>(audio_fixture::sample_script()));
        deliver();
    }
    ~ScriptViewer() { session.reset(); }
    /// Asks for a sound; its decode is done and posted, not yet delivered, on return.
    void ask() {
        session->play_file(101, "old");
        session->drain();
    }
    void deliver() {
        session->drain();
        posted.run();
    }
    /// As the shell's deferred cleanup: the viewer's own close().
    void close() { session->close(); }
};

/// The cinematic viewer over a scene, with the production player (snd) behind it.
struct VoiceViewer {
    PostedQueue posted;
    std::unique_ptr<shell::CinematicSession> session;
    VoiceViewer() {
        auto env = shell::cinematic_session_env("", 0);
        env.open = [] { return std::make_unique<VoiceSource>(); };
        env.post = posted.poster();
        session = std::make_unique<shell::CinematicSession>(std::move(env));
        session->open(1, std::make_shared<const std::vector<uint8_t>>(castlemist::test::cine::scene(36, false)));
        deliver();
    }
    void ask() {
        session->play_voice(4567, "old");
        session->drain();
    }
    void deliver() {
        session->drain();
        posted.run();
    }
    void close() { session->close(); }
};

/// Opens a loose MP3 of @p frames silent frames through open_loose_file_path; true when
/// it was applied (EntryApplied raised) with its sound's details shown.
bool open_loose_mp3(castlemist::ui::AppState& app, size_t frames) {
    const std::filesystem::path path = std::filesystem::temp_directory_path() / "cm_test_shell_replaced_clip.mp3";
    {
        const std::vector<uint8_t> data = silent_mp3(frames);
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    }
    bool applied = false;
    {
        ScopedEventSink sink([&](const shell::Event& e) {
            if (e.kind == shell::EventKind::EntryApplied) applied = true;
        });
        if (!castlemist::ui::open_loose_file_path(nullptr, path.wstring().c_str())) return false;
    }
    std::error_code ec;
    std::filesystem::remove(path, ec);
    return applied && app.audio_sel_info.ok;
}

/// Installs an empty archive through the real install_loaded_dat (embedded: no list
/// to open a first row in).
void install_empty_archive(castlemist::ui::AppState& app) {
    app.embedded = true;
    castlemist::ui::install_loaded_dat(nullptr, Gw2Dat{}, L"synthetic.dat");
}

} // namespace

// A tool keeps its archive open for the next job. The user opens the archive again after an
// update: the same path, and from then on its jobs read the new tables.
CM_TEST(shell_app, a_tool_opens_the_archive_again_after_the_user_did) {
    ClassicApp app;
    const small_archive::File file("tool_archive");
    const std::vector<small_archive::Bytes> files(3, small_archive::Bytes(100, 7));
    file.write(small_archive::archive(files, 1000), 60);
    castlemist::ui::ToolWorker worker;
    const auto first_id = [&] {
        std::promise<uint32_t> told;
        worker.post(0, file.name(), [&](Gw2Dat* dat) -> castlemist::ui::ToolWorker::Done {
            told.set_value(dat && !dat->mft_file_id_data_list.empty() ? dat->mft_file_id_data_list.front().file_id : 0);
            return {};
        });
        return told.get_future().get();
    };
    CHECK_EQ(first_id(), 1000u);
    file.write(small_archive::archive(files, 2000), 30);
    CHECK_EQ(first_id(), 1000u);   // the window still shows the old one
    install_empty_archive(*app);
    CHECK_EQ(first_id(), 2000u);
}

// The shell drains its events after the classic side raised them: an archive row's
// selection stops the shown sound itself, at once, so a loose audio file applied before
// the shell handles that row's EntryOpened keeps its clip's details (and its clip).
CM_TEST(shell_app, a_deferred_entry_opened_leaves_a_newer_loose_sound_alone) {
    ClassicApp app;
    std::vector<shell::Event> queued;  // the shell's queue, not yet drained
    std::optional<ScopedEventSink> sink;
    sink.emplace([&](const shell::Event& e) { queued.push_back(e); });

    // A sound of the old entry is loaded; selecting archive row 7 stops it now.
    app->set_current_entry(audio_entry(20));
    castlemist::snd::play(app->current_entry().audio_clips[0].data.data(),
                          app->current_entry().audio_clips[0].data.size());
    castlemist::ui::update_audio_info(0);
    CHECK(app->audio_sel_info.ok);
    castlemist::ui::announce_entry_opened(7);
    CHECK_FALSE(app->audio_sel_info.ok);
    CHECK_NEAR(castlemist::snd::duration_seconds(), 0.0, 1e-9);
    CHECK_EQ(queued.size(), size_t{1});

    // Before the shell drains it, a loose audio file is opened (open_loose_file_path:
    // the entry applied, its sound's details shown, then its path named).
    castlemist::ui::apply_extracted_entry(UINT32_MAX, audio_entry(40));
    app->set_loose({LR"(C:\sounds\loose.mp3)", 1234});
    const castlemist::snd::ClipInfo loose = app->audio_sel_info;
    CHECK(loose.ok);

    // The shell drains row 7's EntryOpened only now. Its handler (shell::App, not linked
    // into this test) closes the shell's viewers and calls nothing that stops this sound:
    // what this pins is that the stop already happened, at the selection.
    for (const shell::Event& e : queued) CHECK(e.kind == shell::EventKind::EntryOpened && e.mft_index == 7);
    queued.clear();
    sink.reset();
    CHECK(app->audio_sel_info.ok);
    CHECK_NEAR(app->audio_sel_info.seconds, loose.seconds, 1e-9);
    // And the loose sound plays when asked: its seek loads it, not row 7's leftovers.
    castlemist::ui::audio_seek_to(0.0);
    CHECK_NEAR(castlemist::snd::duration_seconds(), loose.seconds, 1e-6);
}

// A sound played, then its entry replaced (another archive row, another archive):
// scrubbing the new entry's sound before pressing Play loads that sound, not the old one.
CM_TEST(shell_app, a_scrub_before_play_loads_the_replacing_entrys_sound) {
    ClassicApp app;
    app->set_current_entry(audio_entry(20));
    const auto& a = app->current_entry().audio_clips[0].data;
    castlemist::snd::play(a.data(), a.size());
    const double a_seconds = castlemist::snd::duration_seconds();
    CHECK(a_seconds > 0);

    // The transport's Stop keeps the clip: a scrub resumes the same sound.
    castlemist::snd::stop();
    castlemist::ui::audio_seek_to(a_seconds / 2);
    CHECK_NEAR(castlemist::snd::duration_seconds(), a_seconds, 1e-9);

    // The entry is replaced (apply_extracted_entry and install_loaded_dat stop the
    // audio this way); the new entry's sound is twice as long.
    castlemist::ui::stop_audio();
    CHECK_NEAR(castlemist::snd::duration_seconds(), 0.0, 1e-9);
    CHECK_FALSE(castlemist::snd::seek(0.1));
    app->set_current_entry(audio_entry(40));
    castlemist::ui::audio_seek_to(0.1);
    const double b_seconds = castlemist::snd::duration_seconds();
    CHECK(b_seconds > a_seconds * 1.5);
}

// The viewers' sounds and the classic pane share one player. A viewer's sound asked for
// before its entry was replaced (a selection, a loose file, another archive) and posted
// back after it is not started: the shell drains the replacement's events, and so closes
// that viewer, only later. Three orders of the queue, the old and new clips' durations
// told apart.
CM_TEST(shell_app, a_viewer_sound_delivered_before_the_replacement_gives_way_to_it) {
    const double old_seconds = clip_seconds(20);
    const double new_seconds = clip_seconds(40);
    CHECK(old_seconds > 0);
    CHECK(new_seconds > old_seconds * 1.5);
    for (int voice = 0; voice < 2; ++voice) {
        ClassicApp app;
        ScriptViewer script;
        VoiceViewer cine;
        if (voice) cine.ask(); else script.ask();
        if (voice) cine.deliver(); else script.deliver();
        CHECK_NEAR(castlemist::snd::duration_seconds(), old_seconds, 1e-6);  // the old clip is in the player
        CHECK(open_loose_mp3(*app, 40));
        CHECK_NEAR(app->audio_sel_info.seconds, new_seconds, 1e-6);
        CHECK_NEAR(castlemist::snd::duration_seconds(), 0.0, 1e-9);
        if (voice) cine.close(); else script.close();
        CHECK_NEAR(castlemist::snd::duration_seconds(), 0.0, 1e-9);
        CHECK(castlemist::ui::audio_seek_to(0.1));
        CHECK_NEAR(castlemist::snd::duration_seconds(), new_seconds, 1e-6);
    }
}

CM_TEST(shell_app, a_script_sound_delivered_after_a_loose_file_is_not_started) {
    const double old_seconds = clip_seconds(20);
    const double new_seconds = clip_seconds(40);
    ClassicApp app;
    ScriptViewer script;
    script.ask();
    CHECK_EQ(script.posted.jobs.size(), size_t{1});  // decoded, not yet delivered
    CHECK(open_loose_mp3(*app, 40));
    CHECK_NEAR(app->audio_sel_info.seconds, new_seconds, 1e-6);
    script.deliver();
    // Without the check the old clip would be in the player now, at old_seconds.
    CHECK(std::abs(castlemist::snd::duration_seconds() - old_seconds) > 1e-3);
    CHECK_NEAR(castlemist::snd::duration_seconds(), 0.0, 1e-9);
    CHECK_FALSE(script.session->state().playback.loading);  // settled, not left waiting
    CHECK_FALSE(script.session->state().playback.ready);
    script.close();
    CHECK_NEAR(castlemist::snd::duration_seconds(), 0.0, 1e-9);
    CHECK(castlemist::ui::audio_seek_to(0.1));
    CHECK_NEAR(castlemist::snd::duration_seconds(), new_seconds, 1e-6);
}

CM_TEST(shell_app, a_voice_delivered_after_an_archive_and_a_loose_file_is_not_started) {
    const double old_seconds = clip_seconds(20);
    const double new_seconds = clip_seconds(40);
    ClassicApp app;
    VoiceViewer cine;
    cine.ask();
    CHECK_EQ(cine.posted.jobs.size(), size_t{1});
    install_empty_archive(*app);
    CHECK(open_loose_mp3(*app, 40));
    CHECK_NEAR(app->audio_sel_info.seconds, new_seconds, 1e-6);
    cine.deliver();
    CHECK(std::abs(castlemist::snd::duration_seconds() - old_seconds) > 1e-3);
    CHECK_NEAR(castlemist::snd::duration_seconds(), 0.0, 1e-9);
    CHECK_FALSE(cine.session->state().playback.loading);
    CHECK_FALSE(cine.session->state().playback.ready);
    cine.close();
    CHECK_NEAR(castlemist::snd::duration_seconds(), 0.0, 1e-9);
    CHECK(castlemist::ui::audio_seek_to(0.1));
    CHECK_NEAR(castlemist::snd::duration_seconds(), new_seconds, 1e-6);
}

// Each boundary on its own: a selection, an install. The sound asked for before it is not
// started; the entry applied after it plays its own.
CM_TEST(shell_app, a_viewer_sound_delivered_after_a_selection_or_an_install_is_not_started) {
    const double new_seconds = clip_seconds(40);
    for (int install = 0; install < 2; ++install) {
        ClassicApp app;
        ScriptViewer script;
        VoiceViewer cine;
        script.ask();
        cine.ask();
        if (install) install_empty_archive(*app);
        else castlemist::ui::announce_entry_opened(7);
        script.deliver();
        CHECK_NEAR(castlemist::snd::duration_seconds(), 0.0, 1e-9);
        cine.deliver();
        CHECK_NEAR(castlemist::snd::duration_seconds(), 0.0, 1e-9);
        castlemist::ui::apply_extracted_entry(7, audio_entry(40));
        CHECK(castlemist::ui::audio_seek_to(0.1));
        CHECK_NEAR(castlemist::snd::duration_seconds(), new_seconds, 1e-6);
    }
}

// Pausing, scrubbing and resuming a viewer's sound replace nothing: the playback
// generation stays, and the clip with it. Only the entry's replacement moves it on.
CM_TEST(shell_app, a_paused_viewer_sound_keeps_its_playback_generation) {
    const double old_seconds = clip_seconds(20);
    ClassicApp app;
    ScriptViewer script;
    script.ask();
    script.deliver();
    CHECK_NEAR(castlemist::snd::duration_seconds(), old_seconds, 1e-6);
    const uint64_t before = castlemist::snd::playback_generation();
    script.session->toggle_pause(nullptr);
    script.session->seek(0.2);
    script.session->toggle_pause(nullptr);
    castlemist::snd::stop();  // the classic transport's Stop
    CHECK_EQ(castlemist::snd::playback_generation(), before);
    CHECK_NEAR(castlemist::snd::duration_seconds(), old_seconds, 1e-6);
    castlemist::ui::stop_audio();
    CHECK_EQ(castlemist::snd::playback_generation(), before + 1);
}

// Bink reads the movie out of cinp_video_bytes until vid::close() returns: the player
// closes before that buffer is freed.
CM_TEST(shell_app, the_movie_buffer_outlives_the_player) {
    const std::string body = body_of(shell_source("src/ui/video_ui.cpp"), "void stop_video() {");
    const size_t close = body.find("castlemist::vid::close();");
    const size_t clear = body.find("cinp_video_bytes.clear();");
    CHECK(close != std::string::npos);
    CHECK(clear != std::string::npos);
    CHECK(close < clear);
}

// A loose file drops the archive extraction in flight before it is applied, so the older
// result cannot replace it.
CM_TEST(shell_app, a_loose_file_supersedes_the_extraction_in_flight) {
    const std::string body = body_of(shell_source("src/ui/file_ops.cpp"), "bool open_loose_file_path(");
    const size_t invalidate = body.find("preview_request.invalidate();");
    const size_t cancel = body.find("cancel_preview_extract();");
    const size_t apply = body.find("apply_extracted_entry(");
    CHECK(invalidate != std::string::npos);
    CHECK(cancel != std::string::npos);
    CHECK(apply != std::string::npos);
    CHECK(invalidate < cancel);  // cancel() names the new generation as the one wanted
    CHECK(cancel < apply);
}

// Showing an animation's host re-applies the entry, which forgets a loose file: the
// file gets its path and size back after each host, and installing another archive
// then forgets both, so a names refresh cannot bring the old file's details back.
CM_TEST(shell_app, a_loose_animation_stays_loose_across_hosts_until_an_archive_replaces_it) {
    ClassicApp app;
    app->set_loose({LR"(C:\anims\walk.cmaa)", 4096});  // open_loose_file_path
    for (int host = 0; host < 2; ++host) {
        const bool restored = app->keep_loose_across([&] {
            // As anim_show_host: the host re-applied, which forgets the loose file.
            castlemist::ui::apply_extracted_entry(UINT32_MAX, audio_entry(1));
            CHECK(shell::loose_file_path().empty());
        });
        CHECK(restored);
        CHECK(shell::loose_file_path() == LR"(C:\anims\walk.cmaa)");
        CHECK_EQ(app->loose_bytes, uint64_t{4096});
    }
    app->has_loaded_entry = true;
    install_empty_archive(*app);
    CHECK(shell::loose_file_path().empty());
    CHECK_EQ(app->loose_bytes, uint64_t{0});
    CHECK_FALSE(app->has_loaded_entry);
    // An archive row's host has no loose file to bring back.
    CHECK_FALSE(app->keep_loose_across([] {}));
    CHECK(shell::loose_file_path().empty());
}

// The portal's content XML goes with its entry: the text slot is cleared (which moves
// the text worker's generation on) and the shared bytes are let go.
CM_TEST(shell_app, the_portal_xml_goes_with_its_entry) {
    const std::string src = shell_source("src/shell/shell_portal.cpp");
    CHECK(body_of(src, "void PortalViewer::entry_opened(").find("drop_xml();") != std::string::npos);
    const std::string drop = body_of(src, "void PortalViewer::drop_xml(");
    CHECK(drop.find("texts().clear(xml_slot_)") != std::string::npos);
    CHECK(drop.find("xml_bytes_.reset();") != std::string::npos);
    CHECK(drop.find("xml_objects_.reset();") != std::string::npos);
    CHECK(drop.find("xml_on_ = false;") != std::string::npos);
}

// A loose file opened after an archive entry does not carry that entry's category note.
CM_TEST(shell_app, a_loose_file_drops_the_archive_entrys_note) {
    const std::string applied = body_of(shell_source("src/shell/shell_app.cpp"), "void App::on_entry_applied(");
    const size_t clear = applied.find("if (base == 0) kind_note.clear();");
    const size_t viewer = applied.find("refresh_viewer();");
    CHECK(clear != std::string::npos);
    CHECK(viewer != std::string::npos);
    CHECK(clear < viewer);
}

// Every category, and every group above it, has a drawing of its own, and the shell's list
// (category_icons.slint) has them in the catalogue's order.
CM_TEST(shell_catalog, every_category_has_its_own_icon) {
    const std::vector<const char*> names = shell::category_icons();
    const size_t size_icon = names.size() - 1;
    CHECK_EQ(std::string(names[shell::category_icon("All entries")]), std::string("all"));
    CHECK_EQ(size_t{shell::category_icon("Textures / DDS / 512x512")}, size_icon);
    std::map<uint8_t, std::string> used;
    for (int k = 0; k < static_cast<int>(shell::Kind::Count); ++k) {
        const std::string whole = shell::kind_path(static_cast<shell::Kind>(k));
        for (size_t end = whole.find(" / ");; end = whole.find(" / ", end + 3)) {
            const std::string path = whole.substr(0, end);
            const uint8_t icon = shell::category_icon(path);
            if (icon == size_icon) std::printf("  no icon: %s\n", path.c_str());
            CHECK(icon != size_icon);
            CHECK(used.emplace(icon, path).first->second == path);
            if (end == std::string::npos) break;
        }
    }
    for (size_t i = 1; i < size_icon; ++i) {
        if (!used.count(static_cast<uint8_t>(i))) std::printf("  no category uses: %s\n", names[i]);
    }
    // And "All entries", the size icon, and the three branches that hold no files of their own.
    CHECK_EQ(used.size() + 5, names.size());
    for (const char* path : {"Favorites", "Materials", "Shaders / In the game program"}) {
        CHECK(shell::category_icon(path) != size_icon);
        CHECK(!used.count(shell::category_icon(path)));
    }

    // The tree's nodes carry them.
    const auto c = sample();
    for (const shell::Node& node : c->nodes) {
        std::string path = node.label;
        for (int p = node.parent; p >= 0; p = c->nodes[static_cast<size_t>(p)].parent)
            path = c->nodes[static_cast<size_t>(p)].label + " / " + path;
        CHECK_EQ(std::string(names[node.icon]), std::string(names[shell::category_icon(path)]));
    }
    CHECK_EQ(std::string(names[c->nodes[static_cast<size_t>(node_by(*c, "Maps / Model collision (hvkC)"))].icon]), std::string("collision"));

    const std::string dir = CM_SHELL_UI_DIR;
    auto read = [](const std::string& path) {
        std::ifstream in(path, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    };
    const std::string list = read(dir + "/category_icons.slint");
    size_t at = 0, listed = 0;
    for (size_t k = list.find("@image-url("); k != std::string::npos; k = list.find("@image-url(", k + 1)) ++listed;
    CHECK_EQ(listed, names.size());
    std::set<std::string> drawings;
    for (const char* name : names) {
        at = list.find("@image-url(\"icons/" + std::string(name) + ".svg\")", at);
        if (at == std::string::npos) std::printf("  not in order: %s\n", name);
        CHECK(at != std::string::npos);
        if (at == std::string::npos) return;
        ++at;
        const std::string svg = read(dir + "/icons/" + name + ".svg");
        CHECK(svg.find("<svg") == 0);
        CHECK(drawings.insert(svg).second);   // no two alike
    }
}
