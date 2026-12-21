// SPDX-License-Identifier: Apache-2.0
// What the Octane Object tag says of the objects it counts for (0.4.0 and 0.5.0), read where Blender has a counterpart: camera and
// shadow visibility (Blender's ray visibility, scene_exporter.cpp), general visibility (a dissolve of the object's materials,
// MaterialExporter::GetMaterialId), the instance ID (an object property Octane's Instance Range and Instance Highlight textures read,
// materials/octane_nodes.cpp) and the light pass mask (Blender's light linking, SceneExporter::GetLightLinking). A tag counts for its
// object and everything below it until another one, a tag at its defaults included (measured against Octane, as a Compositing tag:
// docs/reference/c4d-sdk.md, "Octane", "The Object tag"). The plugin knows Octane by ids only (scene/octane_ids.h): without Octane
// no tag is found and nothing here acts.

#ifndef CYCLESRENDER_OCTANE_OBJECT_H__
#define CYCLESRENDER_OCTANE_OBJECT_H__

#include "c4d.h"

namespace cyclesrender
{

/// The Octane Object tag on @p op itself, or nullptr.
const cinema::BaseTag* FindOctaneObjectTag(const cinema::BaseObject* op);

/// The tag's "General visibility", 0 to 1; 1 without a tag. Below 1 Octane renders every surface of the object partly transparent,
/// as a dissolve: measured, the camera sees the object over what is behind it and a shadow ray through a cube (two surfaces) lets
/// (1 - v)^2 of the light through (within 0.003 at v = 0.1 to 0.9). Blender's counterpart is the object's materials mixed with a
/// Transparent BSDF by v.
maxon::Float64 GetOctaneGeneralVisibility(const cinema::BaseTag* tag);

/// The tag's "Instance ID" (0 without a tag, as an object without one reads in Octane: measured).
maxon::Int32 GetOctaneInstanceId(const cinema::BaseTag* tag);

/// The light pass of the sun of an Octane Daylight tag in the mask (its "sun" switch).
static const maxon::Int32 OCTANE_PASS_SUN = 0;

/// The light pass @p light belongs to in the Object tag's light pass mask: an Octane light's "Light pass ID" (1 to 20), the sun of a
/// Daylight tag OCTANE_PASS_SUN; NOTOK for any other light (it is in no pass, and the mask leaves it alone).
maxon::Int32 GetOctaneLightPass(const cinema::BaseObject* light);

/// True when @p tag's light pass mask keeps the light of @p pass (GetOctaneLightPass) from its objects: the mask is enabled and the
/// pass's switch is off. Measured: such an object is not lit by that light and still casts the light's shadow, as Blender's light
/// linking of receivers; with the mask "Disable" the switches change nothing.
maxon::Bool OctaneMaskKeepsLight(const cinema::BaseTag* tag, maxon::Int32 pass);

/// True when @p tag's light pass mask is enabled and its "env" switch is off: Octane's environment then lights the object no longer
/// (measured: a white cube's top under the white default environment turns black). Blender cannot keep the world's light from an
/// object: named.
maxon::Bool OctaneMaskKeepsEnvironment(const cinema::BaseTag* tag);

} // namespace cyclesrender

#endif // CYCLESRENDER_OCTANE_OBJECT_H__
