// SPDX-License-Identifier: Apache-2.0
// The drawing half of a custom widget (widget_area.h). Reading order: the guard, sending a command, the
// mouse and the menu, then the parts a widget draws.

#include "c4d.h"
#include "c4d_colors.h"
#include "c4d_gui.h"

#include "widget_area.h"

namespace cyclesrender
{

// A line of text before the area is in a dialog, where the font cannot be asked.
static const cinema::Int32 DEFAULT_LINE_HEIGHT = 14;

// Space between a slider's edge and its text, in pixels.
static const cinema::Int32 TEXT_MARGIN = 4;

AreaGuard::AreaGuard(WidgetArea& area) : _area(&area), _outer(area._guard)
{
	area._guard = this;
}

AreaGuard::~AreaGuard()
{
	if (_area)
		_area->_guard = _outer;
}

WidgetArea::WidgetArea()
{
}

WidgetArea::~WidgetArea()
{
	for (AreaGuard* guard = _guard; guard; guard = guard->_outer)
		guard->_area = nullptr;
}

void WidgetArea::ReadSettings(const cinema::BaseContainer& settings)
{
}

void WidgetArea::SaveState(cinema::BaseContainer& state) const
{
}

void WidgetArea::LoadState(const cinema::BaseContainer& state)
{
}

maxon::Bool WidgetArea::SendCommand(const maxon::String& command, maxon::Bool inDrag)
{
	AreaGuard guard(*this);
	// Kept beyond the message: whoever asks the custom GUI for its value (GetData) instead of taking the
	// one in the message gets the same command, also a moment later.
	_command = command;
	cinema::BaseContainer action(cinema::BFM_ACTION);
	action.SetInt32(cinema::BFM_ACTION_ID, GetId());
	action.SetString(cinema::BFM_ACTION_VALUE, command);
	action.SetBool(cinema::BFM_ACTION_INDRAG, inDrag);
	SendParentMessage(action);
	return guard.IsAlive();
}

cinema::Int32 WidgetArea::GetDragKeys(cinema::Int32 channel, const cinema::BaseContainer& channels, maxon::Bool moved) const
{
	const cinema::Int32 modifiers = cinema::QSHIFT | cinema::QCTRL | cinema::QALT;
	cinema::BaseContainer state;
	if (!moved && GetInputState(cinema::BFM_INPUT_MOUSE, channel, state))
		return state.GetInt32(cinema::BFM_INPUT_QUALIFIER) & modifiers;
	return channels.GetInt32(cinema::BFM_INPUT_QUALIFIER) & modifiers;
}

cinema::Int32 WidgetArea::ShowMenu(const cinema::BaseContainer& menu, maxon::Bool filter)
{
	cinema::GeDialog* const dialog = GetDialog();
	return cinema::ShowPopupMenu(dialog ? dialog->Get() : nullptr, MOUSEPOS, MOUSEPOS, menu,
		cinema::POPUP_RIGHT | cinema::POPUP_BELOW | (filter ? cinema::POPUP_ALLOW_FILTERING : 0));
}

void WidgetArea::TakeFocus()
{
	cinema::GeDialog* const dialog = GetDialog();
	if (dialog && !HasFocus())
		dialog->Activate(GetId());
}

void WidgetArea::GetMouse(const cinema::BaseContainer& msg, cinema::Int32& x, cinema::Int32& y) const
{
	x = msg.GetInt32(cinema::BFM_INPUT_X);
	y = msg.GetInt32(cinema::BFM_INPUT_Y);
	Global2Local(&x, &y);
}

cinema::Int32 WidgetArea::GetLineHeight() const
{
	// (Without a dialog there is no internal area to ask, and the SDK's function does not test for it.)
	if (!const_cast<WidgetArea*>(this)->GetDialog())
		return DEFAULT_LINE_HEIGHT;
	const cinema::Int32 height = DrawGetFontHeight();
	return height > 0 ? height : DEFAULT_LINE_HEIGHT;
}

void WidgetArea::DrawBox(const WidgetRect& rect, cinema::Int32 color)
{
	if (rect.GetWidth() <= 0 || rect.GetHeight() <= 0)
		return;
	DrawSetPen(color);
	DrawRectangle(rect.x1, rect.y1, rect.x2 - 1, rect.y2 - 1);
}

void WidgetArea::DrawOutline(const WidgetRect& rect, cinema::Int32 color)
{
	// Four boxes: whether DrawFrame() takes the right and bottom edge in or not is not documented.
	DrawBox({ rect.x1, rect.y1, rect.x2, rect.y1 + 1 }, color);
	DrawBox({ rect.x1, rect.y2 - 1, rect.x2, rect.y2 }, color);
	DrawBox({ rect.x1, rect.y1, rect.x1 + 1, rect.y2 }, color);
	DrawBox({ rect.x2 - 1, rect.y1, rect.x2, rect.y2 }, color);
}

void WidgetArea::DrawLabel(const WidgetRect& rect, const maxon::String& text, cinema::Int32 color, cinema::Int32 align)
{
	const cinema::Int32 space = rect.GetWidth();
	if (space <= 0 || text.IsEmpty())
		return;
	maxon::String shown = text;
	for (maxon::Int length = text.GetLength() - 1; length > 0 && DrawGetTextWidth(shown) > space; --length)
		shown = text.GetPart(0, length) + "..."_s;
	const cinema::Int32 rest = maxon::Max(space - DrawGetTextWidth(shown), cinema::Int32(0));
	cinema::Int32 x = rect.x1;
	if (align == DRAWTEXT_HALIGN_CENTER)
		x += rest / 2;
	else if (align == DRAWTEXT_HALIGN_RIGHT)
		x += rest;
	// COLOR_TRANS: only the letters are drawn, whatever lies behind them stays.
	DrawSetTextCol(color, cinema::Int32(COLOR_TRANS));
	DrawText(shown, x, rect.y1 + (rect.GetHeight() - GetLineHeight()) / 2);
}

void WidgetArea::DrawCheckbox(const WidgetRect& rect, maxon::Bool checked, maxon::Bool active)
{
	DrawBox(rect, COLOR_BGEDIT);
	DrawOutline(rect, COLOR_EDGEDK);
	if (!checked)
		return;
	const cinema::Int32 width = rect.GetWidth();
	const cinema::Int32 height = rect.GetHeight();
	const cinema::Int32 footX = rect.x1 + width * 2 / 5;
	const cinema::Int32 footY = rect.y1 + height * 3 / 4;
	DrawSetPen(cinema::Int32(active ? COLOR_TEXT_EDIT : COLOR_TEXT_EDIT_DISABLED));
	DrawLine(rect.x1 + width / 5, rect.y1 + height / 2, footX, footY, 2.0);
	DrawLine(footX, footY, rect.x1 + width * 4 / 5, rect.y1 + height / 4, 2.0);
}

void WidgetArea::DrawSlider(const WidgetRect& rect, maxon::Float value, const maxon::String& text, maxon::Bool active)
{
	DrawBox(rect, COLOR_BGEDIT);
	WidgetRect bar = rect;
	bar.x2 = rect.x1 + cinema::Int32(maxon::Float(rect.GetWidth()) * maxon::Clamp01(value) + 0.5);
	DrawBox(bar, active ? COLOR_SLIDER_BAR_NORMAL : COLOR_SLIDER_BAR_DISABLED);
	DrawOutline(rect, COLOR_EDGEDK);
	WidgetRect label = rect;
	label.x1 += TEXT_MARGIN;
	label.x2 -= TEXT_MARGIN;
	DrawLabel(label, text, active ? COLOR_TEXT_EDIT : COLOR_TEXT_EDIT_DISABLED, DRAWTEXT_HALIGN_RIGHT);
}

maxon::Float WidgetArea::GetSliderValue(const WidgetRect& rect, cinema::Int32 x)
{
	// The last pixel is the full value: the mouse need not leave the slider for it.
	const cinema::Int32 range = maxon::Max(rect.GetWidth() - 1, cinema::Int32(1));
	return maxon::Clamp01(maxon::Float(x - rect.x1) / maxon::Float(range));
}

} // namespace cyclesrender
