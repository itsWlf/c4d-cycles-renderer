// SPDX-License-Identifier: Apache-2.0
// Cycles 4D's lights and world in Blender's terms (0.4.0): its soft box, ring light and spot light as the emitting meshes they
// are, its sky and environment as the world, and, in a scene set up for Cycles 4D, the black world and Cinema 4D's own lights at
// the brightness Cycles 4D gives them. Every rule was measured against Cycles 4D itself (build 563, in c4dpy 2027;
// docs/reference/c4d-sdk.md, "Cycles 4D"). The plugin knows Cycles 4D by ids only (cycles4d_ids.h): without
// it no such object is found and nothing here acts. All of it is switched by the Render Settings' Scene Translation > Cycles 4D >
// "Lights and World" (ExportSettings::cycles4dLights).

#ifndef CYCLESRENDER_CYCLES4D_LIGHTS_H__
#define CYCLESRENDER_CYCLES4D_LIGHTS_H__

#include "c4d.h"

#include "../materials/material_export.h"
#include "../materials/node_graph.h"
#include "coords.h"
#include "document_colors.h"
#include "light_export.h"

namespace cyclesrender
{

/// Cycles 4D's render settings in the document's active render data (its video post, 1035287), switched on; nullptr without.
const cinema::BaseVideoPost* FindCycles4DRenderer(const cinema::BaseDocument* doc);

//----------------------------------------------------------------------------------------
/// Whether @p doc is set up for Cycles 4D: its render settings (the video post "Cycles 4D") are in the active render data and
/// switched on. The user sees it in the Render Settings' list of effects; it stays there when Cycles Render is chosen as the
/// renderer (seen in scenes made for Cycles 4D), and a new document has none (measured). In such a scene, with "Lights
/// and World" on, a world without a sky is black and Cinema 4D's lights render as Cycles 4D renders them.
//----------------------------------------------------------------------------------------
maxon::Bool IsSetUpForCycles4D(const cinema::BaseDocument* doc);

/// A colour parameter as Cycles 4D uses it, in the space Blender calculates in: Cycles 4D decodes the sRGB curve of every colour
/// it reads, in a document with OCIO and with Basic colour management alike (measured: a light's (1, 0.5, 0.25) emits (1, 0.214,
/// 0.0508); an Object Material's base colour 0.5 reflects 0.214), and calculates in linear Rec.709.
cinema::Vector Cycles4DColor(const DocumentColors& colors, const cinema::Vector& color);

/// Whether @p op is one of Cycles 4D's light objects (soft box, ring light, spot light) switched on (its green check).
maxon::Bool IsCycles4DLightObject(const cinema::BaseObject* op);

/// Whether @p mesh, a polygon object in the cache of a Cycles 4D light object, is the part that glows: "__loftscreen__" (the soft
/// box's screen) or "__extrlight__" (the ring's annulus and the spot's disc), the names Cycles 4D gives them (read in c4dpy).
maxon::Bool IsCycles4DLightScreen(const cinema::BaseObject* mesh);

//----------------------------------------------------------------------------------------
/// The radiance the screen of the Cycles 4D light object @p light emits, in the space Blender calculates in: its Strength times
/// its Color as Cycles4DColor reads it (measured: the soft box's screen seen face on renders exactly Strength x the decoded
/// Color at strengths 0.002 to 0.9; the card under a soft box and a ring light is linear in both; a Light Material linked in its
/// "Material" and its Texture change nothing). The spot light's disc too, though Cycles 4D renders no light from it (measured, in
/// c4dpy and in the application): Cycles Render lets it shine, a decision (docs/reference/c4d-sdk.md, "Cycles 4D").
/// @p light is not nullptr (IsCycles4DLightObject). @p multiplier is the Render Settings' Light Multiplier.
//----------------------------------------------------------------------------------------
cinema::Vector Cycles4DLightRadiance(const cinema::BaseObject* light, const DocumentColors& colors, maxon::Float64 multiplier = 1.0);

//----------------------------------------------------------------------------------------
/// One of Cinema 4D's own lights (@p light, an Olight) in a scene set up for Cycles 4D, as Cycles 4D renders it (measured on a
/// card at 100 to 800 units): a Blender light of the light's type (omni a point light, spot a spot of its outer angle with the
/// blend of its inner one, infinite and parallel lights a sun, an area light an area light of its size, a disc a disk and every
/// other shape a rectangle) of power brightness x 100 W (a sun brightness x 100 W/m2; an area light pi / 4 of that, Blender 5's
/// area light being 4 / pi as bright as Cycles 4D's of the same power), falling off physically whatever its Falloff says, in its
/// colour as Cycles4DColor reads it. A cyLight tag on it replaces the type (its Light Type, a point light in a new tag), takes its
/// "Intensity Strength Multiplier" in place of the 100 and its Color in place of the light's, sizes a point or
/// spot by its Size (a radius in document units) and sets its shadow and ray visibility. @p multiplier is the Render Settings'
/// Light Multiplier. False when it emits nothing (its "No Light Radiation", a brightness of 0 or below, ambient illumination).
/// @p out gets the type, energy, colour, falloff, sizes and visibility (its place and name are the caller's); @p writer, where
/// what is skipped is named, may be nullptr.
//----------------------------------------------------------------------------------------
maxon::Bool TranslateCycles4DSceneLight(const cinema::BaseObject* light, const Coords& coords, const DocumentColors& colors, maxon::Float64 multiplier,
	BlenderLight& out, SceneWriter* writer);

//----------------------------------------------------------------------------------------
/// The world of a cySky or cyEnvironment (@p sky) wearing @p material (the material of its texture tags, nullptr for none), as a
/// Background shader's output in @p graph. Measured in Cycles 4D: a sky without a Background Material is black (the light it
/// gives a card: 0), as a scene without one; a Background Material's world is its node graph, which no public interface reads
/// (measured), so the world is a uniform colour: the material's average colour as Cinema 4D reports it (MaterialExporter's stand-in for
/// every material it cannot read), read as a Cycles 4D colour, named in the console once per sky. Any other material counts as
/// none (named), and the sky's ray visibility for diffuse, glossy and transmission rays is not translated (named).
//----------------------------------------------------------------------------------------
maxon::Result<NodeOutput> AddCycles4DWorld(MaterialExporter& materials, NodeGraph& graph, const cinema::BaseObject* sky, cinema::BaseMaterial* material);

} // namespace cyclesrender

#endif // CYCLESRENDER_CYCLES4D_LIGHTS_H__
