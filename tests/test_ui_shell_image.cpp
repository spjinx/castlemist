/// @file
/// @brief Tests for the pixels behind the shell's image viewer
///        (castlemist/ui/shell_image.h): the channel buttons, the quarter turns, the
///        decode of block-compressed and BGRA payloads, the zoom ladder and the fit.
///
/// No Slint and no window here. The viewer itself (zoom, pan, the buttons) is shown
/// on real textures by the shell tour (CASTLEMIST_SHELL_TOUR_VIEWS).

#include "test_framework.h"

#include "castlemist/ui/shell_image.h"
#include "castlemist/ui/shell_viewers.h"

#include <windows.h>
#include <dxgiformat.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace shell = castlemist::ui::shell;

namespace {

/// A @p w x @p h image whose pixel (x, y) is (10 + x, 20 + y, 30 + x + y, alpha).
shell::ImagePixels ramp(int w, int h, uint8_t alpha = 255) {
    auto px = std::make_shared<std::vector<uint8_t>>(static_cast<size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            uint8_t* p = &(*px)[(static_cast<size_t>(y) * w + x) * 4];
            p[0] = static_cast<uint8_t>(10 + x);
            p[1] = static_cast<uint8_t>(20 + y);
            p[2] = static_cast<uint8_t>(30 + x + y);
            p[3] = alpha;
        }
    shell::ImagePixels im;
    im.width = w;
    im.height = h;
    im.rgba = std::move(px);
    return im;
}

struct Px {
    int r, g, b, a;
    bool operator==(const Px&) const = default;
};

Px at(const std::vector<uint8_t>& px, int w, int x, int y) {
    const uint8_t* p = &px[(static_cast<size_t>(y) * w + x) * 4];
    return {p[0], p[1], p[2], p[3]};
}

std::vector<uint8_t> compose(const shell::ImagePixels& im, unsigned channels, int turns = 0) {
    std::vector<uint8_t> out(static_cast<size_t>(im.width) * im.height * 4, 0xEE);
    shell::image_compose(im, channels, turns, out.data());
    return out;
}

// ---------------------------------------------------------------- channels --

CM_TEST(shell_image, all_channels_draw_the_image_as_it_is) {
    const shell::ImagePixels im = ramp(3, 2, 128);
    const std::vector<uint8_t> out = compose(im, shell::kImageAll);
    CHECK(out == *im.rgba);
}

CM_TEST(shell_image, alpha_off_makes_the_image_opaque) {
    const shell::ImagePixels im = ramp(3, 2, 40);
    const std::vector<uint8_t> out = compose(im, shell::kImageR | shell::kImageG | shell::kImageB);
    CHECK(at(out, 3, 2, 1) == (Px{12, 21, 33, 255}));
}

CM_TEST(shell_image, a_colour_channel_that_is_off_is_drawn_as_zero) {
    const shell::ImagePixels im = ramp(3, 2, 200);
    // Red off: green and blue stay, the alpha with them.
    CHECK(at(compose(im, shell::kImageG | shell::kImageB | shell::kImageA), 3, 1, 1) == (Px{0, 21, 32, 200}));
    CHECK(at(compose(im, shell::kImageR | shell::kImageB), 3, 1, 1) == (Px{11, 0, 32, 255}));
}

CM_TEST(shell_image, one_colour_channel_alone_is_drawn_as_grey) {
    const shell::ImagePixels im = ramp(3, 2, 90);
    CHECK(at(compose(im, shell::kImageR), 3, 2, 0) == (Px{12, 12, 12, 255}));
    CHECK(at(compose(im, shell::kImageG), 3, 2, 1) == (Px{21, 21, 21, 255}));
    CHECK(at(compose(im, shell::kImageB), 3, 2, 1) == (Px{33, 33, 33, 255}));
    // With alpha on as well, the grey keeps the image's transparency.
    CHECK(at(compose(im, shell::kImageG | shell::kImageA), 3, 2, 1) == (Px{21, 21, 21, 90}));
}

CM_TEST(shell_image, alpha_alone_is_drawn_as_opaque_grey) {
    const shell::ImagePixels im = ramp(2, 2, 77);
    CHECK(at(compose(im, shell::kImageA), 2, 1, 1) == (Px{77, 77, 77, 255}));
}

CM_TEST(shell_image, no_channel_is_black) {
    const shell::ImagePixels im = ramp(2, 2, 77);
    CHECK(at(compose(im, 0), 2, 0, 1) == (Px{0, 0, 0, 255}));
}

CM_TEST(shell_image, has_alpha_finds_one_transparent_pixel) {
    shell::ImagePixels im = ramp(4, 4);
    CHECK_FALSE(shell::image_has_alpha(im));
    auto px = std::make_shared<std::vector<uint8_t>>(*im.rgba);
    (*px)[(2 * 4 + 3) * 4 + 3] = 254;
    im.rgba = px;
    CHECK(shell::image_has_alpha(im));
    CHECK_FALSE(shell::image_has_alpha(shell::ImagePixels{}));
}

// ------------------------------------------------------------------- turns --

CM_TEST(shell_image, a_quarter_turn_is_clockwise_and_swaps_the_size) {
    const shell::ImagePixels im = ramp(3, 2);
    CHECK_EQ(shell::image_turned_width(im, 1), 2);
    CHECK_EQ(shell::image_turned_height(im, 1), 3);
    CHECK_EQ(shell::image_turned_width(im, 2), 3);
    CHECK_EQ(shell::image_turned_width(im, 3), 2);
    const std::vector<uint8_t> out = compose(im, shell::kImageAll, 1);
    // The top left corner goes to the top right, the bottom left to the top left.
    CHECK(at(out, 2, 1, 0) == at(*im.rgba, 3, 0, 0));
    CHECK(at(out, 2, 0, 0) == at(*im.rgba, 3, 0, 1));
    CHECK(at(out, 2, 0, 2) == at(*im.rgba, 3, 2, 1));
}

CM_TEST(shell_image, four_quarter_turns_come_back) {
    const shell::ImagePixels im = ramp(5, 3, 9);
    CHECK(compose(im, shell::kImageAll, 4) == *im.rgba);
    CHECK(compose(im, shell::kImageAll, -4) == *im.rgba);
    // One turn back is three turns on.
    CHECK(compose(im, shell::kImageAll, -1) == compose(im, shell::kImageAll, 3));
    // Two half turns of the half-turned image give the image.
    shell::ImagePixels half = im;
    half.rgba = std::make_shared<std::vector<uint8_t>>(compose(im, shell::kImageAll, 2));
    CHECK(compose(half, shell::kImageAll, 2) == *im.rgba);
}

// ------------------------------------------------------------------ decode --

CM_TEST(shell_image, decodable_formats) {
    for (uint32_t f : {DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_B8G8R8X8_UNORM,
                       DXGI_FORMAT_BC1_UNORM, DXGI_FORMAT_BC2_UNORM, DXGI_FORMAT_BC3_UNORM, DXGI_FORMAT_BC4_UNORM,
                       DXGI_FORMAT_BC5_UNORM, DXGI_FORMAT_BC7_UNORM, DXGI_FORMAT_BC3_UNORM_SRGB})
        CHECK(shell::image_decodable(f));
    for (uint32_t f : {DXGI_FORMAT_BC6H_UF16, DXGI_FORMAT_B5G6R5_UNORM, DXGI_FORMAT_R8_UNORM, DXGI_FORMAT_UNKNOWN,
                       DXGI_FORMAT_R10G10B10A2_UNORM})
        CHECK_FALSE(shell::image_decodable(f));
}

CM_TEST(shell_image, rgba_payload_is_copied_row_by_row_at_its_pitch) {
    shell::ImageRaw raw;
    raw.dxgi_format = DXGI_FORMAT_R8G8B8A8_UNORM;
    raw.width = 2;
    raw.height = 2;
    raw.pitch = 12;  // four bytes of padding a row
    raw.data = {1, 2, 3, 4, 5, 6, 7, 8, 99, 99, 99, 99, 9, 10, 11, 12, 13, 14, 15, 16, 99, 99, 99, 99};
    raw.format = "RGBA8";
    shell::ImagePixels im;
    std::string why;
    CHECK(shell::image_decode(raw, im, why));
    CHECK(im.valid());
    CHECK_EQ(im.format, std::string("RGBA8"));
    CHECK(at(*im.rgba, 2, 1, 0) == (Px{5, 6, 7, 8}));
    CHECK(at(*im.rgba, 2, 0, 1) == (Px{9, 10, 11, 12}));
}

CM_TEST(shell_image, bgra_payload_swaps_red_and_blue_and_bgrx_is_opaque) {
    shell::ImageRaw raw;
    raw.dxgi_format = DXGI_FORMAT_B8G8R8A8_UNORM;
    raw.width = 1;
    raw.height = 1;
    raw.pitch = 4;
    raw.data = {30, 20, 10, 7};
    shell::ImagePixels im;
    std::string why;
    CHECK(shell::image_decode(raw, im, why));
    CHECK(at(*im.rgba, 1, 0, 0) == (Px{10, 20, 30, 7}));
    raw.dxgi_format = DXGI_FORMAT_B8G8R8X8_UNORM;
    CHECK(shell::image_decode(raw, im, why));
    CHECK(at(*im.rgba, 1, 0, 0) == (Px{10, 20, 30, 255}));
}

CM_TEST(shell_image, bc1_block_decodes_to_its_two_colours) {
    // One 4 x 4 block: colour0 = pure red (0xF800), colour1 = pure blue (0x001F),
    // and every pixel picks colour0 in the top two rows, colour1 below.
    shell::ImageRaw raw;
    raw.dxgi_format = DXGI_FORMAT_BC1_UNORM;
    raw.width = 4;
    raw.height = 4;
    raw.pitch = 8;
    raw.data = {0x00, 0xF8, 0x1F, 0x00, 0x00, 0x00, 0x55, 0x55};
    shell::ImagePixels im;
    std::string why;
    CHECK(shell::image_decode(raw, im, why));
    CHECK(im.valid());
    CHECK(at(*im.rgba, 4, 0, 0) == (Px{255, 0, 0, 255}));
    CHECK(at(*im.rgba, 4, 3, 1) == (Px{255, 0, 0, 255}));
    CHECK(at(*im.rgba, 4, 0, 2) == (Px{0, 0, 255, 255}));
    CHECK(at(*im.rgba, 4, 3, 3) == (Px{0, 0, 255, 255}));
}

CM_TEST(shell_image, bc4_is_red_alone_and_bc5_red_and_green) {
    // A BC4 block whose two end points are 200 and 200: every pixel 200.
    const std::vector<uint8_t> plane = {200, 200, 0, 0, 0, 0, 0, 0};
    shell::ImageRaw raw;
    raw.width = 4;
    raw.height = 4;
    raw.dxgi_format = DXGI_FORMAT_BC4_UNORM;
    raw.pitch = 8;
    raw.data = plane;
    shell::ImagePixels im;
    std::string why;
    CHECK(shell::image_decode(raw, im, why));
    CHECK(at(*im.rgba, 4, 2, 2) == (Px{200, 0, 0, 255}));

    std::vector<uint8_t> two = plane;                 // red plane: 200
    const std::vector<uint8_t> green = {50, 50, 0, 0, 0, 0, 0, 0};
    two.insert(two.end(), green.begin(), green.end());
    raw.dxgi_format = DXGI_FORMAT_BC5_UNORM;
    raw.pitch = 16;
    raw.data = two;
    CHECK(shell::image_decode(raw, im, why));
    CHECK(at(*im.rgba, 4, 1, 3) == (Px{200, 50, 0, 255}));
}

CM_TEST(shell_image, decode_refuses_what_it_cannot_read) {
    shell::ImagePixels im;
    std::string why;
    shell::ImageRaw raw;
    raw.width = 4;
    raw.height = 4;
    raw.dxgi_format = DXGI_FORMAT_BC6H_UF16;
    raw.data.assign(16, 0);
    CHECK_FALSE(shell::image_decode(raw, im, why));
    CHECK_FALSE(why.empty());
    CHECK_FALSE(im.valid());
    // A block image with too few blocks, an RGBA image with too few rows.
    raw.dxgi_format = DXGI_FORMAT_BC3_UNORM;
    raw.width = 8;
    CHECK_FALSE(shell::image_decode(raw, im, why));
    raw.dxgi_format = DXGI_FORMAT_R8G8B8A8_UNORM;
    raw.width = 4;
    raw.pitch = 16;
    CHECK_FALSE(shell::image_decode(raw, im, why));
    raw.width = 0;
    CHECK_FALSE(shell::image_decode(raw, im, why));
}

namespace {
/// A solid BC1 block of one RGB565 colour.
std::vector<uint8_t> bc1_solid(uint16_t c) {
    return {uint8_t(c), uint8_t(c >> 8), uint8_t(c), uint8_t(c >> 8), 0, 0, 0, 0};
}
} // namespace

CM_TEST(shell_image, block_rows_are_read_at_their_pitch) {
    // 8 x 8 BC1: red and green blocks above, blue and white below, each row of blocks
    // followed by 8 bytes of padding that must never be read as pixels.
    std::vector<uint8_t> padded, tight;
    const uint16_t colours[4] = {0xF800, 0x07E0, 0x001F, 0xFFFF};
    for (int row = 0; row < 2; ++row) {
        for (int col = 0; col < 2; ++col) {
            const auto b = bc1_solid(colours[row * 2 + col]);
            padded.insert(padded.end(), b.begin(), b.end());
            tight.insert(tight.end(), b.begin(), b.end());
        }
        padded.insert(padded.end(), 8, 0xAA);
    }
    shell::ImageRaw raw;
    raw.dxgi_format = DXGI_FORMAT_BC1_UNORM;
    raw.width = 8;
    raw.height = 8;
    raw.pitch = 24;
    raw.data = padded;
    shell::ImagePixels a, b;
    std::string why;
    CHECK(shell::image_decode(raw, a, why));
    raw.pitch = 16;
    raw.data = tight;
    CHECK(shell::image_decode(raw, b, why));
    CHECK(*a.rgba == *b.rgba);
    CHECK(at(*a.rgba, 8, 1, 1) == (Px{255, 0, 0, 255}));
    CHECK(at(*a.rgba, 8, 6, 2) == (Px{0, 255, 0, 255}));
    CHECK(at(*a.rgba, 8, 1, 5) == (Px{0, 0, 255, 255}));
    CHECK(at(*a.rgba, 8, 7, 7) == (Px{255, 255, 255, 255}));
    // A pitch of 0 means tight; one shorter than a row of blocks is refused.
    raw.pitch = 0;
    CHECK(shell::image_decode(raw, b, why));
    raw.pitch = 8;
    CHECK_FALSE(shell::image_decode(raw, b, why));
    CHECK_FALSE(why.empty());
    // The padded payload one byte short of its last row.
    raw.pitch = 24;
    raw.data.assign(padded.begin(), padded.begin() + 24 + 15);
    CHECK_FALSE(shell::image_decode(raw, b, why));
}

CM_TEST(shell_image, odd_sizes_decode_the_blocks_they_cover) {
    // 5 x 3: two blocks across, one down; the pixels past the size are dropped.
    shell::ImageRaw raw;
    raw.dxgi_format = DXGI_FORMAT_BC1_UNORM;
    raw.width = 5;
    raw.height = 3;
    raw.data = bc1_solid(0xF800);
    const auto green = bc1_solid(0x07E0);
    raw.data.insert(raw.data.end(), green.begin(), green.end());
    shell::ImagePixels im;
    std::string why;
    CHECK(shell::image_decode(raw, im, why));
    CHECK_EQ(im.width, 5);
    CHECK_EQ(im.height, 3);
    CHECK_EQ(im.rgba->size(), size_t(5 * 3 * 4));
    CHECK(at(*im.rgba, 5, 3, 2) == (Px{255, 0, 0, 255}));
    CHECK(at(*im.rgba, 5, 4, 0) == (Px{0, 255, 0, 255}));
    // One block too few.
    raw.data.resize(8);
    CHECK_FALSE(shell::image_decode(raw, im, why));
    // An RGBA pitch shorter than a row is refused rather than read as tight.
    shell::ImageRaw rgba;
    rgba.dxgi_format = DXGI_FORMAT_R8G8B8A8_UNORM;
    rgba.width = 3;
    rgba.height = 2;
    rgba.pitch = 8;
    rgba.data.assign(64, 1);
    CHECK_FALSE(shell::image_decode(rgba, im, why));
}

CM_TEST(shell_image, a_bc7_block_decodes_to_its_end_point) {
    // Mode 6 (one subset, RGBA 7.7.7.7 end points and a p-bit, 4-bit indices): both
    // end points (127, 0, 64, 127) with p-bit 0, every index 0, so every pixel is end
    // point 0 at 8 bits: (254, 0, 128, 254).
    std::vector<uint8_t> block(16, 0);
    size_t bit = 0;
    const auto put = [&](uint32_t v, int n) {
        for (int k = 0; k < n; ++k, ++bit)
            if ((v >> k) & 1) block[bit / 8] |= uint8_t(1u << (bit % 8));
    };
    put(1u << 6, 7);   // mode 6: six zero bits, then a one
    for (uint32_t c : {127u, 127u, 0u, 0u, 64u, 64u, 127u, 127u}) put(c, 7);
    shell::ImageRaw raw;
    raw.dxgi_format = DXGI_FORMAT_BC7_UNORM;
    raw.width = 4;
    raw.height = 4;
    raw.pitch = 16;
    raw.data = block;
    shell::ImagePixels im;
    std::string why;
    CHECK(shell::image_decode(raw, im, why));
    CHECK(at(*im.rgba, 4, 0, 0) == (Px{254, 0, 128, 254}));
    CHECK(at(*im.rgba, 4, 3, 3) == (Px{254, 0, 128, 254}));
}

// -------------------------------------------------------------------- view --

CM_TEST(shell_image, zoom_steps_walk_the_ladder_and_stop_at_its_ends) {
    CHECK_NEAR(shell::image_zoom_step(1.0f, 1), 1.5f, 1e-5);
    CHECK_NEAR(shell::image_zoom_step(1.0f, -1), 2.0f / 3, 1e-5);
    CHECK_NEAR(shell::image_zoom_step(8.0f, 1), 12.0f, 1e-5);
    // Between two rungs: the nearer rung in the direction asked.
    CHECK_NEAR(shell::image_zoom_step(1.2f, 1), 1.5f, 1e-5);
    CHECK_NEAR(shell::image_zoom_step(1.2f, -1), 1.0f, 1e-5);
    CHECK_NEAR(shell::image_zoom_step(0.41f, 1), 0.5f, 1e-5);
    // The ends.
    CHECK_NEAR(shell::image_zoom_step(shell::image_zoom_max(), 1), shell::image_zoom_max(), 1e-5);
    CHECK_NEAR(shell::image_zoom_step(shell::image_zoom_min(), -1), shell::image_zoom_min(), 1e-7);
    CHECK_NEAR(shell::image_zoom_max(), 64.0f, 1e-5);
    // Up and down again from a rung comes back to it.
    float z = 1.0f;
    for (int i = 0; i < 5; ++i) z = shell::image_zoom_step(z, 1);
    for (int i = 0; i < 5; ++i) z = shell::image_zoom_step(z, -1);
    CHECK_NEAR(z, 1.0f, 1e-5);
    // A zoom that is no zoom.
    CHECK_NEAR(shell::image_zoom_step(0.0f, 1), 1.0f, 1e-5);
}

CM_TEST(shell_image, fit_enlarges_by_whole_multiples_and_shrinks_exactly) {
    // A 76 x 69 icon in a 700 x 600 view: 8 times fits (608 x 552), 9 would too but 8 is the cap.
    CHECK_NEAR(shell::image_fit_zoom(76, 69, 700, 600), 8.0f, 1e-5);
    CHECK_NEAR(shell::image_fit_zoom(200, 100, 700, 600), 3.0f, 1e-5);
    CHECK_NEAR(shell::image_fit_zoom(500, 500, 700, 600), 1.0f, 1e-5);
    // Larger than the view: the exact fraction, the aspect kept.
    CHECK_NEAR(shell::image_fit_zoom(2048, 1024, 512, 512), 0.25f, 1e-5);
    CHECK_NEAR(shell::image_fit_zoom(1024, 4096, 512, 512), 0.125f, 1e-5);
    CHECK_NEAR(shell::image_fit_zoom(0, 10, 512, 512), 1.0f, 1e-5);
    CHECK_NEAR(shell::image_fit_zoom(10, 10, 0, 512), 1.0f, 1e-5);
}

CM_TEST(shell_image, label_and_checker) {
    CHECK_EQ(shell::image_label(76, 69, "JPEG"), std::string("76 \xC3\x97 69 \xC2\xB7 JPEG"));
    CHECK_EQ(shell::image_label(4, 8, ""), std::string("4 \xC3\x97 8"));
    const std::vector<uint8_t> t = shell::image_checker_tile(8, true);
    CHECK_EQ(t.size(), size_t(16 * 16 * 4));
    // Opposite corners match, neighbours differ, and it is opaque.
    CHECK_EQ(t[0], t[(15 * 16 + 15) * 4]);
    CHECK_NE(t[0], t[8 * 4]);
    CHECK_EQ(t[3], uint8_t(255));
    CHECK_NE(shell::image_checker_tile(8, false)[0], t[0]);
}

// -------------------------------------------------------------- background --

/// HKEY_CURRENT_USER is a scratch key while this lives, so the user's own settings are
/// neither read nor written.
struct ScratchUserKey {
    ScratchUserKey() : name(L"Software\\castlemist_test_" + std::to_wstring(GetCurrentProcessId())) {
        ok = RegCreateKeyExW(HKEY_CURRENT_USER, name.c_str(), 0, nullptr, REG_OPTION_VOLATILE, KEY_ALL_ACCESS, nullptr,
                             &key, nullptr) == ERROR_SUCCESS &&
             RegOverridePredefKey(HKEY_CURRENT_USER, key) == ERROR_SUCCESS;
        // write_ui_pref_*() makes a lasting key, which a volatile one cannot hold.
        HKEY sub = nullptr;
        ok = ok && RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\castlemist", 0, nullptr, REG_OPTION_VOLATILE,
                                   KEY_ALL_ACCESS, nullptr, &sub, nullptr) == ERROR_SUCCESS;
        if (sub) RegCloseKey(sub);
    }
    ~ScratchUserKey() {
        RegOverridePredefKey(HKEY_CURRENT_USER, nullptr);
        if (key) RegCloseKey(key);
        RegDeleteTreeW(HKEY_CURRENT_USER, name.c_str());
    }
    ScratchUserKey(const ScratchUserKey&) = delete;
    ScratchUserKey& operator=(const ScratchUserKey&) = delete;
    std::wstring name;
    HKEY key = nullptr;
    bool ok = false;
};

