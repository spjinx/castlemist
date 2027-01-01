/// @file
/// @brief The materials of a model file, as stored: which shader each one names, and the
///        textures and settings it fills in.
/// @ingroup extract
///
/// Two words, kept apart everywhere (docs/using/viewers/materials.md):
///   - a shader is the game's AMAT file: the programs that draw, and the textures and
///     settings they ask for (material_view.h reads it);
///   - a material is a record in a model file (MODL): it names one shader and fills in
///     its textures and settings. Many models can hold the same one.
///
/// Read by the bounded reader behind the index clues (name_guess_reader.cpp), so the index
/// builder can run it over every model.

#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "castlemist/extract/name_guess.h"

namespace castlemist::extract {

struct ModelMaterialTexture {
    uint64_t token = 0;    ///< the shader's slot it fills ("diffuse")
    uint32_t file_id = 0;  ///< 0: left empty in the file (armor: the game paints it)
    bool operator==(const ModelMaterialTexture&) const = default;
};

struct ModelMaterialSetting {
    uint32_t token = 0;    ///< the setting's name
    std::array<float, 4> value{};
};

struct ModelMaterial {
    uint32_t slot = 0;             ///< its place in the model's list, from 0
    uint32_t shader_file_id = 0;   ///< the AMAT it names
    std::vector<ModelMaterialTexture> textures;   ///< as stored
    std::vector<ModelMaterialSetting> settings;   ///< as stored
    /// The settings read to their end. Without them the material is told apart by the rest.
    bool settings_read = true;

    /// The same number for the same shader, textures and settings, whatever their order in
    /// the file: what makes two models wear the same material. Never 0.
    uint64_t look() const;
    /// The texture that says most about it: the "diffuse" slot, else the first one that
    /// names a file. 0: none.
    uint32_t main_texture() const;
};

/// The textures and settings of @p m as the index keeps them (db::ModelMaterialClue::data).
std::vector<uint8_t> pack_material(const ModelMaterial& m);
/// The reverse, into @p out's textures, settings and settings_read. False, and both lists
/// empty, for bytes that are not whole.
bool unpack_material(std::span<const uint8_t> data, ModelMaterial& out);

/// The materials a decompressed MODL lists for its first permutation, in file order: those
/// that name a shader. Ok with none for a model without materials.
GuessRead read_model_materials(std::span<const uint8_t> modl, const nlohmann::json& tpl, std::vector<ModelMaterial>& out,
                               const GuessReadLimits& limits = {});

} // namespace castlemist::extract
