// SPDX-License-Identifier: Apache-2.0
// Cinema 4D's noises as look-alikes, the one recipe for every translator that meets them (0.3.0 for Redshift's Maxon Noise,
// redshift_noise.cpp; 0.4.0 for Octane's Cinema 4D noise node, octane_noise.cpp, and the Noise shader, shader_noise.cpp). Blender has none of Cinema 4D's noise algorithms:
// each type becomes one of Blender's textures whose values are stretched to the type's mean and spread as the renderer at hand renders
// them, at a frequency that gives the type's feature size. The same kind of picture, not the same pixels. Each translator keeps its own
// table of looks (the renderers differ in the numbers); what is measured is in docs/reference/c4d-sdk.md.

#ifndef CYCLESRENDER_NOISE_LOOKALIKE_H__
#define CYCLESRENDER_NOISE_LOOKALIKE_H__

#include "c4d.h"

#include "node_graph.h"

namespace cyclesrender
{

/// The Blender texture a look-alike is built from.
enum class NOISE_BASE
{
	FBM,              ///< the Noise Texture (3D fBM): clouds
	SQUARED,          ///< the Noise Texture's square, (2 (fac - 0.5))^2 (Ridged Multifractal at offset 0, gain 0): dark lines on dark grey
	PATCHES,          ///< the Noise Texture's upper half, max(0, fac - 0.5): dark with bright patches
	RIDGE,            ///< (1 - |2 (fac - 0.5)|)^8 (Ridged Multifractal at offset 1, gain 0, to the 4th power): thin bright lines on dark
	VORONOI_F1,       ///< the Voronoi Texture's F1 distance (normalize off): round cells, dark in their middle
	VORONOI_EDGE,     ///< the Voronoi Texture's distance to the edge: dark lines between cells
	VORONOI_CELLS,    ///< the Voronoi Texture's colour (its red): flat cells of random grey
	CELLS             ///< White Noise on the floored coordinates: squares of random grey
} MAXON_ENUM_LIST(NOISE_BASE);

//----------------------------------------------------------------------------------------
/// One noise type as a look-alike: which Blender texture, whether it takes the node's octaves (else one octave whatever the node says),
/// its distortion, a frequency factor the translator reads as it needs (Redshift: how much finer than its type "Noise"; Octane and
/// the Noise shader: the frequency per unit of the UV map at a scale of 1), the renderer's mean and spread at the defaults, and the mean and spread of the
/// Blender texture as set up here (so that its values are stretched to the renderer's).
//----------------------------------------------------------------------------------------
struct NoiseLook
{
	maxon::Int type;                 ///< the renderer's number of the noise type
	const maxon::Char* name;         ///< its name, for the console
	NOISE_BASE base;                 ///< the Blender texture
	maxon::Bool octaves;             ///< takes the node's octaves
	maxon::Float64 distortion;       ///< the Noise Texture's Distortion; for a Voronoi, how far a noise moves its coordinates (0: not)
	maxon::Float64 finer;            ///< the frequency factor
	maxon::Float64 mean;             ///< the renderer's mean at the defaults
	maxon::Float64 spread;           ///< the renderer's spread (standard deviation) at the defaults
	maxon::Float64 blenderSpread;    ///< the Blender texture's spread as set up here; 0: not stretched
	maxon::Float64 blenderMean;      ///< the Blender texture's mean as set up here
};

//----------------------------------------------------------------------------------------
/// The look's value at @p at (coordinates already scaled to the look's frequency): Blender's texture of @p look's base with @p octaves,
/// @p lacunarity and @p roughness (Blender's: each octave's amplitude against the one before) where it takes them, stretched to @p look's
/// mean and spread. @p raw: an fBM that takes the octaves is Blender's sum without normalising (its spread grows with the octaves, as
/// Cinema 4D's does; the look's Blender mean and spread are then the raw sum's). Not held to 0..1 (the caller does what its node does
/// after the noise).
//----------------------------------------------------------------------------------------
maxon::Result<NodeOutput> NoiseLookValue(NodeGraph& graph, const NoiseLook& look, const NodeOutput& at, maxon::Float64 octaves, maxon::Float64 lacunarity,
	maxon::Float64 roughness, maxon::Bool raw = false);

} // namespace cyclesrender

#endif // CYCLESRENDER_NOISE_LOOKALIKE_H__
