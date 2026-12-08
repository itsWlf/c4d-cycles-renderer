// SPDX-License-Identifier: Apache-2.0
// The scene saver "Blender (*.blend)" (0.4.0, E2): Cinema 4D lists it under File > Export, and a script reaches it with
// SaveDocument(doc, path, flags, ID_BLEND_SAVER). It does what a final render does up to the render, with a Blender of
// its own: the document exported as a final frame exports it, the render settings sent, then `save_blend`
// (scene/blend_export.h), and that Blender ended (docs/architecture.md, decision 52).

#ifndef CYCLESRENDER_BLEND_SAVER_H__
#define CYCLESRENDER_BLEND_SAVER_H__

#include "c4d.h"
#include "c4d_filterdata.h"
#include "maxon/hashmap.h"

#include "../session/bridge_client.h"
#include "blend_export.h"

namespace cyclesrender
{

/// How ExportBlendDocument exports a document.
struct BlendDocumentOptions
{
	maxon::String path;                  ///< the .blend file to write
	maxon::Bool pack = false;            ///< also pack the user's own pictures and copy the user's volumes beside the file
	maxon::Bool status = false;          ///< the status bar says what happens (main thread only)
	/// The settings: false (the saver's rule) Cycles Render's of the active render data when it is the document's renderer,
	/// else Blender's defaults with the Preferences' Default Engine, which the warnings then say; true (a proxy's file, whose
	/// settings no proxy reads) Cycles Render's stored settings whatever the renderer (GetDocumentRenderSettings), without a
	/// word, and without motion blur and the Vector pass (a proxy shows its file at one moment).
	maxon::Bool proxyFile = false;
	maxon::Bool camera = true;           ///< the document's camera in the file; false: no camera at all (`save_blend` with `camera` false)
	const maxon::HashSet<const cinema::BaseObject*>* only = nullptr;   ///< only what these objects show (ExportSettings::only); nullptr: all
};

//----------------------------------------------------------------------------------------
/// Exports @p copy (a copy of a document, evaluated here as a render evaluates its own: the caller frees it) into a .blend
/// file: opens @p client (a Blender of its own, BRIDGEMODE::FINAL), sends the render settings and the scene as a final
/// frame exports it, with Cinema 4D's names, then `save_blend`. @p client stays open, so that the caller can ask it more
/// before its Shutdown(); an error leaves it to the caller too (destroying it ends Blender). Blocks; main thread.
/// @param[out] warnings  What the export says for the console (what is not translated, the settings used).
//----------------------------------------------------------------------------------------
maxon::Result<BlendExportResult> ExportBlendDocument(BridgeClient& client, cinema::BaseDocument* copy, const BlendDocumentOptions& options,
	maxon::BaseArray<maxon::String>& warnings);

//----------------------------------------------------------------------------------------
/// The scene saver. Its one option, "Pack External Files" (res/description/fcyclesblendexport), is the saver node's
/// own parameter, which Cinema 4D shows in its export settings and keeps in the user's preferences.
///
/// Save() works on a copy of the document it is handed, evaluated as a render evaluates its copy, so the user's
/// document is not changed, not even its caches; it blocks the calling thread (Cinema 4D's main thread from the menu
/// and from SaveDocument) for a Blender's start, the export and the file, and offers no cancel: the SDK hands a saver
/// no thread to test (docs/reference/c4d-sdk.md, "Scene savers").
//----------------------------------------------------------------------------------------
class BlendSaver : public cinema::SceneSaverData
{
	INSTANCEOF(BlendSaver, cinema::SceneSaverData)

public:
	static cinema::NodeData* Alloc() { return NewObjClear(BlendSaver); }

	/// The option's default: off.
	virtual cinema::Bool Init(cinema::GeListNode* node, cinema::Bool isCloneInit) override;

	/// Writes @p doc into the .blend file @p name. A failure is said in the console with its reason and returned as
	/// FILEERROR::WRITE (FILEERROR::OUTOFMEMORY when the document could not be copied).
	virtual cinema::FILEERROR Save(cinema::BaseSceneSaver* node, const cinema::Filename& name, cinema::BaseDocument* doc,
		cinema::SCENEFILTER filterflags) override;
};

/// Registers the saver with Cinema 4D (ID_BLEND_SAVER, suffix "blend"). Called once from PluginStart().
cinema::Bool RegisterBlendSaver();

} // namespace cyclesrender

#endif // CYCLESRENDER_BLEND_SAVER_H__
