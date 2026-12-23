// SPDX-License-Identifier: Apache-2.0
// The Imager tab of the Cycles Camera tag (imager_tab.h). Reading order: which list is shown, the item
// tree's data (2027), the description (the menus, a layer's settings), then what is greyed out, then what
// the user does: the changes to a layer that every list shares, the menu and the buttons, the plugin's
// own list, the item tree.

#include "c4d.h"
#include "maxon/configuration.h"

#include "tcyclescamera.h"

#include "../ids.h"
#include "../nodespace/path_commands.h"
#include "../sdk_compat.h"
#include "imager_commands.h"
#include "imager_effects.h"
#include "imager_file.h"
#include "imager_list.h"
#include "imager_menu.h"
#include "imager_tab.h"

#if CYCLESRENDER_ITEM_TREE
#include "customgui_itemtree.h"
#include "customgui_itemtree_utils.h"
#include "customgui_listview.h"
#endif

// The plugin's own list of layers also where sdk_compat.h (OWN_LAYER_LIST) says Cinema 4D's, to compare the two:
//   g_cyclesRenderImagerWidget=true
MAXON_CONFIGURATION_BOOL(g_cyclesRenderImagerWidget, false, maxon::CONFIGURATION_CATEGORY::DEVELOPMENT,
	"Cycles Render: the Imager tab shows its layers in the plugin's own list also in Cinema 4D 2027.");

