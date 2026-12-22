// SPDX-License-Identifier: Apache-2.0
// The `save_blend` request and its reply (blend_export.h).

#include "c4d.h"

#include "../materials/baked_files.h"
#include "../session/json.h"
#include "../videopost/output_settings.h"
#include "../videopost/render_settings_map.h"
#include "blend_export.h"
#include "camera_export.h"
#include "coords.h"
#include "volume_export.h"

namespace cyclesrender
{

maxon::Result<void> SessionFolders(maxon::BaseArray<maxon::String>& folders)
{
	iferr_scope;
	folders.Append(GetBakedFilesRoot().GetString()) iferr_return;
	folders.Append(GetVolumeFilesFolder().GetString()) iferr_return;
	return maxon::OK;
}

maxon::Result<void> DescribeDocumentForBlendFile(cinema::BaseDocument* doc, maxon::Bool depthOfField, maxon::Bool eevee, BlendExport& what,
	maxon::Float64 autoFocusDistance)
{
	iferr_scope;
	what.width = 1280;
	what.height = 720;
	what.pixelAspect = 1.0;
	if (const cinema::RenderData* const renderData = doc->GetActiveRenderData())
	{
		const cinema::BaseContainer& data = renderData->GetDataInstanceRef();
		what.width = maxon::Max(maxon::Int32(1), data.GetInt32(RDATA_XRES, what.width));
		what.height = maxon::Max(maxon::Int32(1), data.GetInt32(RDATA_YRES, what.height));
		what.pixelAspect = GetPixelAspect(data);
	}

	// The camera of the document as a final frame has it: the whole picture is the camera's.
	what.cameraItem = maxon::String();
	what.cameraName = maxon::String();
	if (const cinema::BaseObject* const object = FindRenderCamera(doc))
	{
		// Read as the renders read it: Cycles 4D's camera tag only while the Render Settings' "Camera and Object Tags" is on.
		const ExportSettings settings = GetExportSettings(GetDocumentRenderSettings(doc), what.width, what.height);
		CameraValues camera = CameraValues::Read(object, settings.cycles4dTags);
		if (camera.autoFocus && autoFocusDistance >= 0.0)
			camera.focusDistance = autoFocusDistance;
		SceneWriter writer(false);
		ExportCamera(writer, Coords::FromDocument(doc), camera, depthOfField, eevee, CameraFraming::Full(what.width, what.height, what.pixelAspect)) iferr_return;
		// "[{...}]": the one item's object.
		const maxon::String items = writer.GetItemsJson("camera");
		if (items.GetLength() > 2)
			what.cameraItem = items.GetPart(1, items.GetLength() - 2);
		what.cameraName = camera.name.IsPopulated() ? camera.name : "Camera"_s;
	}

	what.folders.Reset();
	SessionFolders(what.folders) iferr_return;
	return maxon::OK;
}

void WriteBlendExportRequest(JsonWriter& request, const BlendExport& what)
{
	request.BeginObject();
	request.String("op", "save_blend"_s);
	request.String("path", what.path);
	if (what.pack)
		request.Bool("pack", true);
	request.BeginArray("folders");
	for (const maxon::String& folder : what.folders)
		request.String(nullptr, folder);
	request.EndArray();
	if (what.noCamera)
		request.Bool("camera", false);
	else if (what.cameraItem.IsPopulated())
		request.Raw("camera", what.cameraItem);
	if (what.width > 0 && what.height > 0)
	{
		request.Int("width", what.width);
		request.Int("height", what.height);
		request.Float("pixel_aspect", what.pixelAspect);
	}
	// The names as one object, item id to name, in the order the items were written: Blender makes a repeated name
	// unique in that order. The camera's item is the one the request carries ("camera", camera_export.cpp).
	maxon::String names = "{"_s;
	if (what.names)
	{
		for (const ItemName& entry : *what.names)
			names += (names.GetLength() > 1 ? ","_s : ""_s) + JsonQuoted(entry.id) + ":"_s + JsonQuoted(entry.name);
	}
	if (!what.noCamera && what.cameraItem.IsPopulated() && what.cameraName.IsPopulated())
		names += (names.GetLength() > 1 ? ","_s : ""_s) + JsonQuoted("camera"_s) + ":"_s + JsonQuoted(what.cameraName);
	request.Raw("names", names + "}"_s);
}

BlendExportResult ReadBlendExportReply(const maxon::DataDictionary& reply)
{
	BlendExportResult result;
	result.path = GetJsonString(reply, "path"_s);
	result.files = GetJsonStrings(reply, "files"_s);
	result.packed = GetJsonStrings(reply, "packed"_s).GetCount();
	result.bytes = GetJsonInt(reply, "bytes"_s, 0);
	result.seconds = GetJsonFloat(reply, "seconds"_s, 0.0);
	result.warnings = GetJsonStrings(reply, "warnings"_s);
	return result;
}

maxon::Result<BlendExportResult> SaveBlendFile(BridgeClient& client, const BlendExport& what)
{
	iferr_scope;
	JsonWriter request;
	WriteBlendExportRequest(request, what);
	const BridgeMessage reply = client.Request(request) iferr_return;
	return ReadBlendExportReply(reply.header);
}

// "2.4 MB", "612 KB".
static maxon::String SizeText(maxon::Int64 bytes)
{
	const maxon::Float64 megabytes = maxon::Float64(bytes) / (1024.0 * 1024.0);
	if (megabytes >= 1.0)
		return maxon::String::FloatToString(megabytes, 1, 1) + " MB"_s;
	return maxon::String::IntToString(maxon::Int64(maxon::Float64(bytes) / 1024.0 + 0.5)) + " KB"_s;
}

maxon::String DescribeBlendExport(const BlendExportResult& result)
{
	const maxon::String file = cinema::Filename(result.path).GetFileString();
	maxon::String details = SizeText(result.bytes);
	if (result.packed > 0)
		details += FormatString(", @ picture@ packed", result.packed, result.packed == 1 ? ""_s : "s"_s);
	if (!result.files.IsEmpty())
		details += FormatString(", @ volume@ copied beside it", result.files.GetCount(), result.files.GetCount() == 1 ? ""_s : "s"_s);
	maxon::String text = FormatString("Exported @ (@) in @ s", file, details, maxon::String::FloatToString(result.seconds, 1, 1));
	if (!result.warnings.IsEmpty())
		text += FormatString("; @ warning@ in the console", result.warnings.GetCount(), result.warnings.GetCount() == 1 ? ""_s : "s"_s);
	return text;
}

} // namespace cyclesrender
