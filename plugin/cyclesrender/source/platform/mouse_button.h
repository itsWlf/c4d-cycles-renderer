// SPDX-License-Identifier: Apache-2.0
// Whether a mouse button is held down, asked of the system itself. For a drag loop: what Cinema 4D says of a button can stay
// "down" after it was let go (docs/reference/c4d-sdk.md, "A user area's own drag loop").

#ifndef CYCLESRENDER_MOUSE_BUTTON_H__
#define CYCLESRENDER_MOUSE_BUTTON_H__

namespace cyclesrender
{

/// @param[in] button  1 the left, 2 the right, 3 the middle one, as BFM_INPUT_MOUSELEFT and the others count; swapped buttons are
///                    taken into account.
/// @return            Whether it is held down now; true for a button this cannot tell of.
bool IsMouseButtonDown(int button);

} // namespace cyclesrender

#endif // CYCLESRENDER_MOUSE_BUTTON_H__
