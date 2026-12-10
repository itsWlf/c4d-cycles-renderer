// SPDX-License-Identifier: Apache-2.0
// The viewport IPR: the IPR's session shown in one of Cinema 4D's views instead of its window, and the command
// "Viewport IPR" (ids.h, ID_VIEWPORT_IPR_COMMAND) that starts and stops it.
//
// NOT AVAILABLE IN A RELEASED BUILD. The feature does not work reliably yet, so since 0.4.0 it is switched off unless
// Cinema 4D is started with the development setting g_cyclesRenderViewportIpr=true (prefs/settings.h,
// IsViewportIprAvailable): the command is not registered, the menus and the Preferences do not show it, StartViewportIpr()
// refuses and the scene hook draws nothing. The IPR window is not affected. What follows describes it switched on.
//
// One session, two places (IprController::SetPlace): the IPR shows either in its window or in one view, and moves between
// them without a restart. In a view it renders at the view's size (times the view's scale, "Viewport" in the IPR window's
// menu) through the view's own camera; its frames are drawn into that view by the IPR's scene hook (viewport_picture.h),
// with a status line. The window, open or not, keeps its menus (snapshot, Save Image As, the export of a Blender file, the
// engine and pass), which work on the same session; its picture then says where the IPR shows.
//
// What drives the session while it shows in a view is the plugin's message plugin (materials/baked_files.cpp): its timer
// runs every IPR_TIMER_MILLISECONDS then, and it hands this file Cinema 4D's core messages, which go to the same follower
// the window uses (ipr_follow.h). The main thread only takes the newest frame (for snapshots and the latency) and asks for
// a redraw of the view, at most 30 a second, without evaluating the document where the SDK allows (sdk_compat.h,
// RedrawViewForPicture); the picture itself is filled on the frame thread and uploaded on Cinema 4D's drawing thread.
//
// With the Preferences' switch "Viewport IPR" off (prefs/settings.h) nothing starts in a view and an IPR there stops.
// Main thread throughout.

#ifndef CYCLESRENDER_VIEWPORT_IPR_H__
#define CYCLESRENDER_VIEWPORT_IPR_H__

#include "c4d.h"

#include "../session/frame_reader.h"

namespace cyclesrender
{

/// Whether the IPR shows in a view (the place IPRPLACE::VIEW).
maxon::Bool IsIprInView();

//----------------------------------------------------------------------------------------
/// What the command "Viewport IPR" does: with the IPR shown in @p view and rendering (or paused), stops it there and the
/// view is as it was; otherwise starts it in @p view (the session moves there without a restart if it renders elsewhere).
/// @param[in] view  A view of @p doc; nullptr: the active view.
/// @return          Empty when done; otherwise why not, for the user (the command puts it into the status bar).
//----------------------------------------------------------------------------------------
maxon::String ToggleViewportIpr(cinema::BaseDocument* doc, cinema::BaseDraw* view);
/// Starts the IPR in @p view (nullptr: the active view) or moves it there. @return as ToggleViewportIpr.
maxon::String StartViewportIpr(cinema::BaseDocument* doc, cinema::BaseDraw* view);
/// Stops the IPR in its view; the place is the window again (nothing opens).
void StopViewportIpr();
/// The IPR goes from its view back into its window, which opens; the session goes on.
void ShowIprInWindow();

/// The newest frame the view's driver took (for snapshots and Save Image As); nullptr while the IPR is not in a view.
const Frame* GetViewportIprFrame();
/// A float bitmap of the camera's picture in that frame (CreateFrameBitmap); the caller owns it. Null without a frame.
cinema::BaseBitmap* CreateViewportIprBitmap(cinema::BaseDocument* doc);

/// FollowIprEvaluation (ipr_follow.h) while the IPR shows in a view.
void FollowViewportIprEvaluation(maxon::Bool evaluated);

/// The message plugin's timer: IPR_TIMER_MILLISECONDS while the IPR shows in a view, @p otherwise else.
cinema::Int32 GetViewportIprTimer(cinema::Int32 otherwise);
/// The message plugin's timer message: one tick of the view's driver; nothing while the IPR is not in a view.
void ViewportIprTimer();
/// A core message for the message plugin: the follower's (ipr_follow.h) while the IPR is in a view.
void ViewportIprCoreMessage(cinema::Int32 id, const cinema::BaseContainer& msg);

/// C4DPL_ENDACTIVITY: the picture goes and its bitmaps are freed (viewport_picture.h, FreeViewportPictures).
void FreeViewportIpr();

/// Registers the command "Viewport IPR" (ID_VIEWPORT_IPR_COMMAND). Called once from PluginStart(), and only while the
/// viewport IPR is available (IsViewportIprAvailable).
cinema::Bool RegisterViewportIprCommand();

//----------------------------------------------------------------------------------------
/// The test hook's "viewport ..." (ipr_testhook.h): start [<view index>], toggle, stop, window, scale <factor>, status,
/// image <file> (the view the IPR shows in, or the active one, as presented: BaseDraw::GetViewportImage, as a PNG), redraw
/// (a synchronous redraw of every view, as Cinema 4D's own would), reset (the counters). Answers JSON: the place, the view,
/// its frame and the size rendered, the picture's figures (ViewportPictureStats), the driver's (ticks, frames taken,
/// redraws asked, change and redraw messages seen while in a view), the status line, and "problem".
//----------------------------------------------------------------------------------------
maxon::String ViewportIprAnswer(const maxon::String& arguments);

} // namespace cyclesrender

#endif // CYCLESRENDER_VIEWPORT_IPR_H__
