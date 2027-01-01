/// @file
/// @brief What shiny things on a map mirror: the map's small pictures of the surroundings (`cube` chunk). One picture
///        for the whole view, that of the point next to the camera, mixed between day and night
///        (docs/research/gw2-engine-map-parts.md §4).
///
/// Everything up to WorldMirror works without Direct3D.
///
/// @warning Not a public header -- internal to `src/render/`.
#pragma once

#include "castlemist/native/gw2model.hpp"

#include <array>
#include <cstdint>
#include <d3d11.h>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include <wrl/client.h>

namespace castlemist::render {

/// Points a side of a mirror picture, and its stored sizes (64, 32, 16, 8). The game takes no other.
inline constexpr int kMirrorSide = 64, kMirrorLevels = 4;
/// How long the game takes to change over to another point's picture, in seconds.
inline constexpr float kMirrorFade = 10.0f;

/// @brief One picture as the file has it: six sides (+x, -x, +y, -y, +z, -z in map space, where z points down), each with
///        its sizes from large to small, 4 bytes a point (blue, green, red, and the number the shader divides by).
using MirrorPicture = std::vector<uint8_t>;
/// The bytes of a MirrorPicture, and of the sizes of one side before @p level.
constexpr size_t mirror_level_offset(int level) {
    size_t o = 0;
    for (int l = 0; l < level; ++l) o += static_cast<size_t>(kMirrorSide >> l) * static_cast<size_t>(kMirrorSide >> l) * 4;
    return o;
}
inline constexpr size_t kMirrorBytes = 6 * mirror_level_offset(kMirrorLevels);

/// @brief Reads the DDS file @p dds. Empty with the reason in @p why when it is not such a picture. A file with the large
///        size alone (6 of 13,392) gets the small ones made from it.
MirrorPicture read_mirror_picture(const std::vector<uint8_t>& dds, std::string& why);

/// @brief The zone whose own points count at @p p, by its number (MapEnvZone::guid): the one that counts most there, and at
///        least half; 0: none.
uint64_t mirror_zone(const castlemist::model::Extractor::MapSky& sky, const float p[3]);

/// @brief The point of @p points the game uses with the camera at @p eye in zone @p zone; -1: none. Only points with a
///        picture for day and one for night. Those of the zone come first, and those of other zones never count. Then the
///        nearest: among the points in the squares of 9,216 units that 10,000 units around the camera touch, and when
///        those are empty among all.
int mirror_point(const std::vector<castlemist::model::Extractor::MapCubeMaps::Sample>& points, const float eye[3], uint64_t zone);

/// The day and the night picture of a point.
struct MirrorPair {
    MirrorPicture day, night;
};
/// @brief @p to and @p from mixed: @p left of the change is still to come (1 all @p from, 0 all @p to), at day weight
///        @p day. Byte by byte in every size, as the client does it.
void mix_mirror(const MirrorPair& from, const MirrorPair& to, float left, float day, MirrorPicture& out);

/// @brief Which two points show, and how far the change is. The first point shows at once; after that each change takes
///        kMirrorFade seconds, and a change that began is finished before the next.
struct MirrorChange {
    int from = -1, to = -1;   ///< `to` -1: no change under way
    float left = 0;           ///< seconds
    /// The next frame, @p seconds after the last, with @p want the point to show (its pictures are read).
    void step(int want, float seconds);
    float share() const { return to < 0 ? 0.0f : left / kMirrorFade; }   ///< mix_mirror's `left`
};

/// @brief The mirror picture of the Map Window's frames.
class WorldMirror {
public:
    /// The bytes of a file; called on a thread of its own.
    using Read = std::function<std::vector<uint8_t>(uint32_t)>;

    /// @brief The points of a map. Another map drops what was read.
    void set(const castlemist::model::Extractor::MapCubeMaps& maps);
    void read_with(Read read) { read_ = std::move(read); }
    /// @brief The picture for a frame with the camera at @p eye, day weight @p day, at @p now seconds. Null: the map has
    ///        none, or the first is still being read.
    ID3D11ShaderResourceView* frame(ID3D11Device* dev, ID3D11DeviceContext* ctx, const castlemist::model::Extractor::MapSky& sky,
                                    const float eye[3], float day, double now);

    /// @brief The picture for @p eye at once: read here, without a change over. For a shot.
    void settle(const castlemist::model::Extractor::MapSky& sky, const float eye[3]);

    bool busy() const { return reading_ != nullptr || change_.to >= 0; }   ///< another frame will show something else
    bool reading() const { return reading_ != nullptr; }
    int points() const { return usable_; }          ///< with both pictures
    int point() const { return change_.to >= 0 ? change_.to : change_.from; }   ///< the one shown, or on its way; -1: none
    size_t bytes() const { return kept_.size() * 2 * kMirrorBytes + (srv_ ? kMirrorBytes : 0); }
    float ms() const { return ms_; }                ///< what the last frame's picture took

private:
    struct Job;
    struct Kept {
        std::shared_ptr<const MirrorPair> pair;
        uint64_t used = 0;
    };
    void take_job();
    std::shared_ptr<Job> job_of(int point) const;
    void start_job(int point);
    static void read_pair(Job& job, const Read& read);
    bool upload(ID3D11Device* dev, ID3D11DeviceContext* ctx);

    std::vector<castlemist::model::Extractor::MapCubeMaps::Sample> points_;
    int usable_ = 0;
    Read read_;
    std::shared_ptr<Job> reading_;
    std::map<int, Kept> kept_;   ///< the pairs read last
    uint64_t frames_ = 0;
    MirrorChange change_;
    float eye_[3] = {0, 0, 0};
    double last_ = -1;
    std::array<float, 4> drawn_{-1, -1, -1, -1};   ///< from, to, share, day of the picture in the texture
    MirrorPicture mixed_;
    float ms_ = 0;
    ID3D11Device* made_ = nullptr;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> tex_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv_;
};

} // namespace castlemist::render
