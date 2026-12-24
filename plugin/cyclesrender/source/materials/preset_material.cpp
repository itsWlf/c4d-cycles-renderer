// SPDX-License-Identifier: Apache-2.0
// The Cycles Preset Material (preset_material.h). In this file, in order: the table of its maps; the starting values and
// how a change of the preset treats them; which settings show for a preset; the thumbnail; the material type; and the
// command that makes a new one. What it renders as is in preset_graph.cpp.

#include "c4d.h"
#include "c4d_basematerial.h"
#include "c4d_commanddata.h"
#include "c4d_resource.h"
#include "c4d_symbols.h"
#include "customgui_matpreview.h"
#include "maxon/job.h"
#include "maxon/spinlock.h"
#include "mcyclespreset.h"

#include "../ids.h"
#include "../nodespace/path_commands.h"
#include "../scene/document_colors.h"
#include "../scene/parameters.h"
#include "image_files.h"
#include "material_preview.h"
#include "preset_material.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
// The texture maps
//----------------------------------------------------------------------------------------
struct PresetMap
{
	maxon::Int32 id;
	const maxon::Char* name;   ///< for the console
};

static const PresetMap MAPS[] = {
	{ CYCLESPRESET_COLOR_MAP, "Color Map" },
	{ CYCLESPRESET_DIFFUSE_ROUGHNESS_MAP, "Diffuse Roughness Map" },
	{ CYCLESPRESET_ROUGHNESS_MAP, "Roughness Map" },
	{ CYCLESPRESET_SPECULAR_MAP, "Specular Level Map" },
	{ CYCLESPRESET_METALNESS_MAP, "Metalness Map" },
	{ CYCLESPRESET_COAT_MAP, "Coat Map" },
	{ CYCLESPRESET_TRANSMISSION_MAP, "Transmission Map" },
	{ CYCLESPRESET_SUBSURFACE_MAP, "Subsurface Map" },
	{ CYCLESPRESET_NORMAL_MAP, "Normal Map" },
	{ CYCLESPRESET_BUMP_MAP, "Bump Map" },
	{ CYCLESPRESET_DISPLACEMENT_MAP, "Displacement Map" },
	{ CYCLESPRESET_EMISSION_MAP, "Emission Color Map" },
	{ CYCLESPRESET_OPACITY_MAP, "Opacity Map" } };

maxon::String GetPresetSettingName(maxon::Int32 map)
{
	for (const PresetMap& entry : MAPS)
	{
		if (entry.id == map)
			return maxon::String(entry.name);
	}
	return maxon::String();
}

// The rows of a picture that plays, as on a new material: Blender's own.
static void SetSequence(cinema::BaseContainer& data, maxon::Int32 map, const ImageSequence& sequence)
{
	data.SetInt32(map + CYCLESPRESET_MAP_SOURCE, maxon::Int32(sequence.source));   // (the numbers of both are the same)
	data.SetInt32(map + CYCLESPRESET_MAP_FRAMES, sequence.frames);
	data.SetInt32(map + CYCLESPRESET_MAP_START, sequence.start);
	data.SetInt32(map + CYCLESPRESET_MAP_OFFSET, sequence.offset);
	data.SetBool(map + CYCLESPRESET_MAP_CYCLIC, sequence.cyclic);
	data.SetBool(map + CYCLESPRESET_MAP_REFRESH, sequence.refresh);
}

// The settings of a map as if its source were @p source.
static ImageSequence GetPresetSequenceAs(const cinema::BaseMaterial* material, maxon::Int32 map, maxon::Int32 source)
{
	const ImageSequence standard;
	ImageSequence sequence;
	static_assert(maxon::Int(IMAGESOURCE::SEQUENCE) == CYCLESPRESET_SOURCE_SEQUENCE && maxon::Int(IMAGESOURCE::MOVIE) == CYCLESPRESET_SOURCE_MOVIE &&
		maxon::Int(IMAGESOURCE::TILED) == CYCLESPRESET_SOURCE_TILED, "the menu's numbers are the sources'");
	if (source < CYCLESPRESET_SOURCE_SEQUENCE || source > CYCLESPRESET_SOURCE_TILED)
		return sequence;
	sequence.source = IMAGESOURCE(source);
	if (!sequence.Plays())
		return sequence;
	sequence.frames = maxon::Max(GetIntParameter(material, map + CYCLESPRESET_MAP_FRAMES, standard.frames), maxon::Int32(1));
	sequence.start = GetIntParameter(material, map + CYCLESPRESET_MAP_START, standard.start);
	sequence.offset = GetIntParameter(material, map + CYCLESPRESET_MAP_OFFSET, standard.offset);
	sequence.cyclic = GetBoolParameter(material, map + CYCLESPRESET_MAP_CYCLIC, standard.cyclic);
	sequence.refresh = GetBoolParameter(material, map + CYCLESPRESET_MAP_REFRESH, standard.refresh);
	return sequence;
}

ImageSequence GetPresetSequence(const cinema::BaseMaterial* material, maxon::Int32 map)
{
	return GetPresetSequenceAs(material, map, GetIntParameter(material, map + CYCLESPRESET_MAP_SOURCE, CYCLESPRESET_SOURCE_FILE));
}

