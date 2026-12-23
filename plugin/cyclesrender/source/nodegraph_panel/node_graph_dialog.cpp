// SPDX-License-Identifier: Apache-2.0
// The node graph panel's window (node_graph_dialog.h). Reading order: the toolbar, the window, the command.

#include "c4d.h"
#include "c4d_colors.h"
#include "c4d_commanddata.h"
#include "c4d_gui.h"
#include "c4d_resource.h"
#include "c4d_symbols.h"
#include "maxon/configuration.h"

#include "../ids.h"
#include "../sdk_compat.h"
#include "graph_canvas.h"
#include "material_graph.h"
#include "node_graph_dialog.h"
#include "panel_measurement.h"

MAXON_CONFIGURATION_STRING(g_cyclesRenderNodeGraphMeasure, "", maxon::CONFIGURATION_CATEGORY::DEVELOPMENT,
	"Cycles Render: a folder. Cinema 4D opens the node graph panel at its start, measures its drawing, tries its gestures, writes the results there and quits.");

namespace cyclesrender
{

enum
{
	ID_AREA_TOOLBAR = 1000,
	ID_AREA_CANVAS,

	ID_MENU_FRAME = 2000,
	ID_MENU_MINIMAP,
	ID_MENU_ADD,
	ID_MENU_FOLDER,
	ID_MENU_CONNECT,
	ID_MENU_DUPLICATE,
	ID_MENU_DELETE,
	ID_MENU_DISSOLVE,
	ID_MENU_ENTER,
	ID_MENU_LEAVE,
	ID_MENU_SOLO,
	ID_MENU_SIZE_SMALL,
	ID_MENU_SIZE_WIRED,
	ID_MENU_SIZE_FULL,

	ID_MENU_NODE = 3000		///< the kinds of node of the menu "Add", in the order of GetAddableCyclesNodes()
};

// The timer looks this often whether another material is active or the graph was changed elsewhere.
static const cinema::Int32 TIMER_MILLISECONDS = 250;
// The material's small picture is no part of an edit. It is fetched when another material is shown, and after a change so many ticks
// after the last one: once nothing has changed for a second and a half, and later again, since Cinema 4D has it made in the background.
static const maxon::Int PICTURE_TICKS[] = { 6, 10, 16, 28, 60 };
// Ticks before a measurement starts: Cinema 4D's own windows are up by then.
static const maxon::Int MEASURE_TICKS = 24;

static const maxon::Char* const NOTHING_SHOWN = "Select a Cycles material to see its nodes.";

// The toolbar's buttons.
static const maxon::Int BUTTON_ADD = 0;
static const maxon::Int BUTTON_FOLDER = 1;
static const maxon::Int BUTTON_CONNECT = 2;
static const maxon::Int BUTTON_FRAME = 3;
static const maxon::Int BUTTON_MINIMAP = 4;
static const maxon::Int BUTTON_COUNT = 5;

//----------------------------------------------------------------------------------------
/// The toolbar as the mockup has it: buttons with an icon and a name at the left, icons alone at the right. Drawn, since
/// Cinema 4D's buttons have either a picture or a text.
//----------------------------------------------------------------------------------------
class GraphToolbar : public WidgetArea
{
public:
	GraphToolbar()
	{
		// The picture of the same button in the IPR's window (ipr/ipr_dialog.cpp).
		const cinema::Filename file = cinema::GeGetPluginResourcePath() + cinema::Filename("icons"_s) + cinema::Filename("frame.png"_s);
		if (_frame && _frame->Init(file) != cinema::IMAGERESULT::OK)
			_frame->FlushAll();
	}

	virtual maxon::Bool SetValue(const maxon::String& text, maxon::Bool several) override { return false; }

	virtual cinema::Bool GetMinSize(cinema::Int32& w, cinema::Int32& h) override
	{
		w = 100;
		h = HEIGHT;
		return true;
	}

