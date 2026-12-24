// SPDX-License-Identifier: Apache-2.0
// The checks of the node graph panel that are about folders from the inside, the active output and drop-downs, and how long a slider's
// steps take (panel_checks.h).

#include "c4d.h"
#include "c4d_basematerial.h"

#include "../ids.h"
#include "../ipr/ipr_controller.h"
#include "../ipr/ipr_dialog.h"
#include "../nodespace/cycles_nodes.h"
#include "../nodespace/picture_sequence.h"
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
static const maxon::Char* const INPUTS = "Folder Inputs";
static const maxon::Char* const OUTPUTS = "Folder Outputs";
static const maxon::Char* const ACTIVE = "prop.is_active_output";

// A row by what it is called: the ports of a folder have ids nobody knows beforehand.
static RowRef FindLabel(const GestureCheck& check, const maxon::Char* title, const maxon::Char* label)
{
	const PanelGraph& graph = check.canvas.GetGraph();
	RowRef found = check.Find(title, "");
	for (maxon::Int row = 0; found.node != NOTOK && row < graph.nodes[found.node].rows.GetCount(); ++row)
	{
		if (graph.nodes[found.node].rows[row].label == maxon::String(label))
			found.row = row;
	}
	return found;
}

static maxon::Int FindFolder(const GestureCheck& check)
{
	const PanelGraph& graph = check.canvas.GetGraph();
	for (maxon::Int i = 0; i < graph.nodes.GetCount(); ++i)
	{
		if (graph.nodes[i].folder)
			return i;
	}
	return NOTOK;
}

static maxon::Bool IsJoined(const GestureCheck& check, const RowRef& from, const RowRef& to)
{
	const PanelGraph& graph = check.canvas.GetGraph();
	const maxon::Int wire = from.IsValid() && to.IsValid() ? graph.FindWireTo(to) : NOTOK;
	return wire != NOTOK && graph.wires[wire].from == from;
}

static void DragTo(GestureCheck& check, const RowRef& from, const RowRef& to)
{
	cinema::Int32 x = 0;
	cinema::Int32 y = 0;
	cinema::Int32 toX = 0;
	cinema::Int32 toY = 0;
	check.Place(PLACE::ROW, from, x, y);
	check.Place(PLACE::ROW, to, toX, toY);
	check.Drag(RIGHT, x, y, toX, toY);
}

// A right click on @p row that chooses @p entry of the menu.
static void ChooseInMenu(GestureCheck& check, const RowRef& row, const maxon::Char* entry)
{
	CanvasPress press;
	press.channel = RIGHT;
	check.Place(PLACE::ROW, row, press.x, press.y);
	check.canvas.SetAnswer(maxon::String(entry));
	check.canvas.Play(press, maxon::BaseArray<DragStep>(), false);
	check.canvas.SetAnswer(maxon::String());
}

static void ClickCrumb(GestureCheck& check, maxon::Int index)
{
	const WidgetRect box = check.canvas.GetCrumb(index);
	check.Click((box.x1 + box.x2) / 2, (box.y1 + box.y2) / 2);
}

// The active output, and a drop-down's choice.
static maxon::Result<void> CheckOutputs(GestureCheck& check)
{
	iferr_scope;
	GraphCanvas& canvas = check.canvas;
	const PanelGraph& graph = canvas.GetGraph();
	MaterialGraph* const source = MakeMaterial(check, "Folders"_s) iferr_return;
	// The outputs' switches, in the order of the nodes.
	auto states = [&]() -> maxon::String
	{
		maxon::String said;
		for (const PanelNode& node : graph.nodes)
		{
			for (const PanelRow& row : node.rows)
			{
				if (node.title == maxon::String(OUTPUT) && row.id == maxon::String(ACTIVE))
					said += row.number != 0.0 ? "1"_s : "0"_s;
			}
		}
		return said;
	};
	check.Expect("a new material's output is the active one", states() == "1"_s, states());
	NodeKeys made;
	const maxon::String output(CYCLES_OUTPUT_NODE_ID);
	source->AddNode(graph, output, graph.nodes[check.Find(OUTPUT, "").node].x, graph.nodes[check.Find(OUTPUT, "").node].y + 500.0, RowRef(), maxon::BaseArray<PanelWire>(), made) iferr_return;
	canvas.Refresh(true);
	canvas.Frame();
	check.Expect("a second output is not", states() == "10"_s || states() == "01"_s, states());
	// The one that is off.
	RowRef off;
	for (maxon::Int node = 0; node < graph.nodes.GetCount(); ++node)
	{
		for (maxon::Int row = 0; row < graph.nodes[node].rows.GetCount(); ++row)
		{
			if (graph.nodes[node].rows[row].id == maxon::String(ACTIVE) && graph.nodes[node].rows[row].number == 0.0)
				off = { node, row };
		}
	}
	const maxon::String before = states();
	check.Edit("switching it on switches the other off", [&]() { check.ClickOn(PLACE::CONTROL, off); }, [&]() -> maxon::Bool { return states() != before && states().GetLength() == 2 && states() != "11"_s && states() != "00"_s; });
	check.Step(cinema::GetActiveDocument(), true);
	check.Step(cinema::GetActiveDocument(), true);
	canvas.Frame();
	check.ClickOn(PLACE::TITLE, check.Find(OUTPUT, ACTIVE));
	check.Key(cinema::KEY_DELETE);
	source->AddNode(graph, output, 400.0, 0.0, RowRef(), maxon::BaseArray<PanelWire>(), made) iferr_return;
	canvas.Refresh(true);
	check.Expect("the first output of a graph without one is active", states() == "1"_s, states());
	check.Step(cinema::GetActiveDocument(), true);
	check.Step(cinema::GetActiveDocument(), true);
	canvas.Frame();

	check.Edit("a drop-down's option", [&]()
		{
			canvas.SetAnswer("GGX"_s);
			check.ClickOn(PLACE::CONTROL, check.Find(SHADER, "prop.distribution"));
			canvas.SetAnswer(maxon::String());
		}, [&]() -> maxon::Bool { return graph.GetRow(check.Find(SHADER, "prop.distribution")).text == "GGX"_s; });
	check.Step(cinema::GetActiveDocument(), true);
	return maxon::OK;
}

