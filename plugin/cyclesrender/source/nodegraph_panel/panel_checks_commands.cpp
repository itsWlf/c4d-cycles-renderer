// SPDX-License-Identifier: Apache-2.0
// The checks of the node graph panel's further gestures and commands (panel_checks.h). Each starts from the graph the one before left,
// which is said above it.

#include "c4d.h"
#include "c4d_basematerial.h"
#include "maxon/nodesgraph.h"

#include "../nodespace/cycles_nodes.h"
#include "material_graph.h"
#include "node_graph_dialog.h"
#include "panel_checks.h"

namespace cyclesrender
{

using PLACE = GraphCanvas::PLACE;
using Stop = GestureCheck::Stop;

static const cinema::Int32 LEFT = cinema::BFM_INPUT_MOUSELEFT;
static const cinema::Int32 RIGHT = cinema::BFM_INPUT_MOUSERIGHT;

static maxon::BaseArray<Stop> Way(std::initializer_list<Stop> stops)
{
	maxon::BaseArray<Stop> way;
	for (const Stop& stop : stops)
		way.Append(stop) iferr_ignore("The check then fails.");
	return way;
}

static maxon::Result<void> Add(MaterialGraph* source, GraphCanvas& canvas, const maxon::Char* kind, maxon::Float x, maxon::Float y)
{
	iferr_scope;
	NodeKeys made;
	source->AddNode(canvas.GetGraph(), "com.wolfnimations.cyclesrender.node."_s + maxon::String(kind), x, y, RowRef(), maxon::BaseArray<PanelWire>(), made) iferr_return;
	canvas.Refresh(true);
	return maxon::OK;
}

// A new material as the active one, with the nodes the checks use around its Principled BSDF:
// Mapping > Noise Texture > Roughness, and a Math, a Separate XYZ and an Attribute without wires.
maxon::Result<MaterialGraph*> MakeMaterial(GestureCheck& check, const maxon::String& name)
{
	iferr_scope;
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	cinema::BaseMaterial* const material = cinema::BaseMaterial::Alloc(Mmaterial);
	if (!doc || !material)
		return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
	material->SetName(name);
	static_cast<cinema::NodeMaterial*>(material)->CreateDefaultGraph(maxon::Id(CYCLES_NODESPACE_ID)) iferr_return;
	doc->InsertMaterial(material);
	doc->SetActiveMaterial(material);
	GraphCanvas& canvas = check.canvas;
	MaterialGraph* const source = NewObj(MaterialGraph, material) iferr_return;
	canvas.SetSource(source, maxon::String());
	const RowRef shader = check.Find("Principled BSDF", "in.roughness");
	if (!shader.IsValid())
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, "the new material has no Principled BSDF"_s);
	const maxon::Float x = canvas.GetGraph().nodes[shader.node].x;
	const maxon::Float y = canvas.GetGraph().nodes[shader.node].y;
	Add(source, canvas, "mapping", x - 1300.0, y) iferr_return;
	Add(source, canvas, "texnoise", x - 900.0, y) iferr_return;
	Add(source, canvas, "math", x - 450.0, y + 620.0) iferr_return;
	Add(source, canvas, "separatexyz", x - 900.0, y + 620.0) iferr_return;
	Add(source, canvas, "attribute", x - 1300.0, y + 620.0) iferr_return;
	canvas.SetMinimap(false);
	canvas.Frame();
	check.Travel(RIGHT, { PLACE::ROW, check.Find("Mapping", "out.vector") }, Way({ { PLACE::ROW, check.Find("Noise Texture", "in.vector") } }));
	check.Travel(RIGHT, { PLACE::ROW, check.Find("Noise Texture", "out.fac") }, Way({ { PLACE::ROW, check.Find("Principled BSDF", "in.roughness") } }));
	check.Expect("the material for the checks is wired", check.IsWired("Mapping", "out.vector", "Noise Texture", "in.vector") && check.IsWired("Noise Texture", "out.fac", "Principled BSDF", "in.roughness"));
	return source;
}

static NODESIZE SizeOf(const GestureCheck& check, const RowRef& ref)
{
	return check.canvas.GetGraph().nodes[ref.node].size;
}

