// SPDX-License-Identifier: Apache-2.0
// The viewport IPR: the IPR's session shown in one of Cinema 4D's views, its driver, and the command "Viewport IPR"
// (viewport_ipr.h).

#include "c4d.h"
#include "c4d_basebitmap.h"
#include "c4d_basedraw.h"
#include "c4d_commanddata.h"
#include "c4d_symbols.h"
#include "maxon/gfx_image.h"
#include "maxon/gfx_image_pixelformats.h"
#include "maxon/gfx_image_pixelhandler.h"

#include "vpcyclesrender.h"

#include "../ids.h"
#include "../prefs/settings.h"
#include "../sdk_compat.h"
#include "../session/json_writer.h"
#include "../videopost/render_settings_map.h"
#include "ipr_controller.h"
#include "ipr_dialog.h"
#include "ipr_follow.h"
#include "ipr_image_area.h"
#include "ipr_trace.h"
#include "viewport_ipr.h"
#include "viewport_picture.h"

namespace cyclesrender
{

namespace
{

// The colours' way (floats or 8-bit, viewport_picture.h) is looked at this often while the IPR is in a view.
constexpr maxon::Float64 COLOURS_MILLISECONDS = 250.0;

// What the view's driver keeps (main thread).
struct ViewDriver
{
	maxon::Bool inView = false;			///< the place is IPRPLACE::VIEW
	Frame frame;										///< the newest frame taken (snapshots, Save Image As, the latency)
	maxon::UInt64 lastHash = 0;			///< of that frame
	maxon::Float64 lastRedraw = -1.0e9;	///< GeGetMilliSeconds() of the last redraw asked for
	maxon::Bool redrawPending = false;
	maxon::Float64 coloursTime = -1.0e9;
	maxon::Bool floats = true;
	maxon::String status;						///< the status line given to the picture
	// For tests and measurements, since the last "viewport reset".
	maxon::Int64 ticks = 0;
	maxon::Int64 framesTaken = 0;
	maxon::Int64 framesSame = 0;
	maxon::Int64 redrawsAsked = 0;
	maxon::Int64 changeMessages = 0;	///< EVMSG_CHANGE while in a view
	maxon::Int64 recalcMessages = 0;	///< EVMSG_DOCUMENTRECALCULATED while in a view
	maxon::Int64 ownChangeMessages = 0;	///< of the EVMSG_CHANGE, those taken for the driver's own redraws
	/// The EVMSG_CHANGE still to come from the driver's own redraws (RedrawViewForPicture): each is left out, not taken for an
	/// edit (a whole export at every frame).
	maxon::Int32 ownChanges = 0;
	maxon::Float64 redrawMs = 0.0;		///< the main thread's time in RedrawViewForPicture, summed
	maxon::Float64 frameMs = 0.0;			///< the main thread's time in ShowViewportFrame for the frames taken, summed (with the redraws)
	maxon::Float64 resetTime = 0.0;
};

ViewDriver& Driver()
{
	static ViewDriver driver;
	return driver;
}

maxon::String TwoDigits(maxon::Int value)
{
	return (value < 10 ? "0"_s : ""_s) + maxon::String::IntToString(value);
}

// The view of @p doc that @p view is, as an index; NOTOK when it is none of them.
maxon::Int32 IndexOfView(cinema::BaseDocument* doc, const cinema::BaseDraw* view)
{
	for (maxon::Int32 i = 0; doc && view && i < doc->GetBaseDrawCount(); ++i)
	{
		if (doc->GetBaseDraw(i) == view)
			return i;
	}
	return NOTOK;
}

// The line drawn at the bottom of the view: the engine, the pass, the samples and the time, or what is going on.
maxon::String StatusLine()
{
	IprController& ipr = IprController::Get();
	const IPRSTATE state = ipr.GetState();
	if (state == IPRSTATE::STARTING)
		return "Cycles Render IPR: Starting Blender..."_s;
	if (state == IPRSTATE::FAILED)
		return "Cycles Render IPR: "_s + ipr.GetMessage();
	if (state == IPRSTATE::STOPPED)
		return maxon::String();
	const FrameStatus status = ipr.GetStatus();
	const maxon::Block<const IprPass> passes = ipr.GetPasses();
	const maxon::Int32 pass = ipr.GetPass();
	const maxon::String passName = pass >= 0 && pass < passes.GetCount() ? maxon::String(passes[pass].label) : maxon::String();
	const maxon::Int seconds = maxon::Int(ipr.GetElapsedSeconds());
	const maxon::String samples = status.samples > 0 ? FormatString("@ / @ Samples", status.sample, status.samples) : FormatString("@ Samples", status.sample);
	maxon::String line = "Cycles Render IPR   "_s + (ipr.GetEngine() == CYCLES_ENGINE_EEVEE ? "Eevee"_s : "Cycles"_s) + "   "_s + passName + "   "_s + samples
		+ "   "_s + TwoDigits(seconds / 3600) + ":"_s + TwoDigits((seconds / 60) % 60) + ":"_s + TwoDigits(seconds % 60);
	if (state == IPRSTATE::PAUSED)
		line += "   Paused"_s;
	if (ipr.IsRefreshWaiting())
		line += "   Scene changed: Reload to update"_s;
	return line;
}

void DoRedraw()
{
	ViewDriver& driver = Driver();
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	cinema::BaseDraw* const view = IprController::Get().GetPlaceBaseDraw(doc);
	if (!view)
		return;
	const maxon::Float64 started = cinema::GeGetMilliSeconds();
	driver.lastRedraw = started;
	driver.redrawPending = false;
	++driver.redrawsAsked;
	TraceIpr("view_redraw");
	if (RedrawViewForPicture(view))
		++driver.ownChanges;
	driver.redrawMs += cinema::GeGetMilliSeconds() - started;
}

// A redraw of the view, at most one per IPR_FRAME_SECONDS: one asked for sooner waits for the timer.
void RequestRedraw()
{
	ViewDriver& driver = Driver();
	if (cinema::GeGetMilliSeconds() - driver.lastRedraw < IPR_FRAME_SECONDS * 1000.0)
	{
		driver.redrawPending = true;
		return;
	}
	DoRedraw();
}

// The place's way of showing the newest frame (ipr_follow.h): the frame thread has filled the picture already, so the
// main thread takes the frame (for snapshots and the latency) and asks for the redraw.
void ShowViewportFrame()
{
	ViewDriver& driver = Driver();
	if (!driver.inView)
		return;
	IprController& ipr = IprController::Get();
	const maxon::Float64 started = cinema::GeGetMilliSeconds();
	if (!ipr.ReadFrame(driver.frame, IPR_FRAME_SECONDS))
		return;
	// A frame that was still under way when the render was stopped is not shown.
	if (ipr.GetState() == IPRSTATE::STOPPED)
		return;
	if (driver.frame.contentHash != 0 && driver.frame.contentHash == driver.lastHash)
	{
		++driver.framesSame;
		return;
	}
	driver.lastHash = driver.frame.contentHash;
	ipr.NoteFrame(driver.frame);
	++driver.framesTaken;
	TraceIpr("view_frame", maxon::Float64(driver.frame.frameId));
	RequestRedraw();
	driver.frameMs += cinema::GeGetMilliSeconds() - started;
}

// The picture leaves the view, which is redrawn without it; the place is the window.
void LeaveView()
{
	ViewDriver& driver = Driver();
	if (!driver.inView)
		return;
	IprController& ipr = IprController::Get();
	cinema::BaseDraw* const view = ipr.GetPlaceBaseDraw(cinema::GetActiveDocument());
	driver.inView = false;
	ipr.SetPlace(IPRPLACE::WINDOW);
	SetViewportPictureTarget(nullptr);
	SetViewportPictureStatus(maxon::String());
	// The view's timer stops: a timer that stands still is no modal loop (the window's says so again if it drives).
	IprFollowEnd();
	driver.frame = Frame();
	driver.lastHash = 0;
	driver.status = maxon::String();
	if (view)
		RedrawViewForPicture(view);
}

} // namespace

maxon::Bool IsIprInView()
{
	return Driver().inView;
}

maxon::String StartViewportIpr(cinema::BaseDocument* doc, cinema::BaseDraw* view)
{
	if (!IsViewportIprAvailable())
		return "The Viewport IPR is not available in this version."_s;
	if (!GetIprViewport())
		return "The Viewport IPR is switched off in the Preferences (Renderer > Cycles Render > IPR)."_s;
	if (!doc)
		return "There is no document to render."_s;
	if (!view)
		view = doc->GetActiveBaseDraw();
	const maxon::Int32 index = IndexOfView(doc, view);
	if (index == NOTOK)
		return "There is no view to render in."_s;
	ViewDriver& driver = Driver();
	IprController& ipr = IprController::Get();
	maxon::Int32 l = 0;
	maxon::Int32 t = 0;
	maxon::Int32 r = 0;
	maxon::Int32 b = 0;
	view->GetFrame(&l, &t, &r, &b);
	ipr.SetViewSize(r - l + 1, b - t + 1);
	ipr.SetPlace(IPRPLACE::VIEW, index);
	if (!driver.inView)
	{
		driver.inView = true;
		driver.frame = Frame();
		driver.lastHash = 0;
		driver.lastRedraw = -1.0e9;
	}
	SetViewportPictureTarget(view);
	driver.floats = UpdateViewportPictureColours(doc);
	driver.coloursTime = cinema::GeGetMilliSeconds();
	if (ipr.GetState() == IPRSTATE::STOPPED || ipr.GetState() == IPRSTATE::FAILED)
		ipr.Start();
	driver.status = StatusLine();
	SetViewportPictureStatus(driver.status);
	DoRedraw();
	return ipr.GetState() == IPRSTATE::FAILED ? ipr.GetMessage() : maxon::String();
}

void StopViewportIpr()
{
	if (!Driver().inView)
		return;
	IprController::Get().Stop();
	LeaveView();
}

maxon::String ToggleViewportIpr(cinema::BaseDocument* doc, cinema::BaseDraw* view)
{
	if (doc && !view)
		view = doc->GetActiveBaseDraw();
	IprController& ipr = IprController::Get();
	const IPRSTATE state = ipr.GetState();
	const maxon::Bool renders = state != IPRSTATE::STOPPED && state != IPRSTATE::FAILED;
	if (Driver().inView && renders && view && view == ipr.GetPlaceBaseDraw(doc))
	{
		StopViewportIpr();
		return maxon::String();
	}
	return StartViewportIpr(doc, view);
}

void ShowIprInWindow()
{
	LeaveView();
	OpenIprDialog();
}

const Frame* GetViewportIprFrame()
{
	return Driver().inView ? &Driver().frame : nullptr;
}

cinema::BaseBitmap* CreateViewportIprBitmap(cinema::BaseDocument* doc)
{
	const Frame* const frame = GetViewportIprFrame();
	if (!frame || frame->width < 1 || frame->height < 1)
		return nullptr;
	// The camera's picture fitted into the frame, as the view fits it (IprController::SyncSize).
	const CameraFraming framing = CameraFraming::Fit(frame->width, frame->height, IprController::Get().GetFrameAspect());
	const maxon::Int32 width = maxon::ClampValue(maxon::Int32(framing.frameWidth + 0.5), maxon::Int32(1), frame->width);
	const maxon::Int32 height = maxon::ClampValue(maxon::Int32(framing.frameHeight + 0.5), maxon::Int32(1), frame->height);
	const maxon::Int32 x0 = (frame->width - width) / 2;
	const maxon::Int32 y0 = (frame->height - height) / 2;
	return CreateFrameBitmap(*frame, x0, y0, x0 + width, y0 + height, doc);
}

void FollowViewportIprEvaluation(maxon::Bool evaluated)
{
	IprFollowEvaluated(evaluated, &ShowViewportFrame);
}

cinema::Int32 GetViewportIprTimer(cinema::Int32 otherwise)
{
	return Driver().inView ? IPR_TIMER_MILLISECONDS : otherwise;
}

void ViewportIprTimer()
{
	ViewDriver& driver = Driver();
	// Bitmaps of a picture that left the view are freed here too, once no redraw can be drawing them.
	ReleaseViewportPictures();
	if (!driver.inView)
		return;
	++driver.ticks;
	TraceIpr("view_timer");
	// The Preferences' switch off: the IPR leaves the view (the drawing stopped already, viewport_picture.h).
	if (!GetIprViewport())
	{
		ApplicationOutput("Cycles Render IPR: the Viewport IPR is switched off in the Preferences; the IPR in the view is stopped.");
		StopViewportIpr();
		return;
	}
	IprController& ipr = IprController::Get();
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	// The view of the active document (another document has views of its own, at the same place).
	cinema::BaseDraw* const view = ipr.GetPlaceBaseDraw(doc);
	if (view)
	{
		maxon::Int32 l = 0;
		maxon::Int32 t = 0;
		maxon::Int32 r = 0;
		maxon::Int32 b = 0;
		view->GetFrame(&l, &t, &r, &b);
		ipr.SetViewSize(r - l + 1, b - t + 1);
	}
	SetViewportPictureTarget(view);
	const maxon::Float64 now = cinema::GeGetMilliSeconds();
	if (now - driver.coloursTime >= COLOURS_MILLISECONDS)
	{
		driver.coloursTime = now;
		const maxon::Bool floats = UpdateViewportPictureColours(doc);
		// Another way of drawing the colours: the frame shown is filled again (a finished render sends no new one).
		if (floats != driver.floats && driver.frame.frameId != 0 && RefillViewportPicture(driver.frame))
			RequestRedraw();
		driver.floats = floats;
	}

	IprFollowTimer(&ShowViewportFrame);
	// Stopped elsewhere (the window's button, a script): the view is as it was.
	if (ipr.GetState() == IPRSTATE::STOPPED)
	{
		LeaveView();
		return;
	}

	// The render region of the Render Settings: only that part of the picture is drawn.
	maxon::Int32 width = 0;
	maxon::Int32 height = 0;
	ipr.GetSize(width, height);
	maxon::Int32 x0 = 0;
	maxon::Int32 y0 = 0;
	maxon::Int32 x1 = 0;
	maxon::Int32 y1 = 0;
	const maxon::Bool hasRegion = width > 0 && height > 0 && ipr.GetRegion(x0, y0, x1, y1);
	const maxon::Float64 region[4] = { hasRegion ? maxon::Float64(x0) / width : 0.0, hasRegion ? maxon::Float64(y0) / height : 0.0,
		hasRegion ? maxon::Float64(x1) / width : 1.0, hasRegion ? maxon::Float64(y1) / height : 1.0 };
	SetViewportPictureRegion(hasRegion, region);

	const maxon::String status = StatusLine();
	if (status != driver.status)
	{
		driver.status = status;
		SetViewportPictureStatus(status);
		RequestRedraw();
	}
	ReleaseViewportPictures();
	// The messages of the driver's own redraws come within the event loop's next round: none is waited for longer.
	if (now - driver.lastRedraw > 200.0)
		driver.ownChanges = 0;
	if (driver.redrawPending && now - driver.lastRedraw >= IPR_FRAME_SECONDS * 1000.0)
		DoRedraw();
}

void ViewportIprCoreMessage(cinema::Int32 id, const cinema::BaseContainer& msg)
{
	ViewDriver& driver = Driver();
	if (!driver.inView)
		return;
	if (id == EVMSG_CHANGE)
		++driver.changeMessages;
	else if (id == EVMSG_DOCUMENTRECALCULATED)
		++driver.recalcMessages;
	if (id == EVMSG_CHANGE && driver.ownChanges > 0)
	{
		// The message of one of the driver's own redraws (one per EventAdd, measured: 64 for 64 in 2027, 33 for 33 in 2026,
		// none merged): left out. Followed as an edit it was a whole export per frame; followed as a redraw, a step per frame
		// (the document's change counter moves with each such EventAdd in 2026 and 2027) and a settle export at every pause
		// of the frames. An edit's own message is one more and is followed.
		--driver.ownChanges;
		++driver.ownChangeMessages;
		return;
	}
	IprFollowCoreMessage(id, msg, &ShowViewportFrame);
}

void FreeViewportIpr()
{
	Driver().inView = false;
	FreeViewportPictures();
}

// --- the command -----------------------------------------------------------------------------

namespace
{

// The entries of the command's menu (CommandData::GetSubContainer): placed where the command stands, so each needs no
// id of its own. The passes follow from PASS_FIRST on.
enum
{
	VIEWPORT_ENTRY_TOGGLE = 1,
	VIEWPORT_ENTRY_PAUSE = 2,
	VIEWPORT_ENTRY_WINDOW = 3,
	VIEWPORT_ENTRY_CYCLES = 10,
	VIEWPORT_ENTRY_EEVEE = 11,
	VIEWPORT_ENTRY_PASS_FIRST = 100
};

class ViewportIprCommand : public cinema::CommandData
{
public:
	virtual cinema::Bool Execute(cinema::BaseDocument* doc, cinema::GeDialog* parentManager) override
	{
		// The active view: the one whose menu was used is not known to a command (untested which one is active then).
		const maxon::String problem = ToggleViewportIpr(doc, nullptr);
		if (problem.IsPopulated())
			cinema::StatusSetText("Cycles Render IPR: "_s + problem);
		return true;
	}