// Each number of a vector by itself, and rows no wire goes to.
static void CheckComponents(GestureCheck& check)
{
	GraphCanvas& canvas = check.canvas;
	const PanelGraph& graph = canvas.GetGraph();
	auto location = [&check]() { return check.Find("Mapping", "in.location"); };
	auto drag = [&](maxon::Int component, cinema::Int32 way, maxon::Bool escape)
	{
		cinema::Int32 x = 0;
		cinema::Int32 y = 0;
		canvas.GetComponentPlace(location(), component, x, y);
		check.Drag(LEFT, x, y, x + way, y, 0, escape);
	};
	// Whether only @p component differs from @p before.
	auto alone = [&](const maxon::Vector& before, maxon::Int component) -> maxon::Bool
	{
		const maxon::Vector now = graph.GetRow(location()).vector;
		maxon::Bool good = now[component] != before[component];
		for (maxon::Int i = 0; i < 3; ++i)
			good = good && (i == component || now[i] == before[i]);
		return good;
	};
	static const maxon::Char* const NAMES[3] = { "X", "Y", "Z" };
	for (maxon::Int i = 0; i < 3; ++i)
	{
		const maxon::String name(NAMES[i]);
		maxon::Vector before = graph.GetRow(location()).vector;
		check.Edit("one number of a vector dragged, the others stay", [&]() { drag(i, 40, false); }, [&]() -> maxon::Bool { return alone(before, i); });
		before = graph.GetRow(location()).vector;
		check.Edit("one number of a vector typed, the others stay", [&]()
			{
				cinema::Int32 x = 0;
				cinema::Int32 y = 0;
				canvas.GetComponentPlace(location(), i, x, y);
				canvas.SetAnswer(FormatString("@.5", 1000 + i));
				check.Click(x, y, 0, true);
				canvas.SetAnswer(maxon::String());
			}, [&]() -> maxon::Bool { return alone(before, i) && graph.GetRow(location()).vector[i] == 1000.5 + maxon::Float(i); });
	}
	const maxon::String fingerprint = check.GetFingerprint();
	drag(1, 40, true);
	check.Expect("Escape puts a dragged number of a vector back", check.GetFingerprint() == fingerprint);
	cinema::Int32 x = 0;
	cinema::Int32 y = 0;
	canvas.GetComponentPlace(location(), 1, x, y);
	canvas.Hover(x, y);
	SavePicture(canvas, check.folder, "vector_fields"_s);

	// A wire onto a row without a socket, and a right drag from it.
	const maxon::String wires = check.GetFingerprint();
	DragTo(check, check.Find(SHADER, "out.bsdf"), check.Find(OUTPUT, ACTIVE));
	DragTo(check, check.Find(OUTPUT, ACTIVE), check.Find(SHADER, "in.metallic"));
	check.Expect("no wire goes to or comes from a setting", check.GetFingerprint() == wires);
	canvas.Frame();
}

