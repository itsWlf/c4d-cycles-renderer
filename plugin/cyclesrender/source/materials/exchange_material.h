// SPDX-License-Identifier: Apache-2.0
// Node materials no other translator reads (and Redshift materials whose surface node redshift_material.h does not know), through Cinema 4D's own material exchange.

#ifndef CYCLESRENDER_EXCHANGE_MATERIAL_H__
#define CYCLESRENDER_EXCHANGE_MATERIAL_H__

#include "c4d.h"

#include "node_graph.h"

namespace cyclesrender
{

class MaterialExporter;

//----------------------------------------------------------------------------------------
/// Cinema 4D can describe any of its materials as an Autodesk Standard Surface: a fixed list
/// of numbers and colours, each optionally with a texture (maxon::material::
/// MaterialExportInterface, the same thing its FBX and USD exporters use). This builds a
/// Principled BSDF from that description. It is an approximation by nature: whatever a node
/// graph computes is reduced to that list, and Cinema 4D bakes what does not fit.
///
/// Used: base colour and weight, metalness, specular weight, roughness and IOR, transmission, coat (weight, roughness,
/// IOR), emission, opacity; and, where the material's exporter set them (0.4.0): the sheen (the description's own
/// default of 0.8 is not one), the normal as a Normal Map, the specular colour, diffuse roughness, anisotropy and its
/// rotation, coat and sheen colour, sheen roughness, thin film. Textures are used for the colours, metalness, roughness,
/// transmission, coat weight and roughness, sheen and opacity; a texture on base weight, specular, IOR, coat IOR or emission
/// strength is left out and named in the console. Named when the material uses them: subsurface, the transmission's colour,
/// depth, scatter, dispersion and extra roughness, coat normal, thin walled.
///
/// A Standard node material's colours and pictures are read by how this Cinema 4D encodes them (ExchangeAppliesSrgbCurve).
/// Its graph is read besides for what the description has no place for or describes wrongly: a displacement, a diffuse
/// layer's roughness, a reflecting layer's anisotropy and the transparency's blurriness are named; a metal layer on top
/// becomes a metal (the description calls it a diffuse colour).
///
/// @param[in] exporter  The exporter of the scene: its colour settings, its images, its bake resolution and its warnings.
/// @param[in,out] graph  The material's graph of Cycles nodes, which gets the Principled BSDF and its textures.
/// @param[in] material  The material to describe.
/// @param[out] surface  The surface output of the nodes added to @p graph.
/// @return              False, with nothing added, when Cinema 4D could not describe the material.
//----------------------------------------------------------------------------------------
maxon::Result<maxon::Bool> BuildExchangeSurface(MaterialExporter& exporter, NodeGraph& graph, cinema::BaseMaterial* material, NodeOutput& surface);

//----------------------------------------------------------------------------------------
/// Whether this Cinema 4D's exchange hands a Standard node material's colours and pictures over with the sRGB curve
/// applied (2025, 2026 and 2027 do, 2024 does not: measured, the table in exchange_material.cpp). Measured once per session
/// with a material made for it (a colour of 0.5 described, read back), on the first call; any thread.
/// @param[out] measured  Optional: false when the measurement failed and the Cinema 4D version decided.
/// @return               True when the curve is applied.
//----------------------------------------------------------------------------------------
maxon::Bool ExchangeAppliesSrgbCurve(maxon::Bool* measured = nullptr);

} // namespace cyclesrender

#endif // CYCLESRENDER_EXCHANGE_MATERIAL_H__