// The two buttons above a node, and a slider that is stored while it is dragged.
static maxon::Result<void> CheckNodes(GestureCheck& check)
{
	iferr_scope;
	GraphCanvas& canvas = check.canvas;
	const PanelGraph& graph = canvas.GetGraph();
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	auto shader = [&check]() { return check.Find("Principled BSDF", "in.metallic"); };

	// Many steps, one undo; the values in between are stored too.
	check.Edit("a slider drag of many stored values", [&]()
		{
			check.Travel(LEFT, { PLACE::ROW, shader() }, Way({ { PLACE::ROW, shader(), 0, 60 }, { PLACE::ROW, shader(), 0, 25 }, { PLACE::ROW, shader(), 0, 40 } }));
		}, [&]() -> maxon::Bool { return graph.GetRow(shader()).number > 0.05; });
	const maxon::String before = check.GetFingerprint();
	check.Travel(LEFT, { PLACE::ROW, shader() }, Way({ { PLACE::ROW, shader(), 0, -90 } }), true);
	check.Expect("Escape puts a dragged value back", check.GetFingerprint() == before);
	check.Step(doc, true);
	check.Expect("and leaves no step of its own: one undo takes the drag before", check.GetFingerprint() != before && graph.GetRow(shader()).number == 0.0, FormatString("@", graph.GetRow(shader()).number));
	check.Step(doc, false);

	// (The buttons show on the selected node.)
	check.ClickOn(PLACE::TITLE, shader());
	for (const NODESIZE size : { NODESIZE::WIRED, NODESIZE::SMALL, NODESIZE::FULL })
	{
		check.Edit(size == NODESIZE::WIRED ? "the size button: 3 to 2" : size == NODESIZE::SMALL ? "the size button: 2 to 1" : "the size button: 1 to 3",
			[&]() { check.ClickOn(PLACE::SIZE, shader()); }, [&]() -> maxon::Bool { return SizeOf(check, shader()) == size; });
		if (size != NODESIZE::FULL)
			SavePicture(canvas, check.folder, FormatString("size_@", maxon::Int(size)));
	}
	check.ClickOn(PLACE::SIZE, shader());
	check.ClickOn(PLACE::SIZE, shader());
	check.Expect("the node is small for the next check", SizeOf(check, shader()) == NODESIZE::SMALL);
	check.Edit("a wire dropped on a small node goes into the first free input that fits", [&]()
		{
			check.Travel(RIGHT, { PLACE::ROW, check.Find("Separate XYZ", "out.x") }, Way({ { PLACE::TITLE, shader(), 0, 0, 20 } }));
		}, [&]() -> maxon::Bool { return check.IsWired("Separate XYZ", "out.x", "Principled BSDF", "in.metallic"); });
	check.Step(doc, true);
	check.ClickOn(PLACE::SIZE, shader());

	check.ClickOn(PLACE::TITLE, check.Find("Noise Texture", "out.fac"));
	check.Edit("Solo", [&]() { check.ClickOn(PLACE::SOLO, check.Find("Noise Texture", "out.fac")); },
		[&]() -> maxon::Bool { return graph.nodes[check.Find("Noise Texture", "out.fac").node].solo && !graph.nodes[shader().node].solo; });
	SavePicture(canvas, check.folder, "solo"_s);
	check.Edit("Solo off", [&]() { check.ClickOn(PLACE::SOLO, check.Find("Noise Texture", "out.fac")); },
		[&]() -> maxon::Bool { return !graph.nodes[check.Find("Noise Texture", "out.fac").node].solo; });
	return maxon::OK;
}

