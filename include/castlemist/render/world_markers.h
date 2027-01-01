/// @file
/// @brief Signs over the world view: an icon and a name at a place on the map, and lines on the ground.
/// @ingroup render
///
/// It knows places, pictures and words, not what they mean: the Map window fills it with the world
/// map's markers (ui/detail/map_window_markers.h), and anything else with a place on the map can be
/// put in a set the same way.
///
/// An icon keeps its size on the screen, so it shows from across the map, past the far plane too; it
/// stands a little above its place on a thin stem. One that is behind something is drawn faintly.
/// Where there is no room the nearer sign stays.

#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11RenderTargetView;
struct ID3D11DepthStencilView;
struct ID3D11ShaderResourceView;

namespace castlemist::render {

struct WorldMarkerIcon {
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;   ///< straight alpha; empty: could not be read, so only the name shows
};

struct WorldMarker {
    float pos[3] = {};      ///< map space (up = -Z)
    int icon = -1;          ///< place in WorldMarkerSet::icons; -1: a name alone, for a wide place, seen from far
    uint8_t kind = 0;       ///< bit of WorldMarkerLook::kinds
    float weight = 1;       ///< above 1 it counts as nearer where there is no room for all
    std::wstring label;     ///< "": it has no name
    bool quiet = false;     ///< it shows only while it is hovered or chosen, as its lines do
    bool near_too = false;  ///< a name alone that shows from near too, right over its place
};

/// A line on the ground. It is drawn faintly where something is in front of it.
/// Thousands of pieces of one look go in one line with `apart`, which costs two draw calls; the pointer finds
/// a piece by a `quiet` line of its own, which costs none until it is hovered.
struct WorldMarkerLine {
    int marker = -1;        ///< the marker it belongs to: bright with it
    uint8_t kind = 0;
    float color[3] = {1, 1, 1};
    std::vector<std::array<float, 3>> points;
    bool apart = false;     ///< each two points are a piece of their own; twice the same point is a dot
    bool quiet = false;     ///< drawn only while its marker is hovered or chosen, and what line_at finds
    float width = 1;        ///< of the usual width
    float strength = 0.5f;  ///< how solid it is while it is not bright
};

struct WorldMarkerSet {
    std::vector<WorldMarkerIcon> icons;
    std::vector<WorldMarker> markers;
    std::vector<WorldMarkerLine> lines;
};

struct WorldMarkerLook {
    uint32_t kinds = ~0u;
    int hover = -1, chosen = -1;   ///< these two show their name, and show with their kind off too
    float scale = 1;               ///< of the screen: 1.5 at 150 %
};

/// Where a marker is on the screen, in pixels.
struct WorldMarkerSpot {
    int marker = 0;
    float x = 0, y = 0;            ///< the icon's middle; a name alone: the name's
    float foot_x = 0, foot_y = 0;  ///< the place itself
    float size = 0;                ///< the icon's side; 0: a name alone
    float depth = 0;               ///< along the view direction
    float alpha = 1;
    bool label = false;
    float lx = 0, ly = 0, lw = 0, lh = 0;   ///< the name's box
};

/// @brief Which markers of @p set show and where, in the order they are drawn (the most important last).
/// @param viewProj row-vector, 16 floats. @param measure a name's width and height in pixels.
std::vector<WorldMarkerSpot> lay_out_markers(const WorldMarkerSet& set, const float viewProj[16], const float eye[3], int width, int height,
                                             const WorldMarkerLook& look, const std::function<std::array<float, 2>(const std::wstring&)>& measure);

/// @brief The marker of @p spots (as drawn) at pixel (@p x, @p y), or -1.
int marker_at(const std::vector<WorldMarkerSpot>& spots, float x, float y);

/// @brief The marker of the quiet line at pixel (@p x, @p y), or -1: a dot before a line, then the nearer one.
int line_at(const WorldMarkerSet& set, const float viewProj[16], const float eye[3], int width, int height, const WorldMarkerLook& look, float x,
            float y);

/// @brief The signs of one WorldView (WorldView::markers). They go with the view's device: after
///        WorldView::create() set them again. Call everything on the thread that renders.
class WorldMarkers {
public:
    WorldMarkers();
    ~WorldMarkers();
    WorldMarkers(const WorldMarkers&) = delete;
    WorldMarkers& operator=(const WorldMarkers&) = delete;

    void set(std::shared_ptr<const WorldMarkerSet> set);   ///< null: none
    void set_look(const WorldMarkerLook& look);
    /// Words at the top of the view (the area the camera is in; "" for none), and the marker whose
    /// lines are bright with them, or -1.
    void set_banner(const std::wstring& text, int marker = -1);
    void show(bool on);
    bool shown() const;
    /// The marker of the last frame at a pixel, or -1: a sign, else a quiet line.
    int pick(int x, int y) const;
    const std::vector<WorldMarkerSpot>& spots() const;

    struct Frame {
        ID3D11Device* dev = nullptr;
        ID3D11DeviceContext* ctx = nullptr;
        ID3D11RenderTargetView* target = nullptr;
        ID3D11DepthStencilView* depth = nullptr;
        ID3D11ShaderResourceView* depthView = nullptr;   ///< the same buffer, to read
        const float* viewProj = nullptr;                 ///< 16, row-vector
        const float* eye = nullptr;
        float nearDist = 1, farDist = 1;
        int width = 1, height = 1;
    };
    /// Draws over the finished frame and leaves @p f's target and depth bound. @return the draw calls.
    int draw(const Frame& f);

private:
    struct Impl;
    std::unique_ptr<Impl> i_;
};

} // namespace castlemist::render
