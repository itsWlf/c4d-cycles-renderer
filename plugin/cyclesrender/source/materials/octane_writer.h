// SPDX-License-Identifier: Apache-2.0
// A material of Cycles nodes written as Octane materials (0.4.0, C4, the design's steps 4 and 5: internal/c4/design.md, section
// 4.3). Every rule is the inverse of the forward translation's (octane_surfaces.cpp, octane_nodes.cpp, octane_color.cpp,
// octane_placement.cpp, octane_noise.cpp, octane_layers.cpp: Octane's materials and shaders as Blender's nodes, each measured against
// Octane, docs/reference/c4d-sdk.md, "Octane"), so that the Octane material renders in Cycles Render as the original does
// (tests/c4d/convert_to_octane.py). No header or library of Octane's: its materials and shaders are made by their plugin ids
// (scene/octane_ids.h), and nothing here is called unless Octane is loaded (IsConvertTargetAvailable).

#ifndef CYCLESRENDER_OCTANE_WRITER_H__
#define CYCLESRENDER_OCTANE_WRITER_H__

#include "c4d.h"

#include "convert_from_cycles.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
/// New Octane materials for @p view (ConvertFromCyclesMaterial hands it): the Principled BSDF and the plain BSDFs as OpenPBR
/// materials (the design's D1), a Transparent BSDF as the Null material, a Mix Shader as Octane's Mix material whose two materials
/// are materials of their own, the Image Texture with its placement as an Image Texture with a Transform, Normal Map and Bump as
/// OpenPBR's normal and bump, Displacement as Octane's Displacement node, and the colour and maths nodes as Octane's shaders. Every
/// colour constant is brought from the render space into linear Rec.709, Octane's (DocumentColors::ToRec709). What has no Octane
/// counterpart is left out and named, the input it fed keeping its own value. Appended to @p made, the main material first and the
/// materials a Mix material links after it, named "A", "B", ... (the caller puts the main material's name in front); nothing when
/// the surface would be empty (ConvertReport::empty, with the reason).
///
/// @param[in] exporter  The exporter that translated the material: its document (units, colour settings).
//----------------------------------------------------------------------------------------
maxon::Result<void> WriteOctaneMaterial(MaterialExporter& exporter, const CyclesGraphView& view, const ConvertFromCyclesOptions& options,
	maxon::BaseArray<cinema::BaseMaterial*>& made, ConvertReport& report);

/// How many of OpenPBR's pins were set by writing the material's containers (1001, 1002) because SetParameter refused the pin's
/// two-level DescID, since the module was loaded: for the tests (the design had measured SetParameter in Python only).
maxon::Int GetOctanePinsWrittenDirectly();

} // namespace cyclesrender

#endif // CYCLESRENDER_OCTANE_WRITER_H__
