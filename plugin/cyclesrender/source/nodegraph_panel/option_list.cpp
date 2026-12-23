// SPDX-License-Identifier: Apache-2.0
// The open list of a drop-down (option_list.h).

#include "c4d.h"
#include "c4d_colors.h"
#include "c4d_general.h"
#include "c4d_gui.h"
#include "lib_clipmap.h"

#include "../sdk_compat.h"
#include "option_list.h"

namespace cyclesrender
{

static const cinema::Int32 ID_AREA = 1000;
static const cinema::Int32 TIMER_MILLISECONDS = 30;
// Ticks without the focus after which the list counts as left: it takes a moment to get it at first.
static const maxon::Int AWAY_TICKS = 6;
// The most rows at once, a row's least height, and the space beside a name, in pixels. The mark of the current row is in the left one.
static const maxon::Int MOST_ROWS = 18;
static const cinema::Int32 LEAST_HEIGHT = 20;
static const cinema::Int32 SPACE_LEFT = 24;
static const cinema::Int32 SPACE_RIGHT = 12;

// ---- The rows --------------------------------------------------------------------------------------------------------

maxon::Result<void> OptionListArea::Set(const maxon::BaseArray<maxon::String>& labels, maxon::Int current, cinema::Int32 rowHeight, maxon::Int visible, Chosen&& chosen)
{
	iferr_scope;
	_labels.CopyFrom(labels) iferr_return;
	_current = current;
	_lit = current;
	_rowHeight = rowHeight;
	_visible = visible;
	_first = maxon::ClampValue(current - visible / 2, maxon::Int(0), maxon::Max(maxon::Int(0), labels.GetCount() - visible));
	_chosen = std::move(chosen);
	return maxon::OK;
}

cinema::Bool OptionListArea::GetMinSize(cinema::Int32& w, cinema::Int32& h)
{
	w = 10;
	h = _rowHeight * cinema::Int32(_visible) + 2;
	return true;
}

void OptionListArea::DrawMsg(cinema::Int32 x1, cinema::Int32 y1, cinema::Int32 x2, cinema::Int32 y2, const cinema::BaseContainer& msg)
{
	OffScreenOn();
	const cinema::Int32 width = GetWidth();
	DrawSetPen(COLOR_MENU_BG_BORDER);
	DrawRectangle(0, 0, width - 1, GetHeight() - 1);
	DrawSetPen(COLOR_MENU_BG);
	DrawRectangle(1, 1, width - 2, GetHeight() - 2);
	for (maxon::Int i = 0; i < _visible && _first + i < _labels.GetCount(); ++i)
	{
		const maxon::Int row = _first + i;
		const cinema::Int32 top = 1 + cinema::Int32(i) * _rowHeight;
		const maxon::Bool lit = row == _lit;
		if (lit)
		{
			DrawSetPen(COLOR_MENU_BG_SELECTED);
			DrawRectangle(1, top, width - 2, top + _rowHeight - 1);
		}
		const cinema::Int32 color = lit ? COLOR_MENU_TEXT_SELECTED : COLOR_MENU_TEXT;
		const cinema::Int32 middle = top + _rowHeight / 2;
		if (row == _current)
		{
			// A tick.
			DrawSetPen(color);
			DrawLine(7, middle, 11, middle + 4, 1.5);
			DrawLine(11, middle + 4, 17, middle - 4, 1.5);
		}
		DrawSetTextCol(color, cinema::Int32(COLOR_TRANS));
		DrawText(_labels[row], SPACE_LEFT, middle, DRAWTEXT_HALIGN_LEFT | DRAWTEXT_VALIGN_CENTER);
	}
	// Where in a long list this is.
	if (_visible < _labels.GetCount())
	{
		const cinema::Int32 height = GetHeight() - 2;
		const cinema::Int32 top = 1 + cinema::Int32(height * _first / _labels.GetCount());
		DrawSetPen(COLOR_MENU_TEXT_DISABLED);
		DrawRectangle(width - 4, top, width - 2, top + maxon::Max(cinema::Int32(height * _visible / _labels.GetCount()), cinema::Int32(6)));
	}
}

maxon::Int OptionListArea::FindRow(cinema::Int32 y) const
{
	const maxon::Int row = _first + (y - 1) / _rowHeight;
	return y < 1 || row >= maxon::Min(_first + _visible, _labels.GetCount()) ? NOTOK : row;
}

void OptionListArea::LightUp(maxon::Int row, maxon::Bool scroll)
{
	if (row == _lit)
		return;
	_lit = row;
	if (scroll && row != NOTOK)
		_first = maxon::ClampValue(_first, row - _visible + 1, row);
	Redraw();
}

cinema::Bool OptionListArea::InputEvent(const cinema::BaseContainer& msg)
{
	const cinema::Int32 channel = msg.GetInt32(cinema::BFM_INPUT_CHANNEL);
	const maxon::Int count = _labels.GetCount();
	if (msg.GetInt32(cinema::BFM_INPUT_DEVICE) == cinema::BFM_INPUT_MOUSE)
	{
		if (channel == cinema::BFM_INPUT_MOUSEWHEEL)
		{
			const maxon::Int first = _first + (msg.GetFloat(cinema::BFM_INPUT_VSCROLL) > 0.0 ? -1 : 1);
			_first = maxon::ClampValue(first, maxon::Int(0), maxon::Max(maxon::Int(0), count - _visible));
			Redraw();
			return true;
		}
		if (channel != cinema::BFM_INPUT_MOUSELEFT)
			return true;
		cinema::Int32 x = msg.GetInt32(cinema::BFM_INPUT_X);
		cinema::Int32 y = msg.GetInt32(cinema::BFM_INPUT_Y);
		Global2Local(&x, &y);
		const maxon::Int row = FindRow(y);
		if (row != NOTOK)
			_chosen(row);
		return true;
	}
	if (msg.GetInt32(cinema::BFM_INPUT_DEVICE) != cinema::BFM_INPUT_KEYBOARD || count == 0)
		return false;
	switch (channel)
	{
		case cinema::KEY_UP: LightUp(maxon::Max(_lit - 1, maxon::Int(0)), true); return true;
		case cinema::KEY_DOWN: LightUp(maxon::Min(_lit + 1, count - 1), true); return true;
		case cinema::KEY_HOME: LightUp(0, true); return true;
		case cinema::KEY_END: LightUp(count - 1, true); return true;
		case cinema::KEY_ENTER:
			if (_lit != NOTOK)
				_chosen(_lit);
			return true;
		case cinema::KEY_ESC: _chosen(NOTOK); return true;
		default: return false;
	}
}

cinema::Int32 OptionListArea::Message(const cinema::BaseContainer& msg, cinema::BaseContainer& result)
{
	if (msg.GetId() == cinema::BFM_GETCURSORINFO)
	{
		cinema::Int32 x = msg.GetInt32(cinema::BFM_DRAG_SCREENX);
		cinema::Int32 y = msg.GetInt32(cinema::BFM_DRAG_SCREENY);
		Screen2Local(&x, &y);
		const maxon::Int row = FindRow(y);
		if (row != NOTOK)
			LightUp(row, false);
		result.SetId(cinema::BFM_GETCURSORINFO);
		result.SetInt32(cinema::RESULT_CURSOR, cinema::MOUSE_NORMAL);
		return true;
	}
	return cinema::GeUserArea::Message(msg, result);
}

// ---- The window ------------------------------------------------------------------------------------------------------

maxon::Bool OptionList::Show(cinema::Int32 x, cinema::Int32 y, cinema::Int32 width, cinema::Int32 height, const maxon::BaseArray<maxon::String>& labels, maxon::Int current, maxon::Delegate<void(maxon::Int)>&& chosen)
{
	if (_open || labels.IsEmpty())
		return false;
	// The font's measures, before there is an area in a window to ask.
	cinema::AutoAlloc<cinema::GeClipMap> map;
	cinema::Int32 widest = 0;
	cinema::Int32 rowHeight = maxon::Max(height, LEAST_HEIGHT);
	if (map && map->Init(1, 1, 32) == cinema::IMAGERESULT::OK)
	{
		cinema::BaseContainer font;
		cinema::GeClipMap::GetDefaultFont(cinema::GE_FONT_DEFAULT_SYSTEM, &font);
		map->BeginDraw();
		map->SetFont(&font);
		for (const maxon::String& label : labels)
			widest = maxon::Max(widest, map->GetTextWidth(label));
		map->EndDraw();
	}
	rowHeight = maxon::Min(rowHeight, cinema::Int32(30));
	const cinema::Int32 wide = maxon::Max(width, widest + SPACE_LEFT + SPACE_RIGHT);

	cinema::Int32 left = 0;
	cinema::Int32 top = 0;
	cinema::Int32 right = 0;
	cinema::Int32 bottom = 0;
	maxon::Int visible = maxon::Min(labels.GetCount(), MOST_ROWS);
	if (cinema::GeGetScreenDimensions(x, y, false, &left, &top, &right, &bottom))
	{
		const cinema::Int32 below = bottom - (y + height);
		const cinema::Int32 above = y - top;
		const maxon::Bool under = below >= rowHeight * cinema::Int32(visible) + 2 || below >= above;
		visible = maxon::ClampValue(maxon::Int(((under ? below : above) - 2) / rowHeight), maxon::Int(1), visible);
		if (!under)
			y -= rowHeight * cinema::Int32(visible) + 2 + height;
		x = maxon::Max(left, maxon::Min(x, right - wide));
	}
	iferr (_area.Set(labels, current, rowHeight, visible, [this](maxon::Int row) { Leave(row); }))
		return false;
	_chosen = std::move(chosen);
	_away = 0;
	_open = Open(cinema::DLG_TYPE::ASYNC_POPUPEDIT, 0, x, y + height, wide, rowHeight * cinema::Int32(visible) + 2) != 0;
	return _open;
}

cinema::Bool OptionList::CreateLayout()
{
	GroupBegin(0, cinema::BFH_SCALEFIT | cinema::BFV_SCALEFIT, 1, 1, maxon::String(), 0);
	GroupBorderSpace(0, 0, 0, 0);
	GroupSpace(0, 0);
	cinema::C4DGadget* const area = AddUserArea(ID_AREA, cinema::BFH_SCALEFIT | cinema::BFV_SCALEFIT, 0, 0);
	if (area)
		AttachUserArea(_area, area, cinema::USERAREAFLAGS::TABSTOP | AREA_HANDLES_FOCUS);
	GroupEnd();
	return true;
}

cinema::Bool OptionList::InitValues()
{
	Activate(ID_AREA);
	SetTimer(TIMER_MILLISECONDS);
	return true;
}

void OptionList::Timer(const cinema::BaseContainer& msg)
{
	if (!_open)
		return;
	if (_area.HasFocus())
		_away = 0;
	else if (++_away > AWAY_TICKS)
		Leave(NOTOK);
}

void OptionList::Leave(maxon::Int row)
{
	if (!_open)
		return;
	_open = false;
	SetTimer(0);
	const maxon::Delegate<void(maxon::Int)> chosen = std::move(_chosen);
	Close();
	if (row != NOTOK)
		chosen(row);
}

void OptionList::DestroyWindow()
{
	// Closed by something else (Escape does it in a window of this kind): nothing is chosen.
	_open = false;
}

} // namespace cyclesrender
