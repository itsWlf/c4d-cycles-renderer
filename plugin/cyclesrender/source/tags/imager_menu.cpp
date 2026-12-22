// SPDX-License-Identifier: Apache-2.0
// The Imager tab's menu of effects and the chooser of a Custom layer (imager_menu.h).

#include "c4d.h"

#include "tcyclescamera.h"

#include "imager_effects.h"
#include "imager_menu.h"

namespace cyclesrender
{

// One entry of "Add Effect".
struct ImagerMenuEntry
{
	const maxon::Char* label;
	const maxon::Char* effect;		///< the effect's name in the table
	maxon::Int32 source;					///< and its source
	const maxon::Char* setting;		///< a menu setting that starts at another option than the table's default, by its identifier; or nullptr
	const maxon::Char* option;		///< that option
};

// The menu's value of an entry is its place here from 1 on: add at the end (before "Custom" the value would move).
static const ImagerMenuEntry MENU_ENTRIES[] =
{
	{ "Color Grading", "Color Grading", IMAGERLAYER_SOURCE_BUILT, nullptr, nullptr },
	{ "Bloom", "Lens Bloom", IMAGERLAYER_SOURCE_BUILT, nullptr, nullptr },
	{ "Glare", "Lens Glare", IMAGERLAYER_SOURCE_BUILT, "Type", "Streaks" },
	{ "Line Art", "Edges", IMAGERLAYER_SOURCE_BUILT, nullptr, nullptr },
	{ "Chromatic Aberration", "Lens Chromatic Aberration", IMAGERLAYER_SOURCE_BUILT, nullptr, nullptr },
	{ "Vignette", "Lens Vignetting", IMAGERLAYER_SOURCE_BUILT, nullptr, nullptr },
	{ "Grain / Noise", "Grain", IMAGERLAYER_SOURCE_BUILT, nullptr, nullptr },
	{ "Distortion", "Distortion", IMAGERLAYER_SOURCE_BUILT, nullptr, nullptr }
};
static const maxon::Int32 MENU_CUSTOM = 9;
static const maxon::Char* const CUSTOM_LABEL = "Custom";

// The chooser's values that are no effect's.
static const maxon::Int32 CHOICE_NONE = 0;
static const maxon::Int32 CHOICE_FILE = 1;

// The menu's entry for an effect of the table, or nullptr.
static const ImagerMenuEntry* EntryOfEffect(const ImagerEffect& effect)
{
	for (const ImagerMenuEntry& entry : MENU_ENTRIES)
	{
		if (entry.source == effect.source && maxon::String(entry.effect) == maxon::String(effect.name))
			return &entry;
	}
	return nullptr;
}

// Whether the menu calls another effect than @p effect by the table's label of it.
static maxon::Bool ClashesWithMenu(const ImagerEffect& effect)
{
	if (effect.source == IMAGERLAYER_SOURCE_FILE || EntryOfEffect(effect))
		return false;
	for (const ImagerMenuEntry& entry : MENU_ENTRIES)
	{
		if (maxon::String(entry.label) == maxon::String(effect.label))
			return true;
	}
	return false;
}

maxon::String ImagerEffectLabel(const ImagerEffect& effect)
{
	if (const ImagerMenuEntry* const entry = EntryOfEffect(effect))
		return maxon::String(entry->label);
	return ClashesWithMenu(effect) ? maxon::String(effect.label) + " (Blender)"_s : maxon::String(effect.label);
}

// The first Blender the table knows: an effect, setting or option that came later says so in its name.
static maxon::Int32 OldestBlender()
{
	maxon::Int32 oldest = maxon::LIMIT<maxon::Int32>::MAX;
	for (const ImagerEffect& effect : GetImagerEffects())
		oldest = maxon::Min(oldest, effect.since);
	return oldest;
}

maxon::String ImagerSinceNote(maxon::Int32 since)
{
	if (since <= OldestBlender())
		return maxon::String();
	return FormatString(" (Blender @.@)", since / 100, since % 100);
}

maxon::String ImagerEffectTitle(const ImagerEffect& effect)
{
	const maxon::String since = ImagerSinceNote(effect.since);
	// The version says that it is Blender's.
	return since.IsEmpty() ? ImagerEffectLabel(effect) : maxon::String(ClashesWithMenu(effect) ? maxon::String(effect.label) : ImagerEffectLabel(effect)) + since;
}

// --- "Add Effect" -----------------------------------------------------------------------------

void FillImagerAddMenu(cinema::BaseContainer& cycle)
{
	cycle.SetString(0, "Choose an Effect..."_s);
	maxon::Int32 value = 1;
	for (const ImagerMenuEntry& entry : MENU_ENTRIES)
	{
		// (An effect the generated table lacks is not offered.)
		if (FindImagerEffect(maxon::String(entry.effect), entry.source))
			cycle.SetString(value, maxon::String(entry.label));
		++value;
	}
	// An empty text under a negative number is a separator.
	cycle.SetString(-1, maxon::String());
	cycle.SetString(MENU_CUSTOM, maxon::String(CUSTOM_LABEL));
}

maxon::Int32 AddFromImagerMenu(cinema::BaseContainer& data, maxon::Int32 choice)
{
	if (choice == MENU_CUSTOM)
		return AddEmptyImagerLayer(data, maxon::String(CUSTOM_LABEL));
	if (choice < 1 || choice > maxon::Int32(SIZEOF(MENU_ENTRIES) / SIZEOF(MENU_ENTRIES[0])))
		return 0;
	const ImagerMenuEntry& entry = MENU_ENTRIES[choice - 1];
	const ImagerEffect* const effect = FindImagerEffect(maxon::String(entry.effect), entry.source);
	if (!effect)
		return 0;
	const maxon::Int32 layer = AddImagerLayer(data, *effect, maxon::String(entry.label));
	if (layer == 0 || !entry.setting)
		return layer;
	for (maxon::Int32 i = 0; i < effect->settingCount; ++i)
	{
		const ImagerSetting& setting = effect->settings[i];
		if (maxon::String(setting.identifier) != maxon::String(entry.setting))
			continue;
		for (maxon::Int32 option = 0; option < GetImagerOptionCount(setting); ++option)
		{
			if (GetImagerOption(setting, option) == maxon::String(entry.option))
				data.SetInt32(ImagerLayerId(layer, setting.number), GetImagerOptionValue(setting, option));
		}
	}
	return layer;
}

// --- the chooser of a Custom layer ------------------------------------------------------------

// The effects the chooser offers, in the table's order: Blender's own (@p built false), then the plugin's.
static maxon::Bool IsOffered(const ImagerEffect& effect, maxon::Bool built)
{
	return (effect.source == IMAGERLAYER_SOURCE_BUILT) == built && !EntryOfEffect(effect);
}

maxon::Bool HasImagerChooser(const cinema::BaseContainer& data, maxon::Int32 layer)
{
	if (data.GetInt32(ImagerLayerId(layer, IMAGERLAYER_SOURCE), IMAGERLAYER_SOURCE_BLENDER) == IMAGERLAYER_SOURCE_FILE ||
		data.GetString(ImagerLayerId(layer, IMAGERLAYER_EFFECT)).IsEmpty())
		return true;
	const ImagerEffect* const effect = GetImagerLayerEffect(data, layer);
	return effect && !EntryOfEffect(*effect);
}

void FillImagerChooser(cinema::BaseContainer& cycle)
{
	cycle.SetString(CHOICE_NONE, "Choose..."_s);
	cycle.SetString(CHOICE_FILE, "From a Blender File"_s);
	maxon::Int32 separator = -1;
	for (const maxon::Bool built : { false, true })
	{
		cycle.SetString(separator--, maxon::String());
		for (const ImagerEffect& effect : GetImagerEffects())
		{
			if (IsOffered(effect, built))
				cycle.SetString(ImagerNameValue(effect.name), ImagerEffectTitle(effect));
		}
	}
}

maxon::Int32 GetImagerChoice(const cinema::BaseContainer& data, maxon::Int32 layer)
{
	if (data.GetInt32(ImagerLayerId(layer, IMAGERLAYER_SOURCE), IMAGERLAYER_SOURCE_BLENDER) == IMAGERLAYER_SOURCE_FILE)
		return CHOICE_FILE;
	const ImagerEffect* const effect = GetImagerLayerEffect(data, layer);
	return effect ? ImagerNameValue(effect->name) : CHOICE_NONE;
}

maxon::String ImagerNameAfter(const cinema::BaseContainer& data, maxon::Int32 layer, const maxon::String& name)
{
	const maxon::String stored = data.GetString(ImagerLayerId(layer, IMAGERLAYER_NAME));
	const maxon::String effectName = data.GetString(ImagerLayerId(layer, IMAGERLAYER_EFFECT));
	const ImagerEffect* const effect = GetImagerLayerEffect(data, layer);
	const maxon::Bool given = !stored.IsEmpty() && stored != maxon::String(CUSTOM_LABEL) && stored != effectName &&
		!(effect && (stored == maxon::String(effect->label) || stored == ImagerEffectLabel(*effect)));
	return given ? stored : name;
}

maxon::Int32 SetImagerChoice(cinema::BaseContainer& data, maxon::Int32 layer, maxon::Int32 choice)
{
	if (choice == CHOICE_NONE || choice == GetImagerChoice(data, layer))
		return 0;
	if (choice == CHOICE_FILE)
		return ChangeImagerLayerEffect(data, layer, nullptr, IMAGERLAYER_SOURCE_FILE, ImagerNameAfter(data, layer, maxon::String(CUSTOM_LABEL)));
	for (const ImagerEffect& effect : GetImagerEffects())
	{
		if (!EntryOfEffect(effect) && ImagerNameValue(effect.name) == choice)
			return ChangeImagerLayerEffect(data, layer, &effect, effect.source, ImagerNameAfter(data, layer, ImagerEffectLabel(effect)));
	}
	return 0;
}

} // namespace cyclesrender
