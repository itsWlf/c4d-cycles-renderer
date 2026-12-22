// SPDX-License-Identifier: Apache-2.0
// The Render Settings of Cycles Render, and how they reach Blender.

#ifndef CYCLESRENDER_RENDER_SETTINGS_MAP_H__
#define CYCLESRENDER_RENDER_SETTINGS_MAP_H__

#include "c4d.h"

#include "../scene/scene_exporter.h"
#include "../session/bridge_client.h"

namespace cyclesrender
{

/// A render pass the user can switch on in the Render Settings.
struct RenderPass
{
	maxon::Int32 id;              ///< parameter id (a checkbox) in vpcyclesrender.h
	const maxon::Char* name;      ///< Blender's name of the pass; also the name of the layer in Cinema 4D
	const maxon::Char* property;  ///< the property of Blender's view layer that switches it on
	const maxon::Char* property2 = nullptr;  ///< a second one, where the engines keep the switch in different places
};

/// Every pass there is, in the order of the Render Settings.
maxon::Block<const RenderPass> GetRenderPasses();

/// Writes the default of every setting into a new renderer's container.
void InitRenderSettings(cinema::BaseContainer& data);

//----------------------------------------------------------------------------------------
/// What the menu "Preset" (CYCLES_PRESET) shows: the first render preset of the generated table
/// (tools/make_settings.py, PRESETS) whose every named setting has the preset's value in @p data,
/// else CYCLES_PRESET_CUSTOM. Derived each time, never stored, so that settings saved before the
/// presets existed show the preset they match. A missing setting counts as its default, as it is sent.
//----------------------------------------------------------------------------------------
maxon::Int32 GetMatchingPreset(const cinema::BaseContainer& data);

//----------------------------------------------------------------------------------------
/// Sets every setting the render preset @p preset (a CYCLES_PRESET_ value) names to the preset's
/// value in @p data; the others keep theirs.
/// @return  False for CYCLES_PRESET_CUSTOM or a value no preset has: then nothing changed.
//----------------------------------------------------------------------------------------
maxon::Bool ApplyPreset(cinema::BaseContainer& data, maxon::Int32 preset);

//----------------------------------------------------------------------------------------
/// Sends a `settings` request: engine, device, the document's render colour space, and every
/// setting that maps onto a Blender property (the generated table, render_settings_table.h).
/// @param[out] warnings  Receives what the bridge could not honour, in words for the user.
//----------------------------------------------------------------------------------------
maxon::Result<void> SendRenderSettings(BridgeClient& client, const cinema::BaseContainer& data, const cinema::BaseDocument* doc,
	cinema::BaseThread* cancel, maxon::BaseArray<maxon::String>& warnings);

//----------------------------------------------------------------------------------------
/// Writes the same `settings` request into @p request without sending it. The top-level
/// object is left open, as BridgeClient::Request() expects.
/// @param[in] engineOverride  CYCLES_ENGINE_CYCLES or CYCLES_ENGINE_EEVEE to use that engine
///                            whatever the settings say; NOTOK to follow the settings.
/// @param[in] blenderVersion  The Blender that receives it, as BlenderVersionCode(): a setting it
///                            does not have is left out (named in @p warnings unless it is at its
///                            default or belongs to the engine that does not render). 0: not known, everything is sent.
/// @return                    The engine the request selects.
//----------------------------------------------------------------------------------------
maxon::Int32 WriteRenderSettings(JsonWriter& request, const cinema::BaseContainer& data, const cinema::BaseDocument* doc,
	maxon::Int32 engineOverride, maxon::Int32 blenderVersion, maxon::BaseArray<maxon::String>& warnings);

/// Hides the groups and settings of the engine that is not chosen, and in the Simple layout
/// those marked as advanced. For GetDDescription().
void HideSettingsOfOtherEngine(const cinema::BaseContainer& data, cinema::Description* description);

/// False when the setting depends on another one that is switched off, or on one that is itself disabled so.
/// For GetDEnabling().
maxon::Bool IsSettingEnabled(const cinema::BaseContainer& data, maxon::Int32 id);

/// The Cycles Render settings of the document's active render settings, or the defaults when
/// Cycles Render is not set up there: Blender's, with the engine of the Preferences' Default Engine
/// (prefs/settings.h, GetDefaultEngine), as the renderer has them when it is added.
cinema::BaseContainer GetDocumentRenderSettings(cinema::BaseDocument* doc);

/// Blender's name of the option a setting that chooses one (a CYCLES_..._ choice of the generated
/// table) has in @p data, its default where the value is missing or out of range; nullptr for an
/// id that is no such setting.
const maxon::Char* GetChoiceName(const cinema::BaseContainer& data, maxon::Int32 id);

/// What SetRenderSettingByPath() did.
enum class SETTINGBYPATH
{
	SET,        ///< the setting has the value now
	UNKNOWN,    ///< no setting of the page maps onto the path
	REFUSED     ///< the setting exists and cannot hold the value (an option the page does not list, a text for a number)
} MAXON_ENUM_LIST(SETTINGBYPATH);

//----------------------------------------------------------------------------------------
/// The inverse of WriteRenderSettings() for one value (0.4.0: a Cycles Render Scene's `settings.values`): sets in
/// @p data the setting whose Blender property is @p path ("cycles.samples", relative to Blender's scene), from the value
/// as the protocol carries it: a number or a switch in @p number, or with @p isText an option's name in @p text.
/// "render.motion_blur_shutter" and "render.motion_blur_position" set the page's Shutter and Position, which steer the
/// export and are not sent as properties.
//----------------------------------------------------------------------------------------
SETTINGBYPATH SetRenderSettingByPath(cinema::BaseContainer& data, const maxon::String& path, maxon::Bool isText, maxon::Float64 number,
	const maxon::String& text);

/// The same for a render pass, by the view layer's property that switches it on ("use_pass_z"). False for a property no pass has.
maxon::Bool SetRenderPassByProperty(cinema::BaseContainer& data, const maxon::String& property, maxon::Bool on);

/// The settings that steer the scene export rather than a Blender render property.
ExportSettings GetExportSettings(const cinema::BaseContainer& data, maxon::Int32 width, maxon::Int32 height);

} // namespace cyclesrender

#endif // CYCLESRENDER_RENDER_SETTINGS_MAP_H__
