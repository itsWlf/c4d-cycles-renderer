// SPDX-License-Identifier: Apache-2.0
// The Imager tab's list of layers as a custom widget (imager_list.h). Reading order: the value and the
// size, where things lie, drawing, then what the mouse and the keys do.

#include "c4d.h"
#include "c4d_colors.h"
#include "c4d_general.h"

#include "tcyclescamera.h"

#include "../gui/text_widget.h"
#include "../gui/widget_area.h"
#include "../ids.h"
#include "imager_commands.h"
#include "imager_list.h"

namespace cyclesrender
{

// The list has a height of its own, whatever number of layers there are: with more than fit it scrolls. The bar at its
// lower edge changes the height, between these limits.
static const cinema::Int32 DEFAULT_ROWS = 5;
static const cinema::Int32 MINIMUM_ROWS = 2;
static const cinema::Int32 MAXIMUM_ROWS = 40;

// Where Cinema 4D's preferences keep the height (GetWorldPluginData of ID_IMAGER_LIST_GUI): a key of its container, in pixels.
static const cinema::Int32 PREFERENCE_HEIGHT = 1;

// Pixels.
static const cinema::Int32 MINIMUM_WIDTH = 160;
static const cinema::Int32 BORDER = 1;						// the frame around the list
static const cinema::Int32 MARGIN = 4;						// between the parts of a row
static const cinema::Int32 ROW_PADDING = 8;				// what a row is higher than its text
static const cinema::Int32 SLIDER_MINIMUM = 56;
static const cinema::Int32 SLIDER_MAXIMUM = 150;
static const cinema::Int32 DRAG_THRESHOLD = 4;		// a press that moves less is a click

// A dragged row held this near the list's upper or lower edge, or beyond it, scrolls the list: every EDGE_TICK
// milliseconds by a share of how far in it is, at most EDGE_STEP pixels.
static const cinema::Int32 EDGE_ZONE = 14;
static const cinema::Int32 EDGE_TICK = 15;
static const cinema::Int32 EDGE_STEP = 8;

// Entries of the context menu.
enum
{
	MENU_SWITCH = FIRST_POPUP_ID,
	MENU_RENAME,
	MENU_UP,
	MENU_DOWN,
	MENU_REMOVE
};

// What SaveState() keeps.
enum
{
	STATE_OFFSET = 1,
	STATE_SELECTED = 2
};

//----------------------------------------------------------------------------------------
/// The list.
//----------------------------------------------------------------------------------------
class ImagerListArea : public WidgetArea
{
public:
	ImagerListArea() { }

	virtual maxon::Bool SetValue(const maxon::String& text, maxon::Bool several) override;
	virtual void SaveState(cinema::BaseContainer& state) const override;
	virtual void LoadState(const cinema::BaseContainer& state) override;

	virtual cinema::Bool GetMinSize(cinema::Int32& w, cinema::Int32& h) override;
	virtual void DrawMsg(cinema::Int32 x1, cinema::Int32 y1, cinema::Int32 x2, cinema::Int32 y2, const cinema::BaseContainer& msg) override;
	virtual cinema::Bool InputEvent(const cinema::BaseContainer& msg) override;

protected:
	virtual cinema::Int32 GetCursor(cinema::Int32 x, cinema::Int32 y) const override;

private:
	/// Where the parts of a row lie.
	struct RowPlace
	{
		WidgetRect row;				///< all of it
		WidgetRect check;			///< the switch
		WidgetRect name;			///< the name
		WidgetRect slider;		///< the opacity
	};

