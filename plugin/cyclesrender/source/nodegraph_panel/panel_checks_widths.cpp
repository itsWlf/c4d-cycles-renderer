// SPDX-License-Identifier: Apache-2.0
// The checks of the node graph panel that are about the width of nodes (panel_checks.h): dragged at both edges, how the rows follow, what
// keeps the width.

#include "c4d.h"

#include "../sdk_compat.h"
#include "material_graph.h"
#include "panel_checks.h"

namespace cyclesrender
{

using PLACE = GraphCanvas::PLACE;

static const cinema::Int32 LEFT = cinema::BFM_INPUT_MOUSELEFT;
static const maxon::Char* const SHADER = "Principled BSDF";
static const maxon::Char* const OUTPUT = "Material Output";
static const maxon::Char* const NOISE = "Noise Texture";

// Where the left (@p edge -1) or the right edge of the node of @p ref is, one pixel inside, at the height of @p place.
static void FindEdge(const GestureCheck& check, const RowRef& ref, maxon::Int edge, PLACE place, cinema::Int32& x, cinema::Int32& y)
{
	check.Place(place, ref, x, y);
	x += cinema::Int32(maxon::Float(edge) * (check.canvas.GetGraph().nodes[ref.node].width * check.canvas.GetZoom() * 0.5 - 1.5));
}

static void DragEdge(GestureCheck& check, const RowRef& ref, maxon::Int edge, PLACE place, cinema::Int32 way, maxon::Bool escape = false)
{
	cinema::Int32 x = 0;
	cinema::Int32 y = 0;
	FindEdge(check, ref, edge, place, x, y);
	check.Drag(LEFT, x, y, x + way, y, 0, escape);
}

// What of the rows of @p node does not fit into it as it is now; empty: all of them do.
static maxon::Result<maxon::String> FindMisfit(const PanelNode& node)
{
	iferr_scope;
	// Two digits, a point and their margins.
	static const maxon::Float NARROWEST_NUMBER = 26.0;
	NodeLayout layout;
	LayoutNode(node, layout) iferr_return;
	const UnitRect box = GetNodeRect(node, layout);
	auto inside = [&box](const UnitRect& part) { return part.x1 >= box.x1 && part.x2 <= box.x2 && part.x1 < part.x2; };
	for (maxon::Int row = 0; row < node.rows.GetCount(); ++row)
	{
		if (!layout.shown[row])
			continue;
		const PanelRow& entry = node.rows[row];
		const UnitRect whole = GetRowRect(node, layout, row);
		if (whole.x1 != box.x1 || whole.x2 != box.x2)
			return FormatString("the box of @", entry.label);
		if (entry.control == CONTROL::VECTOR)
		{
			UnitRect last;
			for (maxon::Int i = 0; i < 3; ++i)
			{
				const UnitRect part = GetComponentRect(node, layout, row, i);
				if (!inside(part) || part.x2 - part.x1 < NARROWEST_NUMBER || (i && maxon::Abs(part.x1 - last.x2) > 0.01))
					return FormatString("the numbers of @", entry.label);
				last = part;
			}
		}
		else if (entry.control == CONTROL::OPTION || entry.control == CONTROL::SWITCH || entry.control == CONTROL::COLOR || entry.control == CONTROL::BUTTON)
		{
			if (!inside(GetControlRect(node, layout, row)))
				return FormatString("the control of @", entry.label);
		}
	}
	return maxon::String();
}

maxon::Result<void> CheckWidths(GestureCheck& check)
{
	iferr_scope;
	GraphCanvas& canvas = check.canvas;
	const PanelGraph& graph = canvas.GetGraph();
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	MakeMaterial(check, "Widths"_s) iferr_return;
	const maxon::Float zoom = canvas.GetZoom();
	auto noise = [&check]() { return check.Find(NOISE, "out.fac"); };
	auto shader = [&check]() { return check.Find(SHADER, "in.metallic"); };
	auto output = [&check]() { return check.Find(OUTPUT, "in.surface"); };
	auto widthOf = [&graph](const RowRef& ref) { return graph.nodes[ref.node].width; };
	auto leftOf = [&graph](const RowRef& ref) { return graph.nodes[ref.node].x; };
	auto isNear = [](maxon::Float a, maxon::Float b) -> maxon::Bool { return maxon::Abs(a - b) < 1.5; };

	// (A delegate holds a few captures only.)
	auto edit = [&check](const maxon::Char* name, const auto& gesture, const auto& verify)
	{
		check.Edit(name, [&gesture]() { gesture(); }, [&verify]() -> maxon::Bool { return verify(); });
	};

	// The edges, and that a wire's end goes with them.
	const maxon::Float left = leftOf(noise());
	edit("a node is dragged wider at its right edge", [&]() { DragEdge(check, noise(), 1, PLACE::TITLE, 60); }, [&]() -> maxon::Bool
		{ return isNear(widthOf(noise()), NODE_WIDTH + 60.0 / zoom) && leftOf(noise()) == left; });
	NodeLayout layout;
	LayoutNode(graph.nodes[noise().node], layout) iferr_return;
	check.Expect("its wire starts at the new edge", isNear(GetSocketPoint(graph.nodes[noise().node], layout, noise().row).x, left + widthOf(noise())));
	const maxon::Float right = leftOf(noise()) + widthOf(noise());
	edit("and at its left edge, the right one staying", [&]() { DragEdge(check, noise(), -1, PLACE::TITLE, -30); }, [&]() -> maxon::Bool
		{ return leftOf(noise()) < left - 5.0 && isNear(leftOf(noise()) + widthOf(noise()), right); });
	edit("the right edge of an input takes hold too", [&]() { DragEdge(check, shader(), 1, PLACE::ROW, 50); }, [&]() -> maxon::Bool { return isNear(widthOf(shader()), NODE_WIDTH + 50.0 / zoom); });
	edit("and the left one of an output", [&]() { DragEdge(check, noise(), -1, PLACE::ROW, 20); }, [&]() -> maxon::Bool { return isNear(leftOf(noise()) + widthOf(noise()), right); });
	edit("the Material Output", [&]() { DragEdge(check, output(), 1, PLACE::ROW, 40); }, [&]() -> maxon::Bool { return isNear(widthOf(output()), NODE_WIDTH + 40.0 / zoom); });

	// A tab stays a wire's.
	const maxon::Float before = widthOf(noise());
	edit("a wire pulled at the tab of a resized node", [&]()
		{
			const GestureCheck::Stop target = { PLACE::ROW, shader() };
			maxon::BaseArray<GestureCheck::Stop> way;
			way.Append(target) iferr_ignore("The check then fails.");
			check.Travel(LEFT, { PLACE::TAB, noise(), 0, -2, 0 }, way);
		}, [&]() -> maxon::Bool { return check.IsWired(NOISE, "out.fac", SHADER, "in.metallic") && widthOf(noise()) == before; });

	const maxon::String untouched = check.GetFingerprint();
	DragEdge(check, noise(), 1, PLACE::TITLE, 80, true);
	check.Expect("Escape puts the width back", check.GetFingerprint() == untouched);
	cinema::Int32 x = 0;
	cinema::Int32 y = 0;
	FindEdge(check, noise(), 1, PLACE::TITLE, x, y);
	check.Click(x, y);
	check.Expect("a click on the edge selects the node and changes nothing", check.GetFingerprint() == untouched && canvas.GetSelectedNodes().GetCount() == 1 && canvas.GetSelectedNodes()[0] == noise().node);

	// As far as it goes, and what the rows do then.
	for (const maxon::Bool wide : { false, true })
	{
		edit(wide ? "no wider than the widest" : "no narrower than the narrowest", [&]() { DragEdge(check, shader(), 1, PLACE::ROW, wide ? 3000 : -3000); }, [&]() -> maxon::Bool
			{ return widthOf(shader()) == (wide ? NODE_WIDEST : NODE_NARROWEST); });
		edit(wide ? "the widest Mapping" : "the narrowest Mapping", [&]() { DragEdge(check, check.Find("Mapping", "in.location"), 1, PLACE::ROW, wide ? 3000 : -3000); }, [&]() -> maxon::Bool
			{ return widthOf(check.Find("Mapping", "in.location")) == (wide ? NODE_WIDEST : NODE_NARROWEST); });
		maxon::String misfits;
		for (const PanelNode& node : graph.nodes)
		{
			const maxon::String misfit = FindMisfit(node) iferr_return;
			if (misfit.IsPopulated())
				misfits += node.title + ": "_s + misfit + "; "_s;
		}
		check.Expect(wide ? "every row fits into the widest" : "every row fits into the narrowest", misfits.IsEmpty(), misfits);
		SavePicture(canvas, check.folder, wide ? "width_widest"_s : "width_narrowest"_s);
	}

	edit("a double click on the edge brings the width of a new node back", [&]()
		{
			FindEdge(check, shader(), 1, PLACE::ROW, x, y);
			check.Click(x, y, 0, true);
		}, [&]() -> maxon::Bool { return widthOf(shader()) == NODE_WIDTH; });
	// (The other wide one too: which of two nodes that lie over each other a click takes is chance.)
	FindEdge(check, check.Find("Mapping", "in.location"), 1, PLACE::ROW, x, y);
	check.Click(x, y, 0, true);
	check.Expect("no node lies over another for the next checks", widthOf(check.Find("Mapping", "in.location")) == NODE_WIDTH);

	// Several, and one that is not among them.
	check.ClickOn(PLACE::TITLE, noise());
	check.ClickOn(PLACE::TITLE, output(), cinema::QSHIFT);
	const maxon::Float first = widthOf(noise());
	const maxon::Float second = widthOf(output());
	const maxon::Float third = widthOf(shader());
	edit("several selected nodes get wider by the same", [&]() { DragEdge(check, noise(), 1, PLACE::TITLE, 40); }, [&]() -> maxon::Bool
		{ return isNear(widthOf(noise()) - first, 40.0 / zoom) && isNear(widthOf(output()) - second, 40.0 / zoom) && widthOf(shader()) == third; });
	const maxon::Float kept = widthOf(noise());
	edit("a node beside the selection alone", [&]() { DragEdge(check, shader(), 1, PLACE::ROW, -60); }, [&]() -> maxon::Bool { return widthOf(shader()) < third && widthOf(noise()) == kept; });

	// What keeps it: a move, the size button, a copy, a folder and its own inputs and outputs.
	edit("a move leaves the width", [&]()
		{
			check.Place(PLACE::TITLE, noise(), x, y);
			check.Drag(LEFT, x, y, x + 20, y - 20);
		}, [&]() -> maxon::Bool { return widthOf(noise()) == kept; });
	check.ClickOn(PLACE::TITLE, noise());
	edit("so does the button for the size", [&]() { check.ClickOn(PLACE::SIZE, noise()); }, [&]() -> maxon::Bool { return widthOf(noise()) == kept && graph.nodes[noise().node].size == NODESIZE::WIRED; });
	check.Step(doc, true);
	const maxon::Int count = graph.nodes.GetCount();
	check.ClickOn(PLACE::TITLE, noise());
	edit("a copy has the width too", [&]() { canvas.DuplicateSelected(); }, [&]() -> maxon::Bool
		{ return graph.nodes.GetCount() == count + 1 && canvas.GetSelectedNodes().GetCount() == 1 && graph.nodes[canvas.GetSelectedNodes()[0]].width == kept; });
	check.Step(doc, true);
	check.ClickOn(PLACE::TITLE, noise());
	canvas.FolderSelected();
	maxon::Int folder = NOTOK;
	for (maxon::Int i = 0; i < graph.nodes.GetCount(); ++i)
		folder = graph.nodes[i].folder ? i : folder;
	if (folder == NOTOK)
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, "no folder was made"_s);
	canvas.Frame();
	const maxon::String key = graph.nodes[folder].key;
	auto at = [&graph](const maxon::String& name) { return graph.nodes[graph.FindNode(name)].width; };
	edit("a folder is resized", [&]() { DragEdge(check, { graph.FindNode(key), 0 }, 1, PLACE::TITLE, 45); }, [&]() -> maxon::Bool { return at(key) > NODE_WIDTH + 5.0; });
	check.ClickOn(PLACE::TITLE, { graph.FindNode(key), 0 });
	check.ClickOn(PLACE::ENTER, { graph.FindNode(key), 0 });
	check.Expect("in the folder the node has its width", graph.folders.GetCount() == 1 && noise().IsValid() && widthOf(noise()) == kept);
	if (graph.folders.GetCount() != 1)
		return maxon::OK;
	canvas.Frame();
	edit("the folder's own inputs are resized", [&]() { DragEdge(check, { check.Find("Folder Inputs", "").node, 0 }, -1, PLACE::TITLE, -40); }, [&]() -> maxon::Bool
		{ return graph.nodes[check.Find("Folder Inputs", "").node].width > NODE_WIDTH + 5.0 && graph.nodes[check.Find("Folder Outputs", "").node].width == NODE_WIDTH; });
	SavePicture(canvas, check.folder, "width_in_folder"_s);
	return maxon::OK;
}

} // namespace cyclesrender
