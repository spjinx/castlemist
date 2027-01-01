/// @file
/// @brief What Tools > Builds asks of the app (BuildTool::Host).

#include "castlemist/ui/shell_builds.h"

#include "detail/app_state.h"
#include "detail/entry_picture.h"

#include "castlemist/character/gw2_api.h"
#include "castlemist/character/http.h"
#include "castlemist/format/tooltip.h"
#include "castlemist/ui/shell_bridge.h"

#include <algorithm>
#include <exception>

namespace castlemist::ui::shell {

namespace {

/// The part of a line's background the game shows: 645 x 138 in the lower left of 1024 x 256.
constexpr int kShownW = 645, kShownTop = 118, kShownH = 138;

BuildTool::Picture shown_part(BuildTool::Picture p) {
    if (p.w < kShownW || p.h < kShownTop + kShownH) return p;
    BuildTool::Picture out{kShownW, kShownH, std::vector<uint8_t>(size_t{kShownW} * kShownH * 4)};
    for (int y = 0; y < kShownH; ++y)
        std::copy_n(p.px.begin() + static_cast<ptrdiff_t>(size_t(y + kShownTop) * p.w * 4), size_t{kShownW} * 4, out.px.begin() + static_cast<ptrdiff_t>(size_t(y) * kShownW * 4));
    return out;
}

} // namespace

BuildTool::Host BuildTool::app_host() {
    Host h;
    h.dat_path = [] { return g_app && g_app->dat_loaded ? g_app->data_gw2.file_info.file_path : std::string(); };
    h.archive = [] { return archive_generation(); };
    h.read = [](Gw2Dat* dat) -> std::shared_ptr<const Data> {
        if (!dat) return nullptr;
        const auto packs = tooltip::read_packs([dat](uint32_t file) -> std::vector<uint8_t> {
            const uint32_t base = get_by_base_id(*dat, file);
            if (base == 0 || base > dat->mft_data_list.size()) return {};
            const MftData& e = dat->mft_data_list[base - 1];
            return cntc::decompress_cntc(read_entry_bytes(dat->file_info.file_path, e), e.compression_flag != 0);
        });
        if (packs.empty()) return nullptr;
        auto out = std::make_shared<Data>();
        out->book = build::read_build_book(packs);
        cmap::GameTexts texts(cmap::text_source_of(*dat));
        out->names = build::read_names(out->book, texts);
        return out;
    };
    h.picture = [](Gw2Dat* dat, uint32_t file, int side) {
        if (!dat) return Picture{};
        return side == kBackground ? shown_part(draw_file_icon(*dat, file, 1024)) : draw_file_icon(*dat, file, side);
    };
    h.web_text = [](bool trait, uint32_t id) {
        WebAnswer out;
        try {
            character::WinHttpClient http(character::HttpRules{.total_ms = 15000, .max_body = size_t{1} << 20, .anonymous = true});
            character::Gw2Api api(http, "");
            auto texts = build::read_web_texts(api.raw((trait ? "/v2/traits?ids=" : "/v2/skills?ids=") + std::to_string(id)));
            out.text = std::move(texts[id]);
            if (out.text.empty()) out.error = "The game's web API has no text for it either.";
        } catch (const std::exception&) {
            out.error = "The game's web API did not answer. Pick it again to try once more.";
        }
        return out;
    };
    return h;
}

} // namespace castlemist::ui::shell
