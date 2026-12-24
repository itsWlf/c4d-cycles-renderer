// SPDX-License-Identifier: Apache-2.0
// The node graph panel's drawing measured (panel_measurement.h), and the run as a whole; the gestures are tried in panel_checks.cpp.

#include "c4d.h"
#include "maxon/file_utilities.h"

#include "../platform/window_paint.h"
#include "../session/json_writer.h"
#include "graph_canvas.h"
#include "panel_checks.h"
#include "panel_measurement.h"
#include "synthetic_graph.h"

namespace cyclesrender
{

// Cinema 4D's own "Quit".
static const cinema::Int32 COMMAND_QUIT = 12104;

// The redraws one figure is made of.
static const maxon::Int REDRAWS = 30;

// ---- Times and pictures ------------------------------------------------------------------------------------------------

// Draws the canvas now: Redraw() alone only asks for it, outside a drag (measured: no DrawMsg() before the next event).
void DrawNow(GraphCanvas& canvas)
{
	canvas.Redraw();
	PaintWindowsNow();
}

// Has whoever started this take a picture of the window: writes its name into the file "picture" and waits until that is gone
// (internal/node-graph/run_measurement.ps1 does it). Without anyone there it goes on after a moment.
void SavePicture(GraphCanvas& canvas, const maxon::String& folder, const maxon::String& name)
{
	DrawNow(canvas);
	const maxon::Url file(folder + "/picture"_s);
	iferr (maxon::FileUtilities::WriteString(file, name))
		return;
	for (maxon::Int i = 0; i < 200 && file.IoDetect() == maxon::IODETECT::FILE; ++i)
		cinema::GeSleep(20);
}

// Pans over the middle of the graph at @p zoom, one picture a step, and writes what that took: "first" is the first picture
// at this zoom, whose texts are not made yet; "average", "worst" the ones after it, until it is on the screen; "paint" the average of the
// panel's own code in it.
void MeasureView(GraphCanvas& canvas, maxon::Float zoom, const maxon::Char* variant, const PaintOptions& options, JsonWriter& json)
{
	canvas.SetPaintOptions(options);
	const UnitRect extent = canvas.GetExtent();
	const maxon::Float x = (extent.x1 + extent.x2) * 0.5;
	const maxon::Float y = (extent.y1 + extent.y2) * 0.5;
	maxon::Float64 first = 0.0;
	maxon::Float64 total = 0.0;
	maxon::Float64 worst = 0.0;
	maxon::Float64 paint = 0.0;
	maxon::Float64 worstPaint = 0.0;
	maxon::Int worstTexts = 0;
	const maxon::Int before = canvas.GetStatistics().pictures;
	for (maxon::Int i = 0; i <= REDRAWS; ++i)
	{
		canvas.SetView(zoom, x + maxon::Float(i - REDRAWS / 2) * 7.0 / zoom, y + maxon::Float(i - REDRAWS / 2) * 3.0 / zoom);
		const maxon::TimeValue started = maxon::TimeValue::GetTime();
		DrawNow(canvas);
		const maxon::Float64 took = (maxon::TimeValue::GetTime() - started).GetMilliseconds();
		if (i == 0)
		{
			first = took;
			continue;
		}
		total += took;
		if (took > worst)
		{
			worst = took;
			worstPaint = canvas.GetStatistics().milliseconds;
			worstTexts = canvas.GetStatistics().texts;
		}
		paint += canvas.GetStatistics().milliseconds;
	}
	const PaintStatistics& statistics = canvas.GetStatistics();
	json.BeginObject();
	json.String("variant", maxon::String(variant));
	json.Float("zoom", zoom);
	json.Float("first_ms", first);
	json.Float("average_ms", total / maxon::Float64(REDRAWS));
	json.Float("worst_ms", worst);
	json.Float("worst_paint_ms", worstPaint);
	json.Int("worst_texts_made", worstTexts);
	json.Float("paint_ms", paint / maxon::Float64(REDRAWS));
	json.Int("pictures", statistics.pictures - before);
	json.Int("nodes_drawn", statistics.nodes);
	json.Int("wires_drawn", statistics.wires);
	json.EndObject();
	canvas.SetPaintOptions(PaintOptions());
}

static maxon::Result<void> MeasureDrawing(GraphCanvas& canvas, const maxon::String& folder, JsonWriter& json)
{
	iferr_scope;
	static const maxon::Float ZOOMS[] = { 0.15, 0.35, 0.6, 1.0, 2.0 };
	static const struct { maxon::Int nodes; maxon::Int wires; } SIZES[] = { { 50, 75 }, { 200, 300 }, { 1000, 1500 } };
	json.BeginArray("drawing");
	for (const auto& size : SIZES)
	{
		SyntheticGraph* const graph = NewObj(SyntheticGraph) iferr_return;
		const maxon::Result<void> made = graph->Make(size.nodes, size.wires);
		canvas.SetSource(graph, maxon::String());
		if (made == maxon::FAILED)
			return made;
		json.BeginObject();
		json.Int("nodes", canvas.GetGraph().nodes.GetCount());
		json.Int("wires", canvas.GetGraph().wires.GetCount());
		json.BeginArray("views");
		for (const maxon::Float zoom : ZOOMS)
			MeasureView(canvas, zoom, "as the panel draws", PaintOptions(), json);
		if (size.nodes == 200)
		{
			for (const maxon::Float zoom : ZOOMS)
			{
				PaintOptions options;
				options.nativeTexts = true;
				MeasureView(canvas, zoom, "Cinema 4D's own font", options, json);
				options = PaintOptions();
				options.texts = false;
				MeasureView(canvas, zoom, "no texts", options, json);
				options = PaintOptions();
				options.wires = false;
				MeasureView(canvas, zoom, "no wires", options, json);
				options = PaintOptions();
				options.straightWires = true;
				MeasureView(canvas, zoom, "wires of straight pieces", options, json);
				options = PaintOptions();
				options.cull = false;
				MeasureView(canvas, zoom, "nothing left out outside the window", options, json);
				options = PaintOptions();
				options.detail = false;
				MeasureView(canvas, zoom, "full detail at every zoom", options, json);
			}
			for (const maxon::Float zoom : ZOOMS)
			{
				const UnitRect extent = canvas.GetExtent();
				canvas.SetView(zoom, (extent.x1 + extent.x2) * 0.5, (extent.y1 + extent.y2) * 0.5);
				SavePicture(canvas, folder, FormatString("synthetic_200_zoom_@", maxon::Int(zoom * 100.0 + 0.5)));
			}
		}
		json.EndArray();
		json.EndObject();
	}
	json.EndArray();
	return maxon::OK;
}

// A run, from the first measurement to the end of Cinema 4D: it goes on over several ticks of the window's timer.
struct MeasuringRun
{
	JsonWriter json;
	GestureCheck check;
	WindowCheck windows;
	SliderCheck slider;
	SessionCheck session;
	maxon::Bool windowsDone = false;
	maxon::Bool played = false;		///< the session has begun

