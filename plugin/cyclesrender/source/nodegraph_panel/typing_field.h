// SPDX-License-Identifier: Apache-2.0
// The field a value of the node graph panel is typed into: a small window without a frame, with one edit field, exactly over the value.
// (No edit field can lie on a user area. Cinema 4D's own PopupEditText() does the same but for one thing: Tab does not leave it,
// measured in 2024.5.1.)

#ifndef CYCLESRENDER_TYPING_FIELD_H__
#define CYCLESRENDER_TYPING_FIELD_H__

#include "c4d.h"
#include "c4d_gui.h"

namespace cyclesrender
{

/// How a field was left.
enum class TYPED
{
	DONE = 0,		///< Enter, or a click elsewhere: the text counts
	NEXT,				///< Tab: it counts, and the next value follows
	BACK,				///< Shift + Tab: it counts, and the one before follows
	CANCELLED		///< Escape
} MAXON_ENUM_LIST(TYPED);

//----------------------------------------------------------------------------------------
/// The window. One at a time; it can be opened again when it was left. Main thread.
//----------------------------------------------------------------------------------------
class TypingField : public cinema::GeDialog
{
public:
	/// Opens it at a place on the screen with @p text selected. @p left is called once, when it has been closed.
	maxon::Bool Show(cinema::Int32 x, cinema::Int32 y, cinema::Int32 width, cinema::Int32 height, const maxon::String& text, maxon::Delegate<void(TYPED, const maxon::String&)>&& left);

	/// Whether it is open and has the focus: keys go into it.
	maxon::Bool IsReady() const { return _open && _focused && _away == 0; }

	virtual cinema::Bool CreateLayout() override;
	virtual cinema::Bool InitValues() override;
	virtual cinema::Bool Command(cinema::Int32 id, const cinema::BaseContainer& msg) override;
	virtual void Timer(const cinema::BaseContainer& msg) override;
	virtual void DestroyWindow() override;

private:
	void Leave(TYPED how);

	maxon::String _text;
	cinema::Int32 _width = 0;
	cinema::Int32 _height = 0;
	maxon::Bool _open = false;
	maxon::Bool _focused = false;	///< it had the focus at least once
	maxon::Int _away = 0;					///< ticks without the focus
	maxon::Delegate<void(TYPED, const maxon::String&)> _left;
};

} // namespace cyclesrender

#endif // CYCLESRENDER_TYPING_FIELD_H__
