/// @file
/// @brief The Map window's sky bake and mode choice (see world_sky.h).

#include "castlemist/render/world_sky.h"

#include "castlemist/exportgltf/sky_bake.h"
#include "castlemist/exportgltf/sky_project.h"

#include <algorithm>
#include <cctype>

namespace castlemist::render {

namespace sky = castlemist::exportgltf::sky;

bool parse_world_sky_time(const std::string& text, WorldSkyTime& out) {
    std::string t;
    for (char c : text) t.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    if (t == "day") out = WorldSkyTime::Day;
    else if (t == "dusk" || t == "dawn") out = WorldSkyTime::Dusk;   // the same mix of day and night
    else if (t == "night") out = WorldSkyTime::Night;
    else if (t == "off") out = WorldSkyTime::Off;
    else return false;
    return true;
}

const char* world_sky_time_name(WorldSkyTime t) {
    switch (t) {
    case WorldSkyTime::Day: return "day";
    case WorldSkyTime::Dusk: return "dusk";
    case WorldSkyTime::Night: return "night";
    default: return "off";
    }
}

const char* world_sky_kind_name(WorldSkyKind k) { return k == WorldSkyKind::Proven ? "proven" : "approx"; }

bool parse_world_sky(const std::string& text, WorldSkyTime& time, WorldSkyKind& kind) {
    WorldSkyTime t = time;
    WorldSkyKind k = kind;
    std::string word;
    int words = 0;
    auto take = [&]() {
        if (word.empty()) return true;
        ++words;
        bool ok = true;
        if (word == "approx") k = WorldSkyKind::Approx;
        else if (word == "proven") k = WorldSkyKind::Proven;
        else ok = parse_world_sky_time(word, t);
        word.clear();
        return ok;
    };
    for (char c : text) {
        if (c == ',' || c == ' ' || c == ';' || c == '+') {
            if (!take()) return false;
        } else {
            word.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
    }
    if (!take() || words == 0) return false;
    time = t;
    kind = k;
    return true;
}

int world_sky_mode(const std::vector<int>& baked, WorldSkyTime t, bool* fellBack) {
    if (fellBack) *fellBack = false;
    if (t == WorldSkyTime::Off) return -1;
    auto has = [&](int m) { return std::find(baked.begin(), baked.end(), m) != baked.end(); };
    if (t == WorldSkyTime::Dusk) {
        if (has(kWorldSkyDusk)) return kWorldSkyDusk;
        if (fellBack) *fellBack = has(0) || has(1);
        return has(0) ? 0 : has(1) ? 1 : -1;
    }
    const int want = t == WorldSkyTime::Night ? 1 : 0, other = 1 - want;
    if (has(want)) return want;
    if (has(other)) {
        if (fellBack) *fellBack = true;
        return other;
    }
    return -1;
}

std::vector<WorldSkyImage> bake_world_sky(const sky::SkyInputs& in, int width, std::vector<std::string>& warnings,
                                          bool approximate, std::array<bool, 2> bare) {
    std::vector<WorldSkyImage> out;
    if (!in.sky.present) {
        warnings.push_back("sky: the map has no sky (no env chunk or no dataGlobal)");
        return out;
    }
    width = std::max(16, width & ~1);
    for (size_t mode = 0; mode < 2; ++mode) {
        const char* const time = mode ? "night" : "day";
        const size_t set = in.sky.setFor(mode == 1);   // the pictures the game takes for it
        if (set >= in.sky.modes.size()) {
            warnings.push_back(std::string("sky: no ") + time + " mode in the map's sky");
            continue;
        }
        if (!approximate && mode == 1 && !out.empty() && out[0].mode == 0 &&
            sky::same_sky_mode(in.sky, in.sky.setFor(false), set)) {
            WorldSkyImage copy = out[0];
            copy.mode = 1;
            out.push_back(std::move(copy));
            continue;
        }
        sky::ApproxInputs ai;
        if (approximate) ai = sky::approx_inputs(in, mode);
        ai.overlays = !bare[mode];
        const sky::BakeResult b = sky::make_sky_sampler(in.sky, set, in.textures, in.stars.present ? &in.stars : nullptr,
                                                        approximate ? &ai : nullptr);
        const std::string tag = std::string("sky ") + time + (approximate ? " (approx): " : ": ");
        for (const std::string& w : b.warnings) warnings.push_back(tag + w);
        if (!b.ok) continue;
        sky::Image img = sky::render_equirect(b.radiance, width, width / 2);
        WorldSkyImage w;
        w.mode = static_cast<int>(mode);
        w.bare = approximate && bare[mode];
        if (approximate && ai.haveFog) {   // the game's fog colour, not the band around the horizon
            w.hasHorizon = true;
            for (int k = 0; k < 3; ++k) w.horizon[k] = std::clamp(ai.fogFar[k], 0.0f, 1.0f);
        }
        w.width = img.width;
        w.height = img.height;
        w.rgba = std::move(img.rgba);
        out.push_back(std::move(w));
    }
    return out;
}

void add_dusk_sky(std::vector<WorldSkyImage>& modes) {
    const WorldSkyImage* day = nullptr;
    const WorldSkyImage* night = nullptr;
    for (const WorldSkyImage& m : modes) {
        if (m.mode == 0) day = &m;
        if (m.mode == 1) night = &m;
        if (m.mode == kWorldSkyDusk) return;
    }
    if (!day || !night || day->width != night->width || day->height != night->height ||
        day->rgba.size() != night->rgba.size() || day->rgba == night->rgba)
        return;
    WorldSkyImage dusk;
    dusk.mode = kWorldSkyDusk;
    dusk.width = day->width;
    dusk.height = day->height;
    dusk.rgba.resize(day->rgba.size());
    for (size_t i = 0; i < dusk.rgba.size(); ++i)
        dusk.rgba[i] = static_cast<uint8_t>((day->rgba[i] + night->rgba[i] + 1) / 2);
    dusk.hasHorizon = day->hasHorizon && night->hasHorizon;
    if (dusk.hasHorizon)
        for (int k = 0; k < 3; ++k) dusk.horizon[k] = 0.5f * (day->horizon[k] + night->horizon[k]);
    modes.push_back(std::move(dusk));
}

void world_sky_horizon(const WorldSkyImage& img, float band, float rgb[3]) {
    rgb[0] = rgb[1] = rgb[2] = 0;
    if (img.width <= 0 || img.height <= 0 || img.rgba.size() < static_cast<size_t>(img.width) * img.height * 4) return;
    const int mid = img.height / 2;
    const int half = std::max(1, static_cast<int>(band * static_cast<float>(img.height) * 0.5f));
    const int y0 = std::max(0, mid - half), y1 = std::min(img.height, mid + half);
    double sum[3] = {0, 0, 0};
    size_t n = 0;
    for (int y = y0; y < y1; ++y)
        for (int x = 0; x < img.width; ++x) {
            const uint8_t* p = &img.rgba[(static_cast<size_t>(y) * img.width + x) * 4];
            for (int k = 0; k < 3; ++k) sum[k] += p[k];
            ++n;
        }
    if (n == 0) return;
    for (int k = 0; k < 3; ++k) rgb[k] = static_cast<float>(sum[k] / (255.0 * static_cast<double>(n)));
}

} // namespace castlemist::render
