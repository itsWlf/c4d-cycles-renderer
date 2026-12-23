// SPDX-License-Identifier: Apache-2.0
// Magic Bullet Looks on a picture that is rendered already: the IPR's frames get the look of the Render Settings the way a
// final frame gets it (docs/reference/c4d-sdk.md, "Magic Bullet Looks").
// In progress (0.5.0): built and measured with another post effect in its place, not yet tried with Magic Bullet Looks
// itself (docs/roadmap.md, "Planned features").

#ifndef CYCLESRENDER_LOOKS_PASS_H__
#define CYCLESRENDER_LOOKS_PASS_H__

#include "c4d.h"
#include "c4d_videopost.h"

#include "../session/frame_reader.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
/// The look a document renders with, applied to a finished picture.
///
/// Cinema 4D runs Magic Bullet Looks as a post effect of a render, on the picture the renderer has written. This pass lets it
/// do just that: it renders a small document that holds nothing but a copy of the effect and of the document's colour
/// settings, with Cycles Render as its renderer, which writes the given picture instead of rendering one (GetPictureOfPass).
/// So the look is Cinema 4D's own result, by the same calls in the same order as in a final frame. Nothing of the
/// effect is read or known here.
//----------------------------------------------------------------------------------------
class LooksPass
{
	MAXON_DISALLOW_COPY_AND_ASSIGN(LooksPass);

public:
	LooksPass() = default;
	~LooksPass();

	/// The Magic Bullet Looks effect that renders of @p doc get: the first one of its active render settings that is switched
	/// on; nullptr without one.
	static const cinema::BaseVideoPost* FindLook(const cinema::BaseDocument* doc);

	/// Main thread: copies the look and the colour settings of @p doc, which must have a look.
	maxon::Result<void> Prepare(cinema::BaseDocument* doc);

	/// Any thread, one at a time, not while Prepare() runs: gives the part [x0, x1) x [y0, y1) of @p frame the look, in place. The
	/// values keep their meaning (render space, or the numbers of "Basic" colour management). Alpha stays.
	/// @param[in] thread  Tested for a cancel by the render; may be nullptr.
	/// @return            Whether the look changed anything: it does not without a chosen look, or without Magic Bullet Looks installed.
	maxon::Result<maxon::Bool> Run(Frame& frame, maxon::Int32 x0, maxon::Int32 y0, maxon::Int32 x1, maxon::Int32 y1, cinema::BaseThread* thread);

private:
	cinema::BaseDocument* _doc = nullptr;	///< owned: the small document
	maxon::Bool _curve = false;						///< its picture comes back with the sRGB curve (DocumentColors::CurveInPicture)
};

/// The picture a render of LooksPass stands for: RGBA float rows, top row first, width x height pixels; nullptr for every
/// other render. @p settings is the renderer's container. For CyclesVideoPost.
const maxon::BaseArray<maxon::Float32>* GetPictureOfPass(const cinema::BaseContainer& settings);

} // namespace cyclesrender

#endif // CYCLESRENDER_LOOKS_PASS_H__
