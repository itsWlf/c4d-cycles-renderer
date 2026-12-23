// SPDX-License-Identifier: Apache-2.0
// What keeps the IPR following the document, for the place that shows it (ipr_follow.h). Shared by the IPR
// window (ipr_dialog.cpp) and the view's driver (viewport_ipr.cpp) since 0.4.0, so that the two do exactly the same.

#include "c4d.h"
#include "maxon/atomictypes.h"

#include "../ids.h"
#include "../prefs/settings.h"
#include "ipr_controller.h"
#include "ipr_dialog.h"
#include "ipr_follow.h"
#include "ipr_trace.h"
#include "viewport_ipr.h"

namespace cyclesrender
{

// For IsIprInModalLoop(), on any thread: a driver runs, the IPR renders and the Preferences' live updates are on (set by
// the driver's timer, which stops only in a modal loop; so a switch of the preference counts from the next tick), and
// when the timer last ran (GeGetMilliSeconds, whole ms).
static maxon::AtomicBool g_following;
static maxon::AtomicBool g_optimized;	// the Preferences' "Optimized Live Updates" at the last timer tick
static maxon::AtomicInt64 g_lastTimerMs;
// When the driver's timer last ran (GeGetMilliSeconds), for the main thread.
static maxon::Float64 g_lastTimer = 0.0;

// The driver's timer has not run for this long: Cinema 4D is in a modal loop.
static const maxon::Float64 STARVED_MILLISECONDS = 3.0 * IPR_TIMER_MILLISECONDS;

void IprFollowTimer(IprShowFrame show)
{
	g_lastTimer = cinema::GeGetMilliSeconds();
	g_lastTimerMs.Set(maxon::Int64(g_lastTimer));
	IprController& ipr = IprController::Get();
	ipr.Tick();
	g_following.Set(ipr.GetState() == IPRSTATE::RUNNING && GetIprLiveUpdates());
	g_optimized.Set(GetIprOptimizedUpdates());
	show();	// normally the frame thread's message got here first
}

void IprFollowEvaluated(maxon::Bool evaluated, IprShowFrame show)
{
	// Only in a modal loop, as in IprFollowCoreMessage(): otherwise the change event and the timer do it. And only with
	// live updates: a call handed over before the preference went off is dropped.
	if (cinema::GeGetMilliSeconds() - g_lastTimer <= STARVED_MILLISECONDS || !GetIprLiveUpdates())
		return;
	const maxon::TimeValue started = maxon::TimeValue::GetTime();
	finally { TraceIpr("follow_ms", (maxon::TimeValue::GetTime() - started).GetMilliseconds()); };
	TraceIpr("evaluated");
	// For measurements: whether Cinema 4D says a view is being drawn (another thread at work on the document).
	if (IsIprTracing())
		TraceIpr("view_drawing", (evaluated ? 2.0 : 0.0) + (cinema::CheckIsRunning(cinema::CHECKISRUNNING::VIEWDRAWING) ? 1.0 : 0.0));
	// With "Optimized Live Updates" whatever can be sent alone follows (the camera's values, the lights, the place of an
	// object typed or dragged in the Coordinates tab, and at the end of an evaluation the meshes of generators and
	// deformed objects that changed); without it the lights alone. Never the whole scene: this is inside an evaluation
	// of the document.
	if (GetIprOptimizedUpdates())
		IprController::Get().FollowStep(false, evaluated);
	else
		IprController::Get().FollowLights();
	show();
}

void IprFollowCoreMessage(cinema::Int32 id, const cinema::BaseContainer& msg, IprShowFrame show)
{
	// EVMSG_CHANGE: something in a document changed. EVMSG_DOCUMENTRECALCULATED: Cinema 4D has evaluated the scene for
	// its own redraw, so the caches the exporter reads are current.
	if (id == ID_CORE_MESSAGE)
	{
		// The frame thread has a new frame.
		TraceIpr("framemsg");
		show();
		return;
	}
	if (IsIprTracing())
	{
		if (id == EVMSG_CHANGE)
			TraceIpr("change");
		else if (id == EVMSG_DOCUMENTRECALCULATED)
			TraceIpr("recalc");
		else if (id == EVMSG_ASYNCEDITORMOVE)
			TraceIpr("editormove", maxon::Float64(reinterpret_cast<maxon::UInt>(msg.GetVoid(cinema::BFM_CORE_PAR1))));
		else
			TraceIpr("core", maxon::Float64(id));
	}
	// While Cinema 4D is in a modal loop, such as a tool's drag in a view, the driver's timer does not run (measured:
	// not once during an emulated drag, so the IPR followed a drag only at its end), but a tool tells the managers about
	// every step at once (EVMSG_ASYNCEDITORMOVE, sent with GeSyncMessage). Then the IPR does here what the timer would:
	// it sends what changed while Blender is idle and shows the newest frame. Any other message in such a loop sends
	// what can be sent without a whole export (below). With the Preferences' live updates off none of this: the loop's
	// change is sent when it has ended, by the change event and the timer.
	//
	// With "Optimized Live Updates" a step sends only what moves (IprController::FollowStep), and a tool's message is
	// taken as it says: its first parameter tells the first, a further and the last step of a drag, so every step is
	// followed at once whether or not the timer runs (a step that was followed here costs the timer nothing more: no
	// counter of the document has moved since), and the last one brings the whole export. Without the switch the whole
	// scene is exported at every step of a tool's drag while the timer starves, and any other message sends the camera
	// and the lights.
	const maxon::Bool starved = cinema::GeGetMilliSeconds() - g_lastTimer > STARVED_MILLISECONDS;
	const maxon::Bool live = GetIprLiveUpdates();
	const maxon::Bool optimized = live && GetIprOptimizedUpdates();
	IprController& ipr = IprController::Get();
	if (id == EVMSG_ASYNCEDITORMOVE)
	{
		if (!live)
		{
			if (starved)
				TraceIpr("drag_held");
		}
		else if (optimized)
		{
			TraceIpr("drag_step");
			if (maxon::Int(reinterpret_cast<maxon::UInt>(msg.GetVoid(cinema::BFM_CORE_PAR1))) == MOVE_END)
			{
				TraceIpr("drag_end");
				ipr.MarkSceneChanged();
				ipr.Tick();
			}
			else
			{
				ipr.FollowStep(true);
			}
			show();
		}
		else if (starved)
		{
			TraceIpr("drag_step");
			ipr.MarkSceneChanged();
			ipr.Tick();
			show();
		}
	}
	else if (starved && live)
	{
		if (optimized)
		{
			// (Whatever the message is, another thread may be evaluating the document: no cache is read.)
			ipr.FollowStep(false, false);
		}
		else
		{
			ipr.FollowCamera();
			ipr.FollowLights();
		}
		show();
	}
	// A finished edit is exported whole. A redraw (Cinema 4D evaluated the scene for it) only if the document's change
	// counters moved: every redraw of a view sends this message, also when only the view was navigated
	// (IprController::NoteRedraw).
	if (id == EVMSG_CHANGE)
	{
		ipr.MarkSceneChanged();
		if (ipr.GetState() == IPRSTATE::STOPPED)
			ipr.SetEngineOverride(ipr.GetEngineOverride());
	}
	else if (id == EVMSG_DOCUMENTRECALCULATED)
	{
		ipr.NoteRedraw();
	}
}

void FollowIprEdit()
{
	// A quarter of the time at most, however heavy the scene, and no more often than frames are shown.
	static const maxon::Float64 QUIET_FACTOR = 3.0;
	static maxon::Float64 s_next = 0.0;
	IprController& ipr = IprController::Get();
	const maxon::Float64 started = cinema::GeGetMilliSeconds();
	if (ipr.GetState() != IPRSTATE::RUNNING || !GetIprLiveUpdates() || started < s_next)
		return;
	TraceIpr("panel_step");
	ipr.MarkSceneChanged();
	ipr.Tick();
	const maxon::Float64 ended = cinema::GeGetMilliSeconds();
	s_next = ended + maxon::Max((ended - started) * QUIET_FACTOR, IPR_FRAME_SECONDS * 1000.0);
	FollowIprEvaluation(false);
}

void IprFollowEnd()
{
	g_following.Set(false);
}

maxon::Bool IsIprInModalLoop()
{
	return g_following.LoadRelaxed() && cinema::GeGetMilliSeconds() - maxon::Float64(g_lastTimerMs.LoadRelaxed()) > STARVED_MILLISECONDS;
}

maxon::Bool IsIprOptimizedInLoop()
{
	return g_optimized.LoadRelaxed();
}

void FollowIprEvaluation(maxon::Bool evaluated)
{
	if (IsIprInView())
		FollowViewportIprEvaluation(evaluated);
	else
		FollowIprEvaluationInWindow(evaluated);
}

} // namespace cyclesrender