	virtual void DrawMsg(cinema::Int32 x1, cinema::Int32 y1, cinema::Int32 x2, cinema::Int32 y2, const cinema::BaseContainer& msg) override
	{
		OffScreenOn();
		DrawBox({ 0, 0, GetWidth(), GetHeight() }, COLOR_BG);
		for (maxon::Int i = 0; i < BUTTON_COUNT; ++i)
		{
			const WidgetRect box = GetButton(i);
			DrawSetPen(i == BUTTON_MINIMAP && _minimap ? maxon::Vector(0.26, 0.29, 0.5) : maxon::Vector(i == _under ? 0.32 : 0.23));
			DrawRectangle(box.x1, box.y1, box.x2 - 1, box.y2 - 1);
			DrawSetPen(maxon::Vector(0.85));
			DrawIcon(i, box);
			if (i < BUTTON_FRAME)
				DrawLabel({ box.x1 + 28, box.y1, box.x2, box.y2 }, GetName(i), COLOR_TEXT);
		}
	}

	virtual cinema::Bool InputEvent(const cinema::BaseContainer& msg) override
	{
		if (msg.GetInt32(cinema::BFM_INPUT_DEVICE) != cinema::BFM_INPUT_MOUSE || msg.GetInt32(cinema::BFM_INPUT_CHANNEL) != cinema::BFM_INPUT_MOUSELEFT)
			return false;
		cinema::Int32 x = 0;
		cinema::Int32 y = 0;
		GetMouse(msg, x, y);
		const maxon::Int button = FindButton(x, y);
		if (button == NOTOK)
			return true;
		cinema::BaseContainer action(cinema::BFM_ACTION);
		action.SetInt32(cinema::BFM_ACTION_ID, GetId());
		action.SetInt32(cinema::BFM_ACTION_VALUE, cinema::Int32(button));
		SendParentMessage(action);
		return true;
	}

	virtual cinema::Int32 Message(const cinema::BaseContainer& msg, cinema::BaseContainer& result) override
	{
		if (msg.GetId() == cinema::BFM_GETCURSORINFO)
		{
			cinema::Int32 x = msg.GetInt32(cinema::BFM_DRAG_SCREENX);
			cinema::Int32 y = msg.GetInt32(cinema::BFM_DRAG_SCREENY);
			Screen2Local(&x, &y);
			SetUnder(FindButton(x, y));
			result.SetId(cinema::BFM_GETCURSORINFO);
			if (_under != NOTOK)
				result.SetString(cinema::RESULT_BUBBLEHELP, GetHelp(_under));
			return true;
		}
		if (msg.GetId() == cinema::BFM_CURSORINFO_REMOVE)
			SetUnder(NOTOK);
		return WidgetArea::Message(msg, result);
	}

	void SetMinimap(maxon::Bool shown)
	{
		_minimap = shown;
		Redraw();
	}

private:
	static const cinema::Int32 HEIGHT = 36;

	static maxon::String GetName(maxon::Int button)
	{
		static const maxon::Char* const NAMES[BUTTON_COUNT] = { "Add", "Folder", "Connect", "Show all nodes", "Overview" };
		return maxon::String(NAMES[button]);
	}

	static maxon::String GetHelp(maxon::Int button)
	{
		static const maxon::Char* const HELP[BUTTON_COUNT] = { "Adds a node", "Puts the selected nodes into a folder", "Wires the selected values with each other", "Shows all nodes, or the selected ones", "Overview" };
		return maxon::String(HELP[button]);
	}

	WidgetRect GetButton(maxon::Int button) const
	{
		static const cinema::Int32 LEFT[BUTTON_FRAME] = { 4, 71, 170 };
		static const cinema::Int32 WIDTH[BUTTON_FRAME] = { 62, 72, 86 };
		if (button < BUTTON_FRAME)
			return { LEFT[button], 6, LEFT[button] + WIDTH[button], 30 };
		const cinema::Int32 x = GetWidth() - (button == BUTTON_FRAME ? 76 : 36);
		return { x, 3, x + 30, 33 };
	}

