/// @file
/// @brief Which of a sound's files plays next, and how a random volume or pitch is drawn, as the
///        game does both (docs/research/gw2-engine-sound.md, chapter 7).
/// @ingroup media
///
/// The one place for these rules: a model's sounds (extract/sound_pick.h), the Map window's mixer
/// (media/loop_mixer.h) and the music player use it.

#pragma once

#include <cstddef>
#include <functional>
#include <random>
#include <vector>

namespace castlemist::snd {

/// @brief The memory of one sound: the file it played last, and what is left of its deck.
class SoundDeck {
public:
    /// The place in @p weights of the file that plays now; -1 with no files. @p mode is the sound's
    /// iterate mode: 0 by weight, never the last one again; 1 in order; 2 all once, then shuffled anew,
    /// not starting with the last; 3 the same, the first round starting with the first file; 4 the first
    /// file once, then a deck of the others. Another number of files begins anew.
    int next(const std::vector<double>& weights, int mode, std::minstd_rand& random);
    /// The files changed places: @p to[i] is where file i is now, -1 = gone. @p files: how many there are now.
    void move(const std::vector<int>& to, size_t files);
    int last() const { return last_; }

private:
    void shuffle(bool without_first, std::minstd_rand& random);

    size_t files_ = 0;
    int last_ = -1;
    std::vector<int> left_;   ///< the next one at the back
    bool begun_ = false;
};

/// @brief A value from @p lo to @p hi. @p bias: 0 even, 1 mostly low, 2 mostly the middle, 3 mostly high, 4 mostly
///        the two ends. @p even gives even numbers from 0 to 1.
float draw_between(float lo, float hi, int bias, const std::function<float()>& even);

} // namespace castlemist::snd