// Ctrl and Alt in a move. The graph: Mapping > Noise > Roughness; Math free.
static maxon::Result<void> CheckMoves(GestureCheck& check)
{
	iferr_scope;
	GraphCanvas& canvas = check.canvas;
	const PanelGraph& graph = canvas.GetGraph();
	auto noise = [&check]() { return check.Find("Noise Texture", "out.fac"); };
	auto math = [&check]() { return check.Find("Math", "out.value"); };
	auto shader = [&check]() { return check.Find("Principled BSDF", "in.roughness"); };
	const maxon::Float zoom = canvas.GetZoom();

	const maxon::Int count = graph.nodes.GetCount();
	const maxon::Float x = graph.nodes[noise().node].x;
	canvas.SetPause([&]() { SavePicture(canvas, check.folder, "gesture_duplicate"_s); });
	check.Edit("Ctrl pressed during the drag duplicates", [&]()
		{
			check.Travel(LEFT, { PLACE::TITLE, noise() }, Way({ { PLACE::TITLE, noise(), 0, 10, -20 }, { PLACE::TITLE, noise(), cinema::QCTRL, 20, -120 }, { PLACE::TITLE, noise(), 0, 30, -140 } }));
		}, [&]() -> maxon::Bool
		{
			// The copy is selected; it has the wire that came in, the one that went out stays with the original.
			if (graph.nodes.GetCount() != count + 1 || canvas.GetSelectedNodes().GetCount() != 1)
				return false;
			const maxon::Int copy = canvas.GetSelectedNodes()[0];
			maxon::Int in = 0;
			maxon::Int out = 0;
			for (const PanelWire& wire : graph.wires)
			{
				in += wire.to.node == copy ? 1 : 0;
				out += wire.from.node == copy ? 1 : 0;
			}
			return in == 1 && out == 0 && maxon::Abs(graph.nodes[copy].x - x - 30.0 / zoom) < 1.5 && graph.wires.GetCount() == 4;
		});
	check.Step(cinema::GetActiveDocument(), true);

	// The middle between the noise's output and the shader's input: on the wire.
	cinema::Int32 x1 = 0, y1 = 0, x2 = 0, y2 = 0, mx = 0, my = 0;
	check.Place(PLACE::TAB, noise(), x1, y1);
	check.Place(PLACE::TAB, shader(), x2, y2);
	check.Place(PLACE::TITLE, math(), mx, my);
	const cinema::Int32 dx = (x1 + x2) / 2 - mx;
	const cinema::Int32 dy = (y1 + y2) / 2 - my - cinema::Int32(60.0 * zoom);
	auto isThrough = [&]() -> maxon::Bool { return check.IsWired("Noise Texture", "out.fac", "Math", "in.value") && check.IsWired("Math", "out.value", "Principled BSDF", "in.roughness"); };
	check.Edit("a move without Alt leaves the wires", [&]() { check.Travel(LEFT, { PLACE::TITLE, math() }, Way({ { PLACE::TITLE, math(), cinema::QALT, dx, dy }, { PLACE::TITLE, math(), 0, dx, dy } })); },
		[&]() -> maxon::Bool { return check.IsWired("Noise Texture", "out.fac", "Principled BSDF", "in.roughness"); });
	check.Step(cinema::GetActiveDocument(), true);
	canvas.SetPause([&]() { SavePicture(canvas, check.folder, "gesture_insert"_s); });
	check.Edit("Alt pressed during the drag puts the node into the line", [&]() { check.Travel(LEFT, { PLACE::TITLE, math() }, Way({ { PLACE::TITLE, math(), 0, 10, 0 }, { PLACE::TITLE, math(), cinema::QALT, dx, dy } })); }, isThrough);
	check.Edit("a short Alt drag leaves it in its line", [&]() { check.Travel(LEFT, { PLACE::TITLE, math() }, Way({ { PLACE::TITLE, math(), 0, 6, 0 }, { PLACE::TITLE, math(), cinema::QALT, 8, 4 } })); }, isThrough);
	canvas.SetPause([&]() { SavePicture(canvas, check.folder, "gesture_take_out"_s); });
	check.Edit("Alt takes the node out of its line, which closes", [&]() { check.Travel(LEFT, { PLACE::TITLE, math() }, Way({ { PLACE::TITLE, math(), 0, 10, 0 }, { PLACE::TITLE, math(), cinema::QALT, -dx, -dy + 300 } })); },
		[&]() -> maxon::Bool { return check.IsWired("Noise Texture", "out.fac", "Principled BSDF", "in.roughness") && graph.wires.GetCount() == 3; });

	const maxon::Float was = graph.nodes[math().node].x;
	check.Drag(LEFT, mx, my, mx + 50, my, cinema::QALT);
	check.Expect("Alt before the press moves the view, not the node", graph.nodes[math().node].x == was);
	canvas.Frame();
	return maxon::OK;
}

