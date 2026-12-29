#ifndef GW2_D3D_RENDERER_H
#define GW2_D3D_RENDERER_H

#include <cstddef>
#include <cstdint>
#include <windows.h>

namespace castlemist::gfx {

/// Creates the D3D11 device/swapchain bound to this child window's client
/// area. Returns false if D3D11 initialization failed.
bool initialize(HWND target_window);

void shutdown();

/// The graphics device was taken away (driver update, sleep, reset): nothing is drawn until
/// recover_device(), which starts over on a new one with no picture. False: there is none.
bool device_lost();
bool recover_device(HWND window);

/// Call from the host window's WM_SIZE (or equivalent) handler. Resizes the swap
/// chain's buffers only when the size changed: true when it did (the caller then
/// renders, or the old frame shows stretched), false for a same-size call, a
/// zero size or no swap chain, which leave the buffers and the frame alone.
bool on_resize(int width, int height);

/// Uploads a single-mip BCn (BC1-BC7) compressed texture; it will be drawn
/// letterboxed (aspect-ratio preserved) on the next render(). width/height are
/// the texture's true dimensions (need not be a multiple of 4 -- D3D11 pads
/// the block grid internally for the base mip level); sys_mem_pitch is the
/// block-row byte pitch, e.g. from castlemist::dds::DdsInfo::sys_mem_pitch.
/// data_size is the length of data: a payload shorter than the top mip it
/// describes (texture_span.h texture_span_fits) is refused, and the view cleared.
void set_texture(uint32_t dxgi_format, uint32_t width, uint32_t height, uint32_t sys_mem_pitch, const uint8_t* data,
                 size_t data_size);

/// Drops the current texture; render() will just clear to the background color.
void clear_texture();

/// Video streaming: creates (or reuses, when the size matches) a DYNAMIC BGRA8
/// texture of `width` x `height` and makes it the drawn surface, then uploads one
/// frame per update_video() call. Unlike set_texture -- which builds an IMMUTABLE
/// texture and would mean a fresh allocation 30 times a second -- this maps the
/// same resource every frame. Frames are top-down, `pitch` bytes per row.
bool begin_video(uint32_t width, uint32_t height);
void update_video(const uint8_t* bgra, uint32_t pitch);

/// Adjusts the sampled UV rectangle: uv' = 0.5 + (uv - 0.5) / zoom + pan.
/// zoom > 1 magnifies; pan is in UV units (same units regardless of zoom), so
/// panning feels consistent to the mouse whether zoomed in or out.
void set_view(float zoom, float pan_x, float pan_y);

/// Back to zoom=1, pan=(0,0) -- i.e. today's default letterboxed fit. Leaves
/// rotation untouched (rotation is an independent, explicit user choice).
void reset_view();

/// Rotates the displayed image by 90 degrees * quarter_turns (mod 4,
/// clockwise). The letterbox aspect ratio is recomputed for 90/270 so a
/// non-square image still fits its pane correctly when rotated on its side.
void set_rotation(int quarter_turns);

/// Preview alpha handling. When true (default), transparent texels are composited
/// over a checkerboard so a texture's don't-care colour under alpha==0 (often flat
/// red on ArenaNet decals) is not shown. When false, RGB is drawn as-is, ignoring
/// the alpha channel (useful for inspecting mask/data textures). Video frames are
/// always drawn as opaque RGB, whatever this and set_channel() say.
void set_alpha_aware(bool on);
bool alpha_aware();

/// Which channel the preview shows: 0 = RGB (honouring set_alpha_aware), or
/// 1/2/3/4 = R/G/B/A alone as opaque greyscale -- for reading mask, shine and
/// metal data. Out-of-range values mean RGB.
void set_channel(int channel);
int channel();

void render();

} // namespace castlemist::gfx

#endif // GW2_D3D_RENDERER_H
