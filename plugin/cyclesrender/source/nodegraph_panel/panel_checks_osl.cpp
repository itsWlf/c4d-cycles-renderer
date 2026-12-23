// SPDX-License-Identifier: Apache-2.0
// The checks of the node graph panel that are about the OSL Script node, whose rows come from its script (panel_checks.h). "Read Script"
// starts a Blender each time.

#include "c4d.h"
#include "c4d_basematerial.h"

#include "../nodespace/cycles_nodes.h"
#include "../nodespace/osl_script.h"
#include "../sdk_compat.h"
#include "material_graph.h"
#include "panel_checks.h"

namespace cyclesrender
{

using PLACE = GraphCanvas::PLACE;

// One parameter of each kind a node shows.
static const maxon::Char* const SCRIPT =
	"// A test pattern\n"
	"shader pattern(float Scale = 8.0 [[ float min = 0.0, float max = 20.0 ]], int Steps = 3, int Flip = 0 [[ string widget = \"boolean\" ]],\n"
	"  int Mode = 1 [[ string widget = \"mapper\", string options = \"Hard:0|Soft:1\" ]], color First = color(0.8, 0.1, 0.05), vector Move = vector(1, 2, 3),\n"
	"  string Name = \"abc\", string File = \"\" [[ string widget = \"filename\" ]], output color Color = 0, output float Mask = 0)\n"
	"{ Mask = mod(floor(u * Scale), 2) + Flip * Steps * Mode * 0.1; Color = First * Mask + Move * 0.001; }\n";

// The Script node of the active material.
static maxon::Result<maxon::GraphNode> FindScript(maxon::nodes::NodesGraphModelRef& model)
{
	iferr_scope;
	cinema::BaseMaterial* const material = cinema::GetActiveDocument()->GetActiveMaterial();
	if (!HasCyclesGraph(material))
		return maxon::IllegalStateError(MAXON_SOURCE_LOCATION);
	model = static_cast<cinema::NodeMaterial*>(material)->GetGraph(maxon::Id(CYCLES_NODESPACE_ID)) iferr_return;
	maxon::GraphNode found;
	model.GetViewRoot().GetInnerNodes(maxon::NODE_KIND::NODE, false, [&found](const maxon::GraphNode& node) -> maxon::Result<maxon::Bool>
		{
			iferr_scope;
			const OslInterface* const script = GetOslInterfaceOf(node) iferr_return;
			if (script)
				found = node;
			return script == nullptr;
		}) iferr_return;
	if (!found.IsValid())
		return maxon::IllegalStateError(MAXON_SOURCE_LOCATION, "there is no OSL Script node"_s);
	return found;
}

// Writes the code as the Attribute Manager does: the panel is not told, it has to see it.
static maxon::Result<void> WriteCode(GestureCheck& check, const maxon::String& code)
{
	iferr_scope;
	cinema::StopAllThreads();
	maxon::nodes::NodesGraphModelRef model;
	const maxon::GraphNode node = FindScript(model) iferr_return;
	maxon::GraphTransaction transaction = model.BeginTransaction() iferr_return;
	const maxon::GraphNode inputs = node.GetInputs() iferr_return;
	const maxon::GraphNode port = inputs.FindChild(maxon::Id(OSL_PORT_CODE)) iferr_return;
	port.SetPortValue(code) iferr_return;
	transaction.Commit() iferr_return;
	check.canvas.Refresh(false);
	return maxon::OK;
}

maxon::Result<void> CheckOslScript(GestureCheck& check)
{
	iferr_scope;
	GraphCanvas& canvas = check.canvas;
	const PanelGraph& graph = canvas.GetGraph();
	MaterialGraph* const source = MakeMaterial(check, "OSL"_s) iferr_return;
	const RowRef shader = check.Find("Principled BSDF", "in.base_color");
	NodeKeys made;
	source->AddNode(graph, maxon::String(CYCLES_OSL_NODE_ID), graph.nodes[shader.node].x - 420.0, graph.nodes[shader.node].y, RowRef(), maxon::BaseArray<PanelWire>(), made) iferr_return;
	canvas.Refresh(true);
	if (made.IsEmpty() || graph.FindNode(made[0]) == NOTOK)
	{
		check.Expect("an OSL Script node can be added", false);
		return maxon::OK;
	}
	const maxon::String key = made[0];
	// By key: its title is the shader's name.
	const struct
	{
		const PanelGraph& graph;
		const maxon::String& key;
		RowRef Row(const maxon::Char* id) const
		{
			RowRef ref;
			ref.node = graph.FindNode(key);
			for (maxon::Int row = 0; ref.node != NOTOK && row < graph.nodes[ref.node].rows.GetCount(); ++row)
			{
				if (graph.nodes[ref.node].rows[row].id == maxon::String(id))
					ref.row = row;
			}
			return ref;
		}
		maxon::Bool Has(const maxon::Char* id) const { return Row(id).IsValid(); }
		const PanelRow& Get(const maxon::Char* id) const { static const PanelRow none; const RowRef ref = Row(id); return ref.IsValid() ? graph.GetRow(ref) : none; }
		maxon::Bool IsWired(const maxon::Char* id) const { return Get(id).wired; }
	} now = { graph, key };
	check.Expect("an OSL Script node without a script has its settings and the button", now.Has(OSL_PORT_MODE) && now.Has(OSL_PORT_CODE) && !now.Has(OSL_PORT_FILE) && !now.Has(OSL_PORT_INTERFACE) &&
		now.Get(CYCLES_COMMAND_OSL_READ).control == CONTROL::BUTTON && graph.nodes[graph.FindNode(key)].rows.GetCount() == 3);
	const maxon::String script(SCRIPT);
	WriteCode(check, script) iferr_return;
	check.Expect("code written elsewhere shows by its first line, not to be typed here", now.Get(OSL_PORT_CODE).text.StartsWith("shader pattern("_s) && now.Get(OSL_PORT_CODE).shownOnly, now.Get(OSL_PORT_CODE).text);
	auto press = [&]() { check.ClickOn(PLACE::CONTROL, now.Row(CYCLES_COMMAND_OSL_READ)); };
	check.Edit("Read Script gives the node the script's rows", press, [&now]() -> maxon::Bool
		{
			return now.Get("in.Scale").number == 8.0 && now.Get("in.Scale").slider && now.Get("in.Scale").high == 20.0 && now.Get("in.Steps").whole && now.Get("in.Steps").number == 3.0 &&
				now.Get("in.Flip").control == CONTROL::SWITCH && now.Get("in.Mode").control == CONTROL::OPTION && now.Get("in.Mode").text == "1"_s && now.Get("in.First").control == CONTROL::COLOR &&
				now.Get("in.Move").vector == maxon::Vector(1.0, 2.0, 3.0) && now.Get("in.Name").text == "abc"_s && now.Get("in.File").shownOnly && now.Has("out.Color") && now.Has("out.Mask");
		});
	if (!now.Has("in.Scale"))
		return maxon::OK;
	canvas.Frame();
	SavePicture(canvas, check.folder, "osl_script"_s);

	auto type = [&](const maxon::Char* row, const maxon::Char* text)
	{
		canvas.SetAnswer(maxon::String(text));
		check.ClickOn(PLACE::ROW, now.Row(row), 0, true);
		canvas.SetAnswer(maxon::String());
	};
	auto drag = [&](const RowRef& from, const RowRef& to)
	{
		cinema::Int32 x = 0;
		cinema::Int32 y = 0;
		cinema::Int32 toX = 0;
		cinema::Int32 toY = 0;
		check.Place(PLACE::ROW, from, x, y);
		check.Place(PLACE::ROW, to, toX, toY);
		check.Drag(cinema::BFM_INPUT_MOUSERIGHT, x, y, toX, toY);
	};
	check.Edit("a number of a script", [&type]() { type("in.Scale", "4"); }, [&now]() -> maxon::Bool { return now.Get("in.Scale").number == 4.0; });
	check.Edit("a text", [&type]() { type("in.Name", "other"); }, [&now]() -> maxon::Bool { return now.Get("in.Name").text == "other"_s; });
	check.Edit("a checkbox", [&]() { check.ClickOn(PLACE::CONTROL, now.Row("in.Flip")); }, [&now]() -> maxon::Bool { return now.Get("in.Flip").number == 1.0; });
	check.Edit("a menu of numbers", [&]()
		{
			canvas.SetAnswer("Hard"_s);
			check.ClickOn(PLACE::CONTROL, now.Row("in.Mode"));
			canvas.SetAnswer(maxon::String());
		}, [&now]() -> maxon::Bool { return now.Get("in.Mode").text == "0"_s; });
	check.Edit("a wire out of a script", [&]() { drag(now.Row("out.Color"), check.Find("Principled BSDF", "in.base_color")); }, [&]() -> maxon::Bool
		{ return now.IsWired("out.Color") && graph.GetRow(check.Find("Principled BSDF", "in.base_color")).wired; });
	check.Edit("and one into it", [&]() { drag(check.Find("Math", "out.value"), now.Row("in.Steps")); }, [&now]() -> maxon::Bool { return now.IsWired("in.Steps"); });

	// The script changes under the panel, with a row selected that will be gone.
	check.ClickOn(PLACE::ROW, now.Row("in.First"));
	maxon::String changed = script;
	changed.Replace("Steps"_s, "Count"_s) iferr_return;
	changed.Replace("color First = color(0.8, 0.1, 0.05), "_s, ""_s) iferr_return;
	changed.Replace("First * "_s, ""_s) iferr_return;
	WriteCode(check, changed) iferr_return;
	check.Expect("other code alone changes no socket", now.Has("in.Steps") && now.Has("in.First"));
	check.Edit("Read Script of a changed script: rows come and go, the others keep values and wires", press, [&now]() -> maxon::Bool
		{ return !now.Has("in.Steps") && !now.Has("in.First") && now.Has("in.Count") && !now.IsWired("in.Count") && now.Get("in.Scale").number == 4.0 && now.Get("in.Name").text == "other"_s && now.IsWired("out.Color"); });
	check.Edit("a value after that", [&type]() { type("in.Count", "9"); }, [&now]() -> maxon::Bool { return now.Get("in.Count").number == 9.0; });
	check.Edit("a copy has the script's rows too", [&]()
		{
			check.ClickOn(PLACE::TITLE, now.Row("in.Scale"));
			canvas.DuplicateSelected();
		}, [&]() -> maxon::Bool
		{
			const maxon::BaseArray<maxon::Int>& chosen = canvas.GetSelectedNodes();
			return chosen.GetCount() == 1 && graph.nodes[chosen[0]].key != key && graph.nodes[chosen[0]].rows.GetCount() == graph.nodes[graph.FindNode(key)].rows.GetCount();
		});

	// One that does not compile: nothing changes, and there is no empty step to undo.
	check.Step(cinema::GetActiveDocument(), true);
	WriteCode(check, "shader bad(output color c = 0) { c = nothere(1); }"_s) iferr_return;
	const maxon::String before = check.GetFingerprint();
	press();
	check.Expect("a script that does not compile changes nothing", check.GetFingerprint() == before);

	// An input of another type now, which may still hold the old one's value: the graph can be read.
	maxon::String retyped = changed;
	retyped.Replace("float Scale = 8.0 [[ float min = 0.0, float max = 20.0 ]]"_s, "color Scale = color(3, 2, 1)"_s) iferr_return;
	retyped.Replace("u * Scale"_s, "u * Scale[0]"_s) iferr_return;
	WriteCode(check, retyped) iferr_return;
	check.Edit("a parameter of another type", press, [&]() -> maxon::Bool { return now.Get("in.Scale").control == CONTROL::COLOR && graph.nodes.GetCount() > 5; });
	return maxon::OK;
}

} // namespace cyclesrender
