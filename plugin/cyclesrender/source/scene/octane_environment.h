// SPDX-License-Identifier: Apache-2.0
// OctaneRender's environments as Blender's world: the Environment tag on a Sky object (a colour, a texture, an HDRI with its
// power and offsets, the primary and the visible environment), Octane's default environment for a scene set up for Octane, and
// what tells such a scene. Measured against Octane's own render (0.4.0; docs/reference/c4d-sdk.md, "Octane", "Environments").
// The world itself is written by environment_export.cpp, which calls these.

#ifndef CYCLESRENDER_OCTANE_ENVIRONMENT_H__
#define CYCLESRENDER_OCTANE_ENVIRONMENT_H__

#include "c4d.h"

#include "../materials/material_export.h"
#include "../materials/node_graph.h"
#include "environment_export.h"

namespace cyclesrender
{

/// Octane's renderer in the document's active render data (its video post, which holds Octane's render settings and which a scene
/// set up for Octane keeps when Cycles Render is chosen), or nullptr. A new document has none, with Octane loaded too (measured).
const cinema::BaseVideoPost* FindOctaneRenderer(const cinema::BaseDocument* doc);

/// Whether @p doc is set up for Octane: Octane's renderer in its render data (FindOctaneRenderer), or Octane's own settings on the
/// document (the container OCTANE_DOCUMENT_SETTINGS holds anything; empty in a new document, measured).
maxon::Bool IsSetUpForOctane(const cinema::BaseDocument* doc);

/// Octane's default environment, which lights a scene that has none (no Sky object renders): a uniform white of radiance 1
/// (measured: a white diffuse plane renders 0.9996; the render settings' hidden environment colour, 3190, changes nothing).
static const cinema::Vector OCTANE_DEFAULT_WORLD_COLOR = cinema::Vector(1.0);

/// The Octane Environment tag on the Sky object @p sky (the first one), or nullptr.
const cinema::BaseTag* FindOctaneEnvironmentTag(const cinema::BaseObject* sky);

/// Octane's Daylight tag on the light @p light (the first one), or nullptr. Such a light is an Octane environment too: its sky is the
/// world (AddOctaneEnvironment), its sun a light (scene/octane_light.h, TranslateOctaneDaylightLight).
const cinema::BaseTag* FindOctaneDaylight(const cinema::BaseObject* light);

//----------------------------------------------------------------------------------------
/// The roles the Sky @p sky with an Octane Environment tag asks for: a primary environment (the tag's type) lights the scene and is
/// what the camera sees; a visible environment is what the camera sees while its "Backplate" is on (and reflections and
/// refractions with their switches, which ExportWorldItem gives it), and lights nothing. Measured: a visible environment's colour
/// is seen and the primary's lights a white plane. @p sky may also be a light with Octane's Daylight tag (FindOctaneDaylight),
/// which keeps the same choices under ids of its own; this holds for IsOctaneBackplate and GetOctaneVisibleRays too. An object
/// that is neither has no role.
//----------------------------------------------------------------------------------------
EnvironmentRoles GetOctaneEnvironmentRoles(const cinema::BaseObject* sky);

/// Whether the Octane environment @p sky is a visible environment that the camera sees: Octane shows it in front of any primary
/// environment, wherever the Skies are in the Object Manager (scene/scene_exporter.cpp, WriteWorld).
maxon::Bool IsOctaneBackplate(const cinema::BaseObject* sky);

/// What else than the camera's rays sees a visible environment (its "Reflections" and "Refractions" switches; untested: a mirror
/// in Octane's render did not tell them apart), as Blender's glossy and transmission rays.
struct OctaneVisibleRays
{
	maxon::Bool glossy = false;				///< "Reflections": Blender's glossy rays see it
	maxon::Bool transmission = false;	///< "Refractions": Blender's transmission rays see it
};
/// The rays of the visible environment @p sky; both false for a primary environment and for an object that is no Octane environment.
OctaneVisibleRays GetOctaneVisibleRays(const cinema::BaseObject* sky);

//----------------------------------------------------------------------------------------
/// The world of the Octane Environment tag on @p sky at @p mg, as a Background shader's output. Measured against Octane: the tag's
/// texture times its power is the radiance seen and lighting (an RGB Spectrum of (0.5, 0.25, 0.1) at power 1 shows and lights a
/// white plane as exactly that, power 2 and 0.5 scale it; Octane's colours are linear Rec.709); a tag without a texture is black.
/// A texture is walked by the Octane shader walker (materials/octane_nodes.h) at the direction's place in a spherical picture:
/// looking along the Sky's direction d = M v (Octane applies the Sky's matrix M to the view direction v, the other way round than
/// a Cinema 4D Sky's material: measured with the Sky turned by H 90), U = 0.5 + atan2(d.x, d.z) / 2 pi - RotX and V (from the
/// bottom) = 0.5 + asin(d.y) / pi - RotY: +Z sees the picture's middle, +X its three-quarter point, up its top row; RotX and RotY
/// are offsets in turns along U and V (measured: RotX 0.25 shows at +Z what +X showed, RotY 0.25 shows at the horizon what lay 45
/// degrees below). Named once: the medium, the AO texture, the exclusion list, a texture that cannot be translated, a shader of Cinema 4D's in it. For a light
/// with Octane's Daylight tag the world is its sky instead: Blender's Sky Texture without the sun disc, a look-alike that is named.
/// A Sky without the tag gives a black world.
/// @param[in] materials					The material exporter: its document, colour conversion and warnings.
/// @param[in] graph							The world's graph, which gets the nodes.
/// @param[in] sky								The Sky with the Environment tag, or the light with the Daylight tag.
/// @param[in] mg									Its global matrix.
/// @return												The Background shader's output.
//----------------------------------------------------------------------------------------
maxon::Result<NodeOutput> AddOctaneEnvironment(MaterialExporter& materials, NodeGraph& graph, const cinema::BaseObject* sky, const cinema::Matrix& mg);

} // namespace cyclesrender

#endif // CYCLESRENDER_OCTANE_ENVIRONMENT_H__