	cinema::Int32 GetCount() const { return cinema::Int32(_list.rows.GetCount()); }
	cinema::Int32 GetRowHeight() const { return GetLineHeight() + ROW_PADDING; }
	/// The height of an area that shows @p rows rows.
	cinema::Int32 HeightOfRows(cinema::Int32 rows) const { return rows * GetRowHeight() + 2 * BORDER + GRIP_HEIGHT; }
	/// The height the list is to have: the one it was dragged to last, else the default's.
	cinema::Int32 GetWantedHeight() const;
	/// Where the rows show: all of the area but its frame, the scrollbar when there is one, and the grip bar.
	WidgetRect GetView() const;
	/// Where the scrollbar lies, while the rows do not all fit.
	WidgetRect GetBar() const;
	/// The bar at the lower edge.
	WidgetRect GetGrip() const;
	/// Tells the scrolling how high the rows and their view are now.
	void UpdateScroll() { _scroll.SetExtent((_several ? 0 : GetCount()) * GetRowHeight(), GetHeight() - 2 * BORDER - GRIP_HEIGHT); }
	/// The place in the list of layer @p layer, or NOTOK.
	cinema::Int32 IndexOf(maxon::Int32 layer) const;
	/// The row at the height @p y, or NOTOK.
	cinema::Int32 RowAt(cinema::Int32 y) const;
	/// The gap between rows nearest to the height @p y: 0 above the first row, the number of rows below the last.
	cinema::Int32 GapAt(cinema::Int32 y) const;
	/// Where row @p index lies.
	RowPlace PlaceOf(cinema::Int32 index) const;
	/// Scrolls so far that all of row @p index is seen.
	void ShowRow(cinema::Int32 index);

	void DrawRow(cinema::Int32 index);

	maxon::Bool PressMouse(const cinema::BaseContainer& msg);
	maxon::Bool PressKey(cinema::Int32 key);
	/// A press on the slider of the row @p index, and the drag that may follow.
	void DragSlider(cinema::Int32 index, cinema::Int32 x, cinema::Int32 y);
	/// A press on the grip bar: the list follows the mouse, and its height is kept.
	void DragHeight(cinema::Int32 x, cinema::Int32 y);
	/// A press on the rest of a row: a click selects it, a drag moves it.
	void DragRow(cinema::Int32 index, cinema::Int32 x, cinema::Int32 y);
	void OpenMenu(cinema::Int32 index);
	void AskName(cinema::Int32 index);

	/// Shows the opacity @p value on layer @p layer's slider, before the tag has it.
	void ShowOpacity(maxon::Int32 layer, maxon::Float value);
	/// Sends a command for layer @p layer. False when the area is gone.
	maxon::Bool Send(IMAGERCOMMAND kind, maxon::Int32 layer, maxon::Float number = 0.0, maxon::Bool inDrag = false);