	virtual cinema::Int32 GetState(cinema::BaseDocument* doc, cinema::GeDialog* parentManager) override
	{
		return cinema::CMD_ENABLED | (IsIprInView() ? cinema::CMD_VALUE : 0);
	}

	virtual cinema::Bool GetSubContainer(cinema::BaseDocument* doc, cinema::BaseContainer& submenu, cinema::GeDialog* parentManager) override
	{
		IprController& ipr = IprController::Get();
		const IPRSTATE state = ipr.GetState();
		const maxon::Bool inView = IsIprInView() && state != IPRSTATE::STOPPED && state != IPRSTATE::FAILED;
		const maxon::String off = "&d&"_s;
		const maxon::String on = "&c&"_s;
		cinema::BaseContainer menu;
		menu.SetString(1, cinema::GeLoadString(IDS_VIEWPORT_IPR_COMMAND_NAME));
		menu.SetString(VIEWPORT_ENTRY_TOGGLE, (inView ? "Stop Viewport IPR"_s : "Start Viewport IPR"_s));
		menu.SetString(VIEWPORT_ENTRY_PAUSE, (inView ? (state == IPRSTATE::PAUSED ? on : maxon::String()) : off) + "Pause"_s);
		menu.SetString(VIEWPORT_ENTRY_WINDOW, (IsIprInView() ? maxon::String() : off) + "Show in Window"_s);
		const maxon::Int32 engine = ipr.GetEngine();
		menu.SetString(VIEWPORT_ENTRY_CYCLES, (engine == CYCLES_ENGINE_EEVEE ? maxon::String() : on) + "Cycles"_s);
		menu.SetString(VIEWPORT_ENTRY_EEVEE, (engine == CYCLES_ENGINE_EEVEE ? on : maxon::String()) + "Eevee"_s);
		cinema::BaseContainer passes;
		passes.SetString(1, "Pass"_s);
		const maxon::Block<const IprPass> list = ipr.GetPasses();
		for (maxon::Int i = 0; i < list.GetCount(); ++i)
			passes.SetString(VIEWPORT_ENTRY_PASS_FIRST + cinema::Int32(i), (i == ipr.GetPass() ? on : maxon::String()) + maxon::String(list[i].label));
		menu.InsData(0, passes);
		submenu.InsData(0, menu);
		return true;
	}

