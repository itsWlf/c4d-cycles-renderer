// SPDX-License-Identifier: Apache-2.0
// What of Cycles 4D (INSYDIUM's Cycles renderer inside Fused) a scene holds and the plugin does not translate, named in the console
// once per kind (0.4.0, Y0; AGENTS.md, "Tell the user what is not translated"): its light objects (soft box, ring light, spot
// light), its sky and environment, its volume, its object, light, curve and attribute tags, its materials, the camera tag on the
// render camera and its render settings. Nothing of it is translated yet (Y1 to Y4); its Instance tag on an X-Particles emitter is
// read since X2 (xparticles_export.h). What each renders as instead was measured (docs/reference/c4d-sdk.md, "Cycles 4D"). The
// exporter's walk notes each object that is seen (scene_exporter.cpp, NoteUntranslated); Collect() appends the lines. The ids
// are cycles4d_ids.h.

#ifndef CYCLESRENDER_CYCLES4D_NOTES_H__
#define CYCLESRENDER_CYCLES4D_NOTES_H__

#include "c4d.h"
#include "maxon/basearray.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
/// What of Cycles 4D the scene walk met, for the console's lines (Cycles4DNotes::Append): one line per kind of thing, however
/// many objects, each with the objects' names (the first three and a count).
//----------------------------------------------------------------------------------------
class Cycles4DNotes
{
public:
	/// Notes @p op, an object that is seen (its render dot and layer): one of Cycles 4D's objects switched on (its green check),
	/// a Cycles 4D tag on it (object, light, curve, attribute tags), a texture tag with a Cycles 4D material. Anything else is
	/// passed over; the Instance tag is xparticles_export.h's.
	maxon::Result<void> Note(const cinema::BaseObject* op);

	/// Appends the lines to @p notes: each kind the walk noted, then the Cycles 4D camera tag on @p camera (the camera the render
	/// looks through; nullptr for the editor's view) and Cycles 4D's render settings where @p doc's render data holds Cycles 4D's
	/// video post, switched on (the maintainer's scenes keep it beside another renderer once that is chosen).
	maxon::Result<void> Append(const cinema::BaseDocument* doc, const cinema::BaseObject* camera, maxon::BaseArray<maxon::String>& notes) const;

private:
	maxon::BaseArray<maxon::String> _softBoxes;
	maxon::BaseArray<maxon::String> _ringLights;
	maxon::BaseArray<maxon::String> _spotLights;
	maxon::BaseArray<maxon::String> _skies;            ///< cySky
	maxon::BaseArray<maxon::String> _environments;     ///< cyEnvironment
	maxon::BaseArray<maxon::String> _volumes;
	maxon::BaseArray<maxon::String> _objectTags;       ///< the objects that carry a cyObject tag
	maxon::BaseArray<maxon::String> _lightTags;
	maxon::BaseArray<maxon::String> _curveTags;
	maxon::BaseArray<maxon::String> _attributeTags;
	maxon::BaseArray<maxon::String> _materials;        ///< Cycles 4D materials worn by objects that are seen
};

} // namespace cyclesrender

#endif // CYCLESRENDER_CYCLES4D_NOTES_H__
