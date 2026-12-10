// SPDX-License-Identifier: Apache-2.0
// The IPR's picture in one of Cinema 4D's views (0.4.0): the bitmaps it is drawn from, filled on the frame thread and
// drawn by the IPR's scene hook on Cinema 4D's drawing thread. What starts and stops it, and which view, is
// viewport_ipr.h's; this file only holds and draws the picture. docs/reference/c4d-sdk.md, "Drawing into a view".
//
// Three threads touch it, never the same thing at once (one lock, held only for a few assignments):
// - The frame thread (FrameWatcher's frame sink) fills a bitmap that is neither shown nor drawn in a redraw that may still
//   be under way, and then makes it the one shown. Filling costs it 2 ms at 1920 x 1080 (floats), 0.8 ms as 8-bit.
// - Cinema 4D's drawing thread (or the main thread) calls DrawViewportPicture() five times per redraw of every open view;
//   at SCENEHOOKDRAW::DRAW_PASS, in the view the IPR shows in, it draws the shown bitmap over the whole frame with
//   BaseDraw::DrawTexture (Cinema 4D uploads it there, once after each fill) and the status line with DrawHUDText.
// - The main thread sets the view, the way the colours go, the render region and the status line, and frees bitmaps.
//
// Three bitmaps take turns: the one shown, one that a redraw may still be drawing, and one to fill. A bitmap is freed only
// once two redraws of the view have begun since it was last drawn ("The texture must live at least until the frame
// redraw has completed", c4d_basedraw.h), and all of them at C4DPL_ENDACTIVITY: one drawn and still alive when Cinema 4D
// 2027 quit crashed it in its drawport's thread (measured).
//
// The colours: as floats with the view's own transform where the view does what the IPR window does (OCIO; Basic with
// Linear Workflow), so that nothing is converted on the CPU; else (Basic with Linear Workflow off, Basic with Redshift's
// view) as the window's 8-bit picture (DisplayTransform), drawn as it is.
//
// With the Preferences' switch off (prefs/settings.h, IsIprViewportAllowed) DrawViewportPicture() draws nothing at all,
// whatever else is set.

#ifndef CYCLESRENDER_VIEWPORT_PICTURE_H__
#define CYCLESRENDER_VIEWPORT_PICTURE_H__

#include "c4d.h"

#include "../session/frame_reader.h"

namespace cyclesrender
{

/// Main thread: the view the picture is drawn into (compared by address, never dereferenced off the main thread);
/// nullptr: none, and the bitmaps go (freed once it is safe: ReleaseViewportPictures).
void SetViewportPictureTarget(const cinema::BaseDraw* view);

//----------------------------------------------------------------------------------------
/// Main thread: how the colours of @p doc are drawn, decided from its colour settings: as floats with the view's transform,
/// or as the IPR window's 8-bit picture (DisplayTransform, built here for @p doc when it is that way). A change takes effect
/// with the next frame filled.
/// @return  Whether the floats are drawn.
//----------------------------------------------------------------------------------------
maxon::Bool UpdateViewportPictureColours(cinema::BaseDocument* doc);

/// Main thread: the part of the picture drawn, in fractions of the frame from its top left (left, top, right, bottom);
/// the render region of the Render Settings (IprController::GetRegion). @p has false: the whole picture.
void SetViewportPictureRegion(maxon::Bool has, const maxon::Float64* region);

/// Main thread: the status line drawn at the bottom left of the view (samples, state); empty: none.
void SetViewportPictureStatus(const maxon::String& line);

/// The frame thread (FrameWatcher::SetFrameSink): fills a bitmap with @p frame and makes it the one shown, if a view is
/// the target; a frame equal to the one shown (Frame::contentHash) is left out.
void FillViewportPicture(const Frame& frame);

/// Main thread: fills a bitmap with @p frame again, for a change of the way colours are drawn when no new frame may come
/// (a finished render); left out while the frame thread fills one. @return Whether it was filled.
maxon::Bool RefillViewportPicture(const Frame& frame);

/// The scene hook's Draw(), any thread: draws the picture and the status line into @p bd if it is the target
/// (viewport_picture.h's comment).
void DrawViewportPicture(cinema::BaseDraw* bd, cinema::SCENEHOOKDRAW flags);

/// Main thread: frees the bitmaps no redraw can still be drawing.
void ReleaseViewportPictures();

/// C4DPL_ENDACTIVITY: nothing is drawn or filled any more, and every bitmap is freed (a bitmap the frame thread is filling
/// is waited for).
void FreeViewportPictures();

/// What the picture did since the start of Cinema 4D, for tests and measurements.
struct ViewportPictureStats
{
	maxon::Int64 fills = 0;					///< frames filled into a bitmap
	maxon::Int64 sameSkipped = 0;		///< frames left out, equal to the one shown
	maxon::Int64 draws = 0;					///< DRAW_PASS calls that drew the picture
	maxon::Int64 newDraws = 0;			///< of those, the first draw of a newly filled bitmap (an upload)
	maxon::Int64 redraws = 0;				///< redraws of the target view begun (DRAW_PASS_AFTER_CLEAR)
	maxon::Int64 alive = 0;					///< bitmaps allocated now
	maxon::Int64 freed = 0;					///< bitmaps freed
	maxon::Float64 fillMs = 0.0;		///< the sum of the frame thread's fills
	maxon::Float64 fillMaxMs = 0.0;
	maxon::Float64 drawMs = 0.0;		///< the sum of the drawing calls that uploaded (DrawTexture with a new bitmap)
	maxon::Float64 drawMaxMs = 0.0;
	maxon::Float64 delayMs = 0.0;		///< the sum, over newDraws, of the time from the fill to that draw
	maxon::Float64 delayMaxMs = 0.0;
	maxon::Int32 width = 0;					///< the bitmap shown
	maxon::Int32 height = 0;
	maxon::Bool floats = false;			///< drawn as floats with the view's transform
	maxon::UInt64 shownFrame = 0;		///< the frame id of the bitmap shown
	maxon::UInt64 drawnFrame = 0;		///< the frame id of the bitmap last drawn
	maxon::Bool target = false;			///< a view is the target
	maxon::Bool allowed = false;		///< the Preferences' switch, as the drawing reads it
};
ViewportPictureStats GetViewportPictureStats();

} // namespace cyclesrender

#endif // CYCLESRENDER_VIEWPORT_PICTURE_H__
