// SPDX-License-Identifier: Apache-2.0
// What of Cycles 4D (INSYDIUM's Cycles renderer inside Fused) a scene holds and the plugin does not translate, named in the console
// once per kind (0.4.0; AGENTS.md, "Tell the user what is not translated"), and the one line that says when Cycles 4D's rule for
// Cinema 4D's own lights is applied. Its soft box, ring and spot light, sky and environment (cycles4d_lights.h)
// and its camera and object tags (cycles4d_tags.h) are translated while the Render Settings' switches "Lights and World" and
// "Camera and Object Tags" are on; switched off, they are named. Still named: its volume, its curve and attribute tags,
// its materials, what of its camera and object tags has no counterpart, its render settings. Its Instance tag on an X-Particles
// emitter is xparticles_export.h's. The exporter's walk notes each object that is seen (scene_exporter.cpp, NoteUntranslated);
// Collect() appends the lines. The ids are cycles4d_ids.h.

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
	/// a Cycles 4D tag on it (object, light, curve, attribute tags), a texture tag with a Cycles 4D material, one of Cinema 4D's
	/// own lights switched on (for the line of a scene set up for Cycles 4D). Anything else is passed over; the Instance tag is
	/// xparticles_export.h's.
	maxon::Result<void> Note(const cinema::BaseObject* op);

	/// Appends the lines to @p notes: each kind the walk noted, as far as it is not translated with @p lights ("Lights and
	/// World") and @p tags ("Camera and Object Tags") as they are set; then the Cycles 4D camera tag on @p camera (the camera the
	/// render looks through; nullptr for the editor's view) and Cycles 4D's render settings where @p doc's render data holds
	/// Cycles 4D's video post, switched on; in such a scene with @p lights on, one line naming Cinema 4D's lights that render as
	/// Cycles 4D renders them.
	maxon::Result<void> Append(const cinema::BaseDocument* doc, const cinema::BaseObject* camera, maxon::Bool lights, maxon::Bool tags,
		maxon::BaseArray<maxon::String>& notes) const;

private:
	maxon::BaseArray<maxon::String> _softBoxes;
	maxon::BaseArray<maxon::String> _ringLights;
	maxon::BaseArray<maxon::String> _spotLights;
	maxon::BaseArray<maxon::String> _skies;            ///< cySky
	maxon::BaseArray<maxon::String> _environments;     ///< cyEnvironment
	maxon::BaseArray<maxon::String> _volumes;
	maxon::BaseArray<maxon::String> _objectTags;       ///< the objects that carry a cyObject tag
	maxon::BaseArray<maxon::String> _objectTagsExtra;  ///< of those, the ones whose tag has subdivision, motion blur or an object id
	maxon::BaseArray<maxon::String> _lightTags;        ///< Cinema 4D's own lights that carry a cyLight tag
	maxon::BaseArray<maxon::String> _lightTagsUnused;  ///< every other object that carries one (a Redshift light): it does nothing there
	maxon::BaseArray<maxon::String> _curveTags;
	maxon::BaseArray<maxon::String> _attributeTags;
	maxon::BaseArray<maxon::String> _materials;        ///< Cycles 4D materials worn by objects that are seen
	maxon::BaseArray<maxon::String> _screenMaterials;  ///< those worn by the screen of a light object (named only with "Lights and World" off)
	maxon::BaseArray<maxon::String> _c4dLights;        ///< Cinema 4D's own lights, switched on, without an Octane Light or Daylight tag
};

} // namespace cyclesrender

#endif // CYCLESRENDER_CYCLES4D_NOTES_H__
