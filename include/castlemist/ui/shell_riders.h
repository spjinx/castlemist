/// @file
/// @brief The model viewer's riders: who sits on the mount or the chair on show.
///
/// A small session behind the Inspect panel's Rider part (src/shell/shell_riders.cpp). Reading who
/// sits where and putting the body together happen on a worker; the riders then go on both 3D views
/// (castlemist/render/riders.h, gw2bgfx_view.h). The model on show stays the bare mount: its parts,
/// clip list and exports do not change.
///
/// UI thread, but for what Env says.

#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "castlemist/character/manifest.h"
#include "castlemist/extract/rider_scene.h"
#include "castlemist/ripper/assemble.h"
#include "castlemist/ripper/riders.h"
#include "castlemist/ui/shell_anim.h"

namespace castlemist::ui::shell {

/// Nobody, the character on show in Character Creation, or 2 + race * 2 + sex (ripper/riders.h).
enum class RiderWho : int { Nobody = 0, Mine = 1, First = 2 };
inline constexpr int kRiderChoices = 12;
std::string rider_choice_label(int who);

struct RiderState {
    bool offered = false;     ///< the model on show has a seat bone
    int who = 0;              ///< picked; kept from one mount to the next
    bool all_seats = true;
    size_t seats = 0;         ///< for people, once read; 0 = not known yet
    bool busy = false;
    std::string note;         ///< one short line, "" = nothing to say
    friend bool operator==(const RiderState&, const RiderState&) = default;
};

/// The clip a mount or a chair stands still with (`ummidle`, or what the chair's own list starts with).
struct RiderSeated {
    std::shared_ptr<const castlemist::extract::RiderScene> scene;
    size_t seats = 0;
    int idle = -1;            ///< of the model on show, -1 = none
    std::string error;
};

class RiderSession {
public:
    explicit RiderSession(std::string dat_path);
    ~RiderSession();
    RiderSession(const RiderSession&) = delete;
    RiderSession& operator=(const RiderSession&) = delete;

    /// Ten times a second while a model is on show: follows the model, and puts the riders on a view
    /// that lost them. @p start_clip is called with the idle's number when riders come on a model at rest.
    void refresh(const std::function<void(int clip)>& start_clip);
    void pick(int who);              ///< again for Mine: the character as it is now
    void set_all_seats(bool all);
    const RiderState& state() const;
    /// Nothing is read and the riders asked for are on.
    bool settled() const;

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

/// Character Creation offers its character while its window is open; an empty @p give takes it back.
/// @p owner tells two windows apart: the last one opened counts.
using RiderPerson = std::function<bool(castlemist::character::CharacterManifest& manifest, castlemist::ripper::AssemblyOptions& look)>;
void offer_rider(const void* owner, RiderPerson give);
/// The character offered now, ready to sit down; nullopt while there is none.
std::optional<castlemist::ripper::RiderWish> offered_rider();

} // namespace castlemist::ui::shell
