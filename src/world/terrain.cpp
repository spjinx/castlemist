/// @file
/// @brief Terrain geometry (docs/research/gw2-world-frame.md §3) and
///        materials (§4).

#include "castlemist/world/terrain.h"

#include "castlemist/world/dat_read.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <unordered_set>
#include <string>
#include <tuple>

namespace castlemist::world {

TerrainLayout terrain_layout(uint32_t dimX, uint32_t dimY, uint32_t vertsPerChunkSide, size_t heightCount) {
    TerrainLayout l;
    if (dimX == 0 || dimY == 0 || heightCount == 0) {
        l.why = "empty trn (dims " + std::to_string(dimX) + "x" + std::to_string(dimY) + ", " +
                std::to_string(heightCount) + " samples)";
        return l;
    }

    // §3.2. With the field, segments = verticesPerChunkSide and each chunk
    // stores (segments + 3)^2 samples (after spjinx/t3d TerrainRenderer.ts
    // getChunkResolution). Without it, solve for the one segment count the
    // dims and the sample count agree on (dims = chunks * segments, proven on
    // every map that has the field) -- T3D instead assumes 32 there.
    int segments = 0;
    if (vertsPerChunkSide > 0) {
        segments = (int)vertsPerChunkSide;
    } else {
        int found = 0;
        for (uint32_t s = 1; s <= dimX && s <= dimY; ++s) {
            if (dimX % s || dimY % s) continue;
            if ((size_t)(dimX / s) * (dimY / s) * (s + 3) * (s + 3) != heightCount) continue;
            if (!found) segments = (int)s;
            ++found;
        }
        if (found != 1) {
            l.why = "no verticesPerChunkSide and " + std::to_string(found) + " segment counts fit dims " +
                    std::to_string(dimX) + "x" + std::to_string(dimY) + " and " + std::to_string(heightCount) +
                    " samples";
            return l;
        }
    }
    const size_t stored = (size_t)segments + 3, perChunk = stored * stored;
    if (heightCount % perChunk) {
        l.why = std::to_string(heightCount) + " samples are not a whole number of " + std::to_string(stored) + "x" +
                std::to_string(stored) + " chunks";
        return l;
    }
    const size_t count = heightCount / perChunk;

    // Chunk grid: chunksX = sqrt(dims[0] * count / dims[1]), chunksY = count / chunksX
    // (after spjinx/t3d TerrainRenderer.ts parseNumChunks), required to be whole.
    // Checked exactly in integers: chunksX^2 * dimY == dimX * count.
    const uint64_t want = (uint64_t)dimX * (uint64_t)count;
    const long guess = std::lround(std::sqrt((double)want / (double)dimY));
    long cx = 0;
    for (long c = guess > 1 ? guess - 1 : 1; c <= guess + 1; ++c)
        if ((uint64_t)c * (uint64_t)c * (uint64_t)dimY == want) cx = c;
    if (cx <= 0 || count % (size_t)cx) {
        l.why = std::to_string(count) + " chunks do not form a grid with aspect " + std::to_string(dimX) + ":" +
                std::to_string(dimY);
        return l;
    }
    const size_t cy = count / (size_t)cx;
    // §3.2: dims = chunks * segments holds on every test map. With the field
    // present it is checked, not assumed; a map that breaks it has a layout
    // nothing proves, so its terrain is left out.
    if (vertsPerChunkSide > 0 &&
        ((size_t)cx * (size_t)segments != dimX || cy * (size_t)segments != dimY)) {
        l.why = "dims " + std::to_string(dimX) + "x" + std::to_string(dimY) + " are not chunks " +
                std::to_string(cx) + "x" + std::to_string(cy) + " times verticesPerChunkSide " +
                std::to_string(segments) + " (the relation note §3.2 proves on the test maps); layout not trusted";
        return l;
    }
    l.chunksX = (int)cx;
    l.chunksY = (int)cy;
    l.segments = segments;
    l.stored = (int)stored;
    l.ok = true;
    return l;
}

namespace {

/// A tileFlagArray word whose bits read as a float of magnitude 2^-15 .. 2^9 (exponent byte 0x70-0x88).
/// The uniform code words 0, 0x55555555, 0xAAAAAAAA and 0xFFFFFFFF are outside that range. Diagnostics only
/// (TerrainHoleStats::floatTilesFlagged): a word can read as both (0xBFAAAAAA is sixteen hole codes).
bool tile_word_is_float(uint32_t w) {
    const uint32_t e = (w >> 23) & 0xFFu;
    return e >= 0x70u && e <= 0x88u;
}

/// Pieces (4-connected) and single-tile pieces of a seg x seg hole mask.
void hole_pieces(const std::vector<uint8_t>& h, int seg, uint32_t& pieces, uint32_t& singles) {
    pieces = singles = 0;
    std::vector<uint8_t> seen(h.size(), 0);
    std::vector<size_t> stack;
    for (size_t s = 0; s < h.size(); ++s) {
        if (!h[s] || seen[s]) continue;
        seen[s] = 1;
        stack.assign(1, s);
        size_t size = 0;
        while (!stack.empty()) {
            const size_t q = stack.back();
            stack.pop_back();
            ++size;
            const int qi = int(q % size_t(seg)), qj = int(q / size_t(seg));
            const int di[4] = {1, -1, 0, 0}, dj[4] = {0, 0, 1, -1};
            for (int d = 0; d < 4; ++d) {
                const int a = qi + di[d], b = qj + dj[d];
                if (a < 0 || b < 0 || a >= seg || b >= seg) continue;
                const size_t r = size_t(b) * size_t(seg) + size_t(a);
                if (h[r] && !seen[r]) { seen[r] = 1; stack.push_back(r); }
            }
        }
        ++pieces;
        if (size == 1) ++singles;
    }
}

/// A flagged chunk's rule mask is read as noise, not holes, when it falls into at least this many pieces with
/// at least this many single tiles (rg1 R13, 2026-12-04, measured per flagged chunk with tests/test_world_dat.cpp
/// world_dat.terrain_holes_per_map's numbers): genuine masks -- Comosus 3718508 (6 chunks), Lion's Arch 191000
/// (11 with holes), Janthir 3415804 (2) -- have at most 10 pieces and 3 single tiles; every one of Spirit Vale
/// 1151420's 122 flagged chunks has at least 37 pieces and 12 single tiles, float words (59-94 %) or not (the
/// eight chunks at rows 21-24 have none), surfaces assigned or not. An INFERENCE from those four maps, not a
/// rule the client is known to apply.
constexpr uint32_t kHoleNoisePieces = 16, kHoleNoiseSingles = 8;

bool hole_mask_is_noise(uint32_t pieces, uint32_t singles) {
    return pieces >= kHoleNoisePieces && singles >= kHoleNoiseSingles;
}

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
    const int S = l.stored, n = l.segments + 1;
    // WP07: the hole inputs' diagnostics. The rule (below) is UNPROVEN (gw2-terrain-to-unity.md §1.6); when it
    // cannot run, say why instead of staying silent.
    TerrainHoleStats& hs = out.holeStats;
    const size_t chunkCount = (size_t)l.chunksX * l.chunksY;
    const bool holeGridOk = (size_t)t.dimX * t.dimY / 16 == t.tileFlags.size() && (int)t.dimX == l.chunksX * l.segments;
    hs.gridOk = holeGridOk;
    if (t.chunkFlags.size() == chunkCount) out.chunkFlags = t.chunkFlags;
    {
        std::map<uint32_t, uint32_t> hist;
        for (uint32_t f : t.chunkFlags) ++hist[f];
        hs.chunkFlags.assign(hist.begin(), hist.end());
    }
    if (t.tileFlags.empty()) hs.why = "trn has no tileFlagArray";
    else if (t.chunkFlags.empty()) hs.why = "trn chunkArray has no chunkFlags";
    else if (!holeGridOk)
        hs.why = "tileFlagArray holds " + std::to_string(t.tileFlags.size()) + " dwords, dims " + std::to_string(t.dimX) +
                 "x" + std::to_string(t.dimY) + " need " + std::to_string((size_t)t.dimX * t.dimY / 16) +
                 " and chunks x segments " + std::to_string(l.chunksX * l.segments);
    else if (t.chunkFlags.size() != chunkCount)
        hs.why = std::to_string(t.chunkFlags.size()) + " chunkFlags for " + std::to_string(chunkCount) + " chunks";
    // A map with neither array has no hole data to read (recorded in `why`, not warned); one that has them
    // but whose sizes do not fit the grid is named.
    if (!hs.why.empty() && (!t.tileFlags.empty() || !t.chunkFlags.empty()))
        warnings.push_back("terrain: hole tiles not read (" + hs.why + "); no terrain holes are cut");
    if (holeGridOk) {
        const size_t tiles = (size_t)t.dimX * t.dimY;
        const uint32_t seg = (uint32_t)l.segments;
        for (size_t k = 0; k < tiles && (k >> 4) < t.tileFlags.size(); ++k) {
            const uint32_t word = t.tileFlags[k >> 4];
            const uint32_t code = (word >> ((k & 15) * 2)) & 3u;
            ++hs.tileCodes[code];
            const size_t x = k % t.dimX, y = k / t.dimX;
            const size_t ci = (y / seg) * (size_t)l.chunksX + x / seg;
            if (ci < t.chunkFlags.size() && (t.chunkFlags[ci] & 6u) != 0) {
                ++hs.tileCodesFlagged[code];
                if (tile_word_is_float(word)) ++hs.floatTilesFlagged;
            }
        }
    }
    hs.read = hs.why.empty();
    for (int cy = 0; cy < l.chunksY; ++cy) {
        for (int cx = 0; cx < l.chunksX; ++cx) {
            TerrainChunk ch;
            ch.cx = cx;
            ch.cy = cy;
            // §3.3: cx runs east from rect[0], cy runs south from rect[3]. On
            // the test maps this is where spjinx/t3d TerrainRenderer.ts
            // (chunk position, odd/even branch) puts every chunk.
            ch.rect[0] = X0 + (X1 - X0) * (float)cx / (float)l.chunksX;
            ch.rect[2] = X0 + (X1 - X0) * (float)(cx + 1) / (float)l.chunksX;
            ch.rect[3] = Y1 - (Y1 - Y0) * (float)cy / (float)l.chunksY;
            ch.rect[1] = Y1 - (Y1 - Y0) * (float)(cy + 1) / (float)l.chunksY;
            ch.samples = n;
            // §3.1: the chunk's own samples are the inner (segments+1)^2; the
            // outer ring is dropped (after spjinx/t3d TerrainRenderer.ts, chunk
            // vertex loop). Row 0 = north edge, column 0 = west edge, as stored.
            ch.heights.resize((size_t)n * n);
            const float* blk = &t.heights[((size_t)cy * l.chunksX + cx) * (size_t)S * S];
            for (int j = 0; j < n; ++j)
                for (int i = 0; i < n; ++i) ch.heights[(size_t)j * n + i] = blk[(size_t)(j + 1) * S + (i + 1)];
            // Holes (2026-11-10; TerrainChunk::holes): tile code 2 or 3 (bit 2 of the code) in a chunk flagged 2 or 4.
            const size_t ci = (size_t)cy * l.chunksX + cx;
            const int seg = n - 1;
            const bool flagged = ci < t.chunkFlags.size() && (t.chunkFlags[ci] & 6u) != 0;
            const bool gridOk = holeGridOk && seg == l.segments;
            if (flagged && gridOk && hs.read) {
                std::vector<uint8_t> holes((size_t)seg * seg, 0);
                uint64_t count = 0;
                for (int j = 0; j < seg; ++j)
                    for (int i = 0; i < seg; ++i) {
                        const size_t k = (size_t)(cy * seg + j) * t.dimX + (size_t)(cx * seg + i);
                        if (((t.tileFlags[k >> 4] >> ((k & 15) * 2)) & 2u) != 0) { holes[(size_t)j * seg + i] = 1; ++count; }
                    }
                // Per chunk (R13-1): a mask scattered into many pieces and single tiles is noise, not openings
                // (hole_mask_is_noise); it is left solid and counted. A coherent one is cut whatever its words
                // read as (0xBFAAAAAA reads as a float and as sixteen hole codes).
                uint32_t pieces = 0, singles = 0;
                if (count) hole_pieces(holes, seg, pieces, singles);
                if (count && hole_mask_is_noise(pieces, singles)) {
                    ++hs.noiseChunks;
                    hs.noiseTiles += count;
                } else if (count) {
                    ++hs.holeChunks;
                    hs.holeTiles += count;
                    ch.holes = std::move(holes);
                }
            }
            out.chunks.push_back(std::move(ch));
        }
    }
    return out;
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
    const float nan = std::numeric_limits<float>::quiet_NaN();
    if (!t.present || t.chunksX <= 0 || t.chunksY <= 0 || t.chunks.size() != (size_t)t.chunksX * t.chunksY)
        return nan;
    const TerrainChunk& nw = t.chunks.front();
    const TerrainChunk& se = t.chunks.back();
    const float X0 = nw.rect[0], Y1 = nw.rect[3], X1 = se.rect[2], Y0 = se.rect[1];
    if (!(x >= X0 && x <= X1 && y >= Y0 && y <= Y1)) return nan;

