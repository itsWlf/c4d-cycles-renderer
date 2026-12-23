// SPDX-License-Identifier: Apache-2.0
// "Pick in View" of the Cycles Camera tag's Depth of Field tab (0.5.0): after the button the next click in one of Cinema
// 4D's views, or in the picture of the IPR window (ipr/ipr_image_area.cpp), puts the distance from the camera to the surface under the pointer into the tag's Focus Distance.
//
// It needs no hook of its own. A scene hook is asked about every mouse press, key and pointer position in every view, before
// the active tool, and the plugin has one: ipr/ipr_scenehook.cpp hands those three on to the functions here, which do nothing
// while no pick is waiting. The timer of the plugin's message hook (materials/baked_files.cpp) sees what happens outside the
// views: Escape, and a click elsewhere, end the pick.
//
// The distance is measured as Blender focuses, and as the tag measures its Focus Object: along the camera's view axis, to
// the plane the point lies in. Everything runs on the main thread.

#ifndef CYCLESRENDER_FOCUS_PICKER_H__
#define CYCLESRENDER_FOCUS_PICKER_H__

#include "c4d.h"

namespace cyclesrender
{

/// The next click in a view sets the focus distance of @p tag. While one is waiting for the same tag: calls it off.
void StartFocusPick(cinema::BaseTag* tag);

/// Milliseconds until the timer of the message hook is wanted next: @p otherwise while no pick is waiting.
cinema::Int32 GetFocusPickTimer(cinema::Int32 otherwise);

/// The message hook's timer.
void FocusPickTimer();

/// A press of the mouse in the view @p bd (SceneHookData::MouseInput). True when it was the pick's.
maxon::Bool FocusPickMouse(cinema::BaseDocument* doc, cinema::BaseDraw* bd, const cinema::BaseContainer& msg);

/// Whether a pick waits for its click.
maxon::Bool IsFocusPickWaiting();

/// A press of the mouse in the IPR's picture while a pick waits, at the point (@p imageX, @p imageY) of the frame on screen of
/// @p shownWidth x @p shownHeight pixels (IprPictureRay). True when it was the pick's; the picture then does nothing with it.
maxon::Bool FocusPickPicture(const cinema::BaseContainer& msg, maxon::Float64 imageX, maxon::Float64 imageY, maxon::Int32 shownWidth, maxon::Int32 shownHeight);

/// A key in a view (SceneHookData::KeyboardInput) or the IPR's picture. True when it was the pick's: Escape.
maxon::Bool FocusPickKey(const cinema::BaseContainer& msg);

/// The pointer over a view (SceneHookData::GetCursorInfo) or the IPR's picture. True when @p bc was filled.
maxon::Bool FocusPickCursor(cinema::BaseContainer& bc);

/// For the test hook (ipr/ipr_testhook.h, "focuspick"), because a mouse message posted to one of Cinema 4D's views is not taken:
/// "press <x> <y> [<channel> [<qualifier>]]" is a press in the active view, "key <key>" a key, anything else only asks. Answers
/// {"taken", "waiting", "presses" and "pointers" (how often the scene hook handed a press or the pointer on), as JSON.
maxon::String FocusPickAnswer(const maxon::String& argument);

} // namespace cyclesrender

#endif // CYCLESRENDER_FOCUS_PICKER_H__
