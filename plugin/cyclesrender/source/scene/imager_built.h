// SPDX-License-Identifier: Apache-2.0
// The Imager's effects that the plugin builds of several of Blender's compositor nodes (a layer of the
// source IMAGERLAYER_SOURCE_BUILT, 0.3.0): what each does and the measurements behind it are in
// docs/reference/blender.md, "The compositor" (Edges, Tone Mapping, White Balance, Lens Vignetting, Lens Glare, Lens Chromatic
// Aberration, and since 0.5.0 Lens Bloom, Color Grading, Grain, Distortion). Their settings are in the generated table like every
// other effect's (tools/make_effects.py, BUILT_EFFECTS); this file turns the values into nodes. The Color tab's
// corrections after the exposure are made here too, of the same nodes (BuildCameraColor), and the Octane Camera tag's
// Imager's (BuildOctaneImager, 0.4.0).

#ifndef CYCLESRENDER_IMAGER_BUILT_H__
#define CYCLESRENDER_IMAGER_BUILT_H__

#include "c4d.h"

#include "../materials/node_graph.h"
#include "imager_export.h"

namespace cyclesrender
{

/// What a built effect is made in: the tree, its Render Layers node (for the passes), and what renders.
struct ImagerBuildContext
{
	NodeGraph& graph;
	maxon::Int render;								///< the Render Layers node
	const DocumentColors& colors;
	const ImagerTarget& target;
	SceneWriter& writer;							///< for the warnings
	/// View layer properties of the passes the tree reads ("use_pass_z"): the `compositor` item's `view_layer`.
	maxon::BaseArray<maxon::String>& passes;
	/// The picture is in ACEScg here though Blender works in linear Rec.709: Redshift's own layers in a document with
	/// Basic colour management (ExportImager). A colour of the effect is then turned into ACEScg too.
	maxon::Bool acescg = false;
};

/// Adds the nodes of a built effect to the tree, fed by @p picture. @p values are the layer's values,
/// one per setting of @p effect in the table's order.
/// @return  The output that is the effect's picture.
maxon::Result<NodeOutput> BuildImagerEffect(ImagerBuildContext& context, const ImagerEffect& effect, const ImagerChain::Value* values,
	const maxon::String& layerName, const NodeOutput& picture);

/// Adds the nodes of the Color tab's corrections after the exposure (0.3.0) to the tree, fed by @p picture, in their
/// order: highlight compression, gamma, saturation, saturate to white, each made whatever its value (the caller
/// leaves them all out while @p color is neutral), so that another value is never another tree. The luminance is the
/// one of the space Blender calculates in (@p colors). Formulas: CameraColor; docs/architecture.md, decision 48.
/// @return  The output that is the corrected picture.
maxon::Result<NodeOutput> BuildCameraColor(NodeGraph& graph, const CameraColor& color, const DocumentColors& colors, const NodeOutput& picture);

/// Adds the nodes of the Octane Camera tag's Imager after its exposure (0.4.0) to the tree, fed by @p picture: the
/// picture brought from the space Blender calculates in (@p colors) into linear Rec.709, vignetting, white point, saturation,
/// highlight compression, clip to white, negative channels held at 0, then gamma on the sRGB-encoded value, and back; each made
/// whatever its value (the caller leaves them all out while
/// @p color is neutral), so that another value is never another tree. Formulas and measurements: OctaneImagerColor
/// (scene/octane_camera.h).
/// @return  The output that is the corrected picture.
maxon::Result<NodeOutput> BuildOctaneImager(NodeGraph& graph, const OctaneImagerColor& color, const DocumentColors& colors, const NodeOutput& picture);

} // namespace cyclesrender

#endif // CYCLESRENDER_IMAGER_BUILT_H__