// Pictures dropped on a node that holds one, on inputs, and beside them.
static maxon::Result<void> CheckPictures(GestureCheck& check)
{
	iferr_scope;
	GraphCanvas& canvas = check.canvas;
	const PanelGraph& graph = canvas.GetGraph();
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	MakeMaterial(check, "Pictures"_s) iferr_return;
	const cinema::Filename icons = cinema::GeGetPluginResourcePath() + cinema::Filename("icons"_s);
	maxon::BaseArray<maxon::Url> files;
	for (const maxon::Char* const name : { "cyclesrender.png", "frame.png", "stop.png" })
	{
		files.Append(cinema::MaxonConvert(icons + cinema::Filename(maxon::String(name)), cinema::MAXONCONVERTMODE::NONE)) iferr_return;
	}
	auto some = [&files](maxon::Int first, maxon::Int count) -> maxon::BaseArray<maxon::Url>
	{
		maxon::BaseArray<maxon::Url> part;
		for (maxon::Int i = first; i < first + count; ++i)
			part.Append(files[i]) iferr_ignore("The check then fails.");
		return part;
	};
	static const maxon::Char* const IMAGE = "Image Texture";
	const maxon::Int count = graph.nodes.GetCount();
	auto dropOn = [&](const RowRef& row, PLACE place, const maxon::BaseArray<maxon::Url>& pictures)
	{
		cinema::Int32 x = 0;
		cinema::Int32 y = 0;
		check.Place(place, row, x, y);
		canvas.DropFiles(pictures, x, y);
	};
	// What the first Image Texture node has, but for the file.
	auto settings = [&]() -> maxon::String
	{
		maxon::String said;
		const RowRef image = check.Find(IMAGE, "prop.image_file");
		for (maxon::Int row = 0; image.node != NOTOK && row < graph.nodes[image.node].rows.GetCount(); ++row)
		{
			const PanelRow& entry = graph.nodes[image.node].rows[row];
			if (entry.id != "prop.image_file"_s)
				said += FormatString(" @=@,@,@,@", entry.id, entry.number, entry.text, entry.vector, entry.wired);
		}
		return said;
	};
	// (One thing to catch: a Delegate holds few references.)
	const struct
	{
		const GestureCheck& check;
		maxon::Int before;
		maxon::String Text(const maxon::Char* row) const { const RowRef image = check.Find("Image Texture", row); return image.IsValid() ? check.canvas.GetGraph().GetRow(image).text : maxon::String(); }
		maxon::Bool HasFile(const maxon::Char* name) const { return Text("prop.image_file") == maxon::String(name); }
		maxon::Bool HasSpace(const maxon::Char* name) const { return Text("prop.image_colorspace") == maxon::String(name); }
		maxon::Bool HasNew(maxon::Int nodes) const { return check.canvas.GetGraph().nodes.GetCount() == before + nodes; }
		maxon::Bool IsWired(const maxon::Char* from, const maxon::Char* output, const maxon::Char* to, const maxon::Char* input) const { return check.IsWired(from, output, to, input); }
	} now = { check, count };

	check.Edit("a picture on a colour makes a wired node, read as colour", [&]() { dropOn(check.Find(SHADER, "in.base_color"), PLACE::ROW, some(0, 1)); }, [&]() -> maxon::Bool
		{ return now.HasNew(1) && now.IsWired(IMAGE, "out.color", SHADER, "in.base_color") && now.HasSpace("COLOR") && now.HasFile("cyclesrender.png"); });
	canvas.Frame();

	// Another picture on that node, with settings that are not a new node's.
	canvas.SetAnswer("Box"_s);
	check.ClickOn(PLACE::CONTROL, check.Find(IMAGE, "prop.projection"));
	canvas.SetAnswer("Closest"_s);
	check.ClickOn(PLACE::CONTROL, check.Find(IMAGE, "prop.interpolation"));
	canvas.SetAnswer("Non-Color"_s);
	check.ClickOn(PLACE::CONTROL, check.Find(IMAGE, "prop.image_colorspace"));
	canvas.SetAnswer(maxon::String());
	DragTo(check, check.Find("Mapping", "out.vector"), check.Find(IMAGE, "in.vector"));
	const maxon::String kept = settings();
	cinema::Int32 x = 0;
	cinema::Int32 y = 0;
	check.Place(PLACE::TITLE, check.Find(IMAGE, "prop.image_file"), x, y);
	canvas.ShowDrop(true, x, y);
	SavePicture(canvas, check.folder, "drop_replaces"_s);
	canvas.ShowDrop(false);
	check.Edit("a picture on an Image Texture node replaces its file and nothing else", [&]() { dropOn(check.Find(IMAGE, "prop.image_file"), PLACE::TITLE, some(1, 1)); }, [&]() -> maxon::Bool
		{ return now.HasNew(1) && now.HasFile("frame.png") && settings() == kept && now.HasSpace("DATA"); });
	check.Edit("of several the others become nodes beside it", [&]() { dropOn(check.Find(IMAGE, "in.vector"), PLACE::ROW, some(0, 3)); }, [&]() -> maxon::Bool
		{ return now.HasNew(3) && canvas.GetSelectedNodes().GetCount() == 2; });
	check.Step(doc, true);
	check.Step(doc, true);
	const maxon::String before = check.GetFingerprint();
	maxon::BaseArray<maxon::Url> none;
	none.Append(cinema::MaxonConvert(cinema::GeGetPluginResourcePath() + cinema::Filename("c4d_symbols.h"_s), cinema::MAXONCONVERTMODE::NONE)) iferr_return;
	dropOn(check.Find(IMAGE, "in.vector"), PLACE::ROW, none);
	check.Expect("a file that is no picture replaces nothing", check.GetFingerprint() == before);

	// A material of its own for each: titles are looked up by name.
	auto single = [&](const maxon::Char* name, const maxon::Char* node, const maxon::Char* row, const maxon::Delegate<maxon::Bool()>& verify) -> maxon::Result<void>
	{
		iferr_scope;
		MakeMaterial(check, "Picture"_s) iferr_return;
		check.Place(PLACE::ROW, check.Find(node, row), x, y);
		canvas.ShowDrop(true, x, y);
		if (maxon::CString(row) == maxon::CString("in.normal"))
			SavePicture(canvas, check.folder, "drop_on_value"_s);
		canvas.ShowDrop(false);
		const RowRef where = check.Find(node, row);
		const maxon::BaseArray<maxon::Url> one = some(0, 1);
		check.Edit(name, [&dropOn, &where, &one]() { dropOn(where, PLACE::ROW, one); }, verify);
		return maxon::OK;
	};
	single("a picture on a number is read as data", SHADER, "in.metallic", [&]() -> maxon::Bool { return now.IsWired(IMAGE, "out.color", SHADER, "in.metallic") && now.HasSpace("DATA"); }) iferr_return;
	single("on an alpha it gives its alpha", SHADER, "in.alpha", [&]() -> maxon::Bool { return now.IsWired(IMAGE, "out.alpha", SHADER, "in.alpha"); }) iferr_return;
	single("on an input with a wire it takes its place", SHADER, "in.roughness", [&]() -> maxon::Bool { return now.IsWired(IMAGE, "out.color", SHADER, "in.roughness") && graph.wires.GetCount() == 3; }) iferr_return;
	single("on a normal it goes through a Normal Map node", SHADER, "in.normal", [&]() -> maxon::Bool
		{ return now.IsWired(IMAGE, "out.color", "Normal Map", "in.color") && now.IsWired("Normal Map", "out.normal", SHADER, "in.normal") && now.HasSpace("DATA"); }) iferr_return;
	canvas.Frame();
	SavePicture(canvas, check.folder, "dropped_on_value"_s);
	single("on a displacement through a Displacement node", OUTPUT, "in.displacement", [&]() -> maxon::Bool
		{ return now.IsWired(IMAGE, "out.color", "Displacement", "in.height") && now.IsWired("Displacement", "out.displacement", OUTPUT, "in.displacement"); }) iferr_return;
	single("on a shader's input it is a node by itself", OUTPUT, "in.volume", [&]() -> maxon::Bool { return now.HasNew(1) && graph.wires.GetCount() == 3 && !graph.GetRow(check.Find(IMAGE, "out.color")).wired; }) iferr_return;
	return maxon::OK;
}

