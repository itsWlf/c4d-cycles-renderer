// SPDX-License-Identifier: Apache-2.0
// The drawing half of a custom widget: a user area with what every widget of this plugin needs, so that
// a new one only says what it draws and what a click does. (The other half, the custom GUI that puts the
// area into the Attribute Manager, is gui/text_widget.h. How the two work together, and a recipe for
// another widget, is in docs/reference/c4d-sdk.md, "Custom widgets".)
//
// A widget shows a text and answers with texts: SetValue() gives it the parameter's value, a description
// of what to draw, and SendCommand() sends what the user did, a command the parameter's owner applies in
// SetDParameter(). The widget changes nothing itself.
//
// The one rule to keep: Cinema 4D may take the widget apart while it is still inside its own InputEvent()
// (a sent command changes the description, the Attribute Manager builds its page anew; the same can happen
// while a menu or a dialog is open). After SendCommand(), Drag(), ShowMenu() and any dialog, touch no
// member unless the call's answer, or an AreaGuard, says the area is still there.

#ifndef CYCLESRENDER_WIDGET_AREA_H__
#define CYCLESRENDER_WIDGET_AREA_H__

#include "c4d.h"
#include "c4d_gui.h"

namespace cyclesrender
{

class WidgetArea;

/// Notices during a drag that the button was let go although Cinema 4D goes on saying that it is held (WidgetArea::DragWithKeys).
class ReleaseWatch
{
public:
	explicit ReleaseWatch(cinema::Int32 channel);
	/// To be asked at every turn of the loop. @p moved: the mouse has moved since the last one.
	/// @return  True: the button is up and the drag is over.
	maxon::Bool IsReleased(maxon::Bool moved);

private:
	cinema::Int32 _channel;
	maxon::Bool _held = false;			///< the system has said that the button is down since the drag began
	maxon::Float64 _since = 0.0;		///< when it was down last, or while it never was, when the mouse moved last
};

/// A rectangle in an area's pixels. The right and bottom edges are exclusive.
struct WidgetRect
{
	cinema::Int32 x1 = 0;	///< left
	cinema::Int32 y1 = 0;	///< top
	cinema::Int32 x2 = 0;	///< right, the first pixel outside
	cinema::Int32 y2 = 0;	///< bottom, the first pixel outside

	/// The width in pixels.
	cinema::Int32 GetWidth() const { return x2 - x1; }
	/// The height in pixels.
	cinema::Int32 GetHeight() const { return y2 - y1; }
	/// Whether the point (@p x, @p y) lies inside: the hit test.
	maxon::Bool Contains(cinema::Int32 x, cinema::Int32 y) const { return x >= x1 && x < x2 && y >= y1 && y < y2; }
};

/// How a drag ended (WidgetArea::Drag).
enum class DRAGEND
{
	DROPPED = 0,		///< the button was released
	CANCELLED = 1,	///< Escape was pressed
	GONE = 2				///< the area was freed during the drag: return at once and touch no member
} MAXON_ENUM_LIST(DRAGEND);

/// One step of a drag (WidgetArea::DragWithKeys).
struct DragStep
{
	cinema::Int32 x = 0;						///< the mouse in the area's pixels
	cinema::Int32 y = 0;						///< the mouse in the area's pixels
	cinema::Int32 qualifier = 0;		///< the modifier keys held now: QSHIFT, QCTRL, QALT
	maxon::Bool moved = false;			///< the mouse moved; false: only the keys changed, or time passed (its parameter tick)
};

//----------------------------------------------------------------------------------------
/// How far a content higher than its view is scrolled, in pixels, and where the thumb of its scrollbar lies. Numbers
/// only: WidgetArea draws the bar (DrawScrollbar), follows the mouse on it (PressScrollbar) and moves the content
/// smoothly to where it is headed (ScrollSmoothly).
//----------------------------------------------------------------------------------------
class ScrollState
{
public:
	/// The heights of the content and of the part of it that shows. Keeps the scrolling within them.
	void SetExtent(cinema::Int32 content, cinema::Int32 view);

	/// Whether the content is higher than its view: a scrollbar is wanted.
	maxon::Bool IsNeeded() const { return _content > _view; }

	/// The pixel of the content at the view's top.
	cinema::Int32 GetOffset() const { return cinema::Int32(_position + 0.5); }

	/// Goes to @p offset at once, ending a movement.
	void Jump(maxon::Float offset);

	/// Heads for a place @p pixels further than where it is headed now. False when that is the end already.
	maxon::Bool Head(maxon::Float pixels);