// Wires: chains, several values, the Connect button, the arrow keys, a wire dropped elsewhere. The graph: as above.
static maxon::Result<void> CheckWires(GestureCheck& check)
{
	iferr_scope;
	GraphCanvas& canvas = check.canvas;
	const PanelGraph& graph = canvas.GetGraph();
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	const cinema::Int32 SHIFT = cinema::QSHIFT;

	canvas.SetPause([&]() { SavePicture(canvas, check.folder, "gesture_chain"_s); });
	check.Edit("a Shift chain takes the value the mouse passed on each node", [&]()
		{
			check.Travel(RIGHT, { PLACE::ROW, check.Find("Separate XYZ", "out.y") }, Way({ { PLACE::ROW, check.Find("Math", "in.value"), SHIFT }, { PLACE::ROW, check.Find("Math", "in.value_001"), SHIFT },
				{ PLACE::ROW, check.Find("Principled BSDF", "in.metallic") } }));
		}, [&]() -> maxon::Bool { return check.IsWired("Separate XYZ", "out.y", "Math", "in.value_001") && check.IsWired("Math", "out.value", "Principled BSDF", "in.metallic") && graph.wires.GetCount() == 5; });
	check.Step(doc, true);
	const maxon::String before = check.GetFingerprint();
	check.Travel(RIGHT, { PLACE::ROW, check.Find("Separate XYZ", "out.y") }, Way({ { PLACE::ROW, check.Find("Math", "in.value"), SHIFT }, { PLACE::ROW, check.Find("Principled BSDF", "in.metallic") } }), true);
	check.Expect("a chain ended with Escape wires nothing", check.GetFingerprint() == before);
	check.Edit("a chain released beside everything ends at its last node", [&]()
		{
			check.Travel(RIGHT, { PLACE::ROW, check.Find("Separate XYZ", "out.y") }, Way({ { PLACE::ROW, check.Find("Math", "in.value"), SHIFT }, { PLACE::ROW, check.Find("Math", "in.value"), 0, 0, 500 } }));
		}, [&]() -> maxon::Bool { return check.IsWired("Separate XYZ", "out.y", "Math", "in.value") && graph.wires.GetCount() == 4; });
	check.Step(doc, true);
	check.Edit("a chain pulled backwards, from an input", [&]()
		{
			check.Travel(RIGHT, { PLACE::ROW, check.Find("Principled BSDF", "in.metallic") }, Way({ { PLACE::ROW, check.Find("Math", "out.value"), SHIFT }, { PLACE::ROW, check.Find("Math", "in.value_001"), SHIFT },
				{ PLACE::ROW, check.Find("Separate XYZ", "out.z") } }));
		}, [&]() -> maxon::Bool { return check.IsWired("Separate XYZ", "out.z", "Math", "in.value_001") && check.IsWired("Math", "out.value", "Principled BSDF", "in.metallic"); });
	check.Step(doc, true);

	// Z, then X: their order counts, not their places.
	auto select = [&](const RowRef& first, const RowRef& second)
	{
		check.ClickOn(PLACE::ROW, first);
		check.ClickOn(PLACE::ROW, second, SHIFT);
	};
	select(check.Find("Separate XYZ", "out.z"), check.Find("Separate XYZ", "out.x"));
	check.Edit("several values dropped on a node connect in the order of selection", [&]()
		{
			check.Travel(LEFT, { PLACE::ROW, check.Find("Separate XYZ", "out.x") }, Way({ { PLACE::ROW, check.Find("Math", "in.value") } }));
		}, [&]() -> maxon::Bool { return check.IsWired("Separate XYZ", "out.z", "Math", "in.value") && check.IsWired("Separate XYZ", "out.x", "Math", "in.value_001"); });
	check.Step(doc, true);

	select(check.Find("Math", "in.value"), check.Find("Separate XYZ", "out.y"));
	check.Edit("Connect wires the selected values", [&]() { canvas.ConnectSelected(); }, [&]() -> maxon::Bool { return check.IsWired("Separate XYZ", "out.y", "Math", "in.value") && graph.wires.GetCount() == 4; });
	select(check.Find("Math", "in.value_001"), check.Find("Math", "out.value"));
	const maxon::String wired = check.GetFingerprint();
	canvas.ConnectSelected();
	check.Expect("Connect never wires two values of one node", check.GetFingerprint() == wired);

	// Y feeds Math's first value: down to the second, and no further.
	check.ClickOn(PLACE::ROW, check.Find("Separate XYZ", "out.y"));
	check.Edit("Down moves the other end of the wire", [&]() { check.Key(cinema::KEY_DOWN); }, [&]() -> maxon::Bool { return check.IsWired("Separate XYZ", "out.y", "Math", "in.value_001") && graph.wires.GetCount() == 4; });
	const maxon::String lowest = check.GetFingerprint();
	check.Key(cinema::KEY_DOWN);
	check.Expect("and stays at the last value that takes it", check.GetFingerprint() == lowest);
	check.ClickOn(PLACE::ROW, check.Find("Math", "in.value_001"));
	check.Edit("Up on an input goes through the outputs", [&]() { check.Key(cinema::KEY_UP); }, [&]() -> maxon::Bool { return check.IsWired("Separate XYZ", "out.x", "Math", "in.value_001"); });
	// The noise's Factor in Roughness, and in Metallic too: both move, over the values that do not fit.
	check.Travel(RIGHT, { PLACE::ROW, check.Find("Noise Texture", "out.fac") }, Way({ { PLACE::ROW, check.Find("Principled BSDF", "in.metallic") } }));
	check.ClickOn(PLACE::ROW, check.Find("Noise Texture", "out.fac"));
	check.Edit("Down moves every wire of an output", [&]() { check.Key(cinema::KEY_DOWN); }, [&]() -> maxon::Bool
		{
			return check.IsWired("Noise Texture", "out.fac", "Principled BSDF", "in.roughness") && check.IsWired("Noise Texture", "out.fac", "Principled BSDF", "in.ior") && !graph.GetRow(check.Find("Principled BSDF", "in.metallic")).wired;
		});
	check.Edit("Up moves them back", [&]() { check.Key(cinema::KEY_UP); }, [&]() -> maxon::Bool
		{
			return check.IsWired("Noise Texture", "out.fac", "Principled BSDF", "in.metallic") && check.IsWired("Noise Texture", "out.fac", "Principled BSDF", "in.roughness");
		});

	// A wire's end taken off and dropped on the board.
	const maxon::String wires = check.GetFingerprint();
	const RowRef roughness = check.Find("Principled BSDF", "in.roughness");
	canvas.SetAnswer(maxon::String());
	check.Travel(LEFT, { PLACE::TAB, roughness, 0, -4 }, Way({ { PLACE::TAB, roughness, 0, -100, -600 } }));
	check.Expect("a wire taken off stays when nothing is chosen in the menu", check.GetFingerprint() == wires);
	canvas.SetAnswer("Clamp"_s);
	check.Edit("a node chosen there gets the wire", [&]() { check.Travel(LEFT, { PLACE::TAB, roughness, 0, -4 }, Way({ { PLACE::TAB, roughness, 0, -100, -600 } })); },
		[&]() -> maxon::Bool { return check.IsWired("Noise Texture", "out.fac", "Clamp", "in.value") && !graph.GetRow(check.Find("Principled BSDF", "in.roughness")).wired; });
	canvas.SetAnswer(maxon::String());
	check.Step(doc, true);

	// Right clicks and drags.
	canvas.SetAnswer("Duplicate"_s);
	const maxon::Int count = graph.nodes.GetCount();
	CanvasPress press;
	press.channel = RIGHT;
	check.Place(PLACE::TITLE, check.Find("Math", "out.value"), press.x, press.y);
	check.Edit("a right click without a drag opens the menu (Duplicate)", [&]() { canvas.Play(press, maxon::BaseArray<DragStep>(), false); }, [&]() -> maxon::Bool { return graph.nodes.GetCount() == count + 1; });
	canvas.SetAnswer(maxon::String());
	check.Step(doc, true);
	cinema::Int32 x = 0, y = 0, toX = 0, toY = 0;
	check.Place(PLACE::TITLE, check.Find("Math", "out.value"), x, y);
	check.Drag(RIGHT, 5, canvas.GetHeight() - 5, 65, canvas.GetHeight() - 45);
	check.Place(PLACE::TITLE, check.Find("Math", "out.value"), toX, toY);
	check.Expect("a right drag on the empty board pans", maxon::Abs(toX - x - 60) <= 1 && maxon::Abs(toY - y + 40) <= 1);
	canvas.Frame();
	return maxon::OK;
}