// What the Image Texture node of the active material says of a sequence: "-" for a single image, or "<frames> from <start> offset <offset>",
// with the settings that are as on a new node checked for a single one.
static maxon::Result<maxon::String> ReadFrames()
{
	iferr_scope;
	cinema::BaseMaterial* const material = cinema::GetActiveDocument()->GetActiveMaterial();
	if (!HasCyclesGraph(material))
		return "no material"_s;
	const maxon::nodes::NodesGraphModelRef model = static_cast<cinema::NodeMaterial*>(material)->GetGraph(maxon::Id(CYCLES_NODESPACE_ID)) iferr_return;
	maxon::String said = "no node"_s;
	model.GetViewRoot().GetInnerNodes(maxon::NODE_KIND::NODE, false, [&said](const maxon::GraphNode& node) -> maxon::Result<maxon::Bool>
		{
			iferr_scope;
			const maxon::GraphNode inputs = node.GetInputs() iferr_return;
			const maxon::GraphNode source = inputs.FindChild(maxon::Id("prop.image_source")) iferr_return;
			if (!source.IsValid())
				return true;
			const ImageSequence sequence = GetImageSequence(node) iferr_return;
			const ImageSequence standard;
			const maxon::Bool plain = sequence.frames == standard.frames && sequence.start == standard.start && sequence.offset == standard.offset && !sequence.cyclic && !sequence.refresh;
			said = sequence.source == IMAGESOURCE::TILED && plain ? "tiles"_s : !sequence.IsSingle() ? FormatString("@ from @ offset @", sequence.frames, sequence.start, sequence.offset) : plain ? "-"_s : "a single image with settings of a sequence"_s;
			if (!sequence.IsSingle() && !sequence.refresh)
				said += ", no refresh"_s;
			return false;
		}) iferr_return;
	return said;
}

// The rule for UDIM tiles against what Blender 5.3.1's "Open Image" decided for the same files (internal/sequences/probe_udim_rule.py and
// probe_tiles.py): the first file is opened, the number is how many tiles Blender found, 0 for a single image.
static maxon::Result<void> CheckTileRule(GestureCheck& check)
{
	iferr_scope;
	static const struct
	{
		const maxon::Char* files[4];
		maxon::Int tiles;
	} CASES[] = {
		{ { "a.1001.png", "a.0999.png" }, 0 },
		{ { "a.1001.png", "a.1000.png" }, 0 },
		{ { "a.1001.png", "a.0001.png" }, 0 },
		{ { "a.1001.png", "a.2001.png" }, 0 },
		{ { "a.1001.png", "a.3001.png" }, 0 },
		{ { "a.1001.png", "a.12345.png" }, 0 },
		{ { "a.1001.png", "a.101.png" }, 0 },
		{ { "a.1001.png", "a.x.png" }, 1 },
		{ { "a.1001.png", "a.2001.jpg" }, 0 },
		{ { "a.1001.png", "a.2001.png.bak" }, 0 },
		{ { "a.1001.png", "a.1002.png", "ab.2001.png" }, 2 },
		{ { "a.1001.png", "xa.2001.png" }, 1 },
		{ { "a-1001-b.png" }, 1 },
		{ { "a 1001.png" }, 0 },
		{ { "a_1001b.png" }, 0 },
		{ { "a.1001.v2.png", "a.1002.v2.png" }, 2 },
		{ { "a.1001.v2.png", "a.2001.v3.png" }, 0 },
		{ { "a.1001_v2.png" }, 1 },
		{ { "a_u1_v1.png", "a_u11_v1.png" }, 2 },
		{ { "a_u1_v1.png", "a_u0_v1.png" }, 0 },
		{ { "a_u10_v2.png" }, 1 },
		{ { "au1_v1.png" }, 1 },
		{ { "a_u1_v1.color.png" }, 1 },
		{ { "a_U1_V1.png" }, 0 },
		{ { "a.1001.PNG", "a.1002.png" }, 2 },
		{ { "A.1001.png", "a.2001.png" }, 1 },
		{ { "a.1001" }, 0 },
		{ { "a_1001_u1_v1.png" }, 1 },
		{ { "a_u1_v1_1001.png" }, 1 },
		{ { "a.1001.1002.png" }, 1 },
		{ { "a.2000.png" }, 1 },
		{ { "a.1000.png" }, 0 },
		{ { "_1001.png" }, 1 },
		{ { ".1001.png" }, 1 },
		{ { "wood.1001.png", "wood.1001_rough.png", "wood.2001_rough.png" }, 0 },
		{ { "a.1001.png" }, 1 },
		{ { "a.1001.png", "a.1002.png" }, 2 },
		{ { "a.1002.png", "a.1005.png" }, 2 },
		{ { "a.0998.png", "a.0999.png", "a.1000.png", "a.1001.png" }, 0 },
		{ { "a.1999.png", "a.2000.png", "a.2001.png" }, 0 },
		{ { "a_2024.png" }, 0 },
		{ { "a_1920.png" }, 1 },
		{ { "a_1024.png", "a_2048.png" }, 0 },
		{ { "a_1024.png" }, 1 },
		{ { "a_2048_1001.png", "a_2048_1002.png" }, 2 },
		{ { "a_1001_2048.png", "a_1002_2048.png" }, 0 },
		{ { "a.1001.color.png", "a.1002.color.png" }, 2 },
		{ { "a1001.png", "a1002.png" }, 0 },
		{ { "a.01001.png", "a.01002.png" }, 0 },
		{ { "a_u1_v1.png", "a_u2_v1.png" }, 2 },
		{ { "a.0001.png", "a.0002.png" }, 0 },
		{ { "a.101.png" }, 0 },
		{ { "a_v1002.png", "a_v1003.png" }, 0 },
		{ { "a_20241001.png" }, 0 },
		{ { "1001.png", "1002.png" }, 0 },
		{ { "a.1001.png", "b.0001.png" }, 1 },
		{ { "a.1001.png", "a.1002.jpg" }, 2 },
	};
	const cinema::Filename folder = cinema::Filename(check.folder) + cinema::Filename("tiles"_s);
	const cinema::Filename icon = cinema::GeGetPluginResourcePath() + cinema::Filename("icons"_s) + cinema::Filename("stop.png"_s);
	cinema::GeFKill(folder, GE_FKILL_DIRECTORY | GE_FKILL_RECURSIVE | GE_FKILL_FORCE);
	cinema::GeFCreateDir(folder);
	maxon::String wrong;
	maxon::Int number = 0;
	for (const auto& entry : CASES)
	{
		const cinema::Filename own = folder + cinema::Filename(FormatString("@", number++));
		cinema::GeFCreateDir(own);
		for (const maxon::Char* const file : entry.files)
		{
			if (file)
				cinema::GeFCopyFile(icon, own + cinema::Filename(maxon::String(file)), GE_FCOPY_OVERWRITE);
		}
		const ImageTiles tiles = FindImageTiles(own + cinema::Filename(maxon::String(entry.files[0]))) iferr_return;
		// (Blender lists a number whose file has another ending too, and shows pink there; here only the files there are count.)
		if (tiles.IsSet() != (entry.tiles > 0) || tiles.files.GetCount() > entry.tiles && tiles.IsSet())
			wrong += FormatString("@ (@ tiles, not @) ", maxon::String(entry.files[0]), tiles.IsSet() ? tiles.files.GetCount() : maxon::Int(0), entry.tiles);
	}
	check.Expect("files are taken for UDIM tiles where Blender takes them for some", wrong.IsEmpty(), wrong);
	return maxon::OK;
}

