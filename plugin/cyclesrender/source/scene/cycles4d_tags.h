// SPDX-License-Identifier: Apache-2.0
// Cycles 4D's camera and object tags in Blender's terms (0.4.0, Y3): the cyCamera tag's exposure and depth of field on the camera a
// render looks through, the cyObject tag's ray visibility and shadow catcher. Measured against Cycles 4D itself (build 563, in c4dpy
// 2027; the probes in the local internal/y0 and internal/y2; docs/reference/c4d-sdk.md, "Cycles 4D"). Switched by the Render
// Settings' Scene Translation > Cycles 4D > "Camera and Object Tags" (ExportSettings::cycles4dTags). Ids: cycles4d_ids.h.

#ifndef CYCLESRENDER_CYCLES4D_TAGS_H__
#define CYCLESRENDER_CYCLES4D_TAGS_H__

#include "c4d.h"

namespace cyclesrender
{

struct CameraValues;

/// The cyCamera tag on @p camera (the first one), or nullptr.
const cinema::BaseTag* FindCycles4DCameraTag(const cinema::BaseObject* camera);

/// The cyCamera tag's Exposure on @p camera in stops: log2 of the factor (measured: 0.5, 1 and 2 give exactly the pictures of half,
/// the same and twice the light); 0 without a tag. A factor of 0 or less is taken as 2^-20.
maxon::Float64 ReadCycles4DExposureStops(const cinema::BaseObject* camera);

//----------------------------------------------------------------------------------------
/// The cyCamera tag's depth of field on @p camera into @p values (a perspective camera; the tag's "DoF" on, its Size above 0),
/// measured against Cycles 4D with emitting balls before and behind the focus (blur radii from the second moment of their light):
/// - the focus is the camera's own focus distance, as in Cycles 4D;
/// - Aperture "Radius": Size is Blender's aperture radius in metres (Size 0.005, 0.01 and 0.02 blur as a lens of radius 0.5, 1 and
///   2 cm within 6 % in a centimetre document, at 50 and 100 mm), sent as the f-number focal length / (2 Size);
/// - Aperture "F-Stop": Size is Blender's f-number. Cycles 4D's own F-Stop mode renders one blur whatever the value (1.4, 2.8,
///   5.6 and 16 alike, measured): the translation follows the value instead, as a lens of that f-number would (named in the
///   console, scene/cycles4d_notes.cpp);
/// - Blades, Rotation and Ratio as Blender's (measured: ratio 2 makes the bokeh twice as tall as wide and its mean radius 0.75 of
///   the round one's, 0.5 the other way; six blades a hexagon).
/// Called after Redshift's and Octane's depth of field and before the Cycles Camera tag, whose checked box wins.
//----------------------------------------------------------------------------------------
void ReadCycles4DDepthOfField(const cinema::BaseObject* camera, CameraValues& values);

/// The cyObject tag's switches, as Blender's ray visibility.
struct Cycles4DVisibility
{
	maxon::Bool camera = true;
	maxon::Bool diffuse = true;
	maxon::Bool glossy = true;
	maxon::Bool transmission = true;
	maxon::Bool volumeScatter = true;
	maxon::Bool shadow = true;
	maxon::Bool shadowCatcher = false;
};

//----------------------------------------------------------------------------------------
/// Reads the cyObject tag on @p op (the first one) into @p visibility; false without one. Measured in Cycles 4D: a tag counts for
/// its object and everything below it until another one (a Null's tag with Camera off hides the cube below it; a tag at its
/// defaults on the cube shows it again; Shadow off on the Null takes the cube's shadow away), as a Compositing tag's.
//----------------------------------------------------------------------------------------
maxon::Bool ReadCycles4DObjectTag(const cinema::BaseObject* op, Cycles4DVisibility& visibility);

} // namespace cyclesrender

#endif // CYCLESRENDER_CYCLES4D_TAGS_H__
