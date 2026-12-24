// SPDX-License-Identifier: Apache-2.0
// A texture set as a material of Cycles nodes: a Principled BSDF with each picture wired to its input, through the nodes that map needs.

#ifndef CYCLESRENDER_SET_MATERIAL_H__
#define CYCLESRENDER_SET_MATERIAL_H__

#include "c4d.h"

#include "texture_sets.h"

namespace cyclesrender
{

/// What a height map becomes. The numbers are stored (import_run.h, GetImportOptions).
enum class HEIGHTUSE
{
	BOTH = 0,						///< Blender's "Displacement and Bump": the mesh is displaced, and what it is too coarse for is bump
	DISPLACEMENT = 1,		///< "Displacement Only"
	BUMP = 2,						///< "Bump Only"
	UNWIRED = 3					///< the nodes are there and not wired to the output
} MAXON_ENUM_LIST(HEIGHTUSE);

/// What the user chose for the materials made.
struct SetMaterialOptions
{
	HEIGHTUSE height = HEIGHTUSE::BOTH;
	maxon::Bool multiplyOcclusion = true;		///< ambient occlusion darkens the base colour; else its picture is not wired
};

//----------------------------------------------------------------------------------------
/// A new material named after @p set, in no document; the caller owns it. Its graph (docs/architecture.md, decision 76):
/// - one Texture Coordinate (UV) and one Mapping node for all pictures;
/// - each picture an Image Texture node named after its map, its file named relative to @p doc where it lies under it;
/// - every packed picture with a Separate Color node behind it, its channels wired as its layout says where the set has no picture of its own for them, and
///   what became of each channel said in @p notes;
/// - gloss through an Invert Color node, ambient occlusion through a Mix node set to Multiply;
/// - a normal map through a Normal Map node, a DirectX one with its green channel turned over by nodes before it, since the node's own option
///   exists from Blender 5.1 on; a bump map through a Bump node behind it;
/// - height through a Displacement node into the Material Output, whose "Displacement" setting is the method chosen;
/// - sheen and subsurface colours not wired: each needs a weight only the user can choose.
/// @param[out] notes  What the user should know of it, a sentence each.
//----------------------------------------------------------------------------------------
maxon::Result<cinema::BaseMaterial*> MakeSetMaterial(const TextureSet& set, const SetMaterialOptions& options, const cinema::BaseDocument* doc, maxon::BaseArray<maxon::String>& notes);

} // namespace cyclesrender

#endif // CYCLESRENDER_SET_MATERIAL_H__
