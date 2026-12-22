// SPDX-License-Identifier: Apache-2.0
// The node graph panel measured and tried out (panel_measurement.h). Reading order: the drawing's times, then the gestures
// on a real material, played as steps of a drag instead of the mouse's.

#include "c4d.h"
#include "c4d_basematerial.h"
#include "maxon/file_utilities.h"
#include "maxon/nodesgraph.h"

#include "../nodespace/cycles_nodes.h"
#include "../platform/window_paint.h"
#include "../session/json_writer.h"
#include "graph_canvas.h"
#include "material_graph.h"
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
static void DrawNow(GraphCanvas& canvas)
{
	canvas.Redraw();
	PaintWindowsNow();
}

// Has whoever started this take a picture of the window: writes its name into the file "picture" and waits until that is gone
// (internal/node-graph/run_measurement.ps1 does it). Without anyone there it goes on after a moment.
static void SavePicture(GraphCanvas& canvas, const maxon::String& folder, const maxon::String& name)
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
static void MeasureView(GraphCanvas& canvas, maxon::Float zoom, const maxon::Char* variant, const PaintOptions& options, JsonWriter& json)
{
	canvas.SetPaintOptions(options);
	const UnitRect extent = canvas.GetExtent();
	const maxon::Float x = (extent.x1 + extent.x2) * 0.5;
	const maxon::Float y = (extent.y1 + extent.y2) * 0.5;
	maxon::Float64 first = 0.0;
	maxon::Float64 total = 0.0;
	maxon::Float64 worst = 0.0;
	maxon::Float64 paint = 0.0;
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
		worst = maxon::Max(worst, took);
		paint += canvas.GetStatistics().milliseconds;
	}
	const PaintStatistics& statistics = canvas.GetStatistics();
	json.BeginObject();
	json.String("variant", maxon::String(variant));
	json.Float("zoom", zoom);
	json.Float("first_ms", first);
	json.Float("average_ms", total / maxon::Float64(REDRAWS));
	json.Float("worst_ms", worst);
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

// ---- Gestures ----------------------------------------------------------------------------------------------------------

//----------------------------------------------------------------------------------------
/// The checks: each names what it looked at and what came out.
//----------------------------------------------------------------------------------------
class GestureCheck
{
public:
	GestureCheck(GraphCanvas& canvas, JsonWriter& json) : _canvas(canvas), _json(json) { }

	void Expect(const maxon::Char* name, maxon::Bool good, const maxon::String& detail = maxon::String())
	{
		_json.BeginObject();
		_json.String("check", maxon::String(name));
		_json.Bool("good", good);
		if (detail.IsPopulated())
			_json.String("detail", detail);
		_json.EndObject();
	}

	/// The row called @p id of the node titled @p title.
	RowRef Find(const maxon::Char* title, const maxon::Char* id) const
	{
		const PanelGraph& graph = _canvas.GetGraph();
		RowRef ref;
		for (maxon::Int node = 0; node < graph.nodes.GetCount() && ref.node == NOTOK; ++node)
		{
			if (graph.nodes[node].title == maxon::String(title))
				ref.node = node;
		}
		for (maxon::Int row = 0; ref.node != NOTOK && row < graph.nodes[ref.node].rows.GetCount(); ++row)
		{
			if (graph.nodes[ref.node].rows[row].id == maxon::String(id))
				ref.row = row;
		}
		return ref;
	}

	/// Presses at (@p x, @p y) and drags by steps to (@p toX, @p toY).
	void Drag(cinema::Int32 channel, cinema::Int32 x, cinema::Int32 y, cinema::Int32 toX, cinema::Int32 toY, cinema::Int32 qualifier = 0, maxon::Bool escape = false)
	{
		CanvasPress press;
		press.channel = channel;
		press.x = x;
		press.y = y;
		press.qualifier = qualifier;
		maxon::BaseArray<DragStep> steps;
		for (cinema::Int32 i = 1; i <= 10; ++i)
		{
			DragStep step;
			step.x = x + (toX - x) * i / 10;
			step.y = y + (toY - y) * i / 10;
			step.qualifier = qualifier;
			step.moved = true;
			steps.Append(step) iferr_ignore("A check with a shorter drag then fails.");
		}
		_canvas.Play(press, steps, escape);
	}

