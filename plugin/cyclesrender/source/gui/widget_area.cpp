// SPDX-License-Identifier: Apache-2.0
// The drawing half of a custom widget (widget_area.h). Reading order: the guard, sending a command, the
// mouse and the menu, the parts a widget draws, then scrolling and the grip bar.

#include "c4d.h"
#include "c4d_colors.h"
#include "c4d_gui.h"

#include "../platform/mouse_button.h"
#include "widget_area.h"

namespace cyclesrender
{

// A line of text before the area is in a dialog, where the font cannot be asked.
static const cinema::Int32 DEFAULT_LINE_HEIGHT = 14;

// Space between a slider's edge and its text, in pixels.
static const cinema::Int32 TEXT_MARGIN = 4;

// How long the button has to be up, in milliseconds, before a drag Cinema 4D does not end is ended: Cinema 4D has had its turn by then.
static const maxon::Float64 RELEASED_FOR = 150.0;
// The same for a button that was never seen down (a click over before the drag began, or posted messages): since the last move.
static const maxon::Float64 RESTED_FOR = 500.0;

ReleaseWatch::ReleaseWatch(cinema::Int32 channel) : _channel(channel), _since(cinema::GeGetMilliSeconds())
{
}

maxon::Bool ReleaseWatch::IsReleased(maxon::Bool moved)
{
	const maxon::Float64 now = cinema::GeGetMilliSeconds();
	const maxon::Bool down = IsMouseButtonDown(_channel);
	_held = _held || down;
	if (down || (moved && !_held))
		_since = now;
	return now - _since > (_held ? RELEASED_FOR : RESTED_FOR);
}

// Scrolling. A notch of the wheel gives WHEEL_NOTCH and moves WHEEL_PIXELS; every SCROLL_TICK milliseconds the content
// goes SCROLL_SHARE of the way that is left, so a notch takes about a fifth of a second.
static const maxon::Float WHEEL_NOTCH = 120.0;
static const maxon::Float WHEEL_PIXELS = 48.0;
static const cinema::Int32 SCROLL_TICK = 15;
static const maxon::Float SCROLL_SHARE = 0.3;
static const cinema::Int32 THUMB_MINIMUM = 18;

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

// --- scrolling and the grip bar -----------------------------------------------------------------

void ScrollState::SetExtent(cinema::Int32 content, cinema::Int32 view)
{
	_content = content;
	_view = view;
	_position = maxon::ClampValue(_position, 0.0, GetEnd());
	_target = maxon::ClampValue(_target, 0.0, GetEnd());
}

void ScrollState::Jump(maxon::Float offset)
{
	_position = maxon::ClampValue(offset, 0.0, GetEnd());
	_target = _position;
}

maxon::Bool ScrollState::Head(maxon::Float pixels)
{
	const maxon::Float target = maxon::ClampValue(_target + pixels, 0.0, GetEnd());
	const maxon::Bool further = target != _target;
	_target = target;
	return further;
}

void ScrollState::Show(cinema::Int32 top, cinema::Int32 bottom)
{
	if (maxon::Float(top) < _position)
		Jump(maxon::Float(top));
	else if (maxon::Float(bottom - _view) > _position)
		Jump(maxon::Float(bottom - _view));
}

maxon::Bool ScrollState::Step()
{
	const maxon::Float left = _target - _position;
	// (At least a pixel, or the end of the way would crawl.)
	const maxon::Float step = maxon::Max(maxon::Abs(left) * SCROLL_SHARE, 1.0);
	if (maxon::Abs(left) <= step)
	{
		_position = _target;
		return false;
	}
	_position += left > 0.0 ? step : -step;
	return true;
}

WidgetRect ScrollState::GetThumb(const WidgetRect& bar) const
{
	WidgetRect thumb = bar;
	if (!IsNeeded())
		return thumb;
	const cinema::Int32 height = bar.GetHeight();
	const cinema::Int32 length = maxon::Min(maxon::Max(cinema::Int32(maxon::Float(height) * maxon::Float(_view) / maxon::Float(_content)), THUMB_MINIMUM), height);
	thumb.y1 = bar.y1 + cinema::Int32(maxon::Float(height - length) * _position / GetEnd() + 0.5);
	thumb.y2 = thumb.y1 + length;
	return thumb;
}

maxon::Float ScrollState::GetOffsetForThumb(const WidgetRect& bar, cinema::Int32 top) const
{
	const cinema::Int32 way = bar.GetHeight() - GetThumb(bar).GetHeight();
	return way > 0 ? GetEnd() * maxon::Float(top - bar.y1) / maxon::Float(way) : 0.0;
}

void WidgetArea::BeginClip(const WidgetRect& rect)
{
	SetClippingRegion(rect.x1, rect.y1, maxon::Max(rect.GetWidth(), cinema::Int32(0)), maxon::Max(rect.GetHeight(), cinema::Int32(0)));
}

void WidgetArea::EndClip()
{
	ClearClippingRegion();
}

void WidgetArea::DrawScrollbar(const WidgetRect& bar, const ScrollState& scroll)
{
	DrawBox(bar, COLOR_BGEDIT);
	WidgetRect thumb = scroll.GetThumb(bar);
	thumb.x1 += 2;
	thumb.x2 -= 2;
	DrawBox(thumb, COLOR_TEXT_DISABLED);
}

maxon::Bool WidgetArea::PressScrollbar(const WidgetRect& bar, ScrollState& scroll, cinema::Int32 page, cinema::Int32 x, cinema::Int32 y)
{
	const WidgetRect thumb = scroll.GetThumb(bar);
	if (y < thumb.y1 || y >= thumb.y2)
	{
		scroll.Head(maxon::Float(y < thumb.y1 ? -page : page));
		ScrollSmoothly(scroll);
		return true;
	}
	const maxon::Float before = maxon::Float(scroll.GetOffset());
	const cinema::Int32 held = y - thumb.y1;
	const DRAGEND end = Drag(cinema::BFM_INPUT_MOUSELEFT, x, y, [this, &bar, &scroll, held](cinema::Int32, cinema::Int32 mouseY)
		{
			scroll.Jump(scroll.GetOffsetForThumb(bar, mouseY - held));
			Redraw();
		});
	if (end == DRAGEND::GONE)
		return false;
	if (end == DRAGEND::CANCELLED)
	{
		scroll.Jump(before);
		Redraw();
	}
	return true;
}

maxon::Bool WidgetArea::ScrollByWheel(const cinema::BaseContainer& msg, ScrollState& scroll)
{
	if (!scroll.IsNeeded())
		return false;
	// (A touchpad gives parts of a notch: they count as they are.)
	scroll.Head(-msg.GetFloat(cinema::BFM_INPUT_VSCROLL) / WHEEL_NOTCH * WHEEL_PIXELS);
	ScrollSmoothly(scroll);
	return true;
}

void WidgetArea::ScrollSmoothly(ScrollState& scroll)
{
	if (!_moving)
		SetTimer(SCROLL_TICK);
	_moving = &scroll;
}

void WidgetArea::Timer(const cinema::BaseContainer& msg)
{
	if (!_moving)
		return;
	if (!_moving->Step())
	{
		_moving = nullptr;
		SetTimer(0);
	}
	Redraw();
}

void WidgetArea::DrawGrip(const WidgetRect& grip)
{
	DrawBox(grip, COLOR_BG);
	// Two short lines in the middle: something to take hold of.
	const cinema::Int32 middle = (grip.x1 + grip.x2) / 2;
	const cinema::Int32 y = (grip.y1 + grip.y2) / 2;
	DrawBox({ middle - 14, y - 2, middle + 14, y - 1 }, COLOR_TEXT_DISABLED);
	DrawBox({ middle - 14, y + 1, middle + 14, y + 2 }, COLOR_TEXT_DISABLED);
}

cinema::Int32 WidgetArea::Message(const cinema::BaseContainer& msg, cinema::BaseContainer& result)
{
	if (msg.GetId() == cinema::BFM_GETCURSORINFO)
	{
		cinema::Int32 x = msg.GetInt32(cinema::BFM_DRAG_SCREENX);
		cinema::Int32 y = msg.GetInt32(cinema::BFM_DRAG_SCREENY);
		Screen2Local(&x, &y);
		const cinema::Int32 cursor = GetCursor(x, y);
		if (cursor != NOTOK)
		{
			result.SetId(cinema::BFM_GETCURSORINFO);
			result.SetInt32(cinema::RESULT_CURSOR, cursor);
			return true;
		}
	}
	return cinema::GeUserArea::Message(msg, result);
}

} // namespace cyclesrender
