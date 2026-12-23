// SPDX-License-Identifier: Apache-2.0
// Magic Bullet Looks on the IPR's picture: a thread that gives each live frame the look of the Render Settings.
// In progress (0.5.0): built and measured with another post effect in its place, not yet tried with Magic Bullet Looks
// itself (docs/roadmap.md, "Planned features").

#ifndef CYCLESRENDER_IPR_LOOKS_H__
#define CYCLESRENDER_IPR_LOOKS_H__

#include "c4d.h"
#include "maxon/spinlock.h"

#include "../platform/shared_memory.h"
#include "../session/frame_reader.h"
#include "../videopost/looks_pass.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
/// While the active document's render settings have Magic Bullet Looks switched on, the window hands its frames to this
/// thread and shows what comes back, as Cinema 4D grades a final frame (videopost/looks_pass.h). Blender knows nothing of the look:
/// a changed look is put on the newest frame again, and the render goes on. Only the newest frame counts: one that comes while the
/// thread is busy replaces the one waiting.
//----------------------------------------------------------------------------------------
class IprLooks : public cinema::C4DThread
{
	MAXON_DISALLOW_COPY_AND_ASSIGN(IprLooks);

public:
	IprLooks() = default;
	virtual ~IprLooks();

	virtual void Main() override;
	virtual const cinema::Char* GetThreadName() override { return "CyclesRenderLooks"; }

	//----------------------------------------------------------------------------------------
	/// Main thread: takes up what @p doc's render settings say about the look now.
	/// @param[in] pictureOnly  Whether the IPR shows the picture itself: a render pass gets no look, as in a final frame.
	/// @return                 True when that changed since the last call: the frame on screen is due again.
	//----------------------------------------------------------------------------------------
	maxon::Bool Follow(cinema::BaseDocument* doc, maxon::Bool pictureOnly);
	/// Whether frames get a look (as of the last Follow()).
	maxon::Bool IsOn() const { return _on; }

	/// Main thread: @p frame (as Blender sent it) is the newest one. The two swap their pixel buffers. The look is put on the part
	/// [@p x0, @p x1) x [@p y0, @p y1), the camera's picture. @p cameraAspect comes back with the graded frame.
	void Submit(Frame& frame, maxon::Int32 x0, maxon::Int32 y0, maxon::Int32 x1, maxon::Int32 y1, maxon::Float64 cameraAspect);
	/// Main thread: the newest frame again, after Follow() returned true.
	void SubmitAgain();
	/// Main thread: the newest graded frame, once; false without a new one.
	maxon::Bool Take(Frame& frame, maxon::Float64& cameraAspect);
	/// Main thread: the last submitted frame as Blender sent it, once, for a look that was switched off.
	maxon::Bool TakeUngraded(Frame& frame, maxon::Float64& cameraAspect);
	/// Main thread: whether the last submitted frame has the content of @p frame.
	maxon::Bool HasContent(const Frame& frame) const;

private:
	/// A frame and the part of it that gets the look.
	struct Job
	{
		Frame frame;
		maxon::Int32 x0 = 0, y0 = 0, x1 = 0, y1 = 0;
		maxon::Float64 cameraAspect = 0.0;
	};
	static maxon::Result<void> CopyJob(const Job& from, Job& to);

	maxon::Bool _on = false;							///< main thread only, like the three below
	maxon::String _key;										///< the look and the colour settings it was prepared for
	maxon::String _reported;							///< the last problem written to the console
	Job _raw;															///< the newest frame as Blender sent it

	maxon::Spinlock _lock;								///< guards the members up to _failure
	Job _waiting;													///< a copy of _raw for the thread
	maxon::Bool _hasWaiting = false;
	LooksPass* _newPass = nullptr;				///< owned: prepared by the main thread, not taken over by the thread yet
	Job _done;
	maxon::Bool _hasDone = false;
	maxon::Int32 _round = 0;							///< counts Follow()'s changes: a frame graded for an earlier one is dropped
	maxon::String _failure;								///< what the thread has to tell the user

	platform::Signal _wake;
	LooksPass* _pass = nullptr;						///< owned; the thread's, like _work
	Job _work;
};

} // namespace cyclesrender

#endif // CYCLESRENDER_IPR_LOOKS_H__
