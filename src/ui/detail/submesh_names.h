/// @file
/// @brief Submesh names as the model viewer shows them: the Submesh combo's items and
///        tooltips, and the info panel's "Submesh names" section.
///
/// The file names some meshes (ModelMeshCPU::meshLabel, "bike  sets m"; shown through
/// shown_mesh_name). The words of such a name are its label, decoded once by
/// castlemist::extract::mesh_label_info -- the rule the name guesses use, never a second
/// copy of it. A label is shown where there is one; the name as stored where every word
/// is generic ('polysurface12', in quotes: the file's own spelling); nothing where the
/// file names no mesh. A label resting on a last word that may be cut short (the
/// cut-word fallback, "mesh lantern" -> "lantern") ends in kTentativeMark, and the
/// tooltip and the info panel say why.
///
/// Callers decode once per model load (populate_lod_controls, submesh_names_text) and
/// keep the strings; nothing here runs per frame. Pure: no window, no global state.

#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace castlemist::ui {

/// One submesh's name, decoded.
struct SubmeshName {
    std::string raw;         ///< The file's name, whole (shown_mesh_name); "" = unnamed.
    std::string label;       ///< Its words (extract::mesh_label_info); "" = no label.
    bool tentative = false;  ///< The label is the cut-word fallback (never set without one).
};

/// Ends a label from the cut-word fallback ("lantern?"). Distinct from the ellipsis
/// (U+2026) that ends a name cut to fit.
inline constexpr wchar_t kTentativeMark = L'?';

/// Most UTF-16 units of the name part of a combo item, mark and quotes included.
inline constexpr size_t kComboNameChars = 32;

/// Most submeshes the info panel lists by name; the rest are counted.
inline constexpr size_t kInfoNameLines = 64;

/// Decodes @p raw (shown_mesh_name of a mesh, or render::submesh_mesh_name).
SubmeshName submesh_name(std::string_view raw);

/// The name part of a combo item, at most @p max_chars units (at least 4 are used):
/// "bike sets", "lantern?", "'polysurface12'", or "" when the file names no mesh. A
/// longer label or name keeps its start and ends in an ellipsis, before the mark or the
/// closing quote.
std::wstring submesh_name_tag(const SubmeshName& n, size_t max_chars = kComboNameChars);

/// One Submesh combo item: the name part, then the renderer's own label (@p base, "mesh 0
/// (mat1, 2080 tris, 3 LODs)", which the UV Map and bake dialogs' "mesh k" refer to):
/// "bike sets - mesh 0 (mat1, 2080 tris, 3 LODs)". Only @p base when the file names no
/// mesh, as before labels.
std::wstring submesh_combo_item(const SubmeshName& n, std::string_view base);

/// The Submesh combo's tooltip while that item is selected: @p base, the label and what
/// it rests on, and the file's name in full.
std::wstring submesh_tooltip(const SubmeshName& n, std::string_view base);

/// The tooltip while "All submeshes" is selected: what the items show and what the mark means.
std::wstring submesh_combo_hint();

/// The info panel's section, one line per submesh in model order ("Submesh k", the
/// texture panel's and the combo's "mesh k"): label and file name. At most @p max_lines
/// submeshes are listed, then a count of the rest. "" when no submesh is named.
std::wstring submesh_names_section(const std::vector<SubmeshName>& names, size_t max_lines = kInfoNameLines);

} // namespace castlemist::ui
