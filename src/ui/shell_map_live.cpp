/// @file
/// @brief The Map window's Follow me for the shell (castlemist/ui/shell_map_live.h).

#include "castlemist/ui/shell_map_live.h"

#include "detail/app_state.h"
#include "detail/map_window.h"
#include "detail/map_window_live.h"

namespace castlemist::ui::shell {

MapLive map_live() {
    MapLive out;
    const MapWinLive* m = mapwin_live();
    if (!m) return out;
    out.follow = static_cast<int>(m->follow());
    out.words = wide_to_utf8(m->words());
    if (m->other_file()) out.other = m->other_name();
    return out;
}

void map_live_pick(int follow) { mapwin_set_follow(follow); }
void map_live_open() { mapwin_open_live_map(); }

} // namespace castlemist::ui::shell
