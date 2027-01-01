/// @file
/// @brief The Inspect panel's Variants (shell_variants.h).

#include "shell_variants.h"

#include "shell_app.h"
#include "shell_gadget_states.h"
#include "shown_text.h"

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace castlemist::shell {
namespace {
slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }
constexpr size_t kMost = 12;   // lines; more are asked for
} // namespace

VariantsPanel::VariantsPanel(App& app) : app_(app) {
    const auto& v = app_.ui->global<VariantsView>();
    v.on_picked([this](int row) { pick(row); });
    v.on_show_all([this] {
        all_ = true;
        fill();
    });
}

void VariantsPanel::pick(int row) {
    if (!app_.core_ready || app_.quitting) return;
    looks_.pick(row);
    app_.refresh_controls();
    refresh();
}

void VariantsPanel::refresh() {
    const auto& states = app_.gadget_states->gadget();
    // A gadget's States are the same clips by the names the game sends: the list is not made twice.
    if (looks_.refresh(!states.asking() && states.on_show().states.empty())) fill();
}

void VariantsPanel::fill() {
    using Kind = cm::LookRow::Kind;
    const std::vector<cm::LookRow>& rows = looks_.rows();
    const auto count = [&](Kind k) { return std::count_if(rows.begin(), rows.end(), [k](const cm::LookRow& r) { return r.kind == k; }); };
    const bool heads = count(Kind::Parts) && count(Kind::Materials);   // two choices that do not touch each other
    if (rows.size() <= kMost) all_ = false;
    std::vector<VariantItem> items;
    Kind last = Kind::AsItIs;
    for (size_t i = 0; i < rows.size(); ++i) {
        const cm::LookRow& r = rows[i];
        if (heads && r.kind != last) {
            VariantItem head{};
            head.head = true;
            head.text = r.kind == Kind::Parts ? "Parts" : "Materials";
            items.push_back(head);
        }
        last = r.kind;
        // One that is on is never folded away.
        if (!all_ && rows.size() > kMost && i >= kMost - 1 && !r.chosen) continue;
        VariantItem it{};
        it.text = ss(r.name);
        it.name = ss(r.detail);
        it.tip = ss(r.tip);
        it.chosen = r.chosen;
        it.at = static_cast<int>(i);
        items.push_back(it);
    }
    if (!all_ && rows.size() > kMost) {
        VariantItem more{};
        more.more = true;
        more.text = ss("Show all " + std::to_string(rows.size() - 1));
        items.push_back(more);
    }
    const auto& v = app_.ui->global<VariantsView>();
    v.set_note(looks_.busy() ? "Loading the materials..." : ss(looks_.trouble()));
    v.set_rows(std::make_shared<slint::VectorModel<VariantItem>>(std::move(items)));
}

} // namespace castlemist::shell
