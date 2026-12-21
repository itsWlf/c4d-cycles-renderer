// SPDX-License-Identifier: Apache-2.0
// What the Octane Object tag says of the objects it counts for (octane_object.h). The defaults compared against are a new tag's,
// read in c4dpy.

#include "c4d.h"

#include "octane_ids.h"
#include "octane_light.h"
#include "octane_object.h"
#include "parameters.h"

namespace cyclesrender
{

const cinema::BaseTag* FindOctaneObjectTag(const cinema::BaseObject* op)
{
	return op ? op->GetTag(OCTANE_OBJECT_TAG) : nullptr;
}

maxon::Float64 GetOctaneGeneralVisibility(const cinema::BaseTag* tag)
{
	return tag ? maxon::Clamp01(GetFloatParameter(tag, OBJTAG_VISIBILITY, 1.0)) : 1.0;
}

maxon::Int32 GetOctaneInstanceId(const cinema::BaseTag* tag)
{
	return tag ? GetIntParameter(tag, OBJTAG_INSTANCE_ID, 0) : 0;
}

maxon::Int32 GetOctaneLightPass(const cinema::BaseObject* light)
{
	if (const cinema::BaseTag* const tag = FindOctaneLightTag(light))
		return maxon::ClampValue(GetIntParameter(tag, LIGHTTAG_PASS_ID, 1), maxon::Int32(1), OBJTAG_LIGHT_PASSES);
	if (FindOctaneDaylightTag(light))
		return OCTANE_PASS_SUN;
	return NOTOK;
}

// Whether the mask of @p tag is enabled (OBJECTTAG_USE_LGHT_MASK: enabled in a new tag).
static maxon::Bool MaskEnabled(const cinema::BaseTag* tag)
{
	return tag && GetIntParameter(tag, OBJTAG_LIGHT_MASK, OBJTAG_LIGHT_MASK_ENABLED) == OBJTAG_LIGHT_MASK_ENABLED;
}

maxon::Bool OctaneMaskKeepsLight(const cinema::BaseTag* tag, maxon::Int32 pass)
{
	if (!MaskEnabled(tag) || pass == NOTOK || pass > OBJTAG_LIGHT_PASSES)
		return false;
	if (pass == OCTANE_PASS_SUN)
		return !GetBoolParameter(tag, OBJTAG_LIGHT_SUN, true);
	// The switches of passes 1 to 8 and 9 to 20 lie in two runs of ids.
	const maxon::Int32 id = pass <= 8 ? OBJTAG_LIGHT_1 + (pass - 1) : OBJTAG_LIGHT_9 + (pass - 9);
	return !GetBoolParameter(tag, id, true);
}

maxon::Bool OctaneMaskKeepsEnvironment(const cinema::BaseTag* tag)
{
	return MaskEnabled(tag) && !GetBoolParameter(tag, OBJTAG_LIGHT_ENVIRONMENT, true);
}

} // namespace cyclesrender
