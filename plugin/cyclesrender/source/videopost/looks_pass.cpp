// SPDX-License-Identifier: Apache-2.0
// Magic Bullet Looks on a picture that is rendered already (looks_pass.h).
// In progress (0.5.0): built and measured with another post effect in its place, not yet tried with Magic Bullet Looks
// itself (docs/roadmap.md, "Planned features").

#include "c4d.h"
#include "c4d_videopostdata.h"
#include "ddoc.h"
#include "drendersettings.h"
#include "maxon/configuration.h"

#include "../ids.h"
#include "../scene/document_colors.h"
#include "../sdk_compat.h"
#include "looks_pass.h"

// For tests on a machine without Magic Bullet Looks: another post effect takes its place.
MAXON_CONFIGURATION_INT(g_cyclesRenderLookEffect, VPMagicBulletLooks, 0, maxon::LIMIT<maxon::Int32>::MAX, maxon::CONFIGURATION_CATEGORY::DEVELOPMENT,
	"Cycles Render: the plugin id of the post effect the IPR applies to its picture (Magic Bullet Looks).");

namespace cyclesrender
{

// In the container of the small document's renderer: which picture it stands for. The document is never saved or shown, so
// this is no parameter; the number lies outside the description's.
static const cinema::Int32 PASS_TICKET = 900001;

// The pictures of the passes that are running, by ticket.
struct RunningPass
{
	maxon::Int32 ticket = 0;
	const maxon::BaseArray<maxon::Float32>* picture = nullptr;
};
static maxon::Spinlock g_passLock;
static maxon::BaseArray<RunningPass> g_passes;
static maxon::Int32 g_lastTicket = 0;

const maxon::BaseArray<maxon::Float32>* GetPictureOfPass(const cinema::BaseContainer& settings)
{
	const maxon::Int32 ticket = settings.GetInt32(PASS_TICKET, 0);
	if (ticket == 0)
		return nullptr;
	maxon::ScopedLock guard(g_passLock);
	for (const RunningPass& pass : g_passes)
	{
		if (pass.ticket == ticket)
			return pass.picture;
	}
	return nullptr;
}

LooksPass::~LooksPass()
{
	cinema::BaseDocument::Free(_doc);
}

const cinema::BaseVideoPost* LooksPass::FindLook(const cinema::BaseDocument* doc)
{
	const cinema::RenderData* const renderData = doc ? const_cast<cinema::BaseDocument*>(doc)->GetActiveRenderData() : nullptr;
	for (const cinema::BaseVideoPost* post = renderData ? FirstVideoPost(renderData) : nullptr; post; post = post->GetNext())
	{
		if (post->GetType() == cinema::Int32(g_cyclesRenderLookEffect) && !post->GetBit(BIT_VPDISABLED))
			return post;
	}
	return nullptr;
}

maxon::Result<void> LooksPass::Prepare(cinema::BaseDocument* doc)
{
	iferr_scope;

	const cinema::BaseVideoPost* const look = FindLook(doc);
	if (!look)
		return maxon::IllegalArgumentError(MAXON_SOURCE_LOCATION, "the render settings hold no look"_s);

	cinema::BaseDocument::Free(_doc);
	_doc = cinema::BaseDocument::Alloc();
	if (!_doc)
		return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
	cinema::BaseDocument::CopyLinearWorkflow(doc, _doc, false);
	_doc->UpdateOcioColorSpaces();
	// The time counts for a look with something animated, such as grain.
	_doc->SetTime(doc->GetTime());

	cinema::RenderData* const renderData = _doc->GetActiveRenderData();
	if (!renderData)
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, "a new document without render settings"_s);
	// Only the look and the renderer: what the installation adds to new render settings goes.
	while (cinema::BaseVideoPost* post = renderData->GetFirstVideoPost())
	{
		post->Remove();
		cinema::BaseVideoPost::Free(post);
	}
	cinema::BaseVideoPost* const renderer = cinema::BaseVideoPost::Alloc(ID_CYCLES_VIDEOPOST);
	if (!renderer)
		return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
	renderData->InsertVideoPostLast(renderer);
	cinema::BaseVideoPost* const copy = static_cast<cinema::BaseVideoPost*>(const_cast<cinema::BaseVideoPost*>(look)->GetClone(cinema::COPYFLAGS::NONE, nullptr));
	if (!copy)
		return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
	renderData->InsertVideoPostLast(copy);