namespace cyclesrender
{

// What shows the layers. Whatever it is, the parameters of all three answer scripts, and the layers, the
// selection and the undo steps go through the same functions ("the changes", below).
enum class IMAGERLIST
{
	MENU = 0,				///< the menu "Layer" and the buttons
	ITEM_TREE = 1,	///< Cinema 4D's item tree
	WIDGET = 2			///< the plugin's own list (imager_list.h)
} MAXON_ENUM_LIST(IMAGERLIST);

static IMAGERLIST ShownList()
{
	if (IsImagerListRegistered() && (OWN_LAYER_LIST || g_cyclesRenderImagerWidget))
		return IMAGERLIST::WIDGET;
#if CYCLESRENDER_ITEM_TREE
	return IMAGERLIST::ITEM_TREE;
#else
	return IMAGERLIST::MENU;
#endif
}

// Blender's limits beyond this are none (tools/make_effects.py, NO_LIMIT).
static const maxon::Float64 NO_LIMIT = 1.0e29;

static cinema::DescID ParameterId(maxon::Int32 id, maxon::Int32 type)
{
	return CreateDescID(cinema::DescLevel(id, type, 0));
}

void InitImagerTab(cinema::BaseContainer& data)
{
	data.SetBool(CYCLESCAMERA_IMAGER_ENABLE, true);
	data.SetContainer(CYCLESCAMERA_IMAGER_LAYERS, cinema::BaseContainer());
	data.SetInt32(CYCLESCAMERA_IMAGER_SELECTED, 0);
	data.SetInt32(CYCLESCAMERA_IMAGER_ADD, 0);
	data.SetInt32(CYCLESCAMERA_IMAGER_NEXT, 1);
}

#if CYCLESRENDER_ITEM_TREE

// The list's column beside the name: a layer's opacity as a slider, 0 to 1, shown in percent. (A
// layer's switch is the list's own checkbox, in front of the name.)
static const maxon::Int32 OPACITY_COLUMN = ITEMTREE_USER_COL;

// What a list entry of a layer is: no link to an object, dropped before or after another.
static const maxon::UInt32 ENTRY_FLAGS = ITEMTREE_FLAG_NOLINK | ITEMTREE_FLAG_INSERT_BEFORE | ITEMTREE_FLAG_INSERT_AFTER;

// The list the Attribute Manager shows, kept in the tag's container; made when it is not there.
static cinema::ItemTreeData* ListOf(cinema::BaseList2D* tag)
{
	cinema::BaseContainer& data = tag->GetDataInstanceRef();
	cinema::ItemTreeData* tree = data.GetCustomDataTypeWritableObsolete<cinema::ItemTreeData>(CYCLESCAMERA_IMAGER_LIST);
	if (!tree)
	{
		cinema::GeData made(CUSTOMDATA_ITEMTREE, cinema::DEFAULTVALUE);
		data.SetData(CYCLESCAMERA_IMAGER_LIST, made);
		tree = data.GetCustomDataTypeWritableObsolete<cinema::ItemTreeData>(CYCLESCAMERA_IMAGER_LIST);
	}
	if (tree)
		tree->SetOwner(tag);
	return tree;
}

static maxon::Float ListOpacity(const cinema::ItemTreeNodeData& entry)
{
	const cinema::BaseContainer* const values = entry.m_Data.GetContainer();
	return values ? values->GetFloat(OPACITY_COLUMN, 1.0) : 1.0;
}

// The entry of a layer among the list's entries, or nullptr.
static cinema::ItemTreeNode* EntryOf(cinema::ItemTreeData* tree, maxon::Int32 layer)
{
	for (cinema::ItemTreeNode* node = tree->GetFirst(); node; node = tree->GetNext(node))
	{
		const cinema::ItemTreeNodeData* const entry = tree->GetNodeData(node);
		if (entry && entry->m_ID == layer)
			return node;
	}
	return nullptr;
}

// The layer of the list's selected entry, or 0.
static maxon::Int32 SelectedEntry(cinema::ItemTreeData* tree)
{
	const cinema::ItemTreeNodeData* const entry = tree->GetNodeData(tree->GetFirstSelected());
	return entry ? entry->m_ID : 0;
}

// The layers into the list: the list is a view, the layers are what counts. An entry stays the entry
// it is (the Attribute Manager knows an entry by a number the list gave it: a list made anew loses
// the click that is under way, measured); only what differs is set, moved, added or freed.
// @param[in] selection  True: the list's selected entry becomes the selected layer's. False (while
//                       the tab is only described): only a list with no entry selected gets one. A
//                       click selects in the list first and tells the tag afterwards
//                       (HandleImagerList): between the two the list is ahead and must stay so.
static void PushImagerList(cinema::BaseList2D* tag, maxon::Bool selection)
{
	if (ShownList() != IMAGERLIST::ITEM_TREE)
		return;
	cinema::ItemTreeData* const tree = ListOf(tag);
	if (!tree)
		return;
	const cinema::BaseContainer& data = tag->GetDataInstanceRef();
	maxon::BaseArray<maxon::Int32> layers, kept;
	iferr (GetImagerLayers(data, layers))
		return;
	const maxon::Int32 selected = GetSelectedImagerLayer(data);

	// Entries that are no layer, or the second entry of one, go.
	for (cinema::ItemTreeNode* node = tree->GetFirst(); node;)
	{
		cinema::ItemTreeNode* const next = tree->GetNext(node);
		const cinema::ItemTreeNodeData* const entry = tree->GetNodeData(node);
		const maxon::Bool keep = entry && layers.Contains(entry->m_ID) && !kept.Contains(entry->m_ID);
		if (keep)
		{
			iferr (kept.Append(entry->m_ID))
				return;
		}
		if (!keep)
			tree->FreeNode(node);
		node = next;
	}

	cinema::ItemTreeNode* previous = nullptr;
	for (const maxon::Int32 layer : layers)
	{
		const maxon::String name = data.GetString(ImagerLayerId(layer, IMAGERLAYER_NAME));
		const maxon::Float opacity = data.GetFloat(ImagerLayerId(layer, IMAGERLAYER_OPACITY), 1.0);
		const maxon::Bool enabled = data.GetBool(ImagerLayerId(layer, IMAGERLAYER_ENABLED), true);
		cinema::ItemTreeNode* node = EntryOf(tree, layer);
		if (!node)
		{
			cinema::BaseContainer values;
			values.SetFloat(OPACITY_COLUMN, opacity);
			node = tree->AddNode(layer, name, nullptr, cinema::GeData(values), ENTRY_FLAGS | (enabled ? ITEMTREE_FLAG_ENABLE : 0), nullptr, previous, false);
			if (!node)
				return;
		}
		else if (tree->GetPrev(node) != previous)
		{
			tree->Remove(node);
			tree->Insert(node, nullptr, previous, false);
		}
		cinema::ItemTreeNodeData* const entry = tree->GetNodeData(node);
		if (entry)
		{
			if (entry->m_Text != name)
				entry->m_Text = name;
			if (entry->IsEnabled() != enabled)
				entry->SetEnabled(enabled);
			if (maxon::Abs(ListOpacity(*entry) - opacity) > 1e-6)
			{
				cinema::BaseContainer values;
				values.SetFloat(OPACITY_COLUMN, opacity);
				entry->m_Data = cinema::GeData(values);
			}
		}
		previous = node;
	}
	if (SelectedEntry(tree) != selected && (selection || SelectedEntry(tree) == 0))
		tree->SetSelected(selected != 0 ? EntryOf(tree, selected) : nullptr);
}

// What a pull takes from the list. Only what the user's action was about: the list the Attribute
// Manager holds can be behind the layers in everything else.
enum class PULL
{
	NONE = 0,
	SWITCHES = 1 << 0,
	ORDER = 1 << 1
} MAXON_ENUM_FLAGS(PULL);

// What the user did in the list, into the layers: the switches, and the order (when the list holds
// exactly the tag's layers), as far as @p what asks. The selected entry, a typed name, a moved
// opacity slider and a removal each arrive as a message of their own (HandleImagerList): the list
// does not hold them yet when it is written or when its message comes (measured).
// @return  True when a layer changed.
static maxon::Bool PullImagerList(cinema::BaseList2D* tag, cinema::ItemTreeData* tree, PULL what)
{
	cinema::BaseContainer& data = tag->GetDataInstanceRef();
	maxon::BaseArray<maxon::Int32> layers, listed;
	iferr (GetImagerLayers(data, layers))
		return false;
	maxon::Bool changed = false;
	for (cinema::ItemTreeNode* node = tree->GetFirst(); node; node = tree->GetNext(node))
	{
		const cinema::ItemTreeNodeData* const entry = tree->GetNodeData(node);
		if (!entry || !layers.Contains(entry->m_ID) || listed.Contains(entry->m_ID))
			continue;
		const maxon::Int32 layer = entry->m_ID;
		iferr (listed.Append(layer))
			return changed;
		if ((what & PULL::SWITCHES) && entry->IsEnabled() != data.GetBool(ImagerLayerId(layer, IMAGERLAYER_ENABLED), true))
		{
			data.SetBool(ImagerLayerId(layer, IMAGERLAYER_ENABLED), entry->IsEnabled());
			changed = true;
		}
	}
	if ((what & PULL::ORDER) && listed.GetCount() == layers.GetCount() && !listed.IsEqual(layers))
	{
		SetImagerLayers(data, listed);
		changed = true;
	}
	return changed;
}


// The settings of the list as the Attribute Manager shows it: a plain list with a checkbox in front
// of each entry (the layer's switch), entries dragged into another order, and a column with the
// opacity as a slider.
static cinema::BaseContainer ListDescription()
{
	cinema::BaseContainer bc = cinema::GetCustomDataTypeDefault(CUSTOMDATA_ITEMTREE);
	bc.SetString(cinema::DESC_NAME, "Effects"_s);
	bc.SetString(cinema::DESC_SHORT_NAME, "Effects"_s);
	bc.SetInt32(cinema::DESC_CUSTOMGUI, CUSTOMGUI_ITEMTREE);
	bc.SetInt32(cinema::DESC_ANIMATE, cinema::DESC_ANIMATE_OFF);
	bc.SetBool(cinema::DESC_SCALEH, true);
	bc.SetInt32(cinema::DESC_COLUMNS, 3);
	bc.SetBool(ITEMTREE_ID_LIST_FLAG, true);
	bc.SetBool(ITEMTREE_ID_DRAG_FLAG, true);
	bc.SetBool(ITEMTREE_ID_HEADERS_FLAG, true);
	bc.SetBool(ITEMTREE_ID_CHECKBOX_FLAG, true);
	bc.SetBool(ITEMTREE_CHECKBOX_FRONT, true);
	bc.SetBool(ITEMTREE_ID_NO_SELECT_IN_OM_FLAG, true);
	bc.SetBool(ITEMTREE_ID_NO_COPYPASTEREPLACE_FLAG, true);
	bc.SetBool(ITEMTREE_ID_ALTERNATE_BG, true);
	bc.SetInt32(ITEMTREE_ID_ROWS, 5);
	cinema::BaseContainer types, active, headers, minimum, maximum, formats;
	types.SetInt32(OPACITY_COLUMN, LV_SLIDER);
	active.SetBool(OPACITY_COLUMN, true);
	headers.SetString(ITEMTREE_OBJECT_COL, "Effect"_s);
	headers.SetString(OPACITY_COLUMN, "Opacity"_s);
	bc.SetContainer(ITEMTREE_USER_COL_TYPES, types);
	bc.SetContainer(ITEMTREE_USER_COL_ACTIVE, active);
	bc.SetContainer(ITEMTREE_ID_HEADERS_DATA, headers);
	minimum.SetFloat(OPACITY_COLUMN, 0.0);
	maximum.SetFloat(OPACITY_COLUMN, 1.0);
	formats.SetInt32(OPACITY_COLUMN, cinema::FORMAT_PERCENT);
	bc.SetContainer(ITEMTREE_USER_COL_MIN, minimum);
	bc.SetContainer(ITEMTREE_USER_COL_MAX, maximum);
	bc.SetContainer(ITEMTREE_USER_COL_FORMAT, formats);
	return bc;
}

#endif // CYCLESRENDER_ITEM_TREE

// The name a list shows for a layer: its own, or the effect's when it has none.
static maxon::String LayerName(const cinema::BaseContainer& data, maxon::Int32 layer)
{
	maxon::String name = data.GetString(ImagerLayerId(layer, IMAGERLAYER_NAME));
	if (name.IsEmpty())
	{
		const ImagerEffect* const effect = GetImagerLayerEffect(data, layer);
		name = effect ? ImagerEffectLabel(*effect) : data.GetString(ImagerLayerId(layer, IMAGERLAYER_EFFECT));
	}
	return name;
}

// One line of the layer menu: the layer's name, and whether it is switched off.
static maxon::String LayerLine(const cinema::BaseContainer& data, maxon::Int32 layer)
{
	maxon::String line = LayerName(data, layer) + ImagerEngineNote(data.GetInt32(ImagerLayerId(layer, IMAGERLAYER_ENGINE), IMAGERLAYER_ENGINE_BOTH));
	if (!data.GetBool(ImagerLayerId(layer, IMAGERLAYER_ENABLED), true))
		line += " (off)"_s;
	return line;
}

// The description entry of the plugin's own list: a text parameter shown by a custom GUI. There in every
// version, hidden where another list is shown.
static cinema::BaseContainer WidgetDescription(maxon::Bool shown)
{
	cinema::BaseContainer bc = cinema::GetCustomDataTypeDefault(cinema::DTYPE_STRING);
	bc.SetString(cinema::DESC_NAME, "Effects"_s);
	bc.SetString(cinema::DESC_SHORT_NAME, "Effects"_s);
	bc.SetInt32(cinema::DESC_ANIMATE, cinema::DESC_ANIMATE_OFF);
	bc.SetBool(cinema::DESC_HIDE, !shown);
	if (shown)
	{
		bc.SetInt32(cinema::DESC_CUSTOMGUI, ID_IMAGER_LIST_GUI);
		bc.SetBool(cinema::DESC_SCALEH, true);
	}
	return bc;
}

// The type of the parameter a setting is.
static maxon::Int32 SettingType(const ImagerSetting& setting)
{
	switch (setting.kind)
	{
		case 'i': case 'm': return cinema::DTYPE_LONG;
		case 'b': return cinema::DTYPE_BOOL;
		case 'c': return cinema::DTYPE_COLOR;
		case 'v': return cinema::DTYPE_VECTOR;
		case 'p': return cinema::DTYPE_FILENAME;
		default: return cinema::DTYPE_REAL;
	}
}

// The description of one setting of an effect, as Blender shows it.
static cinema::BaseContainer SettingDescription(const ImagerSetting& setting)
{
	cinema::BaseContainer bc = cinema::GetCustomDataTypeDefault(SettingType(setting));
	const maxon::String label = maxon::String(setting.label) + ImagerSinceNote(setting.since);
	bc.SetString(cinema::DESC_NAME, label);
	bc.SetString(cinema::DESC_SHORT_NAME, label);
	bc.SetData(cinema::DESC_DEFAULT, GetImagerDefault(setting));
	const maxon::Bool hasMinimum = setting.minimum > -NO_LIMIT, hasMaximum = setting.maximum < NO_LIMIT;
	// The step and the slider are the table's (tools/make_effects.py, number_plan: a slider
	// between Blender's limits for a factor and for a number bounded within 100; the Exposure node's slider over
	// Blender's -10 to 10 inside its limits of -32 to 32).
	const maxon::Bool slider = setting.sliderMaximum > setting.sliderMinimum;
	if (setting.kind == 'f' || setting.kind == 'v')
	{
		if (hasMinimum)
			bc.SetFloat(cinema::DESC_MIN, setting.minimum);
		if (hasMaximum)
			bc.SetFloat(cinema::DESC_MAX, setting.maximum);
		bc.SetInt32(cinema::DESC_UNIT, setting.subtype == 'A' ? cinema::DESC_UNIT_DEGREE : cinema::DESC_UNIT_FLOAT);
		bc.SetFloat(cinema::DESC_STEP, setting.step);
		if (setting.kind == 'f' && slider)
		{
			bc.SetInt32(cinema::DESC_CUSTOMGUI, CUSTOMGUI_REALSLIDER);
			bc.SetFloat(cinema::DESC_MINSLIDER, setting.sliderMinimum);
			bc.SetFloat(cinema::DESC_MAXSLIDER, setting.sliderMaximum);
		}
	}
	else if (setting.kind == 'i')
	{
		if (hasMinimum)
			bc.SetInt32(cinema::DESC_MIN, maxon::Int32(setting.minimum));
		if (hasMaximum)
			bc.SetInt32(cinema::DESC_MAX, maxon::Int32(setting.maximum));
		bc.SetInt32(cinema::DESC_STEP, maxon::Max(maxon::Int32(setting.step), maxon::Int32(1)));
		if (slider)
		{
			bc.SetInt32(cinema::DESC_CUSTOMGUI, CUSTOMGUI_LONGSLIDER);
			bc.SetInt32(cinema::DESC_MINSLIDER, maxon::Int32(setting.sliderMinimum));
			bc.SetInt32(cinema::DESC_MAXSLIDER, maxon::Int32(setting.sliderMaximum));
		}
	}
	else if (setting.kind == 'm')
	{
		cinema::BaseContainer cycle;
		const maxon::Int32 count = GetImagerOptionCount(setting);
		for (maxon::Int32 i = 0; i < count; ++i)
			cycle.SetString(GetImagerOptionValue(setting, i), GetImagerOption(setting, i) + ImagerSinceNote(GetImagerOptionSince(setting, i)));
		bc.SetContainer(cinema::DESC_CYCLE, cycle);
		bc.SetInt32(cinema::DESC_ANIMATE, cinema::DESC_ANIMATE_OFF);
	}
	else if (setting.kind == 'p')
	{
		bc.SetInt32(cinema::DESC_ANIMATE, cinema::DESC_ANIMATE_OFF);
	}
	return bc;
}

// The fields of a layer whose effect is a node group of a .blend file: the file, the button that reads it, what was read,
// and the group.
static maxon::Bool AddFileDescription(const cinema::BaseContainer& data, cinema::Description* description, maxon::Int32 layer, const cinema::DescID& group)
{
	cinema::BaseContainer bc = cinema::GetCustomDataTypeDefault(cinema::DTYPE_FILENAME);
	bc.SetString(cinema::DESC_NAME, "Blender File"_s);
	bc.SetString(cinema::DESC_SHORT_NAME, "Blender File"_s);
	bc.SetInt32(cinema::DESC_ANIMATE, cinema::DESC_ANIMATE_OFF);
	if (!description->SetParameter(ParameterId(ImagerLayerId(layer, IMAGERLAYER_FILE), cinema::DTYPE_FILENAME), bc, group))
		return false;

	bc = cinema::GetCustomDataTypeDefault(cinema::DTYPE_BUTTON);
	bc.SetString(cinema::DESC_NAME, "Read File"_s);
	bc.SetString(cinema::DESC_SHORT_NAME, "Read File"_s);
	bc.SetInt32(cinema::DESC_CUSTOMGUI, cinema::DTYPE_BUTTON);
	if (!description->SetParameter(ParameterId(ImagerLayerId(layer, IMAGERLAYER_READ), cinema::DTYPE_BUTTON), bc, group))
		return false;

	bc = cinema::GetCustomDataTypeDefault(cinema::DTYPE_STATICTEXT);
	bc.SetString(cinema::DESC_NAME, "Status"_s);
	bc.SetString(cinema::DESC_SHORT_NAME, "Status"_s);
	bc.SetInt32(cinema::DESC_ANIMATE, cinema::DESC_ANIMATE_OFF);
	if (!description->SetParameter(ParameterId(ImagerLayerId(layer, IMAGERLAYER_STATUS), cinema::DTYPE_STATICTEXT), bc, group))
		return false;

	bc = cinema::GetCustomDataTypeDefault(cinema::DTYPE_LONG);
	bc.SetString(cinema::DESC_NAME, "Group"_s);
	bc.SetString(cinema::DESC_SHORT_NAME, "Group"_s);
	bc.SetInt32(cinema::DESC_ANIMATE, cinema::DESC_ANIMATE_OFF);
	cinema::BaseContainer cycle;
	FillImagerGroups(data, layer, cycle);
	bc.SetContainer(cinema::DESC_CYCLE, cycle);
	return description->SetParameter(ParameterId(ImagerLayerId(layer, IMAGERLAYER_GROUP_CHOICE), cinema::DTYPE_LONG), bc, group);
}

// Adds the group of one layer's settings below the tab; hidden unless the layer is the selected one.
static maxon::Bool AddLayerDescription(const cinema::BaseContainer& data, const cinema::BaseDocument* doc, cinema::Description* description, maxon::Int32 layer, maxon::Bool shown)
{
	const cinema::DescID tab = ParameterId(CYCLESCAMERA_GROUP_IMAGER, cinema::DTYPE_GROUP);
	const cinema::DescID group = ParameterId(ImagerLayerId(layer, IMAGERLAYER_GROUP), cinema::DTYPE_GROUP);
	const ImagerEffect* effect = GetImagerLayerEffect(data, layer);
	const maxon::Bool chooser = HasImagerChooser(data, layer);
	const maxon::Bool fromFile = IsImagerFileLayer(data, layer);
	const maxon::String stored = data.GetString(ImagerLayerId(layer, IMAGERLAYER_EFFECT));
	ImagerFileEffectRef file;
	if (fromFile)
	{
		iferr (file = ImagerFileEffect::Read(data, layer, stored, doc))
			return false;
		effect = file ? &file->effect : nullptr;
	}
	const maxon::String effectName = effect ? ImagerEffectTitle(*effect) : stored;

	cinema::BaseContainer bc = cinema::GetCustomDataTypeDefault(cinema::DTYPE_GROUP);
	// The group is named by the effect, as Blender's node is; the layer's own name is the field below.
	bc.SetString(cinema::DESC_NAME, effect ? effectName : (chooser ? (stored.IsEmpty() ? "Custom"_s : stored) : effectName + " (unknown to this version of the plugin)"_s));
	bc.SetInt32(cinema::DESC_COLUMNS, 1);
	bc.SetBool(cinema::DESC_DEFAULT, true);
	bc.SetBool(cinema::DESC_HIDE, !shown);
	if (!description->SetParameter(group, bc, tab))
		return false;

	bc = cinema::GetCustomDataTypeDefault(cinema::DTYPE_STRING);
	bc.SetString(cinema::DESC_NAME, "Name"_s);
	bc.SetString(cinema::DESC_SHORT_NAME, "Name"_s);
	bc.SetInt32(cinema::DESC_ANIMATE, cinema::DESC_ANIMATE_OFF);
	if (!description->SetParameter(ParameterId(ImagerLayerId(layer, IMAGERLAYER_NAME), cinema::DTYPE_STRING), bc, group))
		return false;

	bc = cinema::GetCustomDataTypeDefault(cinema::DTYPE_BOOL);
	bc.SetString(cinema::DESC_NAME, "Enabled"_s);
	bc.SetString(cinema::DESC_SHORT_NAME, "Enabled"_s);
	bc.SetBool(cinema::DESC_DEFAULT, true);
	if (!description->SetParameter(ParameterId(ImagerLayerId(layer, IMAGERLAYER_ENABLED), cinema::DTYPE_BOOL), bc, group))
		return false;

	bc = cinema::GetCustomDataTypeDefault(cinema::DTYPE_REAL);
	bc.SetString(cinema::DESC_NAME, "Opacity"_s);
	bc.SetString(cinema::DESC_SHORT_NAME, "Opacity"_s);
	bc.SetInt32(cinema::DESC_UNIT, cinema::DESC_UNIT_PERCENT);
	bc.SetFloat(cinema::DESC_MIN, 0.0);
	bc.SetFloat(cinema::DESC_MAX, 1.0);
	bc.SetFloat(cinema::DESC_MINSLIDER, 0.0);
	bc.SetFloat(cinema::DESC_MAXSLIDER, 1.0);
	bc.SetFloat(cinema::DESC_STEP, 0.01);
	bc.SetFloat(cinema::DESC_DEFAULT, 1.0);
	bc.SetInt32(cinema::DESC_CUSTOMGUI, CUSTOMGUI_REALSLIDER);
	if (!description->SetParameter(ParameterId(ImagerLayerId(layer, IMAGERLAYER_OPACITY), cinema::DTYPE_REAL), bc, group))
		return false;

	// Which of Blender's engines the layer applies in (some effects are wanted in one engine
	// only); a layer for the other engine is left out of the tree.
	bc = cinema::GetCustomDataTypeDefault(cinema::DTYPE_LONG);
	bc.SetString(cinema::DESC_NAME, "Engine"_s);
	bc.SetString(cinema::DESC_SHORT_NAME, "Engine"_s);
	bc.SetInt32(cinema::DESC_DEFAULT, IMAGERLAYER_ENGINE_BOTH);
	bc.SetInt32(cinema::DESC_ANIMATE, cinema::DESC_ANIMATE_OFF);
	{
		cinema::BaseContainer cycle;
		cycle.SetString(IMAGERLAYER_ENGINE_BOTH, "Both"_s);
		cycle.SetString(IMAGERLAYER_ENGINE_CYCLES, "Cycles"_s);
		cycle.SetString(IMAGERLAYER_ENGINE_EEVEE, "Eevee"_s);
		bc.SetContainer(cinema::DESC_CYCLE, cycle);
	}
	if (!description->SetParameter(ParameterId(ImagerLayerId(layer, IMAGERLAYER_ENGINE), cinema::DTYPE_LONG), bc, group))
		return false;

	// A Custom layer: which effect it is.
	if (chooser)
	{
		bc = cinema::GetCustomDataTypeDefault(cinema::DTYPE_LONG);
		bc.SetString(cinema::DESC_NAME, "Effect"_s);
		bc.SetString(cinema::DESC_SHORT_NAME, "Effect"_s);
		bc.SetInt32(cinema::DESC_ANIMATE, cinema::DESC_ANIMATE_OFF);
		cinema::BaseContainer cycle;
		FillImagerChooser(cycle);
		bc.SetContainer(cinema::DESC_CYCLE, cycle);
		if (!description->SetParameter(ParameterId(ImagerLayerId(layer, IMAGERLAYER_CHOICE), cinema::DTYPE_LONG), bc, group))
			return false;
	}
	if (fromFile && !AddFileDescription(data, description, layer, group))
		return false;
	if (!effect)
		return true;

	// The effect's settings in Blender's order; a panel of Blender's is a group, made when its first setting comes.
	const maxon::Char* panels[100];
	maxon::Int32 panelCount = 0;
	for (maxon::Int32 i = 0; i < effect->settingCount; ++i)
	{
		const ImagerSetting& setting = effect->settings[i];
		cinema::DescID parent = group;
		if (setting.panel[0])
		{
			maxon::Int32 panel = 0;
			while (panel < panelCount && maxon::String(panels[panel]) != maxon::String(setting.panel))
				++panel;
			if (panel >= 100)
				continue;
			parent = ParameterId(ImagerLayerId(layer, IMAGERLAYER_PANELS + panel), cinema::DTYPE_GROUP);
			if (panel == panelCount)
			{
				panels[panelCount++] = setting.panel;
				cinema::BaseContainer panelGroup = cinema::GetCustomDataTypeDefault(cinema::DTYPE_GROUP);
				panelGroup.SetString(cinema::DESC_NAME, maxon::String(setting.panel));
				panelGroup.SetInt32(cinema::DESC_COLUMNS, 1);
				panelGroup.SetBool(cinema::DESC_DEFAULT, true);
				if (!description->SetParameter(parent, panelGroup, group))
					return false;
			}
		}
		const cinema::BaseContainer settingDescription = SettingDescription(setting);
		if (!description->SetParameter(ParameterId(ImagerLayerId(layer, setting.number), SettingType(setting)), settingDescription, parent))
			return false;
	}
	return true;
}

maxon::Bool BuildImagerDescription(const cinema::BaseList2D* tag, cinema::Description* description)
{
#if CYCLESRENDER_ITEM_TREE
	// The list shows the layers as they are now. It is a view kept in the tag's container, so this
	// writes into the tag while it is only being described: nothing that counts changes by it.
	PushImagerList(const_cast<cinema::BaseList2D*>(tag), false);
#endif
	const cinema::BaseContainer& data = tag->GetDataInstanceRef();
	maxon::BaseArray<maxon::Int32> layers;
	iferr (GetImagerLayers(data, layers))
		return false;
	const maxon::Int32 selected = GetSelectedImagerLayer(data);
	const IMAGERLIST shown = ShownList();

	const cinema::DescID tab = ParameterId(CYCLESCAMERA_GROUP_IMAGER, cinema::DTYPE_GROUP);
	// "Add Effect": the effects the tab offers (imager_menu.h).
	{
		cinema::BaseContainer menu = cinema::GetCustomDataTypeDefault(cinema::DTYPE_LONG);
		menu.SetString(cinema::DESC_NAME, "Add Effect"_s);
		menu.SetString(cinema::DESC_SHORT_NAME, "Add Effect"_s);
		menu.SetInt32(cinema::DESC_ANIMATE, cinema::DESC_ANIMATE_OFF);
		cinema::BaseContainer cycle;
		FillImagerAddMenu(cycle);
		menu.SetContainer(cinema::DESC_CYCLE, cycle);
		if (!description->SetParameter(ParameterId(CYCLESCAMERA_IMAGER_ADD, cinema::DTYPE_LONG), menu, tab))
			return false;
	}
#if CYCLESRENDER_ITEM_TREE
	// The list of layers, as a field list shows its fields.
	if (shown == IMAGERLIST::ITEM_TREE && !description->SetParameter(ParameterId(CYCLESCAMERA_IMAGER_LIST, CUSTOMDATA_ITEMTREE), ListDescription(), tab))
		return false;
#endif
	if (!description->SetParameter(ParameterId(CYCLESCAMERA_IMAGER_WIDGET, cinema::DTYPE_STRING), WidgetDescription(shown == IMAGERLIST::WIDGET), tab))
		return false;
	// "Layer": the layers, the top one first. Hidden where a list is, which selects by a click; the
	// parameter stays, for scripts.
	{
		cinema::BaseContainer menu = cinema::GetCustomDataTypeDefault(cinema::DTYPE_LONG);
		menu.SetString(cinema::DESC_NAME, "Layer"_s);
		menu.SetString(cinema::DESC_SHORT_NAME, "Layer"_s);
		menu.SetInt32(cinema::DESC_ANIMATE, cinema::DESC_ANIMATE_OFF);
		cinema::BaseContainer cycle;
		if (layers.IsEmpty())
			cycle.SetString(0, "No Effects"_s);
		for (const maxon::Int32 layer : layers)
			cycle.SetString(layer, LayerLine(data, layer));
		menu.SetContainer(cinema::DESC_CYCLE, cycle);
		menu.SetBool(cinema::DESC_HIDE, shown != IMAGERLIST::MENU);
		if (!description->SetParameter(ParameterId(CYCLESCAMERA_IMAGER_SELECTED, cinema::DTYPE_LONG), menu, tab))
			return false;
	}
	// The buttons, in one row. Hidden where a list is (drag an entry, press Delete); they still answer a script.
	{
		cinema::BaseContainer row = cinema::GetCustomDataTypeDefault(cinema::DTYPE_GROUP);
		row.SetInt32(cinema::DESC_COLUMNS, 3);
		row.SetBool(cinema::DESC_HIDE, shown != IMAGERLIST::MENU);
		const cinema::DescID rowId = ParameterId(CYCLESCAMERA_GROUP_IMAGER_BUTTONS, cinema::DTYPE_GROUP);
		if (!description->SetParameter(rowId, row, tab))
			return false;
		const maxon::Int32 ids[3] = { CYCLESCAMERA_IMAGER_REMOVE, CYCLESCAMERA_IMAGER_UP, CYCLESCAMERA_IMAGER_DOWN };
		const maxon::Char* const names[3] = { "Remove", "Move Up", "Move Down" };
		for (maxon::Int32 i = 0; i < 3; ++i)
		{
			cinema::BaseContainer button = cinema::GetCustomDataTypeDefault(cinema::DTYPE_BUTTON);
			button.SetString(cinema::DESC_NAME, maxon::String(names[i]));
			button.SetString(cinema::DESC_SHORT_NAME, maxon::String(names[i]));
			button.SetInt32(cinema::DESC_CUSTOMGUI, cinema::DTYPE_BUTTON);
			if (!description->SetParameter(ParameterId(ids[i], cinema::DTYPE_BUTTON), button, rowId))
				return false;
		}
	}
	for (const maxon::Int32 layer : layers)
	{
		if (!AddLayerDescription(data, tag->GetDocument(), description, layer, layer == selected))
			return false;
	}
	return true;
}

maxon::Bool IsImagerParameterEnabled(const cinema::BaseContainer& data, maxon::Int32 id)
{
	maxon::Int32 layer = 0, field = 0;
	const maxon::Bool ofLayer = ImagerLayerOfId(id, layer, field);
	if (!ofLayer && (id < CYCLESCAMERA_IMAGER_LAYERS || id > CYCLESCAMERA_IMAGER_WIDGET))
		return true;
	if (!data.GetBool(CYCLESCAMERA_IMAGER_ENABLE, true))
		return false;
	if (id == CYCLESCAMERA_IMAGER_REMOVE || id == CYCLESCAMERA_IMAGER_UP || id == CYCLESCAMERA_IMAGER_DOWN || id == CYCLESCAMERA_IMAGER_SELECTED)
	{
		maxon::BaseArray<maxon::Int32> layers;
		iferr (GetImagerLayers(data, layers))
			return false;
		const maxon::Int index = layers.FindIndex(GetSelectedImagerLayer(data));
		if (index == NOTOK)
			return false;
		if (id == CYCLESCAMERA_IMAGER_UP)
			return index > 0;
		if (id == CYCLESCAMERA_IMAGER_DOWN)
			return index + 1 < layers.GetCount();
	}
	return !ofLayer || IsImagerSettingUsed(data, layer, field);
}

void HandleImagerFiles(cinema::BaseList2D* tag, cinema::AssetData* assets)
{
	cinema::BaseContainer& data = tag->GetDataInstanceRef();
	maxon::BaseArray<maxon::Int32> layers, fields;
	iferr (GetImagerLayers(data, layers))
		return;
	for (const maxon::Int32 layer : layers)
	{
		iferr (GetImagerFileFields(data, layer, fields))
			return;
		for (const maxon::Int32 field : fields)
		{
			const maxon::Int32 id = ImagerLayerId(layer, field);
			const cinema::Filename file = data.GetFilename(id);
			if (!file.IsPopulated() || HasUrlScheme(file))
				continue;
			if (assets)
				assets->Add(file, tag, id);
			else
				data.SetFilename(id, file.GetFile());
		}
	}
}

// --- the changes: what every list, the menu and the buttons do to a layer ---------------------

// The tab's layers changed: the tag's data did, and the Attribute Manager has to build the tab again.
static void LayersChanged(cinema::BaseList2D* tag)
{
	tag->SetDirty(cinema::DIRTYFLAGS::DATA | cinema::DIRTYFLAGS::DESCRIPTION);
	cinema::EventAdd();
}

// After the menu or a button chose the selected layer: the list selects its entry.
static void ShowSelectedLayer(cinema::BaseList2D* tag)
{
#if CYCLESRENDER_ITEM_TREE
	PushImagerList(tag, true);
#endif
}

// Whether the tag has a layer of that number.
static maxon::Bool HasLayer(const cinema::BaseList2D* tag, maxon::Int32 layer)
{
	maxon::BaseArray<maxon::Int32> layers;
	iferr (GetImagerLayers(tag->GetDataInstanceRef(), layers))
		return false;
	return layers.Contains(layer);
}

// The settings of layer @p layer show below the list. Only the description changes by it, not the tag's
// data: the IPR counts those (ipr/ipr_controller.cpp, TagsDirty), and a click in the list is no change of the picture.
static void SelectLayer(cinema::BaseList2D* tag, maxon::Int32 layer)
{
	cinema::BaseContainer& data = tag->GetDataInstanceRef();
	if (!HasLayer(tag, layer) || layer == data.GetInt32(CYCLESCAMERA_IMAGER_SELECTED, 0))
		return;
	data.SetInt32(CYCLESCAMERA_IMAGER_SELECTED, layer);
	tag->SetDirty(cinema::DIRTYFLAGS::DESCRIPTION);
	cinema::EventAdd();
}

// Without DIRTYFLAGS::DESCRIPTION: a page built anew at every step of a drag would end the drag.
static void SetLayerOpacity(cinema::BaseList2D* tag, maxon::Int32 layer, maxon::Float value)
{
	cinema::BaseContainer& data = tag->GetDataInstanceRef();
	const maxon::Float opacity = maxon::Clamp01(value);
	if (!HasLayer(tag, layer) || maxon::Abs(opacity - data.GetFloat(ImagerLayerId(layer, IMAGERLAYER_OPACITY), 1.0)) <= 1e-6)
		return;
	data.SetFloat(ImagerLayerId(layer, IMAGERLAYER_OPACITY), opacity);
	tag->SetDirty(cinema::DIRTYFLAGS::DATA);
	cinema::EventAdd();
}

static void SwitchLayer(cinema::BaseList2D* tag, maxon::Int32 layer, maxon::Bool enabled)
{
	cinema::BaseContainer& data = tag->GetDataInstanceRef();
	if (!HasLayer(tag, layer) || enabled == data.GetBool(ImagerLayerId(layer, IMAGERLAYER_ENABLED), true))
		return;
	data.SetBool(ImagerLayerId(layer, IMAGERLAYER_ENABLED), enabled);
	LayersChanged(tag);
}

// An empty name is none: the layer keeps the one it has.
static void RenameLayer(cinema::BaseList2D* tag, maxon::Int32 layer, const maxon::String& name)
{
	cinema::BaseContainer& data = tag->GetDataInstanceRef();
	if (name.IsEmpty() || !HasLayer(tag, layer))
		return;
	const maxon::String stored = data.GetString(ImagerLayerId(layer, IMAGERLAYER_NAME));
	if (name.Compare(stored) == maxon::COMPARERESULT::EQUAL)
		return;
	data.SetString(ImagerLayerId(layer, IMAGERLAYER_NAME), name);
	LayersChanged(tag);
}

#if CYCLESRENDER_ITEM_TREE
// The list's selected entry becomes the selected layer, when it is another one: the settings below the
// list follow. A list that is behind (written before a click has selected) has the entry of the
// selected layer selected, and changes nothing here.
static void TakeSelection(cinema::BaseList2D* tag, cinema::ItemTreeData* tree, maxon::Int32 clicked = 0)
{
	SelectLayer(tag, clicked != 0 ? clicked : SelectedEntry(tree));
}
#endif

// Layer @p layer at the place @p place (0 the top) of the list, and selected.
static void MoveLayerTo(cinema::BaseList2D* tag, maxon::Int32 layer, maxon::Float place)
{
	cinema::BaseContainer& data = tag->GetDataInstanceRef();
	maxon::BaseArray<maxon::Int32> layers;
	iferr (GetImagerLayers(data, layers))
		return;
	const maxon::Int from = layers.FindIndex(layer);
	if (from == NOTOK)
		return;
	const maxon::Int target = maxon::Int(maxon::ClampValue(place, maxon::Float(0.0), maxon::Float(layers.GetCount() - 1)));
	SelectLayer(tag, layer);
	if (target == from)
		return;
	// One step at a time towards the place: the layers between move up or down by one.
	const maxon::Int step = target > from ? 1 : -1;
	for (maxon::Int i = from; i != target; i += step)
		layers[i] = layers[i + step];
	layers[target] = layer;
	SetImagerLayers(data, layers);
	LayersChanged(tag);
}

// Opens an undo step for a change of the tag that is about to be made, and ends it. Nothing for nullptr.
static void StartUndoStep(cinema::BaseDocument* doc, cinema::BaseList2D* tag)
{
	if (!doc)
		return;
	doc->StartUndo();
	doc->AddUndo(cinema::UNDOTYPE::CHANGE_SMALL, tag);
}

static void EndUndoStep(cinema::BaseDocument* doc)
{
	if (doc)
		doc->EndUndo();
}

// --- the menu and the buttons -----------------------------------------------------------------

maxon::Bool SetImagerMenu(cinema::BaseList2D* tag, maxon::Int32 id, const cinema::GeData& value)
{
	maxon::Int32 layer = 0, field = 0;
	const maxon::Bool ofLayer = ImagerLayerOfId(id, layer, field);
	if (ofLayer && field == IMAGERLAYER_STATUS)
		return true;		// Read-only.
	if (ofLayer && (field == IMAGERLAYER_CHOICE || field == IMAGERLAYER_GROUP_CHOICE))
	{
		if (HasLayer(tag, layer) && (field == IMAGERLAYER_CHOICE ? SetImagerChoice(tag->GetDataInstanceRef(), layer, value.GetInt32()) :
			SetImagerGroup(tag, layer, value.GetInt32())) != 0)
		{
			LayersChanged(tag);
			ShowSelectedLayer(tag);
		}
		return true;
	}
	if (id != CYCLESCAMERA_IMAGER_ADD)
		return false;
	if (AddFromImagerMenu(tag->GetDataInstanceRef(), value.GetInt32()) != 0)
	{
		LayersChanged(tag);
		ShowSelectedLayer(tag);
	}
	// The menu itself goes back to its first line.
	tag->GetDataInstanceRef().SetInt32(CYCLESCAMERA_IMAGER_ADD, 0);
	return true;
}

maxon::Bool RunImagerCommand(cinema::BaseList2D* tag, maxon::Int32 id)
{
	maxon::Int32 layer = 0, field = 0;
	if (ImagerLayerOfId(id, layer, field) && field == IMAGERLAYER_READ && HasLayer(tag, layer))
	{
		// Asks a Blender in the background (about 2 s on the main thread: a button press). It makes its own undo step.
		cinema::StatusSetText("Cycles Render: Blender reads the file of the Imager's layer..."_s);
		maxon::String text;
		const maxon::String name = LayerName(tag->GetDataInstanceRef(), layer);
		iferr (const maxon::String read = ReadImagerFile(tag, layer))
			text = FormatString("Cycles Render: the file of the Imager's layer \"@\" was not read: @", name, err.GetMessage());
		else
			text = FormatString("Cycles Render: the Imager's layer \"@\": @", name, read);
		ApplicationOutput("@", text);
		cinema::StatusSetText(text);
		LayersChanged(tag);
		return true;
	}
	if (id != CYCLESCAMERA_IMAGER_REMOVE && id != CYCLESCAMERA_IMAGER_UP && id != CYCLESCAMERA_IMAGER_DOWN)
		return false;
	cinema::BaseContainer& data = tag->GetDataInstanceRef();
	const maxon::Int32 selected = GetSelectedImagerLayer(data);
	if (selected == 0 || !IsImagerParameterEnabled(data, id))
		return true;
	// A button's press is no parameter change: the undo step is made here.
	cinema::BaseDocument* const doc = tag->GetDocument();
	StartUndoStep(doc, tag);
	if (id == CYCLESCAMERA_IMAGER_REMOVE)
		RemoveImagerLayer(data, selected);
	else
		MoveImagerLayer(data, selected, id == CYCLESCAMERA_IMAGER_UP ? -1 : 1);
	EndUndoStep(doc);
	LayersChanged(tag);
	ShowSelectedLayer(tag);
	return true;
}

maxon::Bool GetImagerMenu(const cinema::BaseList2D* tag, maxon::Int32 id, cinema::GeData& value)
{
	maxon::Int32 layer = 0, field = 0;
	if (!ImagerLayerOfId(id, layer, field))
		return false;
	switch (field)
	{
		case IMAGERLAYER_CHOICE: value = cinema::GeData(GetImagerChoice(tag->GetDataInstanceRef(), layer)); return true;
		case IMAGERLAYER_GROUP_CHOICE: value = cinema::GeData(GetImagerGroup(tag->GetDataInstanceRef(), layer)); return true;
		case IMAGERLAYER_STATUS: value = cinema::GeData(DescribeImagerFile(tag, layer)); return true;
		default: break;
	}
	// A setting the layer was saved without (it came with a later version): the default it renders with.
	const cinema::BaseContainer& data = tag->GetDataInstanceRef();
	if (field < IMAGERLAYER_SETTINGS || data.GetType(id) != cinema::DA_NIL)
		return false;
	const ImagerEffect* const effect = GetImagerLayerEffect(data, layer);
	for (maxon::Int32 i = 0; effect && i < effect->settingCount; ++i)
	{
		if (effect->settings[i].number == field)
		{
			value = GetImagerDefault(effect->settings[i]);
			return true;
		}
	}
	return false;
}

// --- the plugin's own list --------------------------------------------------------------------

maxon::Bool GetImagerWidget(const cinema::BaseList2D* tag, maxon::Int32 id, cinema::GeData& value)
{
	if (id != CYCLESCAMERA_IMAGER_WIDGET)
		return false;
	const cinema::BaseContainer& data = tag->GetDataInstanceRef();
	maxon::BaseArray<maxon::Int32> layers;
	ImagerListValue list;
	iferr (GetImagerLayers(data, layers))
		layers.Reset();
	list.selected = GetSelectedImagerLayer(data);
	for (const maxon::Int32 layer : layers)
	{
		ImagerListRow row;
		row.layer = layer;
		row.enabled = data.GetBool(ImagerLayerId(layer, IMAGERLAYER_ENABLED), true);
		row.opacity = data.GetFloat(ImagerLayerId(layer, IMAGERLAYER_OPACITY), 1.0);
		row.engine = data.GetInt32(ImagerLayerId(layer, IMAGERLAYER_ENGINE), IMAGERLAYER_ENGINE_BOTH);
		row.name = LayerName(data, layer);
		iferr (list.rows.Append(std::move(row)))
			break;
	}
	value = cinema::GeData(WriteImagerList(list));
	return true;
}

void ImagerUndoWasMade(maxon::Int32 id, ImagerUndo& undo)
{
	if (id == CYCLESCAMERA_IMAGER_WIDGET)
		undo.made = true;
}

// Whether a command needs an undo step of our own. The Attribute Manager makes one before it sets a parameter
// and says so (ImagerUndoWasMade), but changes of the same parameter that follow each other without anything between go
// into one step (c4d_customdatatype.h, CUSTOMDATATYPE_INFO_UNDOSAMECUSTOMGUI, which a text does not have):
// a layer removed after another was switched would come back with the switch. So a command that got no step gets
// one here; of a slider's drag only the first. (The command says that it is a drag's: whether the Attribute Manager
// hands BFM_ACTION_INDRAG on as DESCFLAGS_SET::INDRAG was not tried.) A script makes its own steps, and a selection needs none.
static maxon::Bool NeedsUndoStep(const ImagerCommand& command, cinema::DESCFLAGS_SET flags, ImagerUndo& undo)
{
	const maxon::Bool made = undo.made;
	const maxon::Bool dragGoesOn = command.kind == IMAGERCOMMAND::OPACITY && undo.dragged == command.layer;
	undo.made = false;
	undo.dragged = command.dragging ? command.layer : 0;
	const maxon::Bool byHand = (flags & cinema::DESCFLAGS_SET::USERINTERACTION) != cinema::DESCFLAGS_SET::NONE;
	return byHand && !made && !dragGoesOn && command.kind != IMAGERCOMMAND::SELECT;
}

maxon::Bool SetImagerWidget(cinema::BaseList2D* tag, maxon::Int32 id, const cinema::GeData& value, cinema::DESCFLAGS_SET flags, ImagerUndo& undo)
{
	if (id != CYCLESCAMERA_IMAGER_WIDGET)
		return false;
	const maxon::String text = value.GetString();
	// A description set as a value (the parameter copied from another tag, reset to its default) changes nothing.
	if (text.IsEmpty() || IsImagerListText(text))
	{
		undo.made = false;
		return true;
	}
	ImagerCommand command;
	iferr (command = ReadImagerCommand(text))
	{
		ApplicationOutput("Cycles Render: the Imager's list was given the command \"@\", which it does not know: @.", text, err.GetMessage());
		undo.made = false;
		return true;
	}
	const maxon::Bool ownStep = NeedsUndoStep(command, flags, undo);
	// A layer that is gone, or that another of the selected tags has: nothing to do.
	if (!HasLayer(tag, command.layer))
		return true;
	cinema::BaseDocument* const doc = ownStep ? tag->GetDocument() : nullptr;
	StartUndoStep(doc, tag);
	switch (command.kind)
	{
		case IMAGERCOMMAND::SELECT: SelectLayer(tag, command.layer); break;
		case IMAGERCOMMAND::SWITCH: SwitchLayer(tag, command.layer, command.number != 0.0); break;
		case IMAGERCOMMAND::OPACITY: SetLayerOpacity(tag, command.layer, command.number); break;
		case IMAGERCOMMAND::MOVE: MoveLayerTo(tag, command.layer, command.number); break;
		case IMAGERCOMMAND::RENAME: RenameLayer(tag, command.layer, command.name); break;
		case IMAGERCOMMAND::REMOVE:
		{
			RemoveImagerLayer(tag->GetDataInstanceRef(), command.layer);
			LayersChanged(tag);
			break;
		}
	}
	EndUndoStep(doc);
	ShowSelectedLayer(tag);
	return true;
}

// --- the item tree ----------------------------------------------------------------------------

maxon::Bool HandleImagerList(cinema::BaseList2D* tag, void* message)
{
#if CYCLESRENDER_ITEM_TREE
	cinema::ItemTreeCallbackData* const callback = static_cast<cinema::ItemTreeCallbackData*>(message);
	if (!callback || !callback->item || ShownList() != IMAGERLIST::ITEM_TREE)
		return false;
	cinema::BaseContainer& data = tag->GetDataInstanceRef();
	cinema::BaseDocument* const doc = tag->GetDocument();
	switch (callback->type)
	{
		// The Delete key, or "Remove" of the list's menu: the selected entries' layers go, as by the
		// Remove button. The list removes its entries itself, after this.
		case ITEMTREE_CALLBACK_DELETE:
		{
			maxon::BaseArray<maxon::Int32> layers, going;
			iferr (GetImagerLayers(data, layers))
				return false;
			for (cinema::ItemTreeNode* node = callback->item->GetFirst(); node; node = callback->item->GetNext(node))
			{
				const cinema::ItemTreeNodeData* const entry = callback->item->GetNodeData(node);
				if (entry && entry->IsSelected() && layers.Contains(entry->m_ID))
				{
					iferr (going.Append(entry->m_ID))
						return false;
				}
			}
			if (going.IsEmpty())
				return false;
			StartUndoStep(doc, tag);
			for (const maxon::Int32 layer : going)
				RemoveImagerLayer(data, layer);
			EndUndoStep(doc);
			LayersChanged(tag);
			return false;
		}
		// The slider of the opacity column was moved.
		case ITEMTREE_CALLBACK_VALUECHANGED:
		{
			if (!callback->nodedata || !callback->data || callback->id != OPACITY_COLUMN)
				return false;
			// (An entry whose layer is gone: the list is behind. A value stored for it would belong to no layer.)
			if (!HasLayer(tag, callback->nodedata->m_ID))
				return false;
			SetLayerOpacity(tag, callback->nodedata->m_ID, callback->data->GetFloat(ITEMTREE_VALUECHANGED_VALUE, 1.0));
			callback->ret = 1;
			return true;
		}
		// Another entry selected (the one clicked comes with the message; the list may not have it
		// selected yet): its layer's settings show below the list.
		case ITEMTREE_CALLBACK_SELECTIONCHG:
		{
			TakeSelection(tag, callback->item, callback->nodedata ? callback->nodedata->m_ID : 0);
			return false;
		}
		// A name typed over an entry (double click). The new name comes with the message; the list
		// itself still has the old one.
		case ITEMTREE_CALLBACK_RENAME:
		{
			if (callback->nodedata)
				RenameLayer(tag, callback->nodedata->m_ID, callback->nodedata->m_Text);
			return false;
		}
		// A checkbox clicked, an entry dragged: the layers take from the list what that was about.
		case ITEMTREE_CALLBACK_CHECKBOX:
		case ITEMTREE_CALLBACK_MOVENODE:
		{
			if (PullImagerList(tag, callback->item, callback->type == ITEMTREE_CALLBACK_CHECKBOX ? PULL::SWITCHES : PULL::ORDER))
				LayersChanged(tag);
			// A drag selects its entry without a message of its own.
			if (callback->type == ITEMTREE_CALLBACK_MOVENODE)
				TakeSelection(tag, callback->item);
			return false;
		}
		default:
			return false;
	}
#else
	return false;
#endif
}

maxon::Bool SetImagerList(cinema::BaseList2D* tag, maxon::Int32 id)
{
#if CYCLESRENDER_ITEM_TREE
	if (id != CYCLESCAMERA_IMAGER_LIST || ShownList() != IMAGERLIST::ITEM_TREE)
		return false;
	cinema::ItemTreeData* const tree = tag->GetDataInstanceRef().GetCustomDataTypeWritableObsolete<cinema::ItemTreeData>(CYCLESCAMERA_IMAGER_LIST);
	// (Not the opacities: the column's slider says so itself, and the list may be behind the slider below.
	// Not the names: the list is written before a typed name is in it, and the name says so itself,
	// HandleImagerList. The selected entry is taken where the list is ahead: an entry a drag began on.)
	if (tree && PullImagerList(tag, tree, PULL::SWITCHES | PULL::ORDER))
		LayersChanged(tag);
	if (tree)
		TakeSelection(tag, tree);
	return true;
#else
	return false;
#endif
}

void ImagerParameterWasSet(cinema::BaseList2D* tag, maxon::Int32 id)
{
	maxon::Int32 layer = 0, field = 0;
	if (id == CYCLESCAMERA_IMAGER_SELECTED || id == CYCLESCAMERA_IMAGER_LAYERS ||
		(ImagerLayerOfId(id, layer, field) && (field == IMAGERLAYER_NAME || field == IMAGERLAYER_ENABLED || field == IMAGERLAYER_ENGINE)))
		tag->SetDirty(cinema::DIRTYFLAGS::DESCRIPTION);
#if CYCLESRENDER_ITEM_TREE
	// The list shows a layer's name, switch and opacity, and the selected layer: it follows the value at once.
	if (id == CYCLESCAMERA_IMAGER_SELECTED || id == CYCLESCAMERA_IMAGER_LAYERS || ImagerLayerOfId(id, layer, field))
		PushImagerList(tag, id == CYCLESCAMERA_IMAGER_SELECTED || id == CYCLESCAMERA_IMAGER_LAYERS);
#endif
}

} // namespace cyclesrender
