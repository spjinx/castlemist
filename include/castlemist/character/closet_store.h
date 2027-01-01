#ifndef CASTLEMIST_CHARACTER_CLOSET_STORE_H
#define CASTLEMIST_CHARACTER_CLOSET_STORE_H

// The outfit closet of Character Creation: whole looks (body, face, clothes, colours), saved by name.
// closet.json sits beside dress_looks.json (git-ignored):
//   {"version": 1, "looks": [{"id": "k3f9...", "name": "Night watch", "race": "Human", "gender": "Male",
//     "saved": 1767094800, "face": {"index": 3, "token": 123}, "pieces": [{"slot": "Coat", "skin": 6533, ...}]}]}
// Numbers of the game only: no game files, nothing of the account. The small pictures are in the folder
// closet_pictures, by id, and are drawn anew when they are missing.
//
// A look can also be a file of its own, to give away: {"castlemist_look": 1, "look": {...}}. Such a file
// comes from anybody, so all that is read is checked (read_closet_look).

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "castlemist/character/manifest.h"

namespace castlemist::character {

/// A face, a hair style, ...: its place in the race's list, and its token there. The token wins: a game
/// update can move the places. 0: only the place is known.
struct ClosetPick {
    int index = 0;
    uint64_t token = 0;
    bool operator==(const ClosetPick&) const = default;
};

/// What one slot holds. `skin` where the piece is one, else the model alone.
struct ClosetPiece {
    std::string slot;               ///< one of closet_piece_slots()
    uint32_t skin = 0, file = 0;    ///< its skin id, its model's file id; one of them is there
    uint64_t token = 0;             ///< armor: the composite's appearance token
    std::vector<ManifestDye> dyes;  ///< color_name is not kept
    bool hidden = false;            ///< worn, but not seen
    /// How a weapon or a back item is worn (ui/char_editor.h, SlotRequest).
    int wield = 0;
    std::string socket, grip;
    bool item_pose = true;
    char version = 0;   ///< of a weapon with several: the letter of its clips; 0: none was chosen
};

/// Two weapon sets on land, two under water.
inline constexpr int kClosetWeaponSets = 4;

using ClosetRgb = std::array<uint8_t, 3>;

struct ClosetLook {
    std::string id;           ///< [0-9a-z], 1 to 32 of them: also the picture's file name
    std::string name, race, gender;
    int64_t saved = 0;        ///< when, seconds since 1970

    std::vector<ClosetPiece> pieces;
    int weapon_set = 0;       ///< the one in the hands, of kClosetWeaponSets: the weapons in `pieces`
    std::map<int, std::vector<ClosetPiece>> other_sets;   ///< the weapons of the others, in the same three slots
    uint32_t outfit = 0;      ///< over the armor; 0: none
    bool outfit_helm = true, outfit_hidden = false;
    std::map<std::string, std::vector<ManifestDye>> outfit_dyes;   ///< by its piece; one that is not here wears its own
    uint32_t infusion = 0;
    GuildEmblem emblem;       ///< on guild gear; none: plain

    /// The body, as ripper::AssemblyOptions has it.
    ClosetPick face, hair, ears, beard{-1, 0};
    int face_variant = 0, skin_style = -1, physique = -1, npc_build = -1, pattern = -1;
    std::optional<DyeShift> skin_tint, hair_tint, hair_tint2, eye_tint, pattern_tint;
    std::array<std::optional<DyeShift>, 2> beard_tints{};
    std::optional<ClosetRgb> glow, glow_swatch;
    float glow_intensity = 1;
    std::map<std::string, float> sliders;   ///< 0..1
    bool face_as_made = false, painted_skin = false;
    std::vector<uint64_t> back_parts;       ///< bones of the back item that show although it is worn

    /// What only Character Creation shows. Slots as in closet_piece_slots(), and "Hair", "Face", "Outfit".
    std::map<std::string, ClosetRgb> colors;      ///< preview colours
    std::optional<ClosetRgb> skin_tone;
    std::map<std::string, uint32_t> other_head;   ///< a "Hair" or "Face" that is not of the race: its model
    std::vector<std::string> gone;                ///< slots with nothing at all, not even what the race starts with
    std::vector<std::array<int64_t, 3>> hidden_meshes, shown_meshes;   ///< by hand: slot, model, mesh

    std::string race_key() const { return race + gender; }   ///< "HumanMale"
};

/// "Helm", ..., "WeaponA1", "WeaponA2", "Shield", "Backpack".
const std::vector<std::string>& closet_piece_slots();

nlohmann::json closet_look_to_json(const ClosetLook& look);
/// Checks everything: a race there is, numbers in their range, lists of a sane length. False + @p error.
/// What it does not know it passes over.
bool read_closet_look(const nlohmann::json& j, ClosetLook& look, std::string& error);

/// @p name without line breaks and the like, at most 80 letters; "" when nothing is left.
std::string closet_name(const std::string& name);

/// A look's own file is at most this big.
inline constexpr size_t kClosetLookFileMost = 256 * 1024;

class ClosetStore {
public:
    explicit ClosetStore(std::filesystem::path file) : file_(std::move(file)) {}

    /// Reads the file anew. No file: an empty closet. False + @p error when it cannot be used: it is
    /// locked, no closet, or of a newer Castlemist (then its looks are there, but it is not written).
    /// One bad look does not hide the others: it is left out, counted, and stays in the file.
    bool load(std::string& error);
    /// The newest first.
    const std::vector<ClosetLook>& looks() const { return looks_; }
    const ClosetLook* find(const std::string& id) const;
    size_t unreadable() const { return unreadable_; }

    /// @name Changes
    /// Each reads the file, changes it and writes it (core::write_atomic): what another window saved
    /// meanwhile stays. A file that is no closet is moved aside first (closet.broken-1.json), never
    /// written over. False + @p error: nothing has changed.
    /// @{
    /// @p look gets a new id, and the time now when it has none.
    bool add(ClosetLook& look, std::string& error);
    bool rename(const std::string& id, const std::string& name, std::string& error);
    bool remove(const std::string& id, std::string& error);   ///< its picture too
    /// @}

    /// @name A look as a file of its own
    /// @{
    std::string file_text(const std::string& id) const;   ///< "" when there is no such look
    /// Adds the look of such a file. @p id: what it is called here.
    bool add_file_text(const std::string& text, std::string& id, std::string& error);
    /// The text of a file that can be one; "" + @p error for another size, or none.
    static std::string read_look_file(const std::filesystem::path& file, std::string& error);
    /// @}

    const std::filesystem::path& file() const { return file_; }
    std::filesystem::path picture(const std::string& id) const;   ///< it may not be there yet

private:
    bool put(nlohmann::json look, std::string& error);
    bool write(std::string& error);
    bool ready_to_write(std::string& error);
    void index();

    enum class State { Fine, Broken, Newer, Locked };
    std::filesystem::path file_;
    State state_ = State::Fine;
    nlohmann::json root_;                 // the file as it is, with what this version does not know
    std::vector<ClosetLook> looks_;
    std::map<std::string, size_t> places_;   // by id: where in root_["looks"]
    size_t unreadable_ = 0;
};

/// "closet.json" beside dress_looks.json (default_dress_file()).
std::filesystem::path default_closet_file();

} // namespace castlemist::character

#endif // CASTLEMIST_CHARACTER_CLOSET_STORE_H
