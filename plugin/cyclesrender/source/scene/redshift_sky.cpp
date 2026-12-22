// SPDX-License-Identifier: Apache-2.0
// Redshift's Sun & Sky as Blender's Sky Texture and a sun light (redshift_sky.h). The tables are fitted from Redshift
// 2027.0.0's renders (a Sun & Sky with its Physical Sun as Redshift joins them, the sky's irradiance on a horizontal plane
// in the shadow of a ball that hides the sun, the sun's as the rest, GI on) and Blender 5.2.3's (the Sky Texture without
// its sun disc, at strength 1); docs/reference/c4d-sdk.md, "Redshift's Sun & Sky", has how.

#include "redshift_sky.h"

#include "orslight.h"

#include "document_colors.h"
#include "parameters.h"
#include "redshift_ids.h"

namespace cyclesrender
{

namespace
{

// Per Redshift sky model, by sun elevation in degrees: the factor on Blender's sky, the camera's factor on top of it, the
// sun's irradiance facing it (linear Rec.709 r, g, b). First fitted from Blender alone, then corrected by Cycles Render's
// render of the same scene against Redshift's on a plane of albedo 0.5 (without Blender's denoiser: a first correction
// from denoised renders was 25 % off).
// Redshift's Normalization Mode, Disk Intensity, Disk Scale, Glow Intensity, Ozone and the sun light's own Intensity
// changed neither (measured at 10 and 35 degrees).
struct SkyRow
{
	maxon::Float64 elevation;		// the sun's, degrees above the horizon
	maxon::Float64 factor;			// on Blender's sky (RedshiftSkyFit::skyFactor)
	maxon::Float64 camera;			// on top of it for what the camera sees (RedshiftSkyFit::cameraFactor)
	maxon::Float64 r, g, b;			// the sun's irradiance facing it, linear Rec.709
};

struct SkyModel
{
	maxon::Int32 redshift;				// REDSHIFT_SKY_MODEL's number
	const maxon::Char* blender;		// the Sky Texture's sky_type
	maxon::Float64 tint[3];       ///< the colour Blender's sky is multiplied by (luminance 1)
	SkyRow rows[7];
};

static const SkyModel SKY_MODELS[] =
{
	// PRG Clear Sky -> Blender's Multiple Scattering (the light's colour within 1 % of Redshift's after the tint)
	{ 2, "MULTIPLE_SCATTERING", { 1.1583, 0.9495, 1.0343 }, {
		{ 5, 0.06989, 0.9442, 2.47493, 1.26951, 0.48801 },
		{ 10, 0.07133, 0.9474, 4.07441, 2.72620, 1.66850 },
		{ 20, 0.07487, 0.9599, 5.49010, 4.24018, 3.26249 },
		{ 35, 0.07794, 0.9783, 6.26330, 5.15108, 4.38966 },
		{ 50, 0.07952, 1.0030, 6.56777, 5.51925, 4.90254 },
		{ 70, 0.08098, 1.0183, 6.75108, 5.74449, 5.20340 },
		{ 89, 0.08174, 1.0646, 6.79497, 5.80335, 5.29681 } } },
	// Hosek-Wilkie -> Blender's Hosek / Wilkie
	{ 0, "HOSEK_WILKIE", { 0.9771, 1.0056, 1.012 }, {
		{ 5, 3.51994, 1.0082, 1.70759, 1.18410, 0.45043 },
		{ 10, 3.54904, 1.0093, 4.32761, 3.53613, 2.01087 },
		{ 20, 3.60935, 1.0124, 7.33209, 6.55741, 4.66872 },
		{ 35, 3.68512, 1.0170, 9.21436, 8.57128, 6.73733 },
		{ 50, 3.75931, 1.0231, 10.03401, 9.48463, 7.75480 },
		{ 70, 3.84469, 1.0211, 10.50125, 10.02014, 8.37979 },
		{ 89, 3.86660, 1.2904, 10.62782, 10.16205, 8.55022 } } },
	// Preetham -> Blender's Preetham
	{ 1, "PREETHAM", { 1.0025, 0.9996, 0.9968 }, {
		{ 5, 0.20866, 1.0414, 1.70469, 1.18342, 0.45401 },
		{ 10, 0.36801, 1.0446, 4.32105, 3.53379, 2.01615 },
		{ 20, 0.59849, 1.0550, 7.33460, 6.55803, 4.66152 },
		{ 35, 0.82424, 1.0732, 9.22564, 8.57173, 6.70695 },
		{ 50, 0.98443, 1.0871, 10.04353, 9.48281, 7.72791 },
		{ 70, 1.16305, 1.0971, 10.51842, 10.02023, 8.35700 },
		{ 89, 1.34375, 1.2305, 10.66153, 10.16852, 8.51181 } } },
};

// A Physical Sun that belongs to no sky, at Intensity 1: its irradiance facing it (linear Rec.709), by elevation.
static const SkyRow LONE_SUN[] =
{
	{ 5, 1.0, 1.0, 67.3147, 34.5276, 13.2441 },
	{ 10, 1.0, 1.0, 110.5807, 74.1045, 45.5281 },
	{ 20, 1.0, 1.0, 148.3498, 115.1233, 89.3648 },
	{ 35, 1.0, 1.0, 168.8679, 139.6691, 120.0605 },
	{ 50, 1.0, 1.0, 177.1307, 149.7100, 134.1143 },
	{ 70, 1.0, 1.0, 182.4094, 155.9915, 142.2824 },
	{ 89, 1.0, 1.0, 183.5569, 157.4756, 144.6142 },
};

// The row at @p elevation, linear between the measured ones; the sun's light falls linearly to nothing from the lowest
// measured elevation to the horizon (and is nothing below it), the factor stays the lowest's.
static SkyRow Interpolate(const SkyRow* rows, maxon::Int count, maxon::Float64 elevation)
{
	if (elevation <= rows[0].elevation)
	{
		SkyRow row = rows[0];
		const maxon::Float64 fade = maxon::ClampValue(elevation / rows[0].elevation, 0.0, 1.0);
		row.r *= fade;
		row.g *= fade;
		row.b *= fade;
		return row;
	}
	for (maxon::Int i = 1; i < count; ++i)
	{
		if (elevation <= rows[i].elevation)
		{
			const SkyRow& a = rows[i - 1];
			const SkyRow& b = rows[i];
			const maxon::Float64 t = (elevation - a.elevation) / (b.elevation - a.elevation);
			return SkyRow { elevation, a.factor + t * (b.factor - a.factor), a.camera + t * (b.camera - a.camera), a.r + t * (b.r - a.r), a.g + t * (b.g - a.g),
				a.b + t * (b.b - a.b) };
		}
	}
	return rows[count - 1];
}

// The Sun & Sky a Redshift light names as its own (REDSHIFT_LIGHT_PARENT), or nullptr.
const cinema::BaseObject* OwningSky(const cinema::BaseObject* light, const cinema::BaseDocument* doc)
{
	const cinema::GeData data = GetParameterData(light, REDSHIFT_LIGHT_PARENT);
	const cinema::BaseList2D* const owner = data.GetType() == cinema::DA_ALIASLINK ? data.GetLink(doc) : nullptr;
	return owner && owner->GetType() == Orssky ? static_cast<const cinema::BaseObject*>(owner) : nullptr;
}

// Whether the sky renders, by the scene walk's rule for it (SceneExporter::Walk): its green check on; its render dot, or the
// nearest set one above it, not off; no hidden layer on it or above it.
maxon::Bool IsSkyRendered(const cinema::BaseObject* sky, const cinema::BaseDocument* doc)
{
	if (!sky->GetDeformMode())
		return false;
	maxon::Bool dotOn = false;
	for (const cinema::BaseObject* op = sky; op; op = op->GetUp())
	{
		const cinema::LayerData* const layer = op->GetLayerData(doc);
		if (layer && !layer->render)
			return false;
		const maxon::Int32 mode = op->GetRenderMode();
		if (mode == MODE_OFF && !dotOn)
			return false;
		if (mode == MODE_ON)
			dotOn = true;
	}
	return true;
}

} // namespace

cinema::Vector RedshiftSkyColor(const DocumentColors& colors, const cinema::Vector& rgb)
{
	// Rec.709's primaries to CIE XYZ (IEC 61966-2-1, D65), then DocumentColors' own way into the render space.
	const cinema::Vector xyz(0.4124564 * rgb.x + 0.3575761 * rgb.y + 0.1804375 * rgb.z, 0.2126729 * rgb.x + 0.7151522 * rgb.y + 0.0721750 * rgb.z,
		0.0193339 * rgb.x + 0.1191920 * rgb.y + 0.9503041 * rgb.z);
	return colors.FromXyz(xyz);
}

RedshiftSkyFit GetRedshiftSkyFit(maxon::Int32 redshiftModel, maxon::Float64 elevationDegrees)
{
	const SkyModel* model = &SKY_MODELS[0];
	for (const SkyModel& candidate : SKY_MODELS)
	{
		if (candidate.redshift == redshiftModel)
			model = &candidate;
	}
	const SkyRow row = Interpolate(model->rows, SIZEOF(model->rows) / SIZEOF(model->rows[0]), elevationDegrees);
	RedshiftSkyFit fit;
	fit.blenderModel = model->blender;
	fit.skyFactor = row.factor;
	fit.cameraFactor = row.camera;
	fit.skyTint = cinema::Vector(model->tint[0], model->tint[1], model->tint[2]);
	fit.sunIrradiance = cinema::Vector(row.r, row.g, row.b);
	return fit;
}

cinema::Vector GetRedshiftLoneSunIrradiance(maxon::Float64 elevationDegrees)
{
	const SkyRow row = Interpolate(LONE_SUN, SIZEOF(LONE_SUN) / SIZEOF(LONE_SUN[0]), elevationDegrees);
	return cinema::Vector(row.r, row.g, row.b);
}

const cinema::BaseObject* GetRedshiftSkySun(const cinema::BaseObject* sky, const cinema::BaseDocument* doc)
{
	if (!sky || !doc)
		return nullptr;
	const cinema::GeData data = GetParameterData(sky, REDSHIFT_SKY_SUN);
	const cinema::BaseList2D* const linked = data.GetType() == cinema::DA_ALIASLINK ? data.GetLink(doc) : nullptr;
	if (!linked || linked->GetType() != Orslight)
		return nullptr;
	const cinema::BaseObject* const sun = static_cast<const cinema::BaseObject*>(linked);
	// Joined as Redshift's "Create Physical Sun" leaves them: the sky links a Physical Sun, and that names the sky.
	return sun->GetDeformMode() && GetIntParameter(sun, REDSHIFT_LIGHT_TYPE, 0) == REDSHIFT_LIGHT_TYPE_PHYSICALSUN && OwningSky(sun, doc) == sky ? sun : nullptr;
}

maxon::Bool IsSunOfRedshiftSky(const cinema::BaseObject* light, const cinema::BaseDocument* doc)
{
	if (!light || !doc || light->GetType() != Orslight)
		return false;
	const cinema::BaseObject* const sky = OwningSky(light, doc);
	return sky && GetRedshiftSkySun(sky, doc) == light && IsSkyRendered(sky, doc);
}

cinema::Vector GetRedshiftSkySunDirection(const cinema::BaseObject* sky, const cinema::Matrix& skyMg, const cinema::BaseDocument* doc, maxon::Bool& linked)
{
	linked = false;
	if (const cinema::BaseObject* const sun = GetRedshiftSkySun(sky, doc))
	{
		const cinema::Vector shines = sun->GetMg().sqmat.v3;
		if (shines.GetLength() > 0.0)
		{
			linked = true;
			return -shines.GetNormalized();
		}
	}
	const maxon::Float64 altitude = GetFloatParameter(sky, REDSHIFT_SKY_ALTITUDE, maxon::PI * 0.25);
	const maxon::Float64 azimuth = GetFloatParameter(sky, REDSHIFT_SKY_AZIMUTH, maxon::PI * 0.5);
	const cinema::Vector local(maxon::Cos(altitude) * maxon::Sin(azimuth), maxon::Sin(altitude), maxon::Cos(altitude) * maxon::Cos(azimuth));
	const cinema::Vector world = skyMg.sqmat.v1.GetNormalized() * local.x + skyMg.sqmat.v2.GetNormalized() * local.y + skyMg.sqmat.v3.GetNormalized() * local.z;
	return world.GetLength() > 0.0 ? world.GetNormalized() : cinema::Vector(0.0, 1.0, 0.0);
}

} // namespace cyclesrender