// Values typed. A colour's dialog is no part of it.
static maxon::Result<void> CheckTyping(GestureCheck& check)
{
	iferr_scope;
	GraphCanvas& canvas = check.canvas;
	const PanelGraph& graph = canvas.GetGraph();
	auto type = [&](const RowRef& ref, const maxon::Char* text, cinema::Int32 beside = 0)
	{
		canvas.SetAnswer(maxon::String(text));
		cinema::Int32 x = 0;
		cinema::Int32 y = 0;
		check.Place(PLACE::ROW, ref, x, y);
		check.Click(x + beside, y, 0, true);
		canvas.SetAnswer(maxon::String());
	};
	auto ior = [&check]() { return check.Find("Principled BSDF", "in.ior"); };
	check.Edit("a number typed after a double click", [&]() { type(ior(), "1.33"); }, [&]() -> maxon::Bool { return maxon::Abs(graph.GetRow(ior()).number - 1.33) < 0.000001; });
	check.Edit("a formula", [&]() { type(ior(), "3/2+0,25"); }, [&]() -> maxon::Bool { return maxon::Abs(graph.GetRow(ior()).number - 1.75) < 0.000001; });
	const maxon::String before = check.GetFingerprint();
	type(ior(), "blue(");
	check.Expect("what is no number leaves the value", check.GetFingerprint() == before);
	auto scale = [&check]() { return check.Find("Mapping", "in.scale"); };
	// The third component lies near the right end.
	const cinema::Int32 last = cinema::Int32(NODE_WIDTH * 0.4 * canvas.GetZoom());
	check.Edit("a component of a vector", [&]() { type(scale(), "2.5", last); }, [&]() -> maxon::Bool { return graph.GetRow(scale()).vector == maxon::Vector(1.0, 1.0, 2.5); });
	auto name = [&check]() { return check.Find("Attribute", "prop.attribute_name"); };
	check.Edit("a text", [&]() { type(name(), "my \"name\", with comma"); }, [&]() -> maxon::Bool { return graph.GetRow(name()).text == "my \"name\", with comma"_s; });
	return maxon::OK;
}

