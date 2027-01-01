/// @file
/// @brief The mount skins and the glider last picked (detail/ride_picks.h).

#include "detail/ride_picks.h"

#include "detail/app_state.h"

#include "castlemist/ripper/shader_dye.h"

#include <algorithm>
#include <sstream>

namespace castlemist::ui {

namespace rp = castlemist::ripper;
namespace w = castlemist::world;

namespace {

struct Picks {
    bool read = false, kept = true;
    std::array<std::optional<RidePick>, kRidePicks> all;
    uint64_t version = 1;
};
Picks& picks() {
    static Picks p;
    return p;
}
std::wstring pref_name(size_t place) { return L"MapWindowRide" + std::to_wstring(place); }

} // namespace

bool RidePick::dyed() const {
    return std::ranges::any_of(dyes, [](const RideDye& d) { return d.color != 0; });
}

std::wstring ride_pick_text(const RidePick& p) {
    std::wostringstream out;
    out << L"skin " << p.skin << L' ' << p.file << L' ' << p.bone << L' ' << p.clip;
    for (const RideDye& d : p.dyes) out << L' ' << d.color << L' ' << d.material;
    return out.str();
}

std::optional<RidePick> ride_pick_from(const std::wstring& text) {
    if (text.find(L'-') != std::wstring::npos) return std::nullopt;   // a stream would turn it round
    std::wistringstream in(text);
    std::wstring word;
    RidePick p;
    in >> word >> p.skin >> p.file >> p.bone >> p.clip;
    for (RideDye& d : p.dyes) in >> d.color >> d.material;
    if (!in || word != L"skin" || !p.file || in >> word) return std::nullopt;
    return p;
}

std::optional<size_t> ride_pick_place(shell::MountKind kind) {
    using K = shell::MountKind;
    using w::Ride;
    const auto place = [](Ride r) { return std::optional(static_cast<size_t>(r)); };
    switch (kind) {
    case K::Raptor: return place(Ride::Raptor);
    case K::Springer: return place(Ride::Springer);
    case K::Skimmer: return place(Ride::Skimmer);
    case K::Jackal: return place(Ride::Jackal);
    case K::Griffon: return place(Ride::Griffon);
    case K::RollerBeetle: return place(Ride::Beetle);
    case K::Skyscale: return place(Ride::Skyscale);
    case K::Warclaw: return place(Ride::Warclaw);
    case K::SiegeTurtle: return place(Ride::Turtle);
    case K::Skiff: return place(Ride::Skiff);
    case K::Glider: return kGliderPick;
    default: return std::nullopt;
    }
}

std::optional<RidePick> ride_pick(size_t place) {
    Picks& p = picks();
    if (!std::exchange(p.read, true) && p.kept)
        for (size_t i = 0; i < kRidePicks; ++i) p.all[i] = ride_pick_from(read_ui_pref_string(pref_name(i).c_str()));
    return place < kRidePicks ? p.all[place] : std::nullopt;
}

void keep_ride_pick(size_t place, const RidePick& pick) {
    if (place >= kRidePicks || !pick.file || ride_pick(place) == pick) return;
    Picks& p = picks();
    p.all[place] = pick;
    ++p.version;
    if (p.kept) write_ui_pref_string(pref_name(place).c_str(), ride_pick_text(pick));
}

uint64_t ride_picks_version() { return picks().version; }

void ride_picks_of_this_run() {
    Picks& p = picks();
    if (!std::exchange(p.kept, false)) return;
    p.read = true;
    p.all = {};
    ++p.version;
}

void dye_skin(ModelPreview& model, const shell::MountTool::DyeChoices& dyes) {
    std::array<rp::DyeChoice, 4> all;
    for (size_t i = 0; i < 4; ++i) all[i] = dyes[i].value_or(rp::DyeChoice{});
    std::vector<character::ManifestDye> on = rp::preview_dyes(all);
    // A slot without a dye of its own stays as the model has it.
    std::erase_if(on, [&](const character::ManifestDye& d) { return d.slot < 0 || d.slot > 3 || !dyes[static_cast<size_t>(d.slot)]; });
    rp::apply_manifest_dyes(model, on);
}

shell::MountTool::DyeChoices dye_choices(const RidePick& pick) {
    shell::MountTool::DyeChoices out;
    for (size_t i = 0; i < 4; ++i)
        if (pick.dyes[i].color) out[i] = rp::DyeChoice{pick.dyes[i].color, static_cast<int>(pick.dyes[i].material)};
    return out;
}

}   // namespace castlemist::ui
