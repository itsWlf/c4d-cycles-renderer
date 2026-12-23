// SPDX-License-Identifier: Apache-2.0
// The open list of a drop-down of the node graph panel: a small window without a frame right under the drop-down, as wide as it at
// least, like the list of Cinema 4D's own drop-downs. (ShowPopupMenu() takes a place on the screen but no width, and answers only when it is
// closed; a combo box cannot lie on a user area.)

#ifndef CYCLESRENDER_OPTION_LIST_H__
#define CYCLESRENDER_OPTION_LIST_H__

#include "c4d.h"
#include "c4d_gui.h"
#include "maxon/delegate.h"

namespace cyclesrender
{

/// What the window shows: the rows, the current one marked, the one under the mouse or the arrow keys lit up.
class OptionListArea : public cinema::GeUserArea
{
public:
	/// Told the row chosen, or NOTOK for Escape.
	using Chosen = maxon::Delegate<void(maxon::Int)>;

	maxon::Result<void> Set(const maxon::BaseArray<maxon::String>& labels, maxon::Int current, cinema::Int32 rowHeight, maxon::Int visible, Chosen&& chosen);

	virtual cinema::Bool GetMinSize(cinema::Int32& w, cinema::Int32& h) override;
	virtual void DrawMsg(cinema::Int32 x1, cinema::Int32 y1, cinema::Int32 x2, cinema::Int32 y2, const cinema::BaseContainer& msg) override;
	virtual cinema::Bool InputEvent(const cinema::BaseContainer& msg) override;
	virtual cinema::Int32 Message(const cinema::BaseContainer& msg, cinema::BaseContainer& result) override;

private:
	void LightUp(maxon::Int row, maxon::Bool scroll);
	maxon::Int FindRow(cinema::Int32 y) const;

	maxon::BaseArray<maxon::String> _labels;
	maxon::Int _current = NOTOK;
	maxon::Int _lit = NOTOK;
	maxon::Int _first = 0;							///< the row at the top
	maxon::Int _visible = 1;						///< rows that fit
	cinema::Int32 _rowHeight = 20;
	Chosen _chosen;
};

//----------------------------------------------------------------------------------------
/// The window. One at a time; main thread.
//----------------------------------------------------------------------------------------
class OptionList : public cinema::GeDialog
{
public:
	/// Opens it under the box at (@p x, @p y) of the screen that is @p width wide and @p height high, or above it where there is no room below.
	/// @p chosen is called once when a row was taken, after the window has closed; not when it is left without.
	maxon::Bool Show(cinema::Int32 x, cinema::Int32 y, cinema::Int32 width, cinema::Int32 height, const maxon::BaseArray<maxon::String>& labels, maxon::Int current, maxon::Delegate<void(maxon::Int)>&& chosen);
	maxon::Bool IsShown() const { return _open; }
	/// Closes it without a choice.
	void Dismiss() { Leave(NOTOK); }

	virtual cinema::Bool CreateLayout() override;
	virtual cinema::Bool InitValues() override;
	virtual void Timer(const cinema::BaseContainer& msg) override;
	virtual void DestroyWindow() override;

private:
	void Leave(maxon::Int row);

	OptionListArea _area;
	maxon::Bool _open = false;
	maxon::Int _away = 0;								///< ticks without the focus
	maxon::Delegate<void(maxon::Int)> _chosen;
};

} // namespace cyclesrender

#endif // CYCLESRENDER_OPTION_LIST_H__