// "Detect Frames" of a map: what the files beside its file give, Cyclic kept; one undo step. What was not found changes nothing.
static void DetectPresetFrames(cinema::BaseMaterial* material, maxon::Int32 map)
{
	cinema::BaseDocument* const doc = material->GetDocument();
	cinema::BaseContainer& data = material->GetDataInstanceRef();
	const cinema::Filename name = data.GetFilename(map);
	cinema::Filename file;
	if (!cinema::GenerateTexturePath(doc ? doc->GetDocumentPath() : cinema::Filename(), name, cinema::Filename(), &file) || !file.IsPopulated())
		file = name;
	maxon::String said;
	const maxon::Bool movie = data.GetInt32(map + CYCLESPRESET_MAP_SOURCE) == CYCLESPRESET_SOURCE_MOVIE;
	iferr (const DetectedImage found = DetectFrames(file, movie ? IMAGESOURCE::MOVIE : IMAGESOURCE::SEQUENCE))
	{
		said = err.GetMessage();
	}
	else
	{
		ImageSequence sequence = MakeImageSequence(found, doc);
		sequence.cyclic = data.GetBool(map + CYCLESPRESET_MAP_CYCLIC);
		if (doc)
		{
			doc->StartUndo();
			doc->AddUndo(cinema::UNDOTYPE::CHANGE_SMALL, material);
		}
		SetSequence(data, map, sequence);
		if (doc)
			doc->EndUndo();
		material->Message(MSG_UPDATE);
		cinema::EventAdd();
		said = FormatString("\"@\" is @.", file.GetFileString(), found.text);
	}
	said = FormatString("Cycles Render: Detect Frames, @: @", GetPresetSettingName(map), said);
	ApplicationOutput("@", said);
	cinema::StatusSetText(said);
}

maxon::Bool IsPresetMaterial(const cinema::BaseMaterial* material)
{
	return material && material->GetType() == ID_PRESET_MATERIAL;
}

maxon::Bool HasPresetOpacity(const cinema::BaseMaterial* material)
{
	return IsPresetMaterial(material) && (GetFloatParameter(material, CYCLESPRESET_OPACITY, 1.0) < 1.0 ||
		(GetFilenameParameter(material, CYCLESPRESET_OPACITY_MAP).IsPopulated() && GetFloatParameter(material, CYCLESPRESET_OPACITY_MAP_STRENGTH, 1.0) > 0.0));
}

//----------------------------------------------------------------------------------------
// Starting values
//----------------------------------------------------------------------------------------

// The settings whose starting value depends on the preset. Choosing a preset keeps what was set by hand; a setting that still
// has the old preset's starting value takes the new one's (a glass made from a new diffuse material would else be grey).
struct PresetStart
{
	cinema::Vector color = cinema::Vector(0.8);
	maxon::Float64 roughness = 0.25;
};

static PresetStart StartOf(maxon::Int32 preset)
{
	PresetStart start;
	if (preset == CYCLESPRESET_PRESET_TRANSPARENT)
	{
		start.color = cinema::Vector(1.0);
		start.roughness = 0.0;
	}
	else if (preset == CYCLESPRESET_PRESET_METALLIC)
	{
		start.color = cinema::Vector(0.9);
	}
	else if (preset == CYCLESPRESET_PRESET_HAIR)
	{
		start.color = cinema::Vector(0.35, 0.17, 0.08);
	}
	return start;
}

static void ChangePreset(cinema::BaseContainer& data, maxon::Int32 from, maxon::Int32 to)
{
	const PresetStart before = StartOf(from);
	const PresetStart after = StartOf(to);
	if ((data.GetVector(CYCLESPRESET_COLOR) - before.color).GetSquaredLength() < 1e-10)
		data.SetVector(CYCLESPRESET_COLOR, after.color);
	if (maxon::Abs(data.GetFloat(CYCLESPRESET_ROUGHNESS) - before.roughness) < 1e-6)
		data.SetFloat(CYCLESPRESET_ROUGHNESS, after.roughness);
}

// The menu "Starting Values" of the Transparent preset.
static void StartTransparent(cinema::BaseContainer& data, maxon::Int32 choice)
{
	const maxon::Bool water = choice == CYCLESPRESET_TRANSPARENT_WATER;
	data.SetVector(CYCLESPRESET_COLOR, cinema::Vector(1.0));
	data.SetFloat(CYCLESPRESET_IOR, water ? 1.333 : 1.5);
	data.SetFloat(CYCLESPRESET_ROUGHNESS, choice == CYCLESPRESET_TRANSPARENT_FROSTED ? 0.35 : 0.0);
	data.SetBool(CYCLESPRESET_THIN_WALL, choice == CYCLESPRESET_TRANSPARENT_WINDOW);
	data.SetBool(CYCLESPRESET_ABSORPTION, water);
	if (water)
	{
		data.SetVector(CYCLESPRESET_ABSORPTION_COLOR, cinema::Vector(0.35, 0.75, 0.85));
		data.SetFloat(CYCLESPRESET_ABSORPTION_DISTANCE, 200.0);
	}
}

// The menu "Starting Values" of the Metallic preset: the reflection at normal incidence in linear Rec.709, computed from measured
// optical constants as published for physically based shading, brought into the space the document stores colours in.
static void StartMetal(cinema::BaseContainer& data, maxon::Int32 choice, const cinema::BaseDocument* doc)
{
	cinema::Vector color(0.913, 0.921, 0.925);
	switch (choice)
	{
		case CYCLESPRESET_METAL_SILVER: color = cinema::Vector(0.972, 0.960, 0.915); break;
		case CYCLESPRESET_METAL_GOLD: color = cinema::Vector(1.0, 0.766, 0.336); break;
		case CYCLESPRESET_METAL_COPPER: color = cinema::Vector(0.955, 0.637, 0.538); break;
		case CYCLESPRESET_METAL_IRON: color = cinema::Vector(0.560, 0.570, 0.580); break;
		default: break;
	}
	const DocumentColors colors(doc);
	data.SetVector(CYCLESPRESET_COLOR, colors.Uninput(colors.FromRec709(color)));
	data.SetVector(CYCLESPRESET_SPECULAR_TINT, cinema::Vector(1.0));
	data.SetFloat(CYCLESPRESET_METALNESS, 1.0);
}

