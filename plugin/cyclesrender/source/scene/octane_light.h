// SPDX-License-Identifier: Apache-2.0
// OctaneRender's lights: a Cinema 4D light with the Octane Light tag, read as Octane reads it (not as the Cinema 4D light under
// the tag) and written as a Blender light. Measured against Octane's own render (0.4.0; docs/reference/c4d-sdk.md, "Octane",
// "Lights").

#ifndef CYCLESRENDER_OCTANE_LIGHT_H__
#define CYCLESRENDER_OCTANE_LIGHT_H__

#include "c4d.h"

#include "coords.h"
#include "document_colors.h"
#include "light_export.h"
#include "scene_writer.h"

namespace cyclesrender
{

/// The Octane Light tag on @p light (the first one), or nullptr; only one of Cinema 4D's own lights carries one that counts.
const cinema::BaseTag* FindOctaneLightTag(const cinema::BaseObject* light);

//----------------------------------------------------------------------------------------
/// Whether @p light is read as Octane's light: one of Cinema 4D's lights with an Octane Light tag. Such a light is never read as
/// the Cinema 4D light under the tag: with the tag's switch ("Enable") off it emits nothing, as in Octane (measured); a Cycles
/// Light tag whose Light tab is on wins over both (light_export.cpp, ExportLight; docs/architecture.md, decision 51).
//----------------------------------------------------------------------------------------
maxon::Bool IsOctaneLight(const cinema::BaseObject* light);

//----------------------------------------------------------------------------------------
/// What the Octane light @p light (IsOctaneLight) is in Blender's terms, measured against Octane 2027.1-2.0.5:
///
/// - Its radiance per watt (with "Surface brightness" on) is 0.7 times the black body's colour of luminance 1 (Normalize on;
///   off, Planck's luminance relative to 6500 K's over 3.863, as Octane's Blackbody emission), or a constant "Texture" linked in
///   its place (RGB Spectrum, Float) times that colour; the Texture type 0.7 times its texture (0.7 when none is linked). "Use
///   light color" puts the Cinema 4D light's colour times its brightness in the place of the 0.7 (the Texture type twice that).
///   With "Surface brightness" off the radiance is that times 2.2282 / A, A the light's own surface in m2 without its scale
///   (Octane's emission rule; a disc is a 16-sided polygon there).
/// - The shape is the Cinema 4D light's area shape: a rectangle (also for a line, a hemisphere and an object, which Octane renders
///   as a rectangle of Size X by Size Y) and a disc as Blender's area light, a sphere (diameter Size X) as a point light with that
///   radius; a cylinder and a cube, which Blender has no light of, as a sphere of the same surface and power (named). The object's
///   scale counts on the size, not on the radiance. One-sided unless "Double sided" (BlenderLight::twoSided).
/// - A spot light (Octane's "spot light" command) is Blender's spot of the Cinema 4D light's cone, matched on its axis: its
///   intensity per watt 0.0192 sin^2(c) of the radiance with "Surface brightness", 2.2282 x 0.591 sin^2(c) / c^2 without, c half
///   the outer angle (fitted at 30 and 60 degrees); Octane's falls off from the axis gradually (named).
/// - An infinite light with the tag's "not a toon light" (Octane's Directional command) is a sun of 0.01605 W/m2 per watt of
///   radiance, its spread the sun's angle (a look-alike, named); an omni light and an infinite light without it are toon lights,
///   which light only toon materials: left out, named.
/// - "Use analytics" (the analytic light) is the area light with Blender's spread of its spread angle (a look-alike, named).
/// - A spotlight distribution in the tag's "Distribution" on an area light (0.5.0) is a beam (BlenderLight::beamOuter): what the
///   light shines towards a direction at the angle a from the distribution's axis is smoothstep(c, h c, a) of it, c half its cone
///   angle and h its hardness, and 1 / 0.7 times as bright inside (measured; Cycles only, through the light's node tree).
/// - Visibility: camera ("Camera visibility"), diffuse, glossy and transmission ("Visible on diffuse", "on specular"), volume
///   scatter; "Cast shadows". Not translated and named once per light: opacity and general visibility below 1 (seen by the camera
///   only, in Octane), "Shadow visibility" off, another distribution (an IES file) or one on a spot or sphere light, a medium, "Keep
///   instance power", "Transparent emission" off, barn doors changed from their defaults, motion data, "Use in post volume",
///   trace sets, a texture that is not constant, the Project tab's list while the kernel's "C4D Light Linking" is off. The light
///   pass ID counts through the Octane Object tag's light pass mask (0.5.0: scene/octane_object.h).
///
/// @param[in] light       The light; one without the tag gives false.
/// @param[in] coords      The document's units to Blender's metres.
/// @param[in] colors      Linear Rec.709 to the space the render calculates in.
/// @param[in] multiplier  The "Light Multiplier" render setting.
/// @param[in] mg          The light's global matrix: its scale counts on the size.
/// @param[out] out        Gets the type, shape, sizes, energy, colour and visibility; its place and name are the caller's.
/// @param[in] writer      Where what is not translated is named; nullptr names nothing.
/// @return  False when the light emits nothing (tag off, power 0, a toon light): it is left out.
//----------------------------------------------------------------------------------------
maxon::Bool TranslateOctaneLight(const cinema::BaseObject* light, const Coords& coords, const DocumentColors& colors, maxon::Float64 multiplier,
	const cinema::Matrix& mg, BlenderLight& out, SceneWriter* writer);

/// Whether Octane follows a Cinema 4D light's own Project tab (its include or exclude list) in @p doc: only while the "C4D Light
/// Linking" switch of the kernel its render settings use is on (off by default; measured with path tracing: off, the list changes
/// nothing). False without Octane's render settings.
maxon::Bool OctaneFollowsLightLists(const cinema::BaseDocument* doc);

/// The Daylight tag on @p light (one of Cinema 4D's lights), or nullptr. The same as FindOctaneDaylight (octane_environment.h).
const cinema::BaseTag* FindOctaneDaylightTag(const cinema::BaseObject* light);

//----------------------------------------------------------------------------------------
/// The sun of Octane's Daylight tag on @p light (an infinite light; its sky is the world: octane_environment.h), as a Blender sun
/// shining along the light: a look-alike fitted at one sun elevation (docs/reference/c4d-sdk.md, "Octane", "Daylight"). False
/// (named) for the planetary environment and when it emits nothing (a visible environment, a power or sun intensity of 0, a sun
/// below the horizon). The parameters are TranslateOctaneLight's; @p coords is not used. The camera does not see this sun.
//----------------------------------------------------------------------------------------
maxon::Bool TranslateOctaneDaylightLight(const cinema::BaseObject* light, const Coords& coords, const DocumentColors& colors, maxon::Float64 multiplier,
	const cinema::Matrix& mg, BlenderLight& out, SceneWriter* writer);

} // namespace cyclesrender

#endif // CYCLESRENDER_OCTANE_LIGHT_H__