	maxon::Int FindButton(cinema::Int32 x, cinema::Int32 y) const
	{
		for (maxon::Int i = 0; i < BUTTON_COUNT; ++i)
		{
			if (GetButton(i).Contains(x, y))
				return i;
		}
		return NOTOK;
	}

	void SetUnder(maxon::Int button)
	{
		if (button == _under)
			return;
		_under = button;
		Redraw();
	}

	// The icon in the pen's colour, in the middle of a square at the button's left.
	void DrawIcon(maxon::Int button, const WidgetRect& box)
	{
		const cinema::Int32 x = box.x1 + (button < BUTTON_FRAME ? 14 : 15);
		const cinema::Int32 y = (box.y1 + box.y2) / 2;
		switch (button)
		{
			case BUTTON_ADD:
				DrawLine(x - 5, y, x + 5, y, 1.5);
				DrawLine(x, y - 5, x, y + 5, 1.5);
				break;
			case BUTTON_FOLDER:
				DrawFolderIcon(*this, maxon::Vector2d(x, y));
				break;
			case BUTTON_CONNECT:
			{
				const cinema::BezierPoint curve(maxon::Vector2d(x - 5.0, y - 5.0), maxon::Vector2d(x + 5.0, y - 5.0), maxon::Vector2d(x + 5.0, y + 5.0));
				DrawBezierLine(maxon::Vector2d(x - 5.0, y + 5.0), maxon::Block<const cinema::BezierPoint>(&curve, 1), false, 1.5);
				DrawRectangle(x - 7, y + 3, x - 3, y + 7);
				DrawRectangle(x + 3, y + 3, x + 7, y + 7);
				DrawRectangle(x - 2, y - 7, x + 2, y - 3);
				break;
			}
			case BUTTON_FRAME:
				if (_frame && _frame->GetBw() > 0)
					DrawBitmap(_frame, x - 12, y - 12, 24, 24, 0, 0, _frame->GetBw(), _frame->GetBh(), cinema::BMP_NORMALSCALED | cinema::BMP_ALLOWALPHA | cinema::BMP_TRANSPARENTALPHA);
				break;
			default:
			{
				const maxon::Vector2d outline[8] = { maxon::Vector2d(x - 8.0, y - 5.0), maxon::Vector2d(x - 3.0, y - 7.0), maxon::Vector2d(x + 3.0, y - 5.0), maxon::Vector2d(x + 8.0, y - 7.0), maxon::Vector2d(x + 8.0, y + 5.0), maxon::Vector2d(x + 3.0, y + 7.0),
					maxon::Vector2d(x - 3.0, y + 5.0), maxon::Vector2d(x - 8.0, y + 7.0) };
				DrawPolyLine(maxon::Block<const maxon::Vector2d>(outline, 8), true, 1.5);
				DrawLine(x - 3, y - 7, x - 3, y + 5, 1.5);
				DrawLine(x + 3, y - 5, x + 3, y + 7, 1.5);
				break;
			}
		}
	}

	cinema::AutoAlloc<cinema::BaseBitmap> _frame;	///< the icon of "Show all nodes"
	maxon::Int _under = NOTOK;			///< the button under the mouse
	maxon::Bool _minimap = true;		///< the last button is on
};

//----------------------------------------------------------------------------------------
/// The window. It follows the active material and hands the canvas its graph.
//----------------------------------------------------------------------------------------
class NodeGraphDialog : public cinema::GeDialog
{
public:
	virtual cinema::Bool CreateLayout() override;
	virtual cinema::Bool InitValues() override;
	virtual cinema::Bool Command(cinema::Int32 id, const cinema::BaseContainer& msg) override;
	virtual cinema::Bool CoreMessage(cinema::Int32 id, const cinema::BaseContainer& msg) override;
	virtual void Timer(const cinema::BaseContainer& msg) override;

