// SPDX-License-Identifier: Apache-2.0
// The files the Imager's layers read (0.5.0): the picture of a distortion, and the .blend file of a Custom layer, whose
// compositor node groups are effects like the table's.
//
// The plugin never opens a .blend file: "Read File" asks a Blender what the file's groups take (the `blend_effects`
// operation, protocol/protocol.md) and keeps the answer in the layer (IMAGERLAYER_INFO), so that its settings are there when
// the scene is opened without a Blender. The layer stores the group's name as its effect, and the values of the group's
// inputs under numbers made from their identifiers as the table's are (ImagerSettingNumber).

#ifndef CYCLESRENDER_IMAGER_FILE_H__
#define CYCLESRENDER_IMAGER_FILE_H__

#include "c4d.h"

#include "imager_effects.h"

namespace cyclesrender
{

/// The file @p named, as found on disk: looked for as a bitmap's is, as it is named, next to the document, in its "tex"
/// folder, in the search paths. False when none is named or it is not there.
maxon::Bool FindImagerFile(const cinema::BaseDocument* doc, const cinema::Filename& named, cinema::Filename& found);

/// The fields of layer @p layer that hold the name of a file the layer reads as it is set.
maxon::Result<void> GetImagerFileFields(const cinema::BaseContainer& data, maxon::Int32 layer, maxon::BaseArray<maxon::Int32>& fields);

/// Whether the setting under @p field of layer @p layer counts as the layer is set: a distortion by a noise reads no file,
/// one by a file no noise. True for every field of other effects.
maxon::Bool IsImagerSettingUsed(const cinema::BaseContainer& data, maxon::Int32 layer, maxon::Int32 field);

/// The number a layer stores the value of an input under: tools/make_effects.py's setting_number().
maxon::Int32 ImagerSettingNumber(const maxon::String& identifier);

//----------------------------------------------------------------------------------------
/// A node group of a .blend file as an effect like the table's, with the texts its pointers point to. Shared by
/// reference and never changed once made: `effect` points into it.
//----------------------------------------------------------------------------------------
class ImagerFileEffect
{
	MAXON_DISALLOW_COPY_AND_ASSIGN(ImagerFileEffect);

public:
	ImagerFileEffect() = default;

	ImagerEffect effect;		///< of the source IMAGERLAYER_SOURCE_FILE; its name and label are the group's

	/// The group @p name as layer @p layer's IMAGERLAYER_INFO describes it, or nullptr when it does not (the file was never
	/// read, or has no such group that can be used). Colours are given as @p doc stores them.
	static maxon::Result<maxon::StrongRef<ImagerFileEffect>> Read(const cinema::BaseContainer& data, maxon::Int32 layer, const maxon::String& name,
		const cinema::BaseDocument* doc);

private:
	maxon::Result<const maxon::Char*> Keep(const maxon::String& text);

	maxon::BaseArray<ImagerSetting> _settings;
	maxon::BaseArray<maxon::BaseArray<maxon::Char>> _texts;
};
using ImagerFileEffectRef = maxon::StrongRef<ImagerFileEffect>;

/// Whether layer @p layer takes its effect from a .blend file.
maxon::Bool IsImagerFileLayer(const cinema::BaseContainer& data, maxon::Int32 layer);

/// The entries of the menu "Group" of such a layer: the file's groups that can be used, and the layer's own when it is not
/// among them. A value is a number made from the group's name, 0 none.
void FillImagerGroups(const cinema::BaseContainer& data, maxon::Int32 layer, cinema::BaseContainer& cycle);
maxon::Int32 GetImagerGroup(const cinema::BaseContainer& data, maxon::Int32 layer);
/// Gives the layer the group @p choice stands for (ChangeImagerLayerEffect).
/// @return  The layer's number now, or 0 when nothing changed.
maxon::Int32 SetImagerGroup(cinema::BaseList2D* tag, maxon::Int32 layer, maxon::Int32 choice);

/// The line under "Read File": what was read and by which Blender, what cannot be used, and whether it still describes the file.
maxon::String DescribeImagerFile(const cinema::BaseList2D* tag, maxon::Int32 layer);

//----------------------------------------------------------------------------------------
/// Asks a Blender what the layer's file offers and stores the answer in the layer, in one undo step: starts a Blender in the
/// background (about 2 s), as the Cycles Proxy does (scene/proxy_export.h, ReadProxyFile). Blocks: for the layer's
/// button, on the main thread. The values of the chosen group's inputs stay where identifier, name and kind are
/// what they were; the others get the group's defaults. What cannot be used, and why, is named in the console.
/// @return  What was read, in a sentence for the status bar.
//----------------------------------------------------------------------------------------
maxon::Result<maxon::String> ReadImagerFile(cinema::BaseList2D* tag, maxon::Int32 layer);

} // namespace cyclesrender

#endif // CYCLESRENDER_IMAGER_FILE_H__