// Dropped pictures that are one of a sequence, with files written for it beside the panel's pictures.
static maxon::Result<void> CheckSequences(GestureCheck& check)
{
	iferr_scope;
	GraphCanvas& canvas = check.canvas;
	const PanelGraph& graph = canvas.GetGraph();
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	const cinema::Filename folder = cinema::Filename(check.folder) + cinema::Filename("sequence"_s);
	const cinema::Filename icon = cinema::GeGetPluginResourcePath() + cinema::Filename("icons"_s) + cinema::Filename("stop.png"_s);
	maxon::Bool written = cinema::GeFExist(folder, true) || cinema::GeFCreateDir(folder);
	for (const maxon::Char* const name : { "whole.0001.png", "whole.0002.png", "whole.0003.png", "whole.0004.png", "whole.0005.png", "whole.0006.png", "whole.12.png", "whole.0003.txt",
		"gap_v2_08.png", "gap_v2_09.png", "gap_v2_10.png", "gap_v2_13.png", "gap_v3_11.png", "count9.png", "count10.png", "count11.png",
		"lone_0042.png", "wood1.png", "wood2.png", "brick_v1.png", "brick_v2.png", "brick_v3.png", "size_1024.png", "size_2048.png", "size_4096.png" })
	{
		written = written && cinema::GeFCopyFile(icon, folder + cinema::Filename(maxon::String(name)), GE_FCOPY_OVERWRITE);
	}
	check.Expect("the files of the sequences are written", written);
	auto drop = [&](const maxon::BaseArray<maxon::Url>& files, maxon::Bool onNode)
	{
		cinema::Int32 x = 5;
		cinema::Int32 y = canvas.GetHeight() - 5;
		if (onNode)
			check.Place(PLACE::TITLE, check.Find("Image Texture", "prop.image_file"), x, y);
		canvas.DropFiles(files, x, y);
	};
	auto url = [&](const maxon::Char* name) { return cinema::MaxonConvert(folder + cinema::Filename(maxon::String(name)), cinema::MAXONCONVERTMODE::NONE); };

	// One node all the way: what it held before must be gone after each drop and back after an undo.
	MakeMaterial(check, "Sequence"_s) iferr_return;
	const struct
	{
		const maxon::Char* name;
		const maxon::Char* file;
		const maxon::Char* frames;
	} drops[] = {
		{ "a file of a sequence makes a node with its frames", "whole.0003.png", "6 from 0 offset 0" },
		{ "a lone file with a number clears them", "lone_0042.png", "-" },
		{ "a sequence with a gap, a version in its name and numbers from 08 to 13", "gap_v2_10.png", "6 from 0 offset 7" },
		{ "another sequence takes the place of the one before", "whole.0001.png", "6 from 0 offset 0" },
		{ "numbers without zeros in front, from 9 to 11", "count10.png", "3 from 0 offset 8" },
		{ "two names that end in a digit are no sequence", "wood1.png", "-" },
		{ "back to a sequence", "whole.0006.png", "6 from 0 offset 0" },
		{ "versions are no sequence", "brick_v2.png", "-" },
		{ "sizes are no sequence", "size_2048.png", "-" },
	};
	const maxon::Int count = graph.nodes.GetCount();
	maxon::String before = ReadFrames() iferr_return;
	maxon::Bool made = false;
	for (const auto& each : drops)
	{
		maxon::BaseArray<maxon::Url> files;
		files.Append(url(each.file)) iferr_return;
		const maxon::String wanted(each.frames);
		drop(files, made);
		made = true;
		const maxon::String after = ReadFrames() iferr_return;
		const RowRef image = check.Find("Image Texture", "prop.image_file");
		const maxon::String file = image.IsValid() ? graph.GetRow(image).text : maxon::String();
		check.Expect(each.name, after == wanted && file == maxon::String(each.file) && graph.nodes.GetCount() == count + 1, FormatString("@, @", file, after));
		check.Step(doc, true);
		const maxon::String undone = ReadFrames() iferr_return;
		check.Step(doc, false);
		const maxon::String redone = ReadFrames() iferr_return;
		check.Expect("and one undo brings back what it had, one redo the new", undone == before && redone == after, FormatString("@: undo @, redo @", file, undone, redone));
		before = after;
	}

	// By hand: the settings show with the source, each is an edit, and the button fills them in.
	auto setting = [&](const maxon::Char* row) { return check.Find("Image Texture", row); };
	check.Expect("a single image shows no settings of a sequence", setting("prop.image_source").IsValid() && !setting("prop.image_sequence_frames").IsValid() && !setting(CYCLES_COMMAND_DETECT_FRAMES).IsValid());
	{
		maxon::BaseArray<maxon::Url> files;
		files.Append(url("gap_v2_09.png")) iferr_return;
		drop(files, true);
	}
	auto choose = [&](const maxon::Char* option)
	{
		canvas.SetAnswer(maxon::String(option));
		check.ClickOn(PLACE::CONTROL, setting("prop.image_source"));
		canvas.SetAnswer(maxon::String());
	};
	auto type = [&](const maxon::Char* row, const maxon::Char* text)
	{
		canvas.SetAnswer(maxon::String(text));
		check.ClickOn(PLACE::ROW, setting(row), 0, true);
		canvas.SetAnswer(maxon::String());
	};
	auto number = [&](const maxon::Char* row) { return setting(row).IsValid() ? graph.GetRow(setting(row)).number : -999.0; };
	check.Expect("a sequence shows them, and the button", number("prop.image_sequence_frames") == 6.0 && number("prop.image_sequence_offset") == 7.0 && number("prop.image_sequence_start") == 0.0 &&
		number("prop.image_sequence_refresh") == 1.0 && number("prop.image_sequence_cyclic") == 0.0 && setting(CYCLES_COMMAND_DETECT_FRAMES).IsValid());
	canvas.Frame();
	SavePicture(canvas, check.folder, "image_sequence"_s);
	check.Edit("Frames typed", [&]() { type("prop.image_sequence_frames", "3"); }, [&]() -> maxon::Bool { return number("prop.image_sequence_frames") == 3.0; });
	check.Edit("Start Frame typed", [&]() { type("prop.image_sequence_start", "-5"); }, [&]() -> maxon::Bool { return number("prop.image_sequence_start") == -5.0; });
	check.Edit("Cyclic", [&]() { check.ClickOn(PLACE::CONTROL, setting("prop.image_sequence_cyclic")); }, [&]() -> maxon::Bool { return number("prop.image_sequence_cyclic") == 1.0; });
	check.Edit("Detect Frames finds the files again and leaves Cyclic", [&]() { check.ClickOn(PLACE::CONTROL, setting(CYCLES_COMMAND_DETECT_FRAMES)); }, [&]() -> maxon::Bool
		{ return number("prop.image_sequence_frames") == 6.0 && number("prop.image_sequence_start") == 0.0 && number("prop.image_sequence_cyclic") == 1.0; });
	check.Edit("Source back to Single Image", [&]() { choose("Single Image"); }, [&]() -> maxon::Bool { return !setting("prop.image_sequence_frames").IsValid(); });
	check.Edit("and to Image Sequence, with its settings kept", [&]() { choose("Image Sequence"); }, [&]() -> maxon::Bool { return number("prop.image_sequence_offset") == 7.0; });

	// Files of a set of tiles: one node, no settings of a sequence; back to frames by hand.
	CheckTileRule(check) iferr_return;
	for (const maxon::Char* const name : { "hall.1001.png", "hall.1002.png", "hall.1003.png" })
	{
		cinema::GeFCopyFile(icon, folder + cinema::Filename(maxon::String(name)), GE_FCOPY_OVERWRITE);
	}
	{
		maxon::BaseArray<maxon::Url> files;
		files.Append(url("hall.1002.png")) iferr_return;
		files.Append(url("hall.1003.png")) iferr_return;
		const maxon::Int nodes = graph.nodes.GetCount();
		auto source = [&]() { return setting("prop.image_source").IsValid() ? graph.GetRow(setting("prop.image_source")).text : maxon::String(); };
		check.Edit("tiles dropped on a sequence make it UDIM Tiles, one node for all", [&]() { drop(files, true); }, [&]() -> maxon::Bool
			{ return source() == "TILED"_s && graph.nodes.GetCount() == nodes && !setting("prop.image_sequence_frames").IsValid() && !setting(CYCLES_COMMAND_DETECT_FRAMES).IsValid(); });
		choose("Image Sequence");
		check.Edit("the source set by hand to frames, Detect Frames keeps it", [&]() { check.ClickOn(PLACE::CONTROL, setting(CYCLES_COMMAND_DETECT_FRAMES)); }, [&]() -> maxon::Bool
			{ return source() == "SEQUENCE"_s && number("prop.image_sequence_offset") == 1000.0; });
	}

	// Two files of one sequence and one of another, dropped together.
	MakeMaterial(check, "Sequences"_s) iferr_return;
	maxon::BaseArray<maxon::Url> several;
	for (const maxon::Char* const name : { "whole.0002.png", "whole.0004.png", "gap_v2_09.png" })
	{
		several.Append(url(name)) iferr_return;
	}
	check.Edit("files of one sequence dropped together are one node", [&]() { drop(several, false); }, [&]() -> maxon::Bool { return graph.nodes.GetCount() == count + 2; });
	return maxon::OK;
}

