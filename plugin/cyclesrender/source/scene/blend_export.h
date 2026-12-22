// SPDX-License-Identifier: Apache-2.0
// A Blender file of the scene a Blender holds: the `save_blend` request (protocol/protocol.md, "Saving a Blender
// file") and its reply, for the IPR window's File > "Export Blender File..." and for a scene saver of Cinema 4D's
// File > Export with a Blender of its own (0.4.0).
//
// The plugin never writes or reads a .blend: Blender writes it, asked through the bridge (docs/architecture.md,
// decision 49). What the plugin adds is what only Cinema 4D knows: the names of the things, the camera the document
// renders through, its resolution, and which folders hold files of the session that do not last.

#ifndef CYCLESRENDER_BLEND_EXPORT_H__
#define CYCLESRENDER_BLEND_EXPORT_H__

#include "c4d.h"
#include "maxon/datadictionary.h"

#include "../session/bridge_client.h"
#include "../session/json_writer.h"
#include "scene_writer.h"

namespace cyclesrender
{

/// What a `save_blend` request asks for.
struct BlendExport
{
	maxon::String path;                            ///< the .blend file to write (replaced when it exists)
	maxon::Bool pack = false;                      ///< also pack the user's own pictures and copy the user's volumes beside the file
	maxon::BaseArray<maxon::String> folders;       ///< folders whose files do not last (SessionFolders): packed, or copied beside
	maxon::String cameraItem;                      ///< the JSON object of a `camera` item: the file's camera; empty: Blender's stays
	maxon::String cameraName;                      ///< what the camera is called in the file
	maxon::Bool noCamera = false;                  ///< the file has no camera at all (`camera` false: a proxy's file, 0.4.0); cameraItem is then ignored
	maxon::Int32 width = 0;                        ///< the file's render resolution; 0: as Blender holds it
	maxon::Int32 height = 0;
	maxon::Float64 pixelAspect = 1.0;              ///< width of a pixel over its height
	const maxon::BaseArray<ItemName>* names = nullptr;   ///< Cinema 4D's names of the items (ItemNames); nullptr: the item ids stay
};

/// What Blender answered.
struct BlendExportResult
{
	maxon::String path;                            ///< the file written
	maxon::BaseArray<maxon::String> files;         ///< the volumes copied into the folder beside it
	maxon::Int packed = 0;                         ///< pictures packed into it
	maxon::Int64 bytes = 0;                        ///< its size
	maxon::Float64 seconds = 0.0;                  ///< what Blender took, from the request to the file
	maxon::BaseArray<maxon::String> warnings;      ///< sentences for the user
};

/// The folders of the plugin whose files do not last: the baked pictures (materials/baked_files.h) and the volume
/// files it writes (volume_export.h).
maxon::Result<void> SessionFolders(maxon::BaseArray<maxon::String>& folders);

//----------------------------------------------------------------------------------------
/// Fills in what the document says of the file: the render resolution and pixel aspect of its active render data,
/// the camera it renders through (FindRenderCamera: the render view's scene camera, else that view's editor
/// camera) as a `camera` item framed for that resolution, and the session's folders. Main thread (it reads the
/// document's views).
/// @param[in] depthOfField  The render setting "Depth of Field" (ExportSettings::depthOfField).
/// @param[in] eevee         Eevee renders and has no panoramic camera (as ExportCamera's).
/// @param[out] what         Its path, packing and names are left as they are.
/// @param[in] autoFocusDistance  Where Octane's auto focus lies for this camera (CameraValues::autoFocus), in document units, as
///                          the last export of the scene found it (SceneExporter::FocusAutomatically); below 0: not known, and
///                          the camera is focused at its tag's focal depth.
//----------------------------------------------------------------------------------------
maxon::Result<void> DescribeDocumentForBlendFile(cinema::BaseDocument* doc, maxon::Bool depthOfField, maxon::Bool eevee, BlendExport& what,
	maxon::Float64 autoFocusDistance = -1.0);

/// Writes the request; its top-level object is left open (BridgeClient::Request adds the id and closes it).
void WriteBlendExportRequest(JsonWriter& request, const BlendExport& what);

/// Reads the reply to a `save_blend` request.
BlendExportResult ReadBlendExportReply(const maxon::DataDictionary& reply);

//----------------------------------------------------------------------------------------
/// Sends the request to @p client and waits for the file: for a Blender of the caller's own, which holds the
/// scene (a scene saver: an export of the document, then this). Blocks for as long as Blender takes, without a
/// cancel (a scene saver is handed no thread to test); the IPR sends it on its worker thread instead
/// (IprController::ExportBlendFile).
//----------------------------------------------------------------------------------------
maxon::Result<BlendExportResult> SaveBlendFile(BridgeClient& client, const BlendExport& what);

/// One line for a status line: "Exported scene.blend (2.4 MB, 1 picture packed, 1 volume copied beside it) in 1.5 s".
maxon::String DescribeBlendExport(const BlendExportResult& result);

} // namespace cyclesrender

#endif // CYCLESRENDER_BLEND_EXPORT_H__