static void SetStartingValues(cinema::BaseContainer& data)
{
	const PresetStart start = StartOf(CYCLESPRESET_PRESET_DIFFUSE);
	data.SetInt32(CYCLESPRESET_PRESET, CYCLESPRESET_PRESET_DIFFUSE);
	data.SetInt32(CYCLESPRESET_START_TRANSPARENT, CYCLESPRESET_TRANSPARENT_GLASS);
	data.SetInt32(CYCLESPRESET_START_METAL, CYCLESPRESET_METAL_ALUMINIUM);
	for (const PresetMap& map : MAPS)
	{
		data.SetFilename(map.id + CYCLESPRESET_MAP_FILE, cinema::Filename());
		data.SetFloat(map.id + CYCLESPRESET_MAP_STRENGTH, 1.0);
		data.SetInt32(map.id + CYCLESPRESET_MAP_SPACE, CYCLESPRESET_SPACE_AUTO);
		data.SetInt32(map.id + CYCLESPRESET_MAP_CHANNEL, CYCLESPRESET_CHANNEL_BRIGHTNESS);
		data.SetBool(map.id + CYCLESPRESET_MAP_INVERT, false);
		SetSequence(data, map.id, ImageSequence());
	}
	struct Number
	{
		maxon::Int32 id;
		maxon::Float64 value;
	};
	// Blender's own defaults where nothing speaks against them; lengths in Cinema 4D's centimetres.
	static const Number NUMBERS[] = {
		{ CYCLESPRESET_DIFFUSE_ROUGHNESS, 0.0 }, { CYCLESPRESET_SPECULAR, 0.5 }, { CYCLESPRESET_IOR, 1.5 }, { CYCLESPRESET_ANISOTROPY, 0.0 },
		{ CYCLESPRESET_ANISOTROPY_ROTATION, 0.0 }, { CYCLESPRESET_FILM_THICKNESS, 0.0 }, { CYCLESPRESET_FILM_IOR, 1.33 }, { CYCLESPRESET_METALNESS, 1.0 },
		{ CYCLESPRESET_COAT_WEIGHT, 0.0 }, { CYCLESPRESET_COAT_ROUGHNESS, 0.03 }, { CYCLESPRESET_COAT_IOR, 1.5 }, { CYCLESPRESET_TRANSMISSION, 1.0 },
		{ CYCLESPRESET_ABSORPTION_DISTANCE, 200.0 }, { CYCLESPRESET_DISPERSION, 0.0 }, { CYCLESPRESET_DISPERSION_ABBE, 20.0 }, { CYCLESPRESET_SHEEN_WEIGHT, 0.0 },
		{ CYCLESPRESET_SHEEN_ROUGHNESS, 0.5 }, { CYCLESPRESET_SUBSURFACE_WEIGHT, 0.0 }, { CYCLESPRESET_SUBSURFACE_SCALE, 5.0 }, { CYCLESPRESET_HAIR_MELANIN, 0.8 },
		{ CYCLESPRESET_HAIR_REDNESS, 1.0 }, { CYCLESPRESET_HAIR_RANDOM_COLOR, 0.0 }, { CYCLESPRESET_HAIR_ROUGHNESS, 0.3 }, { CYCLESPRESET_HAIR_RADIAL_ROUGHNESS, 0.3 },
		{ CYCLESPRESET_HAIR_RANDOM_ROUGHNESS, 0.0 }, { CYCLESPRESET_HAIR_COAT, 0.0 }, { CYCLESPRESET_HAIR_IOR, 1.55 }, { CYCLESPRESET_HAIR_OFFSET, 2.0 * maxon::PI / 180.0 },
		{ CYCLESPRESET_TOON_SIZE, 0.5 }, { CYCLESPRESET_TOON_SMOOTH, 0.0 }, { CYCLESPRESET_TOON_EXPOSURE, 1.0 }, { CYCLESPRESET_HIGHLIGHT_STRENGTH, 1.0 },
		{ CYCLESPRESET_HIGHLIGHT_SIZE, 0.2 }, { CYCLESPRESET_HIGHLIGHT_SMOOTH, 0.0 }, { CYCLESPRESET_RIM_STRENGTH, 1.0 }, { CYCLESPRESET_RIM_SIZE, 0.3 },
		{ CYCLESPRESET_RIM_SMOOTH, 0.0 }, { CYCLESPRESET_BUMP_HEIGHT, 1.0 }, { CYCLESPRESET_DISPLACEMENT_HEIGHT, 5.0 }, { CYCLESPRESET_DISPLACEMENT_MIDLEVEL, 0.5 },
		{ CYCLESPRESET_EMISSION_STRENGTH, 0.0 }, { CYCLESPRESET_OPACITY, 1.0 }, { CYCLESPRESET_TILES_U, 1.0 }, { CYCLESPRESET_TILES_V, 1.0 }, { CYCLESPRESET_OFFSET_U, 0.0 },
		{ CYCLESPRESET_OFFSET_V, 0.0 }, { CYCLESPRESET_ROTATION, 0.0 } };
	for (const Number& number : NUMBERS)
		data.SetFloat(number.id, number.value);
	data.SetFloat(CYCLESPRESET_ROUGHNESS, start.roughness);
	data.SetVector(CYCLESPRESET_COLOR, start.color);
	static const maxon::Int32 WHITES[] = { CYCLESPRESET_SPECULAR_TINT, CYCLESPRESET_COAT_TINT, CYCLESPRESET_SHEEN_TINT, CYCLESPRESET_HAIR_TINT, CYCLESPRESET_HIGHLIGHT_COLOR,
		CYCLESPRESET_RIM_COLOR, CYCLESPRESET_EMISSION_COLOR };
	for (const maxon::Int32 id : WHITES)
		data.SetVector(id, cinema::Vector(1.0));
	data.SetVector(CYCLESPRESET_ABSORPTION_COLOR, cinema::Vector(0.35, 0.75, 0.85));
	data.SetVector(CYCLESPRESET_SUBSURFACE_RADIUS, cinema::Vector(1.0, 0.2, 0.1));
	data.SetVector(CYCLESPRESET_TOON_SHADE, cinema::Vector(0.2));
	data.SetInt32(CYCLESPRESET_TOON_STEPS, 3);
	data.SetInt32(CYCLESPRESET_HAIR_COLORING, CYCLESPRESET_HAIR_COLORING_MELANIN);
	data.SetInt32(CYCLESPRESET_DISPLACEMENT_METHOD, CYCLESPRESET_DISPLACEMENT_BOTH);
	data.SetBool(CYCLESPRESET_THIN_WALL, false);
	data.SetBool(CYCLESPRESET_CLEAR_SHADOWS, false);
	data.SetBool(CYCLESPRESET_ABSORPTION, false);
	data.SetBool(CYCLESPRESET_HIGHLIGHT, true);
	data.SetBool(CYCLESPRESET_RIM, false);
	data.SetBool(CYCLESPRESET_NORMAL_FLIP_Y, false);
	data.SetBool(CYCLESPRESET_REPEAT, true);
}