	cinema::BaseContainer& data = renderData->GetDataInstanceRef();
	data.SetInt32(RDATA_RENDERENGINE, ID_CYCLES_VIDEOPOST);
	data.SetInt32(RDATA_FRAMESEQUENCE, RDATA_FRAMESEQUENCE_CURRENTFRAME);
	data.SetBool(RDATA_GLOBALSAVE, false);
	data.SetBool(RDATA_SAVEIMAGE, false);
	data.SetBool(RDATA_MULTIPASS_ENABLE, false);
	data.SetBool(RDATA_MULTIPASS_SAVEIMAGE, false);
	data.SetBool(RDATA_RENDERREGION, false);
	data.SetInt32(RDATA_FORMATDEPTH, RDATA_FORMATDEPTH_32);
	data.SetFloat(RDATA_PIXELASPECT, 1.0);
	// As in a Picture Viewer render: the picture is handed on in the render space.
	data.SetBool(RDATA_BAKE_OCIO_VIEW_TRANSFORM_RENDER, false);
	_curve = DocumentColors(_doc).CurveInPicture(data);
	return maxon::OK;
}

maxon::Result<maxon::Bool> LooksPass::Run(Frame& frame, maxon::Int32 x0, maxon::Int32 y0, maxon::Int32 x1, maxon::Int32 y1, cinema::BaseThread* thread)
{
	iferr_scope;

	const maxon::Int32 width = x1 - x0;
	const maxon::Int32 height = y1 - y0;
	if (!_doc || width < 1 || height < 1 || x0 < 0 || y0 < 0 || x1 > frame.width || y1 > frame.height)
		return maxon::IllegalArgumentError(MAXON_SOURCE_LOCATION);

	maxon::BaseArray<maxon::Float32> picture;
	picture.Resize(maxon::Int(width) * height * 4, maxon::COLLECTION_RESIZE_FLAGS::POD_UNINITIALIZED) iferr_return;
	for (maxon::Int32 y = 0; y < height; ++y)
		maxon::MemCopyType(picture.GetFirst() + maxon::Int(y) * width * 4, frame.pixels.GetFirst() + (maxon::Int(y + y0) * frame.width + x0) * 4, maxon::Int(width) * 4);

	maxon::Int32 ticket = 0;
	{
		maxon::ScopedLock guard(g_passLock);
		RunningPass pass;
		pass.ticket = ticket = ++g_lastTicket;
		pass.picture = &picture;
		g_passes.Append(pass) iferr_return;
	}
	finally
	{
		maxon::ScopedLock guard(g_passLock);
		for (maxon::Int i = g_passes.GetCount() - 1; i >= 0; --i)
		{
			if (g_passes[i].ticket == ticket)
				g_passes.Erase(i) iferr_ignore("The entry is there.");
		}
	};

	cinema::RenderData* const renderData = _doc->GetActiveRenderData();
	for (cinema::BaseVideoPost* post = renderData->GetFirstVideoPost(); post; post = post->GetNext())
	{
		if (post->GetType() == ID_CYCLES_VIDEOPOST)
			post->GetDataInstanceRef().SetInt32(PASS_TICKET, ticket);
	}
	cinema::BaseContainer& data = renderData->GetDataInstanceRef();
	data.SetFloat(RDATA_XRES, width);
	data.SetFloat(RDATA_YRES, height);
	data.SetFloat(RDATA_FILMASPECT, maxon::Float(width) / height);

	cinema::MultipassBitmap* bitmap = cinema::MultipassBitmap::Alloc(width, height, cinema::COLORMODE::RGBf);
	if (!bitmap)
		return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
	finally { cinema::MultipassBitmap::Free(bitmap); };
	const cinema::RENDERRESULT result = cinema::RenderDocument(_doc, data, nullptr, nullptr, bitmap, cinema::RENDERFLAGS::EXTERNAL | cinema::RENDERFLAGS::NODOCUMENTCLONE, thread);
	if (result != cinema::RENDERRESULT::OK)
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, FormatString("the render of the look ended with result @", cinema::Int32(result)));

	maxon::BaseArray<maxon::Float32> line;
	line.Resize(maxon::Int(width) * 3) iferr_return;
	maxon::Bool changed = false;
	for (maxon::Int32 y = 0; y < height; ++y)
	{
		bitmap->GetPixelCnt(0, y, width, reinterpret_cast<maxon::UChar*>(line.GetFirst()), 12, cinema::COLORMODE::RGBf, cinema::PIXELCNT::NONE);
		maxon::Float32* out = frame.pixels.GetFirst() + (maxon::Int(y + y0) * frame.width + x0) * 4;
		for (maxon::Int x = 0; x < width; ++x, out += 4)
		{
			for (maxon::Int c = 0; c < 3; ++c)
			{
				const maxon::Float32 value = _curve ? maxon::Float32(SrgbToLinear(line[x * 3 + c])) : line[x * 3 + c];
				changed |= maxon::Abs(value - out[c]) > 0.0001f * maxon::Max(1.0f, maxon::Abs(out[c]));
				out[c] = value;
			}
		}
	}
	return changed;
}

} // namespace cyclesrender
