// SPDX-License-Identifier: Apache-2.0
// A material of Cycles nodes written as a Redshift node material (0.4.0, C4, the design's steps 2 and 3: internal/c4/design.md,
// section 4.2). Every rule is the inverse of the forward translation's (redshift_material.cpp, redshift_nodes.cpp: Redshift's
// nodes as Blender's, each measured against Redshift, docs/reference/c4d-sdk.md), so that the Redshift material renders in Cycles
// Render as the original does (tests/c4d/convert_redshift.py).

#ifndef CYCLESRENDER_REDSHIFT_WRITER_H__
#define CYCLESRENDER_REDSHIFT_WRITER_H__

#include "c4d.h"

#include "convert_from_cycles.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
/// A new Redshift node material for @p view (ConvertFromCyclesMaterial hands it): the Principled BSDF and the plain BSDFs as
/// Standard Materials, Mix and Add Shader as a Material Blender, the Image Texture as a Texture node with its placement, Normal
/// Map and Bump as a Bump Map, Displacement as a Displacement node, and the colour and maths nodes as Redshift's. What has no
/// Redshift node is left out and named, the input it fed keeping its own value. Appended to @p made (nothing when the surface
/// would be empty: ConvertReport::empty, with the reason).
///
/// @param[in] exporter  The exporter that translated the material: its document (relative paths) and its colour settings.
//----------------------------------------------------------------------------------------
maxon::Result<void> WriteRedshiftMaterial(MaterialExporter& exporter, const CyclesGraphView& view, const ConvertFromCyclesOptions& options,
	maxon::BaseArray<cinema::BaseMaterial*>& made, ConvertReport& report);

} // namespace cyclesrender

#endif // CYCLESRENDER_REDSHIFT_WRITER_H__