//----------------------------------------------------------------------------------------
// Which settings show. The recipes (preset_graph.cpp) read the same settings and no others.
//----------------------------------------------------------------------------------------
static constexpr maxon::Int32 Bit(maxon::Int32 preset) { return 1 << preset; }
static const maxon::Int32 IN_DIFFUSE = Bit(CYCLESPRESET_PRESET_DIFFUSE);
static const maxon::Int32 IN_GLOSSY = Bit(CYCLESPRESET_PRESET_GLOSSY);
static const maxon::Int32 IN_TRANSPARENT = Bit(CYCLESPRESET_PRESET_TRANSPARENT);
static const maxon::Int32 IN_METALLIC = Bit(CYCLESPRESET_PRESET_METALLIC);
static const maxon::Int32 IN_HAIR = Bit(CYCLESPRESET_PRESET_HAIR);
static const maxon::Int32 IN_TOON_EEVEE = Bit(CYCLESPRESET_PRESET_TOON_EEVEE);
static const maxon::Int32 IN_TOON_CYCLES = Bit(CYCLESPRESET_PRESET_TOON_CYCLES);
static const maxon::Int32 IN_ALL = 0xFF;

struct ShownIn
{
	maxon::Int32 first;     ///< the settings from this number ...
	maxon::Int32 last;      ///< ... to this one
	maxon::Int32 presets;   ///< show for these presets
};

static const ShownIn SHOWN[] = {
	{ CYCLESPRESET_GROUP_REFLECTION, CYCLESPRESET_GROUP_REFLECTION, IN_GLOSSY | IN_TRANSPARENT | IN_METALLIC },
	{ CYCLESPRESET_GROUP_COAT, CYCLESPRESET_GROUP_COAT, IN_GLOSSY | IN_METALLIC },
	{ CYCLESPRESET_GROUP_TRANSPARENCY, CYCLESPRESET_GROUP_TRANSPARENCY, IN_TRANSPARENT },
	{ CYCLESPRESET_GROUP_SHEEN, CYCLESPRESET_GROUP_SHEEN, IN_DIFFUSE },
	{ CYCLESPRESET_GROUP_SUBSURFACE, CYCLESPRESET_GROUP_SUBSURFACE, IN_DIFFUSE | IN_GLOSSY },
	{ CYCLESPRESET_GROUP_HAIR, CYCLESPRESET_GROUP_HAIR, IN_HAIR },
	{ CYCLESPRESET_GROUP_TOON, CYCLESPRESET_GROUP_RIM, IN_TOON_EEVEE | IN_TOON_CYCLES },
	{ CYCLESPRESET_GROUP_NORMAL, CYCLESPRESET_GROUP_EMISSION, IN_ALL & ~IN_HAIR },
	{ CYCLESPRESET_START_TRANSPARENT, CYCLESPRESET_START_TRANSPARENT, IN_TRANSPARENT },
	{ CYCLESPRESET_START_METAL, CYCLESPRESET_START_METAL, IN_METALLIC },
	{ CYCLESPRESET_DIFFUSE_ROUGHNESS, CYCLESPRESET_DIFFUSE_ROUGHNESS, IN_DIFFUSE | IN_GLOSSY },
	{ CYCLESPRESET_DIFFUSE_ROUGHNESS_MAP, CYCLESPRESET_DIFFUSE_ROUGHNESS_MAP_INVERT, IN_DIFFUSE | IN_GLOSSY },
	{ CYCLESPRESET_SPECULAR, CYCLESPRESET_SPECULAR, IN_GLOSSY },
	{ CYCLESPRESET_SPECULAR_MAP, CYCLESPRESET_SPECULAR_MAP_INVERT, IN_GLOSSY },
	{ CYCLESPRESET_SPECULAR_TINT, CYCLESPRESET_SPECULAR_TINT, IN_GLOSSY | IN_METALLIC },
	{ CYCLESPRESET_IOR, CYCLESPRESET_IOR, IN_GLOSSY | IN_TRANSPARENT },
	{ CYCLESPRESET_ANISOTROPY, CYCLESPRESET_ANISOTROPY_ROTATION, IN_GLOSSY | IN_METALLIC },
	{ CYCLESPRESET_METALNESS, CYCLESPRESET_METALNESS, IN_METALLIC },
	{ CYCLESPRESET_METALNESS_MAP, CYCLESPRESET_METALNESS_MAP_INVERT, IN_METALLIC },
	{ CYCLESPRESET_TOON_SIZE, CYCLESPRESET_TOON_SIZE, IN_TOON_CYCLES },
	{ CYCLESPRESET_TOON_STEPS, CYCLESPRESET_TOON_STEPS, IN_TOON_EEVEE },
	{ CYCLESPRESET_TOON_SHADE, CYCLESPRESET_TOON_EXPOSURE, IN_TOON_EEVEE } };

// The tab of a setting: the tabs are numbered in the order of their blocks of settings (mcyclespreset.h).
static maxon::Int32 TabOf(maxon::Int32 id)
{
	return CYCLESPRESET_GROUP_MAIN + (id - CYCLESPRESET_PRESET) / 100;
}

