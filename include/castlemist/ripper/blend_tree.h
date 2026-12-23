/// @file
/// @brief A proposed blend tree for a model's clips: which clips belong together, read
///        from their names alone.
/// @ingroup ripper
///
/// PROPOSED, not stored. The game's file lists clips by name; what mixes with what is in
/// other files (the machines of the `anic` file, the blend tree objects of the content)
/// and never per model. This tree goes by stance, then what the clip is for, then
/// walk / run / sprint, then the direction: the inputs the Unity export's locomotion
/// controller mixes the same clips by (there in one 2D tree over the velocity).
///
/// The names. A clip's token has twelve letter places. For a character's own clips the
/// first is the stance (`u` unarmed, else a weapon's letter), the second where it is
/// (`g` ground, `a` air, `w` water), the third what it is (`m` move, `t` the step from one
/// to another, `a` / `c` / `r` attacks, `h` hit, `d` death, `e` emote, `i` / `u` use), the
/// last two the direction (f b l r) and a mark. The number behind the name is a part: 4 the
/// start, 8 the loop, 12 the end. The states of the game's animation machines play these
/// names under names of their own ("Ground Run Forward" plays `?gmrun    f`): what this unit
/// calls them agrees with that, checked on the archive (tests/test_ui_shell_blend_dat.cpp).
/// Names that follow no such rule go to "Other", as they are.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace castlemist::ripper {

/// A clip, as far as the tree needs it.
struct BlendClip {
    uint64_t token = 0;   ///< its name token; 0 = it only has a plain name
    std::string name;     ///< as the clip list shows it, never changed
    float seconds = 0;    ///< 0 = not known
    float speed = 0;      ///< the ground speed it is made for, inches per second; 0 = none stored
};

/// A group of clips or, with `clip` set, one clip.
struct BlendNode {
    std::string name;     ///< the group's name, or the clip's own
    std::string part;     ///< what it is in its group: "Forward", "Start"; "" = nothing to say
    std::string rule;     ///< how a group's parts go together: "by speed", "by direction"
    int clip = -1;        ///< index into the clips given to propose_blend_tree; -1 = a group
    int order = 0;        ///< its place among its siblings
    std::vector<BlendNode> children;
};

inline constexpr const char* kBlendOther = "Other";

/// @brief The proposed tree: the root's children are the stances (or what is inside the one
///        stance when there is no other), and "Other" last. Every clip is in it exactly once.
BlendNode propose_blend_tree(const std::vector<BlendClip>& clips);

/// Where a clip list shows a clip: the tree's own reading of its name.
struct BlendTag {
    std::string stance;     ///< the tree's top group ("Unarmed", "Greatsword"), or kBlendOther
    int order = 0;          ///< that group's place among the stances
    std::string direction;  ///< "Forward", "Left", "Backward right"...; "" = the name has none
};
/// One per clip of @p clips, by the rules propose_blend_tree goes by.
std::vector<BlendTag> blend_tags(const std::vector<BlendClip>& clips);

/// The names of the groups that lead to clip @p clip, from the top; empty = not in the tree.
std::vector<std::string> blend_path(const BlendNode& root, int clip);

/// The stance's name as the Unity export writes it: "Unarmed", "One-handed", "Stance x".
std::string stance_label(char stance);

} // namespace castlemist::ripper
