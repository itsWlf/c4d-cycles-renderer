// SPDX-License-Identifier: Apache-2.0
// The commands of the node graph panel's canvas (graph_canvas.h): on the selection, the menus, values typed or chosen, keys, and
// things dropped from the scene.

#include "c4d.h"
#include "c4d_general.h"
#include "c4d_gui.h"
#include "maxon/asset_draganddrop.h"
#include "maxon/job.h"

#include "graph_canvas.h"

namespace cyclesrender
{

static void Say(const maxon::Char* text)
{
	cinema::StatusSetText("Cycles Render: "_s + maxon::String(text));
}

// ---- The selection ---------------------------------------------------------------------------------------------------

maxon::Result<void> GraphCanvas::GetMovable(maxon::BaseArray<maxon::Int>& nodes) const
{
	iferr_scope;
	for (const maxon::Int node : _selected)
	{
		if (!_graph.nodes[node].border)
		{
			nodes.Append(node) iferr_return;
		}
	}
	return maxon::OK;
}

// Runs @p command(nodes) on the selected nodes, or says that there are none.
template <typename COMMAND> static void WithNodes(const maxon::Result<void>& collected, const maxon::BaseArray<maxon::Int>& nodes, COMMAND&& command)
{
	if (collected == maxon::FAILED)
		return;
	if (nodes.IsEmpty())
		Say("select a node first.");
	else
		command();
}

// What the deleted nodes got goes on to what they fed, where it suits.
void GraphCanvas::DeleteSelected()
{
	GraphEdit edit;
	WithNodes(GetMovable(edit.erase), edit.erase, [&]()
		{
			WirePlan plan;
			iferr (PlanTakeOut(_graph, edit.erase, plan))
				return;
			edit.remove = std::move(plan.remove);
			edit.add = std::move(plan.add);
			Edited(_source->Apply(_graph, edit), "deleting the nodes");
		});
}

void GraphCanvas::DuplicateSelected()
{
	maxon::BaseArray<maxon::Int> nodes;
	WithNodes(GetMovable(nodes), nodes, [&]()
		{
			static const maxon::Float ASIDE = 40.0;
			NodeKeys made;
			const maxon::Result<void> result = _source->Duplicate(_graph, nodes, ASIDE, ASIDE, made);
			Edited(result, "duplicating the nodes", &made);
		});
}

void GraphCanvas::FolderSelected()
{
	maxon::BaseArray<maxon::Int> nodes;
	WithNodes(GetMovable(nodes), nodes, [&]()
		{
			for (const maxon::Int node : nodes)
			{
				// (Cinema 4D keeps the way to a material's end node: in a folder it would be lost.)
				if (_graph.nodes[node].tag != NODETAG::OUTPUT)
					continue;
				Say("an output node stays outside a folder.");
				return;
			}
			NodeKeys made;
			const maxon::Result<void> result = _source->MakeFolder(_graph, nodes, made);
			Edited(result, "making the folder", &made);
		});
}

void GraphCanvas::DissolveSelected()
{
	if (_selected.GetCount() != 1 || !_graph.nodes[_selected[0]].folder)
	{
		Say("select one folder first.");
		return;
	}
	NodeKeys made;
	const maxon::Result<void> result = _source->DissolveFolder(_graph, _selected[0], made);
	Edited(result, "dissolving the folder", &made);
}

void GraphCanvas::EnterFolder(maxon::Int node)
{
	_source->Enter(_graph, node);
	ClearSelection();
	_frameNext = true;
	_dragging = false;
	Refresh(true);
}

void GraphCanvas::EnterSelected()
{
	if (_selected.GetCount() == 1 && _graph.nodes[_selected[0]].folder)
		EnterFolder(_selected[0]);
	else
		Say("select one folder first.");
}

void GraphCanvas::LeaveFolder()
{
	if (_graph.folders.IsPopulated())
		GoToFolder(_graph.folders.GetCount() - 1);
}

void GraphCanvas::GoToFolder(maxon::Int depth)
{
	if (!_source || depth >= _graph.folders.GetCount())
		return;
	_source->Leave(depth);
	ClearSelection();
	_frameNext = true;
	_dragging = false;
	Refresh(true);
}

maxon::Result<void> GraphCanvas::GetRows(const RowRef& row, maxon::BaseArray<RowRef>& rows) const
{
	if (row.IsValid() && IsRowSelected(row))
		return rows.CopyFrom(_selectedRows);
	iferr_scope;
	if (row.IsValid())
	{
		rows.Append(row) iferr_return;
	}
	return maxon::OK;
}

void GraphCanvas::ExposeRows(const maxon::BaseArray<RowRef>& rows)
{
	RowRef inputs;
	RowRef outputs;
	for (maxon::Int node = 0; node < _graph.nodes.GetCount(); ++node)
	{
		for (maxon::Int row = 0; row < _graph.nodes[node].rows.GetCount(); ++row)
		{
			if (_graph.nodes[node].rows[row].fresh)
				(_graph.nodes[node].rows[row].side == ROWSIDE::OUTPUT ? inputs : outputs) = { node, row };
		}
	}
	if (!inputs.IsValid() || !outputs.IsValid())
		return;
	GraphEdit edit;
	for (const RowRef& ref : rows)
	{
		const PanelRow& row = _graph.GetRow(ref);
		const PanelNode& node = _graph.nodes[ref.node];
		const maxon::Char* problem = nullptr;
		if (node.border)
			problem = "it is the folder's own";
		else if (row.socket == SOCKET::NONE)
			problem = "a setting takes no wire";
		else if (row.side == ROWSIDE::INPUT && row.wired)
			problem = "something is wired into it";
		for (const PanelWire& wire : _graph.wires)
		{
			if (wire.from == ref && wire.to.node == outputs.node)
				problem = "it is an output of the folder already";
		}
		if (problem)
		{
			ApplicationOutput("Cycles Render: node graph: \"@\" of \"@\" was not connected to the folder: @.", row.label, node.title, maxon::String(problem));
			continue;
		}
		iferr (edit.add.Append(row.side == ROWSIDE::INPUT ? PanelWire{ inputs, ref } : PanelWire{ ref, outputs }))
			return;
	}
	if (edit.add.IsEmpty())
	{
		Say("none of the values can become an input or output of the folder (see the console).");
		return;
	}
	Edited(_source->Apply(_graph, edit), "connecting the values to the folder");
}

void GraphCanvas::ConnectSelected()
{
	WirePlan plan;
	iferr (PlanConnect(_graph, _selectedRows, plan))
		return;
	if (plan.add.IsEmpty())
	{
		Say("select an output and an input of two nodes that fit each other (Shift or Ctrl selects several values).");
		return;
	}
	GraphEdit edit;
	edit.add = std::move(plan.add);
	Edited(_source->Apply(_graph, edit), "connecting the values");
}

void GraphCanvas::Resize(maxon::Int node, NODESIZE size)
{
	maxon::BaseArray<maxon::Int> nodes;
	// All selected nodes when it is one of them.
	const maxon::Result<void> collected = IsSelected(node) ? GetMovable(nodes) : nodes.Append(node);
	WithNodes(collected, nodes, [&]()
		{
			for (const maxon::Int index : nodes)
				_graph.nodes[index].size = size;
			Edited(_source->StoreDisplay(_graph, nodes), "changing the node's size");
		});
}

void GraphCanvas::ResizeSelected(NODESIZE size)
{
	if (_selected.IsPopulated())
		Resize(_selected[0], size);
	else
		Say("select a node first.");
}

void GraphCanvas::ToggleSolo(maxon::Int node)
{
	Edited(_source->SetSolo(_graph, _graph.nodes[node].solo ? NOTOK : node), "the solo");
}

void GraphCanvas::SoloSelected()
{
	if (_selected.IsPopulated() && !_graph.nodes[_selected[0]].border)
		ToggleSolo(_selected[0]);
	else
		Say("select a node first.");
}

void GraphCanvas::StepWires(maxon::Int direction)
{
	WirePlan plan;
	const RowFilter usable = [this](const RowRef& row) -> maxon::Bool
	{
		// (A node that shows no row, or only the wired ones, hides none in particular.)
		return _graph.nodes[row.node].size != NODESIZE::FULL || _layouts[row.node].shown[row.row];
	};
	iferr (PlanStep(_graph, _selectedRows, direction, usable, plan))
		return;
	if (plan.IsEmpty())
	{
		Say(_selectedRows.IsEmpty() ? "select a value with a wire first." : "no further value there takes the wire.");
		return;
	}
	GraphEdit edit;
	edit.remove = std::move(plan.remove);
	edit.add = std::move(plan.add);
	Edited(_source->Apply(_graph, edit), "moving the wire");
}

// ---- Menus -----------------------------------------------------------------------------------------------------------

// The id of the entry named @p name, in @p menu or a submenu of it; 0: none.
static cinema::Int32 FindEntry(const cinema::BaseContainer& menu, const maxon::String& name)
{
	for (cinema::Int32 index = 0; menu.GetIndexId(index) != NOTOK; ++index)
	{
		const cinema::GeData* const entry = menu.GetIndexData(index);
		const cinema::BaseContainer* const submenu = entry && entry->GetType() == cinema::DA_CONTAINER ? entry->GetContainer() : nullptr;
		const cinema::Int32 found = submenu ? FindEntry(*submenu, name) : entry && entry->GetType() == cinema::DA_STRING && entry->GetString() == name && menu.GetIndexId(index) >= FIRST_POPUP_ID ? menu.GetIndexId(index) : 0;
		if (found)
			return found;
	}
	return 0;
}

cinema::Int32 GraphCanvas::AskMenu(const cinema::BaseContainer& menu, maxon::Bool filter)
{
	if (!_script)
		return ShowMenu(menu, filter);
	return _answer.IsPopulated() ? FindEntry(menu, _answer) : 0;
}

void GraphCanvas::OpenOptions(const RowRef& ref)
{
	const PanelRow& row = _graph.GetRow(ref);
	maxon::BaseArray<maxon::Tuple<maxon::String, maxon::String>> options;
	iferr (SplitOptions(row.options, options))
		return;
	maxon::BaseArray<maxon::String> labels;
	maxon::Int current = NOTOK;
	for (maxon::Int i = 0; i < options.GetCount(); ++i)
	{
		iferr (labels.Append(options[i].second))
			return;
		if (options[i].first == row.text)
			current = i;
	}
	if (_script)
	{
		for (maxon::Int i = 0; i < labels.GetCount(); ++i)
		{
			if (labels[i] == _answer)
				ChooseOption(ref, i);
		}
		return;
	}
	_choosing.node = _graph.nodes[ref.node].key;
	_choosing.row = row.id;
	const WidgetRect box = ToPixels(GetControlRect(_graph.nodes[ref.node], _layouts[ref.node], ref.row));
	cinema::Int32 x = box.x1;
	cinema::Int32 y = box.y1;
	Local2Screen(&x, &y);
	_list.Show(x, y, box.GetWidth(), box.GetHeight(), labels, current, [this](maxon::Int chosen)
		{
			// (Looked up again: the graph may have been read anew.)
			const RowRef now = FindRow(_choosing.node, _choosing.row);
			if (now.IsValid())
				ChooseOption(now, chosen);
		});
}

void GraphCanvas::PressButton(const RowRef& ref)
{
	const maxon::String label = _graph.GetRow(ref).label;
	cinema::StatusSetText(FormatString("Cycles Render: \"@\"...", label));
	const maxon::Result<void> result = _source->PressButton(_graph, ref);
	Edited(result, "the button of a node");
	if (result == maxon::FAILED)
		cinema::StatusSetText(FormatString("Cycles Render: \"@\": @", label, result.GetError().GetMessage()));
}

void GraphCanvas::ChooseOption(const RowRef& ref, maxon::Int chosen)
{
	const PanelRow before = _graph.GetRow(ref);
	maxon::BaseArray<maxon::Tuple<maxon::String, maxon::String>> options;
	iferr (SplitOptions(before.options, options))
		return;
	if (chosen < 0 || chosen >= options.GetCount())
		return;
	_graph.nodes[ref.node].rows[ref.row].text = options[chosen].first;
	StoreValue(ref, before);
}

void GraphCanvas::ShowContextMenu(const Hit& hit, cinema::Int32 x, cinema::Int32 y)
{
	const maxon::Int node = hit.at.node;
	if (node != NOTOK && !IsSelected(node))
	{
		SelectNode(node, 0);
		Redraw();
	}
	enum { ADD = FIRST_POPUP_ID, FRAME, REMOVE_WIRE, TYPE, CONNECT, EXPOSE, DUPLICATE, REMOVE, FOLDER, ENTER, LEAVE, DISSOLVE, SOLO, SIZE_1, SIZE_2, SIZE_3 };
	cinema::BaseContainer menu;
	auto line = [&menu]() { menu.InsData(0, maxon::String()); };
	menu.InsData(ADD, "Add Node..."_s);
	if (hit.part == PART::WIRE)
		menu.InsData(REMOVE_WIRE, "Remove Wire"_s);
	if (hit.at.IsValid() && CanType(_graph.GetRow(hit.at)))
		menu.InsData(TYPE, "Type Value..."_s);
	if (_selectedRows.GetCount() > 1)
		menu.InsData(CONNECT, "Connect Selected Values"_s);
	maxon::BaseArray<RowRef> rows;
	maxon::Int inputs = 0;
	maxon::Int outputs = 0;
	iferr (GetRows(hit.at, rows))
		return;
	for (const RowRef& row : rows)
	{
		const PanelRow& entry = _graph.GetRow(row);
		if (entry.socket == SOCKET::NONE || _graph.nodes[row.node].border)
			continue;
		++(entry.side == ROWSIDE::INPUT ? inputs : outputs);
	}
	if (_graph.folders.IsPopulated() && inputs + outputs > 0)
	{
		menu.InsData(EXPOSE, inputs && outputs ? "Connect to New Folder Inputs and Outputs"_s : inputs ? (inputs > 1 ? "Connect to New Folder Inputs"_s : "Connect to New Folder Input"_s) :
			outputs > 1 ? "Connect to New Folder Outputs"_s : "Connect to New Folder Output"_s);
	}
	if (node != NOTOK && !_graph.nodes[node].border)
	{
		line();
		menu.InsData(DUPLICATE, "Duplicate"_s);
		menu.InsData(REMOVE, "Delete"_s);
		menu.InsData(FOLDER, "Put into Folder"_s);
		if (_graph.nodes[node].folder)
		{
			menu.InsData(ENTER, "Open Folder"_s);
			menu.InsData(DISSOLVE, "Dissolve Folder"_s);
		}
		line();
		menu.InsData(SOLO, _graph.nodes[node].solo ? "Solo&c&"_s : "Solo"_s);
		const NODESIZE size = _graph.nodes[node].size;
		menu.InsData(SIZE_3, size == NODESIZE::FULL ? "All Values&c&"_s : "All Values"_s);
		menu.InsData(SIZE_2, size == NODESIZE::WIRED ? "Wired Values&c&"_s : "Wired Values"_s);
		menu.InsData(SIZE_1, size == NODESIZE::SMALL ? "Small&c&"_s : "Small"_s);
	}
	line();
	if (_graph.folders.IsPopulated())
		menu.InsData(LEAVE, "Leave Folder"_s);
	menu.InsData(FRAME, _selected.GetCount() > 1 ? "Frame Selected Nodes"_s : "Frame All"_s);
	AreaGuard guard(*this);
	const cinema::Int32 chosen = AskMenu(menu, false);
	if (!guard.IsAlive())
		return;
	switch (chosen)
	{
		case ADD: AddFromMenu(FromX(x), FromY(y), RowRef(), maxon::BaseArray<PanelWire>()); break;
		case FRAME: Frame(); break;
		case REMOVE_WIRE: RemoveWire(hit.wire); break;
		case TYPE: OpenField(hit.at, FindComponent(hit.at, x)); break;
		case CONNECT: ConnectSelected(); break;
		case EXPOSE: ExposeRows(rows); break;
		case DUPLICATE: DuplicateSelected(); break;
		case REMOVE: DeleteSelected(); break;
		case FOLDER: FolderSelected(); break;
		case ENTER: EnterFolder(node); break;
		case LEAVE: LeaveFolder(); break;
		case DISSOLVE: DissolveSelected(); break;
		case SOLO: ToggleSolo(node); break;
		case SIZE_1: Resize(node, NODESIZE::SMALL); break;
		case SIZE_2: Resize(node, NODESIZE::WIRED); break;
		case SIZE_3: Resize(node, NODESIZE::FULL); break;
		default: break;
	}
}

void GraphCanvas::OpenAddMenu()
{
	if (_source)
		AddFromMenu(FromX(GetWidth() * 0.5), FromY(GetHeight() * 0.5), RowRef(), maxon::BaseArray<PanelWire>());
}

void GraphCanvas::AddInMiddle(const maxon::String& id)
{
	if (!_source)
		return;
	NodeKeys made;
	const maxon::Result<void> result = _source->AddNode(_graph, id, maxon::Floor(FromX(GetWidth() * 0.5) - NODE_WIDTH * 0.5), maxon::Floor(FromY(GetHeight() * 0.4)), RowRef(), maxon::BaseArray<PanelWire>(), made);
	Edited(result, "adding the node", &made);
}

// Opens the menu of nodes, those with a socket for the wire from @p wireFrom when there is one, and adds the chosen one.
void GraphCanvas::AddFromMenu(maxon::Float x, maxon::Float y, const RowRef& wireFrom, const maxon::BaseArray<PanelWire>& remove)
{
	const SOCKET* match = nullptr;
	SOCKET socket = SOCKET::NONE;
	ROWSIDE side = ROWSIDE::INPUT;
	if (wireFrom.IsValid())
	{
		socket = _graph.GetRow(wireFrom).socket;
		match = &socket;
		side = _graph.GetRow(wireFrom).side == ROWSIDE::OUTPUT ? ROWSIDE::INPUT : ROWSIDE::OUTPUT;
	}
	maxon::BaseArray<AddableNode> nodes;
	iferr (_source->GetAddable(match, side, nodes))
		return;
	cinema::BaseContainer menu;
	for (maxon::Int tag = 0; tag < maxon::Int(NODETAG::COUNT); ++tag)
	{
		cinema::BaseContainer submenu;
		submenu.InsData(1, GetTagName(NODETAG(tag)));   // the submenu's own title
		maxon::Bool any = false;
		for (maxon::Int i = 0; i < nodes.GetCount(); ++i)
		{
			if (maxon::Int(nodes[i].tag) != tag)
				continue;
			submenu.InsData(FIRST_POPUP_ID + cinema::Int32(i), nodes[i].label);
			any = true;
		}
		if (any)
			menu.InsData(cinema::Int32(tag) + 1, submenu);
	}
	AreaGuard guard(*this);
	const maxon::Int chosen = AskMenu(menu, true) - FIRST_POPUP_ID;
	if (!guard.IsAlive() || chosen < 0 || chosen >= nodes.GetCount())
		return;
	// Beside the wire's end, so that the wire's socket comes near it.
	const maxon::Float left = wireFrom.IsValid() && side == ROWSIDE::OUTPUT ? x - NODE_WIDTH : x;
	NodeKeys made;
	const maxon::Result<void> result = _source->AddNode(_graph, nodes[chosen].id, maxon::Floor(left), maxon::Floor(y), wireFrom, remove, made);
	Edited(result, "adding the node", &made);
}

// ---- Values chosen and typed -----------------------------------------------------------------------------------------

// Cinema 4D's colour dialog. The material holds light, linear numbers of the render space; the dialog shows and gives what it
// is handed as a screen shows it, so the sRGB curve goes on before and off after.
void GraphCanvas::ChooseColor(const RowRef& ref)
{
	const PanelRow before = _graph.GetRow(ref);
	cinema::Vector color = LinearToShown(before.vector);
	AreaGuard guard(*this);
	const maxon::Bool chosen = !_script && cinema::GeChooseColor(&color, 0);
	if (!guard.IsAlive() || !chosen)
		return;
	_graph.nodes[ref.node].rows[ref.row].vector = ShownToLinear(color);
	StoreValue(ref, before);
}

maxon::Bool GraphCanvas::CanType(const PanelRow& row)
{
	return (row.control == CONTROL::NUMBER || row.control == CONTROL::VECTOR || row.control == CONTROL::TEXT) && !row.shownOnly && row.side != ROWSIDE::OUTPUT &&
		!(row.side == ROWSIDE::INPUT && row.wired);
}

maxon::Int GraphCanvas::FindComponent(const RowRef& ref, maxon::Float x) const
{
	if (_graph.GetRow(ref).control != CONTROL::VECTOR)
		return 0;
	for (maxon::Int i = 2; i > 0; --i)
	{
		if (FromX(x) >= GetComponentRect(_graph.nodes[ref.node], _layouts[ref.node], ref.row, i).x1)
			return i;
	}
	return 0;
}

static maxon::String NumberText(maxon::Float value, maxon::Bool whole)
{
	if (whole)
		return maxon::String::IntToString(maxon::Int(value));
	// As short as it is exact enough: no zeros at the end.
	maxon::String text = maxon::String::FloatToString(value, -1, 5);
	maxon::Int length = text.GetLength();
	maxon::Int point = 0;
	if (!text.Find("."_s, &point))
		return text;
	while (length > point + 2 && text[length - 1] == '0')
		--length;
	return text.GetPart(0, length);
}

// A number, or a formula Cinema 4D's own fields take ("1/3"); a comma counts as the point. False: neither.
static maxon::Bool ReadNumber(const maxon::String& text, maxon::Float& value)
{
	maxon::String number = text;
	iferr (number.Replace(","_s, "."_s))
		return false;
	cinema::AutoAlloc<cinema::Parser> parser;
	cinema::Int32 error = 0;
	cinema::Float result = 0.0;
	if (!parser || number.IsEmpty() || !parser->Eval(number, &error, &result) || error != 0 || !(maxon::Abs(result) < maxon::LIMIT<maxon::Float>::MAX))
		return false;
	value = result;
	return true;
}

// The canvas whose next field is about to open (OpenNextField): by then the panel may be gone.
static GraphCanvas* g_typing = nullptr;

GraphCanvas::~GraphCanvas()
{
	if (g_typing == this)
		g_typing = nullptr;
	DeleteObj(_source);
	cinema::BaseBitmap::Free(_preview);
}

void GraphCanvas::OpenField(const RowRef& ref, maxon::Int component)
{
	const PanelRow& row = _graph.GetRow(ref);
	if (!CanType(row))
		return;
	_typing.node = _graph.nodes[ref.node].key;
	_typing.row = row.id;
	_typing.component = component;
	if (_script || _answer.IsPopulated())
	{
		CloseField(_answer);
		return;
	}
	const maxon::String text = row.control == CONTROL::TEXT ? row.text : NumberText(row.control == CONTROL::VECTOR ? row.vector[component] : row.number, row.whole);
	const NodeLayout& layout = _layouts[ref.node];
	const WidgetRect box = ToPixels(row.control == CONTROL::VECTOR ? GetComponentRect(_graph.nodes[ref.node], layout, ref.row, component) : GetRowRect(_graph.nodes[ref.node], layout, ref.row));
	cinema::Int32 x = box.x1;
	cinema::Int32 y = box.y1;
	Local2Screen(&x, &y);
	_field.Show(x, y, maxon::Max(box.GetWidth(), cinema::Int32(60)), maxon::Max(box.GetHeight(), cinema::Int32(18)), text, [this](TYPED how, const maxon::String& typed)
		{
			if (how == TYPED::CANCELLED)
				return;
			CloseField(typed);
			if (how != TYPED::DONE)
				OpenNextField(how == TYPED::NEXT ? 1 : -1);
		});
}

// The field is closed with @p text: into the value it was over, which is looked up again.
void GraphCanvas::CloseField(const maxon::String& text)
{
	const RowRef ref = FindRow(_typing.node, _typing.row);
	if (!ref.IsValid() || !CanType(_graph.GetRow(ref)))
		return;
	const PanelRow before = _graph.GetRow(ref);
	PanelRow& row = _graph.nodes[ref.node].rows[ref.row];
	if (row.control == CONTROL::TEXT)
	{
		row.text = text;
	}
	else
	{
		maxon::Float value = 0.0;
		if (!ReadNumber(text, value))
		{
			Say("this is no number; the value stays.");
			return;
		}
		if (row.control == CONTROL::VECTOR)
			row.vector[_typing.component] = value;
		else
			row.number = row.whole ? maxon::Floor(value + 0.5) : value;
	}
	StoreValue(ref, before);
}

// Opens the field of the next value of the node that can be typed, a vector's next component first. A moment later: the closed
// field's own window is still going away.
void GraphCanvas::OpenNextField(maxon::Int direction)
{
	RowRef ref = FindRow(_typing.node, _typing.row);
	if (!ref.IsValid())
		return;
	maxon::Int component = _typing.component + direction;
	if (_graph.GetRow(ref).control != CONTROL::VECTOR || component < 0 || component > 2)
	{
		const maxon::Int count = _graph.nodes[ref.node].rows.GetCount();
		for (ref.row += direction; ref.row >= 0 && ref.row < count; ref.row += direction)
		{
			if (_layouts[ref.node].shown[ref.row] && CanType(_graph.GetRow(ref)))
				break;
		}
		if (ref.row < 0 || ref.row >= count)
			return;
		component = direction < 0 && _graph.GetRow(ref).control == CONTROL::VECTOR ? 2 : 0;
	}
	_typing.row = _graph.GetRow(ref).id;
	_typing.component = component;
	g_typing = this;
	iferr (maxon::JobRef job = maxon::JobRef::Create([]()
		{
			GraphCanvas* const canvas = g_typing;
			g_typing = nullptr;
			const RowRef next = canvas ? canvas->FindRow(canvas->_typing.node, canvas->_typing.row) : RowRef();
			if (next.IsValid())
				canvas->OpenField(next, canvas->_typing.component);
		}))
	{
		g_typing = nullptr;
		return;
	}
	job.Enqueue(maxon::JobQueueRef::GetMainThreadQueue());
}

// ---- Keys and drops --------------------------------------------------------------------------------------------------

maxon::Bool GraphCanvas::HandleKey(const cinema::BaseContainer& msg)
{
	if (!_source)
		return false;
	switch (msg.GetInt32(cinema::BFM_INPUT_CHANNEL))
	{
		case cinema::KEY_DELETE:
		case cinema::KEY_BACKSPACE:
			// Answered also when nothing is selected: passed on it would delete the material.
			if (_selected.IsPopulated())
				DeleteSelected();
			return true;
		case cinema::KEY_UP:
			StepWires(-1);
			return true;
		case cinema::KEY_DOWN:
			StepWires(1);
			return true;
		default:
			return false;
	}
}

void GraphCanvas::DropThings(const cinema::AtomArray& things, cinema::Int32 x, cinema::Int32 y)
{
	if (!_source)
		return;
	NodeKeys made;
	const maxon::Result<void> result = _source->Drop(_graph, things, maxon::Floor(FromX(x)), maxon::Floor(FromY(y)), made);
	Edited(result, "making a node for what was dropped", &made);
}

void GraphCanvas::DropFiles(const maxon::BaseArray<maxon::Url>& files, cinema::Int32 x, cinema::Int32 y)
{
	if (!_source)
		return;
	const PictureTarget target = FindPictureTarget(x, y);
	// The first new node where the picture was dropped, or left of the input it is wired to at its height, or below the node that took one.
	maxon::Float left = maxon::Floor(FromX(x));
	maxon::Float top = maxon::Floor(FromY(y));
	maxon::Int columns = 1;
	if (target.node != NOTOK)
	{
		left = _graph.nodes[target.node].x;
		top = _graph.nodes[target.node].y + _layouts[target.node].height + 60.0;
	}
	else if (target.input.IsValid())
	{
		PICTUREUSE use = PICTUREUSE::COLOR;
		FindPictureUse(_graph.nodes[target.input.node], _graph.GetRow(target.input), use);
		columns = use == PICTUREUSE::NORMAL || use == PICTUREUSE::DISPLACEMENT ? 2 : 1;
		left = _graph.nodes[target.input.node].x - NODE_COLUMN * maxon::Float(columns);
		top = maxon::Floor(GetSocketPoint(_graph.nodes[target.input.node], _layouts[target.input.node], target.input.row).y - NODE_BAR - NODE_PADDING - NODE_ROW * 0.5);
	}
	const maxon::Bool clear = target.node != NOTOK || target.input.IsValid();
	maxon::BaseArray<maxon::Vector2d> places;
	for (maxon::Int i = 0; i < files.GetCount(); ++i)
	{
		const maxon::Vector2d wanted(left, top + maxon::Float(i) * NODE_ROOM);
		iferr (places.Append(clear ? FindRoom(wanted.x, wanted.y, i ? 1 : columns, places) : wanted))
			return;
	}
	NodeKeys made;
	const maxon::Result<void> result = _source->DropFiles(_graph, files, target, places, made);
	Edited(result, target.node != NOTOK ? "replacing the picture" : "making a node for the dropped picture", &made);
}

PictureTarget GraphCanvas::FindPictureTarget(cinema::Int32 x, cinema::Int32 y) const
{
	PictureTarget target;
	const Hit hit = FindHit(x, y);
	if (hit.at.node == NOTOK)
		return target;
	const PanelNode& node = _graph.nodes[hit.at.node];
	PICTUREUSE use = PICTUREUSE::COLOR;
	// A node with a picture takes it wherever it lands, another one only on an input.
	if (node.picture)
		target.node = hit.at.node;
	else if (hit.at.IsValid() && node.size != NODESIZE::SMALL && FindPictureUse(node, _graph.GetRow(hit.at), use))
		target.input = hit.at;
	return target;
}

maxon::Vector2d GraphCanvas::FindRoom(maxon::Float x, maxon::Float y, maxon::Int columns, const maxon::BaseArray<maxon::Vector2d>& taken) const
{
	static const maxon::Float SPACE = 20.0;
	// (Each turn goes below one node at least: it ends.)
	for (maxon::Int turn = 0; turn <= _graph.nodes.GetCount() + taken.GetCount(); ++turn)
	{
		const UnitRect wanted = { x - SPACE, y - NODE_TITLE - SPACE, x + NODE_COLUMN * maxon::Float(columns - 1) + NODE_WIDTH + SPACE, y + NODE_ROOM - NODE_TITLE };
		maxon::Float below = y;
		for (maxon::Int i = 0; i < _graph.nodes.GetCount(); ++i)
		{
			UnitRect box = GetNodeRect(_graph.nodes[i], _layouts[i]);
			box.y1 -= NODE_TITLE;
			if (box.Touches(wanted))
				below = maxon::Max(below, box.y2 + NODE_TITLE + 2.0 * SPACE);
		}
		for (const maxon::Vector2d& place : taken)
		{
			if (UnitRect{ place.x, place.y, place.x + NODE_WIDTH, place.y + NODE_ROOM - 2.0 * NODE_TITLE }.Touches(wanted))
				below = maxon::Max(below, place.y + NODE_ROOM);
		}
		if (below == y)
			break;
		y = below;
	}
	return maxon::Vector2d(x, maxon::Floor(y));
}

void GraphCanvas::ShowDrop(maxon::Bool dragged, cinema::Int32 x, cinema::Int32 y)
{
	const PictureTarget target = dragged ? FindPictureTarget(x, y) : PictureTarget();
	if (target.node == _drop.node && target.input == _drop.input)
		return;
	_drop = target;
	Redraw();
}

// The files a drag brings: from the Asset Browser any number, each with its Url; from the Explorer or another window of
// Cinema 4D what GetDnDFilename() makes of it.
static maxon::Result<void> ReadDraggedFiles(const cinema::BaseContainer& msg, cinema::Int32 type, const void* object, maxon::Bool load, maxon::BaseArray<maxon::Url>& files)
{
	iferr_scope;
	if (type == DRAGTYPE_ASSET)
	{
		for (const maxon::DndAsset& asset : static_cast<const maxon::DragAndDropDataAssetArray*>(object)->GetAssetDescriptions())
		{
			if (asset.second.IsPopulated())
			{
				files.Append(asset.second) iferr_return;
			}
		}
		if (files.IsPopulated())
			return maxon::OK;
	}
	// (Several files from the Explorer: how they come is not documented and not tried; one name on each line is taken apart, and
	// otherwise the first file counts.)
	maxon::BaseArray<maxon::String> names;
	cinema::GetDnDFilename(msg, type, object, false, load, load).GetString().Split("\n"_s, true, names) iferr_return;
	for (const maxon::String& name : names)
	{
		files.Append(cinema::MaxonConvert(cinema::Filename(name), cinema::MAXONCONVERTMODE::NONE)) iferr_return;
	}
	return maxon::OK;
}

maxon::Bool GraphCanvas::HandleDrop(const cinema::BaseContainer& msg)
{
	cinema::Int32 type = 0;
	void* object = nullptr;
	if (msg.GetInt32(cinema::BFM_DRAG_LOST) || msg.GetInt32(cinema::BFM_DRAG_ESC) || msg.GetInt32(cinema::BFM_DRAG_FINISHED))
		ShowDrop(false);
	if (!_source || msg.GetInt32(cinema::BFM_DRAG_LOST) || msg.GetInt32(cinema::BFM_DRAG_ESC) || !CheckDropArea(msg, true, true) || !GetDragObject(msg, &type, &object) || !object)
		return false;
	const maxon::Bool finished = msg.GetInt32(cinema::BFM_DRAG_FINISHED) != 0;
	cinema::Int32 x = 0;
	cinema::Int32 y = 0;
	GetDragPosition(msg, &x, &y);
	if (type == cinema::DRAGTYPE_ATOMARRAY)
	{
		if (!finished)
			return SetDragDestination(cinema::MOUSE_INSERTCOPY);
		DropThings(*static_cast<const cinema::AtomArray*>(object), x, y);
		return true;
	}
	maxon::BaseArray<maxon::Url> files;
	if (type == DRAGTYPE_ASSET || type == cinema::DRAGTYPE_FILES || type == cinema::DRAGTYPE_FILENAME_IMAGE || type == cinema::DRAGTYPE_FILENAME_OTHER || type == cinema::DRAGTYPE_FILENAME_SCENE)
	{
		iferr (ReadDraggedFiles(msg, type, object, finished, files))
			files.Reset();
	}
	if (files.IsEmpty())
		return SetDragDestination(cinema::MOUSE_FORBIDDEN);
	if (!finished)
	{
		ShowDrop(true, x, y);
		return SetDragDestination(cinema::MOUSE_INSERTCOPY);
	}
	DropFiles(files, x, y);
	return true;
}

} // namespace cyclesrender
