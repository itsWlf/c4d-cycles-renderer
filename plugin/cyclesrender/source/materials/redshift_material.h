// SPDX-License-Identifier: Apache-2.0
// A Redshift material read from its own node graph.

#ifndef CYCLESRENDER_REDSHIFT_MATERIAL_H__
#define CYCLESRENDER_REDSHIFT_MATERIAL_H__

#include "c4d.h"

#include "node_graph.h"

namespace cyclesrender
{

class MaterialExporter;

//----------------------------------------------------------------------------------------
/// Builds Blender shaders from the Redshift material node that feeds the material's output,
/// option by option (the tables are in docs/reference/c4d-sdk.md, "Redshift Standard
/// Material" and "Redshift nodes"): the Standard Material and the OpenPBR Material as
/// Principled BSDFs, Incandescent as an Emission shader, a Sprite as a cut-out of the material
/// wired into it, and a Store Color/Scalar/Integer To AOV node as the material wired into its
/// beauty input; the old Material, the Material Blender (0.3.0), and since 0.4.0 (N0.5) a Material
/// Layer (its base and its layer by the mask) and a Ray Switch between materials. Reading them directly keeps what Cinema 4D's neutral description
/// (exchange_material.h) loses: transmission colour, subsurface, sheen and coat colours, thin
/// film, anisotropy, bump and normal maps, and the nodes wired into the inputs.
///
/// An input is a constant, or a chain of the nodes redshift_nodes.h translates (through a Bump
/// Map, the old Normal Map, Round Corners or a Bump Blender for the two bump inputs). Any other
/// node plugged into an input is not translated: the user is told, and the input's own value is used.
///
/// @param[out] surface  The surface output of the nodes added to @p graph.
/// @return              False, with nothing added, when the material's surface is none of these
///                      nodes; the caller then falls back to the neutral description. Said in the
///                      console (0.4.0, N0.5): the node at the Output, an Output with no surface, a
///                      light's graph kept as a material.
//----------------------------------------------------------------------------------------
/// @param[out] displacement  Where given: the output for the Material Output's Displacement, when a Displacement node is wired
///                           into the Redshift Output's Displacement (0.4.0, N3a: RedshiftNodes::Displacement); set also when
///                           the function returns false.
maxon::Result<maxon::Bool> BuildRedshiftSurface(MaterialExporter& exporter, NodeGraph& graph, cinema::BaseMaterial* material, NodeOutput& surface,
	NodeOutput* displacement = nullptr);

//----------------------------------------------------------------------------------------
/// True when @p material is a Redshift node material with something wired into its Output's Volume: a volume material
/// (0.3.0, F13 W25), which Redshift uses on a Pyro Output, a Redshift Volume object and other volumes.
//----------------------------------------------------------------------------------------
maxon::Bool IsRedshiftVolumeMaterial(const cinema::BaseMaterial* material);

//----------------------------------------------------------------------------------------
/// The volume shader of a Redshift volume material: its Standard Volume (RedshiftNodes::StandardVolume, redshift_volume.cpp)
/// with the nodes wired into it. Another node at the Output's Volume (the older Volume node) is named and not translated.
///
/// @param[out] volume  The output for the Material Output's Volume socket, added to @p graph.
/// @return             False, with a warning, when the material holds no Standard Volume at its Output's Volume.
//----------------------------------------------------------------------------------------
maxon::Result<maxon::Bool> BuildRedshiftVolume(MaterialExporter& exporter, NodeGraph& graph, cinema::BaseMaterial* material, NodeOutput& volume);

} // namespace cyclesrender

#endif // CYCLESRENDER_REDSHIFT_MATERIAL_H__
