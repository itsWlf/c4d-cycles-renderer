// SPDX-License-Identifier: Apache-2.0
// Painting at once, on Windows (window_paint.h).

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "window_paint.h"

namespace cyclesrender
{

static BOOL CALLBACK PaintOne(HWND window, LPARAM)
{
	RedrawWindow(window, nullptr, nullptr, RDW_UPDATENOW | RDW_ALLCHILDREN);
	return TRUE;
}

void PaintWindowsNow()
{
	EnumThreadWindows(GetCurrentThreadId(), &PaintOne, 0);
}

} // namespace cyclesrender
