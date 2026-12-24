// SPDX-License-Identifier: Apache-2.0
// The plugin's page in Cinema 4D's Preferences (prefs_page.h).

#include "c4d.h"
#include "c4d_resource.h"
#include "c4d_symbols.h"
#include "lib_description.h"
#include "lib_prefs.h"

#include "prefscyclesrender.h"

#include "../ids.h"
#include "../session/blender_install.h"
#include "../texture_import/map_words.h"
#include "devices.h"
#include "prefs_page.h"
#include "settings.h"

namespace cyclesrender
{

// The devices the page shows checkboxes for: those of the chosen type and the CPU (devices.h).
static maxon::BaseArray<CyclesDevice> ShownDevices()
{
	maxon::BaseArray<CyclesDevice> shown;
	iferr (const DeviceSettings settings = GetDeviceSettings())
		return shown;
	iferr (shown = DevicesOfType(settings, settings.type))
		return maxon::BaseArray<CyclesDevice>();
	return shown;
}

// The map whose words the parameter @p id holds ("Texture Import"), or NOTOK.
static maxon::Int32 WordsMapOf(maxon::Int32 id)
{
	const maxon::Int32 map = id - PREF_CYCLES_WORDS_COLOR;
	return map >= 0 && map < maxon::Int32(TEXTUREMAP_COUNT) ? map : maxon::Int32(NOTOK);
}

// What the page says under the button about the list.
static maxon::String DevicesStatus()
{
	iferr (const DeviceSettings settings = GetDeviceSettings())
		return maxon::String();
	if (settings.devices.IsEmpty())
		return "Not looked for yet: press Find Devices."_s;
	maxon::String text = settings.found;
	if (settings.type == DEVICETYPE::AUTOMATIC)
	{
		const DEVICETYPE resolved = ResolveDeviceType(settings);
		text += resolved == DEVICETYPE::NONE ? " No GPU: the CPU renders."_s : FormatString(" Automatic: @.", BackendLabel(DeviceTypeName(resolved)));
	}
	else if (settings.type != DEVICETYPE::NONE)
	{
		iferr (const maxon::BaseArray<CyclesDevice> shown = DevicesOfType(settings, settings.type))
			return text;
		if (shown.IsEmpty())
			text += FormatString(" No @ device: Automatic is used.", BackendLabel(DeviceTypeName(settings.type)));
	}
	return text;
}

//----------------------------------------------------------------------------------------
/// The page has no data of its own: every parameter reads from and writes to the plugin
/// settings, so the same values are available to the renderer without the page being open.
/// The device checkboxes are made here, one per device of the chosen type (GetDDescription).
//----------------------------------------------------------------------------------------
class PreferencesPage : public cinema::PrefsDialogObject
{
	INSTANCEOF(PreferencesPage, cinema::PrefsDialogObject)

public:
	static cinema::NodeData* Alloc() { return NewObjClear(PreferencesPage); }

	virtual cinema::Bool GetDDescription(const cinema::GeListNode* node, cinema::Description* description, cinema::DESCFLAGS_DESC& flags) const override
	{
		// By the description's name: the node the Preferences hand over is not of the page's type
		// (loading by node->GetType() failed, and the page fell back to its static description).
		if (!node || !description || !description->LoadDescription("Prefscyclesrender"_s))
			return false;
		flags |= cinema::DESCFLAGS_DESC::LOADED;
		// The switch of the viewport IPR is only shown while that is available (not in a released build: settings.h,
		// IsViewportIprAvailable).
		if (!IsViewportIprAvailable())
		{
			if (cinema::BaseContainer* const parameter = description->GetParameterI(CreateDescID(cinema::DescLevel(PREF_CYCLES_IPR_VIEWPORT)), nullptr))
				parameter->SetBool(cinema::DESC_HIDE, true);
		}
		const maxon::BaseArray<CyclesDevice> shown = ShownDevices();
		for (maxon::Int i = 0; i < shown.GetCount() && PREF_CYCLES_DEVICE_FIRST + i <= PREF_CYCLES_DEVICE_LAST; ++i)
		{
			cinema::BaseContainer parameter = cinema::GetCustomDataTypeDefault(cinema::DTYPE_BOOL);
			const maxon::String name = shown[i].type == "CPU"_s ? shown[i].name : FormatString("@ (@)", shown[i].name, BackendLabel(shown[i].type));
			parameter.SetString(cinema::DESC_NAME, name);
			parameter.SetString(cinema::DESC_SHORT_NAME, name);
			parameter.SetInt32(cinema::DESC_ANIMATE, cinema::DESC_ANIMATE_OFF);
			description->SetParameter(CreateDescID(cinema::DescLevel(PREF_CYCLES_DEVICE_FIRST + maxon::Int32(i), cinema::DTYPE_BOOL, 0)), parameter,
				CreateDescID(cinema::DescLevel(PREF_CYCLES_DEVICE_GROUP)));
		}
		return true;
	}

