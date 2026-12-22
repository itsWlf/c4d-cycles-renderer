// SPDX-License-Identifier: Apache-2.0
// Cycles 4D's camera and object tags in Blender's terms (cycles4d_tags.h). Reading order: the camera tag (exposure, depth of
// field), then the object tag.

#include "c4d.h"
#include "ocamera.h"

#include "camera_export.h"
#include "cycles4d_ids.h"
#include "cycles4d_tags.h"
#include "parameters.h"

namespace cyclesrender
{

const cinema::BaseTag* FindCycles4DCameraTag(const cinema::BaseObject* camera)
{
	return camera ? camera->GetTag(CYCLES4D_CAMERA_TAG) : nullptr;
}

maxon::Float64 ReadCycles4DExposureStops(const cinema::BaseObject* camera)
{
	const cinema::BaseTag* const tag = FindCycles4DCameraTag(camera);
	if (!tag)
		return 0.0;
	const maxon::Float64 factor = GetFloatParameter(tag, CYCLES4D_CAMERATAG_EXPOSURE, 1.0);
	return maxon::Log2(maxon::Max(factor, 1e-6));
}

void ReadCycles4DDepthOfField(const cinema::BaseObject* camera, CameraValues& values)
{
	const cinema::BaseTag* const tag = FindCycles4DCameraTag(camera);
	if (!tag || values.kind != CAMERAKIND::PERSPECTIVE || !GetBoolParameter(tag, CYCLES4D_CAMERATAG_DOF, true))
		return;
	const maxon::Float64 size = GetFloatParameter(tag, CYCLES4D_CAMERATAG_SIZE, 0.0);
	if (size <= 0.0)
		return;
	// Redshift's or Octane's depth of field read before is replaced, and what it named with it.
	values.notes &= ~(CAMERANOTE::BOKEH_IMAGE | CAMERANOTE::BOKEH_ABERRATION | CAMERANOTE::BOKEH_AUTO_FOCUS | CAMERANOTE::BOKEH_BLADES |
		CAMERANOTE::BOKEH_POWER | CAMERANOTE::OCTANE_ROUNDNESS | CAMERANOTE::OCTANE_EDGE | CAMERANOTE::OCTANE_SIDES);
	values.dof = CAMERADOF::ON;
	values.autoFocus = false;
	// The focus is the camera's own, as CameraValues::Read takes it: Cycles 4D focuses there (measured at 200 and 400).
	values.focusDistance = GetFloatParameter(camera, CAMERAOBJECT_TARGETDISTANCE, 2000.0);
	if (GetIntParameter(tag, CYCLES4D_CAMERATAG_APERTURE, 0) == 1)
		values.fStop = size;
	else
		values.fStop = values.focalLength / (2.0 * size * 1000.0);    // the radius in metres, the focal length in millimetres
	values.blades = maxon::Max(GetIntParameter(tag, CYCLES4D_CAMERATAG_BLADES, 0), maxon::Int32(0));
	values.bladeRotation = GetFloatParameter(tag, CYCLES4D_CAMERATAG_ROTATION, 0.0);
	values.ratio = maxon::Max(GetFloatParameter(tag, CYCLES4D_CAMERATAG_RATIO, 1.0), 0.01);
}

maxon::Bool ReadCycles4DObjectTag(const cinema::BaseObject* op, Cycles4DVisibility& visibility)
{
	const cinema::BaseTag* const tag = op ? op->GetTag(CYCLES4D_OBJECT_TAG) : nullptr;
	if (!tag)
		return false;
	visibility.camera = GetBoolParameter(tag, CYCLES4D_OBJECTTAG_CAMERA, true);
	visibility.diffuse = GetBoolParameter(tag, CYCLES4D_OBJECTTAG_DIFFUSE, true);
	visibility.glossy = GetBoolParameter(tag, CYCLES4D_OBJECTTAG_GLOSSY, true);
	visibility.transmission = GetBoolParameter(tag, CYCLES4D_OBJECTTAG_TRANSMISSION, true);
	visibility.volumeScatter = GetBoolParameter(tag, CYCLES4D_OBJECTTAG_VOLUME, true);
	visibility.shadow = GetBoolParameter(tag, CYCLES4D_OBJECTTAG_SHADOW, true);
	visibility.shadowCatcher = GetBoolParameter(tag, CYCLES4D_OBJECTTAG_CATCHER, false);
	return true;
}

} // namespace cyclesrender