	virtual cinema::Bool ExecuteSubID(cinema::BaseDocument* doc, cinema::Int32 subid, cinema::GeDialog* parentManager) override
	{
		IprController& ipr = IprController::Get();
		if (subid == VIEWPORT_ENTRY_TOGGLE)
			return Execute(doc, parentManager);
		if (subid == VIEWPORT_ENTRY_PAUSE)
		{
			if (IsIprInView())
				ipr.TogglePause();
		}
		else if (subid == VIEWPORT_ENTRY_WINDOW)
		{
			if (IsIprInView())
				ShowIprInWindow();
		}
		else if (subid == VIEWPORT_ENTRY_CYCLES || subid == VIEWPORT_ENTRY_EEVEE)
		{
			// As the window's engine list: the engine of the Render Settings means "follow the Render Settings".
			const maxon::Int32 engine = subid == VIEWPORT_ENTRY_EEVEE ? CYCLES_ENGINE_EEVEE : CYCLES_ENGINE_CYCLES;
			const maxon::Int32 fromSettings = GetDocumentRenderSettings(doc).GetInt32(CYCLES_ENGINE, CYCLES_ENGINE_CYCLES);
			ipr.SetEngineOverride(engine == fromSettings ? NOTOK : engine);
		}
		else if (subid >= VIEWPORT_ENTRY_PASS_FIRST && subid - VIEWPORT_ENTRY_PASS_FIRST < ipr.GetPasses().GetCount())
		{
			ipr.SetPass(subid - VIEWPORT_ENTRY_PASS_FIRST);
		}
		return true;
	}
};

} // namespace

cinema::Bool RegisterViewportIprCommand()
{
	cinema::BaseBitmap* icon = cinema::BaseBitmap::Alloc();
	if (icon && icon->Init(cinema::GeGetPluginResourcePath() + cinema::Filename("icons"_s) + cinema::Filename("cyclesrender.png"_s)) != cinema::IMAGERESULT::OK)
		cinema::BaseBitmap::Free(icon);
	ViewportIprCommand* command = nullptr;
	iferr (command = NewObj(ViewportIprCommand))
	{
		cinema::BaseBitmap::Free(icon);
		return false;
	}
	// Listed by the plugin's own menus (plugin_menu.h), not by Cinema 4D's list of plugins.
	const maxon::Bool registered = cinema::RegisterCommandPlugin(ID_VIEWPORT_IPR_COMMAND, cinema::GeLoadString(IDS_VIEWPORT_IPR_COMMAND_NAME), PLUGINFLAG_HIDEPLUGINMENU,
		icon, "Starts the live render of Cycles Render in the active view, or stops it there."_s, command);
	cinema::BaseBitmap::Free(icon);
	return registered;
}

// --- the test hook ---------------------------------------------------------------------------

namespace
{

// The view as presented (BaseDraw::GetViewportImage: the picture with the HUD over it, measured), as a PNG.
maxon::Result<void> SaveViewImage(cinema::BaseDraw* view, const maxon::String& path, JsonWriter& json)
{
	iferr_scope;
	maxon::ImageRef image;
	view->GetViewportImage(image);
	if (!image)
		return maxon::IllegalStateError(MAXON_SOURCE_LOCATION, "the view gave no picture"_s);
	const maxon::Int width = image.GetWidth();
	const maxon::Int height = image.GetHeight();
	const maxon::PixelFormat f32 = maxon::PixelFormats::RGBA::F32();
	const maxon::GetPixelHandlerStruct handler = image.GetPixelHandler(f32, f32.GetChannelOffsets(), maxon::ColorProfile(),
		maxon::GETPIXELHANDLERFLAGS::NONE, nullptr) iferr_return;
	cinema::BaseBitmap* bitmap = cinema::BaseBitmap::Alloc();
	finally { cinema::BaseBitmap::Free(bitmap); };
	if (!bitmap || bitmap->Init(cinema::Int32(width), cinema::Int32(height), 24) != cinema::IMAGERESULT::OK)
		return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
	maxon::BaseArray<maxon::Float32> row;
	row.Resize(width * 4) iferr_return;
	maxon::BaseArray<maxon::UChar> bytes;
	bytes.Resize(width * 3) iferr_return;
	for (maxon::Int y = 0; y < height; ++y)
	{
		handler.GetPixel(maxon::ImagePos(0, y, width), maxon::PixelMutableBuffer(reinterpret_cast<maxon::Pix*>(row.GetFirst()), f32.GetBitsPerPixel()),
			maxon::GETPIXELFLAGS::NONE) iferr_return;
		for (maxon::Int i = 0; i < width * 3; ++i)
			bytes[i] = maxon::UChar(maxon::ClampValue(row[(i / 3) * 4 + i % 3], 0.0f, 1.0f) * 255.0f + 0.5f);
		bitmap->SetPixelCnt(0, cinema::Int32(y), cinema::Int32(width), bytes.GetFirst(), 3, cinema::COLORMODE::RGB, cinema::PIXELCNT::NONE);
	}
	if (bitmap->Save(cinema::Filename(path), FILTER_PNG, nullptr, cinema::SAVEBIT::NONE) != cinema::IMAGERESULT::OK)
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, "the picture could not be saved"_s);
	json.Int("image_width", width);
	json.Int("image_height", height);
	return maxon::OK;
}

} // namespace

