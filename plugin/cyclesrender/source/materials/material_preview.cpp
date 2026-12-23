// SPDX-License-Identifier: Apache-2.0
// Thumbnails of materials of Cycles nodes, rendered by a Blender of their own
// (material_preview.h).

#include <mutex>

#include "c4d.h"

#include "../prefs/settings.h"
#include "../session/bridge_client.h"
#include "../session/json.h"
#include "cycles_node_material.h"
#include "material_export.h"
#include "material_preview.h"

namespace cyclesrender
{

// The id of the material in the preview Blender: each preview replaces the one before.
static const maxon::Char* const PREVIEW_MATERIAL_ID = "preview_material";
static const maxon::Int PREVIEW_SAMPLES = 32;
// After Blender could not be started (no bridge, it ended at start), it is not tried again for
// this long: Cinema 4D asks for previews often. (No Blender selected is checked before, every time.)
static const maxon::Float64 RETRY_SECONDS = 30.0;
// How long Blender may take over one picture, in seconds. A thumbnail takes about one; a heavy material on a busy
// machine takes longer, and a Blender that has said nothing after this hangs.
static const maxon::Float64 PICTURE_SECONDS = 60.0;

// The Blender of the previews, and what belongs to it.
struct PreviewBlender
{
	BridgeClient client;
	SyncState held;        ///< what it holds: the material and the images of the last preview
	maxon::String path;    ///< the Blender that was started (GetBlenderPathOrDetect)
};

// One Blender for all previews; one preview at a time. A preview takes about a second, so the threads that wait must
// sleep, not spin: hence std::mutex here, where the plugin's locks are otherwise the SDK's (maxon::Spinlock spins).
static std::mutex g_mutex;
static PreviewBlender* g_blender = nullptr;    // guarded by g_mutex
static maxon::Float64 g_failedAt = -1.0e30;    // guarded by g_mutex
static maxon::String g_failure;                // guarded by g_mutex; why Blender could not be started then
static maxon::AtomicBool g_closed;             // set when the plugin is unloaded, before g_mutex is asked for

// The client whose requests a preview is waiting for, so that the plugin's end can stop its Blender, which ends the wait,
// without waiting for g_mutex first. Held for moments only; taken after g_mutex, never before it.
static std::mutex g_waitingMutex;
static BridgeClient* g_waiting = nullptr;      // guarded by g_waitingMutex

maxon::Result<void> MaterialPreview::Prepare(const maxon::GraphModelRef& graph)
{
	iferr_scope;
	// No document: an image a node names is looked for by its full path and in the texture paths.
	MaterialExporter exporter(_writer, nullptr);
	const BlenderInstall blender = GetBlenderInUse();
	exporter.SetBlenderVersion(blender.Code(), blender.versionText);
	WriteCyclesGraphMaterial(exporter, graph, maxon::String(PREVIEW_MATERIAL_ID)) iferr_return;
	_prepared = true;
	return maxon::OK;
}

maxon::Result<void> MaterialPreview::Prepare(cinema::BaseMaterial* material)
{
	iferr_scope;
	// No document, as for a graph: the material is a copy in a scene of Cinema 4D's for previews, whose colour settings are not
	// the document's (measured in 2024: a picture's colours would be read as data).
	MaterialExporter exporter(_writer, nullptr);
	const BlenderInstall blender = GetBlenderInUse();
	exporter.SetBlenderVersion(blender.Code(), blender.versionText);
	maxon::BaseArray<MaterialLayer> layers;
	MaterialLayer layer;
	layer.material = material;
	layers.Append(layer) iferr_return;
	TranslatedMaterial translated;
	exporter.Translate(layers, translated) iferr_return;
	exporter.WriteTranslated(translated, maxon::String(PREVIEW_MATERIAL_ID));
	_prepared = true;
	return maxon::OK;
}

maxon::Result<void> MaterialPreview::Render(maxon::Int size, maxon::BaseArray<maxon::Float32>& pixels, const maxon::JobRef* job, const maxon::AtomicBool* cancelled)
{
	iferr_scope;
	if (!_prepared)
		return maxon::IllegalStateError(MAXON_SOURCE_LOCATION, "the preview was not prepared"_s);
	_prepared = false;   // the writer can send once

	std::lock_guard<std::mutex> guard(g_mutex);
	// Asked again here: while this preview waited for the ones before it, the material may have changed once more.
	if (g_closed.Get() || (job && job->IsCancelled()) || (cancelled && cancelled->Get()))
		return maxon::OperationCancelledError(MAXON_SOURCE_LOCATION);
	// A Blender that has ended, or another one than is chosen now: the material was written for the chosen one's version.
	if (g_blender && (!g_blender->client.IsAlive() || g_blender->path != maxon::String(GetBlenderPathOrDetect().GetString())))
		DeleteObj(g_blender);
	if (!g_blender)
	{
		const maxon::Float64 now = maxon::TimeValue::GetTime().GetSeconds();
		// No Blender that can be started as chosen: said at once and in those words,
		// and looked at again for every preview, so that a Blender chosen meanwhile is used at once.
		const maxon::String problem = GetBlenderProblem();
		if (problem.IsPopulated())
			return maxon::IllegalStateError(MAXON_SOURCE_LOCATION, problem);
		// Another reason (no bridge, Blender ended at start): the same words as the first time, so
		// that the console has one line for it and not a second, vaguer one.
		if (now - g_failedAt < RETRY_SECONDS)
			return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, g_failure);
		g_blender = NewObj(PreviewBlender) iferr_return;
		g_blender->path = maxon::String(GetBlenderPathOrDetect().GetString());
		iferr (g_blender->client.Open(BRIDGEMODE::FINAL))
		{
			DeleteObj(g_blender);
			g_failedAt = now;
			g_failure = err.GetMessage();
			return err;
		}
	}