maxon::Result<void> CheckFolderInside(GestureCheck& check)
{
	iferr_scope;
	GraphCanvas& canvas = check.canvas;
	const PanelGraph& graph = canvas.GetGraph();
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	CheckPictures(check) iferr_return;
	CheckSequences(check) iferr_return;
	CheckOslScript(check) iferr_return;
	CheckOutputs(check) iferr_return;
	CheckComponents(check);

	// Mapping and Noise in a folder, opened by its button.
	check.ClickOn(PLACE::TITLE, check.Find(NOISE, "out.fac"));
	check.ClickOn(PLACE::TITLE, check.Find("Mapping", "out.vector"), cinema::QSHIFT);
	canvas.FolderSelected();
	if (FindFolder(check) == NOTOK)
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, "no folder was made"_s);
	canvas.Frame();
	auto enter = [&]()
	{
		cinema::Int32 x = 0;
		cinema::Int32 y = 0;
		check.Place(PLACE::ROW, { FindFolder(check), 0 }, x, y);
		canvas.Hover(x, y);
		check.Place(PLACE::ENTER, { FindFolder(check), 0 }, x, y);
		canvas.Hover(x, y);
	};
	enter();
	SavePicture(canvas, check.folder, "folder_button"_s);
	check.ClickOn(PLACE::ENTER, { FindFolder(check), 0 });
	check.Expect("the third button above a folder opens it", graph.folders.GetCount() == 1 && check.Find(NOISE, "in.scale").IsValid(), FormatString("@", graph.folders.GetCount()));
	if (graph.folders.GetCount() != 1)
		return maxon::OK;
	canvas.Frame();

	// The folder's own inputs and outputs: moved, and new ones.
	const maxon::Float left = graph.nodes[check.Find(INPUTS, "").node].x;
	check.Edit("the folder's inputs can be moved", [&]()
		{
			cinema::Int32 x = 0;
			cinema::Int32 y = 0;
			check.Place(PLACE::TITLE, { check.Find(INPUTS, "").node, 0 }, x, y);
			check.Drag(LEFT, x, y, x - 50, y + 30);
		}, [&]() -> maxon::Bool { return graph.nodes[check.Find(INPUTS, "").node].x < left - 10.0; });
	const maxon::Float right = graph.nodes[check.Find(OUTPUTS, "").node].x;
	check.Edit("and its outputs", [&]()
		{
			cinema::Int32 x = 0;
			cinema::Int32 y = 0;
			check.Place(PLACE::TITLE, { check.Find(OUTPUTS, "").node, 0 }, x, y);
			check.Drag(LEFT, x, y, x + 50, y - 30);
		}, [&]() -> maxon::Bool { return graph.nodes[check.Find(OUTPUTS, "").node].x > right + 10.0; });
	canvas.Frame();
	auto fresh = [&](const maxon::Char* side) { return check.Find(side, "new"); };
	check.Edit("a wire onto the place for new inputs makes one", [&]() { DragTo(check, check.Find(NOISE, "in.scale"), fresh(INPUTS)); }, [&]() -> maxon::Bool
		{ return IsJoined(check, FindLabel(check, INPUTS, "Scale"), check.Find(NOISE, "in.scale")); });
	check.Edit("a wire onto the place for new outputs makes one", [&]() { DragTo(check, check.Find(NOISE, "out.color"), fresh(OUTPUTS)); }, [&]() -> maxon::Bool
		{ return IsJoined(check, check.Find(NOISE, "out.color"), FindLabel(check, OUTPUTS, "Color")); });
	check.Edit("and one pulled out of it", [&]() { DragTo(check, fresh(INPUTS), check.Find("Mapping", "in.location")); }, [&]() -> maxon::Bool
		{ return IsJoined(check, FindLabel(check, INPUTS, "Location"), check.Find("Mapping", "in.location")); });

	// By the context menu: several, in the order they were selected.
	check.Edit("a value becomes an input by the menu", [&]() { ChooseInMenu(check, check.Find(NOISE, "in.distortion"), "Connect to New Folder Input"); }, [&]() -> maxon::Bool
		{ return IsJoined(check, FindLabel(check, INPUTS, "Distortion"), check.Find(NOISE, "in.distortion")); });
	check.ClickOn(PLACE::ROW, check.Find(NOISE, "in.roughness"));
	check.ClickOn(PLACE::ROW, check.Find(NOISE, "in.detail"), cinema::QSHIFT);
	check.Edit("several do at once, in the order of the selection", [&]() { ChooseInMenu(check, check.Find(NOISE, "in.detail"), "Connect to New Folder Inputs"); }, [&]() -> maxon::Bool
		{
			const RowRef first = FindLabel(check, INPUTS, "Roughness");
			const RowRef second = FindLabel(check, INPUTS, "Detail");
			return IsJoined(check, first, check.Find(NOISE, "in.roughness")) && IsJoined(check, second, check.Find(NOISE, "in.detail")) && second.row == first.row + 1;
		});
	const maxon::String before = check.GetFingerprint();
	ChooseInMenu(check, check.Find(NOISE, "in.scale"), "Connect to New Folder Input");
	check.Expect("one that has a wire is left out", check.GetFingerprint() == before);
	canvas.Frame();
	canvas.Hover(1, canvas.GetHeight() - 1);
	SavePicture(canvas, check.folder, "folder_new_ports"_s);

	// A folder in the folder, and the names at the top.
	check.ClickOn(PLACE::TITLE, check.Find("Mapping", "out.vector"));
	canvas.FolderSelected();
	canvas.Frame();
	enter();
	check.ClickOn(PLACE::ENTER, { FindFolder(check), 0 });
	check.Expect("a folder in a folder opens", graph.folders.GetCount() == 2 && check.Find("Mapping", "in.scale").IsValid());
	WidgetRect box = canvas.GetCrumb(1);
	canvas.Hover((box.x1 + box.x2) / 2, (box.y1 + box.y2) / 2);
	SavePicture(canvas, check.folder, "breadcrumbs"_s);
	ClickCrumb(check, 2);
	check.Expect("a click on the open folder's own name changes nothing", graph.folders.GetCount() == 2);
	ClickCrumb(check, 1);
	check.Expect("a click on the folder's name before goes there", graph.folders.GetCount() == 1 && check.Find(NOISE, "in.scale").IsValid());
	enter();
	check.ClickOn(PLACE::ENTER, { FindFolder(check), 0 });
	ClickCrumb(check, 0);
	check.Expect("a click on the material's name goes to the top from two folders deep", graph.folders.IsEmpty() && check.Find(SHADER, "in.metallic").IsValid());
	canvas.Frame();

	// From outside: the new inputs with their values.
	const maxon::Char* const FOLDER = "Folder";
	auto scale = [&]() { return FindLabel(check, FOLDER, "Scale"); };
	check.Expect("a new input keeps the value it was made from", scale().IsValid() && graph.GetRow(scale()).number == 5.0 && graph.GetRow(scale()).control == CONTROL::NUMBER,
		scale().IsValid() ? FormatString("@, control @", graph.GetRow(scale()).number, maxon::Int(graph.GetRow(scale()).control)) : "no row"_s);
	SavePicture(canvas, check.folder, "folder_from_outside"_s);
	if (scale().IsValid())
	{
		check.Edit("it can be changed outside", [&]()
			{
				canvas.SetAnswer("7"_s);
				check.ClickOn(PLACE::ROW, scale(), 0, true);
				canvas.SetAnswer(maxon::String());
			}, [&]() -> maxon::Bool { return graph.GetRow(scale()).number == 7.0; });
		check.Edit("and wired", [&]() { DragTo(check, check.Find("Math", "out.value"), scale()); }, [&]() -> maxon::Bool { return IsJoined(check, check.Find("Math", "out.value"), scale()); });
	}
	doc->SetActiveMaterial(doc->SearchMaterial("Folders"_s));
	return maxon::OK;
}

