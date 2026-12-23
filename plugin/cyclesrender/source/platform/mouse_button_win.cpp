// SPDX-License-Identifier: Apache-2.0
// The mouse buttons on Windows (mouse_button.h).

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "mouse_button.h"

namespace cyclesrender
{

bool IsMouseButtonDown(int button)
{
	// GetAsyncKeyState() knows the buttons by their place on the mouse, whatever they are set to do.
	const bool swapped = GetSystemMetrics(SM_SWAPBUTTON) != 0;
	switch (button)
	{
		case 1: return (GetAsyncKeyState(swapped ? VK_RBUTTON : VK_LBUTTON) & 0x8000) != 0;
		case 2: return (GetAsyncKeyState(swapped ? VK_LBUTTON : VK_RBUTTON) & 0x8000) != 0;
		case 3: return (GetAsyncKeyState(VK_MBUTTON) & 0x8000) != 0;
		default: return true;
	}
}

} // namespace cyclesrender