static maxon::Bool IsShown(const cinema::BaseContainer& data, maxon::Int32 id)
{
	// The second ten of a map: with the map's own rows, and all but the source only for a picture that plays.
	for (const PresetMap& map : MAPS)
	{
		if (id >= map.id + CYCLESPRESET_MAP_SOURCE && id <= map.id + CYCLESPRESET_MAP_DETECT)
		{
			const maxon::Int32 source = data.GetInt32(map.id + CYCLESPRESET_MAP_SOURCE);
			return IsShown(data, map.id + CYCLESPRESET_MAP_STRENGTH) && (id == map.id + CYCLESPRESET_MAP_SOURCE || source == CYCLESPRESET_SOURCE_SEQUENCE || source == CYCLESPRESET_SOURCE_MOVIE);
		}
	}
	if (id >= CYCLESPRESET_PRESET && !IsShown(data, TabOf(id)))
		return false;
	const maxon::Int32 preset = data.GetInt32(CYCLESPRESET_PRESET);
	for (const ShownIn& entry : SHOWN)
	{
		if (id >= entry.first && id <= entry.last && !(entry.presets & Bit(preset)))
			return false;
	}
	if (preset == CYCLESPRESET_PRESET_HAIR)
	{
		const maxon::Bool melanin = data.GetInt32(CYCLESPRESET_HAIR_COLORING) == CYCLESPRESET_HAIR_COLORING_MELANIN;
		if (id == CYCLESPRESET_GROUP_COLOR && melanin)
			return false;
		if (id >= CYCLESPRESET_HAIR_MELANIN && id <= CYCLESPRESET_HAIR_RANDOM_COLOR && !melanin)
			return false;
	}
	// The rows below a map only once it names a file.
	for (const PresetMap& map : MAPS)
	{
		if (id > map.id && id <= map.id + CYCLESPRESET_MAP_INVERT)
			return data.GetFilename(map.id).IsPopulated();
	}
	return id != CYCLESPRESET_NORMAL_FLIP_Y || data.GetFilename(CYCLESPRESET_NORMAL_MAP).IsPopulated();
}

//----------------------------------------------------------------------------------------
// The thumbnail. Cinema 4D asks for it on a thread of its own and ends that thread when the material changes again. A picture
// from Blender takes about a second and cannot be broken off, so it is rendered in a job, and the thread only waits for it: it
// lets go at once when it is ended, and no slider waits for a picture.
//----------------------------------------------------------------------------------------
struct PresetPreview
{
	MaterialPreview preview;
	maxon::BaseArray<maxon::Float32> pixels;
	maxon::String problem;
	maxon::AtomicBool cancelled;
	maxon::AtomicBool done;
};

static const maxon::Int PREVIEW_SIDE = 256;
// A picture is asked for only once the settings have stood still this long.
static const maxon::Int32 PREVIEW_PAUSE_MS = 250;
static const maxon::Int32 PREVIEW_POLL_MS = 10;
static const maxon::Float64 PREVIEW_BACKGROUND = 0.05;   // around the ball, as for a material of Cycles nodes (cycles_nodespace.cpp)

static void ReportPreviewOnce(const maxon::String& message)
{
	static maxon::Spinlock lock;
	static maxon::String last;
	maxon::ScopedLock guard(lock);
	if (message == last)
		return;
	last = message;
	ApplicationOutput("Cycles Render: the preview of a Cycles Preset Material could not be rendered. @", message);
}

static maxon::Result<cinema::RENDERRESULT> RenderPresetPreview(cinema::BaseMaterial* material, const cinema::MatPreviewGenerateImage& request)
{
	iferr_scope;
	const auto broken = [&request]() { return AreMaterialPreviewsOver() || (request.pThread && request.pThread->TestBreak()); };
	for (maxon::Int32 waited = 0; waited < PREVIEW_PAUSE_MS; waited += PREVIEW_POLL_MS)
	{
		if (broken())
			return cinema::RENDERRESULT::USERBREAK;
		cinema::GeSleep(PREVIEW_POLL_MS);
	}
	const maxon::Int32 width = request.pDest->GetBw();
	const maxon::Int32 height = request.pDest->GetBh();
	const maxon::Int side = maxon::ClampValue(maxon::Int(maxon::Max(width, height)), maxon::Int(32), PREVIEW_SIDE * 2);
	maxon::StrongRef<PresetPreview> task = NewObj(PresetPreview) iferr_return;
	task->preview.Prepare(material) iferr_return;
	maxon::JobRef job = maxon::JobRef::Enqueue([task, side]() -> maxon::Result<void>
		{
			iferr (task->preview.Render(side, task->pixels, nullptr, &task->cancelled))
				task->problem = err.GetMessage();
			task->done.Set(true);
			return maxon::OK;
		}) iferr_return;
	while (!task->done.Get())
	{
		if (broken())
		{
			task->cancelled.Set(true);
			return cinema::RENDERRESULT::USERBREAK;
		}
		cinema::GeSleep(PREVIEW_POLL_MS);
	}
	if (task->problem.IsPopulated() || task->pixels.GetCount() < side * side * 4)
	{
		ReportPreviewOnce(task->problem);
		return cinema::RENDERRESULT::FAILED;
	}
	for (maxon::Int32 y = 0; y < height; ++y)
	{
		for (maxon::Int32 x = 0; x < width; ++x)
		{
			const maxon::Int column = maxon::Min(maxon::Int(x) * side / width, side - 1);
			const maxon::Int row = maxon::Min(maxon::Int(y) * side / height, side - 1);
			const maxon::Float32* const pixel = task->pixels.GetFirst() + (row * side + column) * 4;
			// Linear Rec.709 without a view transform, over a grey; shown through the sRGB curve.
			const maxon::Float32 rest = maxon::Float32(PREVIEW_BACKGROUND) * (1.0f - maxon::Clamp01(pixel[3]));
			maxon::Int32 shown[3];
			for (maxon::Int i = 0; i < 3; ++i)
				shown[i] = maxon::Int32(LinearToSrgb(maxon::Clamp01(pixel[i] + rest)) * 255.0f + 0.5f);
			request.pDest->SetPixel(x, y, shown[0], shown[1], shown[2]);
		}
	}
	return cinema::RENDERRESULT::OK;
}

//----------------------------------------------------------------------------------------
// The material type
//----------------------------------------------------------------------------------------

