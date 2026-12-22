// SPDX-License-Identifier: Apache-2.0
// Octane's MaterialX Surface material (0.4.0): the material (OCTANE_MATERIALX_SURFACE) takes a graph of MaterialX BSDF nodes in
// its BSDF pin, each a generic Octane Shader of a node type (scene/octane_ids.h, MXB_*) with its inputs by pin id (octane_pins.h).
// The graph becomes Blender shader nodes, each rule measured against Octane's own render (docs/reference/c4d-sdk.md, "Octane",
// "MaterialX Surface"). The MaterialX texture nodes linked into its pins are the shader walker's (octane_nodes.h,
// OctaneShaders::MaterialXTexture; octane_materialx_nodes.cpp).

#ifndef CYCLESRENDER_OCTANE_MATERIALX_H__
#define CYCLESRENDER_OCTANE_MATERIALX_H__

#include "c4d.h"

#include "node_graph.h"

namespace cyclesrender
{

class OctaneShaders;

//----------------------------------------------------------------------------------------
/// The MaterialX Surface material as Blender shader nodes:
/// - the lobes: Oren-Nayar and Burley as the Diffuse BSDF (an Oren-Nayar without energy compensation darkened by its roughness, a
///   look-alike), translucent, subsurface (Random Walk, a look-alike with a fitted colour), sheen (Microfiber), the conductor as the
///   Metallic BSDF by IOR and extinction, the generalized Schlick as its F82 Tint (or a Glossy BSDF weighted by Schlick's term in
///   nodes for another Color90 or exponent, a Refraction BSDF for its transmission), the dielectric as a Principled BSDF (reflection),
///   a Glass BSDF (reflection and transmission) or a Refraction BSDF; a MaterialX roughness is the microfacet's alpha, so Blender's
///   is its square root; each lobe's weight, bump and normal (a MaterialX normalmap node as Blender's Normal Map);
/// - layer: the top plus the base times what the top lets through, by the kind of top (a dielectric: a Fresnel-weighted Glossy BSDF
///   over the base; a generalized Schlick: by its term; a sheen: added, the base darkened by a fitted factor; anything else renders
///   alone, as in Octane); mix as a Mix Shader (an empty input is Octane's grey of 0.7), add as an Add Shader, multiply as a factor
///   carried down into the lobes' colours;
/// - the common stack (a coat over a metal mixed in over a dielectric over a diffuse, with a sheen) as one Principled BSDF, where all
///   but the coat have the same normal;
/// - the surface's own pins: the EDF as an emission added (from the front), opacity as a mix with a transparent surface,
///   displacement and round edges as OpenPBR's.
/// What it leaves out is named (thin film, retro-reflection, tangents, the switches). An empty BSDF pin is Octane's default grey; a
/// graph that cannot be followed becomes a look-alike of its first diffuse colour and first roughness, named. A loop in the graph is
/// cut and named, and the nodes built are bounded, a shared one counting each time it is used. Never invalid.
//----------------------------------------------------------------------------------------
maxon::Result<NodeOutput> BuildOctaneMaterialX(OctaneShaders& shaders, cinema::BaseMaterial* material);

} // namespace cyclesrender

#endif // CYCLESRENDER_OCTANE_MATERIALX_H__
