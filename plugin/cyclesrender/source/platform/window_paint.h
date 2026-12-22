// SPDX-License-Identifier: Apache-2.0
// Development only: has the windows of this thread painted at once, to measure what a picture takes.

#ifndef CYCLESRENDER_WINDOW_PAINT_H__
#define CYCLESRENDER_WINDOW_PAINT_H__

namespace cyclesrender
{

/// Paints what is waiting to be painted in the calling thread's windows, and returns when it is done. (Cinema 4D's Redraw() only asks
/// for it, and GeUpdateUI() does not wait for it.)
void PaintWindowsNow();

} // namespace cyclesrender

#endif // CYCLESRENDER_WINDOW_PAINT_H__
