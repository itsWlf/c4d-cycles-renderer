// SPDX-License-Identifier: Apache-2.0
// A material of Cycles nodes written as a node material of Cinema 4D's Standard node space (0.4.0;
// docs/architecture.md, decision 58). That space has no Principled BSDF: its Material node is a stack of BSDF layers (Cinema 4D's
// reflectance channel as nodes, the first layer on top) with Emission, Alpha, Normal, Displacement and a transparency of its own.
// So the conversion is a look-alike, not an inverse: a Principled BSDF becomes a coat, a metal, a dielectric reflection and a
// diffuse layer, a Mix Shader the second stack laid over the first by the factor. No forward translation exists to invert (a
// Standard node material is read through Cinema 4D's material exchange, exchange_material.h): every rule was measured against the
// Standard renderer (docs/reference/c4d-sdk.md, "Converting to a Standard node material"; the test `convert_to_standard_nodes` of
// the local suite).

#ifndef CYCLESRENDER_STANDARD_NODE_WRITER_H__
#define CYCLESRENDER_STANDARD_NODE_WRITER_H__

#include "c4d.h"

#include "convert_from_cycles.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
/// A new node material of the Standard node space for @p view (ConvertFromCyclesMaterial hands it): the Principled BSDF and the
/// Diffuse, Glossy, Glass, Refraction, Transparent and Emission shaders as BSDF layers and the Material's own inputs, Mix Shader as
/// layers over layers, Add Shader of an emission, the Image Texture as an Image node with its placement, Normal Map and Bump as the
/// Normal and Bump nodes, Displacement as a Displacement node, and the colour and maths nodes as the space's own. What has no
/// counterpart is left out and named, the input it fed keeping its own value. Appended to @p made (nothing when the surface would be
/// empty: ConvertReport::empty, with the reason).
///
/// @param[in] exporter  The exporter that translated the material: its document (relative paths) and its colour settings.
/// @param[in] view      The translated graph, read once (cycles_graph_view.h).
/// @param[in] options   How to convert: the keeper of the session's pictures, node names and places.
/// @param[in,out] made  Gets the new material, which is in no document; the caller owns it.
/// @param[in,out] report  Gets the nodes and wires made and the lines of what was left out or written as a look-alike.
//----------------------------------------------------------------------------------------
maxon::Result<void> WriteStandardNodeMaterial(MaterialExporter& exporter, const CyclesGraphView& view, const ConvertFromCyclesOptions& options,
	maxon::BaseArray<cinema::BaseMaterial*>& made, ConvertReport& report);

} // namespace cyclesrender

#endif // CYCLESRENDER_STANDARD_NODE_WRITER_H__
