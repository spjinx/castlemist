/// @file
/// @brief Submesh names in the model viewer (detail/submesh_names.h), and the info
///        panel's section for the model on show.

#include "detail/submesh_names.h"

#include "detail/app_state.h"

#include "castlemist/core/text.h"
#include "castlemist/extract/name_guess.h"

#include <algorithm>
#include <memory>

namespace castlemist::ui {

namespace {

// Longest file name a tooltip or the info panel shows; the file stores at most 256 bytes.
constexpr size_t kFullNameChars = 260;

// The name as stored, safe to show: control bytes become '?' (the reason text's
// quote_raw does the same), and invalid UTF-8 shows as "?".
std::wstring shown_raw(const std::string& raw, size_t max_chars) {
    std::string s = raw;
    for (char& c : s)
        if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F) c = '?';
    return castlemist::core::utf8_label(s, max_chars, L"?");
}

std::wstring quoted_raw(const std::string& raw, size_t max_chars) {
    return L"'" + shown_raw(raw, max_chars) + L"'";
}

std::wstring label_text(const SubmeshName& n, size_t max_chars) {
    std::wstring s = castlemist::core::utf8_label(n.label, n.tentative ? max_chars - 1 : max_chars, L"");
    if (n.tentative) s += kTentativeMark;
    return s;
}

const wchar_t* const kTentativeWhy =
    L"its last word fills the twelve letters a mesh name holds, so it may be cut short; "
    L"it is the label only because no other word of the name names the mesh";

} // namespace

SubmeshName submesh_name(std::string_view raw) {
    SubmeshName n;
    n.raw = std::string(raw.substr(0, raw.find('\0')));
    castlemist::extract::MeshLabel l = castlemist::extract::mesh_label_info(n.raw);
    n.label = std::move(l.text);
    n.tentative = l.tentative && !n.label.empty();
    return n;
}

std::wstring submesh_name_tag(const SubmeshName& n, size_t max_chars) {
    max_chars = std::max<size_t>(max_chars, 4);
    if (!n.label.empty()) return label_text(n, max_chars);
    if (!n.raw.empty()) return quoted_raw(n.raw, max_chars - 2);
    return {};
}

std::wstring submesh_combo_item(const SubmeshName& n, std::string_view base) {
    std::wstring b = castlemist::core::utf8_label(base, 160, L"mesh");
    const std::wstring tag = submesh_name_tag(n);
    return tag.empty() ? b : tag + L" - " + b;
}

std::wstring submesh_tooltip(const SubmeshName& n, std::string_view base) {
    std::wstring s = castlemist::core::utf8_label(base, 160, L"mesh");
    if (n.raw.empty()) return s + L"\nThe file names no mesh here.";
    if (!n.label.empty()) {
        s += L"\nLabel: " + label_text(n, kFullNameChars) + L" - the words of the file's mesh name";
        s += n.tentative ? std::wstring(L". \"") + kTentativeMark + L"\": " + kTentativeWhy + L"." : L".";
    } else {
        s += L"\nNo label: every word of the file's mesh name is generic tool output.";
    }
    s += L"\nMesh name in the file: " + quoted_raw(n.raw, kFullNameChars);
    s += n.raw.find(' ') != std::string::npos ? L" (a space stands for a character the name could not hold)." : L".";
    return s;
}

std::wstring submesh_combo_hint() {
    return std::wstring(L"All submeshes: the LOD and texture choices apply to every submesh. Pick one to set "
                        L"its own and outline it in the preview.\n"
                        L"Each submesh is shown by its label, the words of the file's mesh name; a name in "
                        L"quotes is the file's own, none of whose words names anything. A label ending in \"") +
           kTentativeMark +
           L"\" rests on a last word that may be cut short. Pick a submesh to see its mesh name in full here.";
}

std::wstring submesh_names_section(const std::vector<SubmeshName>& names, size_t max_lines) {
    if (std::none_of(names.begin(), names.end(), [](const SubmeshName& n) { return !n.raw.empty(); })) return {};
    std::wstring s = L"\r\n--- Submesh names ---\r\n";
    bool any_tentative = false;
    const size_t shown = std::min(names.size(), max_lines);
    for (size_t i = 0; i < shown; ++i) {
        const SubmeshName& n = names[i];
        s += L"Submesh " + std::to_wstring(i) + L": ";
        if (n.raw.empty()) {
            s += L"unnamed\r\n";
            continue;
        }
        s += n.label.empty() ? std::wstring(L"no label") : label_text(n, kFullNameChars);
        s += L"   (file: " + quoted_raw(n.raw, kFullNameChars) + L")\r\n";
        any_tentative |= n.tentative;
    }
    if (shown < names.size()) s += L"... and " + std::to_wstring(names.size() - shown) + L" more submeshes\r\n";
    s += L"A label is the words of the file's mesh name, without tool words; a guess at what the piece is, "
         L"never saved or exported.\r\n";
    if (any_tentative) s += std::wstring(L"\"") + kTentativeMark + L"\": " + kTentativeWhy + L".\r\n";
    return s;
}

// ---- the model on show (UI thread)

std::wstring submesh_names_text() {
    if (!g_app || g_app->current_entry().kind != PreviewKind::Model || !g_app->current_entry().model) return {};
    // Decoded once per model: the panel is rebuilt whenever a name or clue arrives. A
    // weak_ptr, not an address, tells models apart (a new one may reuse the old one's).
    static std::weak_ptr<const ModelPreview> s_model;
    static std::wstring s_text;
    const std::shared_ptr<ModelPreview>& m = g_app->current_entry().model;
    if (s_model.expired() || s_model.owner_before(m) || m.owner_before(s_model)) {
        std::vector<SubmeshName> names;
        names.reserve(m->meshes.size());
        for (const ModelMeshCPU& mesh : m->meshes) names.push_back(submesh_name(shown_mesh_name(mesh)));
        s_text = submesh_names_section(names);
        s_model = m;
    }
    return s_text;
}

} // namespace castlemist::ui
