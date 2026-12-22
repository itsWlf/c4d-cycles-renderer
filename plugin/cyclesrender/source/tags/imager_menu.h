// SPDX-License-Identifier: Apache-2.0
// What the Imager tab offers and how it names it (0.5.0): the menu "Add Effect", which is the plugin's own choice and order,
// and the chooser "Effect" of a Custom layer, which offers every other effect of the table and the node groups of a
// .blend file.
//
// "Custom" is no effect. It is a layer whose effect is chosen in the layer: what it stores is what every layer
// stores, so a layer saved by 0.4.0 whose effect left the menu (Sepia, say) is a Custom layer set to that effect.
// Which layers show the chooser follows from the effect alone; nothing about it is stored.
//
// An effect is stored by its name and source and is never renamed there. What the user reads is ImagerEffectLabel().

#ifndef CYCLESRENDER_IMAGER_MENU_H__
#define CYCLESRENDER_IMAGER_MENU_H__

#include "c4d.h"

#include "imager_effects.h"

namespace cyclesrender
{

/// The name of an effect as the tab, the list and the console show it: the menu's for an effect it offers, else the
/// table's, with " (Blender)" where the menu has another effect of that name.
maxon::String ImagerEffectLabel(const ImagerEffect& effect);

/// The same with the Blender it needs, where not every supported one has it: "Film Grain (Blender 5.2)",
/// "Bloom (Blender 5.3)".
maxon::String ImagerEffectTitle(const ImagerEffect& effect);

/// " (Blender 5.3)" for what Blender has from version @p since on; nothing for what every supported Blender has.
maxon::String ImagerSinceNote(maxon::Int32 since);

/// The entries of the menu "Add Effect". Its values are fixed numbers (1 to 9 in the menu's order, 0 its first line), so
/// that a script that sets one goes on adding the same effect.
void FillImagerAddMenu(cinema::BaseContainer& cycle);

/// Adds the layer that value @p choice of that menu stands for, on top of the list, and selects it.
/// @return  The new layer's number, or 0.
maxon::Int32 AddFromImagerMenu(cinema::BaseContainer& data, maxon::Int32 choice);

/// Whether layer @p layer shows the chooser: a Custom layer, whatever it is set to. Not the layers of the menu's
/// effects, and not one whose effect this version does not know.
maxon::Bool HasImagerChooser(const cinema::BaseContainer& data, maxon::Int32 layer);

/// The entries of the chooser. A value is a number made from the effect's name, 1 the .blend file, 0 nothing chosen.
void FillImagerChooser(cinema::BaseContainer& cycle);

/// The chooser's value for layer @p layer.
maxon::Int32 GetImagerChoice(const cinema::BaseContainer& data, maxon::Int32 layer);

/// The name a layer has after its effect changed to one that is called @p name: the user's own if one was typed, else
/// @p name.
maxon::String ImagerNameAfter(const cinema::BaseContainer& data, maxon::Int32 layer, const maxon::String& name);

/// Gives layer @p layer the effect that value @p choice of the chooser stands for (ChangeImagerLayerEffect).
/// @return  The number of the layer that has it, or 0 when the value stands for none or changes nothing.
maxon::Int32 SetImagerChoice(cinema::BaseContainer& data, maxon::Int32 layer, maxon::Int32 choice);

} // namespace cyclesrender

#endif // CYCLESRENDER_IMAGER_MENU_H__
