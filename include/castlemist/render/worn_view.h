/// @file
/// @brief The armor that lives on a character in the 3D view (castlemist/extract/worn_live.h): set_model() puts it
///        on with the model, here is the fight.
/// @ingroup render
///
/// All of it acts on the current view (model_view.h).

#pragma once

namespace castlemist::render {

/// The character is in a fight: what it shows only then comes, what it shows only outside goes. Kept for the next
/// model of the view.
void set_in_combat(bool on);
bool in_combat();
/// Something on show is another in a fight.
bool has_combat_look();
/// Lets @p seconds go by for the armor and its effects alone: for a picture of a certain moment.
void advance_worn(double seconds);

}  // namespace castlemist::render