// What stands for the material where no Blender renders: the viewport and Cinema 4D's own renderers.
static cinema::Vector PlainColor(const cinema::BaseMaterial* material)
{
	const maxon::Bool melanin = GetIntParameter(material, CYCLESPRESET_PRESET, 0) == CYCLESPRESET_PRESET_HAIR &&
		GetIntParameter(material, CYCLESPRESET_HAIR_COLORING, 0) == CYCLESPRESET_HAIR_COLORING_MELANIN;
	if (!melanin)
		return GetVectorParameter(material, CYCLESPRESET_COLOR, cinema::Vector(0.8));
	// From blond to black, roughly: the melanin's absorption without the scattering of a hair's surroundings.
	const maxon::Float64 amount = -maxon::Ln(maxon::Max(1.0 - maxon::Clamp01(GetFloatParameter(material, CYCLESPRESET_HAIR_MELANIN, 0.8)), 1e-3));
	return cinema::Vector(maxon::Exp(-0.8 * amount), maxon::Exp(-1.2 * amount), maxon::Exp(-1.9 * amount));
}

class PresetMaterial : public cinema::MaterialData
{
	INSTANCEOF(PresetMaterial, cinema::MaterialData)

public:
	static cinema::NodeData* Alloc() { return NewObjClear(PresetMaterial); }

	virtual cinema::Bool Init(cinema::GeListNode* node, cinema::Bool isCloneInit) override
	{
		if (node && !isCloneInit)
			SetStartingValues(static_cast<cinema::BaseList2D*>(node)->GetDataInstanceRef());
		return true;
	}

	virtual cinema::Bool GetDDescription(const cinema::GeListNode* node, cinema::Description* description, cinema::DESCFLAGS_DESC& flags) const override
	{
		if (!node || !description || !description->LoadDescription(node->GetType()))
			return false;
		flags |= cinema::DESCFLAGS_DESC::LOADED;
		const cinema::BaseContainer& data = static_cast<const cinema::BaseList2D*>(node)->GetDataInstanceRef();
		const auto hide = [description, &data](maxon::Int32 id)
		{
			if (cinema::BaseContainer* const parameter = description->GetParameterI(CreateDescID(cinema::DescLevel(id)), nullptr))
				parameter->SetBool(cinema::DESC_HIDE, !IsShown(data, id));
		};
		for (maxon::Int32 tab = CYCLESPRESET_GROUP_MAIN; tab <= CYCLESPRESET_GROUP_MAPPING; ++tab)
		{
			hide(tab);
			// A hidden tab's settings too: a search or a script lists them one by one.
			const maxon::Int32 block = CYCLESPRESET_PRESET + (tab - CYCLESPRESET_GROUP_MAIN) * 100;
			for (maxon::Int32 id = block; !IsShown(data, tab) && id < block + 60; ++id)
				hide(id);
		}
		for (const ShownIn& entry : SHOWN)
		{
			for (maxon::Int32 id = entry.first; id <= entry.last; ++id)
				hide(id);
		}
		for (maxon::Int32 id = CYCLESPRESET_HAIR_MELANIN; id <= CYCLESPRESET_HAIR_RANDOM_COLOR; ++id)
			hide(id);
		for (const PresetMap& map : MAPS)
		{
			for (maxon::Int32 id = map.id + 1; id <= map.id + CYCLESPRESET_MAP_INVERT; ++id)
				hide(id);
			for (maxon::Int32 id = map.id + CYCLESPRESET_MAP_SOURCE; id <= map.id + CYCLESPRESET_MAP_DETECT; ++id)
				hide(id);
		}
		hide(CYCLESPRESET_NORMAL_FLIP_Y);
		return SUPER::GetDDescription(node, description, flags);
	}

	// Greyed: what depends on a switch that is off, and what a thin wall has no inside for.
	virtual cinema::Bool GetDEnabling(const cinema::GeListNode* node, const cinema::DescID& id, const cinema::GeData& value, cinema::DESCFLAGS_ENABLE flags,
		const cinema::BaseContainer* itemdesc) const override
	{
		const maxon::Int32 parameter = id.GetDepth() > 0 ? id[0].id : 0;
		if (node)
		{
			const cinema::BaseContainer& data = static_cast<const cinema::BaseList2D*>(node)->GetDataInstanceRef();
			const maxon::Bool thin = data.GetBool(CYCLESPRESET_THIN_WALL);
			if (parameter == CYCLESPRESET_ABSORPTION && thin)
				return false;
			if ((parameter == CYCLESPRESET_ABSORPTION_COLOR || parameter == CYCLESPRESET_ABSORPTION_DISTANCE) && (thin || !data.GetBool(CYCLESPRESET_ABSORPTION)))
				return false;
			if (parameter == CYCLESPRESET_DISPERSION_ABBE && data.GetFloat(CYCLESPRESET_DISPERSION) <= 0.0)
				return false;
			if (parameter > CYCLESPRESET_HIGHLIGHT && parameter <= CYCLESPRESET_HIGHLIGHT_SMOOTH && !data.GetBool(CYCLESPRESET_HIGHLIGHT))
				return false;
			if (parameter > CYCLESPRESET_RIM && parameter <= CYCLESPRESET_RIM_SMOOTH && !data.GetBool(CYCLESPRESET_RIM))
				return false;
		}
		return SUPER::GetDEnabling(node, id, value, flags, itemdesc);
	}

