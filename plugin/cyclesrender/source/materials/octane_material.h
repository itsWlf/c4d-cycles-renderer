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
/// channel, switch and shader it does not read is named in the console, once per material. Octane's other material
/// plugins (Mix, Composite, Layered, Hair, OpenPBR and the rest) are named and render in a plain grey.
///
/// @param[out] surface  The surface output of the nodes added to @p graph.
/// @return              False, with nothing added, when @p material is none of Octane's.
//----------------------------------------------------------------------------------------
maxon::Result<maxon::Bool> BuildOctaneSurface(MaterialExporter& exporter, NodeGraph& graph, cinema::BaseMaterial* material, NodeOutput& surface);

//----------------------------------------------------------------------------------------
/// The surface of one channel set: the Octane Material's own (@p node a material of OCTANE_MATERIAL), Standard Surface's
/// (OCTANE_STANDARD_SURFACE), or a Sub Material shader's (OCTANE_SUB_MATERIAL, which holds either set under its own ids,
/// chosen by its type): the same reader on a table of ids per layout. For the Composite and Layered materials of a later
/// step, whose slots hold Sub Material shaders; not reached by any material yet.
///
/// @return  An invalid output when @p node is none of these.
//----------------------------------------------------------------------------------------
maxon::Result<NodeOutput> BuildOctaneChannels(OctaneShaders& shaders, cinema::BaseList2D* node);

} // namespace cyclesrender

#endif // CYCLESRENDER_OCTANE_MATERIAL_H__