	/// Moves so far, at once, that the content from @p top to @p bottom is seen.
	void Show(cinema::Int32 top, cinema::Int32 bottom);

	/// One step of the movement: a share of what is left. False when it has arrived.
	maxon::Bool Step();

	/// The thumb in the bar @p bar: as long as the seen share of the content, but never too short to be taken.
	WidgetRect GetThumb(const WidgetRect& bar) const;

	/// The offset that puts the thumb's top at the height @p top of @p bar.
	maxon::Float GetOffsetForThumb(const WidgetRect& bar, cinema::Int32 top) const;

private:
	maxon::Float GetEnd() const { return maxon::Float(maxon::Max(_content - _view, cinema::Int32(0))); }

	cinema::Int32 _content = 0;
	cinema::Int32 _view = 0;
	maxon::Float _position = 0.0;		///< now
	maxon::Float _target = 0.0;			///< where it is headed; the same at rest
};

//----------------------------------------------------------------------------------------
/// Tells whether an area still exists after a call that may have freed it. Lives on the stack, inside
/// a member function of the area.
//----------------------------------------------------------------------------------------
class AreaGuard
{
	MAXON_DISALLOW_COPY_AND_ASSIGN(AreaGuard);

public:
	/// Watches @p area from now on.
	explicit AreaGuard(WidgetArea& area);
	~AreaGuard();

	/// False once the area was freed.
	maxon::Bool IsAlive() const { return _area != nullptr; }

private:
	friend class WidgetArea;

	WidgetArea* _area = nullptr;	///< the area watched; nullptr once it is gone
	AreaGuard* _outer = nullptr;	///< the guard that was there before: guards nest
};

//----------------------------------------------------------------------------------------
/// The base class of a widget. Everything runs on the main thread.
//----------------------------------------------------------------------------------------
class WidgetArea : public cinema::GeUserArea
{
	MAXON_DISALLOW_COPY_AND_ASSIGN(WidgetArea);

public:
	WidgetArea();
	virtual ~WidgetArea();

	/// The parameter's value to show.
	/// @param[in] text  What the owner's GetDParameter() answers.
	/// @param[in] several  Several objects are selected and their values differ; @p text is the first one's.
	/// @return  False when @p text is no description of this widget's (a command that comes back, an empty
	///          text): the widget then goes on showing what it has.
	virtual maxon::Bool SetValue(const maxon::String& text, maxon::Bool several) = 0;

	/// The settings of the description entry (DESC_... and the widget's own properties), once, before the
	/// first value arrives.
	virtual void ReadSettings(const cinema::BaseContainer& settings);

	/// Puts into @p state what the widget wants back when the Attribute Manager builds its page anew (how
	/// far it is scrolled): ids of the widget's choice.
	virtual void SaveState(cinema::BaseContainer& state) const;

	/// What SaveState() of the widget that was there before has put into @p state.
	virtual void LoadState(const cinema::BaseContainer& state);

	/// The command sent last, until a new value arrives; empty when there is none.
	const maxon::String& GetCommand() const { return _command; }

	/// Forgets the command: a new value has arrived.
	void ClearCommand() { _command = maxon::String(); }

	/// Moves what ScrollSmoothly() was asked to. (A class that has a timer of its own calls this one's too.)
	virtual void Timer(const cinema::BaseContainer& msg) override;

	/// Asks GetCursor() for the pointer over the area.
	virtual cinema::Int32 Message(const cinema::BaseContainer& msg, cinema::BaseContainer& result) override;

protected:
	/// The pointer to show at (@p x, @p y) of the area: a MOUSE_... number; NOTOK, the default, for the usual one.
	virtual cinema::Int32 GetCursor(cinema::Int32 x, cinema::Int32 y) const { return NOTOK; }

	/// Sends a command to the parameter's owner. @p inDrag: one step of a drag that goes on; the last step
	/// is sent once more with false, which ends the undo step.
	/// @return  False when the area was freed by it: return at once and touch no member.
	maxon::Bool SendCommand(const maxon::String& command, maxon::Bool inDrag = false);

	/// Follows the mouse from a press at (@p x, @p y) until the button is released, and calls @p step(x, y),
	/// in the area's pixels, for every move.
	/// @param[in] channel  The button (BFM_INPUT_MOUSELEFT).
	template <typename STEP> DRAGEND Drag(cinema::Int32 channel, cinema::Int32 x, cinema::Int32 y, STEP&& step)
	{
		return DragWithKeys(channel, x, y, 0, [&step](const DragStep& at)
			{
				if (at.moved)
					step(at.x, at.y);
			});
	}

