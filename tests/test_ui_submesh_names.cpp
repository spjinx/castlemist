/// @file
/// @brief Submesh names in the model viewer (detail/submesh_names.h): the Submesh combo's
///        items and tooltips and the info panel's section -- the label, the cut-word
///        fallback's mark, a mesh with no label or no name, and names too long to fit.
///
/// The labels come from castlemist::extract::mesh_label_info (its own rules are pinned in
/// test_extract_name_guess.cpp); these tests pin what the UI makes of them.

#include "test_framework.h"

#include "detail/submesh_names.h"

#include <string>
#include <vector>

using namespace castlemist::ui;

namespace {

const char* const kBase = "mesh 0 (mat1, 2080 tris, 3 LODs)";

bool contains(const std::wstring& s, const std::wstring& part) { return s.find(part) != std::wstring::npos; }

SubmeshName named(const std::string& raw, const std::string& label, bool tentative = false) {
    SubmeshName n;
    n.raw = raw;
    n.label = label;
    n.tentative = tentative;
    return n;
}

} // namespace

// The decode is mesh_label_info's: a phrase, the fallback with its flag, no label, no name.
CM_TEST(ui_submesh_names, decodes_with_the_name_guess_rules) {
    SubmeshName n = submesh_name("bike  sets m");
    CHECK_EQ(n.raw, std::string("bike  sets m"));
    CHECK_EQ(n.label, std::string("bike sets"));
    CHECK_FALSE(n.tentative);

    n = submesh_name("mesh lantern");
    CHECK_EQ(n.label, std::string("lantern"));
    CHECK(n.tentative);

    n = submesh_name("polysurface12");
    CHECK_EQ(n.raw, std::string("polysurface12"));
    CHECK(n.label.empty());
    CHECK_FALSE(n.tentative);

    n = submesh_name("");
    CHECK(n.raw.empty());
    CHECK(n.label.empty());

    // The file stores C strings: a NUL ends the name.
    n = submesh_name(std::string_view("rig  shield01\0junk", 18));
    CHECK_EQ(n.raw, std::string("rig  shield01"));
    CHECK_EQ(n.label, std::string("rig shield"));
}

// A label is shown bare, the fallback with its mark, a name without a label in quotes, and
// an unnamed submesh not at all.
CM_TEST(ui_submesh_names, tag_shows_label_mark_quoted_name_or_nothing) {
    CHECK_EQ(submesh_name_tag(named("bike  sets m", "bike sets")), std::wstring(L"bike sets"));
    CHECK_EQ(submesh_name_tag(named("mesh lantern", "lantern", true)), std::wstring(L"lantern?"));
    CHECK_EQ(submesh_name_tag(named("polysurface12", "")), std::wstring(L"'polysurface12'"));
    CHECK_EQ(submesh_name_tag(named("", "")), std::wstring());
    CHECK_EQ(kTentativeMark, L'?');
}

// The combo item puts the name first (the combo is narrow) and keeps the renderer's label,
// which the UV Map and bake dialogs refer to; an unnamed submesh's item is as before.
CM_TEST(ui_submesh_names, combo_item_is_name_then_renderer_label) {
    CHECK_EQ(submesh_combo_item(named("bike  sets m", "bike sets"), kBase),
             std::wstring(L"bike sets - mesh 0 (mat1, 2080 tris, 3 LODs)"));
    CHECK_EQ(submesh_combo_item(named("mesh lantern", "lantern", true), kBase),
             std::wstring(L"lantern? - mesh 0 (mat1, 2080 tris, 3 LODs)"));
    CHECK_EQ(submesh_combo_item(named("polysurface12", ""), kBase),
             std::wstring(L"'polysurface12' - mesh 0 (mat1, 2080 tris, 3 LODs)"));
    CHECK_EQ(submesh_combo_item(named("", ""), kBase), std::wstring(L"mesh 0 (mat1, 2080 tris, 3 LODs)"));
    CHECK_EQ(submesh_combo_item(named("", ""), ""), std::wstring(L"mesh"));
}