	/// Measures into @p folder as soon as Cinema 4D is up, then quits it.
	void Measure(const maxon::String& folder) { _measureFolder = folder; }

private:
	void Follow();
	void FetchPicture(cinema::BaseMaterial* material);
	void BuildMenu();
	void SetMinimap(maxon::Bool shown);
	void CommandOnSelection(cinema::Int32 id);

	GraphToolbar _toolbar;
	GraphCanvas _canvas;
	MaterialGraph* _source = nullptr;						///< what the canvas shows and owns; nullptr: nothing
	maxon::BaseArray<AddableNode> _addable;			///< of the menu "Add"
	maxon::Bool _shown = false;									///< Follow() has run once
	maxon::Int _quietTicks = 0;									///< since the last change
	maxon::Int _ticks = 0;
	maxon::String _measureFolder;
	maxon::Bool _busy = false;									///< a step of the measurement runs
};

void NodeGraphDialog::BuildMenu()
{
	MenuFlushAll();
	MenuSubBegin("View"_s);
	MenuAddString(ID_MENU_FRAME, "Show All Nodes"_s);
	MenuAddString(ID_MENU_MINIMAP, _canvas.HasMinimap() ? "Overview&c&"_s : "Overview"_s);
	MenuAddSeparator();
	MenuAddString(ID_MENU_LEAVE, "Leave Folder"_s);
	MenuSubEnd();
	MenuSubBegin("Add"_s);
	MenuAddString(ID_MENU_ADD, "Search..."_s);
	MenuAddSeparator();
	for (maxon::Int tag = 0; tag < maxon::Int(NODETAG::COUNT); ++tag)
	{
		maxon::Bool open = false;
		for (maxon::Int i = 0; i < _addable.GetCount(); ++i)
		{
			if (maxon::Int(_addable[i].tag) != tag)
				continue;
			if (!open)
				MenuSubBegin(GetTagName(NODETAG(tag)));
			open = true;
			MenuAddString(ID_MENU_NODE + cinema::Int32(i), _addable[i].label);
		}
		if (open)
			MenuSubEnd();
	}
	MenuSubEnd();
	MenuSubBegin("Node"_s);
	MenuAddString(ID_MENU_CONNECT, "Connect Selected Values"_s);
	MenuAddSeparator();
	MenuAddString(ID_MENU_DUPLICATE, "Duplicate"_s);
	MenuAddString(ID_MENU_DELETE, "Delete"_s);
	MenuAddSeparator();
	MenuAddString(ID_MENU_FOLDER, "Put into Folder"_s);
	MenuAddString(ID_MENU_ENTER, "Open Folder"_s);
	MenuAddString(ID_MENU_DISSOLVE, "Dissolve Folder"_s);
	MenuAddSeparator();
	MenuAddString(ID_MENU_SOLO, "Solo"_s);
	MenuAddString(ID_MENU_SIZE_FULL, "Size: All Values"_s);
	MenuAddString(ID_MENU_SIZE_WIRED, "Size: Wired Values"_s);
	MenuAddString(ID_MENU_SIZE_SMALL, "Size: Small"_s);
	MenuSubEnd();
	MenuFinished();
}

cinema::Bool NodeGraphDialog::CreateLayout()
{
	SetTitle("Cycles Render - Node Graph"_s);
	if (_addable.IsEmpty())
		GetAddableCyclesNodes(nullptr, ROWSIDE::INPUT, _addable) iferr_ignore("The menu then has only the search.");
	BuildMenu();
	GroupBegin(0, cinema::BFH_SCALEFIT | cinema::BFV_SCALEFIT, 1, 0, maxon::String(), 0);
	GroupSpace(0, 0);
	cinema::C4DGadget* const toolbar = AddUserArea(ID_AREA_TOOLBAR, cinema::BFH_SCALEFIT, 0, 0);
	if (toolbar)
		AttachUserArea(_toolbar, toolbar);
	cinema::C4DGadget* const canvas = AddUserArea(ID_AREA_CANVAS, cinema::BFH_SCALEFIT | cinema::BFV_SCALEFIT, 0, 0);
	if (canvas)
		AttachUserArea(_canvas, canvas, cinema::USERAREAFLAGS::TABSTOP | AREA_HANDLES_FOCUS);
	GroupEnd();
	return true;
}

cinema::Bool NodeGraphDialog::InitValues()
{
	Follow();
	SetTimer(TIMER_MILLISECONDS);
	return true;
}

// Shows the active material's graph, or reads it again when it was changed.
void NodeGraphDialog::Follow()
{
	// (The checks give the canvas graphs of their own, and it frees the one from here.)
	if (_source != _canvas.GetSource())
	{
		_source = nullptr;
		_shown = false;
	}
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	cinema::BaseMaterial* material = doc ? doc->GetActiveMaterial() : nullptr;
	if (!HasCyclesGraph(material))
		material = nullptr;
	// (Asked of the source, which follows a link: an undo puts another object with the same content in the material's place.)
	if (!_shown || material != (_source ? _source->GetMaterial() : nullptr))
	{
		_shown = true;
		_source = nullptr;
		if (material)
		{
			iferr (_source = NewObj(MaterialGraph, material))
				_source = nullptr;
		}
		_canvas.SetSource(_source, maxon::String(NOTHING_SHOWN));
		// (The picture is the material's own: it is copied, never freed.)
		_canvas.SetPreview(material ? material->GetPreview(0) : nullptr);
		_quietTicks = 0;
	}
	else
	{
		_canvas.Refresh(false);
	}
}

// One tick more without a change: at some of them the small picture of @p material is fetched.
void NodeGraphDialog::FetchPicture(cinema::BaseMaterial* material)
{
	++_quietTicks;
	for (const maxon::Int tick : PICTURE_TICKS)
	{
		if (material && tick == _quietTicks)
			_canvas.SetPreview(material->GetPreview(0));
	}
}

void NodeGraphDialog::Timer(const cinema::BaseContainer& msg)
{
	++_ticks;
	if (_measureFolder.IsPopulated())
	{
		if (_ticks < MEASURE_TICKS)
			return;
		// (A tick inside a tick: a dialog that waits lets the timer run.)
		if (_busy)
			return;
		_busy = true;
		const cinema::BaseDocument* const doc = cinema::GetActiveDocument();
		FetchPicture(doc ? const_cast<cinema::BaseDocument*>(doc)->GetActiveMaterial() : nullptr);
		MeasurePanel(_canvas, _measureFolder, [this]() { Follow(); });
		_busy = false;
		return;
	}
	Follow();
	FetchPicture(_source ? _source->GetMaterial() : nullptr);
}

cinema::Bool NodeGraphDialog::CoreMessage(cinema::Int32 id, const cinema::BaseContainer& msg)
{
	if (id == EVMSG_CHANGE)
	{
		if (_measureFolder.IsEmpty() || IsSessionPlayed())
			Follow();
		_quietTicks = 0;
	}
	return cinema::GeDialog::CoreMessage(id, msg);
}

void NodeGraphDialog::SetMinimap(maxon::Bool shown)
{
	_canvas.SetMinimap(shown);
	_toolbar.SetMinimap(shown);
	MenuInitString(ID_MENU_MINIMAP, true, shown);
}

void NodeGraphDialog::CommandOnSelection(cinema::Int32 id)
{
	switch (id)
	{
		case ID_MENU_CONNECT: _canvas.ConnectSelected(); break;
		case ID_MENU_DUPLICATE: _canvas.DuplicateSelected(); break;
		case ID_MENU_DELETE: _canvas.DeleteSelected(); break;
		case ID_MENU_FOLDER: _canvas.FolderSelected(); break;
		case ID_MENU_DISSOLVE: _canvas.DissolveSelected(); break;
		case ID_MENU_ENTER: _canvas.EnterSelected(); break;
		case ID_MENU_LEAVE: _canvas.LeaveFolder(); break;
		case ID_MENU_SOLO: _canvas.SoloSelected(); break;
		case ID_MENU_SIZE_SMALL: _canvas.ResizeSelected(NODESIZE::SMALL); break;
		case ID_MENU_SIZE_WIRED: _canvas.ResizeSelected(NODESIZE::WIRED); break;
		case ID_MENU_SIZE_FULL: _canvas.ResizeSelected(NODESIZE::FULL); break;
		default: break;
	}
}

cinema::Bool NodeGraphDialog::Command(cinema::Int32 id, const cinema::BaseContainer& msg)
{
	if (id == ID_AREA_TOOLBAR)
	{
		static const cinema::Int32 COMMANDS[BUTTON_COUNT] = { ID_MENU_ADD, ID_MENU_FOLDER, ID_MENU_CONNECT, ID_MENU_FRAME, ID_MENU_MINIMAP };
		id = COMMANDS[msg.GetInt32(cinema::BFM_ACTION_VALUE)];
	}
	switch (id)
	{
		case ID_MENU_ADD: _canvas.OpenAddMenu(); break;
		case ID_MENU_FRAME: _canvas.Frame(); break;
		case ID_MENU_MINIMAP: SetMinimap(!_canvas.HasMinimap()); break;
		default:
			if (id >= ID_MENU_NODE && id < ID_MENU_NODE + _addable.GetCount())
				_canvas.AddInMiddle(_addable[id - ID_MENU_NODE].id);
			else if (_source)
				CommandOnSelection(id);
			break;
	}
	return true;
}

// ---- The command -----------------------------------------------------------------------------------------------------

static NodeGraphDialog* g_dialog = nullptr;

static NodeGraphDialog* GetDialog()
{
	if (!g_dialog)
	{
		iferr (g_dialog = NewObj(NodeGraphDialog))
			g_dialog = nullptr;
	}
	return g_dialog;
}

class NodeGraphCommand : public cinema::CommandData
{
public:
	virtual cinema::Bool Execute(cinema::BaseDocument* doc, cinema::GeDialog* parentManager) override
	{
		OpenNodeGraphDialog();
		return true;
	}