	virtual cinema::Bool GetDParameter(const cinema::GeListNode* node, const cinema::DescID& id, cinema::GeData& data, cinema::DESCFLAGS_GET& flags) const override
	{
		switch (id[0].id)
		{
			case PREF_CYCLES_BLENDER_PATH:
				data = cinema::GeData(GetBlenderPath());
				flags |= cinema::DESCFLAGS_GET::PARAM_GET;
				return true;

			case PREF_CYCLES_BLENDER_STATUS:
				data = cinema::GeData(GetBlenderStatus());
				flags |= cinema::DESCFLAGS_GET::PARAM_GET;
				return true;

			case PREF_CYCLES_DEVICE_NOTE:
				// Short: a long text widens the page's column and pushes the fields out of sight (screenshot).
				data = cinema::GeData("Used when the Render Settings' Device is Automatic or GPU Compute, not CPU Compute."_s);
				flags |= cinema::DESCFLAGS_GET::PARAM_GET;
				return true;

			case PREF_CYCLES_DEVICE_TYPE:
			{
				iferr (const DeviceSettings settings = GetDeviceSettings())
					return false;
				data = cinema::GeData(maxon::Int32(settings.type));
				flags |= cinema::DESCFLAGS_GET::PARAM_GET;
				return true;
			}

			case PREF_CYCLES_DEVICES_STATUS:
				data = cinema::GeData(DevicesStatus());
				flags |= cinema::DESCFLAGS_GET::PARAM_GET;
				return true;

			case PREF_CYCLES_IPR_SKIP_UNCHANGED:
				data = cinema::GeData(GetIprSkipUnchangedMeshes());
				flags |= cinema::DESCFLAGS_GET::PARAM_GET;
				return true;

			case PREF_CYCLES_IPR_NAVIGATE:
				data = cinema::GeData(GetIprNavigate());
				flags |= cinema::DESCFLAGS_GET::PARAM_GET;
				return true;

			case PREF_CYCLES_START_LIMIT:
				data = cinema::GeData(GetBlenderStartLimit());
				flags |= cinema::DESCFLAGS_GET::PARAM_GET;
				return true;

			case PREF_CYCLES_LIVE_PICTURE_VIEWER:
				data = cinema::GeData(GetLivePictureViewerRender());
				flags |= cinema::DESCFLAGS_GET::PARAM_GET;
				return true;

			case PREF_CYCLES_IPR_LIVE_UPDATES:
				data = cinema::GeData(GetIprLiveUpdates());
				flags |= cinema::DESCFLAGS_GET::PARAM_GET;
				return true;

			case PREF_CYCLES_IPR_THREADS_FREE:
				data = cinema::GeData(GetIprThreadsFree());
				flags |= cinema::DESCFLAGS_GET::PARAM_GET;
				return true;

			case PREF_CYCLES_IPR_OPTIMIZED_UPDATES:
				data = cinema::GeData(GetIprOptimizedUpdates());
				flags |= cinema::DESCFLAGS_GET::PARAM_GET;
				return true;

			case PREF_CYCLES_IPR_MANUAL_REFRESH:
				data = cinema::GeData(GetIprManualRefresh());
				flags |= cinema::DESCFLAGS_GET::PARAM_GET;
				return true;

			case PREF_CYCLES_IPR_VIEWPORT:
				data = cinema::GeData(GetIprViewport());
				flags |= cinema::DESCFLAGS_GET::PARAM_GET;
				return true;

			case PREF_CYCLES_DEFAULT_ENGINE:
				data = cinema::GeData(GetDefaultEngine());
				flags |= cinema::DESCFLAGS_GET::PARAM_GET;
				return true;

			case PREF_CYCLES_WORDS_NOTE:
				// (Short, as the devices' note.)
				data = cinema::GeData("More words for each map, separated by spaces: \"wood_kleur.png\" is a Base Color with kleur."_s);
				flags |= cinema::DESCFLAGS_GET::PARAM_GET;
				return true;
		}
		const maxon::Int32 map = WordsMapOf(id[0].id);
		if (map != NOTOK)
		{
			data = cinema::GeData(GetTextureWords(map));
			flags |= cinema::DESCFLAGS_GET::PARAM_GET;
			return true;
		}
		const maxon::Int32 index = id[0].id - PREF_CYCLES_DEVICE_FIRST;
		if (index >= 0 && id[0].id <= PREF_CYCLES_DEVICE_LAST)
		{
			const maxon::BaseArray<CyclesDevice> shown = ShownDevices();
			data = cinema::GeData(index < shown.GetCount() && shown[index].use);
			flags |= cinema::DESCFLAGS_GET::PARAM_GET;
			return true;
		}
		return SUPER::GetDParameter(node, id, data, flags);
	}