// Folders, deleting and drops from the scene. The graph: Mapping > Noise > Metallic and Roughness, Separate XYZ > Math.
static maxon::Result<void> CheckFolders(GestureCheck& check, MaterialGraph* source)
{
	iferr_scope;
	GraphCanvas& canvas = check.canvas;
	const PanelGraph& graph = canvas.GetGraph();
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	const maxon::Int count = graph.nodes.GetCount();
	const maxon::Int wires = graph.wires.GetCount();
	check.ClickOn(PLACE::TITLE, check.Find("Noise Texture", "out.fac"));
	check.ClickOn(PLACE::TITLE, check.Find("Mapping", "out.vector"), cinema::QSHIFT);
	auto findFolder = [&]() -> maxon::Int
	{
		for (maxon::Int i = 0; i < graph.nodes.GetCount(); ++i)
		{
			if (graph.nodes[i].folder)
				return i;
		}
		return NOTOK;
	};
	check.Edit("the Folder button puts the selected nodes into a folder, with its wires", [&]() { canvas.FolderSelected(); }, [&]() -> maxon::Bool
		{
			const maxon::Int folder = findFolder();
			maxon::Int out = 0;
			for (const PanelWire& wire : graph.wires)
				out += folder != NOTOK && wire.from.node == folder ? 1 : 0;
			return folder != NOTOK && graph.nodes.GetCount() == count - 1 && out == 2;
		});
	const maxon::Int folder = findFolder();
	if (folder == NOTOK)
		return maxon::OK;
	check.Expect("its port has the kind of what is wired to it", graph.nodes[folder].rows.IsPopulated() && graph.nodes[folder].rows[0].socket == SOCKET::NUMBER);
	canvas.Frame();
	SavePicture(canvas, check.folder, "folder_outside"_s);
	RowRef any;
	any.node = folder;
	any.row = 0;
	check.ClickOn(PLACE::TITLE, any, 0, true);
	check.Expect("a double click goes into it", graph.folders.IsPopulated() && graph.nodes.GetCount() == 4 && check.IsWired("Mapping", "out.vector", "Noise Texture", "in.vector"), FormatString("@ nodes, folder \"@\"", graph.nodes.GetCount(), graph.folders));
	const RowRef end = check.Find("Folder Outputs", "");
	maxon::Int into = 0;
	for (const PanelWire& wire : graph.wires)
		into += end.node != NOTOK && wire.to.node == end.node ? 1 : 0;
	check.Expect("its outputs show as a node with their wires", into >= 1, FormatString("@", into));
	canvas.Frame();
	DrawNow(canvas);
	SavePicture(canvas, check.folder, "folder_inside"_s);
	check.Edit("a value changes inside", [&]() { canvas.SetAnswer("7"_s); check.ClickOn(PLACE::ROW, check.Find("Noise Texture", "in.scale"), 0, true); canvas.SetAnswer(maxon::String()); },
		[&]() -> maxon::Bool { return graph.GetRow(check.Find("Noise Texture", "in.scale")).number == 7.0; });
	check.Edit("a node moves inside", [&]() { check.Travel(LEFT, { PLACE::TITLE, check.Find("Mapping", "out.vector") }, Way({ { PLACE::TITLE, check.Find("Mapping", "out.vector"), 0, 40, 40 } })); }, []() -> maxon::Bool { return true; });
	Add(source, canvas, "invert", 0.0, 0.0) iferr_return;
	check.Expect("a node added inside is inside", graph.nodes.GetCount() == 5 && graph.folders.IsPopulated());
	check.Edit("a wire inside", [&]() { check.Travel(RIGHT, { PLACE::ROW, check.Find("Noise Texture", "out.color") }, Way({ { PLACE::ROW, check.Find("Invert Color", "in.color") } })); },
		[&]() -> maxon::Bool { return check.IsWired("Noise Texture", "out.color", "Invert Color", "in.color"); });
	check.Step(doc, true);
	check.Step(doc, true);
	const WidgetRect name = canvas.GetCrumb(0);
	check.Click((name.x1 + name.x2) / 2, (name.y1 + name.y2) / 2);
	check.Expect("a click on the name leaves it", graph.folders.IsEmpty() && graph.nodes.GetCount() == count - 1);
	RowRef again;
	again.node = findFolder();
	again.row = 0;
	check.ClickOn(PLACE::TITLE, again);
	check.Edit("Dissolve Folder brings the nodes back", [&]() { canvas.DissolveSelected(); }, [&]() -> maxon::Bool
		{ return graph.nodes.GetCount() == count && graph.wires.GetCount() == wires && check.IsWired("Noise Texture", "out.fac", "Principled BSDF", "in.roughness"); });

	// Math goes between the noise and Metallic first.
	check.Travel(RIGHT, { PLACE::ROW, check.Find("Noise Texture", "out.fac") }, Way({ { PLACE::ROW, check.Find("Math", "in.value") } }));
	check.Travel(RIGHT, { PLACE::ROW, check.Find("Math", "out.value") }, Way({ { PLACE::ROW, check.Find("Principled BSDF", "in.metallic") } }));
	check.ClickOn(PLACE::TITLE, check.Find("Math", "out.value"));
	check.Edit("Delete removes the node and closes its line", [&]() { check.Key(cinema::KEY_DELETE); }, [&]() -> maxon::Bool
		{ return graph.nodes.GetCount() == count - 1 && check.IsWired("Noise Texture", "out.fac", "Principled BSDF", "in.metallic"); });
	check.ClickOn(PLACE::TITLE, check.Find("Separate XYZ", "out.x"));
	check.Edit("Backspace does too", [&]() { check.Key(cinema::KEY_BACKSPACE); }, [&]() -> maxon::Bool { return graph.nodes.GetCount() == count - 2; });

	// An object and a tag.
	cinema::BaseObject* const cube = cinema::BaseObject::Alloc(Ocube);
	cinema::AutoAlloc<cinema::AtomArray> things;
	if (!cube || !things)
		return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
	cube->SetName("Dropped Cube"_s);
	doc->InsertObject(cube, nullptr, nullptr);
	things->Append(cube);
	things->Append(cube->MakeTag(Tphong));
	check.Edit("a dropped object makes a Texture Coordinate node that names it", [&]() { canvas.DropThings(*things, 100, 100); }, [&]() -> maxon::Bool
		{
			const RowRef object = check.Find("Texture Coordinate", "prop.object");
			return object.IsValid() && graph.GetRow(object).text == "Dropped Cube"_s && graph.nodes.GetCount() == count - 1;
		});
	SavePicture(canvas, check.folder, "dropped_object"_s);

	// Two pictures and a file that is none; the plugin's own files are always there.
	const cinema::Filename icons = cinema::GeGetPluginResourcePath() + cinema::Filename("icons"_s);
	maxon::BaseArray<maxon::Url> files;
	for (const cinema::Filename& file : { icons + cinema::Filename("cyclesrender.png"_s), icons + cinema::Filename("environment_object.png"_s), cinema::GeGetPluginResourcePath() + cinema::Filename("c4d_symbols.h"_s) })
	{
		files.Append(cinema::MaxonConvert(file, cinema::MAXONCONVERTMODE::NONE)) iferr_return;
	}
	const maxon::Int nodes = graph.nodes.GetCount();
	check.Edit("dropped pictures make Image Texture nodes, another file none", [&]() { canvas.DropFiles(files, 200, 100); }, [&]() -> maxon::Bool
		{
			const RowRef file = check.Find("Image Texture", "prop.image_file");
			return graph.nodes.GetCount() == nodes + 2 && canvas.GetSelectedNodes().GetCount() == 2 && file.IsValid() && (graph.GetRow(file).text == "cyclesrender.png"_s || graph.GetRow(file).text == "environment_object.png"_s);
		});
	check.Edit("and one can be wired at once", [&]()
		{
			check.Travel(RIGHT, { PLACE::ROW, check.Find("Image Texture", "out.color") }, Way({ { PLACE::ROW, check.Find("Principled BSDF", "in.base_color") } }));
		}, [&]() -> maxon::Bool { return check.IsWired("Image Texture", "out.color", "Principled BSDF", "in.base_color"); });
	const maxon::String before = check.GetFingerprint();
	files.Resize(3) iferr_return;
	files.Erase(0, 2) iferr_return;
	canvas.DropFiles(files, 200, 100);
	check.Expect("a file that is no picture alone changes nothing", check.GetFingerprint() == before);
	SavePicture(canvas, check.folder, "dropped_pictures"_s);
	return maxon::OK;
}