CM_TEST(shell_image, background_is_kept_and_a_bad_value_is_the_checker) {
    const shell::ImageBackground plain;
    CHECK_EQ(plain.kind, 0);
    const shell::ImageBackground teal{3, 0x12AB9F};
    CHECK(shell::image_background_unpack(shell::image_background_pack(teal)) == teal);
    // The colour stays when another background is chosen.
    const shell::ImageBackground white{2, 0x12AB9F};
    CHECK(shell::image_background_unpack(shell::image_background_pack(white)) == white);
    CHECK(shell::image_background_unpack(std::nullopt) == plain);
    CHECK(shell::image_background_unpack(0x04FF0000u) == plain);
    CHECK(shell::image_background_unpack(0xFFFFFFFFu) == plain);

    const ScratchUserKey scratch;
    CHECK(scratch.ok);
    if (!scratch.ok) return;
    CHECK(shell::image_background_load() == plain);          // nothing saved yet
    shell::image_background_save(teal);
    CHECK(shell::image_background_load() == teal);
    const DWORD bad = 0x77123456;
    CHECK_EQ(RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\castlemist", L"ShellImageBackground", REG_DWORD, &bad,
                             sizeof bad), LSTATUS{ERROR_SUCCESS});
    CHECK(shell::image_background_load() == plain);
    const wchar_t text[] = L"red";                           // not even a number
    CHECK_EQ(RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\castlemist", L"ShellImageBackground", REG_SZ, text,
                             sizeof text), LSTATUS{ERROR_SUCCESS});
    CHECK(shell::image_background_load() == plain);
}

} // namespace