maxon::String ViewportIprAnswer(const maxon::String& arguments)
{
	maxon::String command = arguments;
	maxon::String argument;
	maxon::Int space = 0;
	if (arguments.Find(" "_s, &space))
	{
		command = arguments.GetLeftPart(space);
		argument = arguments.GetRightPart(space + 1);
	}
	ViewDriver& driver = Driver();
	IprController& ipr = IprController::Get();
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	JsonWriter json;
	json.BeginObject();
	maxon::String problem;
	if (command == "start"_s || command == "toggle"_s)
	{
		cinema::BaseDraw* view = nullptr;
		if (argument.IsPopulated() && doc)
		{
			maxon::Int32 index = NOTOK;
			iferr (index = argument.ToInt32())
				problem = "no view index"_s;
			if (index >= 0 && index < doc->GetBaseDrawCount())
				view = doc->GetBaseDraw(index);
		}
		if (problem.IsEmpty())
			problem = command == "start"_s ? StartViewportIpr(doc, view) : ToggleViewportIpr(doc, view);
	}
	else if (command == "stop"_s)
	{
		StopViewportIpr();
	}
	else if (command == "window"_s)
	{
		ShowIprInWindow();
	}
	else if (command == "scale"_s)
	{
		maxon::Float64 scale = 0.0;
		iferr (scale = argument.ToFloat())
			problem = "no scale"_s;
		if (scale > 0.0)
			ipr.SetViewScale(scale);
	}
	else if (command == "redraw"_s)
	{
		cinema::DrawViews(cinema::DRAWFLAGS::NO_THREAD | cinema::DRAWFLAGS::NO_ANIMATION);
	}
	else if (command == "reset"_s)
	{
		driver.ticks = driver.framesTaken = driver.framesSame = driver.redrawsAsked = driver.changeMessages = driver.recalcMessages = driver.ownChangeMessages = 0;
		driver.redrawMs = 0.0;
		driver.frameMs = 0.0;
		driver.resetTime = cinema::GeGetMilliSeconds();
	}
	else if (command == "image"_s)
	{
		cinema::BaseDraw* view = ipr.GetPlaceBaseDraw(doc);
		if (!view && doc)
			view = doc->GetActiveBaseDraw();
		if (!view)
		{
			problem = "no view"_s;
		}
		else
		{
			iferr (SaveViewImage(view, argument, json))
				problem = err.GetMessage();
		}
	}
	else if (command != "status"_s)
	{
		problem = "unknown viewport command"_s;
	}

	json.String("problem", problem);
	json.Bool("in_view", driver.inView);
	json.Int("view_index", driver.inView ? ipr.GetPlaceView() : NOTOK);
	json.Int("view_count", doc ? doc->GetBaseDrawCount() : 0);
	cinema::BaseDraw* const active = doc ? doc->GetActiveBaseDraw() : nullptr;
	json.Int("active_view", IndexOfView(doc, active));
	if (cinema::BaseDraw* const view = ipr.GetPlaceBaseDraw(doc))
	{
		maxon::Int32 l = 0;
		maxon::Int32 t = 0;
		maxon::Int32 r = 0;
		maxon::Int32 b = 0;
		view->GetFrame(&l, &t, &r, &b);
		const maxon::Float64 frame[4] = { maxon::Float64(l), maxon::Float64(t), maxon::Float64(r), maxon::Float64(b) };
		json.Floats("view_frame", frame, 4);
		view->GetSafeFrame(&l, &t, &r, &b);
		const maxon::Float64 safe[4] = { maxon::Float64(l), maxon::Float64(t), maxon::Float64(r), maxon::Float64(b) };
		json.Floats("safe_frame", safe, 4);
		json.Bool("view_open", view->IsViewOpen(doc));
	}
	json.String("state", ipr.GetState() == IPRSTATE::RUNNING ? "running"_s : ipr.GetState() == IPRSTATE::PAUSED ? "paused"_s
		: ipr.GetState() == IPRSTATE::STARTING ? "starting"_s : ipr.GetState() == IPRSTATE::FAILED ? "failed"_s : "stopped"_s);
	maxon::Int32 width = 0;
	maxon::Int32 height = 0;
	ipr.GetSize(width, height);
	json.Int("wanted_width", width);
	json.Int("wanted_height", height);
	json.Float("view_scale", ipr.GetViewScale());
	json.Bool("preference", GetIprViewport());
	json.String("status_line", driver.status);
	json.Int("frame_id", maxon::Int64(driver.frame.frameId));
	json.Int("frame_width", driver.frame.width);
	json.Int("frame_height", driver.frame.height);
	json.Int("ticks", driver.ticks);
	json.Int("frames_taken", driver.framesTaken);
	json.Int("frames_same", driver.framesSame);
	json.Int("redraws_asked", driver.redrawsAsked);
	json.Float("redraw_main_ms", driver.redrawMs);
	json.Float("frame_main_ms", driver.frameMs);
	json.Int("change_messages", driver.changeMessages);
	json.Int("recalc_messages", driver.recalcMessages);
	json.Int("own_change_messages", driver.ownChangeMessages);
	json.Float("since_reset_ms", cinema::GeGetMilliSeconds() - driver.resetTime);
	json.Bool("window_open", IsIprDialogOpen());
	const ViewportPictureStats stats = GetViewportPictureStats();
	json.Int("fills", stats.fills);
	json.Int("same_skipped", stats.sameSkipped);
	json.Int("draws", stats.draws);
	json.Int("new_draws", stats.newDraws);
	json.Int("view_redraws", stats.redraws);
	json.Int("bitmaps_alive", stats.alive);
	json.Int("bitmaps_freed", stats.freed);
	json.Float("fill_ms", stats.fillMs);
	json.Float("fill_max_ms", stats.fillMaxMs);
	json.Float("draw_ms", stats.drawMs);
	json.Float("draw_max_ms", stats.drawMaxMs);
	json.Float("delay_ms", stats.delayMs);
	json.Float("delay_max_ms", stats.delayMaxMs);
	json.Int("picture_width", stats.width);
	json.Int("picture_height", stats.height);
	json.Bool("floats", stats.floats);
	json.Int("shown_frame", maxon::Int64(stats.shownFrame));
	json.Int("drawn_frame", maxon::Int64(stats.drawnFrame));
	json.Bool("target", stats.target);
	json.Bool("allowed", stats.allowed);
	json.EndObject();
	return json.GetText();
}

} // namespace cyclesrender
