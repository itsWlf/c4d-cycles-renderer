// SPDX-License-Identifier: Apache-2.0
// The checks of the node graph panel that are about a session by hand (panel_checks.h): the buttons above a node on the way up to
// them, the panel beside another renderer, and hundreds of mixed edits while Cinema 4D's own windows show the material.

#include "c4d.h"
#include "c4d_basematerial.h"

#include "../ids.h"
#include "../nodespace/cycles_nodes.h"
#include "../sdk_compat.h"
#include "material_graph.h"
#include "panel_checks.h"

namespace cyclesrender
{

using PLACE = GraphCanvas::PLACE;

static const cinema::Int32 LEFT = cinema::BFM_INPUT_MOUSELEFT;
static const cinema::Int32 RIGHT = cinema::BFM_INPUT_MOUSERIGHT;
static const maxon::Char* const SHADER = "Principled BSDF";
static const maxon::Char* const OUTPUT = "Material Output";
static const maxon::Char* const NOISE = "Noise Texture";

// The renderers beside which the panel is tried: Cinema 4D's own and Redshift.
static const cinema::Int32 STANDARD_RENDERER = 0;
static const cinema::Int32 REDSHIFT = 1036219;

static void SetRenderer(cinema::BaseDocument* doc, cinema::Int32 renderer)
{
	doc->GetActiveRenderData()->SetParameter(ConstDescIDLevel(RDATA_RENDERENGINE), renderer, cinema::DESCFLAGS_SET::NONE);
	cinema::EventAdd();
}

// A drag from a part of one row to another row.
static void DragTo(GestureCheck& check, cinema::Int32 channel, PLACE place, const RowRef& from, const RowRef& to, cinema::Int32 aside = 0)
{
	cinema::Int32 x = 0;
	cinema::Int32 y = 0;
	cinema::Int32 toX = 0;
	cinema::Int32 toY = 0;
	check.Place(place, from, x, y);
	check.Place(PLACE::ROW, to, toX, toY);
	check.Drag(channel, x + aside, y, toX, toY);
}

// Pulls a wire out of @p from, drops it on the empty board and takes the node named @p node from the menu.
static void AddAtWire(GestureCheck& check, const RowRef& from, const maxon::String& node)
{
	cinema::Int32 x = 0;
	cinema::Int32 y = 0;
	check.Place(PLACE::ROW, from, x, y);
	check.canvas.SetAnswer(node);
	check.Drag(RIGHT, x, y, 40, check.canvas.GetHeight() - 20);
	check.canvas.SetAnswer(maxon::String());
}

// ---- The buttons above a node ------------------------------------------------------------------------------------------

maxon::Result<void> CheckHover(GestureCheck& check)
{
	iferr_scope;
	GraphCanvas& canvas = check.canvas;
	MakeMaterial(check, "Hover"_s) iferr_return;
	const RowRef row = check.Find(SHADER, "out.bsdf");
	// (Nothing selected: a selected node keeps its buttons.)
	check.Click(3, canvas.GetHeight() - 3);
	for (const maxon::Float zoom : { 0.35, 0.58, 0.77, 1.0, 1.6 })
	{
		const PanelNode& node = canvas.GetGraph().nodes[row.node];
		canvas.SetView(zoom, node.x + NODE_WIDTH * 0.5, node.y);
		cinema::Int32 x = 0;
		cinema::Int32 y = 0;
		cinema::Int32 toX = 0;
		cinema::Int32 toY = 0;
		for (const PLACE button : { PLACE::SOLO, PLACE::SIZE })
		{
			for (const maxon::Bool straight : { true, false })
			{
				// From the first row up to the button: straight up, or aslant from the row's far end.
				canvas.Hover(1, canvas.GetHeight() - 1);
				check.Place(PLACE::ROW, row, x, y);
				check.Place(button, row, toX, toY);
				x = straight ? toX : x + cinema::Int32(NODE_WIDTH * 0.45 * zoom);
				maxon::Int lost = 0;
				const cinema::Int32 steps = maxon::Max(maxon::Abs(y - toY), maxon::Abs(x - toX));
				for (cinema::Int32 i = 0; i <= steps; ++i)
				{
					canvas.Hover(x + (toX - x) * i / steps, y + (toY - y) * i / steps);
					if (!canvas.HasButtons(row.node))
						++lost;
				}
				check.Expect("the buttons above a node stay on the way up to them", lost == 0, FormatString("zoom @, button @, @: gone at @ of @ pixels", zoom, maxon::Int(button), straight ? "straight"_s : "aslant"_s, lost, steps));
			}
		}
		check.Place(PLACE::SOLO, row, x, y);
		canvas.Hover(x - 20, y - 18);
		const maxon::Bool beside = canvas.HasButtons(row.node);
		canvas.Hover(x - 60, y - 60);
		check.Expect("they stay in a margin around them and go beyond it", beside && !canvas.HasButtons(row.node), FormatString("zoom @, in the margin @", zoom, beside));
	}
	canvas.Frame();
	return maxon::OK;
}

// ---- Another renderer ------------------------------------------------------------------------------------------------

maxon::Result<void> CheckRenderers(GestureCheck& check, const maxon::Delegate<void()>& follow)
{
	iferr_scope;
	GraphCanvas& canvas = check.canvas;
	const PanelGraph& graph = canvas.GetGraph();
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	check.Expect("the panel's command can be chosen", cinema::IsCommandEnabled(ID_NODE_GRAPH_COMMAND));
	for (const cinema::Int32 renderer : { STANDARD_RENDERER, REDSHIFT })
	{
		const maxon::String name = renderer == REDSHIFT ? "Redshift"_s : "Standard"_s;
		if (renderer == REDSHIFT && !cinema::FindPlugin(renderer, cinema::PLUGINTYPE::VIDEOPOST))
		{
			ApplicationOutput("Cycles Render: node graph: Redshift is not installed, the checks beside it are left out.");
			continue;
		}
		SetRenderer(doc, renderer);
		cinema::GeData active;
		doc->GetActiveRenderData()->GetParameter(ConstDescIDLevel(RDATA_RENDERENGINE), active, cinema::DESCFLAGS_GET::NONE);
		MakeMaterial(check, "Beside "_s + name) iferr_return;
		// (The window's own way to it.)
		canvas.SetSource(nullptr, maxon::String());
		follow();
		auto metallic = [&check]() { return check.Find(SHADER, "in.metallic"); };
		check.Expect("another renderer is set: the panel shows the material", active.GetInt32() == renderer && metallic().IsValid() && graph.name == "Beside "_s + name, name);
		if (!metallic().IsValid())
			continue;
		canvas.Frame();
		check.Expect("with its sections and sliders", graph.nodes[metallic().node].sections.GetCount() == 8 && graph.GetRow(metallic()).slider, name);
		check.Edit("another renderer is set: a value", [&]()
			{
				cinema::Int32 x = 0;
				cinema::Int32 y = 0;
				check.Place(PLACE::ROW, metallic(), x, y);
				check.Drag(LEFT, x, y, x + 30, y);
			}, [&]() -> maxon::Bool { return graph.GetRow(metallic()).number > 0.0; });
		check.Edit("another renderer is set: a wire", [&]() { DragTo(check, RIGHT, PLACE::ROW, check.Find(SHADER, "out.bsdf"), check.Find(OUTPUT, "in.volume")); }, [&]() -> maxon::Bool
			{ return check.IsWired(SHADER, "out.bsdf", OUTPUT, "in.volume"); });
		const maxon::Int count = graph.nodes.GetCount();
		check.Edit("another renderer is set: a node at a dropped wire", [&]() { AddAtWire(check, check.Find(SHADER, "in.base_color"), "Color Ramp"_s); }, [&]() -> maxon::Bool
			{ return graph.nodes.GetCount() == count + 1 && graph.GetRow(check.Find(SHADER, "in.base_color")).wired; });
		check.ClickOn(PLACE::TITLE, check.Find("Color Ramp", "out.color"));
		check.Edit("another renderer is set: a node deleted", [&]() { check.Key(cinema::KEY_DELETE); }, [&]() -> maxon::Bool { return graph.nodes.GetCount() == count; });
	}
	SetRenderer(doc, STANDARD_RENDERER);
	return maxon::OK;
}

// ---- A session -------------------------------------------------------------------------------------------------------

// An input or output of a folder by its name.
static RowRef FindFolderRow(const GestureCheck& check)
{
	const PanelGraph& graph = check.canvas.GetGraph();
	for (maxon::Int i = 0; i < graph.nodes.GetCount(); ++i)
	{
		if (graph.nodes[i].folder)
			return { i, 0 };
	}
	return RowRef();
}

// Edits made at one tick of the window's timer: between the ticks Cinema 4D redraws its managers, has the thumbnail rendered, and the
// window fetches it.
static const maxon::Int EDITS_PER_TICK = 4;
static const maxon::Int KINDS_OF_EDIT = 19;
static const maxon::Int LEAST_ROUNDS = 40;
// After so many edits a pause, in ticks: long enough for the window to fetch the picture, which waits for quiet.
static const maxon::Int EDITS_UNTIL_PAUSE = 48;
static const maxon::Int PAUSE_TICKS = 12;

maxon::Result<void> SessionCheck::Start(const maxon::Delegate<void()>& follow)
{
	iferr_scope;
	SetRenderer(cinema::GetActiveDocument(), STANDARD_RENDERER);
	MakeMaterial(_check, "Session"_s) iferr_return;
	// From here on the canvas shows the window's own graph of the material, as without the checks.
	_check.canvas.SetSource(nullptr, maxon::String());
	follow();
	_check.canvas.Frame();
	const SOCKET color = SOCKET::COLOR;
	GetAddableCyclesNodes(&color, ROWSIDE::OUTPUT, _givers) iferr_return;
	GetAddableCyclesNodes(&color, ROWSIDE::INPUT, _takers) iferr_return;
	_rounds = maxon::Max(LEAST_ROUNDS, maxon::Max(_givers.GetCount(), _takers.GetCount()));
	return maxon::OK;
}

maxon::Bool SessionCheck::Next(const maxon::Delegate<void()>& follow)
{
	if (_rounds == 0)
	{
		iferr (Start(follow))
		{
			_check.Expect("the session starts", false, err.GetMessage());
			return false;
		}
		return true;
	}
	if (_pause > 0 && --_pause > 0)
		return true;
	const GraphCanvas& canvas = _check.canvas;
	const maxon::Int edits = _rounds * KINDS_OF_EDIT;
	// The first half beside another renderer, the second with this one: only then the Attribute Manager shows the material's Cycles page.
	if (_edits == edits / 2)
		SetRenderer(cinema::GetActiveDocument(), ID_CYCLES_VIDEOPOST);
	for (maxon::Int i = 0; i < EDITS_PER_TICK && _edits < edits; ++i, ++_edits)
	{
		if (canvas.GetGraph().folders.IsEmpty() && (!_check.Find(SHADER, "out.bsdf").IsValid() || !_check.Find(OUTPUT, "in.volume").IsValid() || !_check.Find(NOISE, "out.color").IsValid()))
		{
			_check.Expect("the session's graph is there", false, FormatString("gone after @ edits", _edits));
			return false;
		}
		const maxon::String before = _check.GetFingerprint();
		const maxon::Float64 began = cinema::GeGetMilliSeconds();
		Edit(_edits % KINDS_OF_EDIT, _edits / KINDS_OF_EDIT);
		_milliseconds[_edits % KINDS_OF_EDIT] += cinema::GeGetMilliSeconds() - began;
		if (_check.GetFingerprint() != before)
			continue;
		++_without;
		if (_kinds.GetLength() < 200)
			_kinds += FormatString(" @:@", _edits / KINDS_OF_EDIT, _edits % KINDS_OF_EDIT);
	}
	if (_edits < edits)
	{
		if (_edits % EDITS_UNTIL_PAUSE == 0)
		{
			_pause = PAUSE_TICKS;
			ApplicationOutput("Cycles Render: node graph: @ of @ edits of the session.", _edits, edits);
		}
		return true;
	}
	_check.Expect("a session of mixed edits: each changed the graph", _without == 0, FormatString("@ edits, @ without a change (round:kind)@; @ kinds of node put at a wire into a colour, @ at one out of a colour", _edits, _without,
		_kinds, _givers.GetCount(), _takers.GetCount()));
	maxon::String times;
	for (maxon::Int kind = 0; kind < KINDS_OF_EDIT; ++kind)
		times += FormatString(" @:@", kind, maxon::Int(_milliseconds[kind] / maxon::Float64(_rounds)));
	_check.Expect("the time an edit takes on average, in milliseconds (kind:time)", true, times);
	return false;
}

// One edit. A round of them leaves the nodes and the wires as they were.
void SessionCheck::Edit(maxon::Int kind, maxon::Int round)
{
	GraphCanvas& canvas = _check.canvas;
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	const RowRef bsdf = _check.Find(SHADER, "out.bsdf");
	const RowRef surface = _check.Find(OUTPUT, "in.surface");
	const RowRef volume = _check.Find(OUTPUT, "in.volume");
	cinema::Int32 x = 0;
	cinema::Int32 y = 0;
	cinema::Int32 toX = 0;
	cinema::Int32 toY = 0;
	switch (kind)
	{
		case 0:
			// To one side and in the next round to the other, stored at each step.
			_check.Place(PLACE::ROW, _check.Find(SHADER, "in.metallic"), x, y);
			_check.Drag(LEFT, x, y, x + (round % 2 ? -30 : 30), y);
			break;
		case 1: DragTo(_check, RIGHT, PLACE::ROW, bsdf, volume); break;
		case 2:
			// A double click on the middle of the wire.
			_check.Place(PLACE::TAB, bsdf, x, y);
			_check.Place(PLACE::TAB, volume, toX, toY);
			_check.Click((x + toX) / 2, (y + toY) / 2, 0, true);
			break;
		case 3: _check.Step(doc, true); break;
		case 4: _check.Step(doc, false); break;
		case 5: AddAtWire(_check, _check.Find(SHADER, "in.base_color"), _givers[round % _givers.GetCount()].label); break;
		case 6: _check.Key(cinema::KEY_DELETE); break;
		case 7: DragTo(_check, LEFT, PLACE::TAB, surface, volume, -5); break;
		case 8: DragTo(_check, LEFT, PLACE::TAB, volume, surface, -5); break;
		case 9: AddAtWire(_check, _check.Find(NOISE, "out.color"), _takers[round % _takers.GetCount()].label); break;
		case 10: _check.Step(doc, true); break;
		case 12:
			// Two nodes into a folder, an input and an output of it from inside, one of its sides moved, and out again.
			_check.ClickOn(PLACE::TITLE, _check.Find("Math", "in.value"));
			_check.ClickOn(PLACE::TITLE, _check.Find("Separate XYZ", "out.x"), cinema::QSHIFT);
			canvas.FolderSelected();
			break;
		case 13: _check.ClickOn(PLACE::ENTER, FindFolderRow(_check)); break;
		case 14: DragTo(_check, RIGHT, PLACE::ROW, _check.Find("Math", "in.value"), _check.Find("Folder Inputs", "new")); break;
		case 15:
			_check.Place(PLACE::TITLE, _check.Find("Folder Outputs", "new"), x, y);
			_check.Drag(LEFT, x, y, x + 20, y + 20);
			break;
		case 16: canvas.GoToFolder(0); break;
		case 17:
			_check.ClickOn(PLACE::TITLE, FindFolderRow(_check));
			canvas.DissolveSelected();
			break;
		case 18:
			// One number of a vector.
			canvas.GetComponentPlace(_check.Find("Mapping", "in.location"), round % 3, x, y);
			_check.Drag(LEFT, x, y, x + 25, y);
			break;
		default:
			canvas.SetAnswer(FormatString("1.@", 10 + round % 80));
			canvas.OpenField(_check.Find(SHADER, "in.ior"), 0);
			canvas.SetAnswer(maxon::String());
			break;
	}
}

} // namespace cyclesrender
