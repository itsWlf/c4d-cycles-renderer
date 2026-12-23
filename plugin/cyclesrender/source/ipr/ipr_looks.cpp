// SPDX-License-Identifier: Apache-2.0
// Magic Bullet Looks on the IPR's picture (ipr_looks.h).
// In progress (0.5.0): built and measured with another post effect in its place, not yet tried with Magic Bullet Looks
// itself (docs/roadmap.md, "Planned features").

#include "c4d.h"
#include "c4d_videopost.h"

#include "../ids.h"
#include "../scene/redshift_view.h"
#include "../videopost/render_settings_map.h"
#include "ipr_image_area.h"
#include "ipr_looks.h"
#include "ipr_trace.h"

namespace cyclesrender
{

// How long the idle thread sleeps before it looks whether it is to end.
static const int IDLE_MILLISECONDS = 20;

IprLooks::~IprLooks()
{
	End(true);
	DeleteObj(_pass);
	DeleteObj(_newPass);
	platform::SignalClose(_wake);
}

maxon::Result<void> IprLooks::CopyJob(const Job& from, Job& to)
{
	iferr_scope;
	to.frame.pixels.CopyFrom(from.frame.pixels) iferr_return;
	to.frame.width = from.frame.width;
	to.frame.height = from.frame.height;
	to.frame.frameId = from.frame.frameId;
	to.frame.contentHash = from.frame.contentHash;
	to.x0 = from.x0;
	to.y0 = from.y0;
	to.x1 = from.x1;
	to.y1 = from.y1;
	to.cameraAspect = from.cameraAspect;
	return maxon::OK;
}

maxon::Bool IprLooks::Follow(cinema::BaseDocument* doc, maxon::Bool pictureOnly)
{
	maxon::String failure;
	{
		maxon::ScopedLock guard(_lock);
		std::swap(failure, _failure);
	}
	if (failure.IsPopulated() && failure != _reported)
	{
		_reported = failure;
		ApplicationOutput("Cycles Render IPR: @", failure);
	}

	maxon::String key;
	const cinema::BaseVideoPost* const look = pictureOnly ? LooksPass::FindLook(doc) : nullptr;
	if (look)
	{
		// The time: a look can hold something animated (grain).
		key = FormatString("@|@|@|@", reinterpret_cast<maxon::UInt>(look), look->GetDirty(cinema::DIRTYFLAGS::DATA), doc->GetTime().Get(), GetDisplayKey(doc));
		// With Redshift's view a final frame's look works on that view's display values, which the window makes itself later.
		if (GetRedshiftView(doc, GetDocumentRenderSettings(doc)).acts)
		{
			const maxon::String line = "Cycles Render IPR: the picture is shown without Magic Bullet Looks, because the document gets Redshift's view. Final frames have the look."_s;
			if (line != _reported)
				ApplicationOutput(line);
			_reported = line;
			key = maxon::String();
		}
	}
	if (key == _key)
		return false;
	_key = key;

	LooksPass* pass = nullptr;
	if (key.IsPopulated())
	{
		iferr (pass = NewObj(LooksPass))
			pass = nullptr;
		if (pass)
		{
			iferr (pass->Prepare(doc))
			{
				ApplicationOutput("Cycles Render IPR: Magic Bullet Looks could not be prepared, the picture is shown without it: @", err);
				DeleteObj(pass);
			}
		}
	}
	_on = pass != nullptr;
	{
		maxon::ScopedLock guard(_lock);
		std::swap(_newPass, pass);
		++_round;
		_hasWaiting = false;
		_hasDone = false;
	}
	DeleteObj(pass);	// one the thread never took over
	if (_on && !IsRunning())
	{
		platform::SignalClose(_wake);
		platform::SignalCreate(nullptr, _wake);
		Start();
	}
	return true;
}

void IprLooks::Submit(Frame& frame, maxon::Int32 x0, maxon::Int32 y0, maxon::Int32 x1, maxon::Int32 y1, maxon::Float64 cameraAspect)
{
	std::swap(_raw.frame, frame);
	_raw.x0 = x0;
	_raw.y0 = y0;
	_raw.x1 = x1;
	_raw.y1 = y1;
	_raw.cameraAspect = cameraAspect;
	SubmitAgain();
}

void IprLooks::SubmitAgain()
{
	if (!_on || _raw.frame.width < 1)
		return;
	Job copy;
	iferr (CopyJob(_raw, copy))
		return;
	{
		maxon::ScopedLock guard(_lock);
		std::swap(_waiting, copy);
		_hasWaiting = true;
	}
	platform::SignalSet(_wake);
}

maxon::Bool IprLooks::Take(Frame& frame, maxon::Float64& cameraAspect)
{
	maxon::ScopedLock guard(_lock);
	if (!_hasDone)
		return false;
	_hasDone = false;
	std::swap(frame, _done.frame);
	cameraAspect = _done.cameraAspect;
	return true;
}

maxon::Bool IprLooks::TakeUngraded(Frame& frame, maxon::Float64& cameraAspect)
{
	if (_raw.frame.width < 1)
		return false;
	std::swap(frame, _raw.frame);
	cameraAspect = _raw.cameraAspect;
	_raw.frame = Frame();
	return true;
}

maxon::Bool IprLooks::HasContent(const Frame& frame) const
{
	return frame.contentHash != 0 && frame.contentHash == _raw.frame.contentHash && frame.width == _raw.frame.width && frame.height == _raw.frame.height;
}

void IprLooks::Main()
{
	while (!TestBreak())
	{
		maxon::Bool work = false;
		maxon::Int32 round = 0;
		LooksPass* pass = nullptr;
		{
			maxon::ScopedLock guard(_lock);
			std::swap(pass, _newPass);
			work = _hasWaiting;
			_hasWaiting = false;
			round = _round;
			if (work)
				std::swap(_work, _waiting);
		}
		if (pass)
		{
			DeleteObj(_pass);
			_pass = pass;
		}
		if (!work || !_pass)
		{
			platform::SignalWait(_wake, IDLE_MILLISECONDS);
			continue;
		}

		const maxon::Float64 started = cinema::GeGetMilliSeconds();
		maxon::String failure;
		// (After an error the frame is as it came: it is shown without the look.)
		iferr (const maxon::Bool changed = _pass->Run(_work.frame, _work.x0, _work.y0, _work.x1, _work.y1, Get()))
			failure = FormatString("Magic Bullet Looks could not be applied, the picture is shown without it: @", err);
		else if (!changed)
			failure = "Magic Bullet Looks is switched on in the Render Settings and left the picture as it is: no look is chosen, or it is not installed."_s;
		if (TestBreak())
			break;
		TraceIpr("looks_ms", cinema::GeGetMilliSeconds() - started);
		{
			maxon::ScopedLock guard(_lock);
			if (failure.IsPopulated())
				_failure = failure;
			if (round != _round)
				continue;
			std::swap(_done, _work);
			_hasDone = true;
		}
		cinema::SpecialEventAdd(ID_CORE_MESSAGE);
	}
}

} // namespace cyclesrender
