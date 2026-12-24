// SPDX-License-Identifier: Apache-2.0
// What the Cycles Camera tag's Lens tab shows of the lens type "Lens Simulation" (0.5.0): the defaults, which settings show
// for which model and which are greyed out, the menu of presets (which stores nothing), the menu of lens designs, and the
// line that says when the lens needs depth of field. What the settings mean and how they are exported is
// scene/lens_simulation.h; the ids are in res/description/tcyclescamera.h.

#ifndef CYCLESRENDER_LENS_TAB_H__
#define CYCLESRENDER_LENS_TAB_H__

#include "c4d.h"

namespace cyclesrender
{

/// A new tag's values of the lens simulation: the model "Adjustable" with every setting at its default, where it does nothing
/// (Blender's own camera), and the first lens design at its own vignetting and colours.
void InitLensTab(cinema::BaseContainer& data);

/// In the description of @p tag: hides the lens simulation unless it is the tag's lens type, of its settings those of the other
/// model, and the note while the camera has depth of field; fills the menu of lens designs from the generated table
/// (for every lens type: a script can set the design only to a number the menu lists, hidden or not).
void BuildLensDescription(const cinema::BaseList2D* tag, cinema::Description* description);

/// False where the parameter @p id is a setting of the lens simulation that does nothing as the tag stands, and so is greyed
/// out: one that needs an aperture while the camera has no depth of field, the split diopter's while that is off, the
/// roundness without blades, the fringes' menu without colours to part. True for every other parameter.
maxon::Bool IsLensParameterEnabled(const cinema::BaseList2D* tag, maxon::Int32 id);

/// The two parameters the tag does not store: the preset whose values the settings of "Adjustable" (and the Depth of Field
/// tab's Ratio) have, else "Custom"; and the note's text. False for any other parameter.
maxon::Bool GetLensParameter(const cinema::BaseList2D* tag, maxon::Int32 id, cinema::GeData& data);

/// Choosing a preset writes its values into the tag (inside the undo step Cinema 4D opened for the menu): every setting of
/// "Adjustable" that makes the lens what it is, and the Depth of Field tab's Ratio, which is 1 for every preset but the
/// anamorphic one. "Custom" changes nothing; the note takes nothing. False for any other parameter, which is stored as usual.
maxon::Bool SetLensParameter(cinema::BaseList2D* tag, maxon::Int32 id, const cinema::GeData& data);

} // namespace cyclesrender

#endif // CYCLESRENDER_LENS_TAB_H__
