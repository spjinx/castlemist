/// @file
/// @brief A large PIMG (a world map) read page by page: its layout, the levels of
///        detail, which pages a view needs, and the pixels of a block of pages.
/// @ingroup extract
///
/// A PIMG holds no pixels: each page names a texture (pimg_atlas.cpp). A small atlas
/// is composed into one picture. A large one (the Tyria map is 80 x 112 pages of
/// 512 px: 40,960 x 57,344) is never held whole. A viewer asks for *tiles*: blocks of
/// pages at one *level*. Level L draws a page at `page >> L` pixels. The page textures
/// of the large maps store one size only, no smaller mips (docs/research/filetypes.md,
/// PIMG), so a page is always decoded whole and scaled down: a zoomed-out view costs
/// many decodes but little memory. A viewer therefore keeps one small picture of the
/// whole map and asks for tiles only for the levels finer than it.
///
/// Everything here but PagedSource and paged_render is plain arithmetic with no
/// archive (tests/test_extract_pimg_paged.cpp).

#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct Gw2Dat;

namespace castlemist::extract {

/// A tile is at most this many pixels a side (one page, when a page is larger).
inline constexpr int kPagedTileSide = 512;
/// A PIMG whose picture is longer than this on a side is shown paged: the same bound
/// the composed preview is scaled down to (composite_pimg).
inline constexpr int kPagedMinSide = 2048;
/// What a paged picture may ask for at most. Real files stay far inside (pages of 512
/// and 1024 px, 27,738 cells); a damaged one that does not is not shown paged, so a
/// few bytes of PIMG cannot ask for gigabytes.
inline constexpr int kPagedMaxPageSide = 2048;           ///< a page, in pixels a side
inline constexpr int64_t kPagedMaxCells = int64_t{1} << 19;  ///< cols * rows
/// The picture at its coarsest level (the least a viewer's overview can be).
inline constexpr int64_t kPagedMaxCoarsestPixels = int64_t{12} << 20;

/// @brief One pixel drawn over another: non-premultiplied source-over, as the composed
///        preview does it (composite_pimg). A clear source leaves @p o as it is, so a
///        clear texel's leftover colour never shows.
inline void paged_blend(uint8_t* o, const uint8_t* s) {
    const uint32_t sa = s[3];
    if (sa == 0) return;
    if (sa == 255) {
        o[0] = s[0]; o[1] = s[1]; o[2] = s[2]; o[3] = 255;
        return;
    }
    const uint32_t da = o[3], ia = 255 - sa;
    const uint32_t outA = sa + da * ia / 255;
    if (outA == 0) { o[0] = o[1] = o[2] = o[3] = 0; return; }
    for (int k = 0; k < 3; ++k)
        o[k] = static_cast<uint8_t>((static_cast<uint32_t>(s[k]) * sa + static_cast<uint32_t>(o[k]) * da * ia / 255) / outA);
    o[3] = static_cast<uint8_t>(outA);
}

/// @brief The pages of one PIMG picture, as a grid.
struct PagedImage {
    int page_w = 0;  ///< A page at level 0, in pixels.
    int page_h = 0;
    int cols = 0;    ///< Pages across the picture.
    int rows = 0;    ///< Pages down.
    int grid_x0 = 0; ///< The PIMG grid coordinate of cell (0, 0).
    int grid_y0 = 0;
    std::string format;  ///< "DXT1"; "DXT5 + DXT1, layers side by side"
    /// The pages hold values, not a picture (a PIMG with several layers): the layers
    /// stand side by side, a page is copied rather than blended, and each channel is
    /// averaged on its own.
    bool data = false;
    /// The alpha is the depth of the water on the world map, not an opacity
    /// (format/map_pictures.h). The pixels made here are then as stored, every channel on
    /// its own as with `data`; paint_map_water() makes of them what the game shows. A cell
    /// without a page is black there. Set by whoever knows the file (map_water_file()).
    bool water = false;
    /// A page is copied and each channel averaged on its own.
    bool values() const { return data || water; }
    struct Page {
        uint32_t file_id = 0;  ///< The page's texture; 0: one solid colour.
        uint8_t rgba[4] = {0, 0, 0, 0};
        /// Where the texture's bytes are in the archive, so a reader needs no file
        /// table of its own (filled by load_paged_image and the entry extractor;
        /// size 0: not found, the page is drawn as missing).
        uint64_t offset = 0;
        uint32_t size = 0;
        bool compressed = false;
        /// The page drawn over this one in the same cell (an index into pages), -1: none.
        int32_t next = -1;
    };
    std::vector<Page> pages;
    /// cols * rows, row by row: the first page drawn in the cell (an index into pages),
    /// or -1 where the file has no page (drawn clear). A cell can hold several pages
    /// (two layers; a solid page under a textured one): they are drawn one over the
    /// other with paged_blend, in the order composite_pimg uses: the solid pages first,
    /// then the textured ones, each group in file order (Page::next).
    std::vector<int32_t> cells;
    size_t textured = 0;        ///< Pages with a texture.
    size_t solid = 0;           ///< Pages of one solid colour.
    size_t textured_cells = 0;  ///< Cells with at least one textured page.