// A long label or name is cut to fit with an ellipsis, before the mark or the closing quote,
// so the mark and the quotes survive; the tooltip and the info panel still show it whole.
CM_TEST(ui_submesh_names, long_names_are_cut_to_fit_and_shown_whole_elsewhere) {
    const std::string long_label(60, 'a');
    std::wstring t = submesh_name_tag(named("x", long_label));
    CHECK_EQ(t.size(), kComboNameChars);
    CHECK_EQ(t.back(), L'…');

    t = submesh_name_tag(named("x", long_label, true));
    CHECK_EQ(t.size(), kComboNameChars);
    CHECK_EQ(t.back(), kTentativeMark);
    CHECK_EQ(t[t.size() - 2], L'…');

    const std::string long_raw(200, 'B');  // a name Castlemist made: no label, any length
    t = submesh_name_tag(named(long_raw, ""));
    CHECK_EQ(t.size(), kComboNameChars);
    CHECK_EQ(t.front(), L'\'');
    CHECK_EQ(t.back(), L'\'');
    CHECK_EQ(t[t.size() - 2], L'…');

    // Tiny widths still give a mark or quotes around something.
    CHECK_EQ(submesh_name_tag(named("mesh lantern", "lantern", true), 1).back(), kTentativeMark);
    CHECK_EQ(submesh_name_tag(named(long_raw, ""), 0).size(), size_t(4));

    const std::wstring whole(long_raw.begin(), long_raw.end());
    CHECK(contains(submesh_tooltip(named(long_raw, ""), kBase), L"'" + whole + L"'"));
    CHECK(contains(submesh_names_section({named(long_raw, "")}), L"'" + whole + L"'"));
}

// Control bytes in a name never reach a window; invalid UTF-8 shows as "?".
CM_TEST(ui_submesh_names, unprintable_names_are_made_safe) {
    CHECK_EQ(submesh_name_tag(named(std::string("ab\x01" "c\x7f", 5), "")), std::wstring(L"'ab?c?'"));
    CHECK_EQ(submesh_name_tag(named("\xff\xfe", "")), std::wstring(L"'?'"));
}

// The tooltip: the renderer's label, the label and what it rests on, the file's name whole;
// the mark is explained only on a fallback label.
CM_TEST(ui_submesh_names, tooltip_explains_label_mark_and_raw_name) {
    std::wstring t = submesh_tooltip(named("bike  sets m", "bike sets"), kBase);
    CHECK(contains(t, L"mesh 0 (mat1, 2080 tris, 3 LODs)"));
    CHECK(contains(t, L"Label: bike sets"));
    CHECK(contains(t, L"'bike  sets m' (a space stands for"));
    CHECK_FALSE(contains(t, L"cut short"));

    t = submesh_tooltip(named("mesh lantern", "lantern", true), kBase);
    CHECK(contains(t, L"Label: lantern?"));
    CHECK(contains(t, L"\"?\": its last word"));
    CHECK(contains(t, L"cut short"));
    CHECK(contains(t, L"'mesh lantern'"));

    t = submesh_tooltip(named("polysurface12", ""), kBase);
    CHECK(contains(t, L"No label"));
    CHECK(contains(t, L"'polysurface12'."));  // no space: no note about spaces
    CHECK_FALSE(contains(t, L"a space stands for"));

    t = submesh_tooltip(named("", ""), kBase);
    CHECK(contains(t, L"names no mesh"));

    CHECK(contains(submesh_combo_hint(), L"ending in \"?\""));
}

// The info panel lists every submesh in model order with its label and file name, explains
// the mark when one is shown, counts what it does not list, and says nothing for a model
// that names no mesh.
CM_TEST(ui_submesh_names, info_section_lists_labels_and_names) {
    const std::vector<SubmeshName> names = {named("bike  sets m", "bike sets"), named("", ""),
                                            named("polysurface12", ""), named("mesh lantern", "lantern", true)};
    const std::wstring s = submesh_names_section(names);
    CHECK(contains(s, L"--- Submesh names ---"));
    CHECK(contains(s, L"Submesh 0: bike sets   (file: 'bike  sets m')\r\n"));
    CHECK(contains(s, L"Submesh 1: unnamed\r\n"));
    CHECK(contains(s, L"Submesh 2: no label   (file: 'polysurface12')\r\n"));
    CHECK(contains(s, L"Submesh 3: lantern?   (file: 'mesh lantern')\r\n"));
    CHECK(contains(s, L"\"?\": its last word"));

    CHECK_FALSE(contains(submesh_names_section({named("bike  sets m", "bike sets")}), L"\"?\""));
    CHECK_EQ(submesh_names_section({}), std::wstring());
    CHECK_EQ(submesh_names_section({named("", ""), named("", "")}), std::wstring());

    std::vector<SubmeshName> many(70, named("hair mesh01", "hair"));
    const std::wstring m = submesh_names_section(many, 64);
    CHECK(contains(m, L"Submesh 63: hair"));
    CHECK_FALSE(contains(m, L"Submesh 64:"));
    CHECK(contains(m, L"... and 6 more submeshes"));
}