// ---- A slider's times -----------------------------------------------------------------------------------------------

// Ticks for Cinema 4D's windows to show the material, and for the live render to begin.
static const maxon::Int SHOWN_TICKS = 12;
static const maxon::Int RENDER_TICKS = 240;

void SliderCheck::Measure(const maxon::Char* situation)
{
	GraphCanvas& canvas = _check.canvas;
	JsonWriter& json = _check.json;
	for (const maxon::Bool each : { true, false })
	{
		const RowRef row = _check.Find(SHADER, "in.metallic");
		if (!row.IsValid())
			return;
		canvas.Frame();
		canvas.SetStoreEachStep(each);
		canvas.SetPace(10);
		canvas.TakeSliderTimes();
		cinema::Int32 x = 0;
		cinema::Int32 y = 0;
		_check.Place(PLACE::ROW, row, x, y);
		CanvasPress press;
		press.x = x;
		press.y = y;
		maxon::BaseArray<DragStep> steps;
		static const cinema::Int32 STEPS = 100;
		for (cinema::Int32 i = 1; i <= STEPS; ++i)
		{
			DragStep step;
			// To and fro: a slider's whole width has less pixels than there are steps.
			step.x = x + (i <= STEPS / 2 ? i : STEPS - i);
			step.y = y;
			step.moved = true;
			steps.Append(step) iferr_ignore("Fewer steps are measured.");
		}
		canvas.Play(press, steps, false);
		canvas.SetPace(0);
		canvas.SetStoreEachStep(false);
		const GraphCanvas::SliderTimes times = canvas.TakeSliderTimes();
		DrawNow(canvas);
		json.BeginObject();
		json.String("check", FormatString("times of a slider's drag, @, @", maxon::String(situation), each ? "every step stored (as before)"_s : "stored now and then"_s));
		json.Bool("good", times.steps > STEPS / 2);
		json.String("detail", FormatString("@ steps, @ stored; a step @ ms on average, @ at worst; a storing @ ms; the picture @ ms", times.steps, times.stored, times.step / maxon::Max(maxon::Float64(times.steps), 1.0), times.worst,
			times.store / maxon::Max(maxon::Float64(times.stored), 1.0), canvas.GetStatistics().milliseconds));
		json.EndObject();
	}
}