	MeasuringRun(GraphCanvas& canvas, const maxon::String& folder) : check(canvas, folder, json), windows(check), slider(check), session(check) { }
};

static MeasuringRun* g_run = nullptr;

maxon::Bool IsSessionPlayed()
{
	return g_run && g_run->played;
}

// What was found until the session began, in a file of its own: should the session not come to its end, that is not lost.
static void WriteFirstResults()
{
	const maxon::String text = g_run->json.GetText() + "]}"_s;
	iferr (maxon::FileUtilities::WriteString(maxon::Url(g_run->check.folder + "/node_graph_before_session.json"_s), text))
		ApplicationOutput("Cycles Render: node graph: the first results could not be written. @", err);
}

static void FinishRun()
{
	JsonWriter& json = g_run->json;
	json.EndArray();
	json.EndObject();
	iferr (maxon::FileUtilities::WriteString(maxon::Url(g_run->check.folder + "/node_graph_measurement.json"_s), json.GetText()))
		ApplicationOutput("Cycles Render: node graph: the measurement could not be written. @", err);
	DeleteObj(g_run);
	// Nothing of the tried material is worth a question whether to save it.
	cinema::BaseDocument* doc = cinema::GetActiveDocument();
	if (doc)
		cinema::KillDocument(doc);
	cinema::CallCommand(COMMAND_QUIT);
}

void MeasurePanel(GraphCanvas& canvas, const maxon::String& folder, const maxon::Delegate<void()>& follow)
{
	if (g_run)
	{
		g_run->windowsDone = g_run->windowsDone || !g_run->windows.Next();
		if (!g_run->played && g_run->windowsDone && !g_run->slider.Next(follow))
		{
			g_run->played = true;
			WriteFirstResults();
		}
		if (g_run->played && !g_run->session.Next(follow))
			FinishRun();
		return;
	}
	iferr (g_run = NewObj(MeasuringRun, canvas, folder))
		return;
	JsonWriter& json = g_run->json;
	GestureCheck& check = g_run->check;
	json.BeginObject();
	json.String("cinema_4d", maxon::String::IntToString(cinema::GetC4DVersion()));
	json.Int("canvas_width", canvas.GetWidth());
	json.Int("canvas_height", canvas.GetHeight());
	json.Int("redraws_per_figure", REDRAWS);
	iferr (MeasureDrawing(canvas, folder, json))
		ApplicationOutput("Cycles Render: node graph: the drawing could not be measured. @", err);
	json.BeginArray("gestures");
	iferr (CheckGestures(check, follow))
		check.Expect("the first checks ran to their end", false, err.GetMessage());
	iferr (CheckCommands(check, follow))
		check.Expect("the second checks ran to their end", false, err.GetMessage());
	iferr (CheckHover(check))
		check.Expect("the checks of the buttons above a node ran to their end", false, err.GetMessage());
	iferr (CheckWidths(check))
		check.Expect("the checks of the widths ran to their end", false, err.GetMessage());
	iferr (CheckFolderInside(check))
		check.Expect("the checks of folders ran to their end", false, err.GetMessage());
	iferr (CheckRenderers(check, follow))
		check.Expect("the checks beside another renderer ran to their end", false, err.GetMessage());
	// The windows' checks go on with the material of the second ones.
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	doc->SetActiveMaterial(doc->SearchMaterial("Checks"_s));
	follow();
}

} // namespace cyclesrender
