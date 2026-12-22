// SPDX-License-Identifier: Apache-2.0
// Redshift's Sun & Sky object and its Physical Sun as Blender's Sky Texture and a sun light: a look-alike fitted to
// Redshift's own renders (0.3.0; the numbers in docs/reference/c4d-sdk.md, "Redshift's Sun & Sky"). The world and the sun
// light themselves are written by environment_export.cpp and light_export.cpp, which call these; Octane's Daylight borrows
// the lone sun's shape (octane_light.cpp).

#ifndef CYCLESRENDER_REDSHIFT_SKY_H__
#define CYCLESRENDER_REDSHIFT_SKY_H__

#include "c4d.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
/// What Blender is given for a Redshift sky at a sun elevation: Blender's sky model (the Sky Texture's sky_type), the
/// factor on its radiance and the colour it is multiplied by (both fitted so that the sky lights a horizontal plane as
/// Redshift's does, by luminance and colour), and the irradiance of Redshift's sun on a plane facing it (linear
/// Rec.709). Measured with Redshift 2027.0.0 at the elevations 5, 10, 20, 35, 50, 70 and 89 degrees (linearly
/// between them; below 5 the sun's light falls linearly to nothing at the horizon), Blender 5.2.3.
//----------------------------------------------------------------------------------------
struct RedshiftSkyFit
{
	const maxon::Char* blenderModel = "MULTIPLE_SCATTERING";	///< the Sky Texture's sky_type; a literal, never freed
	maxon::Float64 skyFactor = 0.0;														///< the factor on Blender's sky's radiance, for what it lights
	/// What the camera sees of the sky against what lights: Redshift's sky looks other than Blender's lights alike, so
	/// the camera's Blender sky is scaled apart (by the mean of five views above the horizon away from the sun).
	maxon::Float64 cameraFactor = 1.0;
	cinema::Vector skyTint = cinema::Vector(1.0);							///< the colour Blender's sky is multiplied by (luminance 1), linear Rec.709
	cinema::Vector sunIrradiance;          ///< W/m2 in Blender's terms, on a plane facing the sun, linear Rec.709
};

/// A colour of linear Rec.709 (the tables here) in the space Blender calculates in for a document of @p colors.
cinema::Vector RedshiftSkyColor(const class DocumentColors& colors, const cinema::Vector& rec709);

/// The fit for a Redshift sky model (REDSHIFT_SKY_MODEL: Hosek-Wilkie 0, Preetham 1, PRG Clear Sky 2; any other number is
/// taken as PRG Clear Sky) with the sun @p elevationDegrees above the horizon (above 89 as at 89).
RedshiftSkyFit GetRedshiftSkyFit(maxon::Int32 redshiftModel, maxon::Float64 elevationDegrees);

/// The irradiance of a Physical Sun light that belongs to no Sun & Sky, at Intensity 1, on a plane facing it (linear
/// Rec.709), by the elevation it shines from; measured as GetRedshiftSkyFit's sun.
cinema::Vector GetRedshiftLoneSunIrradiance(maxon::Float64 elevationDegrees);

/// The Physical Sun joined to a Sun & Sky, while it is switched on, else nullptr. Joined is what Redshift's "Create Physical
/// Sun" leaves: the sky links the light (REDSHIFT_SKY_SUN) and the light names the sky (REDSHIFT_LIGHT_PARENT). A link one way
/// joins nothing (measured on a pair made by a script): the sky keeps its own position and the light shines by itself.
const cinema::BaseObject* GetRedshiftSkySun(const cinema::BaseObject* sky, const cinema::BaseDocument* doc);

/// Whether @p light is a Physical Sun that a Sun & Sky renders as its own sun: joined to a sky (GetRedshiftSkySun) that
/// renders (its green check, its render dot and those above it, its layer), so that it is not a light by itself (measured:
/// such a sun's own intensity changes nothing; it lights by itself only when its sky is switched off).
maxon::Bool IsSunOfRedshiftSky(const cinema::BaseObject* light, const cinema::BaseDocument* doc);

//----------------------------------------------------------------------------------------
/// Where the sky's sun stands, a unit vector in Cinema 4D's world axes: against its joined sun light's +Z (where that
/// shines from; measured: Redshift's sky follows a joined sun's turn), else from the sky's Altitude and Azimuth in its
/// own axes (azimuth 0 towards +Z, 180 towards -Z, measured; which way 90 turns is assumed: towards +X).
/// @param[out] linked  Whether a joined sun (GetRedshiftSkySun) gave it.
//----------------------------------------------------------------------------------------
cinema::Vector GetRedshiftSkySunDirection(const cinema::BaseObject* sky, const cinema::Matrix& skyMg, const cinema::BaseDocument* doc, maxon::Bool& linked);

} // namespace cyclesrender

#endif // CYCLESRENDER_REDSHIFT_SKY_H__
