// SPDX-License-Identifier: Apache-2.0
// OctaneRender's lights (octane_light.h). Reading order: the measured constants, the radiance per watt (the tag's colour), then
// TranslateOctaneLight by the light's kind: area lights by their shape, spot, directional; then what is named.

#include "c4d.h"
#include "customgui_inexclude.h"
#include "olight.h"

#include "../sdk_compat.h"
#include "../materials/octane_nodes.h"
#include "octane_environment.h"
#include "octane_ids.h"
#include "octane_light.h"
#include "parameters.h"
#include "redshift_sky.h"

namespace cyclesrender
{

// Measured with Octane 2027.1-2.0.5 (lights facing the camera in the dark; and the light on a grey floor 1 m below, which agrees
// with a one-sided Lambertian emitter of that radiance to 1 %; docs/reference/c4d-sdk.md, "Octane", "Lights"):
//
// - The radiance of a light of power P with "Surface brightness" on is P times DEFAULT_EFFICIENCY times the black body's colour of
//   luminance 1 at 6500 K (P 1: 0.701 in luminance, (0.732, 0.690, 0.722)); a constant "Texture" in its place multiplies the colour
//   instead (a Float of 0.5: 0.501); the Texture type is TEXTURE_FACTOR times its texture (an RGB Spectrum of (0.5, 0.25, 0.125):
//   (0.350, 0.175, 0.087); no texture: 0.49 = 0.7 x 0.7). Normalize off: 0.2589 of that at 6500 K, as Octane's Blackbody emission.
// - "Surface brightness" off: times POWER_PER_AREA / A, A the light's surface in m2 without its scale (rectangles of 80 x 80, 40 x
//   40 and 80 x 40 cm, a sphere, a cube and a cylinder within 1 %; a disc 2.6 % brighter than for a round one: Octane's is a
//   16-sided polygon, DISC_AREA).
static const maxon::Float64 DEFAULT_EFFICIENCY = 0.7;
static const maxon::Float64 TEXTURE_FACTOR = 0.7;
static const maxon::Float64 POWER_PER_AREA = 2.2282;
static const maxon::Float64 DISC_AREA = 3.0614675;    // the area of a 16-sided polygon of radius 1: 8 sin(pi / 8)
// The Blackbody emission's luminance per unit at 6500 K with Normalize on (OctaneBlackbodyColor): the light's is 1 there.
static const maxon::Float64 BLACKBODY_6500 = 1.4143 + 123.4 / 6500.0;
// The spot light (a Cinema 4D spot with the tag), on its axis, c half its outer angle: intensity per watt of radiance
// SPOT_SURFACE sin^2(c) with "Surface brightness", POWER_PER_AREA SPOT_AREA sin^2(c) / c^2 without (fitted at c = 30 and 60
// degrees: 0.168 and 0.510 W/sr at 50 W, 1.259 and 0.946 at 1.5 W; its size and Size X / Y change nothing).
static const maxon::Float64 SPOT_SURFACE = 0.0192;
static const maxon::Float64 SPOT_AREA = 0.591;
// The directional light (an infinite light with "not a toon light", Octane's Directional command): a grey floor of 0.5 renders
// 0.00155 per watt whatever the light's direction (pitch -90 to +60 measured alike), as a sun of this strength per watt of radiance.
static const maxon::Float64 DIRECTIONAL_STRENGTH = 0.01605;
// The analytic light ("Use analytics") at its default spread of 60 degrees: Octane's light under it over Blender's with that spread
// (0.159 against 1.174 on a floor below it; other spreads untested: Octane's narrower ones are dimmer, Blender's brighter).
static const maxon::Float64 ANALYTIC_FACTOR = 0.1352;

const cinema::BaseTag* FindOctaneLightTag(const cinema::BaseObject* light)
{
	if (!light || light->GetType() != Olight)
		return nullptr;
	for (const cinema::BaseTag* tag = light->GetFirstTag(); tag; tag = tag->GetNext())
	{
		if (tag->GetType() == OCTANE_LIGHT_TAG)
			return tag;
	}
	return nullptr;
}

maxon::Bool IsOctaneLight(const cinema::BaseObject* light)
{
	return FindOctaneLightTag(light) != nullptr;
}

const cinema::BaseTag* FindOctaneDaylightTag(const cinema::BaseObject* light)
{
	return FindOctaneDaylight(light);
}

maxon::Bool OctaneFollowsLightLists(const cinema::BaseDocument* doc)
{
	const cinema::BaseVideoPost* const post = FindOctaneRenderer(doc);
	if (!post)
		return false;
	maxon::Int32 id = OCTANE_PATH_LIGHT_LINKING;
	switch (GetIntParameter(post, OCTANE_KERNEL, 2))
	{
		case OCTANE_KERNEL_DIRECT: id = OCTANE_DIRECT_LIGHT_LINKING; break;
		case OCTANE_KERNEL_PMC: id = OCTANE_PMC_LIGHT_LINKING; break;
		case OCTANE_KERNEL_PHOTON: id = OCTANE_PHOTON_LIGHT_LINKING; break;
		default: break;
	}
	return GetBoolParameter(post, id, false);
}

// The product channel by channel.
static cinema::Vector Times(const cinema::Vector& a, const cinema::Vector& b)
{
	return cinema::Vector(a.x * b.x, a.y * b.y, a.z * b.z);
}

// The plain value of a texture linked into the tag (linear Rec.709): an RGB Spectrum's colour, a Float's number. False for any other
// kind.
static maxon::Bool ConstantTexture(const cinema::BaseShader* shader, cinema::Vector& value)
{
	if (!shader)
		return false;
	if (shader->GetType() == OCTANE_RGB_SPECTRUM)
	{
		value = GetVectorParameter(shader, OCTANE_RGB_COLOR, cinema::Vector(1.0));
		return true;
	}
	if (shader->GetType() == OCTANE_FLOAT_TEXTURE)
	{
		value = cinema::Vector(GetFloatParameter(shader, OCTANE_FLOAT_VALUE, 1.0));
		return true;
	}
	return false;
}

// The radiance per watt with "Surface brightness" on, in linear Rec.709 (the measured rules above).
static cinema::Vector RadiancePerWatt(const cinema::BaseObject* light, const cinema::BaseTag* tag, maxon::String& left)
{
	const cinema::BaseShader* const link = GetShaderParameter(tag, LIGHTTAG_TEXTURE, light->GetDocument());
	cinema::Vector texture;
	const maxon::Bool constant = ConstantTexture(link, texture);
	if (link && !constant)
		left += FormatString("@its texture (\"@\": only an RGB Spectrum or a Float is translated; it shines as without one)", left.IsEmpty() ? ""_s : ", "_s,
			link->GetTypeName());
	// "Use light color": the Cinema 4D light's colour (taken as linear Rec.709, as Octane's own colours: measured, (1, 0.5, 0.25)
	// renders those ratios) times its brightness, in the place of the default efficiency.
	const maxon::Bool useLight = GetBoolParameter(tag, LIGHTTAG_USE_LIGHT_COLOR, false);
	const cinema::Vector lightColor = GetVectorParameter(light, LIGHT_COLOR, cinema::Vector(1.0)) * GetFloatParameter(light, LIGHT_BRIGHTNESS, 1.0);
	if (GetIntParameter(tag, LIGHTTAG_TYPE, 0) == LIGHTTAG_TYPE_TEXTURE)
	{
		const cinema::Vector value = constant ? texture : cinema::Vector(TEXTURE_FACTOR);
		// Measured once: a texture of 0.5 with the light's colour (1, 0.5, 0.25) renders (0.70, 0.35, 0.175): texture times colour times
		// 1.4, twice the factor of a texture alone.
		return useLight ? Times(value, lightColor) * (2.0 * TEXTURE_FACTOR) : value * TEXTURE_FACTOR;
	}
	const cinema::Vector body = OctaneBlackbodyColor(GetFloatParameter(tag, LIGHTTAG_TEMPERATURE, 6500.0), GetBoolParameter(tag, LIGHTTAG_NORMALIZE, true)) /
		BLACKBODY_6500;
	const cinema::Vector efficiency = constant ? texture : (useLight ? lightColor : cinema::Vector(DEFAULT_EFFICIENCY));
	return Times(body, efficiency);
}

// The light's own surface in m2 without its scale, as Octane counts it for "Surface brightness" off, and Blender's shape for it.
struct OctaneShape
{
	maxon::Float64 surface = 0.0;       ///< m2, unscaled
	maxon::Float64 scaledSurface = 0.0; ///< m2, with the object's scale
	maxon::Bool sphere = false;         ///< Blender's point light with a radius
	maxon::Bool stand = false;          ///< a cylinder or a cube, which Blender renders as a sphere of the same surface
};

// Reads the Cinema 4D light's area shape into @p out (type, shape, sizes in metres with the object's @p scale) and gives its
// surface; a shape rendered as another is added to @p left.
static OctaneShape ReadShape(const cinema::BaseObject* light, const Coords& coords, const cinema::Vector& scale, BlenderLight& out, maxon::String& left)
{
	OctaneShape shape;
	const maxon::Float64 sx = coords.Length(maxon::Max(0.0, GetFloatParameter(light, LIGHT_AREADETAILS_SIZEX, 200.0)));
	const maxon::Float64 sy = coords.Length(maxon::Max(0.0, GetFloatParameter(light, LIGHT_AREADETAILS_SIZEY, 200.0)));
	const maxon::Float64 sz = coords.Length(maxon::Max(0.0, GetFloatParameter(light, LIGHT_AREADETAILS_SIZEZ, 200.0)));
	const maxon::Float64 mean = (scale.x + scale.y + scale.z) / 3.0;
	switch (GetIntParameter(light, LIGHT_AREADETAILS_SHAPE, LIGHT_AREADETAILS_SHAPE_RECTANGLE))
	{
		case LIGHT_AREADETAILS_SHAPE_DISC:
		{
			shape.surface = DISC_AREA * 0.25 * sx * sy;
			shape.scaledSurface = shape.surface * scale.x * scale.y;
			out.type = BLENDERLIGHT::AREA;
			const maxon::Bool round = maxon::Abs(sx * scale.x - sy * scale.y) <= 1e-9 * maxon::Max(sx * scale.x, sy * scale.y);
			out.shape = round ? BLENDERAREA::DISK : BLENDERAREA::ELLIPSE;
			out.size = sx * scale.x;
			out.sizeY = sy * scale.y;
			return shape;
		}
		case LIGHT_AREADETAILS_SHAPE_SPHERE:
		{
			// Its diameter is Size X (measured: an 80 cm sphere covers what an 80 cm disc does).
			shape.surface = maxon::PI * sx * sx;
			shape.scaledSurface = shape.surface * scale.x * scale.x;
			shape.sphere = true;
			out.type = BLENDERLIGHT::POINT;
			out.radius = 0.5 * sx * scale.x;
			out.softFalloff = false;
			return shape;
		}
		case LIGHT_AREADETAILS_SHAPE_CYLINDER:
		case LIGHT_AREADETAILS_SHAPE_PCYLINDER:
		{
			const maxon::Float64 diameter = 0.5 * (sx + sy);
			shape.surface = maxon::PI * diameter * sz + 0.5 * maxon::PI * diameter * diameter;
			shape.stand = true;
			break;
		}
		case LIGHT_AREADETAILS_SHAPE_CUBE:
			shape.surface = 2.0 * (sx * sy + sy * sz + sz * sx);
			shape.stand = true;
			break;
		default:
			// A rectangle; a line and a hemisphere Octane renders as a rectangle of Size X by Size Y (measured), an object too (assumed).
			if (GetIntParameter(light, LIGHT_AREADETAILS_SHAPE, LIGHT_AREADETAILS_SHAPE_RECTANGLE) == LIGHT_AREADETAILS_SHAPE_OBJECT)
				left += FormatString("@the area shape Object (rendered as a rectangle of Size X by Size Y)", left.IsEmpty() ? ""_s : ", "_s);
			shape.surface = sx * sy;
			shape.scaledSurface = shape.surface * scale.x * scale.y;
			out.type = BLENDERLIGHT::AREA;
			out.shape = BLENDERAREA::RECTANGLE;
			out.size = sx * scale.x;
			out.sizeY = sy * scale.y;
			return shape;
	}
	// A cylinder or a cube: a sphere of the same surface, so that it emits as much at the same radiance.
	shape.scaledSurface = shape.surface * mean * mean;
	out.type = BLENDERLIGHT::POINT;
	out.radius = maxon::Sqrt(shape.scaledSurface / (4.0 * maxon::PI));
	out.softFalloff = false;
	return shape;
}

// Sets out's energy and colour from a radiance, intensity or irradiance in linear Rec.709 times @p factor.
static void SetEnergy(const cinema::Vector& rec709, maxon::Float64 factor, const DocumentColors& colors, BlenderLight& out)
{
	const cinema::Vector rendered = colors.FromRec709(rec709) * factor;
	const cinema::Vector positive(maxon::Max(0.0, rendered.x), maxon::Max(0.0, rendered.y), maxon::Max(0.0, rendered.z));
	const maxon::Float64 largest = maxon::Max(positive.x, maxon::Max(positive.y, positive.z));
	out.energy = largest;
	out.color = largest > 0.0 ? positive / largest : cinema::Vector(1.0);
}

// The spotlight distribution @p shader (OCTANE_SPOTLIGHT_DISTRIBUTION) of a light at @p mg as Blender's beam (BlenderLight::beamOuter;
// 0.5.0). Measured against Octane, a 4 cm area light 2 m over a grey floor (docs/reference/c4d-sdk.md, "Octane's spotlight
// distribution"): the light towards a direction at the angle a from the axis is smoothstep(c, h c, a) of the light without the
// distribution, c half the cone angle and h the hardness (cones of 30, 60 and 120 degrees at hardness 0, 0.5 and 1 within 0.05 of
// it, the edge of a hard one within a degree), and 1 / 0.7 times as bright inside. The axis by the orientation: the light's own
// direction (0, a new shader's, and 1), a direction in world space (2) or in the light's space (3), the direction to a target point
// in world space (4) or in the light's space (5).
static void ReadSpotlightDistribution(const cinema::BaseShader* shader, const Coords& coords, const cinema::Matrix& mg, BlenderLight& out)
{
	const maxon::Float64 cone = maxon::ClampValue(GetFloatParameter(shader, SPOTDIST_CONE, 60.0), 0.0, 180.0) * maxon::PI / 180.0;
	const maxon::Float64 hardness = maxon::Clamp01(GetFloatParameter(shader, SPOTDIST_HARDNESS, 0.75));
	out.beamOuter = maxon::Max(0.5 * cone, 1e-4);
	out.beamInner = hardness * out.beamOuter;
	const cinema::Vector vector = GetVectorParameter(shader, SPOTDIST_VECTOR, cinema::Vector(0.0, -1.0, 0.0));
	const auto direction = [](const cinema::Vector& v)
	{
		// Blender's axes (coords.h); a direction of no length is the light's own.
		const cinema::Vector swapped(v.x, v.z, v.y);
		return swapped.GetLength() > 1e-12 ? swapped.GetNormalized() : cinema::Vector(0.0);
	};
	out.beamAxis = BEAMAXIS::NORMAL;
	switch (GetIntParameter(shader, SPOTDIST_ORIENTATION, 0))
	{
		case SPOTDIST_DIRECTION_WORLD:
		case SPOTDIST_DIRECTION_OBJECT:
		{
			const cinema::Vector world = GetIntParameter(shader, SPOTDIST_ORIENTATION, 0) == SPOTDIST_DIRECTION_OBJECT ? mg.sqmat * vector : vector;
			out.beamVector = direction(world);
			if (out.beamVector.GetLength() > 0.0)
				out.beamAxis = BEAMAXIS::DIRECTION;
			break;
		}
		case SPOTDIST_TARGET_WORLD:
		case SPOTDIST_TARGET_OBJECT:
		{
			const cinema::Vector target = GetIntParameter(shader, SPOTDIST_ORIENTATION, 0) == SPOTDIST_TARGET_OBJECT ? mg * vector : vector;
			out.beamVector = cinema::Vector(coords.Length(target.x), coords.Length(target.z), coords.Length(target.y));
			out.beamAxis = BEAMAXIS::TARGET;
			break;
		}
		default:
			break;
	}
}

maxon::Bool TranslateOctaneLight(const cinema::BaseObject* light, const Coords& coords, const DocumentColors& colors, maxon::Float64 multiplier,
	const cinema::Matrix& mg, BlenderLight& out, SceneWriter* writer)
{
	const cinema::BaseTag* const tag = FindOctaneLightTag(light);
	if (!tag)
		return false;
	const maxon::String name = light->GetName();
	const auto warn = [writer](const maxon::String& text)
	{
		if (writer)
			writer->Warn(text);
	};
	if (!GetBoolParameter(tag, LIGHTTAG_ENABLE, true))
	{
		// Measured: a light whose tag is switched off renders nothing in Octane (it does not fall back to the Cinema 4D light).
		warn(FormatString("Light \"@\": its Octane Light tag is switched off; Octane renders nothing for it, nor does Cycles Render.", name));
		return false;
	}
	const maxon::Int32 type = GetIntParameter(light, LIGHT_TYPE, LIGHT_TYPE_OMNI);
	if (type == LIGHT_TYPE_OMNI || (type == LIGHT_TYPE_DISTANT && !GetBoolParameter(tag, LIGHTTAG_NOT_TOON, false)))
	{
		// Measured: an omni light with the tag lights nothing that is not a toon material (Octane's toon point light), and an infinite
		// light without the hidden "not a toon light" (set by Octane's Directional command) likewise.
		warn(FormatString("Light \"@\": an @ with an Octane Light tag is Octane's toon light, which lights only toon materials; it is left out.", name,
			type == LIGHT_TYPE_OMNI ? "omni light"_s : "infinite light"_s));
		return false;
	}
	const maxon::Float64 power = maxon::Max(0.0, GetFloatParameter(tag, LIGHTTAG_POWER, 100.0)) * multiplier;
	if (power <= 0.0)
		return false;

	maxon::String left;   // what of the tag is not translated, named in one line
	const auto note = [&left](maxon::Bool differs, const maxon::Char* what)
	{
		if (differs)
			left += left.IsEmpty() ? maxon::String(what) : ", "_s + maxon::String(what);
	};
	const cinema::Vector perWatt = RadiancePerWatt(light, tag, left) * power;
	const maxon::Bool surfaceBrightness = GetBoolParameter(tag, LIGHTTAG_SURFACE_BRIGHTNESS, true);
	const cinema::Vector scale(mg.sqmat.v1.GetLength(), mg.sqmat.v2.GetLength(), mg.sqmat.v3.GetLength());

	// What sees it and what it does to shadows.
	const maxon::Float64 opacity = GetFloatParameter(tag, LIGHTTAG_OPACITY, 1.0);
	const maxon::Float64 general = GetFloatParameter(tag, LIGHTTAG_VIS_GENERAL, 1.0);
	out.useShadow = GetBoolParameter(tag, LIGHTTAG_CAST_SHADOWS, true);
	out.rayVisibility = true;
	out.visibleCamera = GetBoolParameter(tag, LIGHTTAG_VIS_CAMERA, true) && opacity > 0.0 && general > 0.0;
	out.visibleDiffuse = GetBoolParameter(tag, LIGHTTAG_VISIBLE_DIFFUSE, true);
	out.visibleGlossy = GetBoolParameter(tag, LIGHTTAG_VISIBLE_SPECULAR, true);
	out.visibleTransmission = out.visibleGlossy;
	out.visibleVolumeScatter = GetBoolParameter(tag, LIGHTTAG_VISIBLE_SCATTERING, true);
	// Opacity and general visibility below 1 dim the light as the camera sees it, not its light (measured: half at 0.5, the floor
	// unchanged); Blender's lights are seen or not.
	note(opacity < 1.0 && opacity > 0.0, "an opacity below 1 (the camera sees the light whole)");
	note(general < 1.0 && general > 0.0, "a general visibility below 1 (the camera sees the light whole)");
	note(!GetBoolParameter(tag, LIGHTTAG_VIS_SHADOW, true), "\"Shadow visibility\" off");

	switch (type)
	{
		case LIGHT_TYPE_SPOT:
		case LIGHT_TYPE_SPOTRECT:
		{
			// Blender's spot of the Cinema 4D light's cone, matched on its axis (SPOT_SURFACE, SPOT_AREA).
			const maxon::Float64 outer = maxon::ClampValue(GetFloatParameter(light, LIGHT_DETAILS_OUTERANGLE, maxon::PI / 6.0), maxon::PI / 180.0, maxon::PI);
			const maxon::Float64 inner = GetFloatParameter(light, LIGHT_DETAILS_INNERANGLE, 0.0);
			const maxon::Float64 half = 0.5 * outer;
			const maxon::Float64 sine = maxon::Sin(half);
			const maxon::Float64 axis = surfaceBrightness ? SPOT_SURFACE * sine * sine : POWER_PER_AREA * SPOT_AREA * sine * sine / (half * half);
			out.type = BLENDERLIGHT::SPOT;
			SetEnergy(perWatt, 4.0 * maxon::PI * axis, colors, out);
			out.radius = 0.0;
			out.spotSize = outer;
			out.spotBlend = SpotBlendFor(inner, outer);
			warn(FormatString("Light \"@\": Octane's spot light falls off from its axis gradually; Blender's is evenly bright inside a cone with a soft edge "
				"(matched on its axis: a look-alike).", name));
			if (type == LIGHT_TYPE_SPOTRECT)
				note(true, "the square cone (rendered round)");
			break;
		}
		case LIGHT_TYPE_DISTANT:
		{
			// Octane's directional light, as a sun of the measured brightness; its spread the sun's angle (untested).
			out.type = BLENDERLIGHT::SUN;
			SetEnergy(perWatt, DIRECTIONAL_STRENGTH, colors, out);
			out.angle = maxon::ClampValue(GetFloatParameter(tag, LIGHTTAG_DIRECTIONAL_SPREAD, 0.5), 0.0, 180.0) * maxon::PI / 180.0;
			warn(FormatString("Light \"@\": Octane's directional light lit a floor evenly whatever its direction where it was measured; it is rendered as a sun of "
				"that brightness shining along the light (a look-alike).", name));
			break;
		}
		default:
		{
			if (type != LIGHT_TYPE_AREA)
				note(true, "the light's type (rendered as an area light of its area shape; untested in Octane)");
			const OctaneShape shape = ReadShape(light, coords, scale, out, left);
			if (shape.surface <= 0.0)
				return false;
			// The radiance; Blender's light emits pi L over its (scaled) surface, as a one-sided Lambertian emitter.
			const maxon::Float64 spread = surfaceBrightness ? 1.0 : POWER_PER_AREA / shape.surface;
			SetEnergy(perWatt, maxon::PI * spread * shape.scaledSurface, colors, out);
			out.twoSided = !shape.sphere && !shape.stand && GetBoolParameter(tag, LIGHTTAG_DOUBLE_SIDED, false);
			if (shape.stand)
			{
				warn(FormatString("Light \"@\": Blender has no @ light; it is rendered as a sphere of the same surface and power.", name,
					GetIntParameter(light, LIGHT_AREADETAILS_SHAPE, 0) == LIGHT_AREADETAILS_SHAPE_CUBE ? "cube"_s : "cylinder"_s));
			}
			if (GetIntParameter(tag, LIGHTTAG_PRIMITIVE, 1) == LIGHTTAG_PRIMITIVE_ANALYTIC)
			{
				// The analytic light: its spread as Blender's, matched under the light (measured: under a 1 x 1 m light 1 m above a floor
				// Octane renders 0.55 of the plain light's light and nearly nothing 45 degrees aside at the default spread of 60, where
				// Blender's spread of 60 degrees, which keeps the power, renders 4.06 times the plain light's: ANALYTIC_FACTOR).
				if (out.type == BLENDERLIGHT::AREA)
				{
					out.spread = maxon::ClampValue(GetFloatParameter(tag, LIGHTTAG_ANALYTIC_SPREAD, 60.0), 1.0, 180.0) * maxon::PI / 180.0;
					out.energy *= ANALYTIC_FACTOR;
					warn(FormatString("Light \"@\": Octane's analytic light is rendered as an area light with Blender's spread of its spread angle; its cutoff "
						"hardness, falloff radius and \"Normalize power\" are not translated (a look-alike).", name));
				}
				else
				{
					warn(FormatString("Light \"@\": Octane's analytic light is not translated for this shape, which Blender renders as a point light without a spread; it shines "
						"as without \"Use analytics\".", name));
				}
			}
			break;
		}
	}

	const cinema::BaseDocument* const doc = light->GetDocument();
	const cinema::BaseShader* const distribution = GetShaderParameter(tag, LIGHTTAG_DISTRIBUTION, doc);
	if (distribution && distribution->GetType() == OCTANE_SPOTLIGHT_DISTRIBUTION && out.type == BLENDERLIGHT::AREA)
	{
		// Octane's spotlight distribution (0.5.0): a beam (scene/light_falloff.h), brighter by the default efficiency it takes the
		// place of (measured where the light has neither a texture nor "Use light color").
		ReadSpotlightDistribution(distribution, coords, mg, out);
		const maxon::Bool plain = !GetShaderParameter(tag, LIGHTTAG_TEXTURE, doc) && !GetBoolParameter(tag, LIGHTTAG_USE_LIGHT_COLOR, false) &&
			GetIntParameter(tag, LIGHTTAG_TYPE, 0) != LIGHTTAG_TYPE_TEXTURE;
		if (plain)
			out.energy /= DEFAULT_EFFICIENCY;
		else
			note(true, "its spotlight distribution's brightness with a texture or the light's colour (untested; taken as without the distribution)");
	}
	else if (distribution)
	{
		// Octane's IES command links an Image Texture of the .ies file here.
		maxon::String file;
		const cinema::GeData data = GetParameterData(distribution, IMAGETEX_FILE);
		if (data.GetType() == cinema::DA_FILENAME)
			file = data.GetFilename().GetString();
		else if (data.GetType() == cinema::DA_STRING)
			file = data.GetString();
		note(true, file.ToLower().EndsWith(".ies"_s) ? "its IES distribution (it shines evenly)" : "its distribution (it shines evenly)");
	}
	note(GetShaderParameter(tag, LIGHTTAG_MEDIUM, doc) != nullptr, "its medium (a volumetric light)");
	note(GetBoolParameter(tag, LIGHTTAG_KEEP_INSTANCE_POWER, false), "\"Keep instance power\"");
	note(!GetBoolParameter(tag, LIGHTTAG_TRANSPARENT_EMISSION, true), "\"Transparent emission\" off");
	note(GetIntParameter(tag, LIGHTTAG_MOTION, 0) != 0, "its motion data");
	note(GetBoolParameter(tag, LIGHTTAG_POST_VOLUME, false), "\"Use in post volume\"");
	note(GetStringParameter(tag, LIGHTTAG_TRACE_SETS).IsPopulated(), "its trace sets");
	maxon::Bool doors = false;
	if (GetBoolParameter(tag, LIGHTTAG_BARN_DOORS, true))
	{
		// At their defaults (size 0.08, angles 0.75) they changed nothing measured.
		doors = maxon::Abs(GetFloatParameter(tag, LIGHTTAG_BARN_DOOR_SIZE, 0.08) - 0.08) > 1e-6;
		for (maxon::Int32 i = 0; i < 4; ++i)
			doors = doors || maxon::Abs(GetFloatParameter(tag, LIGHTTAG_BARN_DOOR_ANGLE1 + i, 0.75) - 0.75) > 1e-6;
	}
	note(doors, "its barn doors");
	const cinema::GeData lists = GetParameterData(light, LIGHT_EXCLUSION_LIST);
	const cinema::InExcludeData* const list = lists.GetCustomDataType<cinema::InExcludeData>();
	const maxon::Bool listed = (list && list->GetObjectCount() > 0) || GetIntParameter(light, LIGHT_EXCLUSION_MODE, LIGHT_EXCLUSION_MODE_EXCLUDE) == LIGHT_EXCLUSION_MODE_INCLUDE;
	if (listed && !OctaneFollowsLightLists(doc))
	{
		warn(FormatString("Light \"@\": Octane ignores its Project tab while the render settings' \"C4D Light Linking\" is off, and so does Cycles Render.", name));
	}
	if (left.IsPopulated())
		warn(FormatString("Light \"@\": not translated of its Octane Light tag: @.", name, left));
	return out.energy > 0.0;
}

// The Daylight tag's sun (its "Octane daylight model", the default, at power 1 and sun intensity 1), measured on a grey plane of 0.5
// with the sun 30 degrees high (the plane with sun intensity 1 and 0.5, the sky alone the rest; docs/reference/c4d-sdk.md, "Octane"):
// irradiance facing the sun in linear Rec.709. Other elevations follow the shape of Redshift's measured lone sun (redshift_sky.h)
// relative to its value at 30 degrees: assumed, not measured for Octane.
static const cinema::Vector DAYLIGHT_SUN_30 = cinema::Vector(7.44, 6.18, 5.05);

maxon::Bool TranslateOctaneDaylightLight(const cinema::BaseObject* light, const Coords& coords, const DocumentColors& colors, maxon::Float64 multiplier,
	const cinema::Matrix& mg, BlenderLight& out, SceneWriter* writer)
{
	const cinema::BaseTag* const tag = FindOctaneDaylightTag(light);
	if (!tag)
		return false;
	if (GetIntParameter(tag, DAYLIGHT_ENV_TYPE, 0) != 0)
	{
		if (writer)
			writer->Warn(FormatString("Light \"@\": Octane's planetary environment is not translated; the light and its sky are left out.", light->GetName()));
		return false;
	}
	// A visible environment (the tag's type) lights nothing.
	if (GetIntParameter(tag, DAYLIGHT_SLOT, ENVTAG_SLOT_PRIMARY) == ENVTAG_SLOT_VISIBLE)
		return false;
	const cinema::Vector shines = mg.sqmat.v3.GetLength() > 0.0 ? mg.sqmat.v3.GetNormalized() : cinema::Vector(0.0, -1.0, 0.0);
	const maxon::Float64 elevation = maxon::ASin(maxon::ClampValue(-shines.y, -1.0, 1.0)) * 180.0 / maxon::PI;
	const cinema::Vector lone = GetRedshiftLoneSunIrradiance(elevation);
	const cinema::Vector lone30 = GetRedshiftLoneSunIrradiance(30.0);
	const cinema::Vector shape(lone30.x > 0.0 ? lone.x / lone30.x : 0.0, lone30.y > 0.0 ? lone.y / lone30.y : 0.0, lone30.z > 0.0 ? lone.z / lone30.z : 0.0);
	const maxon::Float64 power = maxon::Max(0.0, GetFloatParameter(tag, DAYLIGHT_POWER, 1.0)) * maxon::Max(0.0, GetFloatParameter(tag, DAYLIGHT_SUN_INTENSITY, 1.0)) *
		multiplier;
	out.type = BLENDERLIGHT::SUN;
	SetEnergy(Times(DAYLIGHT_SUN_30, shape), power, colors, out);
	// The sun's disc seen from the earth is about 0.53 degrees across; the tag's sun size is a factor on it (assumed, not measured).
	out.angle = 0.53 * maxon::Max(0.0, GetFloatParameter(tag, DAYLIGHT_SUN_SIZE, 1.0)) * maxon::PI / 180.0;
	out.rayVisibility = true;
	out.visibleCamera = false;
	return out.energy > 0.0;
}

} // namespace cyclesrender