	ImagerListValue _list;										///< what is shown
	maxon::Bool _several = false;							///< tags with different layers are selected: nothing to show
	ScrollState _scroll;											///< how far the rows are scrolled
	cinema::Int32 _restoredOffset = NOTOK;		///< the scrolling LoadState() gave, until the area has its height
	maxon::Bool _showSelected = false;				///< the next drawing scrolls to the selected row
	maxon::Int32 _sliding = 0;								///< the layer whose slider is being dragged, or 0
	maxon::Float _slidingValue = 0.0;					///< its opacity under the mouse
	cinema::Int32 _gap = NOTOK;								///< the gap a dragged row would land in, or NOTOK
};

// --- the value and the size -----------------------------------------------------------------

maxon::Bool ImagerListArea::SetValue(const maxon::String& text, maxon::Bool several)
{
	ImagerListValue list;
	iferr (ReadImagerList(text, list))
		return false;
	// (After the page was built anew _list.selected is what LoadState() gave: the scrolling stays as it was.)
	const maxon::Bool selectionMoved = list.selected != _list.selected;
	_list = std::move(list);
	_several = several;
	if (selectionMoved)
		_showSelected = true;
	// A value on its way while the slider moves is older than the mouse.
	if (_sliding != 0)
		ShowOpacity(_sliding, _slidingValue);
	Redraw();
	return true;
}

void ImagerListArea::SaveState(cinema::BaseContainer& state) const
{
	state.SetInt32(STATE_OFFSET, _restoredOffset != NOTOK ? _restoredOffset : _scroll.GetOffset());
	state.SetInt32(STATE_SELECTED, _list.selected);
}

void ImagerListArea::LoadState(const cinema::BaseContainer& state)
{
	_restoredOffset = state.GetInt32(STATE_OFFSET, 0);
	_list.selected = state.GetInt32(STATE_SELECTED, 0);
}

cinema::Int32 ImagerListArea::GetWantedHeight() const
{
	const cinema::BaseContainer* const stored = cinema::GetWorldPluginData(ID_IMAGER_LIST_GUI);
	const cinema::Int32 height = stored ? stored->GetInt32(PREFERENCE_HEIGHT, 0) : 0;
	return height > 0 ? maxon::ClampValue(height, HeightOfRows(MINIMUM_ROWS), HeightOfRows(MAXIMUM_ROWS)) : HeightOfRows(DEFAULT_ROWS);
}

cinema::Bool ImagerListArea::GetMinSize(cinema::Int32& w, cinema::Int32& h)
{
	w = MINIMUM_WIDTH;
	h = GetWantedHeight();
	return true;
}

// --- where things lie -----------------------------------------------------------------------

cinema::Int32 ImagerListArea::IndexOf(maxon::Int32 layer) const
{
	for (cinema::Int32 i = 0; i < GetCount(); ++i)
	{
		if (_list.rows[i].layer == layer)
			return i;
	}
	return NOTOK;
}

WidgetRect ImagerListArea::GetView() const
{
	return { BORDER, BORDER, GetWidth() - BORDER - (_scroll.IsNeeded() ? SCROLLBAR_WIDTH : 0), GetHeight() - BORDER - GRIP_HEIGHT };
}

WidgetRect ImagerListArea::GetBar() const
{
	return { GetWidth() - BORDER - SCROLLBAR_WIDTH, BORDER, GetWidth() - BORDER, GetHeight() - BORDER - GRIP_HEIGHT };
}

WidgetRect ImagerListArea::GetGrip() const
{
	return { BORDER, GetHeight() - BORDER - GRIP_HEIGHT, GetWidth() - BORDER, GetHeight() - BORDER };
}

cinema::Int32 ImagerListArea::RowAt(cinema::Int32 y) const
{
	const WidgetRect view = GetView();
	if (y < view.y1 || y >= view.y2)
		return NOTOK;
	const cinema::Int32 index = (y - view.y1 + _scroll.GetOffset()) / GetRowHeight();
	return index < GetCount() ? index : cinema::Int32(NOTOK);
}

cinema::Int32 ImagerListArea::GapAt(cinema::Int32 y) const
{
	const cinema::Int32 height = GetRowHeight();
	// Beyond the edges the gap nearest to them counts: the one the user sees.
	const WidgetRect view = GetView();
	const cinema::Int32 inside = maxon::ClampValue(y, view.y1, view.y2 - 1) - view.y1 + _scroll.GetOffset();
	return maxon::ClampValue((inside + height / 2) / height, cinema::Int32(0), GetCount());
}

ImagerListArea::RowPlace ImagerListArea::PlaceOf(cinema::Int32 index) const
{
	const cinema::Int32 height = GetRowHeight();
	RowPlace place;
	const WidgetRect view = GetView();
	place.row.x1 = view.x1;
	place.row.x2 = view.x2;
	place.row.y1 = view.y1 + index * height - _scroll.GetOffset();
	place.row.y2 = place.row.y1 + height;

	const cinema::Int32 box = height - 2 * MARGIN;
	place.check.x1 = place.row.x1 + MARGIN;
	place.check.x2 = place.check.x1 + box;
	place.check.y1 = place.row.y1 + MARGIN;
	place.check.y2 = place.check.y1 + box;

	place.slider.x2 = place.row.x2 - MARGIN;
	place.slider.x1 = place.slider.x2 - maxon::ClampValue(place.row.GetWidth() * 2 / 5, SLIDER_MINIMUM, SLIDER_MAXIMUM);
	place.slider.y1 = place.row.y1 + 2;
	place.slider.y2 = place.row.y2 - 2;

	place.name.x1 = place.check.x2 + 2 * MARGIN;
	place.name.x2 = place.slider.x1 - MARGIN;
	place.name.y1 = place.row.y1;
	place.name.y2 = place.row.y2;
	return place;
}

void ImagerListArea::ShowRow(cinema::Int32 index)
{
	if (index != NOTOK)
		_scroll.Show(index * GetRowHeight(), (index + 1) * GetRowHeight());
}

// --- drawing --------------------------------------------------------------------------------

void ImagerListArea::DrawMsg(cinema::Int32 x1, cinema::Int32 y1, cinema::Int32 x2, cinema::Int32 y2, const cinema::BaseContainer& msg)
{
	OffScreenOn();
	UpdateScroll();
	const WidgetRect all = { 0, 0, GetWidth(), GetHeight() };
	DrawBox(all, COLOR_MANAGER_BG_TREEVIEW);
	if (_several || GetCount() == 0)
	{
		const WidgetRect hint = { 2 * MARGIN, BORDER, all.x2 - 2 * MARGIN, all.y2 - BORDER - GRIP_HEIGHT };
		DrawLabel(hint, _several ? "The selected tags have different layers."_s : "No effects: choose one from Add Effect."_s, COLOR_TEXT_DISABLED);
		DrawGrip(GetGrip());
		DrawOutline(all, COLOR_EDGEDK);
		return;
	}
	if (_restoredOffset != NOTOK)
	{
		_scroll.Jump(maxon::Float(_restoredOffset));
		_restoredOffset = NOTOK;
	}
	if (_showSelected)
	{
		_showSelected = false;
		ShowRow(IndexOf(_list.selected));
	}

	// The rows that show, the first and the last cut where they pass the edge.
	const WidgetRect view = GetView();
	const cinema::Int32 height = GetRowHeight();
	const cinema::Int32 first = _scroll.GetOffset() / height;
	const cinema::Int32 last = maxon::Min((_scroll.GetOffset() + view.GetHeight() - 1) / height, GetCount() - 1);
	BeginClip(view);
	for (cinema::Int32 i = first; i <= last; ++i)
		DrawRow(i);

	// Where a dragged row would land.
	if (_gap != NOTOK)
	{
		const WidgetRect row = PlaceOf(_gap).row;
		const cinema::Int32 y = maxon::ClampValue(row.y1 - 1, view.y1, maxon::Max(view.y2 - 2, view.y1));
		DrawBox({ row.x1, y, row.x2, y + 2 }, COLOR_TEXT_SELECTED);
	}
	EndClip();
	if (_scroll.IsNeeded())
		DrawScrollbar(GetBar(), _scroll);
	DrawGrip(GetGrip());
	DrawOutline(all, COLOR_EDGEDK);
}

void ImagerListArea::DrawRow(cinema::Int32 index)
{
	const ImagerListRow& row = _list.rows[index];
	const RowPlace place = PlaceOf(index);
	const maxon::Bool active = IsEnabled();
	const maxon::Bool selected = row.layer == _list.selected;
	if (selected)
		DrawBox(place.row, COLOR_BG_HIGHLIGHT);
	DrawCheckbox(place.check, row.enabled, active);
	DrawLabel(place.name, row.name + ImagerEngineNote(row.engine), !active || !row.enabled ? COLOR_TEXT_DISABLED : (selected ? COLOR_TEXT_SELECTED : COLOR_TEXT));
	DrawSlider(place.slider, row.opacity, maxon::String::IntToString(maxon::Int32(row.opacity * 100.0 + 0.5)) + " %"_s, active && row.enabled);
}

// --- the mouse and the keys -----------------------------------------------------------------

maxon::Bool ImagerListArea::Send(IMAGERCOMMAND kind, maxon::Int32 layer, maxon::Float number, maxon::Bool inDrag)
{
	ImagerCommand command;
	command.kind = kind;
	command.layer = layer;
	command.number = number;
	command.dragging = inDrag;
	return SendCommand(WriteImagerCommand(command), inDrag);
}

void ImagerListArea::ShowOpacity(maxon::Int32 layer, maxon::Float value)
{
	const cinema::Int32 index = IndexOf(layer);
	if (index != NOTOK)
		_list.rows[index].opacity = value;
}

cinema::Int32 ImagerListArea::GetCursor(cinema::Int32 x, cinema::Int32 y) const
{
	return GetGrip().Contains(x, y) ? cinema::MOUSE_ARROW_V : cinema::Int32(NOTOK);
}

cinema::Bool ImagerListArea::InputEvent(const cinema::BaseContainer& msg)
{
	// (Scrolling and the height change no layer: they work greyed out too.)
	const cinema::Int32 device = msg.GetInt32(cinema::BFM_INPUT_DEVICE);
	if (device == cinema::BFM_INPUT_MOUSE)
		return PressMouse(msg);
	if (!IsEnabled() || _several)
		return false;
	if (device == cinema::BFM_INPUT_KEYBOARD)
	{
		// A key going up, should Cinema 4D send one, is no second press.
		if (msg.GetInt32(cinema::BFM_INPUT_VALUE, 1) == 0)
			return false;
		return PressKey(msg.GetInt32(cinema::BFM_INPUT_CHANNEL));
	}
	return false;
}

maxon::Bool ImagerListArea::PressMouse(const cinema::BaseContainer& msg)
{
	const cinema::Int32 channel = msg.GetInt32(cinema::BFM_INPUT_CHANNEL);
	UpdateScroll();
	// With every row in sight the wheel is the Attribute Manager's.
	if (channel == cinema::BFM_INPUT_MOUSEWHEEL)
		return ScrollByWheel(msg, _scroll);
	if (channel != cinema::BFM_INPUT_MOUSELEFT && channel != cinema::BFM_INPUT_MOUSERIGHT)
		return false;

	cinema::Int32 x = 0, y = 0;
	GetMouse(msg, x, y);
	if (channel == cinema::BFM_INPUT_MOUSELEFT && GetGrip().Contains(x, y))
	{
		DragHeight(x, y);
		return true;
	}
	if (channel == cinema::BFM_INPUT_MOUSELEFT && _scroll.IsNeeded() && GetBar().Contains(x, y))
	{
		// (A page is a row less than what shows, so that one row stays in sight.)
		PressScrollbar(GetBar(), _scroll, maxon::Max(GetView().GetHeight() - GetRowHeight(), GetRowHeight()), x, y);
		return true;
	}
	if (!IsEnabled() || _several)
		return false;
	TakeFocus();
	const cinema::Int32 index = RowAt(y);
	if (index == NOTOK)
		return true;
	if (channel == cinema::BFM_INPUT_MOUSERIGHT)
	{
		OpenMenu(index);
		return true;
	}
	const RowPlace place = PlaceOf(index);
	if (place.check.Contains(x, y))
	{
		ImagerListRow& row = _list.rows[index];
		row.enabled = !row.enabled;
		Redraw();
		Send(IMAGERCOMMAND::SWITCH, row.layer, row.enabled ? 1.0 : 0.0);
	}
	else if (place.slider.Contains(x, y))
	{
		DragSlider(index, x, y);
	}
	else if (msg.GetBool(cinema::BFM_INPUT_DOUBLECLICK))
	{
		AskName(index);
	}
	else
	{
		DragRow(index, x, y);
	}
	return true;
}

void ImagerListArea::DragHeight(cinema::Int32 x, cinema::Int32 y)
{
	DragGrip(x, y, HeightOfRows(MINIMUM_ROWS), HeightOfRows(MAXIMUM_ROWS), [this](cinema::Int32 height)
		{
			// A choice about the interface, the same for every tag, and no part of a scene: Cinema 4D's preferences keep it.
			cinema::BaseContainer data;
			data.SetInt32(PREFERENCE_HEIGHT, height);
			cinema::SetWorldPluginData(ID_IMAGER_LIST_GUI, data, true);
			LayoutChanged();
		});
}

void ImagerListArea::DragSlider(cinema::Int32 index, cinema::Int32 x, cinema::Int32 y)
{
	const maxon::Int32 layer = _list.rows[index].layer;
	const maxon::Float before = _list.rows[index].opacity;
	const WidgetRect slider = PlaceOf(index).slider;
	// In whole percents, as the number shows it. False when the area is gone.
	auto follow = [this, layer, slider](cinema::Int32 mouseX) -> maxon::Bool
	{
		const maxon::Float value = maxon::Floor(GetSliderValue(slider, mouseX) * 100.0 + 0.5) / 100.0;
		if (value == _slidingValue)
			return true;
		_slidingValue = value;
		ShowOpacity(layer, value);
		Redraw();
		return Send(IMAGERCOMMAND::OPACITY, layer, value, true);
	};
	_sliding = layer;
	_slidingValue = -1.0;
	if (!follow(x))
		return;
	const DRAGEND end = Drag(cinema::BFM_INPUT_MOUSELEFT, x, y, [&follow](cinema::Int32 mouseX, cinema::Int32) { follow(mouseX); });
	if (end == DRAGEND::GONE)
		return;
	const maxon::Float value = end == DRAGEND::CANCELLED ? before : _slidingValue;
	_sliding = 0;
	ShowOpacity(layer, value);
	Redraw();
	Send(IMAGERCOMMAND::OPACITY, layer, value);
}

void ImagerListArea::DragRow(cinema::Int32 index, cinema::Int32 x, cinema::Int32 y)
{
	// Shown as selected at the press, but sent when the button is up: the tag's answer to a selection is a
	// new description, and the Attribute Manager then builds the page, with this list, anew.
	const maxon::Int32 layer = _list.rows[index].layer;
	const maxon::Int32 before = _list.selected;
	_list.selected = layer;
	Redraw();
	maxon::Bool moving = false;
	cinema::Int32 scrolled = cinema::GeGetTimer();
	const DRAGEND end = DragWithKeys(cinema::BFM_INPUT_MOUSELEFT, x, y, 0, [this, y, &moving, &scrolled](const DragStep& at)
		{
			if (!moving && maxon::Abs(at.y - y) < DRAG_THRESHOLD)
				return;
			moving = true;
			// At the edges and beyond the list scrolls, the faster the further out, also while the mouse rests; not faster
			// when it moves.
			const WidgetRect view = GetView();
			const cinema::Int32 above = view.y1 + EDGE_ZONE - at.y;
			const cinema::Int32 below = at.y - (view.y2 - EDGE_ZONE);
			const cinema::Int32 now = cinema::GeGetTimer();
			const cinema::Int32 offset = _scroll.GetOffset();
			if ((above > 0 || below > 0) && now - scrolled >= EDGE_TICK)
			{
				scrolled = now;
				const cinema::Int32 step = maxon::ClampValue(maxon::Max(above, below) / 3, cinema::Int32(1), EDGE_STEP);
				_scroll.Jump(maxon::Float(offset + (above > 0 ? -step : step)));
			}
			const cinema::Int32 gap = GapAt(at.y);
			if (gap == _gap && _scroll.GetOffset() == offset)
				return;
			_gap = gap;
			Redraw();
		}, EDGE_TICK);
	if (end == DRAGEND::GONE)
		return;
	const cinema::Int32 gap = _gap;
	_gap = NOTOK;
	if (end == DRAGEND::CANCELLED)
		_list.selected = before;
	Redraw();
	if (end == DRAGEND::CANCELLED)
		return;
	// (Looked up again: the layers can have changed meanwhile.)
	const cinema::Int32 from = IndexOf(layer);
	if (from == NOTOK)
		return;
	if (moving && gap != NOTOK)
	{
		// Without the row itself the gaps below it are one less.
		const cinema::Int32 place = gap > from ? gap - 1 : gap;
		if (place != from)
		{
			Send(IMAGERCOMMAND::MOVE, layer, maxon::Float(place));
			return;
		}
	}
	if (layer != before)
		Send(IMAGERCOMMAND::SELECT, layer);
}

void ImagerListArea::OpenMenu(cinema::Int32 index)
{
	const ImagerListRow row = _list.rows[index];
	const maxon::Int32 before = _list.selected;
	_list.selected = row.layer;
	Redraw();
	cinema::BaseContainer menu;
	menu.SetString(MENU_SWITCH, row.enabled ? "Switch Off"_s : "Switch On"_s);
	menu.SetString(MENU_RENAME, "Rename..."_s);
	menu.SetString(0, maxon::String());
	menu.SetString(MENU_UP, index > 0 ? "Move Up"_s : "Move Up&d&"_s);
	menu.SetString(MENU_DOWN, index + 1 < GetCount() ? "Move Down"_s : "Move Down&d&"_s);
	menu.SetString(MENU_REMOVE, "Remove"_s);
	AreaGuard guard(*this);
	const cinema::Int32 chosen = ShowMenu(menu);
	if (!guard.IsAlive())
		return;
	const cinema::Int32 place = IndexOf(row.layer);
	if (place == NOTOK)
		return;
	switch (chosen)
	{
		case MENU_SWITCH:
		{
			Send(IMAGERCOMMAND::SWITCH, row.layer, row.enabled ? 0.0 : 1.0);
			return;
		}
		case MENU_RENAME:
		{
			AskName(place);
			return;
		}
		case MENU_UP:
		{
			Send(IMAGERCOMMAND::MOVE, row.layer, maxon::Float(maxon::Max(place - 1, cinema::Int32(0))));
			return;
		}
		case MENU_DOWN:
		{
			Send(IMAGERCOMMAND::MOVE, row.layer, maxon::Float(place + 1));
			return;
		}
		case MENU_REMOVE:
		{
			Send(IMAGERCOMMAND::REMOVE, row.layer);
			return;
		}
		default:
			break;
	}
	// Closed without a choice: the click still selects.
	if (row.layer != before)
		Send(IMAGERCOMMAND::SELECT, row.layer);
}

void ImagerListArea::AskName(cinema::Int32 index)
{
	const ImagerListRow row = _list.rows[index];
	cinema::String name = row.name;
	AreaGuard guard(*this);
	if (!cinema::RenameDialog(&name) || !guard.IsAlive())
		return;
	const maxon::String typed = name;
	if (typed.IsEmpty() || typed == row.name)
		return;
	ImagerCommand command;
	command.kind = IMAGERCOMMAND::RENAME;
	command.layer = row.layer;
	command.name = typed;
	SendCommand(WriteImagerCommand(command));
}

maxon::Bool ImagerListArea::PressKey(cinema::Int32 key)
{
	const cinema::Int32 selected = IndexOf(_list.selected);
	switch (key)
	{
		// Answered also when there is nothing to remove: passed on, the key would delete the tag.
		case cinema::KEY_DELETE:
		case cinema::KEY_BACKSPACE:
		{
			if (selected != NOTOK)
				Send(IMAGERCOMMAND::REMOVE, _list.selected);
			return true;
		}
		case cinema::KEY_UP:
		case cinema::KEY_DOWN:
		{
			const cinema::Int32 next = key == cinema::KEY_UP ? selected - 1 : selected + 1;
			if (selected == NOTOK || next < 0 || next >= GetCount())
				return true;
			_list.selected = _list.rows[next].layer;
			ShowRow(next);
			Redraw();
			Send(IMAGERCOMMAND::SELECT, _list.selected);
			return true;
		}
		default:
			return false;
	}
}

// --- registration ---------------------------------------------------------------------------

static maxon::Bool g_registered = false;

// No properties of its own in a description.
static cinema::CustomProperty g_properties[] =
{
	{ cinema::CUSTOMTYPE::END, 0, "" }
};

static WidgetArea* AllocImagerList()
{
	return NewObjClear(ImagerListArea);
}

maxon::Bool RegisterImagerList()
{
	TextWidget widget;
	widget.id = ID_IMAGER_LIST_GUI;
	widget.name = "Cycles Imager Layers";
	widget.symbol = "CYCLESIMAGERLIST";
	widget.properties = g_properties;
	widget.alloc = AllocImagerList;
	g_registered = RegisterTextWidget(widget);
	return g_registered;
}

maxon::Bool IsImagerListRegistered()
{
	return g_registered;
}

} // namespace cyclesrender
