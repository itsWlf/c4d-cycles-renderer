// SPDX-License-Identifier: Apache-2.0
// What keeps the IPR following the document, for the place that shows its picture (0.4.0): a timer that ticks the
// controller, Cinema 4D's core messages, and the evaluations the scene hook reports in a modal loop. Until 0.4.0 this was
// the IPR window's own code (ipr_dialog.cpp); the window drives it while the IPR shows in the window, and the plugin's
// message plugin while it shows in one of Cinema 4D's views (ipr/viewport_ipr.h), so that one session follows the
// document the same way in either place. Exactly one of the two drives at a time (IsIprInView).
//
// Main thread, but for IsIprInModalLoop() and IsIprOptimizedInLoop(), which any thread may ask.

#ifndef CYCLESRENDER_IPR_FOLLOW_H__
#define CYCLESRENDER_IPR_FOLLOW_H__

#include "c4d.h"

namespace cyclesrender
{

/// How often the driver's timer looks at the controller: it shows a new frame, follows the camera and refreshes what
/// is shown at this pace.
static const cinema::Int32 IPR_TIMER_MILLISECONDS = 15;

/// While frames keep coming at most one per this time is shown, always the newest, and the last one in any case
/// (FrameWatcher::Take holds a frame back and announces it again when its time has come). The bridge publishes at most
/// as often (bridge/c4d_bridge/viewport/__init__.py, PUBLISH_SECONDS).
static const maxon::Float64 IPR_FRAME_SECONDS = 1.0 / 30.0;

/// The place's way of showing the newest frame (the window's picture, the view's). Main thread.
using IprShowFrame = void (*)();

//----------------------------------------------------------------------------------------
/// What the driver's timer does for the controller: notes that the timer ran (a timer that stops running means a modal
/// loop: IsIprInModalLoop), ticks the controller (IprController::Tick), notes whether the IPR follows changes while they
/// are made, and shows the newest frame. The caller first gives the controller its place's size.
//----------------------------------------------------------------------------------------
void IprFollowTimer(IprShowFrame show);

//----------------------------------------------------------------------------------------
/// A core message for the driver: a frame (ID_CORE_MESSAGE), a finished edit (EVMSG_CHANGE: the scene is exported
/// whole), a redraw (EVMSG_DOCUMENTRECALCULATED: IprController::NoteRedraw), a tool's step (EVMSG_ASYNCEDITORMOVE), and
/// in a modal loop whatever can be sent without a whole export (docs/architecture.md, "The IPR").
//----------------------------------------------------------------------------------------
void IprFollowCoreMessage(cinema::Int32 id, const cinema::BaseContainer& msg, IprShowFrame show);

//----------------------------------------------------------------------------------------
/// The document was evaluated, or a frame arrived, in a modal loop (the scene hook, through FollowIprEvaluation): what
/// can be sent alone follows (IprController::FollowStep with the Preferences' "Optimized Live Updates", else
/// IprController::FollowLights) and the newest frame is shown. Outside a modal loop nothing.
/// @param[in] evaluated  The call is the scene hook's at the end of an evaluation on the main thread: the document's
///                       caches can be read.
//----------------------------------------------------------------------------------------
void IprFollowEvaluated(maxon::Bool evaluated, IprShowFrame show);

//----------------------------------------------------------------------------------------
/// Main thread, from a drag loop of the plugin's own window (0.5.0; the node graph panel's sliders): a material was changed and
/// the drag goes on. No message and no timer reaches the driver in such a loop, and a material's change shows in no counter of the
/// document, so the scene is exported whole here, as at a finished edit, and the newest frame shown. A call that comes before
/// three times the length of the last export has passed is left out; the change event after the drag brings what is missing.
/// Nothing while the IPR does not render or the Preferences' live updates are off.
//----------------------------------------------------------------------------------------
void FollowIprEdit();

/// The driver stops driving (the window closes, the IPR leaves the view): a timer that stands still from now on is no
/// modal loop.
void IprFollowEnd();

/// Any thread: a driver runs, the IPR renders, the Preferences' live updates are on (prefs/settings.h,
/// GetIprLiveUpdates), and the driver's timer has not run for three periods, so Cinema 4D is in a modal loop (a drag in
/// a view or in the Attribute Manager) that the IPR follows. For ipr_scenehook.h.
maxon::Bool IsIprInModalLoop();
/// Any thread: the Preferences' "Optimized Live Updates" as the driver's timer last read it.
maxon::Bool IsIprOptimizedInLoop();

//----------------------------------------------------------------------------------------
/// Main thread: the active document has been evaluated, or a frame arrived (ipr_scenehook.h). Hands the call to the
/// place that drives (IprFollowEvaluated): the window, or the view (ipr/viewport_ipr.h).
/// @param[in] evaluated  As for IprFollowEvaluated.
//----------------------------------------------------------------------------------------
void FollowIprEvaluation(maxon::Bool evaluated);

} // namespace cyclesrender

#endif // CYCLESRENDER_IPR_FOLLOW_H__
