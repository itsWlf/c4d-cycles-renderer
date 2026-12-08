// SPDX-License-Identifier: Apache-2.0
// The "Cycles Object" tag: settings of one object that Cinema 4D has no place for.

#ifndef CYCLESRENDER_OBJECT_TAG_H__
#define CYCLESRENDER_OBJECT_TAG_H__

#include "c4d.h"

namespace cyclesrender
{

/// Registers the tag with Cinema 4D. Called once from PluginStart(). The exporters read the
/// tag's parameters straight from its container (ids in res/description/tcyclesobject.h),
/// with the same defaults as Init() sets here.
cinema::Bool RegisterObjectTag();

/// The Cycles Object tag that counts for @p op in one respect: the nearest one, on the object
/// or on a parent, whose tab is enabled.
/// @param[in] enableId  The tab's "enable" checkbox, e.g. CYCLESOBJECT_VOLUME_ENABLE.
const cinema::BaseTag* FindObjectTag(const cinema::BaseObject* op, maxon::Int32 enableId);

/// The Cycles Object tag that decides how the particles of @p op render (0.4.0, X4: its Particles tab), or nullptr: the
/// first one on @p op itself. That tab has no "enable" checkbox and is not inherited from a parent, so a tag put on a Null
/// for its other tabs does not change the particles below it.
const cinema::BaseTag* FindParticlesTag(const cinema::BaseObject* op);

/// The tag @p tag's "Render Particles as Spheres": true without a tag, and for a tag saved before the setting existed.
maxon::Bool ParticlesAsSpheres(const cinema::BaseTag* tag);

/// The tag @p tag's "Size Multiplier" of the particles' radii (not below 0): 1 without a tag, and for a tag saved before
/// the setting existed.
maxon::Float64 ParticleSizeMultiplier(const cinema::BaseTag* tag);

/// The Line Art tab's default crease angle, Blender's (140 degrees): a cube's edges are creases, a sphere's are not.
static constexpr maxon::Float64 LINEART_CREASE_ANGLE_DEFAULT = 140.0 * maxon::PI / 180.0;

/// The defaults of the Line Art tab (0.3.0, F14), which a tag of a scene saved before the tab existed
/// lacks: scene/lines_export.cpp reads every value with the same default.
void InitLineArt(cinema::BaseContainer& data);

} // namespace cyclesrender

#endif // CYCLESRENDER_OBJECT_TAG_H__
