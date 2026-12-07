// SPDX-License-Identifier: Apache-2.0
// An OctaneRender material read from its channels: the Octane Material (types Diffuse, Glossy, Specular, Metallic,
// Universal) and Standard Surface as Principled BSDFs, the shaders linked into their channels through octane_nodes.h.

#ifndef CYCLESRENDER_OCTANE_MATERIAL_H__
#define CYCLESRENDER_OCTANE_MATERIAL_H__

#include "c4d.h"

#include "node_graph.h"

namespace cyclesrender
{

class MaterialExporter;
class OctaneShaders;

//----------------------------------------------------------------------------------------
/// True when @p material is one of OctaneRender's material plugins (scene/octane_ids.h), translated or not.
//----------------------------------------------------------------------------------------
maxon::Bool IsOctaneMaterial(const cinema::BaseMaterial* material);

//----------------------------------------------------------------------------------------
/// Builds Blender shaders for an Octane material (0.4.0, O2), channel by channel, as measured against Octane's render
/// (docs/reference/c4d-sdk.md, "Octane"): the Octane Material's types Diffuse, Glossy, Specular (glass), Metallic and
/// Universal, and Standard Surface, each as a Principled BSDF (with a second BSDF for a transmission); the Toon type as
/// Diffuse. Its textures are placed as the texture tag it sits on says (MaterialExporter::GetCurrentMapping). Every
/// channel, switch and shader it does not read is named in the console, once per material. Octane's Mix, Composite and
/// Layered materials, Null and Shadow Catcher are octane_layers.h's (0.4.0, O2 step 3); OpenPBR, Physical Optics and Hair
/// octane_surfaces.h's (0.4.0, O8); Clipping and MaterialX Surface are named and render in a plain grey.
///
/// @param[out] surface  The surface output of the nodes added to @p graph.
/// @return              False, with nothing added, when @p material is none of Octane's.
//----------------------------------------------------------------------------------------
maxon::Result<maxon::Bool> BuildOctaneSurface(MaterialExporter& exporter, NodeGraph& graph, cinema::BaseMaterial* material, NodeOutput& surface);

//----------------------------------------------------------------------------------------
/// The surface of one channel set: the Octane Material's own (@p node a material of OCTANE_MATERIAL), Standard Surface's
/// (OCTANE_STANDARD_SURFACE), or a Sub Material shader's (OCTANE_SUB_MATERIAL, which holds either set under its own ids,
/// chosen by its type): the same reader on a table of ids per layout, then the Material Layer of its own "Material layer"
/// link laid over it (ApplyOctaneMaterialLayer, octane_layers.h; the Octane Material's and the Sub Material's only with their
/// switch on, measured). The Composite and Layered materials' slots hold Sub Material shaders.
///
/// @return  An invalid output when @p node is none of these.
//----------------------------------------------------------------------------------------
maxon::Result<NodeOutput> BuildOctaneChannels(OctaneShaders& shaders, cinema::BaseList2D* node);

/// What Octane's "Oren-Nayar" diffuse model keeps of a Lambertian surface's light at diffuse roughness @p roughness, seen face on
/// (measured: 0.667 at 1, 0.826 at 0.5); the base colour is darkened by it (a look-alike).
maxon::Float64 OctaneOrenNayarDarkening(maxon::Float64 roughness);

/// The shading normal of @p node's bump (link @p bumpLink, its height in metres @p heightId) and normal map (@p normalLink), as
/// the Octane Material's: invalid when neither is linked.
maxon::Result<NodeOutput> OctaneBumpAndNormal(OctaneShaders& shaders, cinema::BaseList2D* node, maxon::Int32 bumpLink, maxon::Int32 heightId,
	maxon::Int32 normalLink);

} // namespace cyclesrender

#endif // CYCLESRENDER_OCTANE_MATERIAL_H__