    int64_t width() const { return int64_t(cols) * page_w; }
    int64_t height() const { return int64_t(rows) * page_h; }
    bool valid() const {
        return page_w > 0 && page_h > 0 && cols > 0 && rows > 0 && cells.size() == size_t(cols) * size_t(rows);
    }
    /// Inside kPagedMaxPageSide, kPagedMaxCells and kPagedMaxCoarsestPixels.
    bool within_limits() const;
    /// Longer than kPagedMinSide on a side, and within_limits(): shown by tiles, not as
    /// one picture.
    bool paged() const { return within_limits() && (width() > kPagedMinSide || height() > kPagedMinSide); }
    /// The first page drawn at a cell, or nullptr. The ones over it follow by Page::next.
    const Page* at(int col, int row) const {
        if (col < 0 || row < 0 || col >= cols || row >= rows) return nullptr;
        const int32_t i = cells[size_t(row) * cols + col];
        return i < 0 ? nullptr : &pages[size_t(i)];
    }
    /// The coarsest level: a page is still at least 4 pixels on its short side (one
    /// block of a compressed texture). 0 for a page smaller than 8.
    int max_level() const;
    /// A page's size at @p level (clamped to 0..max_level()).
    int level_page_w(int level) const;
    int level_page_h(int level) const;
    /// The whole picture's size at @p level.
    int64_t level_width(int level) const { return int64_t(cols) * level_page_w(level); }
    int64_t level_height(int level) const { return int64_t(rows) * level_page_h(level); }
};

/// @brief The grid of a PIMG file's pages. @p full_atlas: every page; else the
///        textured pages' rectangle (set_pimg_full_atlas).
/// Pages that share a cell (another layer's) are all kept, in drawing order
/// (PagedImage::cells). False when @p pimg is not a PIMG with pages, or its grid is
/// past the limits above.
bool parse_paged_image(const std::vector<uint8_t>& pimg, bool full_atlas, PagedImage& out);

/// @brief The grid of the PIMG at @p base_id of the archive @p dat_path, each page's
///        place in the archive found. Reads the archive's whole file table (about a
///        second); false, with @p why, when the entry is not a PIMG with pages.
bool load_paged_image(const std::string& dat_path, uint32_t base_id, bool full_atlas, PagedImage& out, std::string* why = nullptr);

/// @brief Finds each textured page of @p image in @p dat (PagedImage::Page::offset...).
void paged_locate(PagedImage& image, Gw2Dat& dat);

/// @brief The level to draw at zoom @p zoom (screen pixels per picture pixel): the
///        coarsest that is still at least as sharp as the screen. Above 50 %: 0;
///        above 25 % up to 50 %: 1; ...; never past max_level().
int paged_level_for_zoom(const PagedImage& image, double zoom);

/// @brief Cells [c0, c1) x [r0, r1).
struct PagedSpan {
    int c0 = 0, r0 = 0, c1 = 0, r1 = 0;
    bool empty() const { return c1 <= c0 || r1 <= r0; }
    int64_t count() const { return empty() ? 0 : int64_t(c1 - c0) * (r1 - r0); }
    bool operator==(const PagedSpan&) const = default;
};

/// @brief The pages a view touches. The view is a rectangle in the picture's own
///        pixels (level 0); a part outside the picture counts for nothing.
PagedSpan paged_pages_in_view(const PagedImage& image, double x, double y, double w, double h);

/// @brief One tile: a block of pages at a level.
struct PagedTileId {
    int level = 0;
    int tx = 0;
    int ty = 0;
    auto operator<=>(const PagedTileId&) const = default;
};

/// Pages along one side of a tile at @p level: as many as fit kPagedTileSide, at least 1.
int paged_tile_pages_x(const PagedImage& image, int level);
int paged_tile_pages_y(const PagedImage& image, int level);
/// The cells a tile covers, cut at the picture's edge (empty for a tile outside it).
PagedSpan paged_tile_span(const PagedImage& image, PagedTileId id);
/// The tiles of @p level a view touches, the nearest to its middle first.
std::vector<PagedTileId> paged_tiles_in_view(const PagedImage& image, int level, double x, double y, double w, double h);
/// The level whose whole picture is the finest that fits @p max_side on both sides
/// (max_level() when none does).
int paged_level_fitting(const PagedImage& image, int max_side);

/// @brief Pixels of a block of pages.
struct PagedPixels {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgba;  ///< RGBA8, top row first
    int textured = 0;           ///< textured pages in the block
    int missing = 0;            ///< of those, pages whose texture could not be read
    bool any_alpha = false;     ///< a pixel is see-through (never with PagedImage::water)
    size_t bytes() const { return rgba.size(); }
};

/// @brief The archive pages are read from. Safe to use from several threads at once:
///        every read opens the file for itself.
class PagedSource {
public:
    explicit PagedSource(std::string dat_path) : dat_path_(std::move(dat_path)) {}
    /// The texture of @p page as @p w x @p h RGBA8: decoded whole (from the smallest
    /// stored mip that is still at least that size, where a texture has mips) and
    /// scaled down by averaging, each texel's colour weighed by its alpha. False when
    /// the page was not found in the archive or does not decode.
    /// With @p data every channel is averaged on its own (PagedImage::values()).
    bool decode(const PagedImage::Page& page, int w, int h, uint8_t* rgba, bool data = false) const;
    struct CellCount {
        int textured = 0;  ///< textured pages in the cell
        int missing = 0;   ///< of those, could not be read
    };
    /// Every page of cell (@p col, @p row) drawn into @p rgba (@p w x @p h RGBA8), one
    /// over the other from clear: what composite_pimg draws there. A textured page that
    /// cannot be read is the block of paged_missing_block. @p scratch is working room,
    /// kept between calls to save allocations.
    CellCount render_cell(const PagedImage& image, int col, int row, int w, int h, uint8_t* rgba,
                          std::vector<uint8_t>& scratch) const;
    const std::string& dat_path() const { return dat_path_; }

private:
    std::string dat_path_;
};

/// @brief Draws the cells of @p span at @p level into @p out, each page at its place.
///
/// A cell's pages are drawn one over the other (PagedSource::render_cell), a cell
/// with no page is clear, and a textured page
/// that cannot be read is drawn as a dark red block with a cross and counted in
/// PagedPixels::missing: never left out silently. @p threads > 1 decodes pages on that
/// many threads. Stops early and returns false when @p cancel becomes true; false too
/// for an image outside PagedImage::within_limits().
bool paged_render(const PagedImage& image, const PagedSource& source, int level, PagedSpan span, PagedPixels& out,
                  int threads = 1, const std::atomic<bool>* cancel = nullptr);

/// The block a page that cannot be read is drawn as (w x h RGBA8).
void paged_missing_block(int w, int h, uint8_t* rgba);

} // namespace castlemist::extract