	{
		std::lock_guard<std::mutex> waiting(g_waitingMutex);
		if (g_closed.Get())
			return maxon::OperationCancelledError(MAXON_SOURCE_LOCATION);
		g_waiting = &g_blender->client;
	}
	// After a request that failed or ran out of time the connection cannot be used any more, or what Blender holds is not
	// known: the next preview then starts a fresh Blender.
	maxon::Bool usable = false;
	finally
	{
		{
			std::lock_guard<std::mutex> waiting(g_waitingMutex);
			g_waiting = nullptr;
		}
		if (!usable)
			DeleteObj(g_blender);
	};

	// The images of earlier previews that this material does not use are removed from Blender with it.
	_writer.KeepChanges(g_blender->held) iferr_return;
	_writer.Send(g_blender->client, nullptr, PICTURE_SECONDS) iferr_return;

	JsonWriter request;
	request.BeginObject();
	request.String("op", "material_preview"_s);
	request.String("material", maxon::String(PREVIEW_MATERIAL_ID));
	request.Int("size", size);
	request.Int("samples", PREVIEW_SAMPLES);
	const BridgeMessage reply = g_blender->client.Request(request, BlobViews(), nullptr, true, PICTURE_SECONDS) iferr_return;
	usable = true;   // Blender answered, be it with an error of the render
	if (!GetJsonBool(reply.header, "ok"_s, false))
	{
		maxon::String text;
		const maxon::Result<maxon::DataDictionary> error = reply.header.Get<maxon::DataDictionary>("error"_s);
		if (error == maxon::OK)
			text = GetJsonString(error.GetValue(), "message"_s);
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, "Blender could not render the preview: "_s + text);
	}

	const maxon::Int blobIndex = maxon::Int(GetJsonInt(reply.header, "pixels"_s, -1));
	const maxon::Int count = size * size * 4;
	if (blobIndex < 0 || blobIndex >= reply.blobs.GetCount() || reply.blobs[blobIndex].GetCount() != count * SIZEOF(maxon::Float32))
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, "Blender's reply holds no preview picture"_s);
	pixels.Resize(count) iferr_return;
	maxon::MemCopyType(reinterpret_cast<maxon::Char*>(pixels.GetFirst()), reply.blobs[blobIndex].GetFirst(), count * SIZEOF(maxon::Float32));
	return maxon::OK;
}

maxon::Bool AreMaterialPreviewsOver()
{
	return g_closed.Get();
}

void FreeMaterialPreviews()
{
	// First: every preview that waits for its turn, or starts now, gives up. Then the one that waits for Blender: with its
	// Blender ended its request fails at once. What can still be waited for below is a Blender that is just starting, which
	// has a limit of its own (BridgeClient::Open).
	g_closed.Set(true);
	{
		std::lock_guard<std::mutex> waiting(g_waitingMutex);
		if (g_waiting)
			g_waiting->KillBlender();
	}
	std::lock_guard<std::mutex> guard(g_mutex);
	DeleteObj(g_blender);   // ends Blender
}

} // namespace cyclesrender
