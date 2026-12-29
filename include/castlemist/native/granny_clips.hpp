// granny_clips.hpp -- the production decode of a model's animation clips.
//
// Every place that turns gw2model's AnimClip list into playable Granny clips
// (the model preview, the animation-only description, the "Game 1:1" view)
// goes through here, so they all decode each blob at its own pointer width and
// split the results the same way: playable clips in source order, and one
// ClipFault per malformed blob naming the clip (token, bank) and the decoder's
// first fault. Empty and absent clips are neither: there is nothing to play and
// nothing wrong (granny_anim.hpp, Status).
#ifndef GRANNY_CLIPS_HPP
#define GRANNY_CLIPS_HPP

#include <cstdint>
#include <cstdio>
#include <exception>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "castlemist/native/granny_anim.hpp"
#include "castlemist/native/gw2model.hpp"

namespace castlemist::granny {

// Decode one clip's blob with the width its packfile declared (AnimClip::ptrSize).
inline Anim decodeClip(const model::AnimClip& c) {
    return parse(c.rawGranny.data(), c.rawGranny.size(), c.ptrSize);
}

// A clip whose blob decoded Malformed: which clip, and why.
struct ClipFault {
    size_t source = 0;        // index in the AnimClip list it came from
    uint64_t token = 0;       // the clip's token64
    uint32_t bankFileId = 0;  // 0 = the model's own bank, else the imported file
    std::string name;         // clip name from the blob header, when it could be read
    std::string message;      // the decoder's first fault ("<path>: <what>")
};

// "clip 0x<token> (bank <id>): <fault>" -- one line, ASCII, for logs and panels.
inline std::string describe(const ClipFault& f) {
    char head[96];
    std::snprintf(head, sizeof head, "clip 0x%016llx (bank %u): ", (unsigned long long)f.token, f.bankFileId);
    return head + f.message;
}

// The playable clips of `clips`, in source order, and the faults of the
// malformed ones. `source[i]` is the AnimClip index playable[i] came from.
struct DecodedClips {
    std::vector<Anim> playable;
    std::vector<size_t> source;
    std::vector<ClipFault> faults;
};

// `each`, when given, decodes them on several threads (model::EachIndex); the result is the same.
inline DecodedClips decodeClips(const std::vector<model::AnimClip>& clips, const model::EachIndex& each = {}) {
    DecodedClips out;
    std::vector<std::optional<Anim>> ahead(each ? clips.size() : 0);
    if (each)
        each(clips.size(), [&](size_t i) {
            try { if (!clips[i].rawGranny.empty()) ahead[i] = decodeClip(clips[i]); }
            catch (const std::exception&) {}   // decoded again below, where it may throw
        });
    for (size_t i = 0; i < clips.size(); ++i) {
        const model::AnimClip& c = clips[i];
        if (c.rawGranny.empty()) continue;
        Anim a = i < ahead.size() && ahead[i] ? std::move(*ahead[i]) : decodeClip(c);
        if (a.valid) {
            out.playable.push_back(std::move(a));
            out.source.push_back(i);
        } else if (a.status == Status::Malformed) {
            out.faults.push_back({i, c.token, c.bankFileId, a.name, a.error});
        }
    }
    return out;
}

} // namespace castlemist::granny
#endif // GRANNY_CLIPS_HPP