// Sizes, sections and the solo after the document was saved and opened again.
static maxon::Result<void> CheckSaving(GestureCheck& check)
{
	iferr_scope;
	GraphCanvas& canvas = check.canvas;
	const PanelGraph& graph = canvas.GetGraph();
	const RowRef shader = check.Find("Principled BSDF", "in.metallic");
	const RowRef noise = check.Find("Noise Texture", "out.fac");
	// The first section of the shader, by its title.
	const UnitRect section = canvas.GetSection(shader.node, 1);
	check.Edit("a section opens", [&]() { check.Click(cinema::Int32(section.x1 + 40.0), cinema::Int32((section.y1 + section.y2) * 0.5)); }, [&]() -> maxon::Bool { return graph.nodes[check.Find("Principled BSDF", "in.metallic").node].sections[1].open; });
	check.ClickOn(PLACE::TITLE, noise);
	cinema::Int32 x = 0;
	cinema::Int32 y = 0;
	check.Place(PLACE::TITLE, noise, x, y);
	x += cinema::Int32(NODE_WIDTH * canvas.GetZoom() * 0.5 - 1.5);
	check.Drag(LEFT, x, y, x + 50, y);
	check.Expect("the width to be saved is set", graph.nodes[noise.node].width > NODE_WIDTH + 5.0);
	check.ClickOn(PLACE::SIZE, noise);
	check.ClickOn(PLACE::SOLO, noise);
	check.Expect("the size and the solo to be saved are set", SizeOf(check, noise) == NODESIZE::WIRED && graph.nodes[noise.node].solo);
	const maxon::String before = check.GetFingerprint();
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	const cinema::Filename file((check.folder + "/checks.c4d"_s));
	if (!cinema::SaveDocument(doc, file, cinema::SAVEDOCUMENTFLAGS::DONTADDTORECENTLIST, FORMAT_C4DEXPORT))
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, "the document could not be saved"_s);
	cinema::BaseDocument* loaded = cinema::LoadDocument(file, cinema::SCENEFILTER::OBJECTS | cinema::SCENEFILTER::MATERIALS, nullptr);
	if (!loaded)
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, "the document could not be loaded"_s);
	cinema::InsertBaseDocument(loaded);
	cinema::SetActiveDocument(loaded);
	cinema::BaseMaterial* const material = loaded->SearchMaterial("Checks"_s);
	MaterialGraph* const source = NewObj(MaterialGraph, material) iferr_return;
	canvas.SetSource(source, maxon::String());
	const maxon::String after = check.GetFingerprint();
	check.Expect("sizes, widths, sections, solo and places are saved with the material", after == before, after == before ? maxon::String() : after);
	canvas.SetSource(nullptr, maxon::String());
	cinema::SetActiveDocument(doc);
	cinema::KillDocument(loaded);
	return maxon::OK;
}

