/// @file
/// @brief What the Map window's Shadows button shows: the map's baked sun shadow (format/map_shadow.h), read on a
///        worker thread the first time the button is on and handed to the view (WorldView::set_shadow_map).
///
/// Every member runs on the UI thread.
///
/// @warning Not a public header -- internal to `src/ui/` (and its tests).

#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "castlemist/native/gw2dat.h"
#include "castlemist/render/world_view.h"
#include "castlemist/world/world_scene.h"

namespace castlemist::ui {

/// Unasked: the map has a shadow file, not read yet (or the map is still loading). None: the map has none.
enum class MapWinShadowState { Unasked, None, Reading, Failed, Ready };
/// @brief The Shadows button's tooltip.
std::wstring mapwin_shadow_tip(MapWinShadowState state);
/// @brief The Shadows toggle a new window starts with from the saved MapWindowShadows preference: on when unset.
bool mapwin_shadows_from_pref(std::optional<unsigned long> stored);

/// @brief Reads shadow file @p file of @p dat into @p out. Returns why it cannot be, or "". @p stop: given up.
std::string read_shadow_map(Gw2Dat& dat, uint32_t file, castlemist::render::WorldShadowMap& out, const std::function<bool()>& stop = {});

class MapWinShadows {
public:
    explicit MapWinShadows(uint64_t gen);
    ~MapWinShadows();
    MapWinShadows(const MapWinShadows&) = delete;
    MapWinShadows& operator=(const MapWinShadows&) = delete;

    /// Every frame. @p on: the button. Reads once it is on and the world is in, and hands the view the picture.
    /// True: the view has to draw again.
    bool tick(castlemist::render::WorldView& view, bool on, const std::shared_ptr<const castlemist::world::WorldScene>& scene,
              const std::shared_ptr<Gw2Dat>& dat);
    /// A new device: the picture is read again, it was let go once the old one had it.
    void device_reset();

    MapWinShadowState state() const { return state_; }
    /// Nothing more comes: drawn, or it cannot be.
    bool settled() const { return state_ == MapWinShadowState::None || state_ == MapWinShadowState::Failed || state_ == MapWinShadowState::Ready; }
    double seconds() const { return seconds_; }   ///< the reading, on its thread

private:
    struct Shared;
    std::shared_ptr<Shared> shared_;
    uint64_t gen_ = 0;
    MapWinShadowState state_ = MapWinShadowState::Unasked;
    bool on_ = false;
    double seconds_ = 0;
};

} // namespace castlemist::ui
