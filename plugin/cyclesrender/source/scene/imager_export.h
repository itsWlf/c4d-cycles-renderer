// SPDX-License-Identifier: Apache-2.0
// The effects of a camera's Cycles Camera tag (its Imager tab), with the camera's exposure before them
// (the tag's Color tab, a Redshift camera's own, the Octane Camera tag's Imager), as a `compositor` item: a node graph in
// Blender's own names, as materials are sent (protocol/protocol.md, "The compositor").

#ifndef CYCLESRENDER_IMAGER_EXPORT_H__
#define CYCLESRENDER_IMAGER_EXPORT_H__

#include "c4d.h"

#include "../tags/imager_effects.h"
#include "../tags/imager_file.h"
#include "document_colors.h"
#include "octane_camera.h"
#include "redshift_camera.h"
#include "scene_writer.h"

namespace cyclesrender
{

/// The id of the one `compositor` item: the camera that renders decides whose effects it holds.
maxon::String ImagerItemId();

/// The Color tab's corrections after the exposure (0.3.0, the controls of OctaneRender's camera Imager), applied in
/// this order to the scene-linear picture (scene/imager_built.cpp, BuildCameraColor; docs/architecture.md, decision 48).
/// Each is at the value that changes nothing by default.
struct CameraColor
{
	maxon::Float64 highlightCompression = 0.0;	///< 0 to 1: the colour times (1 - c) + c / (1 + L), L its luminance
	maxon::Float64 gamma = 1.0;									///< 0.1 to 32: every channel above 0 to the power 1 / gamma
	maxon::Float64 saturation = 1.0;						///< 0 to 4: every channel L + s (c - L), at least 0
	maxon::Float64 saturateToWhite = 0.0;				///< 0 to 1: towards (m, m, m) by w (1 - 1 / m) where the largest channel m passes 1

	/// True when every control is at the value that changes nothing: then no node is made for them.
	maxon::Bool IsNeutral() const { return highlightCompression == 0.0 && gamma == 1.0 && saturation == 1.0 && saturateToWhite == 0.0; }
};

//----------------------------------------------------------------------------------------
/// What the exporter reads of a camera's picture: the exposure applied first (the Color tab of its
/// Cycles Camera tag and, for a Redshift camera, Redshift's own exposure: their stops add, so their
/// factors multiply), then the Color tab's other corrections (CameraColor), then the Imager tab's layers that are switched on, in the order they are
/// applied (the list's bottom layer first, its top layer last, as Cinema 4D's field lists apply
/// theirs). Kept apart from the tag, like CameraValues, so that the IPR can go on rendering through
/// a camera as it was (its camera lock).
//----------------------------------------------------------------------------------------
struct ImagerChain
{
	struct Layer
	{
		const ImagerEffect* effect = nullptr;	///< never nullptr in a chain that was read
		maxon::String name;										///< the layer's name, for the warnings
		maxon::Float64 opacity = 1.0;					///< 0 to 1
		maxon::Int firstValue = 0;						///< its values in `values`: one per setting of the effect, in the table's order
		ImagerFileEffectRef file;							///< keeps `effect` alive when it is a node group of a .blend file (0.5.0)
		maxon::String path;										///< that file, as found on disk
		maxon::String stamp;									///< and its date (ProxyFileStamp): another one has Blender read it anew
		maxon::Int32 engine = 0;							///< IMAGERLAYER_ENGINE_BOTH, _CYCLES or _EEVEE: where it applies
	};

	struct Value
	{
		maxon::Float64 number[3] = { 0.0, 0.0, 0.0 };	///< a number, a switch (0 or 1), a colour or a vector
		maxon::Int32 option = 0;											///< a menu: the index of the chosen option in the table
		maxon::String file;														///< a file (0.5.0): as the layer names it; empty when none is chosen
		maxon::String path;														///< and as it was found on disk, absolute; empty when it was not
		maxon::String stamp;													///< its date (ProxyFileStamp)
	};

	maxon::BaseArray<Layer> layers;
	maxon::BaseArray<Value> values;
	/// Layers the plugin cannot send (an effect this version of the plugin does not know): the names, for a warning each.
	maxon::BaseArray<maxon::String> unknown;
	/// The camera's exposure in stops, applied to the scene-linear picture before the layers and before
	/// the view: the Color tab's (CYCLESCAMERA_COLOR_EXPOSURE) plus a Redshift camera's (ReadRedshiftExposure) plus the
	/// Octane Camera tag's Imager's (ReadOctaneImager, log2 of its factor) plus Cycles 4D's cyCamera tag's (log2 of its Exposure). It
	/// does not depend on the Imager tab's switch.
	maxon::Float64 exposure = 0.0;
	/// The Octane Camera tag's Imager after the exposure (0.4.0): before the Color tab's corrections, so that the Cycles
	/// Camera tag acts on Octane's look as Redshift's layers come before the tag's own (docs/architecture.md, decision 39).
	OctaneImagerColor octane;
	/// The Color tab's corrections after the exposure, before Redshift's layers and the tag's own; also independent of
	/// the Imager tab's switch.
	CameraColor color;
	/// What of the camera's picture settings is not translated (a Redshift camera's LUT, say; a Custom layer without an effect
	/// or whose file is not there): a warning each.
	maxon::BaseArray<maxon::String> notes;
	/// How many of the first layers were made from the Octane Camera tag's post processing (ReadOctanePost, 0.4.0): they are
	/// built after the exposure and before the Octane Imager's corrections (Octane's order, measured), in linear Rec.709.
	maxon::Int octaneLayers = 0;
	/// How many of the layers after those were made from Redshift's settings (ReadRedshiftEffects), and whether Redshift's
	/// rendering space (its setting 1502) is ACEScg. In a document with Basic colour management, where Blender works in
	/// linear Rec.709, those layers then calculate in ACEScg as Redshift does there (measured: 0.3.0; the
	/// tone mapping per channel, by luminance and its saturation, and the white point, ExportImager).
	maxon::Int redshiftLayers = 0;
	maxon::Bool redshiftAcescg = false;