maxon::Result<void> CheckCommands(GestureCheck& check, const maxon::Delegate<void()>& follow)
{
	iferr_scope;
	MaterialGraph* const source = MakeMaterial(check, "Checks"_s) iferr_return;
	SavePicture(check.canvas, check.folder, "checks_start"_s);
	CheckNodes(check) iferr_return;
	CheckMoves(check) iferr_return;
	CheckWires(check) iferr_return;
	CheckTyping(check) iferr_return;
	CheckFolders(check, source) iferr_return;
	CheckSaving(check) iferr_return;

	// The button on the material: its command makes the material the active one, which the panel then shows.
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	cinema::BaseMaterial* const material = doc->SearchMaterial("Checks"_s);
	cinema::BaseMaterial* const other = doc->SearchMaterial("Material Name"_s);
	if (other)
		doc->SetActiveMaterial(other);
	follow();
	const maxon::String shown = check.canvas.GetGraph().name;
	const maxon::nodes::NodesGraphModelRef model = static_cast<cinema::NodeMaterial*>(material)->GetGraph(maxon::Id(CYCLES_NODESPACE_ID)) iferr_return;
	const maxon::Bool pressed = PressOpenButton(model) iferr_return;
	follow();
	check.Expect("the button on a material shows it in the panel", pressed && shown != "Checks"_s && check.canvas.GetGraph().name == "Checks"_s, FormatString("@ to @", shown, check.canvas.GetGraph().name));
	check.canvas.SetMinimap(true);
	return maxon::OK;
}

} // namespace cyclesrender
