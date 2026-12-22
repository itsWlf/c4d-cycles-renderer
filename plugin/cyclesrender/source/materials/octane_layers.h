// SPDX-License-Identifier: Apache-2.0
// Octane's materials made of other materials and of parts (0.4.0): the Mix, Composite and Layered materials, the
// Material Layer shader laid over a surface (in a Layered material's slots and in a material's own "Material layer" link), and
// the small material types (Null, Shadow Catcher, Portal), as Blender shader nodes. The surfaces of the parts are
// octane_material.cpp's; how Octane combines them, measured, is in docs/reference/c4d-sdk.md, "Octane".

#ifndef CYCLESRENDER_OCTANE_LAYERS_H__
#define CYCLESRENDER_OCTANE_LAYERS_H__

#include "c4d.h"

#include "node_graph.h"

namespace cyclesrender
{

class OctaneShaders;

/// How deep materials may be nested inside each other (a Mix inside a Mix, a Material Link in a Composite's slot, ...; each material
/// counts once): deeper ones, and loops, render in Octane's default grey and are named. The same bounds nested layer groups.
static const maxon::Int OCTANE_MATERIAL_DEPTH = 8;

//----------------------------------------------------------------------------------------
/// The surface of an Octane material of any type, its console lines through @p shaders (which belongs to @p material):
/// - the Octane Material and Standard Surface: BuildOctaneChannels (octane_material.h), with their own Material Layer;
/// - Mix: (1 - a) Material2 + a Material1 (measured: amount 1 renders Material1), a a float or a texture's red channel (measured);
///   an empty slot is Octane's default diffuse grey of 0.7 (measured);
/// - Composite: the first enabled slot, and each later enabled slot laid over the result by its mask (measured on two and three
///   slots: the first slot's mask counts not, nothing is normalised);
/// - Layered: its base (a slot of the Composite's kinds), the base's own Material Layer, then each Material Layer in the layer slots
///   from the first to the last, each over what is below it (measured; other shaders in a layer slot Octane ignores);
/// - Null: transparent (measured: whatever its opacity); Shadow Catcher: Blender's shadow catcher (the object setting, asked for
///   through OBJECT_SHADOW_CATCHER, material_export.h) on a white diffuse surface; Portal: transparent;
/// - a slot holding a Sub Material or a Material Link renders it; a RefShader or an Octane Material there renders as nothing in
///   Octane (measured), so transparent here;
/// - OpenPBR, Physical Optics and Hair: octane_surfaces.h's; MaterialX Surface: octane_materialx.h's;
/// - Clipping: named, in a plain grey.
/// @p depth counts the materials around this one (0 for the material an object wears): OCTANE_MATERIAL_DEPTH bounds it.
/// Never invalid.
//----------------------------------------------------------------------------------------
maxon::Result<NodeOutput> BuildOctaneMaterialSurface(OctaneShaders& shaders, cinema::BaseMaterial* material, maxon::Int depth);

//----------------------------------------------------------------------------------------
/// @p base with the Material Layer shader @p layer laid over it, as Octane lays it (measured face on under a uniform white):
/// - Diffuse layer: a diffuse surface of its colour mixed over the base by the layer's opacity;
/// - Metallic layer: a metal of its specular colour, mixed over the base by its opacity;
/// - Specular layer: a coating, its colour's reflection weighted by the Fresnel term of its IOR over the base weighted by the rest
///   (black base: 0.04 at IOR 1.5, 0.1837 at 2.5; red base 0.8: 0.808), times its opacity;
/// - Sheen layer: a Sheen BSDF added to the base by its opacity (a look-alike);
/// - Layer group: its layers in order, each over the one before (the group's own opacity counts not, measured).
/// Its "Layer weight" changes nothing measured and is not read. A layer switched off, or a shader that is no Material Layer (said
/// in the console), leaves @p base as it is. @p depth bounds nested groups.
//----------------------------------------------------------------------------------------
maxon::Result<NodeOutput> ApplyOctaneMaterialLayer(OctaneShaders& shaders, cinema::BaseShader* layer, const NodeOutput& base, maxon::Int depth = 0);

//----------------------------------------------------------------------------------------
/// Octane's default material, which an empty slot of a Mix material or an empty base of a Layered one renders as (measured: a
/// diffuse grey of 0.7 under a uniform white).
//----------------------------------------------------------------------------------------
maxon::Result<NodeOutput> OctaneDefaultSurface(OctaneShaders& shaders);

} // namespace cyclesrender

#endif // CYCLESRENDER_OCTANE_LAYERS_H__