	/// As Drag(), for a drag that means something else with Shift, Ctrl or Alt: calls @p step(const DragStep&) for every
	/// move, and also while the mouse rests when a modifier key was pressed or let go.
	/// @param[in] qualifier  The keys at the press (BFM_INPUT_QUALIFIER of its message).
	/// @param[in] tick  Milliseconds; above 0, @p step is also called this often while the mouse rests (DragStep::moved
	///                  false): for a list that scrolls while the mouse is held at its edge.
	template <typename STEP> DRAGEND DragWithKeys(cinema::Int32 channel, cinema::Int32 x, cinema::Int32 y, cinema::Int32 qualifier, STEP&& step,
		cinema::Int32 tick = 0)
	{
		AreaGuard guard(*this);
		maxon::Float moveX = 0.0;
		maxon::Float moveY = 0.0;
		maxon::Float mouseX = maxon::Float(x);
		maxon::Float mouseY = maxon::Float(y);
		DragStep at;
		at.x = x;
		at.y = y;
		at.qualifier = qualifier;
		cinema::Int32 lastStep = cinema::GeGetTimer();
		cinema::BaseContainer channels;
		cinema::MOUSEDRAGRESULT result = cinema::MOUSEDRAGRESULT::CONTINUE;
		ReleaseWatch release(channel);
		// NOMOVE: MouseDrag() comes back also while the mouse rests, or a key pressed then would not be seen.
		MouseDragStart(channel, mouseX, mouseY, cinema::MOUSEDRAGFLAGS::DONTHIDEMOUSE | cinema::MOUSEDRAGFLAGS::NOMOVE);
		while ((result = MouseDrag(&moveX, &moveY, &channels)) == cinema::MOUSEDRAGRESULT::CONTINUE)
		{
			if (!guard.IsAlive())
				return DRAGEND::GONE;
			at.moved = moveX != 0.0 || moveY != 0.0;
			if (release.IsReleased(at.moved))
				break;
			const cinema::Int32 keys = GetDragKeys(channel, channels, at.moved);
			const maxon::Bool due = tick > 0 && cinema::GeGetTimer() - lastStep >= tick;
			if (!at.moved && keys == at.qualifier && !due)
			{
				DragRests();
				if (!guard.IsAlive())
					return DRAGEND::GONE;
				// Without a pause the loop would keep one core busy while the mouse rests.
				cinema::GeSleep(1);
				continue;
			}
			// MouseDrag() gives the distance with the sign opposite to the mouse's way (measured in the
			// IPR's picture, ipr/ipr_image_area.cpp).
			mouseX -= moveX;
			mouseY -= moveY;
			at.x = cinema::Int32(mouseX);
			at.y = cinema::Int32(mouseY);
			at.qualifier = keys;
			lastStep = cinema::GeGetTimer();
			step(at);
			if (!guard.IsAlive())
				return DRAGEND::GONE;
		}
		if (!guard.IsAlive())
			return DRAGEND::GONE;
		const maxon::Bool escaped = MouseDragEnd() == cinema::MOUSEDRAGRESULT::ESCAPE || result == cinema::MOUSEDRAGRESULT::ESCAPE;
		return escaped ? DRAGEND::CANCELLED : DRAGEND::DROPPED;
	}

	/// Called again and again during a drag while the mouse rests.
	virtual void DragRests() { }

	/// Opens a context menu at the mouse. Entries have ids from FIRST_POPUP_ID on; "&d&" at the end of a
	/// name greys it out, "&c&" checks it. The area may be gone afterwards (AreaGuard).
	/// @param[in] filter  Typing narrows the open menu to the entries that fit: for a long one.
	/// @return  The chosen entry's id, or 0.
	cinema::Int32 ShowMenu(const cinema::BaseContainer& menu, maxon::Bool filter = false);

	/// Takes the keyboard focus, so that keys reach InputEvent(). For a press of the mouse.
	void TakeFocus();

	/// The mouse of an input event in the area's pixels.
	void GetMouse(const cinema::BaseContainer& msg, cinema::Int32& x, cinema::Int32& y) const;

	/// The height of a line of text; a usual one while the area is not in a dialog yet.
	cinema::Int32 GetLineHeight() const;

	/// Fills @p rect with a colour of Cinema 4D's (COLOR_...).
	void DrawBox(const WidgetRect& rect, cinema::Int32 color);

