// SPDX-License-Identifier: Apache-2.0
// The "Cycles Preset Material": a material without a node graph, only tabs of sliders, colours and texture maps. A preset
// (diffuse, glossy, transparent, metallic, hair, toon) decides which of them show and which Blender nodes they become
// (preset_graph.h). It is a material type of its own; its settings are ordinary parameters, so saving, copying, undo and
// animation are Cinema 4D's.
//
// In Cinema 4D: the thumbnail is Blender's picture of the ball (material_preview.h), rendered on Cinema 4D's preview
// thread; the viewport shows its colour or colour map; Cinema 4D's own renderers a plain shading of that colour.

#ifndef CYCLESRENDER_PRESET_MATERIAL_H__
#define CYCLESRENDER_PRESET_MATERIAL_H__

#include "c4d.h"

#include "../nodespace/picture_sequence.h"

namespace cyclesrender
{

/// Whether @p material is a Cycles Preset Material.
maxon::Bool IsPresetMaterial(const cinema::BaseMaterial* material);

/// Whether @p material is one whose opacity can let a material below it on the object show through.
maxon::Bool HasPresetOpacity(const cinema::BaseMaterial* material);

/// What the console calls the texture map whose numbers start at @p map (mcyclespreset.h): "Roughness Map".
maxon::String GetPresetSettingName(maxon::Int32 map);

/// Where the picture of the texture map whose numbers start at @p map comes from.
ImageSequence GetPresetSequence(const cinema::BaseMaterial* material, maxon::Int32 map);

/// The folder of the document @p material is in, or was copied from: Cinema 4D renders the thumbnail from a copy in a document without
/// a place, and a map may be named relative to the scene file. Empty for a document never saved.
cinema::Filename GetPresetFolder(const cinema::BaseMaterial* material);

/// Registers the material type and the command that makes one (ID_PRESET_MATERIAL for both). Called once from PluginStart().
cinema::Bool RegisterPresetMaterial();

} // namespace cyclesrender

#endif // CYCLESRENDER_PRESET_MATERIAL_H__
