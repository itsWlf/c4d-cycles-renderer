// SPDX-License-Identifier: Apache-2.0
// The Render Settings as a `settings` request, and what the page shows for which engine
// (render_settings_map.h). The settings themselves are a generated table:
// render_settings_table.h, written by tools/make_settings.py.

#include "c4d.h"
#include "ddoc.h"

#include "vpcyclesrender.h"

#include "../ids.h"
#include "../prefs/devices.h"
#include "../prefs/settings.h"
#include "../scene/document_colors.h"
#include "../session/capture.h"
#include "../session/blender_install.h"
#include "../session/json.h"
#include "render_settings_map.h"

namespace cyclesrender
{

enum class SETTINGTYPE
{
	INT,
	FLOAT,
	BOOL
} MAXON_ENUM_LIST(SETTINGTYPE);

struct Setting
{
	maxon::Int32 id;          // parameter id in vpcyclesrender.h
	SETTINGTYPE type;
	maxon::Float64 fallback;  // default of a new renderer; also used when a scene file predates the setting
	const maxon::Char* path;  // Blender property, relative to the scene; nullptr when not sent as a property
	const maxon::Char* path2; // a second property that takes the same value, or nullptr
	maxon::Int32 since;       // the first Blender that has the property, as BlenderVersionCode()
	const maxon::Char* label; // as the page shows it, for messages
};

// Settings that choose one of several named options. The value stored in the scene file is the
// position in `options`; Blender receives the option's name. Where Blender does not offer an
// option on this machine (OptiX without an RTX card) the bridge keeps its own choice and warns.
struct ChoiceSetting
{
	maxon::Int32 id;
	maxon::Int32 fallback;
	const maxon::Char* path;
	const maxon::Char* path2;
	const maxon::Char* options[12];  // ends with nullptr; the table says how many it uses at most (CHOICE_OPTIONS)
	maxon::Int32 since;              // the first Blender that has the property, as BlenderVersionCode()
	const maxon::Char* label;        // as the page shows it, for messages
};

struct EngineOnly
{
	maxon::Int32 id;      // a group or a setting
	maxon::Int32 engine;  // CYCLES_ENGINE_CYCLES or CYCLES_ENGINE_EEVEE
};

struct EnabledBy
{
	maxon::Int32 id;      // the setting that is greyed out ...
	maxon::Int32 other;   // ... unless this one ...
	maxon::Int32 value;   // ... has this value (1 for a ticked checkbox)
};

// One setting of a render preset and the value the preset gives it (a choice's: the option's position).
struct PresetValue
{
	maxon::Int32 id;
	maxon::Float64 value;
};

// A render preset: its value in the menu CYCLES_PRESET and the settings it names.
struct Preset
{
	maxon::Int32 value;
	const PresetValue* values;
	maxon::Int count;
};

// The tables SETTINGS, CHOICES, ENGINE_ONLY, ENABLED_BY and PRESETS. Every setting of the renderer is
// defined once, in tools/make_settings.py, which writes this table together with the ids, the
// layout and the texts of the page. To add a setting: add it there and run the script.
// Defaults are Blender's own.
#include "render_settings_table.h"

// The position of the option a choice has in @p data: its default where it is missing or out of range.
static maxon::Int32 GetChoiceIndex(const cinema::BaseContainer& data, const ChoiceSetting& choice)
{
	const maxon::Int32 index = data.FindIndex(choice.id) == NOTOK ? choice.fallback : data.GetInt32(choice.id);
	maxon::Int32 count = 0;
	while (count < CHOICE_OPTIONS && choice.options[count])
		++count;
	return index < 0 || index >= count ? choice.fallback : index;
}

static const maxon::Char* GetChoice(const cinema::BaseContainer& data, const ChoiceSetting& choice)
{
	return choice.options[GetChoiceIndex(data, choice)];
}

const maxon::Char* GetChoiceName(const cinema::BaseContainer& data, maxon::Int32 id)
{
	for (const ChoiceSetting& choice : CHOICES)
	{
		if (choice.id == id)
			return GetChoice(data, choice);
	}
	return nullptr;
}

// The render passes a final frame can deliver next to the picture. The name is Blender's own
// name of the pass, and the name of the layer in the Picture Viewer; the property switches
// the pass on, relative to Blender's view layer.
static const RenderPass PASSES[] =
{
	{ CYCLES_PASS_DEPTH,                  "Depth", "use_pass_z" },
	{ CYCLES_PASS_MIST,                   "Mist", "use_pass_mist" },
	{ CYCLES_PASS_POSITION,               "Position", "use_pass_position" },
	{ CYCLES_PASS_NORMAL,                 "Normal", "use_pass_normal" },
	{ CYCLES_PASS_UV,                     "UV", "use_pass_uv" },
	{ CYCLES_PASS_DIFFUSE_DIRECT,         "Diffuse Direct", "use_pass_diffuse_direct" },
	{ CYCLES_PASS_DIFFUSE_INDIRECT,       "Diffuse Indirect", "use_pass_diffuse_indirect" },
	{ CYCLES_PASS_DIFFUSE_COLOR,          "Diffuse Color", "use_pass_diffuse_color" },
	{ CYCLES_PASS_GLOSSY_DIRECT,          "Glossy Direct", "use_pass_glossy_direct" },
	{ CYCLES_PASS_GLOSSY_INDIRECT,        "Glossy Indirect", "use_pass_glossy_indirect" },
	{ CYCLES_PASS_GLOSSY_COLOR,           "Glossy Color", "use_pass_glossy_color" },
	{ CYCLES_PASS_TRANSMISSION_DIRECT,    "Transmission Direct", "use_pass_transmission_direct" },
	{ CYCLES_PASS_TRANSMISSION_INDIRECT,  "Transmission Indirect", "use_pass_transmission_indirect" },
	{ CYCLES_PASS_TRANSMISSION_COLOR,     "Transmission Color", "use_pass_transmission_color" },
	{ CYCLES_PASS_EMISSION,               "Emission", "use_pass_emit" },
	{ CYCLES_PASS_ENVIRONMENT,            "Environment", "use_pass_environment" },
	{ CYCLES_PASS_AO,                     "Ambient Occlusion", "use_pass_ambient_occlusion" },
	// Which engine delivers which: docs/reference/blender.md, "Final frames".
	{ CYCLES_PASS_VECTOR,                 "Vector", "use_pass_vector" },
	{ CYCLES_PASS_OBJECT_INDEX,           "Object Index", "use_pass_object_index" },
	{ CYCLES_PASS_MATERIAL_INDEX,         "Material Index", "use_pass_material_index" },
	{ CYCLES_PASS_SAMPLE_COUNT,           "Debug Sample Count", "cycles.pass_debug_sample_count" },
	{ CYCLES_PASS_VOLUME_DIRECT,          "Volume Direct", "cycles.use_pass_volume_direct", "eevee.use_pass_volume_direct" },
	{ CYCLES_PASS_VOLUME_INDIRECT,        "Volume Indirect", "cycles.use_pass_volume_indirect" },
	{ CYCLES_PASS_SHADOW,                 "Shadow", "use_pass_shadow" },
	{ CYCLES_PASS_TRANSPARENT,            "Transparent", "eevee.use_pass_transparent" },
	{ CYCLES_PASS_SHADOW_CATCHER,         "Shadow Catcher", "cycles.use_pass_shadow_catcher" },
};

maxon::Block<const RenderPass> GetRenderPasses()
{
	return maxon::Block<const RenderPass>(PASSES, SIZEOF(PASSES) / SIZEOF(PASSES[0]));
}

static const Setting* FindSetting(maxon::Int32 id)
{
	for (const Setting& setting : SETTINGS)
	{
		if (setting.id == id)
			return &setting;
	}
	return nullptr;
}

// The value of a setting, falling back to its default when the container lacks it.
static maxon::Float64 GetValue(const cinema::BaseContainer& data, const Setting& setting)
{
	if (data.FindIndex(setting.id) == NOTOK)
		return setting.fallback;
	switch (setting.type)
	{
		case SETTINGTYPE::INT: return maxon::Float64(data.GetInt32(setting.id));
		case SETTINGTYPE::BOOL: return data.GetBool(setting.id) ? 1.0 : 0.0;
		default: return data.GetFloat(setting.id);
	}
}

static maxon::Float64 GetValue(const cinema::BaseContainer& data, maxon::Int32 id)
{
	const Setting* const setting = FindSetting(id);
	return setting ? GetValue(data, *setting) : 0.0;
}

static const ChoiceSetting* FindChoice(maxon::Int32 id)
{
	for (const ChoiceSetting& choice : CHOICES)
	{
		if (choice.id == id)
			return &choice;
	}
	return nullptr;
}

// Whether the setting @p entry names has the preset's value in @p data, read as it is sent (a missing
// value counts as the setting's default). A number matches within a millionth of its size: a value the
// preset wrote matches exactly, one typed or stored by an older Cinema 4D needs no more than that.
static maxon::Bool HasPresetValue(const cinema::BaseContainer& data, const PresetValue& entry)
{
	if (const Setting* const setting = FindSetting(entry.id))
	{
		const maxon::Float64 value = GetValue(data, *setting);
		if (setting->type != SETTINGTYPE::FLOAT)
			return value == entry.value;
		return maxon::Abs(value - entry.value) <= 1e-6 * maxon::Max(1.0, maxon::Abs(entry.value));
	}
	const ChoiceSetting* const choice = FindChoice(entry.id);
	return choice && GetChoiceIndex(data, *choice) == maxon::Int32(entry.value);
}

maxon::Int32 GetMatchingPreset(const cinema::BaseContainer& data)
{
	for (const Preset& preset : PRESETS)
	{
		maxon::Bool matches = true;
		for (maxon::Int i = 0; i < preset.count && matches; ++i)
			matches = HasPresetValue(data, preset.values[i]);
		if (matches)
			return preset.value;
	}
	return CYCLES_PRESET_CUSTOM;
}

maxon::Bool ApplyPreset(cinema::BaseContainer& data, maxon::Int32 presetValue)
{
	for (const Preset& preset : PRESETS)
	{
		if (preset.value != presetValue)
			continue;
		for (maxon::Int i = 0; i < preset.count; ++i)
		{
			const PresetValue& entry = preset.values[i];
			// Stored with the type InitRenderSettings() gives the setting.
			const Setting* const setting = FindSetting(entry.id);
			if (!setting)
				data.SetInt32(entry.id, maxon::Int32(entry.value));   // a choice: the option's position
			else if (setting->type == SETTINGTYPE::BOOL)
				data.SetBool(entry.id, entry.value != 0.0);
			else if (setting->type == SETTINGTYPE::INT)
				data.SetInt32(entry.id, maxon::Int32(entry.value));
			else
				data.SetFloat(entry.id, entry.value);
		}
		return true;
	}
	return false;
}

void InitRenderSettings(cinema::BaseContainer& data)
{
	data.SetInt32(CYCLES_ENGINE, CYCLES_ENGINE_CYCLES);
	// Not Blender's default (the CPU): new render settings render on the GPU when Blender has one, else
	// on the CPU, which the bridge then names. A scene saved with
	// CPU or GPU keeps that: the device was stored from the first version on.
	data.SetInt32(CYCLES_DEVICE, CYCLES_DEVICE_AUTOMATIC);
	data.SetInt32(CYCLES_LAYOUT, CYCLES_LAYOUT_SIMPLE);
	data.SetVector(CYCLES_WORLD_COLOR, RENDER_SETTINGS_WORLD_COLOR);
	for (const Setting& setting : SETTINGS)
	{
		switch (setting.type)
		{
			case SETTINGTYPE::INT: data.SetInt32(setting.id, maxon::Int32(setting.fallback)); break;
			case SETTINGTYPE::BOOL: data.SetBool(setting.id, setting.fallback != 0.0); break;
			default: data.SetFloat(setting.id, setting.fallback); break;
		}
	}
	for (const RenderPass& pass : PASSES)
		data.SetBool(pass.id, false);
	for (const ChoiceSetting& choice : CHOICES)
		data.SetInt32(choice.id, choice.fallback);
}

// Blender's name for the colour space the document renders in. Where Blender has no working space to match: a
// warning, and the space the exporter converts colours to in that case (DocumentColors). It is said to Blender, and not
// left out: a Blender that runs on (the IPR's) would keep the space of the document before.
static maxon::String BlenderWorkingSpace(const cinema::BaseDocument* doc, maxon::BaseArray<maxon::String>& warnings)
{
	// "Basic" colour management calculates in linear sRGB, or without Linear Workflow on the
	// sRGB numbers themselves, which Blender is given as if they were linear (DocumentColors).
	if (!DocumentColors(doc).IsOcio())
		return "Linear Rec.709"_s;

	maxon::CString render;
	maxon::CString display;
	maxon::CString view;
	maxon::CString thumbnails;
	doc->GetActiveOcioColorSpacesNames(render, display, view, thumbnails);
	const maxon::String name(render);
	maxon::Int position = 0;
	if (name.Find("ACEScg"_s, &position))
		return "ACEScg"_s;
	if (name.Find("Rec.709"_s, &position) || name.Find("sRGB"_s, &position))
		return "Linear Rec.709"_s;
	if (name.Find("Rec.2020"_s, &position))
		return "Linear Rec.2020"_s;
	warnings.Append(FormatString("The document renders in the colour space \"@\", which Blender cannot use as its working space. "
		"Colours and textures may look different.", name)) iferr_ignore("A lost warning is not worth failing the render.");
	return "Linear Rec.709"_s;
}

void HideSettingsOfOtherEngine(const cinema::BaseContainer& data, cinema::Description* description)
{
	const maxon::Int32 engine = data.GetInt32(CYCLES_ENGINE, CYCLES_ENGINE_CYCLES);
	// ... and, in the Simple layout, without what only the Advanced layout has.
	const maxon::Bool simple = data.GetInt32(CYCLES_LAYOUT, CYCLES_LAYOUT_SIMPLE) == CYCLES_LAYOUT_SIMPLE;
	for (const maxon::Int32 id : ADVANCED_ONLY)
	{
		if (cinema::BaseContainer* const parameter = description->GetParameterI(CreateDescID(cinema::DescLevel(id)), nullptr))
			parameter->SetBool(cinema::DESC_HIDE, simple);
	}
	for (const EngineOnly& entry : ENGINE_ONLY)
	{
		if (entry.engine == engine)
			continue;   // shown, unless the layout hid it above
		if (cinema::BaseContainer* const parameter = description->GetParameterI(CreateDescID(cinema::DescLevel(entry.id)), nullptr))
			parameter->SetBool(cinema::DESC_HIDE, true);
	}
	// The device is a setting of Cycles.
	if (cinema::BaseContainer* const parameter = description->GetParameterI(CreateDescID(cinema::DescLevel(CYCLES_DEVICE)), nullptr))
		parameter->SetBool(cinema::DESC_HIDE, engine != CYCLES_ENGINE_CYCLES);
}

maxon::Bool IsSettingEnabled(const cinema::BaseContainer& data, maxon::Int32 id)
{
	for (const EnabledBy& entry : ENABLED_BY)
	{
		if (entry.id != id)
			continue;
		maxon::Int32 value = 0;
		if (const Setting* const setting = FindSetting(entry.other))
		{
			value = maxon::Int32(GetValue(data, *setting));
		}
		else
		{
			for (const ChoiceSetting& choice : CHOICES)
			{
				if (choice.id == entry.other)
					value = data.FindIndex(choice.id) == NOTOK ? choice.fallback : data.GetInt32(choice.id);
			}
		}
		if (value != entry.value)
			return false;
		// Ticked, but disabled itself: what depends on it does nothing either (Eevee's denoise switches while Raytracing is
		// off). The table names a setting only below the one it depends on, so this ends.
		if (entry.value != 0 && !IsSettingEnabled(data, entry.other))
			return false;
	}
	return true;
}

cinema::BaseContainer GetDocumentRenderSettings(cinema::BaseDocument* doc)
{
	cinema::RenderData* const renderData = doc ? doc->GetActiveRenderData() : nullptr;
	for (cinema::BaseVideoPost* post = renderData ? renderData->GetFirstVideoPost() : nullptr; post; post = post->GetNext())
	{
		if (post->GetType() == ID_CYCLES_VIDEOPOST)
			return post->GetDataInstanceRef();
	}
	// Settings made new, as the renderer added now would have them: with the Preferences' Default
	// Engine, which the IPR then renders with.
	cinema::BaseContainer defaults;
	InitRenderSettings(defaults);
	defaults.SetInt32(CYCLES_ENGINE, GetDefaultEngine());
	return defaults;
}

// Whether the Blender property @p path can act on a render with @p engine: each engine reads its own settings
// ("cycles.", "eevee.") and the scene's.
static maxon::Bool ActsIn(const maxon::Char* path, maxon::Int32 engine)
{
	const maxon::String text(path);
	return !text.StartsWith(engine == CYCLES_ENGINE_EEVEE ? "cycles."_s : "eevee."_s);
}

// A setting the Blender in use does not have (since a later version) is not sent. That changes
// nothing while the setting has its default, which is what the older Blender does, or while the other
// engine renders; otherwise the user is told.
static maxon::Bool LeaveOut(maxon::Int32 since, maxon::Int32 blenderVersion, maxon::Bool atDefault, maxon::Int32 engine, const maxon::Char* label,
	const maxon::Char* path, maxon::BaseArray<maxon::String>& warnings)
{
	if (blenderVersion == 0 || since <= blenderVersion)
		return false;
	if (!atDefault && ActsIn(path, engine))
	{
		warnings.Append(FormatString("Render Settings: \"@\" (Blender's @) needs Blender @ or newer; Blender @ renders without it.",
			maxon::String(label), maxon::String(path), BlenderVersionName(since), BlenderVersionName(blenderVersion)))
			iferr_ignore("A lost warning is not worth failing the render.");
	}
	return true;
}

maxon::Int32 WriteRenderSettings(JsonWriter& request, const cinema::BaseContainer& data, const cinema::BaseDocument* doc,
	maxon::Int32 engineOverride, maxon::Int32 blenderVersion, maxon::BaseArray<maxon::String>& warnings)
{
	const maxon::Int32 engine = engineOverride == CYCLES_ENGINE_CYCLES || engineOverride == CYCLES_ENGINE_EEVEE ?
		engineOverride : data.GetInt32(CYCLES_ENGINE, CYCLES_ENGINE_CYCLES);

	request.BeginObject();
	request.String("op", "settings"_s);
	request.String("engine", engine == CYCLES_ENGINE_EEVEE ? "EEVEE"_s : "CYCLES"_s);
	const maxon::Int32 device = data.GetInt32(CYCLES_DEVICE, CYCLES_DEVICE_CPU);
	request.String("device", device == CYCLES_DEVICE_GPU ? "GPU"_s : device == CYCLES_DEVICE_AUTOMATIC ? "AUTO"_s : "CPU"_s);
	// Which back end and devices "GPU" (and "Automatic") means: the Preferences page (prefs/devices.h).
	if (device == CYCLES_DEVICE_GPU || device == CYCLES_DEVICE_AUTOMATIC)
	{
		WriteDeviceSettings(request);
	}
	else if (engine == CYCLES_ENGINE_CYCLES)
	{
		// A GPU type chosen in the Preferences does nothing while the Render Settings say CPU, which looks like
		// a GPU render that is none: said, so that the choice is not silently dropped.
		iferr (const DeviceSettings devices = GetDeviceSettings())
		{
			// Nothing to say of a choice that cannot be read: the CPU renders in any case.
		}
		else if (devices.type != DEVICETYPE::AUTOMATIC && devices.type != DEVICETYPE::NONE)
		{
			warnings.Append(FormatString("Cycles renders on the CPU: the Render Settings' Device is \"CPU Compute\". The device type @ of the "
				"Preferences applies to \"GPU Compute\" and \"Automatic\".", BackendLabel(DeviceTypeName(devices.type))))
				iferr_ignore("A lost warning is not worth failing the render.");
		}
	}
	const maxon::String workingSpace = doc ? BlenderWorkingSpace(doc, warnings) : maxon::String();
	if (!workingSpace.IsEmpty())
		request.String("working_space", workingSpace);

	request.BeginArray("values");
	for (const Setting& setting : SETTINGS)
	{
		const maxon::Float64 value = GetValue(data, setting);
		if (setting.path && LeaveOut(setting.since, blenderVersion, value == setting.fallback, engine, setting.label, setting.path, warnings))
			continue;
		const maxon::Char* const paths[2] = { setting.path, setting.path2 };
		for (const maxon::Char* path : paths)
		{
			if (!path)
				continue;
			request.BeginArray();
			request.String(nullptr, maxon::String(path));
			switch (setting.type)
			{
				case SETTINGTYPE::INT: request.Int(nullptr, maxon::Int64(value)); break;
				case SETTINGTYPE::BOOL: request.Bool(nullptr, value != 0.0); break;
				default: request.Float(nullptr, value); break;
			}
			request.EndArray();
		}
	}
	for (const ChoiceSetting& choice : CHOICES)
	{
		if (choice.path && LeaveOut(choice.since, blenderVersion, maxon::CString(GetChoice(data, choice)) == maxon::CString(choice.options[choice.fallback]),
			engine, choice.label, choice.path, warnings))
			continue;
		const maxon::Char* const paths[2] = { choice.path, choice.path2 };
		for (const maxon::Char* path : paths)
		{
			if (!path)
				continue;
			request.BeginArray();
			request.String(nullptr, maxon::String(path));
			request.String(nullptr, maxon::String(GetChoice(data, choice)));
			request.EndArray();
		}
	}
	request.EndArray();

	request.BeginArray("view_layer");
	for (const RenderPass& pass : PASSES)
	{
		const maxon::Char* const properties[2] = { pass.property, pass.property2 };
		for (const maxon::Char* property : properties)
		{
			if (!property)
				continue;
			request.BeginArray();
			request.String(nullptr, maxon::String(property));
			request.Bool(nullptr, data.GetBool(pass.id, false));
			request.EndArray();
		}
	}
	request.EndArray();
	return engine;
}

maxon::Result<void> SendRenderSettings(BridgeClient& client, const cinema::BaseContainer& data, const cinema::BaseDocument* doc,
	cinema::BaseThread* cancel, maxon::BaseArray<maxon::String>& warnings)
{
	iferr_scope;

	JsonWriter request;
	WriteRenderSettings(request, data, doc, NOTOK, client.GetBlenderVersion(), warnings);
	const BridgeMessage reply = client.Request(request, BlobViews(), cancel) iferr_return;
	for (const maxon::String& warning : GetJsonStrings(reply.header, "warnings"_s))
	{
		warnings.Append(warning) iferr_return;
	}

	// For tests: ask Blender what it holds now, so the capture file shows the settings arrived.
	if (IsCapturing())
	{
		JsonWriter query;
		query.BeginObject();
		query.String("op", "get"_s);
		query.BeginArray("paths");
		// (Not what this Blender lacks: it was not sent, and Blender would refuse the question.)
		const maxon::Int32 version = client.GetBlenderVersion();
		for (const Setting& setting : SETTINGS)
		{
			if (version != 0 && setting.since > version)
				continue;
			if (setting.path)
				query.String(nullptr, maxon::String(setting.path));
			if (setting.path2)
				query.String(nullptr, maxon::String(setting.path2));
		}
		for (const ChoiceSetting& choice : CHOICES)
		{
			if (version != 0 && choice.since > version)
				continue;
			if (choice.path)   // a choice the plugin reads itself has none
				query.String(nullptr, maxon::String(choice.path));
			if (choice.path2)
				query.String(nullptr, maxon::String(choice.path2));
		}
		query.EndArray();
		client.Request(query, BlobViews(), cancel) iferr_return;
	}
	return maxon::OK;
}

static maxon::Bool IsPath(const maxon::Char* candidate, const maxon::String& path)
{
	return candidate && path == maxon::String(candidate);
}

SETTINGBYPATH SetRenderSettingByPath(cinema::BaseContainer& data, const maxon::String& path, maxon::Bool isText, maxon::Float64 number,
	const maxon::String& text)
{
	if (path == "render.motion_blur_shutter"_s)
	{
		if (isText)
			return SETTINGBYPATH::REFUSED;
		data.SetFloat(CYCLES_MOTION_SHUTTER, number);
		return SETTINGBYPATH::SET;
	}
	for (const Setting& setting : SETTINGS)
	{
		if (!IsPath(setting.path, path) && !IsPath(setting.path2, path))
			continue;
		if (isText)
			return SETTINGBYPATH::REFUSED;
		switch (setting.type)
		{
			// (A file can hold any number; one beyond 32 bits has no defined conversion.)
			case SETTINGTYPE::INT: data.SetInt32(setting.id, maxon::Int32(maxon::ClampValue(number, -2147483648.0, 2147483647.0))); break;
			case SETTINGTYPE::BOOL: data.SetBool(setting.id, number != 0.0); break;
			default: data.SetFloat(setting.id, number); break;
		}
		return SETTINGBYPATH::SET;
	}
	for (const ChoiceSetting& choice : CHOICES)
	{
		// The page's Position has Blender's own options and no path in the table: it steers the export (GetExportSettings).
		const maxon::Bool isPosition = choice.id == CYCLES_MOTION_POSITION && path == "render.motion_blur_position"_s;
		if (!isPosition && !IsPath(choice.path, path) && !IsPath(choice.path2, path))
			continue;
		if (!isText)
			return SETTINGBYPATH::REFUSED;
		for (maxon::Int32 option = 0; option < CHOICE_OPTIONS && choice.options[option]; ++option)
		{
			if (text == maxon::String(choice.options[option]))
			{
				data.SetInt32(choice.id, option);
				return SETTINGBYPATH::SET;
			}
		}
		return SETTINGBYPATH::REFUSED;
	}
	return SETTINGBYPATH::UNKNOWN;
}

maxon::Bool SetRenderPassByProperty(cinema::BaseContainer& data, const maxon::String& property, maxon::Bool on)
{
	maxon::Bool found = false;
	for (const RenderPass& pass : PASSES)
	{
		if (IsPath(pass.property, property) || IsPath(pass.property2, property))
		{
			data.SetBool(pass.id, on);
			found = true;
		}
	}
	return found;
}

ExportSettings GetExportSettings(const cinema::BaseContainer& data, maxon::Int32 width, maxon::Int32 height)
{
	ExportSettings settings;
	settings.width = width;
	settings.height = height;
	settings.depthOfField = GetValue(data, CYCLES_DEPTH_OF_FIELD) != 0.0;
	settings.eevee = data.GetInt32(CYCLES_ENGINE, CYCLES_ENGINE_CYCLES) == CYCLES_ENGINE_EEVEE;
	// Redshift's effects: the single switch, and below it one per effect (a scene saved with the single switch only
	// reads each effect's default, on).
	if (GetValue(data, CYCLES_REDSHIFT_EFFECTS) == 0.0)
	{
		settings.redshiftEffects = RedshiftTranslation::None();
	}
	else
	{
		RedshiftTranslation& which = settings.redshiftEffects;
		which.exposure = GetValue(data, CYCLES_REDSHIFT_EXPOSURE) != 0.0;
		which.whitePoint = GetValue(data, CYCLES_REDSHIFT_WHITE_POINT) != 0.0;
		which.vignetting = GetValue(data, CYCLES_REDSHIFT_VIGNETTING) != 0.0;
		which.toneMapping = GetValue(data, CYCLES_REDSHIFT_TONE_MAPPING) != 0.0;
		which.bloom = GetValue(data, CYCLES_REDSHIFT_BLOOM) != 0.0;
		which.streak = GetValue(data, CYCLES_REDSHIFT_STREAK) != 0.0;
		which.flare = GetValue(data, CYCLES_REDSHIFT_FLARE) != 0.0;
		which.colorControls = GetValue(data, CYCLES_REDSHIFT_COLOR_CONTROLS) != 0.0;
	}
	// The Octane Camera tag's Imager (0.4.0); a scene saved before the switch reads its default, on.
	settings.octaneImager = GetValue(data, CYCLES_OCTANE_IMAGER) != 0.0;
	// Its post processing (0.4.0); a scene saved before the switch reads its default, on.
	settings.octanePost = GetValue(data, CYCLES_OCTANE_POST) != 0.0;
	// Cycles 4D's lights and world, its camera and object tags (0.4.0); a scene saved before the switches reads their
	// defaults, on.
	settings.cycles4dLights = GetValue(data, CYCLES_CYCLES4D_LIGHTS) != 0.0;
	settings.cycles4dTags = GetValue(data, CYCLES_CYCLES4D_TAGS) != 0.0;
	settings.lightMultiplier = GetValue(data, CYCLES_LIGHT_MULTIPLIER);
	settings.worldColor = data.FindIndex(CYCLES_WORLD_COLOR) == NOTOK ? RENDER_SETTINGS_WORLD_COLOR : data.GetVector(CYCLES_WORLD_COLOR);
	settings.worldStrength = GetValue(data, CYCLES_WORLD_STRENGTH);
	settings.motionBlur = GetValue(data, CYCLES_MOTION_BLUR) != 0.0;
	settings.shutter = maxon::ClampValue(GetValue(data, CYCLES_MOTION_SHUTTER), 0.0, 2.0);
	// Where the open shutter lies relative to the frame: it starts there, is centred on it, or ends there.
	const maxon::Int32 position = data.FindIndex(CYCLES_MOTION_POSITION) == NOTOK ? maxon::Int32(CYCLES_MOTION_POSITION_CENTER) : data.GetInt32(CYCLES_MOTION_POSITION);
	settings.shutterCentre = position == CYCLES_MOTION_POSITION_START ? settings.shutter * 0.5 : position == CYCLES_MOTION_POSITION_END ? -settings.shutter * 0.5 : 0.0;
	settings.bakeResolution = maxon::ClampValue(maxon::Int32(GetValue(data, CYCLES_BAKE_RESOLUTION)), maxon::Int32(16), maxon::Int32(8192));
	// What a lens simulation's camera answers otherwise than Blender's own (scene/lens_simulation.h).
	settings.lensPasses.depth = data.GetBool(CYCLES_PASS_DEPTH, false);
	settings.lensPasses.vector = data.GetBool(CYCLES_PASS_VECTOR, false);
	settings.lensPasses.transparent = GetValue(data, CYCLES_TRANSPARENT_FILM) != 0.0;
	return settings;
}

} // namespace cyclesrender