	virtual cinema::Bool SetDParameter(cinema::GeListNode* node, const cinema::DescID& id, const cinema::GeData& data, cinema::DESCFLAGS_SET& flags) override
	{
		switch (id[0].id)
		{
			case PREF_CYCLES_BLENDER_PATH:
				SetBlenderPath(data.GetFilename());
				flags |= cinema::DESCFLAGS_SET::PARAM_SET;
				cinema::GeUpdateUI();
				return true;

			case PREF_CYCLES_BLENDER_STATUS:
			case PREF_CYCLES_DEVICES_STATUS:
			case PREF_CYCLES_DEVICE_NOTE:
			case PREF_CYCLES_WORDS_NOTE:
				flags |= cinema::DESCFLAGS_SET::PARAM_SET; // Read-only.
				return true;

			case PREF_CYCLES_DEVICE_TYPE:
			{
				const maxon::Int32 type = data.GetInt32();
				if (type >= maxon::Int32(DEVICETYPE::AUTOMATIC) && type <= maxon::Int32(DEVICETYPE::METAL))
					SetDeviceType(DEVICETYPE(type));
				flags |= cinema::DESCFLAGS_SET::PARAM_SET;
				// The checkboxes follow the type.
				cinema::GeUpdateUI();
				return true;
			}

			case PREF_CYCLES_IPR_SKIP_UNCHANGED:
				SetIprSkipUnchangedMeshes(data.GetInt32() != 0);
				flags |= cinema::DESCFLAGS_SET::PARAM_SET;
				return true;

			case PREF_CYCLES_IPR_NAVIGATE:
				SetIprNavigate(data.GetInt32() != 0);
				flags |= cinema::DESCFLAGS_SET::PARAM_SET;
				return true;

			case PREF_CYCLES_START_LIMIT:
				// The next start of a Blender reads it.
				SetBlenderStartLimit(data.GetInt32());
				flags |= cinema::DESCFLAGS_SET::PARAM_SET;
				return true;

			case PREF_CYCLES_LIVE_PICTURE_VIEWER:
				// The next frame that begins reads it.
				SetLivePictureViewerRender(data.GetInt32() != 0);
				flags |= cinema::DESCFLAGS_SET::PARAM_SET;
				return true;

			case PREF_CYCLES_IPR_LIVE_UPDATES:
				// A running IPR reads it at its next timer tick (ipr/ipr_dialog.cpp).
				SetIprLiveUpdates(data.GetInt32() != 0);
				flags |= cinema::DESCFLAGS_SET::PARAM_SET;
				// "Optimized Live Updates" is greyed out without it.
				cinema::GeUpdateUI();
				return true;

			case PREF_CYCLES_IPR_OPTIMIZED_UPDATES:
				// A running IPR reads it at its next step and its next export.
				SetIprOptimizedUpdates(data.GetInt32() != 0);
				flags |= cinema::DESCFLAGS_SET::PARAM_SET;
				// "Refresh Whole Scene Only on Reload" is greyed out without it.
				cinema::GeUpdateUI();
				return true;

			case PREF_CYCLES_IPR_MANUAL_REFRESH:
				// A running IPR reads it at its next timer tick.
				SetIprManualRefresh(data.GetInt32() != 0);
				flags |= cinema::DESCFLAGS_SET::PARAM_SET;
				return true;

			case PREF_CYCLES_IPR_THREADS_FREE:
				// A running IPR sends it with its next export of the settings (ipr/ipr_controller.cpp).
				SetIprThreadsFree(data.GetInt32());
				flags |= cinema::DESCFLAGS_SET::PARAM_SET;
				return true;

			case PREF_CYCLES_IPR_VIEWPORT:
				// Off, the IPR's scene hook draws nothing from now on, and an IPR in a view stops at its next tick
				// (ipr/viewport_ipr.h).
				SetIprViewport(data.GetInt32() != 0);
				flags |= cinema::DESCFLAGS_SET::PARAM_SET;
				return true;

			case PREF_CYCLES_DEFAULT_ENGINE:
				SetDefaultEngine(data.GetInt32());
				flags |= cinema::DESCFLAGS_SET::PARAM_SET;
				return true;
		}
		const maxon::Int32 map = WordsMapOf(id[0].id);
		if (map != NOTOK)
		{
			// The import window reads them again by itself (GetTextureWordsVersion).
			SetTextureWords(map, data.GetString());
			flags |= cinema::DESCFLAGS_SET::PARAM_SET;
			return true;
		}
		const maxon::Int32 index = id[0].id - PREF_CYCLES_DEVICE_FIRST;
		if (index >= 0 && id[0].id <= PREF_CYCLES_DEVICE_LAST)
		{
			const maxon::BaseArray<CyclesDevice> shown = ShownDevices();
			if (index < shown.GetCount())
				SetDeviceUse(shown[index].id, data.GetInt32() != 0);
			flags |= cinema::DESCFLAGS_SET::PARAM_SET;
			return true;
		}
		return SUPER::SetDParameter(node, id, data, flags);
	}

