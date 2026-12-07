// SPDX-License-Identifier: Apache-2.0
// Octane's newer material types (0.4.0, O8): OpenPBR and Physical Optics, which keep their inputs by Octane's pin ids in the
// sub-containers of a "dynamic" node (scene/octane_ids.h, OCTANE_NODE_PIN_VALUES and _LINKS), and the Hair material. What each
// becomes, measured against Octane's render, is in docs/reference/c4d-sdk.md, "Octane", "OpenPBR, Physical Optics and Hair".

#ifndef CYCLESRENDER_OCTANE_SURFACES_H__
#define CYCLESRENDER_OCTANE_SURFACES_H__

#include "c4d.h"

#include "node_graph.h"

namespace cyclesrender
{

class OctaneShaders;

//----------------------------------------------------------------------------------------
/// OpenPBR (OCTANE_OPENPBR_MATERIAL) as a Principled BSDF, input for input as Redshift's OpenPBR (redshift_material.cpp), measured
/// face on under a uniform white: base colour x weight, metalness, specular weight x 0.5 as the Specular IOR Level and its colour as
/// the tint, roughness and IOR as they are; the transmission a second, glass Principled BSDF mixed in by its weight; coat (its colour
/// the Coat Tint), fuzz (as the sheen), subsurface, thin film (micrometres, with its weight), opacity; the emission its luminance
/// times its colour as the radiance, from the front only; the diffuse model "Oren-Nayar (energy preserving)" (the default) as
/// Blender's Diffuse Roughness, "Oren-Nayar" as a darkening of the base colour (a look-alike). A texture linked into a pin replaces its value (measured). Its own
/// Material Layer is laid over it. What it leaves out is named. Never invalid.
//----------------------------------------------------------------------------------------
maxon::Result<NodeOutput> BuildOctaneOpenPbr(OctaneShaders& shaders, cinema::BaseMaterial* material);

//----------------------------------------------------------------------------------------
/// Physical Optics (OCTANE_PHYSICAL_OPTICS) as a look-alike: a Principled BSDF of its albedo (what a closed object scatters inside;
/// measured: a ball of albedo 0.7 renders 0.71 face on, a plane only its reflection), metallic and edge tint, roughness, IOR, thin
/// film and opacity, with Blender's Refraction BSDF of its transmission colour added where that is not black. Its optical effects
/// (gratings, birefringence, polarisation, coherence, dispersion, retro-reflection) are named. Never invalid.
//----------------------------------------------------------------------------------------
maxon::Result<NodeOutput> BuildOctanePhysicalOptics(OctaneShaders& shaders, cinema::BaseMaterial* material);

//----------------------------------------------------------------------------------------
/// The Hair material (OCTANE_HAIR_MATERIAL) as Blender's Principled Hair BSDF (Chiang's model, as Octane's; measured on mesh balls,
/// where both renderers shade it along the surface's UV direction and agree): the albedo as its direct colouring, melanin and
/// pheomelanin as the colour of a fitted absorption (a look-alike); the longitudinal and azimuthal roughness as its roughness and
/// radial roughness; IOR; the offset as a look-alike; opacity mixed with a transparent surface; an emission added. Eevee shades the
/// BSDF as a diffuse of its colour. The specular colour, the randomness and what else it leaves out are named. Never invalid.
//----------------------------------------------------------------------------------------
maxon::Result<NodeOutput> BuildOctaneHair(OctaneShaders& shaders, cinema::BaseMaterial* material);

} // namespace cyclesrender

#endif // CYCLESRENDER_OCTANE_SURFACES_H__