	maxon::Bool IsEmpty() const
	{
		return layers.IsEmpty() && unknown.IsEmpty() && exposure == 0.0 && octane.IsNeutral() && color.IsNeutral() && notes.IsEmpty();
	}
	maxon::Result<void> CopyFrom(const ImagerChain& other);

	/// One value of a layer the plugin makes itself (a translated effect), by the setting's identifier.
	struct Given
	{
		const maxon::Char* identifier;
		maxon::Float64 number[3];
		const maxon::Char* option;			///< a menu's option, Blender's name; nullptr for a number
	};

	/// Appends a layer of the table's effect @p effectName of source @p source (IMAGERLAYER_SOURCE_...), applied
	/// in both engines at full opacity: the table's defaults, and @p given for the settings it names. When the table has
	/// no such effect (an error of the plugin's own: none is ever asked for that is not there) @p name goes to `unknown`.
	maxon::Result<void> AppendLayer(const maxon::Char* effectName, maxon::Int32 source, const maxon::String& name,
		std::initializer_list<Given> given);

	/// Reads the exposure and the Imager tab of @p camera. Empty for a camera without exposure and
	/// without a layer that is switched on (no Cycles Camera tag, or its Imager tab switched off).
	/// What Redshift does to the picture of this camera is translated first, as far as @p redshift says (the
	/// Render Settings' "Scene Translation" > "Redshift"; all of it by default): its exposure, and as layers
	/// before the tag's own (scene/redshift_camera.h, ReadRedshiftEffects). So is the Octane Camera tag's Imager while
	/// @p octane is on (the Render Settings' "Scene Translation" > "Octane", "Camera Imager"; scene/octane_camera.h) and its post
	/// processing while @p octanePost is on ("Camera Post Processing"; ReadOctanePost), as the first layers. Cycles 4D's cyCamera tag's
	/// Exposure while @p cycles4d is on ("Scene Translation" > "Cycles 4D", "Camera and Object Tags"; 0.4.0: log2 of its factor,
	/// scene/cycles4d_tags.h) adds its stops to the exposure.
	static maxon::Result<ImagerChain> Read(const cinema::BaseObject* camera, const RedshiftTranslation& redshift = RedshiftTranslation(),
		maxon::Bool octane = true, maxon::Bool octanePost = true, maxon::Bool cycles4d = true);
};

/// What renders the picture the `compositor` item is for.
struct ImagerTarget
{
	maxon::Int32 blenderVersion = 0;	///< the Blender in use, a BlenderVersionCode()
	maxon::Bool eevee = false;				///< Eevee renders (else Cycles): a layer for the other engine is left out
	maxon::Bool viewport = false;			///< the IPR's viewport (else a final frame): what its compositor is given differs
	maxon::Int32 frame = 0;						///< the document's frame: an animated grain is another one on every frame
};

//----------------------------------------------------------------------------------------
/// Writes @p chain as the `compositor` item: the rendered picture, then the camera's exposure (an
/// Exposure node, there at 0 stops too, so that another exposure is another value and never another
/// graph), then the layers of Octane's post processing (in linear Rec.709), then the Octane Imager's corrections (all of them
/// while one is not neutral), then the Color tab's other corrections (all four, when one of them is not neutral, so that
/// another value of one of them is never another graph; none while all are neutral), then per layer the effect and a Mix by the layer's opacity
/// (Redshift's layers first, in a document with Basic colour management converted into ACEScg before them and back after them), then the output.
/// The item names the frame (`frame`, 0.5.0) while an effect of Blender's or a file's may read it.
/// A layer for the other engine than @p target's is left out, as if it were switched off.
/// What the Blender in use (@p target's blenderVersion) does not have is left out and
/// named in a warning: an effect, a setting that is not at its default, a menu's option.
/// @return  False when nothing was written (no exposure, neutral corrections and no layer this Blender has): the picture
///          is the render.
///          In a request of some items only, the caller then names the item for removal.
//----------------------------------------------------------------------------------------
maxon::Result<maxon::Bool> ExportImager(SceneWriter& writer, const ImagerChain& chain, const DocumentColors& colors, const ImagerTarget& target);

} // namespace cyclesrender

#endif // CYCLESRENDER_IMAGER_EXPORT_H__