	/// Draws a one pixel frame along the inside of @p rect.
	void DrawOutline(const WidgetRect& rect, cinema::Int32 color);

	/// Draws one line of text into @p rect, in the middle of its height; a text too long ends in "...".
	/// @param[in] align  DRAWTEXT_HALIGN_LEFT, _CENTER or _RIGHT.
	void DrawLabel(const WidgetRect& rect, const maxon::String& text, cinema::Int32 color, cinema::Int32 align = DRAWTEXT_HALIGN_LEFT);

	/// Draws a checkbox that fills @p rect. @p active false: greyed out.
	void DrawCheckbox(const WidgetRect& rect, maxon::Bool checked, maxon::Bool active);

	/// Draws a slider that fills @p rect: a bar up to @p value (0 to 1) with @p text over it.
	void DrawSlider(const WidgetRect& rect, maxon::Float value, const maxon::String& text, maxon::Bool active);

	/// The value, 0 to 1, a slider drawn in @p rect has with the mouse at @p x.
	static maxon::Float GetSliderValue(const WidgetRect& rect, cinema::Int32 x);

	/// From here on only what lies inside @p rect is drawn, until EndClip(): for rows cut at a list's edge.
	void BeginClip(const WidgetRect& rect);
	/// The whole area is drawn to again.
	void EndClip();

	/// Width of a scrollbar and height of a grip bar, in pixels.
	static constexpr cinema::Int32 SCROLLBAR_WIDTH = 11;
	static constexpr cinema::Int32 GRIP_HEIGHT = 9;

	/// Draws the scrollbar of @p scroll into @p bar.
	void DrawScrollbar(const WidgetRect& bar, const ScrollState& scroll);

	/// A press at (@p x, @p y) of the scrollbar @p bar: on the thumb it is dragged, above or below it the content moves
	/// smoothly by nearly a view, @p page pixels.
	/// @return  False when the area was freed meanwhile: return at once and touch no member.
	maxon::Bool PressScrollbar(const WidgetRect& bar, ScrollState& scroll, cinema::Int32 page, cinema::Int32 x, cinema::Int32 y);

	/// The wheel over a content of rows: heads for a place some pixels further, smoothly.
	/// @return  Whether the wheel was used: false with all of the content in view, when it is the page's.
	maxon::Bool ScrollByWheel(const cinema::BaseContainer& msg, ScrollState& scroll);

	/// Moves @p scroll in small steps to where it is headed, with a timer of the area's. @p scroll is a member of the area.
	void ScrollSmoothly(ScrollState& scroll);

	/// Draws the bar at an area's lower edge by which it is dragged higher or lower.
	void DrawGrip(const WidgetRect& grip);

	/// A press at (@p x, @p y) of the grip bar: calls @p resize(height), a height for the area between @p minimum and
	/// @p maximum, for every move; @p resize keeps it and calls LayoutChanged(). Escape gives the height from before.
	/// @return  False when the area was freed meanwhile.
	template <typename RESIZE> maxon::Bool DragGrip(cinema::Int32 x, cinema::Int32 y, cinema::Int32 minimum, cinema::Int32 maximum, RESIZE&& resize)
	{
		AreaGuard guard(*this);
		const cinema::Int32 before = GetHeight();
		cinema::Int32 height = before;
		const DRAGEND end = Drag(cinema::BFM_INPUT_MOUSELEFT, x, y, [&](cinema::Int32, cinema::Int32 mouseY)
			{
				const cinema::Int32 wanted = maxon::ClampValue(before + mouseY - y, minimum, maximum);
				if (wanted == height)
					return;
				height = wanted;
				resize(height);
			});
		if (end == DRAGEND::GONE)
			return false;
		if (end == DRAGEND::CANCELLED && height != before)
			resize(before);
		return guard.IsAlive();
	}

private:
	friend class AreaGuard;

	/// The modifier keys during a drag. @p channels: what MouseDrag() gave, which is not known to be fresh while the
	/// mouse rests; the button's state is asked then.
	cinema::Int32 GetDragKeys(cinema::Int32 channel, const cinema::BaseContainer& channels, maxon::Bool moved) const;

	AreaGuard* _guard = nullptr;	///< the innermost guard watching this area
	ScrollState* _moving = nullptr;	///< what ScrollSmoothly() moves; nullptr at rest
	maxon::String _command;				///< GetCommand()
};

} // namespace cyclesrender

#endif // CYCLESRENDER_WIDGET_AREA_H__
