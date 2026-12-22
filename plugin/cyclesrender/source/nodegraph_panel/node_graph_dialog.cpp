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
	ID_MENU_DELETE
};

// The timer looks this often whether another material is active or the graph was changed elsewhere.
static const cinema::Int32 TIMER_MILLISECONDS = 250;
// The material's small picture is made in the background: it is fetched again for so many ticks after a change.
static const maxon::Int PREVIEW_TICKS = 24;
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
			const maxon::Bool active = IsBuilt(i);
			DrawSetPen(i == BUTTON_MINIMAP && _minimap ? maxon::Vector(0.26, 0.29, 0.5) : maxon::Vector(i == _under && active ? 0.32 : 0.23));
			DrawRectangle(box.x1, box.y1, box.x2 - 1, box.y2 - 1);
			DrawSetPen(maxon::Vector(active ? 0.85 : 0.45));
			DrawIcon(i, box);
			if (i < BUTTON_FRAME)
				DrawLabel({ box.x1 + 28, box.y1, box.x2, box.y2 }, GetName(i), active ? COLOR_TEXT : COLOR_TEXT_DISABLED);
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
		if (button == NOTOK || !IsBuilt(button))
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
				result.SetString(cinema::RESULT_BUBBLEHELP, GetName(_under) + (IsBuilt(_under) ? maxon::String() : " (not built yet)"_s));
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

	static maxon::Bool IsBuilt(maxon::Int button) { return button != BUTTON_FOLDER && button != BUTTON_CONNECT; }

	static maxon::String GetName(maxon::Int button)
	{
		static const maxon::Char* const NAMES[BUTTON_COUNT] = { "Add", "Folder", "Connect", "Show all nodes", "Overview" };
		return maxon::String(NAMES[button]);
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
			{
				const maxon::Vector2d outline[6] = { maxon::Vector2d(x - 7.0, y + 5.0), maxon::Vector2d(x - 7.0, y - 5.0), maxon::Vector2d(x - 2.0, y - 5.0), maxon::Vector2d(x + 0.0, y - 3.0), maxon::Vector2d(x + 7.0, y - 3.0), maxon::Vector2d(x + 7.0, y + 5.0) };
				DrawPolyLine(maxon::Block<const maxon::Vector2d>(outline, 6), true, 1.3);
				break;
			}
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
			{
				for (cinema::Int32 sx = -1; sx <= 1; sx += 2)
				{
					for (cinema::Int32 sy = -1; sy <= 1; sy += 2)
					{
						DrawLine(x + sx * 7, y + sy * 7, x + sx * 3, y + sy * 7, 2.0);
						DrawLine(x + sx * 7, y + sy * 7, x + sx * 7, y + sy * 3, 2.0);
					}
				}
				break;
			}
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
	void BuildMenu();
	void SetMinimap(maxon::Bool shown);

	GraphToolbar _toolbar;
	GraphCanvas _canvas;
	MaterialGraph* _source = nullptr;						///< what the canvas shows and owns; nullptr: nothing
	maxon::Bool _shown = false;									///< Follow() has run once
	maxon::Int _previewTicks = 0;								///< how long the small picture is still fetched
	maxon::Int _ticks = 0;
	maxon::String _measureFolder;
};

void NodeGraphDialog::BuildMenu()
{
	// "&d&": grey, what is not built yet.
	MenuFlushAll();
	MenuSubBegin("View"_s);
	MenuAddString(ID_MENU_FRAME, "Show All Nodes"_s);
	MenuAddString(ID_MENU_MINIMAP, _canvas.HasMinimap() ? "Overview&c&"_s : "Overview"_s);
	MenuSubEnd();
	MenuSubBegin("Add"_s);
	MenuAddString(ID_MENU_ADD, "Add Node..."_s);
	MenuAddString(ID_MENU_FOLDER, "Folder&d&"_s);
	MenuSubEnd();
	MenuSubBegin("Node"_s);
	MenuAddString(ID_MENU_CONNECT, "Connect Selected Values&d&"_s);
	MenuAddString(ID_MENU_DUPLICATE, "Duplicate&d&"_s);
	MenuAddString(ID_MENU_DELETE, "Delete&d&"_s);
	MenuSubEnd();
	MenuFinished();
}

cinema::Bool NodeGraphDialog::CreateLayout()
{
	SetTitle("Cycles Render - Node Graph"_s);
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
		_canvas.SetPreview(nullptr);
		_previewTicks = PREVIEW_TICKS;
	}
	else
	{
		_canvas.Refresh(false);
	}
}

void NodeGraphDialog::Timer(const cinema::BaseContainer& msg)
{
	++_ticks;
	if (_measureFolder.IsPopulated())
	{
		if (_ticks < MEASURE_TICKS)
			return;
		const maxon::String folder = _measureFolder;
		_measureFolder = maxon::String();
		SetTimer(0);
		MeasurePanel(_canvas, folder, [this]() { Follow(); });
		return;
	}
	Follow();
	cinema::BaseMaterial* const material = _source ? _source->GetMaterial() : nullptr;
	if (material && _previewTicks > 0 && --_previewTicks % 4 == 0)
	{
		cinema::BaseBitmap* picture = material->GetPreview(0);
		_canvas.SetPreview(picture);
		cinema::BaseBitmap::Free(picture);
	}
}

cinema::Bool NodeGraphDialog::CoreMessage(cinema::Int32 id, const cinema::BaseContainer& msg)
{
	if (id == EVMSG_CHANGE && _measureFolder.IsEmpty())
	{
		Follow();
		_previewTicks = PREVIEW_TICKS;
	}
	return cinema::GeDialog::CoreMessage(id, msg);
}

void NodeGraphDialog::SetMinimap(maxon::Bool shown)
{
	_canvas.SetMinimap(shown);
	_toolbar.SetMinimap(shown);
	MenuInitString(ID_MENU_MINIMAP, true, shown);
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
		default: break;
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
	if (icon && icon->Init(cinema::GeGetPluginResourcePath() + cinema::Filename("icons"_s) + cinema::Filename("cyclesrender.png"_s)) != cinema::IMAGERESULT::OK)
		cinema::BaseBitmap::Free(icon);
	const cinema::Bool registered = cinema::RegisterCommandPlugin(ID_NODE_GRAPH_COMMAND, cinema::GeLoadString(IDS_NODE_GRAPH_COMMAND_NAME), PLUGINFLAG_HIDEPLUGINMENU, icon,
		"Opens the node graph of the active Cycles material."_s, NewObjClear(NodeGraphCommand));
	cinema::BaseBitmap::Free(icon);
	return registered;
}

} // namespace cyclesrender