maxon::Bool SliderCheck::Next(const maxon::Delegate<void()>& follow)
{
	if (_wait > 0 && --_wait > 0)
		return true;
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	auto setRenderer = [doc](cinema::Int32 renderer) { doc->GetActiveRenderData()->SetParameter(ConstDescIDLevel(RDATA_RENDERENGINE), renderer, cinema::DESCFLAGS_SET::NONE); };
	IprController& ipr = IprController::Get();
	switch (_step)
	{
		case 0:
		{
			setRenderer(0);
			doc->SetActiveMaterial(nullptr);
			iferr (MakeMaterial(_check, "Slider"_s))
				return false;
			cinema::BaseMaterial* const material = doc->SearchMaterial("Slider"_s);
			// On an object, so that the live render shows it.
			cinema::BaseObject* const cube = doc->SearchObject("Dropped Cube"_s);
			cinema::BaseTag* const tag = cube ? cube->MakeTag(Ttexture) : nullptr;
			if (tag)
				tag->SetParameter(ConstDescIDLevel(TEXTURETAG_MATERIAL), cinema::GeData(material), cinema::DESCFLAGS_SET::NONE);
			doc->SetActiveObject(nullptr);
			doc->SetActiveMaterial(nullptr);
			cinema::EventAdd();
			break;
		}
		case 1:
			Measure("the material shown nowhere else");
			setRenderer(ID_CYCLES_VIDEOPOST);
			doc->SetActiveMaterial(doc->SearchMaterial("Slider"_s));
			cinema::EventAdd();
			break;
		case 2:
			Measure("its page in the Attribute Manager");
			OpenIprDialog();
			ipr.Start();
			_since = 0;
			break;
		case 3:
			if (ipr.GetState() != IPRSTATE::RUNNING && ipr.GetState() != IPRSTATE::FAILED && ++_since < RENDER_TICKS)
				return true;
			_check.Expect("the live render runs for the measurement", ipr.GetState() == IPRSTATE::RUNNING);
			break;
		case 4:
			if (ipr.GetState() == IPRSTATE::RUNNING)
				Measure("its page in the Attribute Manager and the live render");
			ipr.Stop();
			follow();
			break;
		default:
			return false;
	}
	++_step;
	_wait = SHOWN_TICKS;
	return true;
}

} // namespace cyclesrender