	// The preset and the menus of starting values write other settings along.
	virtual cinema::Bool SetDParameter(cinema::GeListNode* node, const cinema::DescID& id, const cinema::GeData& value, cinema::DESCFLAGS_SET& flags) override
	{
		if (node && id.GetDepth() > 0)
		{
			cinema::BaseList2D* const item = static_cast<cinema::BaseList2D*>(node);
			cinema::BaseContainer& data = item->GetDataInstanceRef();
			switch (id[0].id)
			{
				case CYCLESPRESET_PRESET: ChangePreset(data, data.GetInt32(CYCLESPRESET_PRESET), value.GetInt32()); break;
				case CYCLESPRESET_START_TRANSPARENT: StartTransparent(data, value.GetInt32()); break;
				case CYCLESPRESET_START_METAL: StartMetal(data, value.GetInt32(), item->GetDocument()); break;
				default: break;
			}
			for (const PresetMap& map : MAPS)
			{
				const maxon::Bool source = id[0].id == map.id + CYCLESPRESET_MAP_SOURCE;
				const maxon::Bool file = id[0].id == map.id && value.GetType() == cinema::DA_FILENAME;
				if (!source && !file)
					continue;
				// A material from before the sequences has none of the other numbers.
				if (source && data.GetInt32(map.id + CYCLESPRESET_MAP_FRAMES) < 1)
					SetSequence(data, map.id, ImageSequence());
				// A movie plays as soon as it is chosen or dropped, or named one. (The same file again changes nothing, and neither does the
				// first one where a script has set the movie's numbers before it.)
				const cinema::BaseMaterial* const preset = static_cast<cinema::BaseMaterial*>(item);
				const cinema::Filename before = data.GetFilename(map.id);
				const cinema::Filename after = file ? value.GetFilename() : before;
				ImageSequence sequence = source ? GetPresetSequenceAs(preset, map.id, value.GetInt32()) : GetPresetSequence(preset, map.id);
				if (file && (after == before || (!before.IsPopulated() && sequence.source == IMAGESOURCE::MOVIE)))
					continue;
				if (FollowMovie(after.GetString(), file, item->GetDocument(), sequence))
					SetSequence(data, map.id, sequence);
			}
		}
		return SUPER::SetDParameter(node, id, value, flags);
	}

	virtual cinema::Bool Message(cinema::GeListNode* node, cinema::Int32 type, void* data) override
	{
		cinema::BaseMaterial* const material = static_cast<cinema::BaseMaterial*>(node);
		switch (type)
		{
			case MATPREVIEW_GET_OBJECT_INFO:
			{
				// The picture is made here; of Cinema 4D's preview scenes only the ball exists in Blender.
				cinema::MatPreviewObjectInfo* const info = static_cast<cinema::MatPreviewObjectInfo*>(data);
				if (!info)
					break;
				info->bHandlePreview = true;
				info->bNeedsOwnScene = false;
				info->bNoStandardScene = false;
				info->lFlags = MATPREVIEW_FLAG_HIDE_SCENES | MATPREVIEW_FLAG_HIDE_SCENE_SETTINGS | MATPREVIEW_FLAG_HIDE_ROTATION | MATPREVIEW_FLAG_HIDE_ANIMATE;
				return true;
			}
			case MATPREVIEW_GENERATE_IMAGE:
			{
				cinema::MatPreviewGenerateImage* const image = static_cast<cinema::MatPreviewGenerateImage*>(data);
				if (!image || !image->pDest || !material)
					break;
				iferr (image->lResult = RenderPresetPreview(material, *image))
				{
					ReportPreviewOnce(err.GetMessage());
					image->lResult = cinema::RENDERRESULT::FAILED;
				}
				return true;
			}
			case MSG_DESCRIPTION_COMMAND:
			{
				const cinema::DescriptionCommand* const pressed = static_cast<const cinema::DescriptionCommand*>(data);
				const maxon::Int32 id = pressed && pressed->_descId.GetDepth() > 0 ? pressed->_descId[0].id : 0;
				for (const PresetMap& map : MAPS)
				{
					if (material && id == map.id + CYCLESPRESET_MAP_DETECT)
						DetectPresetFrames(material, map.id);
				}
				break;
			}
			case MSG_GETALLASSETS:
			case MSG_MULTI_CLEARSUGGESTEDFOLDER:
			{
				// The maps are assets of the scene: "Save Project with Assets" and Team Render take them along, and after the save
				// only their names are kept (as the Cycles Environment's HDRI: objects/environment_object.cpp).
				if (!material)
					break;
				cinema::BaseContainer& values = material->GetDataInstanceRef();
				for (const PresetMap& map : MAPS)
				{
					const cinema::Filename file = values.GetFilename(map.id);
					if (!file.IsPopulated() || HasUrlScheme(file))
						continue;
					if (type == MSG_MULTI_CLEARSUGGESTEDFOLDER)
					{
						values.SetFilename(map.id, file.GetFile());
						continue;
					}
					if (!data)
						continue;
					// (A name with Blender's token for the tile stands for the tiles: Cinema 4D renders nothing while an asset is missing.)
					const cinema::Filename named(FillTileToken(file.GetString(), material->GetDocument()));
					static_cast<cinema::AssetData*>(data)->Add(named, material, map.id);
					maxon::BaseArray<cinema::Filename> others;
					iferr (ListOtherImageFiles(named, material->GetDocument(), GetPresetSequence(material, map.id), others))
						others.Flush();
					for (const cinema::Filename& other : others)
						static_cast<cinema::AssetData*>(data)->Add(other, material, NOTOK);
				}
				break;
			}
			default: break;
		}
		return SUPER::Message(node, type, data);
	}

	virtual cinema::VOLUMEINFO GetRenderInfo(cinema::BaseMaterial* mat) override { return cinema::VOLUMEINFO::NONE; }

	virtual cinema::INITRENDERRESULT InitRender(cinema::BaseMaterial* mat, const cinema::InitRenderStruct& irs) override
	{
		_color = irs.TransformColor(PlainColor(mat));
		return cinema::INITRENDERRESULT::OK;
	}

	// Cinema 4D's own renderers cannot render Blender's nodes: the colour, darker where it turns away.
	virtual void CalcSurface(cinema::BaseMaterial* mat, cinema::VolumeData* vd) override
	{
		vd->col = _color * (0.1 + 0.9 * maxon::Abs(Dot(vd->ray->v, cinema::Vector(vd->bumpn))));
	}