	void Click(cinema::Int32 x, cinema::Int32 y, cinema::Int32 qualifier = 0, maxon::Bool twice = false)
	{
		CanvasPress press;
		press.x = x;
		press.y = y;
		press.qualifier = qualifier;
		press.twice = twice;
		_canvas.Play(press, maxon::BaseArray<DragStep>(), false);
	}

	/// Undoes or redoes one step of the document.
	void Step(cinema::BaseDocument* doc, maxon::Bool undo)
	{
		if (undo)
			doc->DoUndo();
		else
			doc->DoRedo();
		_canvas.Refresh(true);
	}

	void Place(GraphCanvas::PLACE place, const RowRef& ref, cinema::Int32& x, cinema::Int32& y) const { _canvas.GetPlace(place, ref, x, y); }

private:
	GraphCanvas& _canvas;
	JsonWriter& _json;
};

static maxon::Result<void> CheckGestures(GraphCanvas& canvas, const maxon::String& folder, const maxon::Delegate<void()>& follow, JsonWriter& json)
{
	iferr_scope;
	const cinema::Int32 LEFT = cinema::BFM_INPUT_MOUSELEFT;
	const cinema::Int32 RIGHT = cinema::BFM_INPUT_MOUSERIGHT;
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	cinema::BaseMaterial* const material = cinema::BaseMaterial::Alloc(Mmaterial);
	if (!doc || !material)
		return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
	material->SetName("Material Name"_s);
	static_cast<cinema::NodeMaterial*>(material)->CreateDefaultGraph(maxon::Id(CYCLES_NODESPACE_ID)) iferr_return;
	doc->InsertMaterial(material);
	doc->SetActiveMaterial(material);

	MaterialGraph* const source = NewObj(MaterialGraph, material) iferr_return;
	canvas.SetSource(source, maxon::String());
	canvas.Redraw();
	json.BeginArray("gestures");
	GestureCheck check(canvas, json);
	const PanelGraph& graph = canvas.GetGraph();
	check.Expect("the material's nodes are read", graph.nodes.GetCount() >= 2 && graph.wires.GetCount() >= 1, FormatString("@ nodes, @ wires", graph.nodes.GetCount(), graph.wires.GetCount()));

	// Two nodes more, left of the shader.
	RowRef roughness = check.Find("Principled BSDF", "in.roughness");
	if (!roughness.IsValid())
	{
		check.Expect("the default material has a Principled BSDF with a Roughness", false);
		json.EndArray();
		return maxon::OK;
	}
	const maxon::Float shaderX = graph.nodes[roughness.node].x;
	const maxon::Float shaderY = graph.nodes[roughness.node].y;
	const maxon::BaseArray<PanelWire> none;
	source->AddNode(graph, "com.wolfnimations.cyclesrender.node.texnoise"_s, shaderX - 360.0, shaderY, RowRef(), none) iferr_return;
	canvas.Refresh(true);
	source->AddNode(graph, "com.wolfnimations.cyclesrender.node.attribute"_s, shaderX - 700.0, shaderY + 60.0, RowRef(), none) iferr_return;
	canvas.Refresh(true);
	canvas.Frame();
	SavePicture(canvas, folder, "material_start"_s);
	// Looked up again after every edit: the nodes' order may change.
	RowRef noise;
	RowRef metallic;
	auto find = [&]()
	{
		noise = check.Find("Noise Texture", "out.fac");
		roughness = check.Find("Principled BSDF", "in.roughness");
		metallic = check.Find("Principled BSDF", "in.metallic");
	};
	find();
	check.Expect("a node can be added", noise.node != NOTOK && noise.IsValid());
	check.Expect("the shader has sections", graph.nodes[roughness.node].sections.GetCount() == 8, FormatString("@", graph.nodes[roughness.node].sections.GetCount()));
	check.Expect("Roughness is a slider from 0 to 1", graph.GetRow(roughness).slider && graph.GetRow(roughness).low == 0.0 && graph.GetRow(roughness).high == 1.0);
	if (!noise.IsValid())
	{
		json.EndArray();
		return maxon::OK;
	}

	// A node by the right end of its title strip, beyond the text.
	cinema::Int32 x = 0;
	cinema::Int32 y = 0;
	cinema::Int32 toX = 0;
	cinema::Int32 toY = 0;
	const maxon::Float zoom = canvas.GetZoom();
	check.Place(GraphCanvas::PLACE::TITLE, noise, x, y);
	const cinema::Int32 end = x + cinema::Int32(NODE_WIDTH * 0.45 * zoom);
	maxon::Float was = graph.nodes[noise.node].x;
	check.Drag(LEFT, end, y, end - 40, y + 30);
	const maxon::Float moved = graph.nodes[noise.node].x;
	check.Expect("a node moves by the strip above it", maxon::Abs(moved - (was - 40.0 / zoom)) < 1.5, FormatString("@ to @", was, moved));
	check.Expect("the node moved is selected", canvas.GetSelectedNodes().GetCount() == 1);
	check.Step(doc, true);
	find();
	check.Expect("one undo takes the move back", maxon::Abs(graph.nodes[noise.node].x - was) < 0.5 && graph.nodes.GetCount() == 4, FormatString("@, @ nodes", graph.nodes[noise.node].x, graph.nodes.GetCount()));
	check.Step(doc, false);
	find();
	check.Expect("one redo brings it again", maxon::Abs(graph.nodes[noise.node].x - moved) < 0.5);
	check.Place(GraphCanvas::PLACE::TITLE, noise, x, y);
	was = graph.nodes[noise.node].x;
	check.Drag(LEFT, x, y, x + 100, y, 0, true);
	check.Expect("Escape leaves the node where it was", graph.nodes[noise.node].x == was);

	// A slider.
	const maxon::Float value = graph.GetRow(roughness).number;
	check.Place(GraphCanvas::PLACE::ROW, roughness, x, y);
	check.Drag(LEFT, x, y, x - cinema::Int32(NODE_WIDTH * 0.25 * zoom), y);
	check.Expect("a slider follows the mouse", maxon::Abs(graph.GetRow(roughness).number - (value - 0.25)) < 0.02, FormatString("@ to @", value, graph.GetRow(roughness).number));
	check.Step(doc, true);
	find();
	check.Expect("one undo takes the value back", maxon::Abs(graph.GetRow(roughness).number - value) < 0.0001, FormatString("@", graph.GetRow(roughness).number));
	check.Step(doc, false);
	find();

	// Wires.
	const maxon::Int wires = graph.wires.GetCount();
	check.Place(GraphCanvas::PLACE::ROW, noise, x, y);
	check.Place(GraphCanvas::PLACE::ROW, roughness, toX, toY);
	check.Drag(RIGHT, x, y, toX, toY);
	find();
	check.Expect("a right drag from a row wires it", graph.wires.GetCount() == wires + 1 && graph.GetRow(roughness).wired);
	SavePicture(canvas, folder, "material_wired"_s);
	check.Step(doc, true);
	find();
	check.Expect("one undo takes the wire back", graph.wires.GetCount() == wires);
	check.Step(doc, false);
	find();
	check.Expect("one redo brings it again, on the same nodes", graph.wires.GetCount() == wires + 1 && graph.GetRow(roughness).wired);
	check.Place(GraphCanvas::PLACE::TAB, roughness, x, y);
	check.Place(GraphCanvas::PLACE::ROW, metallic, toX, toY);
	check.Drag(LEFT, x - 5, y, toX, toY);
	find();
	SavePicture(canvas, folder, "material_rewired"_s);
	check.Expect("the end of a wire moves to another input", graph.wires.GetCount() == wires + 1 && !graph.GetRow(roughness).wired && graph.GetRow(metallic).wired);
	// Halfway along the wire, twice.
	check.Place(GraphCanvas::PLACE::TAB, noise, x, y);
	check.Place(GraphCanvas::PLACE::TAB, metallic, toX, toY);
	check.Click((x + toX) / 2, (y + toY) / 2, 0, true);
	find();
	check.Expect("a double click on a wire removes it", graph.wires.GetCount() == wires);
	const RowRef surface = check.Find("Principled BSDF", "out.bsdf");
	const RowRef scale = check.Find("Noise Texture", "in.scale");
	check.Place(GraphCanvas::PLACE::ROW, surface, x, y);
	check.Place(GraphCanvas::PLACE::ROW, scale, toX, toY);
	check.Drag(RIGHT, x, y, toX, toY);
	check.Expect("a shader does not go into a number", graph.wires.GetCount() == wires);

	// The selection: rows in their order, a band.
	check.Place(GraphCanvas::PLACE::ROW, metallic, x, y);
	check.Click(x, y);
	check.Place(GraphCanvas::PLACE::ROW, scale, x, y);
	check.Click(x, y, cinema::QSHIFT);
	check.Expect("rows are selected in order with Shift", canvas.GetSelectedRows().GetCount() == 2 && canvas.GetSelectedRows()[0] == metallic && canvas.GetSelectedRows()[1] == scale);
	SavePicture(canvas, folder, "material_selected"_s);
	check.Drag(LEFT, 2, canvas.GetHeight() - 2, canvas.GetWidth() * 2 / 3, 60);
	check.Expect("a band selects the nodes it touches", canvas.GetSelectedNodes().GetCount() >= 2, FormatString("@", canvas.GetSelectedNodes().GetCount()));
	check.Click(3, canvas.GetHeight() - 3);
	check.Expect("a click on the board clears the selection", canvas.GetSelectedNodes().IsEmpty() && canvas.GetSelectedRows().IsEmpty());

	// The checkbox.
	const RowRef box = check.Find("Principled BSDF", "in.thin_wall");
	if (box.IsValid())
	{
		check.Place(GraphCanvas::PLACE::CONTROL, box, x, y);
		const maxon::Float state = graph.GetRow(box).number;
		check.Click(x, y);
		check.Expect("a checkbox switches", graph.GetRow(box).number != state);
	}

	// The view.
	check.Place(GraphCanvas::PLACE::TITLE, noise, x, y);
	check.Drag(cinema::BFM_INPUT_MOUSEMIDDLE, 300, 300, 350, 320);
	check.Place(GraphCanvas::PLACE::TITLE, noise, toX, toY);
	check.Expect("the middle button pans", maxon::Abs(toX - x - 50) <= 1 && maxon::Abs(toY - y - 20) <= 1);
	was = graph.nodes[noise.node].x;
	check.Drag(LEFT, toX, toY, toX - 50, toY - 20, cinema::QALT);
	check.Place(GraphCanvas::PLACE::TITLE, noise, toX, toY);
	check.Expect("Alt before the press pans, also on a node", maxon::Abs(toX - x) <= 1 && graph.nodes[noise.node].x == was);
	check.Drag(RIGHT, 300, 300, 400, 300, cinema::QALT);
	check.Expect("Alt and the right button zoom", canvas.GetZoom() > zoom * 1.3, FormatString("@ to @", zoom, canvas.GetZoom()));

	// A node added with its wire, as from the menu a dropped wire opens.
	find();
	const maxon::Int nodes = graph.nodes.GetCount();
	source->AddNode(graph, "com.wolfnimations.cyclesrender.node.math"_s, shaderX - 300.0, shaderY + 520.0, roughness, none) iferr_return;
	canvas.Refresh(true);
	find();
	check.Expect("a new node is added with its wire", graph.nodes.GetCount() == nodes + 1 && graph.GetRow(roughness).wired);
	check.Step(doc, true);
	find();
	check.Expect("one undo takes both back", graph.nodes.GetCount() == nodes && !graph.GetRow(roughness).wired);

	// The graph changed by someone else, as Cinema 4D's Node Editor does: a group made of a node that is wired.
	source->AddNode(graph, "com.wolfnimations.cyclesrender.node.math"_s, shaderX - 300.0, shaderY + 520.0, roughness, none) iferr_return;
	canvas.Refresh(true);
	check.Expect("a graph just read counts as unchanged", !source->HasChanged());
	const maxon::nodes::NodesGraphModelRef model = static_cast<cinema::NodeMaterial*>(source->GetMaterial())->GetGraph(maxon::Id(CYCLES_NODESPACE_ID)) iferr_return;
	check.Expect("the material is found again after undos", source->GetMaterial() != nullptr, source->GetMaterial() == material ? "the same object"_s : "another object in its place"_s);
	const RowRef math = check.Find("Math", "out.value");
	if (math.IsValid())
	{
		maxon::NodePath path;
		model.GetViewRoot().GetChildren([&](const maxon::GraphNode& node) -> maxon::Result<maxon::Bool>
			{
				if (node.GetPath().ToString() == graph.nodes[math.node].key)
					path = node.GetPath();
				return true;
			}, maxon::NODE_KIND::NODE) iferr_return;
		maxon::BaseArray<maxon::GraphNode> grouped;
		grouped.Append(model.GetNode(path)) iferr_return;
		const maxon::TimeStamp before = model.GetModificationStamp();
		maxon::GraphTransaction transaction = model.BeginTransaction() iferr_return;
		model.MoveToGroup(maxon::nodes::NodeSystem(), maxon::Id("folder"), grouped) iferr_return;
		transaction.Commit() iferr_return;
		check.Expect("a change from outside is noticed", source->HasChanged(), FormatString("stamp @ to @, path @", before, model.GetModificationStamp(), path));
	}
	canvas.Refresh(false);
	find();
	const maxon::Int into = graph.FindWireTo(roughness);
	check.Expect("a group shows as a node with its wire", into != NOTOK && graph.nodes[graph.wires[into].from.node].tag == NODETAG::GROUP,
		into != NOTOK ? graph.nodes[graph.wires[into].from.node].title : "no wire"_s);
	cinema::BaseBitmap* preview = source->GetMaterial()->GetPreview(0);
	canvas.SetPreview(preview);
	cinema::BaseBitmap::Free(preview);
	canvas.Frame();
	SavePicture(canvas, folder, "material_group"_s);

	// The window's own way to the active material (this frees the source above), and an undo under it.
	follow();
	find();
	check.Expect("the window shows the active material", graph.nodes.GetCount() > 0 && noise.IsValid(), graph.name);
	canvas.Frame();
	DrawNow(canvas);
	if (noise.IsValid())
	{
		check.Place(GraphCanvas::PLACE::TITLE, noise, x, y);
		check.Drag(LEFT, x, y, x + 60, y);
		canvas.SetView(0.77, 0.0, 0.0);
		doc->DoUndo();
		follow();
		check.Expect("an undo keeps the view and the selection", maxon::Abs(canvas.GetZoom() - 0.77) < 0.001 && canvas.GetSelectedNodes().GetCount() == 1);
		DrawNow(canvas);
		check.Expect("and the view after the next picture", maxon::Abs(canvas.GetZoom() - 0.77) < 0.001);
	}
	json.EndArray();

	canvas.Frame();
	json.BeginArray("material_views");
	MeasureView(canvas, 1.0, "the material", PaintOptions(), json);
	json.EndArray();
	return maxon::OK;
}

void MeasurePanel(GraphCanvas& canvas, const maxon::String& folder, const maxon::Delegate<void()>& follow)
{
	JsonWriter json;
	json.BeginObject();
	json.String("cinema_4d", maxon::String::IntToString(cinema::GetC4DVersion()));
	json.Int("canvas_width", canvas.GetWidth());
	json.Int("canvas_height", canvas.GetHeight());
	json.Int("redraws_per_figure", REDRAWS);
	iferr (MeasureDrawing(canvas, folder, json))
		ApplicationOutput("Cycles Render: node graph: the drawing could not be measured. @", err);
	iferr (CheckGestures(canvas, folder, follow, json))
		ApplicationOutput("Cycles Render: node graph: the gestures could not be tried. @", err);
	json.EndObject();
	iferr (maxon::FileUtilities::WriteString(maxon::Url(folder + "/node_graph_measurement.json"_s), json.GetText()))
		ApplicationOutput("Cycles Render: node graph: the measurement could not be written. @", err);
	// Nothing of the tried material is worth a question whether to save it.
	cinema::BaseDocument* doc = cinema::GetActiveDocument();
	if (doc)
		cinema::KillDocument(doc);
	cinema::CallCommand(COMMAND_QUIT);
}

} // namespace cyclesrender
