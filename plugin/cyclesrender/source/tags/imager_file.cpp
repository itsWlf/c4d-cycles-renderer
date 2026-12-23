// SPDX-License-Identifier: Apache-2.0
// The files the Imager's layers read (imager_file.h). Reading order: files on disk, what a layer keeps of its .blend file, a
// group as an effect, the menu and the status line, asking a Blender.

#include "c4d.h"

#include "tcyclescamera.h"

#include "../scene/document_colors.h"
#include "../scene/proxy_export.h"
#include "../session/bridge_client.h"
#include "../session/json.h"
#include "../session/json_writer.h"
#include "imager_effects.h"
#include "imager_file.h"
#include "imager_menu.h"

namespace cyclesrender
{

maxon::Bool FindImagerFile(const cinema::BaseDocument* doc, const cinema::Filename& named, cinema::Filename& found)
{
	if (!named.IsPopulated())
		return false;
	return cinema::GenerateTexturePath(doc ? doc->GetDocumentPath() : cinema::Filename(), named, cinema::Filename(), &found) && found.IsPopulated();
}

// The setting @p identifier of @p effect, or nullptr.
static const ImagerSetting* SettingOf(const ImagerEffect& effect, const maxon::Char* identifier)
{
	for (maxon::Int32 i = 0; i < effect.settingCount; ++i)
	{
		if (maxon::String(effect.settings[i].identifier) == maxon::String(identifier))
			return &effect.settings[i];
	}
	return nullptr;
}

// Blender's name of the option chosen in the menu @p identifier of a layer; empty when the effect has no such menu.
static maxon::String ChosenOption(const cinema::BaseContainer& data, maxon::Int32 layer, const ImagerEffect& effect, const maxon::Char* identifier)
{
	const ImagerSetting* const menu = SettingOf(effect, identifier);
	if (!menu)
		return maxon::String();
	const maxon::Int32 chosen = FindImagerOption(*menu, data.GetInt32(ImagerLayerId(layer, menu->number), GetImagerOptionValue(*menu, menu->defaultOption)));
	return GetImagerOption(*menu, chosen == NOTOK ? menu->defaultOption : chosen);
}

// "Distortion": the noise's settings with the noise only, of them those its type has an input for (scene/imager_built.cpp,
// BuildNoiseOffset).
static maxon::Bool IsDistortionSettingUsed(const maxon::String& identifier, maxon::Bool ofNoise, const maxon::String& source, const maxon::String& noise)
{
	if (identifier == "Image"_s || identifier == "Flip Vertical"_s)
		return source != "Noise"_s;
	if (identifier == "Amount"_s)
		return source != "UV Map"_s;
	if (!ofNoise)
		return true;
	if (source != "Noise"_s)
		return false;
	if (identifier == "Detail"_s || identifier == "Roughness"_s)
		return noise != "Magic"_s && noise != "Gabor"_s;
	return true;
}

// "Lens Glare": what Blender's Glare node reads for each of its types (measured in 5.3.1: any other setting leaves the picture
// as it is to the bit; docs/reference/blender.md, "Lens Glare"), and the Size of streaks and a star, which the plugin gives them
// (scene/imager_built.cpp, GetStreakPasses). Ghosts have none: their places and sizes are fixed in Blender's node.
static maxon::Bool IsGlareSettingUsed(const maxon::String& identifier, const maxon::String& type)
{
	if (identifier == "Size"_s)
		return type != "Ghosts"_s;
	if (identifier == "Streaks"_s || identifier == "Streaks Angle"_s)
		return type == "Streaks"_s;
	if (identifier == "Iterations"_s)
		return type == "Streaks"_s || type == "Ghosts"_s || type == "Simple Star"_s;
	if (identifier == "Fade"_s)
		return type == "Streaks"_s || type == "Simple Star"_s;
	if (identifier == "Color Modulation"_s)
		return type == "Streaks"_s || type == "Ghosts"_s;
	if (identifier == "Diagonal"_s)
		return type == "Simple Star"_s;
	if (identifier == "Linear"_s)
		return type == "Bloom"_s;
	return true;
}

maxon::Bool IsImagerSettingUsed(const cinema::BaseContainer& data, maxon::Int32 layer, maxon::Int32 field)
{
	const ImagerEffect* const effect = field >= IMAGERLAYER_SETTINGS ? GetImagerLayerEffect(data, layer) : nullptr;
	if (!effect || effect->source != IMAGERLAYER_SOURCE_BUILT)
		return true;
	const maxon::String name(effect->name);
	const maxon::Bool distortion = name == "Distortion"_s;
	if (!distortion && name != "Lens Glare"_s)
		return true;
	for (maxon::Int32 i = 0; i < effect->settingCount; ++i)
	{
		const ImagerSetting& setting = effect->settings[i];
		if (setting.number != field)
			continue;
		const maxon::String identifier(setting.identifier);
		if (!distortion)
			return IsGlareSettingUsed(identifier, ChosenOption(data, layer, *effect, "Type"));
		return IsDistortionSettingUsed(identifier, maxon::String(setting.panel) == "Noise"_s, ChosenOption(data, layer, *effect, "Source"),
			ChosenOption(data, layer, *effect, "Noise Type"));
	}
	return true;
}

maxon::Result<void> GetImagerFileFields(const cinema::BaseContainer& data, maxon::Int32 layer, maxon::BaseArray<maxon::Int32>& fields)
{
	iferr_scope;
	fields.Reset();
	if (IsImagerFileLayer(data, layer))
	{
		fields.Append(maxon::Int32(IMAGERLAYER_FILE)) iferr_return;
		return maxon::OK;
	}
	const ImagerEffect* const effect = GetImagerLayerEffect(data, layer);
	for (maxon::Int32 i = 0; effect && i < effect->settingCount; ++i)
	{
		const ImagerSetting& setting = effect->settings[i];
		if (setting.kind == 'p' && IsImagerSettingUsed(data, layer, setting.number))
		{
			fields.Append(setting.number) iferr_return;
		}
	}
	return maxon::OK;
}

// --- what a layer keeps of its .blend file ------------------------------------------------------------

// Keys of IMAGERLAYER_INFO and of the containers in it. Stored in scene files: never renumber.
enum
{
	INFO_FILE = 1,				// the file it was read from, absolute
	INFO_STAMP = 2,				// its date then (ProxyFileStamp)
	INFO_BLENDER = 3,			// the Blender that read it
	INFO_GROUPS = 4,			// a container: the file's compositor groups under 0, 1, 2, ...

