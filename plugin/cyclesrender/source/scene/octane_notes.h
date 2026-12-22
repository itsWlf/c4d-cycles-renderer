// SPDX-License-Identifier: Apache-2.0
// What else an OctaneRender scene has that the plugin does not translate, named in the console (0.4.0; AGENTS.md, "Tell the user
// what is not translated"; without what is translated: the Camera tag's Imager, bloom, glare and chromatic aberration, its thin
// lens's depth of field, the Object tag's camera, shadow and general visibility, instance ID and light pass mask): the render camera's Octane Camera tag, an object's Octane
// Object and Rest Position tags, Octane's objects that Octane alone builds (Vectron and its operators, the ORBX Loader, decals,
// the Unit Volume; its Gaussian Splat is translated, scene/octane_splat.h), and Octane's render settings in a scene set up for
// Octane. Each only where it is in the scene, switched on and set away from what changes nothing (the defaults are a new tag's
// or object's, read in c4dpy; what counts was measured against Octane; docs/reference/c4d-sdk.md, "Octane", "What else an Octane
// scene has"). The exporter's walk calls these (scene_exporter.cpp: NoteUntranslated, Collect); a line said twice in one export
// is written once (SceneWriter::Warn).

#ifndef CYCLESRENDER_OCTANE_NOTES_H__
#define CYCLESRENDER_OCTANE_NOTES_H__

#include "c4d.h"
#include "maxon/basearray.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
/// What of Octane's the object @p op carries and the plugin does not translate, a line each into @p notes: its Octane Object tag's
/// settings that differ from a new tag's (dirt, curvature and round edges visibility, render layer and baking ids, object motion
/// blur, subdivision, render as hair, particle rendering, meshlet, the light pass mask's "env" switch; what else the tag has is
/// translated, scene/octane_object.h), its Octane Rest Position tag switched on, and @p op itself when it is one of Octane's
/// objects that Octane builds at render time (Vectron and the operators below it, the ORBX Loader, Decal, Unit Volume), switched
/// on. A Vectron operator below another of the family is left to the line of the one above it. The caller asks only for objects
/// that render (its own green check and the visibility of what is above it). nullptr adds nothing.
//----------------------------------------------------------------------------------------
maxon::Result<void> NoteOctaneObject(const cinema::BaseObject* op, maxon::BaseArray<maxon::String>& notes);

//----------------------------------------------------------------------------------------
/// What of Octane's the document @p doc renders with and the plugin does not translate, a line each into @p notes: the Octane
/// Camera tag on @p camera (the camera the render looks through; nullptr for the editor's view), with the settings that change the
/// picture and differ from a new tag's (the camera type, orthographic, distortion, lens shift, a depth of field that is not
/// translated (scene/octane_camera.h, IsOctaneThinLensTranslated), stereo output, the Imager's values while it is switched on but
/// exposure, gamma, saturation, clip to white, vignetting, white point and highlight compression (translated; with the Scene
/// Translation's switch off neither translated nor named, as Redshift's effects), the post processing's lens flare, light beams and
/// fog while it is switched on (its bloom, glare and chromatic aberration are translated: ReadOctanePost), motion blur); and, in a
/// document whose render data holds Octane's renderer (FindOctaneRenderer), its kernel when it counts ("Override render settings"
/// on) and is the info channel, PMC or photon tracing, clay rendering, render layers, render passes and AOVs. Nothing for a
/// document without Octane's things.
//----------------------------------------------------------------------------------------
maxon::Result<void> NoteOctaneScene(const cinema::BaseDocument* doc, const cinema::BaseObject* camera, maxon::BaseArray<maxon::String>& notes);

} // namespace cyclesrender

#endif // CYCLESRENDER_OCTANE_NOTES_H__
