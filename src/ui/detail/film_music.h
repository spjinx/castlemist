/// @file
/// @brief The music a scene plays beside its film, for the video player (video_ui.cpp).
/// @warning Not a public header -- internal to `src/ui/`.
#pragma once

namespace castlemist::ui {

/// From the video's timer: the music goes with the film.
void tick_film_music();
/// Before something that holds the window up for long, as a far seek does. The next tick starts it at the right place.
void hush_film_music();

} // namespace castlemist::ui