	GROUP_NAME = 1,
	GROUP_HELP = 2,
	GROUP_REASON = 3,			// why it cannot be used, or empty
	GROUP_IMAGE_IN = 4,
	GROUP_IMAGE_OUT = 5,
	GROUP_INPUTS = 6,			// a container: its inputs under 0, 1, 2, ...

	INPUT_IDENTIFIER = 1,
	INPUT_NAME = 2,
	INPUT_KIND = 3,				// ImagerSetting::kind, as a number
	INPUT_SUBTYPE = 4,		// ImagerSetting::subtype
	INPUT_DEFAULT = 5,		// a vector; a colour in linear Rec.709
	INPUT_OPTION = 6,			// a menu's default, by name
	INPUT_COUNT = 7,
	INPUT_MINIMUM = 8,
	INPUT_MAXIMUM = 9,
	INPUT_PANEL = 10,
	INPUT_OPTIONS = 11,		// a menu's options, separated by line feeds
	INPUT_HELP = 12
};

// Beyond this a limit is none; the widest range a number is shown as a slider over (tools/make_effects.py, NO_LIMIT, SLIDER_SPAN).
static const maxon::Float64 NO_LIMIT = 1.0e30;
static const maxon::Float64 SLIDER_SPAN = 100.0;
static const maxon::Float64 ONE_DEGREE = 0.017453292519943295;

// How long a Blender may take to say what the file offers, in seconds: Cinema 4D's main thread waits (as for a Cycles Proxy).
static const maxon::Float64 FILE_PATIENCE = 180.0;

maxon::Bool IsImagerFileLayer(const cinema::BaseContainer& data, maxon::Int32 layer)
{
	return data.GetInt32(ImagerLayerId(layer, IMAGERLAYER_SOURCE), IMAGERLAYER_SOURCE_BLENDER) == IMAGERLAYER_SOURCE_FILE;
}

maxon::Int32 ImagerSettingNumber(const maxon::String& identifier)
{
	const maxon::String socket = "Socket_"_s;
	const maxon::Int length = identifier.GetLength();
	if (identifier.StartsWith(socket) && length > socket.GetLength() && length <= socket.GetLength() + 6)
	{
		maxon::Int32 number = 0;
		maxon::Bool digits = true;
		for (maxon::Int i = socket.GetLength(); i < length; ++i)
		{
			const maxon::Int32 digit = maxon::Int32(identifier[i]) - '0';
			digits = digits && digit >= 0 && digit <= 9;
			number = number * 10 + digit;
		}
		if (digits && number < 9000)
			return IMAGERLAYER_SETTINGS + number;
	}
	// FNV-1a over the bytes of the name.
	maxon::UInt32 hash = 2166136261u;
	iferr (const maxon::BaseArray<maxon::Char> bytes = identifier.GetCString())
		return NOTOK;
	for (const maxon::Char byte : bytes)
	{
		if (byte)
			hash = (hash ^ maxon::UChar(byte)) * 16777619u;
	}
	return 10000 + maxon::Int32(hash % 50000u);
}

// The number of a name in a menu (ImagerNameValue).
static maxon::Int32 NameValueOf(const maxon::String& name)
{
	iferr (maxon::BaseArray<maxon::Char> bytes = name.GetCString())
		return 0;
	iferr (bytes.Append(maxon::Char(0)))
		return 0;
	return ImagerNameValue(bytes.GetFirst());
}

static const cinema::BaseContainer* GroupsOf(const cinema::BaseContainer& data, maxon::Int32 layer)
{
	const cinema::BaseContainer* const info = data.GetContainerInstance(ImagerLayerId(layer, IMAGERLAYER_INFO));
	return info ? info->GetContainerInstance(INFO_GROUPS) : nullptr;
}

// The usable group @p name among @p groups, or nullptr.
static const cinema::BaseContainer* GroupNamed(const cinema::BaseContainer* groups, const maxon::String& name)
{
	for (maxon::Int32 i = 0; groups; ++i)
	{
		const cinema::BaseContainer* const group = groups->GetContainerInstance(i);
		if (!group)
			break;
		const maxon::String found = group->GetString(GROUP_NAME);
		if (found == name && group->GetString(GROUP_REASON).IsEmpty())
			return group;
	}
	return nullptr;
}

// --- a group as an effect -----------------------------------------------------------------------------

maxon::Result<const maxon::Char*> ImagerFileEffect::Keep(const maxon::String& text)
{
	iferr_scope;
	maxon::BaseArray<maxon::Char> bytes = text.GetCString() iferr_return;
	bytes.Append(maxon::Char(0)) iferr_return;
	// (The array of arrays may move its entries; the bytes an entry holds stay where they are.)
	_texts.Append(std::move(bytes)) iferr_return;
	return static_cast<const maxon::Char*>(_texts[_texts.GetCount() - 1].GetFirst());
}

maxon::Result<ImagerFileEffectRef> ImagerFileEffect::Read(const cinema::BaseContainer& data, maxon::Int32 layer, const maxon::String& name,
	const cinema::BaseDocument* doc)
{
	iferr_scope;
	const cinema::BaseContainer* const group = GroupNamed(GroupsOf(data, layer), name);
	if (!group || name.IsEmpty())
		return ImagerFileEffectRef();
	ImagerFileEffectRef made = NewObj(ImagerFileEffect) iferr_return;
	ImagerFileEffect& self = *made;
	ImagerEffect& effect = self.effect;
	effect.name = self.Keep(name) iferr_return;
	effect.label = effect.name;
	effect.source = IMAGERLAYER_SOURCE_FILE;
	effect.help = self.Keep(group->GetString(GROUP_HELP)) iferr_return;
	effect.catalog = "";
	effect.imageIn = self.Keep(group->GetString(GROUP_IMAGE_IN)) iferr_return;
	effect.imageOut = self.Keep(group->GetString(GROUP_IMAGE_OUT)) iferr_return;
	effect.since = 0;		// what the file holds the Blender in use shows, or names

	const DocumentColors colors(doc);
	const cinema::BaseContainer* const inputs = group->GetContainerInstance(GROUP_INPUTS);
	for (maxon::Int32 i = 0; inputs; ++i)
	{
		const cinema::BaseContainer* const input = inputs->GetContainerInstance(i);
		if (!input)
			break;
		ImagerSetting setting;
		const maxon::String identifier = input->GetString(INPUT_IDENTIFIER);
		setting.identifier = self.Keep(identifier) iferr_return;
		setting.number = ImagerSettingNumber(identifier);
		maxon::Bool taken = setting.number == NOTOK;
		for (const ImagerSetting& other : self._settings)
			taken = taken || other.number == setting.number;
		if (taken)
			continue;
		setting.label = self.Keep(input->GetString(INPUT_NAME)) iferr_return;
		setting.kind = maxon::Char(input->GetInt32(INPUT_KIND));
		setting.subtype = maxon::Char(input->GetInt32(INPUT_SUBTYPE));
		cinema::Vector value = input->GetVector(INPUT_DEFAULT);
		if (setting.kind == 'c')
			value = colors.Uninput(colors.FromRec709(value));
		setting.value[0] = value.x;
		setting.value[1] = value.y;
		setting.value[2] = value.z;
		setting.value[3] = 1.0;
		setting.count = input->GetInt32(INPUT_COUNT);
		setting.minimum = input->GetFloat(INPUT_MINIMUM);
		setting.maximum = input->GetFloat(INPUT_MAXIMUM);
		// The step and the slider as tools/make_effects.py's number_plan() gives them to Blender's own effects.
		const maxon::Bool bounded = setting.minimum > -NO_LIMIT && setting.maximum < NO_LIMIT;
		const maxon::Bool slider = bounded && setting.kind != 'v' && (setting.subtype == 'F' || setting.maximum - setting.minimum <= SLIDER_SPAN);
		setting.step = setting.kind == 'i' ? 1.0 : (setting.subtype == 'A' ? ONE_DEGREE : (setting.subtype == 'F' ? 0.01 : 0.1));
		setting.sliderMinimum = slider ? setting.minimum : 0.0;
		setting.sliderMaximum = slider ? setting.maximum : 0.0;
		setting.panel = self.Keep(input->GetString(INPUT_PANEL)) iferr_return;
		setting.options = self.Keep(input->GetString(INPUT_OPTIONS)) iferr_return;
		setting.optionSince = "";
		setting.defaultOption = 0;
		setting.help = self.Keep(input->GetString(INPUT_HELP)) iferr_return;
		setting.since = 0;
		const maxon::String chosen = input->GetString(INPUT_OPTION);
		for (maxon::Int32 option = 0; setting.kind == 'm' && option < GetImagerOptionCount(setting); ++option)
		{
			if (GetImagerOption(setting, option) == chosen)
				setting.defaultOption = option;
		}
		self._settings.Append(setting) iferr_return;
	}
	effect.settings = self._settings.GetFirst();
	effect.settingCount = maxon::Int32(self._settings.GetCount());
	return made;
}

// --- the menu and the status line ---------------------------------------------------------------------

void FillImagerGroups(const cinema::BaseContainer& data, maxon::Int32 layer, cinema::BaseContainer& cycle)
{
	cycle.SetString(0, "Choose..."_s);
	const cinema::BaseContainer* const groups = GroupsOf(data, layer);
	for (maxon::Int32 i = 0; groups; ++i)
	{
		const cinema::BaseContainer* const group = groups->GetContainerInstance(i);
		if (!group)
			break;
		const maxon::String name = group->GetString(GROUP_NAME);
		if (group->GetString(GROUP_REASON).IsEmpty())
			cycle.SetString(NameValueOf(name), name);
	}
	const maxon::String chosen = data.GetString(ImagerLayerId(layer, IMAGERLAYER_EFFECT));
	if (chosen.IsPopulated() && !GroupNamed(groups, chosen))
		cycle.SetString(NameValueOf(chosen), chosen + " (not in the file)"_s);
}

maxon::Int32 GetImagerGroup(const cinema::BaseContainer& data, maxon::Int32 layer)
{
	const maxon::String chosen = data.GetString(ImagerLayerId(layer, IMAGERLAYER_EFFECT));
	return chosen.IsEmpty() ? 0 : NameValueOf(chosen);
}

maxon::Int32 SetImagerGroup(cinema::BaseList2D* tag, maxon::Int32 layer, maxon::Int32 choice)
{
	cinema::BaseContainer& data = tag->GetDataInstanceRef();
	if (choice == 0 || !IsImagerFileLayer(data, layer) || choice == GetImagerGroup(data, layer))
		return 0;
	const cinema::BaseContainer* const groups = GroupsOf(data, layer);
	for (maxon::Int32 i = 0; groups; ++i)
	{
		const cinema::BaseContainer* const group = groups->GetContainerInstance(i);
		if (!group)
			break;
		const maxon::String name = group->GetString(GROUP_NAME);
		if (NameValueOf(name) != choice || !group->GetString(GROUP_REASON).IsEmpty())
			continue;
		iferr (const ImagerFileEffectRef made = ImagerFileEffect::Read(data, layer, name, tag->GetDocument()))
			return 0;
		return made ? ChangeImagerLayerEffect(data, layer, &made->effect, IMAGERLAYER_SOURCE_FILE, ImagerNameAfter(data, layer, name)) : 0;
	}
	return 0;
}

maxon::String DescribeImagerFile(const cinema::BaseList2D* tag, maxon::Int32 layer)
{
	const cinema::BaseContainer& data = tag->GetDataInstanceRef();
	const cinema::Filename named = data.GetFilename(ImagerLayerId(layer, IMAGERLAYER_FILE));
	if (!named.IsPopulated())
		return "No file chosen."_s;
	cinema::Filename found;
	if (!FindImagerFile(tag->GetDocument(), named, found))
		return "The file was not found."_s;
	const cinema::BaseContainer* const info = data.GetContainerInstance(ImagerLayerId(layer, IMAGERLAYER_INFO));
	if (!info)
		return "Not read yet: press Read File."_s;
	// The same file in another folder (a project saved with its assets) is still the one that was read.
	const maxon::String read = info->GetString(INFO_FILE);
	if (maxon::String(cinema::Filename(read).GetFileString()).ToLower() != maxon::String(found.GetFileString()).ToLower())
		return "Read from another file: press Read File."_s;
	const maxon::String stamp = info->GetString(INFO_STAMP);
	if (ProxyFileStamp(found) != stamp)
		return "The file changed since it was read: press Read File."_s;
	maxon::Int count = 0;
	maxon::String others;
	const cinema::BaseContainer* const groups = info->GetContainerInstance(INFO_GROUPS);
	for (maxon::Int32 i = 0; groups; ++i)
	{
		const cinema::BaseContainer* const group = groups->GetContainerInstance(i);
		if (!group)
			break;
		if (group->GetString(GROUP_REASON).IsEmpty())
			++count;
		else
			others += (others.IsEmpty() ? ""_s : ", "_s) + maxon::String(group->GetString(GROUP_NAME));
	}
	const maxon::String text = FormatString("Read: @ group(s) to use, by Blender @.", count, maxon::String(info->GetString(INFO_BLENDER)));
	return others.IsEmpty() ? text : text + FormatString(" Not usable: @.", others);
}

// --- asking a Blender ---------------------------------------------------------------------------------

// A JSON number or switch, whichever type the parser gave it.
static maxon::Float64 NumberOf(const maxon::Data& data)
{
	const maxon::Result<maxon::Float64> asFloat = data.Get<maxon::Float64>();
	if (asFloat == maxon::OK)
		return asFloat.GetValue();
	const maxon::Result<maxon::Int64> asInt64 = data.Get<maxon::Int64>();
	if (asInt64 == maxon::OK)
		return maxon::Float64(asInt64.GetValue());
	const maxon::Result<maxon::Int32> asInt32 = data.Get<maxon::Int32>();
	if (asInt32 == maxon::OK)
		return maxon::Float64(asInt32.GetValue());
	const maxon::Result<maxon::Bool> asBool = data.Get<maxon::Bool>();
	return asBool == maxon::OK && asBool.GetValue() ? 1.0 : 0.0;
}

// The kind of setting a socket of Blender's is, or 0: a type may be a variant (NodeSocketFloatFactor, NodeSocketVector2D).
static maxon::Char KindOf(const maxon::String& socket)
{
	if (socket.StartsWith("NodeSocketFloat"_s))
		return 'f';
	if (socket.StartsWith("NodeSocketInt"_s))
		return 'i';
	if (socket.StartsWith("NodeSocketBool"_s))
		return 'b';
	if (socket.StartsWith("NodeSocketColor"_s))
		return 'c';
	if (socket.StartsWith("NodeSocketVector"_s))
		return 'v';
	return socket.StartsWith("NodeSocketMenu"_s) ? 'm' : maxon::Char(0);
}

// One input of a group, as the bridge describes it, into @p stored. False for one the plugin has no setting for.
static maxon::Result<maxon::Bool> StoreInput(const maxon::DataDictionary& input, cinema::BaseContainer& stored)
{
	iferr_scope;
	const maxon::String socket = GetJsonString(input, "kind"_s);
	const maxon::Char kind = KindOf(socket);
	if (!kind)
		return false;
	cinema::Vector value;
	maxon::Int32 count = 0;
	if (kind == 'c' || kind == 'v')
	{
		maxon::BaseArray<maxon::Data> numbers;
		input.GetCopy("default"_s, numbers) iferr_return;
		count = maxon::Int32(numbers.GetCount());
		value = cinema::Vector(count > 0 ? NumberOf(numbers[0]) : 0.0, count > 1 ? NumberOf(numbers[1]) : 0.0, count > 2 ? NumberOf(numbers[2]) : 0.0);
	}
	else if (kind == 'b')
	{
		value.x = GetJsonBool(input, "default"_s, false) ? 1.0 : 0.0;
	}
	else if (kind == 'm')
	{
		stored.SetString(INPUT_OPTION, GetJsonString(input, "default"_s));
		maxon::String options;
		for (const maxon::String& option : GetJsonStrings(input, "options"_s))
			options += (options.IsEmpty() ? ""_s : "\n"_s) + option;
		stored.SetString(INPUT_OPTIONS, options);
	}
	else
	{
		value.x = GetJsonFloat(input, "default"_s, 0.0);
	}
	const maxon::String declared = GetJsonString(input, "subtype"_s);
	maxon::Char subtype = 'N';
	if (declared == "FACTOR"_s || declared == "PERCENTAGE"_s || socket.Find("Factor"_s, nullptr))
		subtype = 'F';
	else if (declared == "ANGLE"_s || declared == "EULER"_s || socket.Find("Angle"_s, nullptr) || socket.Find("Euler"_s, nullptr))
		subtype = 'A';
	// No limit is null, or Blender's largest float; the largest whole number is none either.
	maxon::Float64 low = GetJsonFloat(input, "min"_s, -NO_LIMIT);
	maxon::Float64 high = GetJsonFloat(input, "max"_s, NO_LIMIT);
	if (low <= -NO_LIMIT || (kind == 'i' && low <= -2147483000.0))
		low = -NO_LIMIT;
	if (high >= NO_LIMIT || (kind == 'i' && high >= 2147483000.0))
		high = NO_LIMIT;
	stored.SetString(INPUT_IDENTIFIER, GetJsonString(input, "identifier"_s));
	stored.SetString(INPUT_NAME, GetJsonString(input, "name"_s));
	stored.SetInt32(INPUT_KIND, kind);
	stored.SetInt32(INPUT_SUBTYPE, subtype);
	stored.SetVector(INPUT_DEFAULT, value);
	stored.SetInt32(INPUT_COUNT, count);
	stored.SetFloat(INPUT_MINIMUM, low);
	stored.SetFloat(INPUT_MAXIMUM, high);
	stored.SetString(INPUT_PANEL, GetJsonString(input, "panel"_s));
	stored.SetString(INPUT_HELP, GetJsonString(input, "description"_s));
	return true;
}

// The groups of the reply, for INFO_GROUPS. What cannot be used is named in the console, with @p file.
static maxon::Result<cinema::BaseContainer> StoreGroups(const maxon::DataDictionary& reply, const maxon::String& file)
{
	iferr_scope;
	cinema::BaseContainer stored;
	maxon::BaseArray<maxon::Data> groups;
	reply.GetCopy("groups"_s, groups) iferr_return;
	maxon::Int32 count = 0;
	for (const maxon::Data& entry : groups)
	{
		const maxon::Result<maxon::DataDictionary> asGroup = entry.Get<maxon::DataDictionary>();
		if (asGroup == maxon::FAILED)
			continue;
		const maxon::DataDictionary& group = asGroup.GetValue();
		const maxon::String name = GetJsonString(group, "name"_s);
		cinema::BaseContainer one;
		one.SetString(GROUP_NAME, name);
		one.SetString(GROUP_HELP, GetJsonString(group, "description"_s));
		one.SetString(GROUP_IMAGE_IN, GetJsonString(group, "image_in"_s));
		one.SetString(GROUP_IMAGE_OUT, GetJsonString(group, "image_out"_s));
		if (!GetJsonBool(group, "usable"_s, false))
		{
			const maxon::String reason = GetJsonString(group, "reason"_s);
			one.SetString(GROUP_REASON, reason.IsEmpty() ? "cannot be used"_s : reason);
			ApplicationOutput("Cycles Render: the node group \"@\" of @ @.", name, file, reason);
			stored.SetContainer(count++, one);
			continue;
		}
		maxon::String leftOut;
		for (const maxon::String& input : GetJsonStrings(group, "left_out"_s))
			leftOut += (leftOut.IsEmpty() ? "\""_s : ", \""_s) + input + "\""_s;
		cinema::BaseContainer settings;
		maxon::Int32 settingCount = 0;
		maxon::BaseArray<maxon::Data> inputs;
		group.GetCopy("inputs"_s, inputs) iferr_return;
		for (const maxon::Data& data : inputs)
		{
			const maxon::Result<maxon::DataDictionary> input = data.Get<maxon::DataDictionary>();
			if (input == maxon::FAILED)
				continue;
			cinema::BaseContainer setting;
			const maxon::Bool shown = StoreInput(input.GetValue(), setting) iferr_return;
			if (shown)
				settings.SetContainer(settingCount++, setting);
			else
				leftOut += (leftOut.IsEmpty() ? "\""_s : ", \""_s) + GetJsonString(input.GetValue(), "name"_s) + "\""_s;
		}
		one.SetContainer(GROUP_INPUTS, settings);
		stored.SetContainer(count++, one);
		if (leftOut.IsPopulated())
			ApplicationOutput("Cycles Render: the node group \"@\" of @ has inputs a layer cannot set, which keep the group's own values: @.", name, file, leftOut);
	}
	return stored;
}

// The setting of @p before that is the same input as @p setting: identifier, name and kind.
static maxon::Bool HadSetting(const ImagerEffect* before, const ImagerSetting& setting)
{
	for (maxon::Int32 i = 0; before && i < before->settingCount; ++i)
	{
		const ImagerSetting& old = before->settings[i];
		if (old.number == setting.number && old.kind == setting.kind && maxon::String(old.identifier) == maxon::String(setting.identifier) &&
			maxon::String(old.label) == maxon::String(setting.label))
			return true;
	}
	return false;
}

maxon::Result<maxon::String> ReadImagerFile(cinema::BaseList2D* tag, maxon::Int32 layer)
{
	iferr_scope;
	cinema::BaseDocument* const doc = tag->GetDocument();
	cinema::BaseContainer& data = tag->GetDataInstanceRef();
	const cinema::Filename named = data.GetFilename(ImagerLayerId(layer, IMAGERLAYER_FILE));
	cinema::Filename found;
	if (!FindImagerFile(doc, named, found))
		return maxon::IllegalArgumentError(MAXON_SOURCE_LOCATION, named.IsPopulated() ? FormatString("the Blender file \"@\" was not found.", named.GetString()) :
			"no Blender file is chosen."_s);
	const maxon::String path = found.GetString();
	const maxon::String stamp = ProxyFileStamp(found);

	// A Blender of its own for the question, as for a Cycles Proxy's file.
	BridgeClient client;
	client.Open(BRIDGEMODE::FINAL) iferr_return;
	JsonWriter request;
	request.BeginObject();
	request.String("op", "blend_effects"_s);
	request.String("path", path);
	const maxon::Result<BridgeMessage> answer = client.Request(request, BlobViews(), nullptr, false, FILE_PATIENCE);
	const maxon::String blender = client.GetBlenderVersionText();
	client.Shutdown() iferr_ignore("Blender is ended with the client either way.");
	if (answer == maxon::FAILED)
		return answer.GetError();
	const cinema::BaseContainer groups = StoreGroups(answer.GetValue().header, path) iferr_return;

	const maxon::String chosen = data.GetString(ImagerLayerId(layer, IMAGERLAYER_EFFECT));
	const ImagerFileEffectRef before = ImagerFileEffect::Read(data, layer, chosen, doc) iferr_return;
	cinema::BaseContainer info;
	info.SetString(INFO_FILE, path);
	info.SetString(INFO_STAMP, stamp);
	info.SetString(INFO_BLENDER, blender);
	info.SetContainer(INFO_GROUPS, groups);
	if (doc)
	{
		doc->StartUndo();
		doc->AddUndo(cinema::UNDOTYPE::CHANGE_SMALL, tag);
	}
	data.SetContainer(ImagerLayerId(layer, IMAGERLAYER_INFO), info);
	const maxon::Result<ImagerFileEffectRef> after = ImagerFileEffect::Read(data, layer, chosen, doc);
	if (after == maxon::OK && after.GetValue())
	{
		const ImagerEffect& effect = after.GetValue()->effect;
		for (maxon::Int32 i = 0; i < effect.settingCount; ++i)
		{
			const ImagerSetting& setting = effect.settings[i];
			const maxon::Int32 id = ImagerLayerId(layer, setting.number);
			if (data.FindIndex(id) == NOTOK || (before && !HadSetting(&before->effect, setting)))
				data.SetData(id, GetImagerDefault(setting));
		}
	}
	if (doc)
		doc->EndUndo();
	return DescribeImagerFile(tag, layer);
}

} // namespace cyclesrender
