// SPDX-License-Identifier: Apache-2.0
// The Cycles Preset Material (preset_material.h) as Blender nodes: one recipe for each preset, all built from the same
// settings, so that a render, the IPR, the thumbnail and a conversion to Cycles nodes get one and the same graph.

#ifndef CYCLESRENDER_PRESET_GRAPH_H__
#define CYCLESRENDER_PRESET_GRAPH_H__

#include "c4d.h"

#include "cycles_node_material.h"
#include "node_graph.h"

namespace cyclesrender
{

class MaterialExporter;

/// What a preset material wires into the Material Output.
struct PresetSurface
{
	NodeOutput surface;               ///< always valid
	NodeOutput alpha;                 ///< its opacity, when @p keepAlpha asked for it and it has one; the surface is then opaque
	NodeOutput displacement;          ///< invalid without a displacement map
	NodeOutput volume;                ///< the absorption inside it, or invalid
	CyclesMaterialSettings settings;  ///< Blender's settings of the material that differ from a new material's
};

//----------------------------------------------------------------------------------------
/// Adds the nodes of @p material, a Cycles Preset Material, to @p graph. The recipes:
///
/// - Diffuse, Glossy, Transparent, Metallic: a Principled BSDF (one closure with sheen, subsurface, coat, emission and
///   alpha that both engines have; its metal is the Metallic BSDF's F82 model, the Specular Tint being the edge tint).
/// - Hair: a Principled Hair BSDF; in Eevee, which lacks it, a Principled BSDF of the hair's colour.
/// - Toon in Cycles: Toon BSDFs, diffuse and glossy. Toon in Eevee, which has no Toon BSDF: a white Diffuse BSDF through
///   Shader to RGB, which only Eevee has, and a Color Ramp. The engine that renders decides which of the two is built
///   (MaterialExporter::IsEevee); a preset made for the other engine is named in the console.
///
/// The textures lie as the texture tag places them (MaterialExporter::GetCurrentMapping), then as the Mapping tab says.
/// A picture that is not found is named, and the setting's own value used.
///
/// @param[in] keepAlpha  A material below shows through the opacity: hand it back instead of making the surface transparent.
//----------------------------------------------------------------------------------------
maxon::Result<void> BuildPresetSurface(MaterialExporter& exporter, NodeGraph& graph, const cinema::BaseMaterial* material, maxon::Bool keepAlpha, PresetSurface& result);

} // namespace cyclesrender

#endif // CYCLESRENDER_PRESET_GRAPH_H__
