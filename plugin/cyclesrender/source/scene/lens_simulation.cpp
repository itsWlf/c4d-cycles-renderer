// SPDX-License-Identifier: Apache-2.0
// The lens simulation for the exporter (lens_simulation.h). Reading order: the settings of "Adjustable" and the designs (the
// generated table), the shaders' texts, the camera that stands in with its fit, the item's `custom`, the console's lines.

#include "c4d.h"
#include "maxon/file_utilities.h"
#include "tcyclescamera.h"

#include "lens_simulation.h"
#include "scene_writer.h"

namespace cyclesrender
{

// The settings of the model "Adjustable": the tag's parameter, the parameter of res/lenses/thin_lens.osl, the default, the kind,
// the limits (those of res/description/tcyclescamera.res in the unit the tag stores, which a script's value is held to), what the
// setting is to the rest (LENSFLAG) and its name in the console. The ranges and what each does: docs/reference/blender.md,
// "Lens simulation".
struct LensLimits
{
	maxon::Float64 low;
	maxon::Float64 high;
};

static const maxon::Float64 TILT_LIMIT = 0.17453292519943295;	// 10 degrees
static const maxon::UInt32 OF_APERTURE = LENSFLAG::NEEDS_APERTURE;

static const LensSetting LENS_SETTINGS[LENS_SETTING_COUNT] =
{
	{ CYCLESCAMERA_LENSSIM_ROUNDNESS, "roundness", 0.0, 'f', OF_APERTURE, "the blades' roundness" },
	{ CYCLESCAMERA_LENSSIM_EDGE, "edge", 1.0, 'f', OF_APERTURE, "the aperture's edge" },
	{ CYCLESCAMERA_LENSSIM_OBSTRUCTION, "obstruction", 0.0, 'f', OF_APERTURE, "the central obstruction" },
	{ CYCLESCAMERA_LENSSIM_SPHERICAL, "spherical", 0.0, 'f', OF_APERTURE, "spherical aberration" },
	{ CYCLESCAMERA_LENSSIM_COMA, "coma", 0.0, 'f', OF_APERTURE, "coma" },
	{ CYCLESCAMERA_LENSSIM_ASTIGMATISM, "astigmatism", 0.0, 'f', OF_APERTURE, "astigmatism" },
	{ CYCLESCAMERA_LENSSIM_FIELD_CURVATURE, "field_curvature", 0.0, 'f', OF_APERTURE, "field curvature" },
	{ CYCLESCAMERA_LENSSIM_SWIRL, "swirl", 0.0, 'f', OF_APERTURE, "swirl" },
	{ CYCLESCAMERA_LENSSIM_BARREL, "barrel", 0.0, 'f', LENSFLAG::DISTORTION, "distortion" },
	{ CYCLESCAMERA_LENSSIM_BARREL_CORNERS, "barrel_corners", 0.0, 'f', LENSFLAG::DISTORTION, "distortion" },
	{ CYCLESCAMERA_LENSSIM_VIGNETTING, "vignetting", 0.0, 'f', OF_APERTURE | LENSFLAG::VIGNETTE, "optical vignetting" },
	{ CYCLESCAMERA_LENSSIM_VIGNETTING_SCALE, "vignetting_scale", 1.0, 'f', OF_APERTURE, nullptr },
	{ CYCLESCAMERA_LENSSIM_NATURAL_VIGNETTING, "natural_vignetting", 0.0, 'f', LENSFLAG::VIGNETTE, "natural vignetting" },
	{ CYCLESCAMERA_LENSSIM_CHROMATIC_LATERAL, "chromatic_lateral", 0.0, 'f', 0, "lateral chromatic aberration" },
	{ CYCLESCAMERA_LENSSIM_CHROMATIC_LONGITUDINAL, "chromatic_longitudinal", 0.0, 'f', OF_APERTURE, "longitudinal chromatic aberration" },
	{ CYCLESCAMERA_LENSSIM_FRINGES, "exact_fringes", 0.0, 'e', LENSFLAG::NO_PRESET, nullptr },
	{ CYCLESCAMERA_LENSSIM_BREATHING, "breathing", 0.0, 'f', OF_APERTURE, "focus breathing" },
	{ CYCLESCAMERA_LENSSIM_TILT_X, "tilt_x", 0.0, 'f', OF_APERTURE, "tilt" },
	{ CYCLESCAMERA_LENSSIM_TILT_Y, "tilt_y", 0.0, 'f', OF_APERTURE, "tilt" },
	{ CYCLESCAMERA_LENSSIM_SPLIT, "split", 0.0, 'b', OF_APERTURE, "the split diopter" },
	{ CYCLESCAMERA_LENSSIM_SPLIT_DISTANCE, "split_distance", 100.0, 'm', OF_APERTURE | LENSFLAG::OF_SPLIT, nullptr },
	{ CYCLESCAMERA_LENSSIM_SPLIT_ROTATION, "split_rotation", 0.0, 'f', OF_APERTURE | LENSFLAG::OF_SPLIT, nullptr },
	{ CYCLESCAMERA_LENSSIM_SPLIT_POSITION, "split_position", 0.0, 'f', OF_APERTURE | LENSFLAG::OF_SPLIT, nullptr },
	{ CYCLESCAMERA_LENSSIM_SPLIT_SOFTNESS, "split_softness", 0.5, 'f', OF_APERTURE | LENSFLAG::OF_SPLIT, nullptr },
};

static const LensLimits LENS_LIMITS[LENS_SETTING_COUNT] =
{
	{ 0.0, 1.0 }, { 0.25, 3.0 }, { 0.0, 0.95 },
	{ -10.0, 10.0 }, { -10.0, 10.0 }, { -10.0, 10.0 }, { -10.0, 10.0 }, { 0.0, 3.0 },
	{ -0.5, 0.5 }, { -0.5, 0.5 },
	{ 0.0, 2.0 }, { 1.0, 4.0 }, { 0.0, 1.0 },
	{ -5.0, 5.0 }, { -5.0, 5.0 }, { 0.0, 1.0 },
	{ 0.0, 1.0 }, { -TILT_LIMIT, TILT_LIMIT }, { -TILT_LIMIT, TILT_LIMIT },
	{ 0.0, 1.0 }, { 0.0, 1.0e9 }, { -maxon::PI, maxon::PI }, { -1.0, 1.0 }, { 0.0, 1.0 },
};

// A lens design of the model "Lens Design": a row of the generated table (tools/make_lenses.py).
struct LensDesign
{
	maxon::Int32 number;				///< what the tag stores (CYCLESCAMERA_LENSSIM_DESIGN)
	const maxon::Char* label;		///< what the tag's menu shows
	const maxon::Char* file;		///< its shader in res/lenses
	maxon::Float64 fstop;				///< its largest aperture
	maxon::Float64 covers;			///< half the angle of the field it covers, degrees
	maxon::Float64 barrel;			///< its distortion as the stand-in camera shows it: the tangent of a ray's angle is the ideal one times
	maxon::Float64 corners;			///< 1 + barrel b^2 + corners b^4 + edge b^6, b the sensor height as a share of the one it covers
	maxon::Float64 edge;				///< (the third number: two do not say a design whose distortion rises steeply towards its field's edge)
	maxon::Float64 pupil;				///< from its focal plane at infinity to its exit pupil, in focal lengths (a thin lens: 1)
	maxon::Float64 front;				///< from its front principal plane to its entrance pupil, where the camera stands, in focal lengths
	const maxon::Char* source;	///< the patent its numbers are read from
};

#include "lens_designs_table.h"

static const maxon::Char* const THIN_LENS_FILE = "thin_lens.osl";

maxon::Block<const LensSetting> GetLensSettings()
{
	return maxon::Block<const LensSetting>(LENS_SETTINGS, LENS_SETTING_COUNT);
}

maxon::Int GetLensDesignCount()
{
	return SIZEOF(LENS_DESIGNS) / SIZEOF(LENS_DESIGNS[0]);
}

maxon::Int32 GetLensDesignNumber(maxon::Int index)
{
	return index >= 0 && index < GetLensDesignCount() ? LENS_DESIGNS[index].number : LENS_DESIGNS[0].number;
}

maxon::String GetLensDesignLabel(maxon::Int index)
{
	return index >= 0 && index < GetLensDesignCount() ? maxon::String(LENS_DESIGNS[index].label) : maxon::String();
}

// The design of a number, or nullptr: a number of a newer version of the plugin.
static const LensDesign* FindLensDesign(maxon::Int32 number)
{
	for (const LensDesign& design : LENS_DESIGNS)
	{
		if (design.number == number)
			return &design;
	}
	return nullptr;
}

// The design a lens renders with: its own, or the first where its number is not known (said by WarnLensSimulation).
static const LensDesign& DesignOf(const LensSimulation& lens)
{
	const LensDesign* const design = FindLensDesign(lens.design);
	return design ? *design : LENS_DESIGNS[0];
}

LensSimulation LensSimulation::Read(const cinema::BaseContainer& data)
{
	LensSimulation lens;
	lens.model = data.GetInt32(CYCLESCAMERA_LENSSIM_MODEL, CYCLESCAMERA_LENSSIM_MODEL_ADJUSTABLE) == CYCLESCAMERA_LENSSIM_MODEL_DESIGN ?
		maxon::Int32(CYCLESCAMERA_LENSSIM_MODEL_DESIGN) : maxon::Int32(CYCLESCAMERA_LENSSIM_MODEL_ADJUSTABLE);
	for (maxon::Int i = 0; i < LENS_SETTING_COUNT; ++i)
	{
		const LensSetting& setting = LENS_SETTINGS[i];
		maxon::Float64 value = setting.value;
		if (setting.kind == 'b')
			value = data.GetBool(setting.id, setting.value != 0.0) ? 1.0 : 0.0;
		else if (setting.kind == 'e')
			value = maxon::Float64(data.GetInt32(setting.id, maxon::Int32(setting.value)));
		else
			value = data.GetFloat(setting.id, setting.value);
		lens.settings[i] = maxon::ClampValue(value, LENS_LIMITS[i].low, LENS_LIMITS[i].high);
	}
	lens.design = data.GetInt32(CYCLESCAMERA_LENSSIM_DESIGN, LENS_DESIGNS[0].number);
	lens.designVignetting = maxon::ClampValue(data.GetFloat(CYCLESCAMERA_LENSSIM_DESIGN_VIGNETTING, 1.0), 0.0, 1.0);
	lens.designChromatic = maxon::ClampValue(data.GetFloat(CYCLESCAMERA_LENSSIM_DESIGN_CHROMATIC, 1.0), 0.0, 2.0);
	lens.designExactFringes = data.GetInt32(CYCLESCAMERA_LENSSIM_DESIGN_FRINGES, CYCLESCAMERA_LENSSIM_FRINGES_CLEAN) == CYCLESCAMERA_LENSSIM_FRINGES_EXACT;
	return lens;
}

static maxon::Bool IsDesign(const LensSimulation& lens)
{
	return lens.model == CYCLESCAMERA_LENSSIM_MODEL_DESIGN;
}

// The value of the setting with the tag's parameter @p id.
static maxon::Float64 ValueOf(const LensSimulation& lens, maxon::Int32 id)
{
	for (maxon::Int i = 0; i < LENS_SETTING_COUNT; ++i)
	{
		if (LENS_SETTINGS[i].id == id)
			return lens.settings[i];
	}
	return 0.0;
}

// Whether a setting of "Adjustable" is away from its default, so that it does something to the picture (given an aperture
// where it needs one, which the caller knows). The blades' roundness needs blades.
static maxon::Bool IsInUse(const LensSimulation& lens, maxon::Int index, const LensFrame& frame)
{
	const LensSetting& setting = LENS_SETTINGS[index];
	if (maxon::Abs(lens.settings[index] - setting.value) <= 1e-9)
		return false;
	if (setting.id == CYCLESCAMERA_LENSSIM_ROUNDNESS && frame.blades < 3)
		return false;
	return true;
}

// The names of the settings of "Adjustable" in use that have every flag of @p with and none of @p without, as a list in
// words; a name several settings share comes once.
static maxon::String NamesInUse(const LensSimulation& lens, const LensFrame& frame, maxon::UInt32 with, maxon::UInt32 without)
{
	maxon::String names;
	const maxon::Char* said[LENS_SETTING_COUNT] = { };
	maxon::Int count = 0;
	for (maxon::Int i = 0; i < LENS_SETTING_COUNT; ++i)
	{
		const LensSetting& setting = LENS_SETTINGS[i];
		if (!setting.name || (setting.flags & with) != with || (setting.flags & without) != 0 || !IsInUse(lens, i, frame))
			continue;
		maxon::Bool before = false;
		for (maxon::Int k = 0; k < count; ++k)
			before = before || maxon::String(said[k]) == maxon::String(setting.name);
		if (before)
			continue;
		said[count++] = setting.name;
		names += (names.IsEmpty() ? maxon::String() : ", "_s) + maxon::String(setting.name);
	}
	return names;
}

// --- The shaders' texts ---------------------------------------------------------------------------

// A shader of res/lenses as text, read once.
struct LensText
{
	maxon::String file;
	maxon::String text;
};

static maxon::Spinlock g_lensTextLock;
static maxon::BaseArray<LensText> g_lensTexts;

// The text of the shader @p file of the plugin's res/lenses, kept once read. Empty when the file cannot be read (asked
// again the next time: an installation that lacks it can be mended while Cinema 4D runs).
static maxon::String GetLensText(const maxon::Char* file)
{
	const maxon::String name(file);
	{
		maxon::ScopedLock guard(g_lensTextLock);
		for (const LensText& known : g_lensTexts)
		{
			if (known.file == name)
				return known.text;
		}
	}
	const cinema::Filename path = cinema::GeGetPluginResourcePath() + cinema::Filename("lenses"_s) + cinema::Filename(name);
	maxon::BaseArray<maxon::Char> bytes;
	iferr (maxon::FileUtilities::ReadFileToMemory(cinema::MaxonConvert(path, cinema::MAXONCONVERTMODE::NONE), bytes))
		return maxon::String();
	// A checkout may have given the file the system's line ends: the text sent, and with it what Blender keeps the compiled
	// shader by, is the same everywhere.
	maxon::Int length = 0;
	for (maxon::Int i = 0; i < bytes.GetCount(); ++i)
	{
		if (bytes[i] != '\r')
			bytes[length++] = bytes[i];
	}
	LensText read;
	read.file = name;
	read.text = maxon::String(bytes.GetFirst(), length);
	if (read.text.IsEmpty())
		return maxon::String();
	const maxon::String text = read.text;
	maxon::ScopedLock guard(g_lensTextLock);
	g_lensTexts.Append(std::move(read)) iferr_ignore("Not kept: the file is read again the next time.");
	return text;
}

static const maxon::Char* ShaderFile(const LensSimulation& lens)
{
	return IsDesign(lens) ? DesignOf(lens).file : THIN_LENS_FILE;
}

maxon::Bool HasLensShader(const LensSimulation& lens)
{
	return GetLensText(ShaderFile(lens)).IsPopulated();
}

void FreeLensShaders()
{
	maxon::ScopedLock guard(g_lensTextLock);
	g_lensTexts.Reset();
}

// --- The camera that stands in --------------------------------------------------------------------

void FitFisheyePolynomial(maxon::Float64 focal, maxon::Float64 corner, maxon::Float64 barrel, maxon::Float64 corners, maxon::Float64 edge, maxon::Float64 reach,
	maxon::Float64* k)
{
	focal = maxon::Max(focal, 1e-3);
	corner = maxon::Max(corner, 1e-3);
	reach = maxon::Max(reach, 1e-3);
	// Least squares over 400 radii, by the normal equations of the five powers of x = r / reach (in 0 to 1 they are well
	// enough conditioned for double precision: the angle comes out within 1e-9 of a decomposition's).
	static const maxon::Int SAMPLES = 400;
	maxon::Float64 a[5][6] = { };		// with the right side as the sixth column
	for (maxon::Int i = 0; i < SAMPLES; ++i)
	{
		const maxon::Float64 x = maxon::Float64(i) / maxon::Float64(SAMPLES - 1);
		const maxon::Float64 r = x * reach;
		const maxon::Float64 h2 = (r / corner) * (r / corner);
		const maxon::Float64 angle = -maxon::ATan(r / focal * (1.0 + h2 * (barrel + h2 * (corners + h2 * edge))));
		maxon::Float64 powers[9];
		powers[0] = 1.0;
		for (maxon::Int p = 1; p < 9; ++p)
			powers[p] = powers[p - 1] * x;
		for (maxon::Int row = 0; row < 5; ++row)
		{
			for (maxon::Int column = 0; column < 5; ++column)
				a[row][column] += powers[row + column];
			a[row][5] += powers[row] * angle;
		}
	}
	// Elimination, the largest pivot first.
	for (maxon::Int column = 0; column < 5; ++column)
	{
		maxon::Int pivot = column;
		for (maxon::Int row = column + 1; row < 5; ++row)
		{
			if (maxon::Abs(a[row][column]) > maxon::Abs(a[pivot][column]))
				pivot = row;
		}
		for (maxon::Int n = 0; n < 6; ++n)
		{
			const maxon::Float64 kept = a[column][n];
			a[column][n] = a[pivot][n];
			a[pivot][n] = kept;
		}
		const maxon::Float64 lead = a[column][column];
		if (maxon::Abs(lead) < 1e-300)
			continue;
		for (maxon::Int row = 0; row < 5; ++row)
		{
			if (row == column)
				continue;
			const maxon::Float64 factor = a[row][column] / lead;
			for (maxon::Int n = column; n < 6; ++n)
				a[row][n] -= factor * a[column][n];
		}
	}
	// Back from x to millimetres.
	maxon::Float64 scale = 1.0;
	for (maxon::Int n = 0; n < 5; ++n)
	{
		k[n] = maxon::Abs(a[n][n]) < 1e-300 ? 0.0 : a[n][5] / a[n][n] / scale;
		scale *= reach;
	}
}

LensStandIn LensStandIn::Of(const LensSimulation& lens, const LensFrame& frame, LENSTARGET target)
{
	LensStandIn standIn;
	// Eevee renders a panoramic camera sharp whatever its depth of field says (measured, Blender 5.3.1), and the blur is more of a
	// lens's look than its distortion: there the panoramic camera stands in only for a lens without depth of field.
	const maxon::Bool panoramas = target == LENSTARGET::SHADER || target == LENSTARGET::STAND_IN || (target == LENSTARGET::EEVEE && !frame.depthOfField);
	const maxon::Float64 pictureCorner = 0.5 * maxon::Sqrt(frame.pictureWidth * frame.pictureWidth + frame.pictureHeight * frame.pictureHeight);
	// Distortion is said by numbers and the height they count from: the tangent of a ray's angle is the ideal one times
	// 1 + barrel h^2 + corners h^4 (+ edge h^6 for a design). A panoramic camera is worth its drawbacks (it focuses on a
	// sphere, and an older Eevee has none) where the lens moves something by a share that shows: any distortion the user set;
	// of a design, which always has a little, 0.2 % somewhere in the picture (two pixels of a picture 1920 wide).
	maxon::Float64 barrel = 0.0, corners = 0.0, edge = 0.0, corner = pictureCorner, shownFrom = pictureCorner, shows = 1e-6;
	standIn.focalLength = frame.focalLength;
	if (IsDesign(lens))
	{
		const LensDesign& design = DesignOf(lens);
		// A design is focused by moving the whole lens, so focused near it shows less of the scene: the sensor stands further
		// back, by the lens formula as the shader has it (tools/make_lenses.py, "extension"), and the picture grows by that way
		// over the distance to the exit pupil (4 % at 2 m with 85 mm for a lens whose pupil lies a focal length off). The camera
		// that stands in gets a focal length that much longer. (Not followed: the shift of the best focus with the aperture,
		// a few thousandths at the widest.)
		if (frame.depthOfField && frame.focusDistance > 1e-4 && frame.focalLength > 0.0 && design.pupil > 0.0)
		{
			const maxon::Float64 before = frame.focusDistance * 1000.0 / frame.focalLength + design.front;
			const maxon::Float64 extension = before > 1.25 ? 1.0 / (before - 1.0) : 4.0;
			standIn.focalLength *= 1.0 + extension / design.pupil;
		}
		// A design's distortion counts from the height it covers, at the focal length it is scaled to: the stand-in's longer
		// one for the fit. Whether it shows is asked of the lens as it frames focused far away, so that the kind of camera
		// that stands in does not change with the focus (the Petzval type at 85 mm on a 36 mm sensor moves the corner by
		// 0.22 % focused far away and by 0.18 % at 2 m: a focus pull would swap the cameras, with a jump in the picture).
		barrel = design.barrel;
		corners = design.corners;
		edge = design.edge;
		corner = standIn.focalLength * maxon::Tan(design.covers * maxon::PI / 180.0);
		shownFrom = frame.focalLength * maxon::Tan(design.covers * maxon::PI / 180.0);
		shows = 0.002;
	}
	else
	{
		barrel = ValueOf(lens, CYCLESCAMERA_LENSSIM_BARREL);
		corners = ValueOf(lens, CYCLESCAMERA_LENSSIM_BARREL_CORNERS);
	}
	maxon::Float64 most = 0.0;
	for (maxon::Int i = 1; i <= 8; ++i)
	{
		const maxon::Float64 h2 = maxon::Sqr(maxon::Float64(i) / 8.0 * pictureCorner / maxon::Max(shownFrom, 1e-3));
		most = maxon::Max(most, maxon::Abs(h2 * (barrel + h2 * (corners + h2 * edge))));
	}
	standIn.panoramic = panoramas && most >= shows;
	if (standIn.panoramic)
	{
		// As far as the image reaches from the lens's axis, a shift included: beyond what was fitted a polynomial goes anywhere.
		const maxon::Float64 across = (0.5 + maxon::Abs(frame.shiftX)) * frame.imageWidth;
		const maxon::Float64 upright = (0.5 + maxon::Abs(frame.shiftY)) * frame.imageHeight;
		FitFisheyePolynomial(standIn.focalLength, corner, barrel, corners, edge, maxon::Sqrt(across * across + upright * upright), standIn.polynomial);
	}

	standIn.shown = "Blender's own camera stands in"_s;
	if (frame.depthOfField)
		standIn.shown += ", with the depth of field of the Depth of Field tab"_s;
	if (standIn.panoramic)
		standIn.shown += (frame.depthOfField ? " and"_s : ", with"_s) + " the distortion (a Fisheye Lens Polynomial camera)"_s;
	if (IsDesign(lens))
		standIn.leftOut = standIn.panoramic ? "the lens design's blur, vignetting and colours"_s : "the lens design's blur, distortion, vignetting and colours"_s;
	else
		standIn.leftOut = NamesInUse(lens, frame, 0, standIn.panoramic ? LENSFLAG::DISTORTION : 0);
	return standIn;
}

void WriteLensPanorama(JsonWriter& json, const LensStandIn& standIn)
{
	json.BeginObject("panorama");
	json.String("panorama_type", "FISHEYE_LENS_POLYNOMIAL"_s);
	// A ray is black beyond half of it: half a turn, which no perspective lens reaches.
	json.Float("fisheye_fov", maxon::PI);
	json.Float("fisheye_polynomial_k0", standIn.polynomial[0]);
	json.Float("fisheye_polynomial_k1", standIn.polynomial[1]);
	json.Float("fisheye_polynomial_k2", standIn.polynomial[2]);
	json.Float("fisheye_polynomial_k3", standIn.polynomial[3]);
	json.Float("fisheye_polynomial_k4", standIn.polynomial[4]);
	json.EndObject();
}

// --- The item's `custom` --------------------------------------------------------------------------

static void WriteNumber(JsonWriter& json, const maxon::Char* name, maxon::Float64 value)
{
	json.BeginObject();
	json.String("name", maxon::String(name));
	json.Float("value", value);
	json.EndObject();
}

static void WriteWhole(JsonWriter& json, const maxon::Char* name, maxon::Int64 value)
{
	json.BeginObject();
	json.String("name", maxon::String(name));
	json.Int("value", value);
	json.EndObject();
}

void WriteLensShader(JsonWriter& json, const maxon::String& camera, const LensSimulation& lens, const LensFrame& frame, const LensStandIn& standIn,
	maxon::Float64 perspectiveShiftY)
{
	json.BeginObject("custom");
	json.String("camera", camera);
	// As text: a file would have Blender write its compiled copy beside it, into the plugin's folder. The text is the same
	// whatever the settings say, so the bridge compiles it once (it keeps a script by its text) and a changed value costs
	// what Cycles needs to make the shader anew for it, a few hundredths of a second (docs/reference/blender.md).
	json.String("source", "TEXT"_s);
	json.String("code", GetLensText(ShaderFile(lens)));
	json.String("name", "lens simulation"_s);
	json.BeginArray("parameters");
	// Every parameter, every time: one left out would keep the script's default.
	WriteNumber(json, "focal_length", maxon::Max(frame.focalLength, 1.0));
	WriteWhole(json, "blades", frame.blades >= 3 ? frame.blades : 0);
	WriteNumber(json, "blade_rotation", frame.bladeRotation);
	WriteNumber(json, "ratio", maxon::Max(frame.ratio, 0.01));
	if (IsDesign(lens))
	{
		WriteNumber(json, "dispersion", lens.designChromatic);
		WriteWhole(json, "exact_fringes", lens.designExactFringes ? 1 : 0);
		WriteNumber(json, "vignetting", lens.designVignetting);
	}
	else
	{
		WriteNumber(json, "picture_width", frame.pictureWidth);
		WriteNumber(json, "picture_height", frame.pictureHeight);
		for (maxon::Int i = 0; i < LENS_SETTING_COUNT; ++i)
		{
			const LensSetting& setting = LENS_SETTINGS[i];
			if (setting.kind == 'b' || setting.kind == 'e')
				WriteWhole(json, setting.parameter, maxon::Int64(lens.settings[i] + 0.5));
			else
				WriteNumber(json, setting.parameter, setting.kind == 'm' ? lens.settings[i] * frame.metresPerUnit : lens.settings[i]);
		}
	}
	json.EndArray();
	json.BeginObject("fallback");
	json.String("type", standIn.panoramic ? "PANO"_s : "PERSP"_s);
	json.Float("lens", standIn.focalLength);
	if (standIn.panoramic)
		WriteLensPanorama(json, standIn);
	else
		json.Float("shift_y", perspectiveShiftY);
	json.String("note", standIn.leftOut.IsEmpty() ? standIn.shown : standIn.shown + "; not shown: "_s + standIn.leftOut);
	json.EndObject();
	json.EndObject();
}

maxon::Float64 GetLensFStop(const LensSimulation& lens, maxon::Float64 fStop)
{
	return IsDesign(lens) ? maxon::Max(fStop, DesignOf(lens).fstop) : fStop;
}

// --- What the user is told ------------------------------------------------------------------------

// A number with at most that many decimals, without zeros at its end ("2", "1.4", "43.3").
static maxon::String Digits(maxon::Float64 value, maxon::Int32 digits)
{
	const maxon::String text = maxon::String::FloatToString(value, -1, digits);
	maxon::Int dot = 0;
	if (!text.Find("."_s, &dot))
		return text;
	maxon::Int length = text.GetLength();
	while (length > dot + 1 && text[length - 1] == '0')
		--length;
	return text.GetLeftPart(length == dot + 1 ? dot : length);
}

void WarnLensSimulation(SceneWriter& writer, const maxon::String& camera, const LensSimulation& lens, const LensFrame& frame, LENSTARGET target,
	const LensPasses& passes)
{
	const maxon::Bool design = IsDesign(lens);
	if (design && !FindLensDesign(lens.design))
	{
		writer.Warn(FormatString("Camera \"@\": the lens design its Cycles Camera tag names (number @) is not one this version of Cycles Render has; \"@\" is "
			"rendered.", camera, lens.design, maxon::String(LENS_DESIGNS[0].label)));
	}
	if (target != LENSTARGET::SHADER)
	{
		// In Eevee, or where the plugin's own file is gone: the camera that stands in, and what it does not show.
		const LensStandIn standIn = LensStandIn::Of(lens, frame, target);
		maxon::String leftOut = standIn.leftOut;
		if (!standIn.panoramic && !design && NamesInUse(lens, frame, LENSFLAG::DISTORTION, 0).IsPopulated())
		{
			if (target == LENSTARGET::PERSPECTIVE)
				leftOut += " (the distortion would need a panoramic camera, which Eevee has from Blender 5.3 on)"_s;
			else if (target == LENSTARGET::EEVEE)
				leftOut += " (the distortion would need a panoramic camera, and Eevee blurs none: it shows with the depth of field switched off)"_s;
		}
		const maxon::String why = HasLensShader(lens) ? "the Cycles Camera tag's Lens Simulation is Cycles only (on the CPU or with OptiX)"_s :
			FormatString("the Cycles Camera tag's Lens Simulation lacks its file \"@\" in the plugin's folder res/lenses (install Cycles Render again)",
				maxon::String(ShaderFile(lens)));
		writer.Warn(FormatString("Camera \"@\": @; @", camera, why, standIn.shown) + (leftOut.IsEmpty() ? "."_s : "; not shown: "_s + leftOut + "."_s));
		return;
	}

	// Without an aperture the lens is a pinhole.
	if (!frame.depthOfField)
	{
		const maxon::String asleep = design ? maxon::String() : NamesInUse(lens, frame, LENSFLAG::NEEDS_APERTURE, 0);
		if (design)
		{
			writer.Warn(FormatString("Camera \"@\": its lens design has no depth of field (the Depth of Field tab of its Cycles Camera tag is off), so the "
				"lens is a pinhole: only its distortion shows.", camera));
		}
		else if (asleep.IsPopulated())
		{
			writer.Warn(FormatString("Camera \"@\": its lens simulation has no depth of field (the Depth of Field tab of its Cycles Camera tag is off), so the "
				"lens is a pinhole and these do not show: @.", camera, asleep));
		}
	}
	if (design)
	{
		// What the design cannot do: an aperture wider than its own, a picture larger than the field it covers.
		const LensDesign& made = DesignOf(lens);
		if (frame.depthOfField && frame.fStop < made.fstop - 1e-6)
		{
			writer.Warn(FormatString("Camera \"@\": the lens design \"@\" opens to f/@ at most; the f-stop @ renders as f/@.", camera, maxon::String(made.label),
				Digits(made.fstop, 1), Digits(frame.fStop, 2), Digits(made.fstop, 1)));
		}
		const maxon::Float64 circle = 2.0 * frame.focalLength * maxon::Tan(made.covers * maxon::PI / 180.0);
		const maxon::Float64 diagonal = maxon::Sqrt(frame.pictureWidth * frame.pictureWidth + frame.pictureHeight * frame.pictureHeight);
		if (diagonal > circle * 1.001)
		{
			writer.Warn(FormatString("Camera \"@\": the lens design \"@\" covers a picture circle of @ mm at a focal length of @ mm; the sensor's corners "
				"(@ mm across) lie outside it and are black. A longer focal length or a smaller sensor fits.", camera, maxon::String(made.label),
				Digits(circle, 1), Digits(frame.focalLength, 1), Digits(diagonal, 1)));
		}
	}

	// What a camera shader answers otherwise than Blender's own camera (measured: docs/reference/blender.md, "Lens simulation").
	if (passes.depth)
	{
		writer.Warn(FormatString("Camera \"@\": with the Cycles Camera tag's Lens Simulation the Depth pass holds the distance along each ray, not along "
			"the camera's axis.", camera));
	}
	if (passes.vector)
	{
		writer.Warn(FormatString("Camera \"@\": with the Cycles Camera tag's Lens Simulation the Vector pass holds nothing usable: Cycles cannot follow a "
			"point through a camera shader.", camera));
	}
	// (A design stops rays whatever its Vignetting says: beyond the field it covers.)
	const maxon::Bool vignettes = design || NamesInUse(lens, frame, LENSFLAG::VIGNETTE, frame.depthOfField ? 0 : LENSFLAG::NEEDS_APERTURE).IsPopulated();
	if (passes.transparent && vignettes)
	{
		writer.Warn(FormatString("Camera \"@\": on a transparent film the vignetting of the Cycles Camera tag's Lens Simulation is opaque black, not "
			"transparent: Cycles counts a ray the lens stops as a black one.", camera));
	}
}

} // namespace cyclesrender
