/// @file
/// @brief The museum's pieces in the real archive (castlemist/format/museum.h): each file is there
///        and opens as what the list says it is.
///
/// Needs Gw2.dat (GW2_TEST_DAT); the maps need the struct template too. An update may take a piece
/// away: then the app leaves it out, and this test says which one the list can lose.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/format/museum.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/ripper/map_picture.h"
#include "castlemist/ui/shell_museum.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <optional>
#include <set>
#include <string>

using namespace castlemist;
using namespace castlemist::museum;

/// CHECK that says which piece it was.
#define CHECK_CTX(expr, what)                                                      \
    do {                                                                           \
        const bool holds = (expr);                                                 \
        if (!holds) std::printf("    at %s\n", std::string(what).c_str());         \
        CHECK(holds);                                                              \
    } while (0)

namespace {

Gw2Dat* archive() {
    static std::optional<Gw2Dat> dat = [] {
        std::optional<Gw2Dat> out;
        const char* path = std::getenv("GW2_TEST_DAT");
        if (path && *path) load_dat_file(out.emplace(), path);
        return out;
    }();
    return dat ? &*dat : nullptr;
}

/// How many colours, coarsely: an empty picture has one.
size_t colours(const ripper::ImageRgba& p) {
    std::set<uint32_t> seen;
    for (size_t i = 0; i + 3 < p.px.size(); i += 4) seen.insert(p.px[i] >> 3 << 15 | p.px[i + 1] >> 3 << 10 | p.px[i + 2] >> 3 << 5 | p.px[i + 3] >> 3);
    return seen.size();
}

void each(Kind kind, const std::function<void(const Piece&, uint32_t, std::string)>& look) {
    if (!archive()) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    const auto start = std::chrono::steady_clock::now();
    size_t n = 0;
    for (const Piece& p : pieces()) {
        if (p.kind != kind) continue;
        for (const uint32_t file : p.file_ids()) look(p, file, std::string(p.title) + " " + std::to_string(file)), ++n;
    }
    std::printf("  %zu files in %.1f s\n", n, std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
}

} // namespace

CM_TEST(museum_dat, every_file_is_there) {
    if (!archive()) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    for (const Piece& p : pieces()) CHECK_CTX(files_there(*archive(), p).size() == p.file_ids().size(), p.title);
    Piece gone = pieces().front();
    gone.files = {4294967200u};
    CHECK(files_there(*archive(), gone).empty());
}

CM_TEST(museum_dat, every_model_opens_and_can_be_seen) {
    const ui::shell::MuseumTool::Host host = ui::shell::MuseumTool::app_host();
    each(Kind::Model, [&](const Piece&, uint32_t file, const std::string& name) {
        const auto got = host.model(archive(), file);
        CHECK_CTX(got.model && !got.model->meshes.empty(), name + " " + got.note);
        std::string note;
        const auto picture = host.picture(archive(), Kind::Model, file, 128, note);
        CHECK_CTX(colours(picture) >= 2, name);   // the arrows are black all over
        // Something larger than a few dots.
        size_t drawn = 0;
        for (size_t i = 0; i + 3 < picture.px.size(); i += 4) drawn += !std::equal(picture.px.begin(), picture.px.begin() + 4, picture.px.begin() + static_cast<std::ptrdiff_t>(i));
        CHECK_CTX(drawn * 50 > static_cast<size_t>(picture.w) * picture.h, name + " " + std::to_string(drawn));
    });
}

CM_TEST(museum_dat, every_picture_opens) {
    const ui::shell::MuseumTool::Host host = ui::shell::MuseumTool::app_host();
    each(Kind::Picture, [&](const Piece&, uint32_t file, const std::string& name) {
        std::string note;
        CHECK_CTX(colours(host.picture(archive(), Kind::Picture, file, 256, note)) >= 2, name);
    });
}

CM_TEST(museum_dat, every_map_draws) {
    if (!archive()) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    if (!test::gw2::ensure_template()) SKIP_NO_DATA("no gw2_packfile.json (set GW2_TEST_TEMPLATE)");
    const auto tpl = castlemist::tpl::get();
    each(Kind::Map, [&](const Piece&, uint32_t file, const std::string& name) {
        const auto picture = ripper::render_map_picture(*archive(), file, *tpl, 240);
        CHECK_CTX(picture.w == 240 && colours(picture) >= 4, name);
    });
}