	// The viewport's picture of the material: its colour map, mixed as the map's strength says, or its colour.
	virtual cinema::Bool InitGLImage(cinema::BaseMaterial* mat, cinema::BaseDocument* doc, cinema::BaseThread* th, cinema::BaseBitmap* bmp, cinema::Int32 doccolorspace,
		cinema::Bool linearworkflow) override
	{
		if (!mat || !bmp)
			return false;
		const maxon::Int32 width = bmp->GetBw();
		const maxon::Int32 height = bmp->GetBh();
		const cinema::Vector plain = ShownColor(PlainColor(mat), doc);
		const maxon::Float64 strength = maxon::Clamp01(GetFloatParameter(mat, CYCLESPRESET_COLOR_MAP_STRENGTH, 1.0));
		cinema::AutoAlloc<cinema::BaseBitmap> source;
		cinema::AutoAlloc<cinema::BaseBitmap> scaled;
		const cinema::Filename name = GetFilenameParameter(mat, CYCLESPRESET_COLOR_MAP);
		cinema::Filename file;
		const maxon::Bool pictured = strength > 0.0 && name.IsPopulated() && source && scaled &&
			cinema::GenerateTexturePath(doc ? doc->GetDocumentPath() : cinema::Filename(), name, cinema::Filename(), &file) &&
			source->Init(file) == cinema::IMAGERESULT::OK && scaled->Init(width, height) == cinema::IMAGERESULT::OK;
		if (pictured)
			source->ScaleIt(scaled, 256, true, false);
		for (maxon::Int32 y = 0; y < height; ++y)
		{
			if (th && th->TestBreak())
				return false;
			for (maxon::Int32 x = 0; x < width; ++x)
			{
				cinema::Vector color = plain;
				if (pictured)
				{
					cinema::UInt16 r = 0;
					cinema::UInt16 g = 0;
					cinema::UInt16 b = 0;
					scaled->GetPixel(x, y, &r, &g, &b);
					color = Blend(plain, cinema::Vector(r / 255.0, g / 255.0, b / 255.0), strength);
				}
				bmp->SetPixel(x, y, maxon::Int32(color.x * 255.0 + 0.5), maxon::Int32(color.y * 255.0 + 0.5), maxon::Int32(color.z * 255.0 + 0.5));
			}
		}
		bmp->SetDirty();
		return true;
	}

	virtual cinema::Bool CopyTo(cinema::NodeData* dest, const cinema::GeListNode* snode, cinema::GeListNode* dnode, cinema::COPYFLAGS flags,
		cinema::AliasTrans* trn) const override
	{
		static_cast<PresetMaterial*>(dest)->_folder = GetFolder(snode);
		return SUPER::CopyTo(dest, snode, dnode, flags, trn);
	}

	/// GetPresetFolder() for the node this is the data of.
	cinema::Filename GetFolder(const cinema::GeListNode* node) const
	{
		// The document of a thumbnail has a folder too, the one of Cinema 4D's own preview scenes (measured in 2024).
		const cinema::BaseDocument* const doc = node ? node->GetDocument() : nullptr;
		const cinema::Filename folder = doc ? doc->GetDocumentPath() : cinema::Filename();
		return folder.IsPopulated() && !folder.GetString().StartsWith(cinema::GeGetStartupPath().GetString()) ? folder : _folder;
	}

private:
	// A stored colour as the 8-bit sRGB values the viewport takes a picture's to be.
	static cinema::Vector ShownColor(const cinema::Vector& color, const cinema::BaseDocument* doc)
	{
		const DocumentColors colors(doc);
		const cinema::Vector linear = colors.ToRec709(colors.Input(color));
		if (!colors.IsLinear())
			return linear.Clamp01();
		return cinema::Vector(LinearToSrgb(maxon::Float32(maxon::Clamp01(linear.x))), LinearToSrgb(maxon::Float32(maxon::Clamp01(linear.y))),
			LinearToSrgb(maxon::Float32(maxon::Clamp01(linear.z))));
	}

	cinema::Vector _color;      ///< for CalcSurface, set in InitRender
	cinema::Filename _folder;   ///< of a copy: the folder of the document it was made in (GetFolder)
};

cinema::Filename GetPresetFolder(const cinema::BaseMaterial* material)
{
	return IsPresetMaterial(material) ? const_cast<cinema::BaseMaterial*>(material)->GetNodeData<PresetMaterial>()->GetFolder(material) : cinema::Filename();
}

//----------------------------------------------------------------------------------------
// The command "Cycles Preset Material": a new one, inserted and selected in one undo step. (Commands have ids of their own
// kind, so the material's id serves.)
//----------------------------------------------------------------------------------------
class PresetMaterialCommand : public cinema::CommandData
{
public:
	virtual cinema::Bool Execute(cinema::BaseDocument* doc, cinema::GeDialog* parentManager) override
	{
		cinema::BaseMaterial* const material = doc ? cinema::BaseMaterial::Alloc(ID_PRESET_MATERIAL) : nullptr;
		if (!material)
			return false;
		material->SetName(cinema::GeLoadString(IDS_PRESET_MATERIAL_NAME));
		doc->StartUndo();
		doc->InsertMaterial(material);
		doc->AddUndo(cinema::UNDOTYPE::NEWOBJ, material);
		// Selected before EndUndo, so that one undo removes the material (materials/cycles_material.cpp).
		doc->SetActiveMaterial(material);
		doc->EndUndo();
		cinema::EventAdd();
		return true;
	}
};

cinema::Bool RegisterPresetMaterial()
{
	const maxon::String name = cinema::GeLoadString(IDS_PRESET_MATERIAL_NAME);
	if (!cinema::RegisterMaterialPlugin(ID_PRESET_MATERIAL, name, PLUGINFLAG_MATERIAL_GLIMAGE, PresetMaterial::Alloc, "Mcyclespreset"_s, 0))
		return false;
	PresetMaterialCommand* const command = NewObjClear(PresetMaterialCommand);
	if (!command)
		return false;
	cinema::BaseBitmap* icon = cinema::BaseBitmap::Alloc();
	if (icon && icon->Init(cinema::GeGetPluginResourcePath() + cinema::Filename("icons"_s) + cinema::Filename("cyclesrender_grey.png"_s)) != cinema::IMAGERESULT::OK)
		cinema::BaseBitmap::Free(icon);
	const cinema::Bool registered = cinema::RegisterCommandPlugin(ID_PRESET_MATERIAL, name, PLUGINFLAG_HIDEPLUGINMENU, icon,
		"Create a Cycles material with sliders and texture maps instead of nodes"_s, command);
	cinema::BaseBitmap::Free(icon);
	return registered;
}

} // namespace cyclesrender
