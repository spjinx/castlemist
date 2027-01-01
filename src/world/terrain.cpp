/// @file
/// @brief Terrain geometry (docs/research/gw2-world-frame.md §3) and
///        materials (§4).

#include "castlemist/world/terrain_blend.h"
#include "castlemist/world/terrain.h"

#include "castlemist/world/dat_read.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <unordered_set>
#include <string>
#include <tuple>

namespace castlemist::world {

TerrainLayout terrain_layout(uint32_t dimX, uint32_t dimY, uint32_t vertsPerChunkSide, size_t heightCount) {
    // The rule of the game's own map loader (program of 2026-12-20: 0x140c480e0 and 0x140c42440 for the
    // sides, 0x140c473c0 for the stored row, 0x140c476a0 for the count; the note's section 3.2):
    //   a chunk is `verticesPerChunkSide` quads a side, 32 when the map leaves the field at 0;
    //   dims are quads, so the chunk grid is dims / side, and a rest is refused;
    //   a chunk stores side + 3 samples a side;
    //   the samples must be exactly those of all chunks;
    //   more than 0x1000000 quads are refused.
    constexpr uint32_t kDefaultSide = 32, kExtraSamples = 3;
    constexpr uint64_t kMostQuads = 0x1000000;
    TerrainLayout l;
    const auto num = [](uint64_t v) { return std::to_string(v); };
    const std::string dims = "dims " + num(dimX) + "x" + num(dimY);
    if (!dimX || !dimY || !heightCount) {
        l.why = "empty trn (" + dims + ", " + num(heightCount) + " samples)";
        return l;
    }
    const uint32_t side = vertsPerChunkSide ? vertsPerChunkSide : kDefaultSide;
    if (uint64_t{dimX} * dimY > kMostQuads) {
        l.why = dims + " are more quads than the game takes (" + num(kMostQuads) + ")";
        return l;
    }
    if (dimX % side || dimY % side) {
        l.why = dims + " are not whole chunks of " + num(side) + "x" + num(side) + " quads";
        return l;
    }
    const uint32_t across = dimX / side, down = dimY / side;
    const uint64_t row = uint64_t{side} + kExtraSamples, needed = uint64_t{across} * down * row * row;
    if (needed != heightCount) {
        l.why = dims + " are " + num(across) + "x" + num(down) + " chunks of " + num(row) + "x" + num(row) + " samples, " +
                num(needed) + " in all; the map has " + num(heightCount);
        return l;
    }
    l.chunksX = static_cast<int>(across);
    l.chunksY = static_cast<int>(down);
    l.segments = static_cast<int>(side);
    l.stored = static_cast<int>(row);
    l.ok = true;
    return l;
}

namespace {

/// The samples a chunk draws, out of the ones it stores. The game starts one stored row and one sample
/// in (0x140c47bd0) and reads side + 1 of each, so the outer ring stays behind: it repeats the
/// neighbours. Row 0 is the north edge, column 0 the west edge, as stored.
std::vector<float> own_samples(const TerrainLayout& l, std::span<const float> map, size_t chunk) {
    const size_t row = static_cast<size_t>(l.stored), own = static_cast<size_t>(l.segments) + 1;
    std::vector<float> out;
    out.reserve(own * own);
    const auto stored = map.subspan(chunk * row * row, row * row);
    for (size_t r = 1; r <= own; ++r) {
        const auto line = stored.subspan(r * row + 1, own);
        out.insert(out.end(), line.begin(), line.end());
    }
    return out;
}

/// Which of @p steps equal steps a position falls in, and how far into it (0 .. 1). A position before
/// the first step or past the last one is held at that end.
struct GridStep {
    int index;
    float part;
};
GridStep grid_step(float along, int steps) {
    const float held = std::clamp(along, 0.0f, static_cast<float>(steps));
    const int index = std::min(static_cast<int>(held), steps - 1);
    return {index, held - static_cast<float>(index)};
}

/// True when the terrain's chunk grid is complete (chunk index = cy * chunksX + cx).
bool terrain_grid_ok(const Terrain& t) {
    return t.present && t.chunksX > 0 && t.chunksY > 0 && t.chunks.size() == (size_t)t.chunksX * t.chunksY;
}

bool chunk_heights_ok(const TerrainChunk& c) {
    return c.samples >= 2 && c.heights.size() == (size_t)c.samples * c.samples;
}

float between(float from, float to, float part) { return from + (to - from) * part; }

} // namespace

Terrain build_terrain(const castlemist::model::Extractor::MapTerrain& t, std::vector<std::string>& warnings) {
    Terrain out;
    // §2: the terrain is placed by parm.rect, which is also the map's bounds;
    // without it there is nothing to place it by. This is the only warning
    // for a missing rect (load_world adds none of its own).
    if (!t.hasRect)
        warnings.push_back("terrain: no parm rect; no terrain placed and the map has no bounds (no rect is invented)");
    if (t.heights.empty() || t.dimX == 0 || t.dimY == 0) {
        warnings.push_back("terrain: no trn height samples; map has no terrain");
        return out;
    }
    if (!t.hasRect) return out;
    const float X0 = t.rect[0], Y0 = t.rect[1], X1 = t.rect[2], Y1 = t.rect[3];
    if (!(X1 > X0) || !(Y1 > Y0)) {
        warnings.push_back("terrain: parm rect is empty or inverted; terrain left out");
        return out;
    }
    const TerrainLayout l = terrain_layout(t.dimX, t.dimY, t.vertsPerChunkSide, t.heights.size());
    if (!l.ok) {
        warnings.push_back("terrain: " + l.why + "; terrain left out");
        return out;
    }

    out.present = true;
    out.swapDistance = t.swapDistance;
    out.chunksX = l.chunksX;
    out.chunksY = l.chunksY;
    out.chunks.reserve((size_t)l.chunksX * l.chunksY);
    const int n = l.segments + 1;
    // Holes (2026-12-21; docs/research/gw2-terrain-to-unity.md §1.6). Read from the client: a chunk whose
    // chunkFlags has bit 2 is never queued for drawing (TrnUpdate.cpp), and one with bit 4 gets no terrain
    // collider (CoScene.cpp builds one heightfield per chunk, skipping `flags & 4`). Both are whole chunks:
    // the 2-bit tile codes only pick the tile's surface (footsteps), nothing reads them as holes. So a chunk
    // with either bit is all holes. Without one chunkFlags per chunk nothing is cut, and the map says why.
    TerrainHoleStats& hs = out.holeStats;
    const size_t chunkCount = (size_t)l.chunksX * l.chunksY;
    const bool tileGridOk = (size_t)t.dimX * t.dimY / 16 == t.tileFlags.size() && (int)t.dimX == l.chunksX * l.segments;
    hs.gridOk = tileGridOk;
    if (t.chunkFlags.size() == chunkCount) out.chunkFlags = t.chunkFlags;
    {
        std::map<uint32_t, uint32_t> hist;
        for (uint32_t f : t.chunkFlags) ++hist[f];
        hs.chunkFlags.assign(hist.begin(), hist.end());
    }
    if (t.chunkFlags.empty()) hs.why = "trn chunkArray has no chunkFlags";
    else if (t.chunkFlags.size() != chunkCount)
        hs.why = std::to_string(t.chunkFlags.size()) + " chunkFlags for " + std::to_string(chunkCount) + " chunks";
    // A map with no chunkFlags has no hole data to read (recorded in `why`, not warned); a count that does
    // not fit the grid is named.
    if (!hs.why.empty() && !t.chunkFlags.empty())
        warnings.push_back("terrain: hole chunks not read (" + hs.why + "); no terrain holes are cut");
    hs.read = hs.why.empty();
    if (tileGridOk) {   // the surface codes, counted for the manifest (diagnostics; they cut nothing)
        const size_t tiles = (size_t)t.dimX * t.dimY;
        const uint32_t seg = (uint32_t)l.segments;
        for (size_t k = 0; k < tiles && (k >> 4) < t.tileFlags.size(); ++k) {
            const uint32_t code = (t.tileFlags[k >> 4] >> ((k & 15) * 2)) & 3u;
            ++hs.tileCodes[code];
            const size_t x = k % t.dimX, y = k / t.dimX;
            const size_t ci = (y / seg) * (size_t)l.chunksX + x / seg;
            if (ci < t.chunkFlags.size() && (t.chunkFlags[ci] & kTerrainChunkCut) != 0) ++hs.tileCodesFlagged[code];
        }
    }
    for (int cy = 0; cy < l.chunksY; ++cy) {
        for (int cx = 0; cx < l.chunksX; ++cx) {
            TerrainChunk ch;
            ch.cx = cx;
            ch.cy = cy;
            // §3.3: cx runs east from rect[0], cy runs south from rect[3].
            ch.rect[0] = X0 + (X1 - X0) * (float)cx / (float)l.chunksX;
            ch.rect[2] = X0 + (X1 - X0) * (float)(cx + 1) / (float)l.chunksX;
            ch.rect[3] = Y1 - (Y1 - Y0) * (float)cy / (float)l.chunksY;
            ch.rect[1] = Y1 - (Y1 - Y0) * (float)(cy + 1) / (float)l.chunksY;
            ch.samples = n;
            const size_t ci = (size_t)cy * l.chunksX + cx;   // the game's chunk index (0x140c47bd0)
            ch.heights = own_samples(l, t.heights, ci);
            // Holes: the whole chunk, when the client neither draws nor collides it (see above).
            const uint32_t cut = hs.read ? (t.chunkFlags[ci] & kTerrainChunkCut) : 0u;
            if (cut && n > 1) {
                const size_t tiles = (size_t)(n - 1) * (size_t)(n - 1);
                ch.holes.assign(tiles, 1);
                ++hs.holeChunks;
                hs.holeTiles += tiles;
                // Only one of the two bits: the client would draw the chunk without a collider, or collide it
                // without drawing it. No map in the dat has one (gw2dat_cli terrain-census, 289 maps).
                if (cut != kTerrainChunkCut) ++hs.oneBitChunks;
            }
            if (tileGridOk && t.chunkSurfaces.size() == chunkCount) {   // what each tile is made of
                const size_t seg = (size_t)n - 1;
                std::copy(t.chunkSurfaces[ci].begin(), t.chunkSurfaces[ci].end(), ch.surfaces);
                ch.tileCodes.resize(seg * seg);
                for (size_t j = 0; j < seg; ++j)
                    for (size_t i = 0; i < seg; ++i) {
                        const size_t k = ((size_t)cy * seg + j) * t.dimX + (size_t)cx * seg + i;
                        ch.tileCodes[j * seg + i] = k / 16 < t.tileFlags.size() ? (t.tileFlags[k / 16] >> (k % 16 * 2)) & 3u : 0;
                    }
            }
            out.chunks.push_back(std::move(ch));
        }
    }
    if (hs.oneBitChunks)
        warnings.push_back("terrain: " + std::to_string(hs.oneBitChunks) + " chunk(s) have only one of the no-draw (2) and "
                           "no-collision (4) flags; they are cut from both");
    return out;
}

bool ground_hides_sea(const Terrain& t, float seaZ, const float* bounds) {
    if (!t.present || t.chunks.empty() || t.chunks.size() != static_cast<size_t>(t.chunksX) * static_cast<size_t>(t.chunksY)) return false;
    float lo[2] = {t.chunks[0].rect[0], t.chunks[0].rect[1]}, hi[2] = {t.chunks[0].rect[2], t.chunks[0].rect[3]};
    for (const TerrainChunk& c : t.chunks) {
        if (c.heights.empty()) return false;
        for (const float z : c.heights)
            if (!(z <= seaZ)) return false;   // up is -Z
        for (int k = 0; k < 2; ++k) {
            lo[k] = std::min(lo[k], c.rect[k]);
            hi[k] = std::max(hi[k], c.rect[k + 2]);
        }
    }
    if (bounds)
        for (int k = 0; k < 2; ++k)
            if (std::min(bounds[k], bounds[k + 2]) < lo[k] - 1 || std::max(bounds[k], bounds[k + 2]) > hi[k] + 1) return false;
    return true;
}

std::vector<uint32_t> terrain_grid_indices(const TerrainChunk& c, int n) {
    if (n <= 0) n = c.samples;
    std::vector<uint32_t> idx;
    if (n < 2) return idx;
    idx.reserve(static_cast<size_t>(n - 1) * (n - 1) * 6);
    for (int j = 0; j + 1 < n; ++j)
        for (int i = 0; i + 1 < n; ++i) {
            if (terrain_tile_is_hole(c, i, j)) continue;
            const uint32_t a = static_cast<uint32_t>(j * n + i), b = a + 1;
            const uint32_t s = a + static_cast<uint32_t>(n), e = s + 1;
            idx.insert(idx.end(), {a, s, b, b, s, e});
        }
    return idx;
}

float terrain_height_at(const Terrain& t, float x, float y, bool* inside) {
    if (inside) *inside = false;
    constexpr float kNone = std::numeric_limits<float>::quiet_NaN();
    if (!terrain_grid_ok(t)) return kNone;
    const float west = t.chunks.front().rect[0], north = t.chunks.front().rect[3];
    const float east = t.chunks.back().rect[2], south = t.chunks.back().rect[1];
    const bool on = x >= west && x <= east && y >= south && y <= north;
    if (!on) return kNone;

    // Chunks count from the north-west corner (section 3.3). Two chunks hold the same heights on the edge
    // they share, so either one answers for a point on it.
    const int col = grid_step((x - west) / (east - west) * (float)t.chunksX, t.chunksX).index;
    const int row = grid_step((north - y) / (north - south) * (float)t.chunksY, t.chunksY).index;
    const TerrainChunk& c = t.chunks[(size_t)row * t.chunksX + col];
    if (!chunk_heights_ok(c)) return kNone;

    // Between the four samples around the point, along x first, then along y (section 3.4).
    const int quads = c.samples - 1;
    const GridStep across = grid_step((x - c.rect[0]) / (c.rect[2] - c.rect[0]) * (float)quads, quads);
    const GridStep down = grid_step((c.rect[3] - y) / (c.rect[3] - c.rect[1]) * (float)quads, quads);
    const float* upper = c.heights.data() + (size_t)down.index * c.samples + across.index;
    const float* lower = upper + c.samples;
    if (inside) *inside = true;
    return between(between(upper[0], upper[1], across.part), between(lower[0], lower[1], across.part), down.part);
}

uint16_t terrain_surface_at(const Terrain& t, float x, float y) {
    for (const TerrainChunk& c : t.chunks) {
        if (!(x >= c.rect[0] && x <= c.rect[2] && y >= c.rect[1] && y <= c.rect[3])) continue;
        const int seg = c.samples - 1;
        if (seg < 1 || c.tileCodes.size() != (size_t)seg * (size_t)seg) return kNoSurface;
        const int i = std::clamp((int)((x - c.rect[0]) / (c.rect[2] - c.rect[0]) * (float)seg), 0, seg - 1);
        const int j = std::clamp((int)((c.rect[3] - y) / (c.rect[3] - c.rect[1]) * (float)seg), 0, seg - 1);
        return c.surfaces[c.tileCodes[(size_t)j * seg + i] & 3u];
    }
    return kNoSurface;
}

TerrainHeightfield terrain_heightfield(const Terrain& t, int cx0, int cy0, int blockChunks) {
    TerrainHeightfield h;
    h.cx0 = cx0;
    h.cy0 = cy0;
    h.blockChunks = blockChunks;
    h.n = 0;
    if (!terrain_grid_ok(t) || blockChunks < 1) return h;
    int seg = 0;
    for (const TerrainChunk& c : t.chunks)
        if (chunk_heights_ok(c)) { seg = c.samples - 1; break; }
    if (seg < 1) return h;
    const int n = blockChunks * seg + 1;
    h.n = n;

    // The block rect: chunk (0, 0)'s size, from the map's north-west corner (§5.1).
    const TerrainChunk& nw = t.chunks.front();
    const float cw = nw.rect[2] - nw.rect[0], ch = nw.rect[3] - nw.rect[1];
    h.rect[0] = nw.rect[0] + (float)cx0 * cw;
    h.rect[3] = nw.rect[3] - (float)cy0 * ch;
    h.rect[2] = h.rect[0] + (float)blockChunks * cw;
    h.rect[1] = h.rect[3] - (float)blockChunks * ch;

    // Global sample (I, J): I from the west edge, J from the north edge (§5.2).
    const int maxI = seg * t.chunksX, maxJ = seg * t.chunksY;
    const int I0 = cx0 * seg, J0 = cy0 * seg;
    auto chunk_at = [&](int cx, int cy) -> const TerrainChunk* {
        if (cx < 0 || cy < 0 || cx >= t.chunksX || cy >= t.chunksY) return nullptr;
        const TerrainChunk& c = t.chunks[(size_t)cy * t.chunksX + cx];
        return chunk_heights_ok(c) && c.samples == seg + 1 ? &c : nullptr;
    };
    // -z at (I, J), clamped to the grid; 0 for a chunk with no heights.
    auto sample = [&](int I, int J) -> float {
        I = std::clamp(I, 0, maxI);
        J = std::clamp(J, 0, maxJ);
        const int cx = std::min(I / seg, t.chunksX - 1), cy = std::min(J / seg, t.chunksY - 1);
        const TerrainChunk* c = chunk_at(cx, cy);
        if (!c) return 0.0f;
        return -c->heights[(size_t)(J - cy * seg) * (seg + 1) + (I - cx * seg)];
    };
    h.up.resize((size_t)n * n);
    for (int r = 0; r < n; ++r) {   // row 0 south: J = J0 + (n - 1) - r
        const int J = J0 + (n - 1) - r;
        for (int c = 0; c < n; ++c) h.up[(size_t)r * n + c] = sample(I0 + c, J);
    }
    const int q = n - 1;
    h.real.assign((size_t)q * q, 0);
    for (int r = 0; r < q; ++r) {   // quad row r spans J = Jn .. Jn + 1 with Jn its north row
        const int Jn = J0 + (q - 1) - r;
        for (int c = 0; c < q; ++c) {
            const int I = I0 + c;
            if (I < 0 || Jn < 0 || I >= maxI || Jn >= maxJ) continue;
            const TerrainChunk* k = chunk_at(I / seg, Jn / seg);
            if (!k) continue;
            // a hole tile (terrain_tile_is_hole, the one hole decision) is cut like the padding
            if (terrain_tile_is_hole(*k, I - (I / seg) * seg, Jn - (Jn / seg) * seg)) continue;
            h.real[(size_t)r * q + c] = 1;
        }
    }
    return h;
}

void terrain_up_range(const Terrain& t, float& hMin, float& hMax) {
    hMin = hMax = 0;
    bool any = false;
    for (const TerrainChunk& c : t.chunks) {
        if (!chunk_heights_ok(c)) continue;
        for (float z : c.heights) {
            if (!std::isfinite(z)) continue;
            const float u = -z;
            if (!any) { hMin = hMax = u; any = true; }
            hMin = std::min(hMin, u);
            hMax = std::max(hMax, u);
        }
    }
}

namespace {

/// GW2 Token decode: base-23 over "abcdefghiklmnopvrstuwxy" after subtracting
/// 0x30000000 (the rule src/extract/game_shader.cpp decode_token documents,
/// verified there against the client). §4.1: the terrain texture tokens
/// decode to "color".."colord", "blend", "modx", "normal".."normald", "ramp".
std::string token_name(uint32_t token) {
    static const char* kAlpha = "abcdefghiklmnopvrstuwxy";
    uint32_t v = token - 0x30000000u;
    std::string out;
    while (v) { out.push_back(kAlpha[v % 23]); v /= 23; }
    return out;
}

/// "base" -> 0, "baseb" -> 1, "basec" -> 2, "based" -> 3; -1 otherwise.
int slot_of(const std::string& name, const char* base) {
    const size_t n = std::strlen(base);
    if (name.compare(0, n, base) != 0) return -1;
    if (name.size() == n) return 0;
    if (name.size() == n + 1 && name[n] >= 'b' && name[n] <= 'd') return name[n] - 'a';
    return -1;
}

std::string chunk_name(size_t i, const TerrainChunk& c) {
    return "chunk " + std::to_string(i) + " (" + std::to_string(c.cx) + ", " + std::to_string(c.cy) + ")";
}

using Ex = castlemist::model::Extractor;

/// Chunks per blend-page side on every map whose page grid fits one value
/// (Queensdale, Lion's Arch, Spirit Vale; note §4.2). Used only to break a tie.
constexpr int kMeasuredChunksPerPage = 4;

/// The PIMG file's PGTB table, or `present = false` with a warning.
Ex::MapPagedImage read_paged_image(uint32_t fileId, Gw2Dat& dat, const nlohmann::json& tpl,
                                   std::vector<std::string>& warnings) {
    Ex::MapPagedImage pimg;
    const std::string what = "terrain materials: pagedImage " + std::to_string(fileId);
    if (!fileId) {
        warnings.push_back("terrain materials: trn names no pagedImage; no blend pages");
        return pimg;
    }
    // Dat I/O failure (DatIoError) propagates: it is an error, not bad data.
    // A decompress or parse failure is the PIMG's data: a warning.
    try {
        const std::optional<std::vector<uint8_t>> bytes = read_file_bytes(dat, fileId);
        if (!bytes) {
            warnings.push_back(what + " is not in the dat; no blend pages");
            return pimg;
        }
        pimg = Ex(*bytes, tpl).parsePagedImage();
    } catch (const DatIoError&) {
        throw;
    } catch (const std::exception& ex) {
        warnings.push_back(what + " unreadable (" + ex.what() + "); no blend pages");
        return Ex::MapPagedImage{};
    }
    if (!pimg.present) warnings.push_back(what + " has no PGTB table; no blend pages");
    return pimg;
}

} // namespace

void resolve_terrain_materials(Terrain& t, const castlemist::model::Extractor::MapTerrainMaterials& m, Gw2Dat& dat,
                               const nlohmann::json& tpl, std::vector<std::string>& warnings) {
    if (!t.present) return;
    if (!m.present) {
        warnings.push_back("terrain materials: trn has no materials; terrain left untextured");
        return;
    }
    // §4.1: materials[i] belongs to chunk i, i = cy * chunksX + cx, the same
    // index Terrain::chunks uses (§3).
    if (m.chunks.size() != t.chunks.size()) {
        warnings.push_back("terrain materials: " + std::to_string(m.chunks.size()) + " chunk materials for " +
                           std::to_string(t.chunks.size()) + " terrain chunks; terrain left untextured");
        return;
    }

    // §4.2: the paged image (PIMG) holding the blend pages, by (layer, page x, page y).
    const Ex::MapPagedImage pimg = read_paged_image(m.pimgFileId, dat, tpl, warnings);
    std::map<std::tuple<uint32_t, uint32_t, uint32_t>, const Ex::MapPagedImage::Page*> pages;
    uint32_t pagesX = 0, pagesY = 0;
    for (const auto& p : pimg.strippedPages) {
        if (p.layer > 1) continue;
        pages[{p.layer, p.coord[0], p.coord[1]}] = &p;
        pagesX = std::max(pagesX, p.coord[0] + 1);
        pagesY = std::max(pagesY, p.coord[1] + 1);
    }
    // Chunks per page side: the one n whose ceil(chunks / n) is the page grid
    // on both axes (4 on every test map, §4.2) -- derived, not assumed.
    int perPage = 0;
    if (!pages.empty()) {
        int found = 0;
        bool fitsMeasured = false;
        // Up to the measured value also on a map smaller than one page (184799: 2x2 chunks in the first quarter of
        // a page): counted only up to its own size, its page would be spread over it four times too wide.
        for (int n = 1; n <= std::max({t.chunksX, t.chunksY, kMeasuredChunksPerPage}); ++n)
            if ((uint32_t)((t.chunksX + n - 1) / n) == pagesX && (uint32_t)((t.chunksY + n - 1) / n) == pagesY) {
                if (!found) perPage = n;
                if (n == kMeasuredChunksPerPage) fitsMeasured = true;
                ++found;
            }
        if (found > 1 && fitsMeasured) {
            // Small maps (Mad King's Labyrinth: 6x6 chunks on 2x2 pages; one page) fit
            // several n. Every map with a unique fit measures 4, so take it.
            warnings.push_back("terrain materials: page grid " + std::to_string(pagesX) + "x" + std::to_string(pagesY) +
                               " fits " + std::to_string(found) + " chunks-per-page values for " +
                               std::to_string(t.chunksX) + "x" + std::to_string(t.chunksY) + " chunks; using " +
                               std::to_string(kMeasuredChunksPerPage) +
                               ", the value every uniquely fitting map measures (UNPROVEN here)");
            perPage = kMeasuredChunksPerPage;
        } else if (found != 1) {
            warnings.push_back("terrain materials: page grid " + std::to_string(pagesX) + "x" + std::to_string(pagesY) +
                               " fits " + std::to_string(found) + " chunks-per-page values for " +
                               std::to_string(t.chunksX) + "x" + std::to_string(t.chunksY) + " chunks; no blend pages");
            perPage = 0;
        }
    }

    std::set<std::string> dropped;   // tokens bound but not kept (§4.1)
    size_t droppedCount = 0;
    size_t solidPages = 0, withUvData = 0;   // for the UNPROVEN lines below (§4.2, §4.4)
    size_t noTiling = 0;                     // chunks of a file version without one tiling byte per UV set
    std::set<uint32_t> unknownShaders;       // terrain shaders whose UV sets were not read (terrain_shader_known)
    for (size_t i = 0; i < t.chunks.size(); ++i) {
        TerrainChunk& ch = t.chunks[i];
        const auto& c = m.chunks[i];
        TerrainMaterial mat;
        mat.materialFileId = c.materialFileId;
        // §1.6 of the materials note: one tiling byte per UV set; set 1 (and 2) repeat that often per chunk.
        for (int k = 0; k < 3; ++k) mat.tiling[k] = c.tiling[k];
        mat.tilingCount = c.tilingCount;
        mat.uvScale = c.tilingCount >= 3 ? static_cast<float>(c.tiling[1]) : 0.0f;
        mat.groundUvSet[0] = static_cast<uint8_t>(terrain_slot0_uv_set(c.materialFileId));
        if (c.materialFileId && !terrain_shader_known(c.materialFileId)) unknownShaders.insert(c.materialFileId);
        noTiling += c.tilingCount < 3;
        mat.hiResMaterialFileId = c.hiMaterialFileId;
        mat.hasUvData = c.hasUvData;
        if (c.hasUvData) {
            for (int k = 0; k < 2; ++k) {
                mat.uvData.translation[k] = c.uv.translation[k];
                mat.uvData.xScaleRange[k] = c.uv.xScaleRange[k];
                mat.uvData.yScaleRange[k] = c.uv.yScaleRange[k];
                mat.uvData.scaleSpeed[k] = c.uv.scaleSpeed[k];
            }
            mat.uvData.rotation = c.uv.rotation;
        }
        mat.texIndexFileIds.assign(c.texIndices.size(), 0);
        mat.texIndexRoles.assign(c.texIndices.size(), TerrainTexRole::Other);
        mat.textureFileIds.assign(4, 0);
        mat.normalFileIds.assign(4, 0);
        mat.pickerScale = perPage ? 1.0f / (float)perPage : 0.0f;
        bool ok = true, anyColour = false;
        for (size_t j = 0; j < c.texIndices.size(); ++j) {
            const uint32_t k = c.texIndices[j];
            if (k >= m.texFiles.size()) {
                warnings.push_back("terrain materials: " + chunk_name(i, ch) + " texIndexArray[" + std::to_string(j) +
                                   "] = " + std::to_string(k) + " is past texFileArray (" +
                                   std::to_string(m.texFiles.size()) + " entries); chunk left unresolved");
                ok = false;
                continue;
            }
            const auto& tex = m.texFiles[k];
            mat.texIndexFileIds[j] = tex.fileId;
            const std::string name = token_name(tex.token);
            if (int s = slot_of(name, "color"); s >= 0) {
                mat.texIndexRoles[j] = TerrainTexRole::Color;
                mat.textureFileIds[(size_t)s] = tex.fileId;
                anyColour = anyColour || tex.fileId != 0;
            } else if (int n = slot_of(name, "normal"); n >= 0) {
                mat.texIndexRoles[j] = TerrainTexRole::Normal;
                mat.normalFileIds[(size_t)n] = tex.fileId;
            } else if (name == "blend" || name == "modx") {
                // §4.2: a page reference: no filename, coord in chunks, the PIMG layer.
                const uint32_t layer = name == "blend" ? 0u : 1u;
                mat.texIndexRoles[j] = layer == 0 ? TerrainTexRole::Blend : TerrainTexRole::Modx;
                if (tex.layer != layer || tex.coord[0] != (uint32_t)ch.cx || tex.coord[1] != (uint32_t)ch.cy) {
                    warnings.push_back("terrain materials: " + chunk_name(i, ch) + " '" + name + "' names layer " +
                                       std::to_string(tex.layer) + " coord (" + std::to_string(tex.coord[0]) + ", " +
                                       std::to_string(tex.coord[1]) + "), not its own; page left out");
                    continue;
                }
                if (!perPage) continue;
                const uint32_t px = tex.coord[0] / (uint32_t)perPage, py = tex.coord[1] / (uint32_t)perPage;
                auto it = pages.find({layer, px, py});
                if (it == pages.end()) {
                    warnings.push_back("terrain materials: " + chunk_name(i, ch) + " has no layer " +
                                       std::to_string(layer) + " page (" + std::to_string(px) + ", " +
                                       std::to_string(py) + ")");
                    continue;
                }
                (layer == 0 ? mat.pickerFileId : mat.picker2FileId) = it->second->fileId;
                if (!it->second->fileId) {
                    solid_page_rgba(it->second->solidColor, layer == 0 ? mat.pickerSolid : mat.picker2Solid);
                    ++solidPages;
                }
                // §4.3: page-image UV, u from the west column, v from the north (first) row.
                mat.pickerOffset[0] = (float)(tex.coord[0] % (uint32_t)perPage) / (float)perPage;
                mat.pickerOffset[1] = (float)(tex.coord[1] % (uint32_t)perPage) / (float)perPage;
            } else {
                dropped.insert(name.empty() ? std::to_string(tex.token) : name);
                ++droppedCount;
            }
        }
        if (ok && !anyColour)
            warnings.push_back("terrain materials: " + chunk_name(i, ch) +
                               " binds no colour texture; chunk left unresolved");
        mat.resolved = ok && anyColour;
        withUvData += c.hasUvData;
        ch.material = std::move(mat);
    }

    // What is kept but UNPROVEN, one aggregated line each (§4.1, §4.2, §4.4).
    const std::string n = std::to_string(t.chunks.size());
    if (!unknownShaders.empty()) {
        std::string ids;
        for (uint32_t id : unknownShaders) ids += (ids.empty() ? "" : ", ") + std::to_string(id);
        warnings.push_back("terrain materials: terrain shader " + ids + " is not one of the 27 whose UV sets were read; "
                           "its first ground texture is taken to repeat like the others");
    }
    if (noTiling)
        warnings.push_back("terrain materials: " + std::to_string(noTiling) +
                           " chunks store no ground repeat per UV set (an old file version); drawn with " +
                           std::to_string(static_cast<int>(kGroundRepeatsPerChunk)) + " repeats per chunk");
    warnings.push_back("terrain materials: materialFileId is loResMaterial on " + n +
                       " chunks; which of loResMaterial / hiResMaterial the game draws when is UNPROVEN (note §4.1)");
    if (solidPages)
        warnings.push_back("terrain materials: " + std::to_string(solidPages) +
                           " chunk blend pages are solid-colour; their solidColor is kept in pickerSolid / "
                           "picker2Solid (note §4.2)");
    if (withUvData)
        warnings.push_back("terrain materials: " + std::to_string(withUvData) +
                           " chunks have a moving ground texture (uvData: texture lengths a second, gw2-proofs-maps.md §2)");
    if (droppedCount) {
        std::string names;
        for (const auto& n : dropped) names += (names.empty() ? "" : ", ") + n;
        warnings.push_back("terrain materials: " + std::to_string(droppedCount) +
                           " chunk texture bindings not kept (tokens: " + names + ")");
    }
}

} // namespace castlemist::world

namespace castlemist::world {

std::vector<uint32_t> terrain_texture_ids(const Terrain& t, const std::vector<size_t>* chunks) {
    std::vector<uint32_t> out;
    std::unordered_set<uint32_t> seen;
    auto take = [&](uint32_t id) {
        if (id != 0 && seen.insert(id).second) out.push_back(id);
    };
    auto take4 = [&](const std::vector<uint32_t>& v) {
        for (size_t k = 0; k < 4 && k < v.size(); ++k) take(v[k]);
    };
    auto chunk = [&](const TerrainChunk& c) {
        take4(c.material.textureFileIds);
        take4(c.material.normalFileIds);
        take(c.material.pickerFileId);
        take(c.material.picker2FileId);
    };
    if (chunks) {
        for (size_t i : *chunks)
            if (i < t.chunks.size()) chunk(t.chunks[i]);
    } else {
        for (const TerrainChunk& c : t.chunks) chunk(c);
    }
    return out;
}

} // namespace castlemist::world
