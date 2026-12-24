// SPDX-License-Identifier: Apache-2.0
// The first checks of the node graph panel's gestures (panel_checks.h), and what all checks use. The others are in panel_checks_commands.cpp.

#include "c4d.h"
#include "c4d_basematerial.h"
#include "maxon/nodesgraph.h"

#include "../nodespace/cycles_nodes.h"
#include "material_graph.h"
#include "panel_checks.h"

namespace cyclesrender
{

void GestureCheck::Expect(const maxon::Char* name, maxon::Bool good, const maxon::String& detail)
{
	json.BeginObject();
	json.String("check", maxon::String(name));
	json.Bool("good", good);
	if (detail.IsPopulated())
		json.String("detail", detail);
	json.EndObject();
}

RowRef GestureCheck::Find(const maxon::Char* title, const maxon::Char* id) const
{
	const PanelGraph& graph = canvas.GetGraph();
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

maxon::Bool GestureCheck::IsWired(const maxon::Char* from, const maxon::Char* output, const maxon::Char* to, const maxon::Char* input) const
{
	const PanelGraph& graph = canvas.GetGraph();
	const RowRef target = Find(to, input);
	const maxon::Int wire = target.IsValid() ? graph.FindWireTo(target) : NOTOK;
	return wire != NOTOK && graph.wires[wire].from == Find(from, output);
}

void GestureCheck::Drag(cinema::Int32 channel, cinema::Int32 x, cinema::Int32 y, cinema::Int32 toX, cinema::Int32 toY, cinema::Int32 qualifier, maxon::Bool escape)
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
	canvas.Play(press, steps, escape);
}

void GestureCheck::Travel(cinema::Int32 channel, const Stop& from, const maxon::BaseArray<Stop>& way, maxon::Bool escape)
{
	CanvasPress press;
	press.channel = channel;
	press.qualifier = from.qualifier;
	Place(from.place, from.row, press.x, press.y);
	press.x += from.dx;
	press.y += from.dy;
	maxon::BaseArray<DragStep> steps;
	cinema::Int32 x = press.x;
	cinema::Int32 y = press.y;
	for (const Stop& stop : way)
	{
		cinema::Int32 toX = 0;
		cinema::Int32 toY = 0;
		Place(stop.place, stop.row, toX, toY);
		toX += stop.dx;
		toY += stop.dy;
		for (cinema::Int32 i = 1; i <= 8; ++i)
		{
			DragStep step;
			step.x = x + (toX - x) * i / 8;
			step.y = y + (toY - y) * i / 8;
			step.qualifier = stop.qualifier;
			step.moved = true;
			steps.Append(step) iferr_ignore("A check with a shorter drag then fails.");
		}
		x = toX;
		y = toY;
	}
	canvas.Play(press, steps, escape);
}

void GestureCheck::Click(cinema::Int32 x, cinema::Int32 y, cinema::Int32 qualifier, maxon::Bool twice)
{
	CanvasPress press;
	press.x = x;
	press.y = y;
	press.qualifier = qualifier;
	press.twice = twice;
	canvas.Play(press, maxon::BaseArray<DragStep>(), false);
}

void GestureCheck::ClickOn(GraphCanvas::PLACE place, const RowRef& ref, cinema::Int32 qualifier, maxon::Bool twice)
{
	cinema::Int32 x = 0;
	cinema::Int32 y = 0;
	Place(place, ref, x, y);
	Click(x, y, qualifier, twice);
}

void GestureCheck::Key(cinema::Int32 key)
{
	cinema::BaseContainer msg;
	msg.SetInt32(cinema::BFM_INPUT_DEVICE, cinema::BFM_INPUT_KEYBOARD);
	msg.SetInt32(cinema::BFM_INPUT_CHANNEL, key);
	canvas.InputEvent(msg);
}

void GestureCheck::Step(cinema::BaseDocument* doc, maxon::Bool undo)
{
	cinema::StopAllThreads();
	if (undo)
		doc->DoUndo();
	else
		doc->DoRedo();
	canvas.Refresh(true);
}

maxon::String GestureCheck::GetFingerprint() const
{
	const PanelGraph& graph = canvas.GetGraph();
	// By key: the order of the nodes may change.
	maxon::BaseArray<maxon::String> lines;
	auto add = [&lines](maxon::String&& line)
	{
		maxon::Int at = lines.GetCount();
		while (at > 0 && lines[at - 1].Compare(line) == maxon::COMPARERESULT::GREATER)
			--at;
		lines.Insert(at, std::move(line)) iferr_ignore("The check then fails.");
	};
	for (const PanelNode& node : graph.nodes)
	{
		maxon::String line = FormatString("@ \"@\" @ @ wide @ size @ solo @", node.key, node.title, node.x, node.y, node.width, maxon::Int(node.size), node.solo);
		for (const PanelSection& section : node.sections)
			line += section.open ? " +"_s : " -"_s;
		for (const PanelRow& row : node.rows)
			line += FormatString(" @=@,@,@", row.id, row.number, row.text, row.vector);
		add(std::move(line));
	}
	for (const PanelWire& wire : graph.wires)
		add(FormatString("wire @ @ > @ @", graph.nodes[wire.from.node].key, graph.GetRow(wire.from).id, graph.nodes[wire.to.node].key, graph.GetRow(wire.to).id));
	maxon::String all;
	for (const maxon::String& line : lines)
		all += line + "\n"_s;
	return all;
}

void GestureCheck::Edit(const maxon::Char* name, const maxon::Delegate<void()>& gesture, const maxon::Delegate<maxon::Bool()>& verify)
{
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	const maxon::String before = GetFingerprint();
	gesture();
	const maxon::String after = GetFingerprint();
	const maxon::Bool good = verify();
	Expect(name, good && before != after, good ? maxon::String() : after);
	Step(doc, true);
	const maxon::Bool undone = GetFingerprint() == before;
	Step(doc, false);
	const maxon::Bool redone = GetFingerprint() == after;
	const maxon::String title = maxon::String(name) + ": one undo, one redo"_s;
	json.BeginObject();
	json.String("check", title);
	json.Bool("good", undone && redone);
	json.String("detail", undone && redone ? maxon::String() : FormatString("undo @, redo @", undone, redone));
	json.EndObject();
}

maxon::Result<void> CheckGestures(GestureCheck& check, const maxon::Delegate<void()>& follow)
{
	iferr_scope;
	GraphCanvas& canvas = check.canvas;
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
	const PanelGraph& graph = canvas.GetGraph();
	check.Expect("the material's nodes are read", graph.nodes.GetCount() >= 2 && graph.wires.GetCount() >= 1, FormatString("@ nodes, @ wires", graph.nodes.GetCount(), graph.wires.GetCount()));

	// Two nodes more, left of the shader.
	RowRef roughness = check.Find("Principled BSDF", "in.roughness");
	if (!roughness.IsValid())
	{
		check.Expect("the default material has a Principled BSDF with a Roughness", false);
		return maxon::OK;
	}
	const maxon::Float shaderX = graph.nodes[roughness.node].x;
	const maxon::Float shaderY = graph.nodes[roughness.node].y;
	const maxon::BaseArray<PanelWire> none;
	NodeKeys made;
	source->AddNode(graph, "com.wolfnimations.cyclesrender.node.texnoise"_s, shaderX - 360.0, shaderY, RowRef(), none, made) iferr_return;
	canvas.Refresh(true);
	source->AddNode(graph, "com.wolfnimations.cyclesrender.node.attribute"_s, shaderX - 700.0, shaderY + 60.0, RowRef(), none, made) iferr_return;
	canvas.Refresh(true);
	canvas.Frame();
	SavePicture(canvas, check.folder, "material_start"_s);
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
	SavePicture(canvas, check.folder, "material_wired"_s);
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
	SavePicture(canvas, check.folder, "material_rewired"_s);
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
	SavePicture(canvas, check.folder, "material_selected"_s);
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
	source->AddNode(graph, "com.wolfnimations.cyclesrender.node.math"_s, shaderX - 300.0, shaderY + 520.0, roughness, none, made) iferr_return;
	canvas.Refresh(true);
	find();
	check.Expect("a new node is added with its wire", graph.nodes.GetCount() == nodes + 1 && graph.GetRow(roughness).wired);
	check.Step(doc, true);
	find();
	check.Expect("one undo takes both back", graph.nodes.GetCount() == nodes && !graph.GetRow(roughness).wired);

	// The graph changed by someone else, as Cinema 4D's Node Editor does: a group made of a node that is wired.
	source->AddNode(graph, "com.wolfnimations.cyclesrender.node.math"_s, shaderX - 300.0, shaderY + 520.0, roughness, none, made) iferr_return;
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
	canvas.SetPreview(source->GetMaterial()->GetPreview(0));
	canvas.Frame();
	SavePicture(canvas, check.folder, "material_group"_s);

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
	return maxon::OK;
}

} // namespace cyclesrender