// ------------------------------------------------------------- the registry --

// An image the shell decodes goes to its own viewer; any other stays classic. A text
// goes to the text viewer only when the bridge says so.
CM_TEST(shell_image, registry_sends_decodable_images_and_texts_to_the_shell_viewers) {
    auto pick = [](shell::EntryFacts f) { return std::string(shell::pick_viewer(f).id); };
    shell::EntryFacts f;
    f.loaded = true;
    f.kind = ::PreviewKind::Image;
    CHECK_EQ(pick(f), "image");
    f.image_cpu = true;
    CHECK_EQ(pick(f), "image.view");
    CHECK(shell::pick_viewer(f).host == shell::ViewerHost::SlintCard);
    f.pimg_atlas = true;
    CHECK_EQ(pick(f), "image.atlas.view");
    f.image_cpu = false;
    CHECK_EQ(pick(f), "image.atlas");
    f = {};
    f.loaded = true;
    f.kind = ::PreviewKind::Text;
    CHECK_EQ(pick(f), "text");
    f.text_view = true;
    CHECK_EQ(pick(f), "text.view");
    CHECK(shell::pick_viewer(f).host == shell::ViewerHost::SlintCard);
    // The facts say "image" only for an image: a model never takes the image viewer.
    f = {};
    f.loaded = true;
    f.kind = ::PreviewKind::Model;
    f.has_model = true;
    f.image_cpu = true;
    CHECK_EQ(pick(f), "model.d3d11");
}
