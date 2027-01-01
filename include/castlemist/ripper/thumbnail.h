#ifndef CASTLEMIST_RIPPER_THUMBNAIL_H
#define CASTLEMIST_RIPPER_THUMBNAIL_H

// A tiny CPU renderer for picker thumbnails: a model drawn textured (its
// materials' diffuse textures, alpha-tested like the export's MASK), lit by one
// light, framed to fill the image. Enough to tell faces, hair styles and ears
// apart at a glance -- not a preview renderer.

#include <array>

#include "castlemist/extract/model_types.h"
#include "castlemist/ripper/atlas.h"

namespace castlemist::ripper {

struct ThumbnailView {
    /// Camera basis in model space: `right` and `up` span the image, the camera
    /// looks along `forward` (into the screen). Default: a GW2 character's front
    /// (models stand along -Z and face -Y).
    std::array<float, 3> right{1, 0, 0}, up{0, 0, -1}, forward{0, 1, 0};
    float margin = 0.06f;                          // of the image, each side
    std::array<uint8_t, 4> background{118, 118, 128, 255};  // mid grey: dark hair stays visible
    bool alpha_test = true;  // disable to inspect the RGB of a masked texture
    /// false: frame every vertex, drawn or not, so tiles of one body keep their place
    /// whatever is hidden (the character tiles). true: frame only what gets drawn, and
    /// leave out a few far-away stray vertices or scraps (the material viewer). A lone
    /// point more than twice the model's size away counts as stray, a real needle too.
    bool frame_drawn = false;
    /// Seen by an eye in the model's own space instead, through a lens of this half opening
    /// (its tangent): nothing is framed then, the lens says what is in the picture.
    std::array<float, 3> eye{0, 0, 0};
    float half_tan = 0;
};

/// A camera looking along `forward` (model space), kept upright (`world_up`; GW2
/// models' up is -Z); right = up x forward, which keeps the default front view
/// unmirrored.
ThumbnailView view_along(std::array<float, 3> forward, std::array<float, 3> world_up = {0, 0, -1});

/// Character views: head-on, from the side (the +X ear), and three-quarter
/// from above (turned 45 degrees, looking 35 degrees down).
ThumbnailView front_view();
ThumbnailView side_view();
ThumbnailView three_quarter_top_view();

/// Renders every mesh of `model` into a `size` x `size` RGBA image.
ImageRgba render_thumbnail(const ModelPreview& model, int size, const ThumbnailView& view = {});

/// The model as the game draws its portrait (extract/portrait_camera.h): from its own portrait
/// points, in the pose they are made for. An empty picture (w = 0) for a model without points.
/// @p index: 0 = seen from its left, 1 = from its right.
ImageRgba render_portrait(const ModelPreview& model, int size, int index = 0, ThumbnailView view = {});

/// Which models a list shows by their head. NotMounts: a model with a seat (may_have_seat()) is drawn whole.
enum class ListHead { None, NotMounts, All };

/// The picture of a model file for a list: its portrait when @p head lets it and the file has portrait
/// points and something where the head is (a glove has the points too), else all of it, three-quarter from above.
ImageRgba render_list_picture(const ModelPreview& model, int size, ListHead head = ListHead::NotMounts);

/// The tile for a choice the dat has no model for: the thumbnail background
/// with a dim diagonal cross, `size` x `size`.
ImageRgba missing_thumbnail(int size, const ThumbnailView& view = {});

/// Whether `tile` is that crossed-out tile: a choice that cannot be picked.
bool is_missing_thumbnail(const ImageRgba& tile);

/// For a preview renderer that draws no emissive textures: every material with
/// an emissiveTex gets a new diffuse texture, the diffuse plus the glow
/// (clamped), so the glow colour and intensity show. Returns how many
/// materials changed. The export keeps them apart.
int glow_into_diffuse(ModelPreview& model);

} // namespace castlemist::ripper

#endif // CASTLEMIST_RIPPER_THUMBNAIL_H
