// SPDX-License-Identifier: Apache-2.0
// The field a value is typed into (typing_field.h).

#include "c4d.h"
#include "c4d_gui.h"

#include "typing_field.h"

namespace cyclesrender
{

enum
{
	ID_FIELD = 1000,
	ID_AFTER			///< a second field nobody sees: Tab goes there, which is how it is noticed
};

static const cinema::Int32 TIMER_MILLISECONDS = 30;
// Ticks without the focus after which the field counts as left once it had it, and after which it is given up when it never got it: on a
// busy machine the first focus can take longer than a user needs to click elsewhere.
static const maxon::Int AWAY_TICKS = 10;
static const maxon::Int FIRST_FOCUS_TICKS = 170;
// Until it has had the focus it asks for it again, for the first second: later the user has gone elsewhere.
static const maxon::Int ASK_AGAIN_EVERY = 5;
static const maxon::Int ASK_AGAIN_UNTIL = 30;

maxon::Bool TypingField::Show(cinema::Int32 x, cinema::Int32 y, cinema::Int32 width, cinema::Int32 height, const maxon::String& text, maxon::Delegate<void(TYPED, const maxon::String&)>&& left)
{
	if (_open)
		return false;
	_text = text;
	_width = width;
	_height = height;
	_away = 0;
	_focused = false;
	_left = std::move(left);
	_open = Open(cinema::DLG_TYPE::ASYNC_POPUPEDIT, 0, x, y, width, height) != 0;
	return _open;
}

cinema::Bool TypingField::CreateLayout()
{
	GroupBegin(0, cinema::BFH_SCALEFIT | cinema::BFV_SCALEFIT, 2, 1, maxon::String(), 0);
	GroupBorderSpace(0, 0, 0, 0);
	GroupSpace(0, 0);
	AddEditText(ID_FIELD, cinema::BFH_SCALEFIT | cinema::BFV_SCALEFIT, _width, _height);
	AddEditText(ID_AFTER, cinema::BFH_LEFT, 1, _height);
	GroupEnd();
	return true;
}

cinema::Bool TypingField::InitValues()
{
	SetString(ID_FIELD, _text);
	Activate(ID_FIELD);
	SetTimer(TIMER_MILLISECONDS);
	return true;
}

void TypingField::Leave(TYPED how)
{
	if (!_open)
		return;
	_open = false;
	maxon::String text;
	GetString(ID_FIELD, text);
	SetTimer(0);
	const maxon::Delegate<void(TYPED, const maxon::String&)> left = std::move(_left);
	Close();
	left(how, text);
}

cinema::Bool TypingField::Command(cinema::Int32 id, const cinema::BaseContainer& msg)
{
	// (Measured: Enter in the field comes as the button OK, which there need not be.)
	if (id == cinema::DLG_OK)
		Leave(TYPED::DONE);
	else if (id == cinema::DLG_CANCEL || msg.GetInt32(cinema::BFM_ACTION_ESC))
		Leave(TYPED::CANCELLED);
	else if (msg.GetInt32(cinema::BFM_ACTION_KEYUP))
		Leave(TYPED::BACK);
	else if (msg.GetInt32(cinema::BFM_ACTION_KEYDOWN))
		Leave(TYPED::NEXT);
	return true;
}

void TypingField::Timer(const cinema::BaseContainer& msg)
{
	if (!_open)
		return;
	if (IsActive(ID_FIELD))
	{
		_focused = true;
		_away = 0;
	}
	else if (IsActive(ID_AFTER))
	{
		cinema::BaseContainer keys;
		const maxon::Bool back = cinema::GetInputState(cinema::BFM_INPUT_KEYBOARD, cinema::KEY_TAB, keys) && (keys.GetInt32(cinema::BFM_INPUT_QUALIFIER) & cinema::QSHIFT);
		Leave(back ? TYPED::BACK : TYPED::NEXT);
	}
	else if (++_away > (_focused ? AWAY_TICKS : FIRST_FOCUS_TICKS))
	{
		// The focus is in another window: a click there ends the typing, as in Cinema 4D's own fields. (Without it nothing was typed.)
		Leave(_focused ? TYPED::DONE : TYPED::CANCELLED);
	}
	else if (!_focused && _away <= ASK_AGAIN_UNTIL && _away % ASK_AGAIN_EVERY == 0)
	{
		// The field before this one, which Tab left, may still be closing when this one opens and then takes the focus with it.
		Activate(ID_FIELD);
	}
}

void TypingField::DestroyWindow()
{
	// Closed by something else (Escape does it in a window of this kind): nothing is taken over.
	if (!_open)
		return;
	_open = false;
	const maxon::Delegate<void(TYPED, const maxon::String&)> left = std::move(_left);
	left(TYPED::CANCELLED, maxon::String());
}

} // namespace cyclesrender