    // The chunk holding (x, y); a point on a shared edge may go either way,
    // the heights there are equal (§3.1).
    int cx = (int)std::floor((x - X0) / (X1 - X0) * (float)t.chunksX);
    int cy = (int)std::floor((Y1 - y) / (Y1 - Y0) * (float)t.chunksY);
    cx = cx < 0 ? 0 : (cx >= t.chunksX ? t.chunksX - 1 : cx);
    cy = cy < 0 ? 0 : (cy >= t.chunksY ? t.chunksY - 1 : cy);
    const TerrainChunk& c = t.chunks[(size_t)cy * t.chunksX + cx];
    const int n = c.samples;
    if (n < 2 || c.heights.size() != (size_t)n * n) return nan;

    // §3.4: bilinear over the chunk's samples; column i at x0 + i*w/(n-1),
    // row j at y1 - j*h/(n-1).
    const int seg = n - 1;
    float u = (x - c.rect[0]) / (c.rect[2] - c.rect[0]) * (float)seg;
    float v = (c.rect[3] - y) / (c.rect[3] - c.rect[1]) * (float)seg;
    u = u < 0 ? 0 : (u > (float)seg ? (float)seg : u);
    v = v < 0 ? 0 : (v > (float)seg ? (float)seg : v);
    int i0 = (int)u, j0 = (int)v;
    if (i0 >= seg) i0 = seg - 1;
    if (j0 >= seg) j0 = seg - 1;
    const float tx = u - (float)i0, ty = v - (float)j0;
    auto H = [&](int i, int j) { return c.heights[(size_t)j * n + i]; };
    const float a = H(i0, j0) + (H(i0 + 1, j0) - H(i0, j0)) * tx;
    const float b = H(i0, j0 + 1) + (H(i0 + 1, j0 + 1) - H(i0, j0 + 1)) * tx;
    if (inside) *inside = true;
    return a + (b - a) * ty;
}

namespace {

/// True when the terrain's chunk grid is complete (chunk index = cy * chunksX + cx).
bool terrain_grid_ok(const Terrain& t) {
    return t.present && t.chunksX > 0 && t.chunksY > 0 && t.chunks.size() == (size_t)t.chunksX * t.chunksY;
}

bool chunk_heights_ok(const TerrainChunk& c) {
    return c.samples >= 2 && c.heights.size() == (size_t)c.samples * c.samples;
}

} // namespace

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
        for (int n = 1; n <= std::max(t.chunksX, t.chunksY); ++n)
            if ((uint32_t)((t.chunksX + n - 1) / n) == pagesX && (uint32_t)((t.chunksY + n - 1) / n) == pagesY) {
                if (!found) perPage = n;
                if (n == kMeasuredChunksPerPage) fitsMeasured = true;
                ++found;
            }
        if (found > 1 && fitsMeasured) {
            // Small maps (Mad King's Labyrinth: 6x6 chunks on 2x2 pages) fit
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
    for (size_t i = 0; i < t.chunks.size(); ++i) {
        TerrainChunk& ch = t.chunks[i];
        const auto& c = m.chunks[i];
        TerrainMaterial mat;
        mat.materialFileId = c.materialFileId;
        for (int k = 0; k < 3; ++k) mat.tiling[k] = c.tiling[k];
        mat.uvScale = 0;   // §4.4: UNPROVEN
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
                    std::memcpy(layer == 0 ? mat.pickerSolid : mat.picker2Solid, it->second->solidColor, 4);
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
    warnings.push_back("terrain materials: uvScale UNPROVEN on all " + n +
                       " chunks; stored 0 (unknown), not T3D's hard-coded 8 (note §4.4)");
    warnings.push_back("terrain materials: tiling bytes kept as stored on " + n +
                       " chunks; their meaning is UNPROVEN (note §4.4)");
    warnings.push_back("terrain materials: materialFileId is loResMaterial on " + n +
                       " chunks; which of loResMaterial / hiResMaterial the game draws when is UNPROVEN (note §4.1)");
    if (solidPages)
        warnings.push_back("terrain materials: " + std::to_string(solidPages) +
                           " chunk blend pages are solid-colour; their solidColor is kept in pickerSolid / "
                           "picker2Solid as stored, channel order UNPROVEN (note §4.2)");
    if (withUvData)
        warnings.push_back("terrain materials: " + std::to_string(withUvData) +
                           " chunks have a uvData (kept as stored in TerrainMaterial::uvData; not animated: which ground UV it "
                           "moves is per-AMAT, and its units are UNPROVEN, note §1.5-1.6)");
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
