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

/// The Line Art tab's default crease angle, Blender's (140 degrees): a cube's edges are creases, a sphere's are not.
static constexpr maxon::Float64 LINEART_CREASE_ANGLE_DEFAULT = 140.0 * maxon::PI / 180.0;

/// The defaults of the Line Art tab (0.3.0, F14), which a tag of a scene saved before the tab existed
/// lacks: scene/lines_export.cpp reads every value with the same default.
void InitLineArt(cinema::BaseContainer& data);

} // namespace cyclesrender

#endif // CYCLESRENDER_OBJECT_TAG_H__
