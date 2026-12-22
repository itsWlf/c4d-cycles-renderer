// SPDX-License-Identifier: Apache-2.0
// The scene saver "Blender (*.blend)" (blend_saver.h).

#include "c4d.h"
#include "c4d_resource.h"
#include "c4d_symbols.h"
#include "drendersettings.h"
#include "maxon/timevalue.h"

#include "fcyclesblendexport.h"
#include "vpcyclesrender.h"

#include "../ids.h"
#include "../prefs/settings.h"
#include "../session/bridge_client.h"
#include "../videopost/cycles_videopost.h"
#include "../videopost/render_settings_map.h"
#include "blend_export.h"
#include "blend_saver.h"
#include "camera_export.h"
#include "scene_exporter.h"
#include "scene_writer.h"

// The renderer's development setting (videopost/cycles_videopost.cpp): with it the saver also says on which thread it
// was called and what it was handed, for tests and measurements.
extern maxon::Bool g_cyclesRenderLogCalls;

namespace cyclesrender
{

cinema::Bool BlendSaver::Init(cinema::GeListNode* node, cinema::Bool isCloneInit)
{
	if (!node)
		return false;
	if (!isCloneInit)
		static_cast<cinema::BaseList2D*>(node)->GetDataInstanceRef().SetBool(CYCLESBLENDEXPORT_PACK, false);
	return true;
}

// The render settings the file gets: Cycles Render's of the document's active render data when it is the document's
// renderer, otherwise Blender's defaults with the Preferences' Default Engine, as the renderer added anew has them.
static cinema::BaseContainer SaverRenderSettings(cinema::BaseDocument* doc, maxon::Bool& documentsOwn)
{
	const cinema::RenderData* const renderData = doc->GetActiveRenderData();
	documentsOwn = renderData && renderData->GetDataInstanceRef().GetInt32(RDATA_RENDERENGINE) == ID_CYCLES_VIDEOPOST;
	if (documentsOwn)
		return GetDocumentRenderSettings(doc);
	cinema::BaseContainer defaults;
	InitRenderSettings(defaults);
	defaults.SetInt32(CYCLES_ENGINE, GetDefaultEngine());
	return defaults;
}

// How many generators among the document's objects have a cache, of how many (for the log of what a saver is handed).
static void CountCaches(const cinema::BaseObject* object, maxon::Int& generators, maxon::Int& cached)
{
	for (; object; object = object->GetNext())
	{
		if (object->GetInfo() & OBJECT_GENERATOR)
		{
			++generators;
			if (const_cast<cinema::BaseObject*>(object)->GetCache())
				++cached;
		}
		CountCaches(object->GetDown(), generators, cached);
	}
}

// The status bar, where the caller allows it and only from the main thread.
static void Status(maxon::Bool shown, const maxon::String& text)
{
	if (!shown || !cinema::GeIsMainThread())
		return;
	if (text.IsEmpty())
	{
		cinema::StatusClear();
	}
	else
	{
		cinema::StatusSetText(text);
		cinema::StatusSetSpin();
	}
}

maxon::Result<BlendExportResult> ExportBlendDocument(BridgeClient& client, cinema::BaseDocument* copy, const BlendDocumentOptions& options,
	maxon::BaseArray<maxon::String>& warnings)
{
	iferr_scope;
	const maxon::String file = cinema::Filename(options.path).GetFileString();
	const maxon::Bool status = options.status;

	maxon::Bool documentsOwn = true;
	const cinema::BaseContainer settings = options.proxyFile ? GetDocumentRenderSettings(copy) : SaverRenderSettings(copy, documentsOwn);
	if (!documentsOwn)
	{
		warnings.Append(FormatString("Cycles Render is not the document's renderer: the file gets Blender's default render settings with @ "
			"(Preferences > Renderer > Cycles Render, Default Engine).", settings.GetInt32(CYCLES_ENGINE) == CYCLES_ENGINE_EEVEE ? "Eevee"_s : "Cycles"_s)) iferr_return;
	}

	// The caller's Blender: ended at once by the caller's client if anything below fails.
	Status(status, FormatString("Cycles Render: exporting @, starting Blender...", file));
	client.Open(BRIDGEMODE::FINAL) iferr_return;
	SendRenderSettings(client, settings, copy, nullptr, warnings) iferr_return;

	// The file's camera, resolution and the session's folders; the camera item itself is the export's own below, with
	// its motion, so the request carries only its name.
	const maxon::Bool eevee = settings.GetInt32(CYCLES_ENGINE, CYCLES_ENGINE_CYCLES) == CYCLES_ENGINE_EEVEE;
	BlendExport what;
	what.path = options.path;
	what.pack = options.pack;
	ExportSettings exportSettings = GetExportSettings(settings, 1, 1);
	DescribeDocumentForBlendFile(copy, exportSettings.depthOfField, eevee && client.GetBlenderVersion() < EEVEE_PANORAMA_VERSION, what) iferr_return;
	const maxon::String cameraName = what.cameraItem.IsPopulated() && options.camera ? what.cameraName : maxon::String();
	what.cameraItem = maxon::String();
	what.cameraName = maxon::String();
	what.noCamera = !options.camera;

	// The scene as a final frame exports it: the same settings, the same evaluations, the camera written.
	Status(status, FormatString("Cycles Render: exporting @, the scene...", file));
	exportSettings = GetExportSettings(settings, what.width, what.height);
	exportSettings.pixelAspect = what.pixelAspect;
	exportSettings.blenderVersion = client.GetBlenderVersion();
	exportSettings.blenderVersionText = client.GetBlenderVersionText();
	exportSettings.writeCamera = options.camera;
	exportSettings.only = options.only;
	if (options.proxyFile)
		exportSettings.motionBlur = false;
	maxon::BaseArray<ItemName> names;
	{
		SceneWriter writer(true);
		WriteFinalScene(copy, exportSettings, !options.proxyFile && settings.GetBool(CYCLES_PASS_VECTOR, false), true, nullptr, writer) iferr_return;
		// The exporter's own notes first, so that they are said even when sending fails. What Blender answers the scene
		// with (a file it does not find, a colour space it does not know) Send adds to the writer after them: those follow,
		// as a render reports them.
		const maxon::Int exportersOwn = writer.GetWarnings().GetCount();
		for (const maxon::String& warning : writer.GetWarnings())
		{
			warnings.Append(warning) iferr_return;
		}
		writer.GetItemNames(names) iferr_return;
		writer.Send(client, nullptr) iferr_return;
		for (maxon::Int i = exportersOwn; i < writer.GetWarnings().GetCount(); ++i)
		{
			warnings.Append(writer.GetWarnings()[i]) iferr_return;
		}
	}
	if (cameraName.IsPopulated())
	{
		ItemName& camera = names.Append() iferr_return;
		camera.id = "camera"_s;
		camera.name = cameraName;
	}
	what.names = &names;

	Status(status, FormatString("Cycles Render: exporting @, Blender writes the file...", file));
	return SaveBlendFile(client, what);
}

// The whole export of @p copy (the saver's copy of the document): a Blender of its own, the scene, the settings, the file; that Blender ended.
static maxon::Result<BlendExportResult> ExportDocument(cinema::BaseDocument* copy, const maxon::String& path, maxon::Bool pack, maxon::Bool status,
	maxon::BaseArray<maxon::String>& warnings)
{
	iferr_scope;
	BlendDocumentOptions options;
	options.path = path;
	options.pack = pack;
	options.status = status;
	BridgeClient client;
	BlendExportResult result = ExportBlendDocument(client, copy, options, warnings) iferr_return;
	// The file is written: a Blender that is slow to quit, and is stopped for it, does not make the export a failure.
	client.Shutdown() iferr_ignore("The file is written, and the client ends its Blender either way.");
	return result;
}

cinema::FILEERROR BlendSaver::Save(cinema::BaseSceneSaver* node, const cinema::Filename& name, cinema::BaseDocument* doc, cinema::SCENEFILTER filterflags)
{
	if (!node || !doc)
		return cinema::FILEERROR::INVALID;
	const maxon::Float64 started = maxon::TimeValue::GetTime().GetSeconds();
	const maxon::Bool status = (filterflags & cinema::SCENEFILTER::PROGRESSALLOWED) != cinema::SCENEFILTER::NONE;
	if (g_cyclesRenderLogCalls)
	{
		maxon::Int generators = 0;
		maxon::Int cached = 0;
		CountCaches(doc->GetFirstObject(), generators, cached);
		ApplicationOutput("Cycles Render export: main thread=@ active document=@ generators=@ cached=@ flags=@ changed=@",
			cinema::GeIsMainThread(), doc == cinema::GetActiveDocument(), generators, cached, maxon::Int64(filterflags), doc->GetChanged());
	}

	maxon::String path = name.GetString();
	if (!path.ToLower().EndsWith(".blend"_s))
		path += ".blend"_s;

	// No Blender that can be started: said in the words a render uses.
	const maxon::String problem = GetBlenderProblem();
	if (problem.IsPopulated())
	{
		ApplicationOutput("Cycles Render: the Blender file @ could not be exported. @", path, problem);
		return cinema::FILEERROR::WRITE;
	}

	const maxon::Bool pack = node->GetDataInstanceRef().GetBool(CYCLESBLENDEXPORT_PACK, false);
	maxon::BaseArray<maxon::String> warnings;
	// A render works on a copy of the document, evaluated for the render: so does the saver. The user's document keeps
	// its caches and its changed flag, and nothing of an evaluation for the render (render-time subdivision, the moments
	// of the shutter) reaches it.
	cinema::BaseDocument* copy = static_cast<cinema::BaseDocument*>(doc->GetClone(cinema::COPYFLAGS::NONE, nullptr));
	if (!copy)
	{
		ApplicationOutput("Cycles Render: the Blender file @ could not be exported: the document could not be copied.", path);
		return cinema::FILEERROR::OUTOFMEMORY;
	}
	maxon::Result<BlendExportResult> exported = ExportDocument(copy, path, pack, status, warnings);
	cinema::BaseDocument::Free(copy);
	Status(status, maxon::String());
	for (const maxon::String& warning : warnings)
		ApplicationOutput("Cycles Render: @", warning);
	if (exported == maxon::FAILED)
	{
		ApplicationOutput("Cycles Render: the Blender file @ could not be exported. @", path, exported.GetError().GetMessage());
		return cinema::FILEERROR::WRITE;
	}
	const BlendExportResult& result = exported.GetValue();
	const maxon::Float64 seconds = maxon::TimeValue::GetTime().GetSeconds() - started;
	ApplicationOutput("Cycles Render: @; @ s in all (@)", DescribeBlendExport(result), maxon::String::FloatToString(seconds, 1, 1), result.path);
	for (const maxon::String& copied : result.files)
		ApplicationOutput("Cycles Render: copied beside the file: @", copied);
	for (const maxon::String& warning : result.warnings)
		ApplicationOutput("Cycles Render: @", warning);
	return cinema::FILEERROR::NONE;
}

cinema::Bool RegisterBlendSaver()
{
	return cinema::RegisterSceneSaverPlugin(ID_BLEND_SAVER, cinema::GeLoadString(IDS_BLEND_SAVER_NAME), 0, BlendSaver::Alloc,
		"fcyclesblendexport"_s, "blend"_s);
}

} // namespace cyclesrender