	virtual cinema::Bool RestoreLayout(void* secret) override
	{
		NodeGraphDialog* const dialog = GetDialog();
		return dialog && dialog->RestoreLayout(ID_NODE_GRAPH_COMMAND, 0, secret);
	}
};

void OpenNodeGraphDialog()
{
	NodeGraphDialog* const dialog = GetDialog();
	if (dialog)
		dialog->Open(cinema::DLG_TYPE::ASYNC, ID_NODE_GRAPH_COMMAND, -1, -1, 1100, 700);
}

void FreeNodeGraphDialog()
{
	DeleteObj(g_dialog);
}

void StartNodeGraphMeasurement()
{
	const maxon::String folder = g_cyclesRenderNodeGraphMeasure;
	NodeGraphDialog* const dialog = folder.IsPopulated() ? GetDialog() : nullptr;
	if (!dialog)
		return;
	dialog->Measure(folder);
	dialog->Open(cinema::DLG_TYPE::ASYNC, ID_NODE_GRAPH_COMMAND, 0, 0, 1920, 1080);
}

cinema::Bool RegisterNodeGraphCommand()
{
	cinema::BaseBitmap* icon = cinema::BaseBitmap::Alloc();
	if (icon && icon->Init(cinema::GeGetPluginResourcePath() + cinema::Filename("icons"_s) + cinema::Filename("node_graph.png"_s)) != cinema::IMAGERESULT::OK)
		cinema::BaseBitmap::Free(icon);
	const cinema::Bool registered = cinema::RegisterCommandPlugin(ID_NODE_GRAPH_COMMAND, cinema::GeLoadString(IDS_NODE_GRAPH_COMMAND_NAME), PLUGINFLAG_HIDEPLUGINMENU, icon,
		"Opens the node graph of the active Cycles material."_s, NewObjClear(NodeGraphCommand));
	cinema::BaseBitmap::Free(icon);
	return registered;
}

} // namespace cyclesrender