	virtual cinema::Bool GetDEnabling(const cinema::GeListNode* node, const cinema::DescID& id, const cinema::GeData& data, cinema::DESCFLAGS_ENABLE flags,
		const cinema::BaseContainer* itemdesc) const override
	{
		// "Optimized Live Updates" says how the live updates are sent: without them it does nothing.
		if (id[0].id == PREF_CYCLES_IPR_OPTIMIZED_UPDATES)
			return GetIprLiveUpdates();
		// "Refresh Whole Scene Only on Reload" leaves the steps of the optimized updates as all that is sent.
		if (id[0].id == PREF_CYCLES_IPR_MANUAL_REFRESH)
			return GetIprLiveUpdates() && GetIprOptimizedUpdates();
		return SUPER::GetDEnabling(node, id, data, flags, itemdesc);
	}

	virtual cinema::Bool Message(cinema::GeListNode* node, cinema::Int32 type, void* data) override
	{
		if (type == MSG_DESCRIPTION_COMMAND && data)
		{
			const cinema::DescriptionCommand* const command = static_cast<const cinema::DescriptionCommand*>(data);
			if (command->_descId[0].id == PREF_CYCLES_DETECT)
			{
				if (!DetectAndStoreBlender())
					cinema::MessageDialog(FormatString("No supported Blender was found. Cycles Render needs Blender @; choose its blender.exe by hand.",
						SupportedBlenderVersionsText()));
				cinema::GeUpdateUI();
				return true;
			}
			if (command->_descId[0].id == PREF_CYCLES_FIND_DEVICES)
			{
				// Asks a Blender in the background (about 2 s on the main thread: a button press).
				cinema::StatusSetText("Cycles Render: asking Blender for its devices..."_s);
				const maxon::Result<maxon::String> found = FindDevices();
				cinema::StatusClear();
				if (found == maxon::FAILED)
					cinema::MessageDialog(FormatString("Cycles Render could not ask Blender for its devices: @", found.GetError().GetMessage()));
				cinema::GeUpdateUI();
				return true;
			}
		}
		return SUPER::Message(node, type, data);
	}
};

cinema::Bool RegisterPreferencesPage()
{
	return cinema::PrefsDialogObject::Register(ID_PREFERENCES, PreferencesPage::Alloc, cinema::GeLoadString(IDS_CYCLESRENDER_NAME),
		"Prefscyclesrender"_s, PREFS_RENDERER, 0) != nullptr;
}

} // namespace cyclesrender
