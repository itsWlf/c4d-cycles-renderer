// SPDX-License-Identifier: Apache-2.0
// What the Octane Camera tag on the camera a render looks through does to the picture, read so that Blender's picture gets the
// same (0.4.0, P1 and P2): its Imager's exposure, saturation, clip to white and gamma, and its thin lens's depth of field. Every
// rule is measured against Octane's own render (docs/reference/c4d-sdk.md, "Octane", "The Camera tag's Imager and thin lens";
// internal/p/probe_imager.py, probe_clip.py, probe_dof.py). The plugin knows Octane by ids only (scene/octane_ids.h): without
// Octane no tag is found and nothing here acts.

#ifndef CYCLESRENDER_OCTANE_CAMERA_H__
#define CYCLESRENDER_OCTANE_CAMERA_H__

#include "c4d.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
/// The Octane Imager's corrections after its exposure, in the order Octane applies them to the linear Rec.709 picture
/// (measured): saturation, clip to white, then negative channels held at 0, then gamma; Octane's sRGB response comes after
/// them, as Cinema 4D's view does after the plugin's picture. Built of Blender's compositor nodes by BuildOctaneImager
/// (scene/imager_built.cpp), in linear Rec.709 whatever the space Blender calculates in.
///
///   saturation s   every channel L + s (c - L), L the Rec.709 luminance; nothing held at 0 yet (exact: within 0.004)
///   clip to white w  a colour with a channel below 0 moves towards L until it is 0 (luminance kept), by w; then one whose
///                  largest channel m passes 1 becomes (1 - w) c + w ((1 - t) c / m + t), t = min(t_L, t_n): t_L keeps the
///                  luminance, t_n lifts the smallest channel n by 0.425 (m - 1) (fitted to 84 colours: within 0.006 at w = 1
///                  for m up to 1.6, 0.013 up to 2.8, 0.019 at w = 0.5)
///   gamma g        on the sRGB-encoded value: decode(encode(x)^(1 / g)) (within 0.0025; the Cycles Camera tag's Color tab
///                  raises the linear value, x^(1 / g), which is up to 0.017 off Octane's)
//----------------------------------------------------------------------------------------
struct OctaneImagerColor
{
	maxon::Float64 saturation = 1.0;		///< 0 to 4
	maxon::Float64 clipToWhite = 0.0;		///< 0 to 1
	maxon::Float64 gamma = 1.0;					///< 0.1 to 32

	/// True when nothing changes: no node is made then.
	maxon::Bool IsNeutral() const { return saturation == 1.0 && clipToWhite == 0.0 && gamma == 1.0; }
};

/// The Octane Camera tag's Imager as it counts: neutral without the tag or with its Imager off (measured: off, none of its values
/// counts).
struct OctaneImager
{
	maxon::Float64 exposure = 1.0;			///< a factor on the linear picture (measured exact), 0.001 to 4096
	OctaneImagerColor color;
};

/// Reads the Imager of the Octane Camera tag on @p camera (any camera; nullptr gives the neutral one).
OctaneImager ReadOctaneImager(const cinema::BaseObject* camera);

struct CameraValues;

//----------------------------------------------------------------------------------------
/// The Octane Camera tag's thin lens on @p camera, in Blender's thin lens's terms (measured against Octane, emitting balls
/// before and behind the focus; docs/reference/c4d-sdk.md): with an "Aperture" A above 0, camera type Thinlens and not
/// orthographic, @p values gets CAMERADOF::ON with the tag's "F-stop" as Blender's f-number (Octane keeps the aperture, a radius
/// in centimetres, in step with it and the camera's focal length; the same blur within 1 % at blurs of 30 pixels at focal lengths
/// of 50 to 200 mm), the "Focal depth" as the focus distance and Octane's auto focus (autoFocus, the
/// surface at the picture's middle; the focal depth where there is none), the "Aperture aspect ratio" a as Blender's ratio a with
/// the f-number divided by a (Octane stretches the bokeh upright by a), and with a "Bokeh roundedness" below 0.5 a polygon of the
/// "Bokeh side count" turned as Octane's ("Bokeh rotation" in turns, the other way round). What has no counterpart is named
/// through CAMERANOTE::OCTANE_*. Without such a tag @p values is left as it is. Called after Redshift's and before the Cycles
/// Camera tag, whose checked "Depth of Field" then wins (as over Redshift's, docs/architecture.md, decision 43).
//----------------------------------------------------------------------------------------
void ReadOctaneDepthOfField(const cinema::BaseObject* camera, CameraValues& values);

/// True when the Octane Camera tag on @p camera has a thin lens ReadOctaneDepthOfField translates (for the console's notes:
/// a depth of field that is not translated is named, scene/octane_notes.cpp).
maxon::Bool IsOctaneThinLensTranslated(const cinema::BaseObject* camera);

} // namespace cyclesrender

#endif // CYCLESRENDER_OCTANE_CAMERA_H__
