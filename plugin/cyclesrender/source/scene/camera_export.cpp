// SPDX-License-Identifier: Apache-2.0
// The camera as a `camera` item, or as a free view of Blender's viewport (camera_export.h).
//
// Reading order: CameraValues::Read (Cinema 4D's projections, its spherical camera, then the
// Cycles Camera tag on top), then ExportCamera. The measurements behind the projection rules
// are in docs/reference/c4d-sdk.md, "Cameras and views".

#include "c4d.h"
#include "ocamera.h"
#include "orscamera.h"
#include "tcyclescamera.h"

#include "../tags/camera_tag.h"
#include "camera_export.h"
#include "cycles4d_tags.h"
#include "octane_camera.h"
#include "parameters.h"
#include "redshift_camera.h"

namespace cyclesrender
{

// Without a clipping plane set on the camera, these limits (in metres) are used. Cycles renders with
// any range; Eevee's depth buffer loses precision when the range is much wider. Both get the same limits,
// so that a camera cuts the scene alike in both: in Cycles too a near clipping under 1 cm is raised to
// 1 cm while no far clipping is set (MAX_CLIP_RANGE below 10 km), and never under 1 mm.
static const maxon::Float64 DEFAULT_CLIP_START = 0.01;
static const maxon::Float64 DEFAULT_CLIP_END = 10000.0;
// The smallest clip_start sent, and the widest range (clip_end / clip_start). Measured with Eevee
// of Blender 5.0, 5.2 and 5.3 (docs/reference/blender.md, "Cameras"): a ball under an
// omni light renders black (no light at all) once the range exceeds about 10^7 (3e-4 m to 10 km,
// 1e-5 m to 1 km, 1e-6 m to 100 m), and too bright below 1 mm (+4 % at 1e-4 m, +40 % at 1e-5 m);
// from 1 mm and within 10^6 it renders as with Blender's defaults (within 0.4 %). Cinema 4D 2024's
// editor camera has near clipping on at 0, which was sent as Blender's smallest clip_start (1e-6).
static const maxon::Float64 MIN_CLIP_START = 1e-3;
static const maxon::Float64 MAX_CLIP_RANGE = 1e6;

// Blender's clip range, in metres, for a camera that clips as Cinema 4D's does (every camera but an
// orthographic one that clips nothing, below). A near clipping of 0 clips nothing in front of a
// perspective camera: the default start then, or a tenth of the way to a far clipping nearer than ten times
// that. The start is kept where Eevee renders right, and the end always beyond the start.
static void ClipRange(const Coords& coords, const CameraValues& camera, maxon::Float64& start, maxon::Float64& end)
{
	end = camera.farEnabled ? coords.Length(camera.farClip) : DEFAULT_CLIP_END;
	start = camera.nearEnabled && camera.nearClip > 0.0 ? coords.Length(camera.nearClip) : maxon::Min(DEFAULT_CLIP_START, 0.1 * end);
	start = maxon::Max(start, maxon::Max(MIN_CLIP_START, end / MAX_CLIP_RANGE));
	end = maxon::Max(end, start * 1.001);
}

// Where Cinema 4D clips nothing (its fixed views, a parallel camera without near clipping),
// not even behind the camera, Blender's orthographic camera is moved back this far along its
// view (metres) and sees as far again beyond the camera's plane.
static const maxon::Float64 UNCLIPPED_DEPTH = 10000.0;

// In parallel projection Cinema 4D shows 1024 document units across the image at zoom 1,
// whatever the resolution.
static const maxon::Float64 PARALLEL_WIDTH_AT_ZOOM_1 = 1024.0;


//----------------------------------------------------------------------------------------
// Cinema 4D's fixed views (CAMERA_PROJECTION Left to Dimetric). The camera's own rotation does
// not count for them, only its position (measured: a rotated camera renders the same picture).
// The axes are those BaseView::GetMg() gives for each projection of a view; a slant (oblique)
// is BaseView::GetViewParameter()'s scale_z, which moves a point at depth z by
// (scale_z.x * z, -scale_z.y * z) across the picture.
//----------------------------------------------------------------------------------------
struct FixedView
{
	maxon::Int32 projection;
	cinema::Vector v1;
	cinema::Vector v2;
	cinema::Vector v3;
	maxon::Float64 slantX;
	maxon::Float64 slantY;
};

static const maxon::Float64 SQRT3_2 = 0.86602540378443865;
static const maxon::Float64 SQRT1_2 = 0.70710678118654752;
static const maxon::Float64 SQRT1_6 = 0.40824829046386302;
static const maxon::Float64 SQRT1_3 = 0.57735026918962576;

static const FixedView FIXED_VIEWS[] =
{
	{ Pleft, cinema::Vector(0, 0, -1), cinema::Vector(0, 1, 0), cinema::Vector(1, 0, 0), 0.0, 0.0 },
	{ Pright, cinema::Vector(0, 0, 1), cinema::Vector(0, 1, 0), cinema::Vector(-1, 0, 0), 0.0, 0.0 },
	{ Pfront, cinema::Vector(1, 0, 0), cinema::Vector(0, 1, 0), cinema::Vector(0, 0, 1), 0.0, 0.0 },
	{ Pback, cinema::Vector(-1, 0, 0), cinema::Vector(0, 1, 0), cinema::Vector(0, 0, -1), 0.0, 0.0 },
	{ Ptop, cinema::Vector(1, 0, 0), cinema::Vector(0, 0, 1), cinema::Vector(0, -1, 0), 0.0, 0.0 },
	{ Pbottom, cinema::Vector(1, 0, 0), cinema::Vector(0, 0, -1), cinema::Vector(0, 1, 0), 0.0, 0.0 },
	{ Pmilitary, cinema::Vector(-SQRT3_2, 0, 0.5), cinema::Vector(-0.5, 0, -SQRT3_2), cinema::Vector(0, -1, 0), 0.0, 1.0 },
	{ Pfrog, cinema::Vector(-SQRT3_2, 0, 0.5), cinema::Vector(-0.5, 0, -SQRT3_2), cinema::Vector(0, -1, 0), 0.0, 2.0 },
	{ Pbird, cinema::Vector(-SQRT3_2, 0, 0.5), cinema::Vector(-0.5, 0, -SQRT3_2), cinema::Vector(0, -1, 0), 0.0, 0.5 },
	{ Pgentleman, cinema::Vector(1, 0, 0), cinema::Vector(0, 1, 0), cinema::Vector(0, 0, 1), 0.3535533905932738, -0.3535533905932738 },
	{ Pisometric, cinema::Vector(-SQRT1_2, 0, SQRT1_2), cinema::Vector(-SQRT1_6, 2.0 * SQRT1_6, -SQRT1_6), cinema::Vector(-SQRT1_3, -SQRT1_3, -SQRT1_3), 0.0, 0.0 },
	{ Pdimetric, cinema::Vector(-0.937086259, 0, -0.349097899), cinema::Vector(0.115059725, 0.944123613, -0.308855731),
		cinema::Vector(0.32959157, -0.32959157, -0.884725265), 0.0, 0.0 },
};

cinema::BaseObject* FindRenderCamera(cinema::BaseDocument* doc)
{
	cinema::BaseDraw* const view = doc ? doc->GetRenderBaseDraw() : nullptr;
	if (!view)
		return nullptr;
	cinema::BaseObject* const sceneCamera = view->GetSceneCamera(doc);
	return sceneCamera ? sceneCamera : view->GetEditorCamera();
}

CameraFraming CameraFraming::Full(maxon::Int32 width, maxon::Int32 height, maxon::Float64 pixelAspect)
{
	CameraFraming framing;
	framing.width = width;
	framing.height = height;
	framing.pixelAspect = pixelAspect > 0.0 ? pixelAspect : 1.0;
	framing.frameWidth = maxon::Float64(width);
	framing.frameHeight = maxon::Float64(height);
	return framing;
}

CameraFraming CameraFraming::Fit(maxon::Int32 width, maxon::Int32 height, maxon::Float64 frameAspect)
{
	CameraFraming framing = Full(width, height);
	if (width < 1 || height < 1 || frameAspect <= 0.0)
		return framing;
	if (maxon::Float64(width) >= maxon::Float64(height) * frameAspect)
		framing.frameWidth = maxon::Float64(height) * frameAspect;	// image wider than the camera's picture
	else
		framing.frameHeight = maxon::Float64(width) / frameAspect;
	return framing;
}

// The camera's sensor spans the camera's picture. Blender's sensor spans the whole image
// width, so an image wider than the picture needs a sensor wider by this factor.
static maxon::Float64 SensorScale(const CameraFraming& framing)
{
	return framing.frameWidth > 0.0 ? maxon::Float64(framing.width) / framing.frameWidth : 1.0;
}

// Whether @p projection is a parallel one: Parallel or one of the fixed views. Cinema 4D's cameras have no other besides
// Perspective; a Redshift camera has four more under the same id (orscamera.h, RSCAMERAOBJECT_PROJECTION_SPHERICAL and the
// three after it).
static maxon::Bool IsParallelProjection(maxon::Int32 projection)
{
	if (projection == Pparallel)
		return true;
	for (const FixedView& view : FIXED_VIEWS)
	{
		if (view.projection == projection)
			return true;
	}
	return false;
}

// Cinema 4D's spherical camera as Blender's equirectangular panorama (measured
// against the Standard renderer). Longitude grows towards the camera's right in both. Cinema 4D's
// latitude range is upside down against the picture: with "Fit Frame" the picture's top is
// -(Lat Min) and its bottom -(Lat Max).
static void ReadSphericalCamera(const cinema::BaseObject* camera, CameraValues& values)
{
	values.kind = CAMERAKIND::PANORAMIC;
	values.panorama = PanoramaValues();
	values.panorama.type = CYCLESCAMERA_PANORAMA_EQUIRECTANGULAR;
	if (GetIntParameter(camera, CAMERAOBJECT_SPC_PROJECTION_MAPPING, SPC_MAPPING_LATLONG) != SPC_MAPPING_LATLONG ||
		GetIntParameter(camera, CAMERAOBJECT_SPC_GIZMO, SPC_GIZMO_LATLONG) == SPC_GIZMO_DOME)
		values.notes |= CAMERANOTE::SPHERICAL_MAPPING;
	if (GetBoolParameter(camera, CAMERAOBJECT_SPC_FULL_RANGE_ENABLE, false))
		return;
	const maxon::Float64 longMin = GetFloatParameter(camera, CAMERAOBJECT_SPC_LONG_MIN, -values.panorama.longitudeMax);
	const maxon::Float64 longMax = GetFloatParameter(camera, CAMERAOBJECT_SPC_LONG_MAX, values.panorama.longitudeMax);
	const maxon::Float64 latMin = GetFloatParameter(camera, CAMERAOBJECT_SPC_LAT_MIN, -values.panorama.latitudeMax);
	const maxon::Float64 latMax = GetFloatParameter(camera, CAMERAOBJECT_SPC_LAT_MAX, values.panorama.latitudeMax);
	const maxon::Bool full = maxon::Abs(longMin + maxon::PI) < 1e-6 && maxon::Abs(longMax - maxon::PI) < 1e-6 &&
		maxon::Abs(latMin + maxon::PI05) < 1e-6 && maxon::Abs(latMax - maxon::PI05) < 1e-6;
	if (full)
		return;
	if (!GetBoolParameter(camera, CAMERAOBJECT_SPC_FIT_FRAME, false))
	{
		// Cinema 4D then draws the whole sphere and leaves what is outside the range black.
		values.notes |= CAMERANOTE::SPHERICAL_CROPPED;
		return;
	}
	values.panorama.longitudeMin = longMin;
	values.panorama.longitudeMax = longMax;
	values.panorama.latitudeMin = -latMax;
	values.panorama.latitudeMax = -latMin;
}

// A Redshift camera's projection "Spherical" as the whole equirectangular panorama: its mappings are a lat-long picture and
// three cube layouts (orscamera.h, RSCAMERAOBJECT_MAPPING), and the header lists no range of angles for it. That its middle
// looks along the camera's axis, as Cinema 4D's and Blender's do, is assumed [not compared with Redshift].
static void ReadRedshiftSphericalCamera(const cinema::BaseObject* camera, CameraValues& values)
{
	values.kind = CAMERAKIND::PANORAMIC;
	values.panorama = PanoramaValues();
	values.panorama.type = CYCLESCAMERA_PANORAMA_EQUIRECTANGULAR;
	if (GetIntParameter(camera, RSCAMERAOBJECT_MAPPING, RSCAMERAOBJECT_MAPPING_LATITUDE_LONGITUDE) != RSCAMERAOBJECT_MAPPING_LATITUDE_LONGITUDE)
		values.notes |= CAMERANOTE::SPHERICAL_MAPPING;
}

// The settings of the Lens tab the camera supplies unless "Override" is on (0.5.0). Which of them Blender reads for a lens type
// is measured (docs/reference/blender.md, "Cameras"); the others are sent and do nothing.
static void ReadLensOverride(const cinema::BaseContainer& data, CameraValues& values)
{
	if (!data.GetBool(CYCLESCAMERA_LENS_OVERRIDE, false))
		return;
	values.sensorFit = SENSORFIT(maxon::ClampValue(data.GetInt32(CYCLESCAMERA_LENS_SENSOR_FIT, CAMERATAG_DEFAULT::SENSOR_FIT), maxon::Int32(0), maxon::Int32(2)));
	values.sensorWidth = maxon::Max(data.GetFloat(CYCLESCAMERA_LENS_SENSOR_WIDTH, CAMERATAG_DEFAULT::SENSOR_WIDTH), 1.0);
	values.sensorHeight = maxon::Max(data.GetFloat(CYCLESCAMERA_LENS_SENSOR_HEIGHT, CAMERATAG_DEFAULT::SENSOR_HEIGHT), 1.0);
	values.focalLength = maxon::Max(TagFocalLength(data), 1.0);
	values.blenderShift = true;
	values.shiftX = data.GetFloat(CYCLESCAMERA_LENS_SHIFT_X, 0.0);
	values.shiftY = data.GetFloat(CYCLESCAMERA_LENS_SHIFT_Y, 0.0);
	// A start of 0 is none: a parallel view then clips nothing, not even behind the camera, as Cinema 4D's.
	values.nearClip = data.GetFloat(CYCLESCAMERA_LENS_CLIP_START, CAMERATAG_DEFAULT::CLIP_START);
	values.nearEnabled = values.nearClip > 0.0;
	values.farEnabled = true;
	values.farClip = data.GetFloat(CYCLESCAMERA_LENS_CLIP_END, CAMERATAG_DEFAULT::CLIP_END);
}

// The Cycles Camera tag's Lens tab.
static void ReadTagLens(const cinema::BaseContainer& data, const cinema::BaseObject* camera, maxon::Bool withOverride, CameraValues& values)
{
	const maxon::Int32 type = data.GetInt32(CYCLESCAMERA_LENS_TYPE, CYCLESCAMERA_LENS_TYPE_CAMERA);
	if (type == CYCLESCAMERA_LENS_TYPE_CAMERA)
	{
		// The camera's own projection, whichever it is, with the tag's values for what it supplies (0.5.0); of a parallel
		// view, the fixed ones among them, the width too.
		if (!withOverride || !data.GetBool(CYCLESCAMERA_LENS_OVERRIDE, false))
			return;
		ReadLensOverride(data, values);
		if (values.kind == CAMERAKIND::ORTHOGRAPHIC)
		{
			values.parallelWidth = data.GetFloat(CYCLESCAMERA_LENS_ORTHO_SCALE, CAMERATAG_DEFAULT::ORTHO_SCALE);
			values.clipsBehind = values.nearEnabled;
		}
		return;
	}

	// The tag's lens replaces the camera's projection; the camera's own placement counts.
	values.mg = camera->GetMg();
	values.obliqueX = 0.0;
	values.obliqueY = 0.0;
	values.notes &= ~(CAMERANOTE::SPHERICAL_CROPPED | CAMERANOTE::SPHERICAL_MAPPING | CAMERANOTE::SPHERICAL_PARALLEL | CAMERANOTE::PROJECTION);
	values.clipsBehind = true;
	values.nearEnabled = GetBoolParameter(camera, CAMERAOBJECT_NEAR_CLIPPING_ENABLE, false);
	values.farEnabled = GetBoolParameter(camera, CAMERAOBJECT_FAR_CLIPPING_ENABLE, false);
	if (withOverride)
		ReadLensOverride(data, values);
	if (type == CYCLESCAMERA_LENS_TYPE_PERSPECTIVE)
	{
		values.kind = CAMERAKIND::PERSPECTIVE;
		return;
	}
	if (type == CYCLESCAMERA_LENS_TYPE_ORTHOGRAPHIC)
	{
		values.kind = CAMERAKIND::ORTHOGRAPHIC;
		values.parallelWidth = data.GetFloat(CYCLESCAMERA_LENS_ORTHO_SCALE, CAMERATAG_DEFAULT::ORTHO_SCALE);
		values.clipsBehind = values.nearEnabled;	// as Cinema 4D's parallel projection
		return;
	}
	if (type == CYCLESCAMERA_LENS_TYPE_CUSTOM)
	{
		// The script gets the camera's sensor and focal length as Blender's camera has them (cam:sensor_size).
		values.kind = CAMERAKIND::CUSTOM;
		values.custom.fromFile = data.GetInt32(CYCLESCAMERA_LENS_CUSTOM_SOURCE, CYCLESCAMERA_CUSTOM_SOURCE_TEXT) == CYCLESCAMERA_CUSTOM_SOURCE_FILE;
		// A file named relative to the document is found as a texture is (beside it, in its "tex" folder, the search paths).
		const cinema::Filename file = data.GetFilename(CYCLESCAMERA_LENS_CUSTOM_FILE);
		const cinema::BaseDocument* const doc = camera->GetDocument();
		cinema::Filename resolved;
		if (file.IsPopulated() && cinema::GenerateTexturePath(doc ? doc->GetDocumentPath() : cinema::Filename(), file, cinema::Filename(), &resolved) &&
			resolved.IsPopulated())
			values.custom.file = resolved.GetString();
		else
			values.custom.file = file.GetString();
		values.custom.code = data.GetString(CYCLESCAMERA_LENS_CUSTOM_CODE);
		values.custom.parameters = data.GetString(CYCLESCAMERA_LENS_CUSTOM_PARAMETERS);
		return;
	}
	if (type == CYCLESCAMERA_LENS_TYPE_SIMULATION)
	{
		// The lens simulation (0.5.0): the camera's focal length and sensor (or the tag's under "Override") with the faults the
		// tag sets (scene/lens_simulation.h).
		values.kind = CAMERAKIND::LENS_SIMULATION;
		values.simulation = LensSimulation::Read(data);
		return;
	}

	values.kind = CAMERAKIND::PANORAMIC;
	PanoramaValues& panorama = values.panorama;
	panorama.type = data.GetInt32(CYCLESCAMERA_LENS_PANORAMA_TYPE, CYCLESCAMERA_PANORAMA_FISHEYE_EQUISOLID);
	panorama.fisheyeFov = data.GetFloat(CYCLESCAMERA_LENS_FISHEYE_FOV, CAMERATAG_DEFAULT::FISHEYE_FOV);
	panorama.fisheyeLens = data.GetFloat(CYCLESCAMERA_LENS_FISHEYE_LENS, CAMERATAG_DEFAULT::FISHEYE_LENS);
	panorama.latitudeMin = data.GetFloat(CYCLESCAMERA_LENS_LATITUDE_MIN, -CAMERATAG_DEFAULT::LATITUDE);
	panorama.latitudeMax = data.GetFloat(CYCLESCAMERA_LENS_LATITUDE_MAX, CAMERATAG_DEFAULT::LATITUDE);
	panorama.longitudeMin = data.GetFloat(CYCLESCAMERA_LENS_LONGITUDE_MIN, -CAMERATAG_DEFAULT::LONGITUDE);
	panorama.longitudeMax = data.GetFloat(CYCLESCAMERA_LENS_LONGITUDE_MAX, CAMERATAG_DEFAULT::LONGITUDE);
	for (maxon::Int32 i = 0; i < 5; ++i)
		panorama.polynomial[i] = data.GetFloat(CYCLESCAMERA_LENS_POLYNOMIAL_K0 + i, CAMERATAG_DEFAULT::POLYNOMIAL[i]);
	panorama.cylinderUMin = data.GetFloat(CYCLESCAMERA_LENS_CYLINDER_U_MIN, -CAMERATAG_DEFAULT::CYLINDER_U);
	panorama.cylinderUMax = data.GetFloat(CYCLESCAMERA_LENS_CYLINDER_U_MAX, CAMERATAG_DEFAULT::CYLINDER_U);
	panorama.cylinderVMin = data.GetFloat(CYCLESCAMERA_LENS_CYLINDER_V_MIN, -CAMERATAG_DEFAULT::CYLINDER_V);
	panorama.cylinderVMax = data.GetFloat(CYCLESCAMERA_LENS_CYLINDER_V_MAX, CAMERATAG_DEFAULT::CYLINDER_V);
	panorama.cylinderRadius = data.GetFloat(CYCLESCAMERA_LENS_CYLINDER_RADIUS, CAMERATAG_DEFAULT::CYLINDER_RADIUS);
}

// What of Redshift's and Octane's depth of field is named (ReadRedshiftDepthOfField, ReadOctaneDepthOfField); none once the
// Cycles Camera tag's wins.
static const CAMERANOTE REDSHIFT_BOKEH_NOTES = CAMERANOTE::BOKEH_IMAGE | CAMERANOTE::BOKEH_ABERRATION | CAMERANOTE::BOKEH_AUTO_FOCUS |
	CAMERANOTE::BOKEH_BLADES | CAMERANOTE::BOKEH_POWER | CAMERANOTE::OCTANE_ROUNDNESS | CAMERANOTE::OCTANE_EDGE | CAMERANOTE::OCTANE_SIDES;

// The Cycles Camera tag's Depth of Field tab.
static void ReadTagDepthOfField(const cinema::BaseTag* tag, const cinema::BaseContainer& data, CameraValues& values)
{
	// A tagged camera has depth of field only while the box is checked, as Blender's camera; the
	// camera's own values and the render setting then no longer count.
	// Redshift's own depth of field of the camera (already in values, ON) still counts with the box unchecked, as
	// Redshift's exposure counts beside the tag's Color tab (0.3.0; docs/architecture.md, decision 43); so does
	// the Octane Camera tag's thin lens (0.4.0).
	if (!data.GetBool(CYCLESCAMERA_DOF_ENABLE, false))
	{
		if (values.dof != CAMERADOF::ON)
			values.dof = CAMERADOF::OFF;
		return;
	}

	values.notes &= ~REDSHIFT_BOKEH_NOTES;
	values.autoFocus = false;
	values.dof = CAMERADOF::ON;
	values.focusDistance = data.GetFloat(CYCLESCAMERA_DOF_FOCUS_DISTANCE, CAMERATAG_DEFAULT::FOCUS_DISTANCE);
	values.fStop = data.GetFloat(CYCLESCAMERA_DOF_FSTOP, CAMERATAG_DEFAULT::FSTOP);
	values.blades = data.GetInt32(CYCLESCAMERA_DOF_BLADES, CAMERATAG_DEFAULT::BLADES);
	values.bladeRotation = data.GetFloat(CYCLESCAMERA_DOF_ROTATION, CAMERATAG_DEFAULT::ROTATION);
	values.ratio = data.GetFloat(CYCLESCAMERA_DOF_RATIO, CAMERATAG_DEFAULT::RATIO);

	// A focus object is sent as its distance, measured as Blender and Cinema 4D both measure it:
	// along the camera's view axis. The plugin reads the scene again after every change, so the
	// distance follows a moving object in the IPR; and the object need not be a scene item.
	const cinema::BaseObject* const focus = data.GetObjectLink(CYCLESCAMERA_DOF_FOCUS_OBJECT, tag->GetDocument());
	if (focus)
	{
		const cinema::Vector axis = values.mg.sqmat.v3.GetNormalized();
		values.focusDistance = maxon::Abs(Dot(axis, focus->GetMg().off - values.mg.off));
	}
}

CameraValues CameraValues::Read(const cinema::BaseObject* camera, maxon::Bool cycles4d, maxon::Bool withOverride)
{
	CameraValues values;
	values.name = camera->GetName();
	values.mg = camera->GetMg();
	values.focalLength = GetFloatParameter(camera, CAMERA_FOCUS, 36.0);
	values.sensorWidth = GetFloatParameter(camera, CAMERAOBJECT_APERTURE, 36.0);
	const maxon::Float64 zoom = GetFloatParameter(camera, CAMERA_ZOOM, 1.0);
	values.parallelWidth = PARALLEL_WIDTH_AT_ZOOM_1 / (zoom > 1e-9 ? zoom : 1e-9);
	values.filmOffsetX = GetFloatParameter(camera, CAMERAOBJECT_FILM_OFFSET_X, 0.0);
	values.filmOffsetY = GetFloatParameter(camera, CAMERAOBJECT_FILM_OFFSET_Y, 0.0);
	values.nearEnabled = GetBoolParameter(camera, CAMERAOBJECT_NEAR_CLIPPING_ENABLE, false);
	values.farEnabled = GetBoolParameter(camera, CAMERAOBJECT_FAR_CLIPPING_ENABLE, false);
	values.nearClip = GetFloatParameter(camera, CAMERAOBJECT_NEAR_CLIPPING, 0.0);
	values.farClip = GetFloatParameter(camera, CAMERAOBJECT_FAR_CLIPPING, 0.0);
	// Cinema 4D keeps the distance of the camera's own focus object here, measured along the
	// view axis, once the document is evaluated (measured: 1400 for an object 1400 ahead and 300
	// aside).
	values.focusDistance = GetFloatParameter(camera, CAMERAOBJECT_TARGETDISTANCE, 2000.0);
	values.fStop = GetFloatParameter(camera, CAMERAOBJECT_FNUMBER_VALUE, 8.0);

	// Projections, measured against the Standard renderer (docs/reference/c4d-sdk.md, "Cameras
	// and views"): perspective and parallel use the camera's rotation, and a parallel camera
	// clips only where near clipping is set; the fixed views ignore the rotation and all clipping.
	const maxon::Int32 projection = GetIntParameter(camera, CAMERA_PROJECTION, Pperspective);
	const maxon::Bool spherical = GetBoolParameter(camera, CAMERAOBJECT_SPC_ENABLE, false);
	if (projection == Pperspective)
	{
		values.kind = CAMERAKIND::PERSPECTIVE;
		if (spherical)
			ReadSphericalCamera(camera, values);
	}
	else if (!IsParallelProjection(projection))
	{
		// A Redshift camera's own: "Spherical" is Blender's equirectangular panorama; for "Fisheye", "Cylindrical" and "Stereo
		// Spherical" no exact counterpart is known (how Redshift lays them out was not measured), so the camera's lens as a
		// perspective one, named. Any other number stays a perspective view too, never a parallel one.
		values.kind = CAMERAKIND::PERSPECTIVE;
		if (camera->GetType() == Orscamera && projection == RSCAMERAOBJECT_PROJECTION_SPHERICAL)
			ReadRedshiftSphericalCamera(camera, values);
		else
			values.notes |= CAMERANOTE::PROJECTION;
	}
	else
	{
		values.kind = CAMERAKIND::ORTHOGRAPHIC;
		values.clipsBehind = projection == Pparallel && values.nearEnabled;
		if (spherical)
			values.notes |= CAMERANOTE::SPHERICAL_PARALLEL;
		for (const FixedView& view : FIXED_VIEWS)
		{
			if (view.projection != projection)
				continue;
			values.mg = cinema::Matrix(values.mg.off, view.v1, view.v2, view.v3);
			values.obliqueX = view.slantX;
			values.obliqueY = view.slantY;
			// These views clip nothing, whatever the camera's clipping settings say.
			values.nearEnabled = false;
			values.farEnabled = false;
			break;
		}
	}

	// Redshift's own depth of field (a Redshift camera's Bokeh, the RS Camera tag's); a perspective view's only, as Cinema
	// 4D's own (Redshift's orthographic camera is not measured).
	if (values.kind == CAMERAKIND::PERSPECTIVE)
	{
		ReadRedshiftDepthOfField(camera, values);
		// The Octane Camera tag's thin lens (0.4.0), on a perspective view only (its orthographic and other camera types are
		// named, scene/octane_notes.cpp).
		ReadOctaneDepthOfField(camera, values);
		// Cycles 4D's cyCamera tag (0.4.0), before the Cycles Camera tag, whose checked box wins.
		if (cycles4d)
			ReadCycles4DDepthOfField(camera, values);
	}

	if (const cinema::BaseTag* const tag = FindCameraTag(camera))
	{
		const cinema::BaseContainer& data = tag->GetDataInstanceRef();
		ReadTagLens(data, camera, withOverride, values);
		// The depth of field read above was for a perspective lens: gone when the tag's lens is another one (an f-number means
		// another aperture on Blender's orthographic camera). The tag's own still counts.
		// (A simulated lens is a perspective one with faults: it keeps it.)
		if (values.kind != CAMERAKIND::PERSPECTIVE && values.kind != CAMERAKIND::LENS_SIMULATION && values.dof == CAMERADOF::ON)
		{
			values.dof = CAMERADOF::RENDER_SETTINGS;
			values.autoFocus = false;
			values.notes &= ~REDSHIFT_BOKEH_NOTES;
		}
		ReadTagDepthOfField(tag, data, values);
	}
	return values;
}

CameraFilm CameraFilm::Of(const CameraValues& camera, const CameraFraming& framing)
{
	CameraFilm film;
	film.sensorWidth = camera.sensorWidth;
	film.parallelWidth = camera.parallelWidth;
	film.offsetX = camera.filmOffsetX;
	film.offsetY = camera.filmOffsetY;
	if (framing.frameWidth <= 0.0 || framing.frameHeight <= 0.0)
		return film;
	// Width over height as the eye sees the picture.
	const maxon::Float64 shape = framing.frameWidth * framing.pixelAspect / framing.frameHeight;
	const maxon::Bool upright = camera.sensorFit == SENSORFIT::VERTICAL || (camera.sensorFit == SENSORFIT::AUTO && shape < 1.0);
	if (upright)
	{
		film.sensorWidth = (camera.sensorFit == SENSORFIT::VERTICAL ? camera.sensorHeight : camera.sensorWidth) * shape;
		film.parallelWidth = camera.parallelWidth * shape;
	}
	if (camera.blenderShift)
	{
		// Blender counts a shift in the side the sensor is fitted to, for a panorama and a custom lens always in the width.
		const maxon::Bool flat = camera.kind == CAMERAKIND::PERSPECTIVE || camera.kind == CAMERAKIND::ORTHOGRAPHIC || camera.kind == CAMERAKIND::LENS_SIMULATION;
		const maxon::Float64 widths = upright && flat ? 1.0 / shape : 1.0;
		film.offsetX = camera.shiftX * widths;
		film.offsetY = -camera.shiftY * widths * shape;
	}
	return film;
}

CameraLens CameraLens::Of(const cinema::BaseObject* camera)
{
	const CameraValues values = CameraValues::Read(camera, true, false);
	const cinema::BaseDocument* const doc = camera->GetDocument();
	const cinema::RenderData* const renderData = doc ? doc->GetActiveRenderData() : nullptr;
	maxon::Float64 shape = 16.0 / 9.0;
	if (renderData)
	{
		const cinema::BaseContainer& data = renderData->GetDataInstanceRef();
		const maxon::Float64 height = data.GetFloat(RDATA_YRES);
		const maxon::Float64 pixel = data.GetFloat(RDATA_PIXELASPECT, 1.0);
		if (height >= 1.0 && data.GetFloat(RDATA_XRES) >= 1.0)
			shape = data.GetFloat(RDATA_XRES) * (pixel > 0.0 ? pixel : 1.0) / height;
	}
	CameraLens lens;
	lens.focalLength = values.focalLength;
	lens.sensorWidth = values.sensorWidth;
	lens.sensorHeight = values.sensorWidth / shape;
	lens.shiftX = values.filmOffsetX;
	lens.shiftY = -values.filmOffsetY / shape;
	const Coords coords = Coords::FromDocument(doc);
	maxon::Float64 start = 0.0, end = 0.0;
	ClipRange(coords, values, start, end);
	const maxon::Float64 scale = coords.GetScale() > 0.0 ? coords.GetScale() : 1.0;
	lens.clipStart = start / scale;
	lens.clipEnd = end / scale;
	lens.parallelWidth = values.parallelWidth;
	// A parallel view that clips nothing.
	if (values.kind == CAMERAKIND::ORTHOGRAPHIC && !values.clipsBehind)
		lens.clipStart = 0.0;
	return lens;
}

maxon::Bool CameraValues::HasDepthOfField(maxon::Bool renderSetting) const
{
	if (dof == CAMERADOF::ON)
		return true;
	// Cinema 4D's own depth of field has always been translated for perspective cameras only.
	return dof == CAMERADOF::RENDER_SETTINGS && renderSetting && kind == CAMERAKIND::PERSPECTIVE;
}

// Blender maps a panorama's range onto the whole image. When the image is larger than the
// camera's picture (the IPR's "Fit Window"), the range of the two panoramas that have one grows
// with it, so the camera's picture keeps its place and the image shows more around it (latitude
// at most to the poles). The other panorama types fill the image as they are [untested].
static PanoramaValues Framed(const PanoramaValues& panorama, const CameraFraming& framing)
{
	PanoramaValues framed = panorama;
	if (framing.frameWidth <= 0.0 || framing.frameHeight <= 0.0)
		return framed;
	const maxon::Float64 wider = maxon::Float64(framing.width) / framing.frameWidth;
	const maxon::Float64 taller = maxon::Float64(framing.height) / framing.frameHeight;
	const auto grow = [](maxon::Float64& low, maxon::Float64& high, maxon::Float64 factor)
	{
		const maxon::Float64 centre = (low + high) * 0.5;
		const maxon::Float64 half = (high - low) * 0.5 * factor;
		low = centre - half;
		high = centre + half;
	};
	if (panorama.type == CYCLESCAMERA_PANORAMA_EQUIRECTANGULAR)
	{
		grow(framed.longitudeMin, framed.longitudeMax, wider);
		grow(framed.latitudeMin, framed.latitudeMax, taller);
		framed.latitudeMin = maxon::Max(framed.latitudeMin, -maxon::PI05);
		framed.latitudeMax = maxon::Min(framed.latitudeMax, maxon::PI05);
	}
	else if (panorama.type == CYCLESCAMERA_PANORAMA_CENTRAL_CYLINDRICAL)
	{
		grow(framed.cylinderUMin, framed.cylinderUMax, wider);
		grow(framed.cylinderVMin, framed.cylinderVMax, taller);
	}
	return framed;
}

static void WritePanorama(JsonWriter& json, const PanoramaValues& panorama)
{
	static const maxon::Char* const TYPES[] = { "EQUIRECTANGULAR", "EQUIANGULAR_CUBEMAP_FACE", "MIRRORBALL", "FISHEYE_EQUIDISTANT",
		"FISHEYE_EQUISOLID", "FISHEYE_LENS_POLYNOMIAL", "CENTRAL_CYLINDRICAL" };
	const maxon::Int32 type = maxon::ClampValue(panorama.type, maxon::Int32(0), maxon::Int32(6));
	json.BeginObject("panorama");
	json.String("panorama_type", maxon::String(TYPES[type]));
	switch (type)
	{
		case CYCLESCAMERA_PANORAMA_EQUIRECTANGULAR:
			json.Float("latitude_min", panorama.latitudeMin);
			json.Float("latitude_max", panorama.latitudeMax);
			json.Float("longitude_min", panorama.longitudeMin);
			json.Float("longitude_max", panorama.longitudeMax);
			break;
		case CYCLESCAMERA_PANORAMA_FISHEYE_EQUIDISTANT:
			json.Float("fisheye_fov", panorama.fisheyeFov);
			break;
		case CYCLESCAMERA_PANORAMA_FISHEYE_EQUISOLID:
			json.Float("fisheye_fov", panorama.fisheyeFov);
			json.Float("fisheye_lens", panorama.fisheyeLens);
			break;
		case CYCLESCAMERA_PANORAMA_FISHEYE_LENS_POLYNOMIAL:
			json.Float("fisheye_fov", panorama.fisheyeFov);
			json.Float("fisheye_polynomial_k0", panorama.polynomial[0]);
			json.Float("fisheye_polynomial_k1", panorama.polynomial[1]);
			json.Float("fisheye_polynomial_k2", panorama.polynomial[2]);
			json.Float("fisheye_polynomial_k3", panorama.polynomial[3]);
			json.Float("fisheye_polynomial_k4", panorama.polynomial[4]);
			break;
		case CYCLESCAMERA_PANORAMA_CENTRAL_CYLINDRICAL:
			json.Float("central_cylindrical_range_u_min", panorama.cylinderUMin);
			json.Float("central_cylindrical_range_u_max", panorama.cylinderUMax);
			json.Float("central_cylindrical_range_v_min", panorama.cylinderVMin);
			json.Float("central_cylindrical_range_v_max", panorama.cylinderVMax);
			json.Float("central_cylindrical_radius", panorama.cylinderRadius);
			break;
		default:
			break;	// the cubemap face and the mirror ball have no settings
	}
	json.EndObject();
}

// The camera's matrix as Blender gets it. For an oblique view its third axis is the direction
// the rays travel, which is not perpendicular to the picture (protocol.md, `camera`).
static cinema::Matrix ViewMatrix(const CameraValues& camera, const cinema::Matrix& mg)
{
	if (camera.kind != CAMERAKIND::ORTHOGRAPHIC || (camera.obliqueX == 0.0 && camera.obliqueY == 0.0))
		return mg;
	const cinema::Vector x = mg.sqmat.v1.GetNormalized();
	const cinema::Vector y = mg.sqmat.v2.GetNormalized();
	const cinema::Vector z = mg.sqmat.v3.GetNormalized();
	// A point drawn at (px + sx * depth, py - sy * depth) lies on a ray along (-sx, sy, 1).
	return cinema::Matrix(mg.off, x, y, z - camera.obliqueX * x + camera.obliqueY * y);
}

// Where nothing is clipped, Blender's orthographic camera stands far back along its rays.
static cinema::Matrix MovedBack(const cinema::Matrix& view, maxon::Float64 units)
{
	cinema::Matrix moved = view;
	moved.off -= view.sqmat.v3.GetNormalized() * units;
	return moved;
}

// One value the custom lens's parameters give (CustomLens::parameters, 0.5.0): a number, a switch, a text, or two to four numbers
// (a vector or colour).
struct LensParameter
{
	static const maxon::Int32 NUMBER = 0, SWITCH = 1, TEXT = 2, NUMBERS = 3;
	maxon::Int32 kind = NUMBER;
	maxon::String name;
	maxon::Float64 numbers[4] = { 0.0, 0.0, 0.0, 0.0 };
	maxon::Int count = 1;
	maxon::Bool on = false;
	maxon::String text;
};

// Whether @p name can name an OSL parameter: a letter or "_", then letters, digits and "_".
static maxon::Bool IsParameterName(const maxon::String& name)
{
	if (name.IsEmpty())
		return false;
	for (maxon::Int i = 0; i < name.GetLength(); ++i)
	{
		const maxon::Utf32Char c = name[i];
		const maxon::Bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
		if (!letter && !(i > 0 && c >= '0' && c <= '9'))
			return false;
	}
	return true;
}

// The "name = value" lines of a custom lens's parameters: blank lines and lines starting with "#" or "//" are left out; a line that
// is none of the forms (CYCLESCAMERA_LENS_CUSTOM_PARAMETERS) goes to @p unread.
static maxon::Result<void> ParseLensParameters(const maxon::String& text, maxon::BaseArray<LensParameter>& parameters, maxon::BaseArray<maxon::String>& unread)
{
	iferr_scope;
	maxon::BaseArray<maxon::String> lines;
	text.Split("\n"_s, true, lines) iferr_return;
	for (maxon::String line : lines)
	{
		line.Trim() iferr_return;
		if (line.IsEmpty() || line.StartsWith('#') || line.StartsWith("//"_s))
			continue;
		const maxon::Int equals = line.FindIndex('=');
		maxon::String name = equals > 0 ? line.GetPart(0, equals) : maxon::String();
		maxon::String value = equals > 0 ? line.GetPart(equals + 1, maxon::StringEnd()) : maxon::String();
		name.Trim() iferr_return;
		value.Trim() iferr_return;
		if (!IsParameterName(name) || value.IsEmpty())
		{
			unread.Append(line) iferr_return;
			continue;
		}
		LensParameter parameter;
		parameter.name = name;
		maxon::Bool read = true;
		const maxon::String lower = value.ToLower();
		if (value.StartsWith('"'))
		{
			parameter.kind = LensParameter::TEXT;
			read = value.GetLength() >= 2 && value.EndsWith('"');
			if (read)
				parameter.text = value.GetPart(1, value.GetLength() - 2);
		}
		else if (lower == "true"_s || lower == "on"_s || lower == "false"_s || lower == "off"_s)
		{
			parameter.kind = LensParameter::SWITCH;
			parameter.on = lower == "true"_s || lower == "on"_s;
		}
		else if (value.FindIndex(',') >= 0)
		{
			parameter.kind = LensParameter::NUMBERS;
			maxon::BaseArray<maxon::String> parts;
			value.Split(","_s, true, parts) iferr_return;
			parameter.count = parts.GetCount();
			read = parameter.count >= 2 && parameter.count <= 4;
			for (maxon::Int i = 0; read && i < parameter.count; ++i)
			{
				iferr (parameter.numbers[i] = parts[i].ToFloat())
					read = false;
			}
		}
		else
		{
			iferr (parameter.numbers[0] = value.ToFloat())
				read = false;
		}
		if (read)
		{
			parameters.Append(std::move(parameter)) iferr_return;
		}
		else
		{
			unread.Append(line) iferr_return;
		}
	}
	return maxon::OK;
}

// The `custom` of a `camera` item (0.5.0): the script from its file or its code, and the parameters' values.
static void WriteCustomLens(JsonWriter& json, const CustomLens& lens, const maxon::String& camera)
{
	json.BeginObject("custom");
	json.String("camera", camera);
	json.String("source", lens.fromFile ? "FILE"_s : "TEXT"_s);
	if (lens.fromFile)
		json.String("filepath", lens.file);
	else
		json.String("code", lens.code);
	maxon::BaseArray<LensParameter> parameters;
	maxon::BaseArray<maxon::String> unread;
	iferr (ParseLensParameters(lens.parameters, parameters, unread))
		parameters.Reset();	// out of memory: the script's defaults
	json.BeginArray("parameters");
	for (const LensParameter& parameter : parameters)
	{
		json.BeginObject();
		json.String("name", parameter.name);
		switch (parameter.kind)
		{
			case LensParameter::NUMBER: json.Float("value", parameter.numbers[0]); break;
			case LensParameter::SWITCH: json.Bool("value", parameter.on); break;
			case LensParameter::TEXT: json.String("value", parameter.text); break;
			case LensParameter::NUMBERS: json.Floats("value", parameter.numbers, parameter.count); break;
		}
		json.EndObject();
	}
	json.EndArray();
	json.EndObject();
}

LensFrame GetLensFrame(const Coords& coords, const CameraValues& camera, const CameraFraming& framing)
{
	const CameraFilm film = CameraFilm::Of(camera, framing);
	const maxon::Float64 imageWidth = framing.width > 0 ? maxon::Float64(framing.width) : 1.0;
	const maxon::Float64 imageHeight = framing.height > 0 ? maxon::Float64(framing.height) : 1.0;
	const maxon::Float64 pixelAspect = framing.pixelAspect > 0.0 ? framing.pixelAspect : 1.0;
	LensFrame frame;
	frame.focalLength = camera.focalLength;
	// The sensor spans the image's width; its height follows from the image's shape as it is seen.
	frame.imageWidth = film.sensorWidth * SensorScale(framing);
	frame.imageHeight = frame.imageWidth * imageHeight / (imageWidth * pixelAspect);
	frame.pictureWidth = film.sensorWidth;
	frame.pictureHeight = framing.frameWidth > 0.0 ? film.sensorWidth * framing.frameHeight / (framing.frameWidth * pixelAspect) : frame.imageHeight;
	frame.shiftX = film.offsetX * framing.frameWidth / imageWidth;
	frame.shiftY = -film.offsetY * framing.frameHeight / imageHeight;
	// (A simulated lens is the tag's, so the render setting "Depth of Field" does not count: CameraValues::HasDepthOfField.)
	frame.depthOfField = camera.dof == CAMERADOF::ON;
	frame.fStop = camera.fStop;
	frame.focusDistance = frame.depthOfField ? coords.Length(camera.focusDistance) : 0.0;
	frame.blades = frame.depthOfField && camera.blades >= 3 ? camera.blades : 0;
	frame.bladeRotation = camera.bladeRotation;
	frame.ratio = camera.ratio;
	frame.metresPerUnit = coords.GetScale();
	return frame;
}

void WriteCameraFields(JsonWriter& json, const Coords& coords, const CameraValues& camera, const CameraFraming& framing, const cinema::Matrix* motion,
	LENSTARGET lensTarget)
{
	const CameraFilm film = CameraFilm::Of(camera, framing);
	const maxon::Float64 sensorScale = SensorScale(framing);
	const maxon::Float64 imageWidth = framing.width > 0 ? maxon::Float64(framing.width) : 1.0;
	const maxon::Bool orthographic = camera.kind == CAMERAKIND::ORTHOGRAPHIC;
	const maxon::Bool unclipped = orthographic && !camera.clipsBehind;
	// UNCLIPPED_DEPTH in document units.
	const maxon::Float64 back = unclipped && coords.GetScale() > 0.0 ? UNCLIPPED_DEPTH / coords.GetScale() : 0.0;

	maxon::Float64 matrix[16];
	coords.AimedMatrix(MovedBack(ViewMatrix(camera, camera.mg), back), matrix);

	json.Floats("matrix", matrix, 16);
	if (motion)
	{
		maxon::Float64 moved[32];
		coords.AimedMatrix(MovedBack(ViewMatrix(camera, motion[0]), back), moved);
		coords.AimedMatrix(MovedBack(ViewMatrix(camera, motion[1]), back), moved + 16);
		json.Floats("motion", moved, 32);
	}
	maxon::String type = camera.kind == CAMERAKIND::PANORAMIC ? "PANO"_s : camera.kind == CAMERAKIND::CUSTOM ? "CUSTOM"_s : orthographic ? "ORTHO"_s : "PERSP"_s;
	// Blender's shift of a perspective camera: both in image widths (the comment below).
	const maxon::Float64 shiftX = film.offsetX * framing.frameWidth / imageWidth;
	maxon::Float64 shiftY = -film.offsetY * framing.frameHeight / (imageWidth * framing.pixelAspect);
	// A lens simulation (0.5.0): its shader as Blender's custom camera, or the camera that stands in for it.
	const maxon::Bool simulated = camera.kind == CAMERAKIND::LENS_SIMULATION;
	LensFrame lensFrame;
	LensStandIn standIn;
	if (simulated)
	{
		lensFrame = GetLensFrame(coords, camera, framing);
		if (lensTarget == LENSTARGET::SHADER && !HasLensShader(camera.simulation))
			lensTarget = LENSTARGET::STAND_IN;	// (named by WarnLensSimulation)
		standIn = LensStandIn::Of(camera.simulation, lensFrame, lensTarget);
		type = lensTarget == LENSTARGET::SHADER ? "CUSTOM"_s : standIn.panoramic ? "PANO"_s : "PERSP"_s;
	}
	json.String("type", type);
	// (The camera that stands in for a lens design focused near has a longer lens: LensStandIn.)
	json.Float("lens", simulated && lensTarget != LENSTARGET::SHADER ? standIn.focalLength : camera.focalLength);
	json.Float("sensor_width", film.sensorWidth * sensorScale);
	json.Float("ortho_scale", coords.Length(film.parallelWidth) * sensorScale);
	if (camera.kind == CAMERAKIND::PANORAMIC)
		WritePanorama(json, Framed(camera.panorama, framing));
	if (camera.kind == CAMERAKIND::CUSTOM)
		WriteCustomLens(json, camera.custom, camera.name);
	if (simulated && lensTarget == LENSTARGET::SHADER)
		WriteLensShader(json, camera.name, camera.simulation, lensFrame, standIn, shiftY);
	else if (simulated && standIn.panoramic)
		WriteLensPanorama(json, standIn);
	// Blender adds the shift of a custom or a panoramic camera to the place in the picture as it stands, so an upward shift
	// counts in image heights there (measured against the perspective camera: docs/reference/blender.md, "Lens simulation").
	// So for the lens types "Custom (OSL)" and "Panoramic" too (since 0.5.0; before, their upward film offset was sent as a
	// perspective camera's and moved the picture by its height over its width of what it should).
	if (simulated ? (lensTarget == LENSTARGET::SHADER || standIn.panoramic) : (camera.kind == CAMERAKIND::CUSTOM || camera.kind == CAMERAKIND::PANORAMIC))
		shiftY = -film.offsetY * framing.frameHeight / (framing.height > 0 ? maxon::Float64(framing.height) : 1.0);

	// Cinema 4D gives the film offset as a fraction of the width (X) and height (Y) of the
	// camera's picture, with positive Y moving the picture up. Blender's shift is a fraction
	// of the image width for both axes and moves the camera's view instead, hence the signs. With
	// pixels wider than high an image width spans that many times more of the view than as many
	// pixels of height do (measured: an offset Y of 0.2 moves the picture by 0.2 of its height at
	// any pixel aspect).
	json.Float("shift_x", shiftX);
	json.Float("shift_y", shiftY);

	if (unclipped)
	{
		// Seen from the moved camera: from the camera's own plane, UNCLIPPED_DEPTH behind it, to
		// the far clipping or as far again beyond it. The start is kept within Eevee's range of the end, as ClipRange's
		// (it cuts a few centimetres off 10 km behind the camera).
		const maxon::Float64 clipEnd = UNCLIPPED_DEPTH + (camera.farEnabled ? coords.Length(camera.farClip) : UNCLIPPED_DEPTH);
		json.Float("clip_start", maxon::Max(DEFAULT_CLIP_START, clipEnd / MAX_CLIP_RANGE));
		json.Float("clip_end", clipEnd);
	}
	else
	{
		maxon::Float64 clipStart = 0.0;
		maxon::Float64 clipEnd = 0.0;
		ClipRange(coords, camera, clipStart, clipEnd);
		json.Float("clip_start", clipStart);
		json.Float("clip_end", clipEnd);
	}
}

maxon::Result<void> ExportCamera(SceneWriter& writer, const Coords& coords, const CameraValues& camera,
	maxon::Bool depthOfField, maxon::Bool eevee, const CameraFraming& framing, const cinema::Matrix* motion, maxon::Bool eeveeEngine,
	const LensPasses& passes)
{
	iferr_scope;
	const maxon::Bool unclipped = camera.kind == CAMERAKIND::ORTHOGRAPHIC && !camera.clipsBehind;

	// The lens simulation (0.5.0): Cycles gets its shader; Eevee the camera of Blender's own that stands in for it, a panoramic
	// one only from the Blender on whose Eevee renders those and only without depth of field, which Eevee gives no panoramic
	// camera. What that leaves out, and what the shader does not do, is named.
	LENSTARGET lensTarget = eeveeEngine ? (eevee ? LENSTARGET::PERSPECTIVE : LENSTARGET::EEVEE) : LENSTARGET::SHADER;
	if (camera.kind == CAMERAKIND::LENS_SIMULATION)
	{
		if (lensTarget == LENSTARGET::SHADER && !HasLensShader(camera.simulation))
			lensTarget = LENSTARGET::STAND_IN;
		WarnLensSimulation(writer, camera.name, camera.simulation, GetLensFrame(coords, camera, framing), lensTarget, passes);
	}

	// The custom lens (0.5.0): Eevee renders it as the camera's perspective (measured); lines of its parameters that say nothing
	// readable. Where Cycles' device cannot run the script the bridge says so.
	if (camera.kind == CAMERAKIND::CUSTOM)
	{
		if (eeveeEngine)
		{
			writer.Warn(FormatString("Camera \"@\": the Cycles Camera tag's Custom (OSL) lens is Cycles only; Eevee renders it as the camera's perspective.",
				camera.name));
		}
		maxon::BaseArray<LensParameter> parameters;
		maxon::BaseArray<maxon::String> unread;
		ParseLensParameters(camera.custom.parameters, parameters, unread) iferr_return;
		for (const maxon::String& line : unread)
		{
			writer.Warn(FormatString("Camera \"@\": the line \"@\" of its custom lens's parameters is not \"name = value\" (a number, true or false, a \"text\", "
				"or numbers separated by commas); it is left out.", camera.name, line));
		}
	}

	if ((camera.notes & CAMERANOTE::SPHERICAL_CROPPED) != CAMERANOTE::NONE)
		writer.Warn(FormatString("Camera \"@\": the spherical camera's range without \"Fit Frame\" is not translated; the whole sphere is rendered.", camera.name));
	if ((camera.notes & CAMERANOTE::SPHERICAL_MAPPING) != CAMERANOTE::NONE)
		writer.Warn(FormatString("Camera \"@\": only the spherical camera's lat-long mapping is translated; it is rendered as lat-long.", camera.name));
	if ((camera.notes & CAMERANOTE::SPHERICAL_PARALLEL) != CAMERANOTE::NONE)
		writer.Warn(FormatString("Camera \"@\": the spherical camera works with the perspective projection only; it is rendered as a parallel view.", camera.name));
	if ((camera.notes & CAMERANOTE::PROJECTION) != CAMERANOTE::NONE)
	{
		writer.Warn(FormatString("Camera \"@\": its projection (a Redshift camera's Fisheye, Cylindrical or Stereo Spherical) is not translated; it is rendered as a "
			"perspective camera of its focal length. The Lens tab of a Cycles Camera tag has Blender's panoramas.", camera.name));
	}
	if (eevee && camera.kind == CAMERAKIND::PANORAMIC)
		writer.Warn(FormatString("Camera \"@\": Eevee has no panoramic camera; Eevee renders it as a perspective camera. Choose Cycles to render the panorama.", camera.name));
	// An Eevee that has one (Blender 5.3 and later) renders it sharp whatever its depth of field says (measured, 5.3.1).
	if (eeveeEngine && !eevee && camera.kind == CAMERAKIND::PANORAMIC && camera.HasDepthOfField(depthOfField))
		writer.Warn(FormatString("Camera \"@\": Eevee renders a panoramic camera without depth of field; the picture is sharp. Choose Cycles to render the blur.", camera.name));
	if (camera.HasDepthOfField(depthOfField))
	{
		if ((camera.notes & CAMERANOTE::BOKEH_IMAGE) != CAMERANOTE::NONE)
			writer.Warn(FormatString("Camera \"@\": Redshift's bokeh image is not translated; the bokeh is round.", camera.name));
		if ((camera.notes & CAMERANOTE::BOKEH_ABERRATION) != CAMERANOTE::NONE)
			writer.Warn(FormatString("Camera \"@\": Redshift's spherical aberration is approximated: Blender's bokeh is even, as wide on average as Redshift's, whose light gathers in the middle.", camera.name));
		if ((camera.notes & CAMERANOTE::BOKEH_AUTO_FOCUS) != CAMERANOTE::NONE)
			writer.Warn(FormatString("Camera \"@\": Redshift's Auto Focus Distance is not translated; the camera's Focus Distance is used.", camera.name));
		if ((camera.notes & CAMERANOTE::BOKEH_BLADES) != CAMERANOTE::NONE)
			writer.Warn(FormatString("Camera \"@\": Blender's aperture has at most 16 blades; the bokeh is round.", camera.name));
		if ((camera.notes & CAMERANOTE::BOKEH_POWER) != CAMERANOTE::NONE)
			writer.Warn(FormatString("Camera \"@\": the Power of Redshift's bokeh is approximated: Blender's bokeh is even, as wide on average as Redshift's.", camera.name));
		if ((camera.notes & CAMERANOTE::OCTANE_ROUNDNESS) != CAMERANOTE::NONE)
			writer.Warn(FormatString("Camera \"@\": the Octane Camera tag's bokeh roundedness between 0 and 1 is approximated: Blender's aperture is a polygon "
				"(roundedness below 0.5) or round.", camera.name));
		if ((camera.notes & CAMERANOTE::OCTANE_EDGE) != CAMERANOTE::NONE)
			writer.Warn(FormatString("Camera \"@\": the Octane Camera tag's aperture edge is not translated; Blender's bokeh is even.", camera.name));
		if ((camera.notes & CAMERANOTE::OCTANE_SIDES) != CAMERANOTE::NONE)
			writer.Warn(FormatString("Camera \"@\": Blender's aperture has 3 to 16 blades; the Octane Camera tag's bokeh of another side count is round.", camera.name));
	}

	JsonWriter& json = writer.BeginItem("camera", "camera"_s);
	WriteCameraFields(json, coords, camera, framing, motion, lensTarget);

	if (camera.HasDepthOfField(depthOfField))
	{
		json.BeginObject("dof");
		// Measured from Blender's camera, which stands back where nothing is clipped.
		json.Float("focus_distance", coords.Length(camera.focusDistance) + (unclipped ? UNCLIPPED_DEPTH : 0.0));
		// (A lens design opens no wider than it was made: so that the camera which stands in for it does not either.)
		json.Float("fstop", camera.kind == CAMERAKIND::LENS_SIMULATION ? GetLensFStop(camera.simulation, camera.fStop) : camera.fStop);
		if (camera.dof == CAMERADOF::ON)
		{
			// Blender's aperture is round with fewer than three blades.
			json.Int("blades", camera.blades >= 3 ? camera.blades : 0);
			json.Float("rotation", camera.bladeRotation);
			json.Float("ratio", camera.ratio);
		}
		json.EndObject();
	}
	json.Bool("active", true);
	writer.EndItem();
	return maxon::OK;
}

// How far behind its plane the ray of a parallel view starts when the view sees behind it
// (CameraRay), in document units: further than any scene the views draw.
static const maxon::Float64 RAY_START_BEHIND = 1.0e6;

maxon::Bool CameraRay(const CameraValues& camera, const CameraFraming& framing, maxon::Float64 x, maxon::Float64 y, cinema::Vector& origin,
	cinema::Vector& direction)
{
	// (A custom lens's rays are its script's: not worked out here either.)
	if (camera.kind == CAMERAKIND::PANORAMIC || camera.kind == CAMERAKIND::CUSTOM || framing.frameWidth <= 0.0 || framing.frameHeight <= 0.0)
		return false;
	const CameraFilm film = CameraFilm::Of(camera, framing);
	const cinema::Vector right = camera.mg.sqmat.v1.GetNormalized();
	const cinema::Vector up = camera.mg.sqmat.v2.GetNormalized();
	const cinema::Vector forward = camera.mg.sqmat.v3.GetNormalized();
	// Image pixels from the picture's centre, right and up, with the film offset (ExportCamera: Blender's
	// shift moves the view right by offset X and down by offset Y, in picture widths and heights).
	const maxon::Float64 across = x - framing.width * 0.5 + film.offsetX * framing.frameWidth;
	const maxon::Float64 upward = framing.height * 0.5 - y - film.offsetY * framing.frameHeight;
	if (camera.kind == CAMERAKIND::ORTHOGRAPHIC)
	{
		const maxon::Float64 units = film.parallelWidth / framing.frameWidth;
		origin = camera.mg.off + right * (across * units) + up * (upward * units);
		// An oblique view's rays run slanted (ViewMatrix).
		direction = (forward - camera.obliqueX * right + camera.obliqueY * up).GetNormalized();
		if (!camera.clipsBehind)
			origin -= direction * RAY_START_BEHIND;
		return true;
	}
	if (camera.focalLength <= 0.0)
		return false;
	// The film's sensor spans the camera's picture across (Blender's sensor fit is horizontal).
	const maxon::Float64 slope = film.sensorWidth / (camera.focalLength * framing.frameWidth);
	origin = camera.mg.off;
	direction = (forward + right * (across * slope) + up * (upward * slope)).GetNormalized();
	return true;
}

maxon::Float64 UnitsPerPixel(const CameraValues& camera, const CameraFraming& framing, maxon::Float64 depth)
{
	if (framing.frameWidth <= 0.0)
		return 0.0;
	const CameraFilm film = CameraFilm::Of(camera, framing);
	if (camera.kind == CAMERAKIND::ORTHOGRAPHIC)
		return film.parallelWidth / framing.frameWidth;
	if (camera.kind == CAMERAKIND::PANORAMIC)
	{
		const PanoramaValues& panorama = camera.panorama;
		maxon::Float64 angle = maxon::PI05;
		if (panorama.type == CYCLESCAMERA_PANORAMA_EQUIRECTANGULAR)
			angle = panorama.longitudeMax - panorama.longitudeMin;
		else if (panorama.type == CYCLESCAMERA_PANORAMA_FISHEYE_EQUIDISTANT || panorama.type == CYCLESCAMERA_PANORAMA_FISHEYE_EQUISOLID ||
			panorama.type == CYCLESCAMERA_PANORAMA_FISHEYE_LENS_POLYNOMIAL)
			angle = panorama.fisheyeFov;
		else if (panorama.type == CYCLESCAMERA_PANORAMA_CENTRAL_CYLINDRICAL)
			angle = panorama.cylinderUMax - panorama.cylinderUMin;
		return depth * maxon::Abs(angle) / framing.frameWidth;
	}
	return camera.focalLength > 0.0 ? depth * film.sensorWidth / (camera.focalLength * framing.frameWidth) : 0.0;
}

maxon::Bool WriteFreeView(JsonWriter& request, const Coords& coords, const CameraValues& camera,
	maxon::Bool depthOfField, const CameraFraming& framing)
{
	const maxon::Int32 width = framing.width;
	const maxon::Int32 height = framing.height;
	if (camera.kind != CAMERAKIND::PERSPECTIVE || camera.HasDepthOfField(depthOfField))
		return false;
	const CameraFilm film = CameraFilm::Of(camera, framing);
	if (film.offsetX != 0.0 || film.offsetY != 0.0)
		return false;

	// The bridge turns lens and sensor into the viewport's focal length (free_view_lens in
	// bridge/c4d_bridge/viewport); the same formula here tells whether Blender will accept it.
	const maxon::Float64 sensorWidth = film.sensorWidth * SensorScale(framing);
	if (sensorWidth <= 0.0 || width < 1 || height < 1)
		return false;
	const maxon::Float64 fit = width >= height ? 1.0 : maxon::Float64(width) / maxon::Float64(height);
	const maxon::Float64 viewportLens = 2.0 * camera.focalLength * 36.0 / sensorWidth * fit;
	if (viewportLens < 1.0 || viewportLens > 250.0)
		return false;

	maxon::Float64 matrix[16];
	coords.AimedMatrix(camera.mg, matrix);

	request.BeginObject();
	request.String("op", "view_camera"_s);
	request.Floats("matrix", matrix, 16);
	request.Float("lens", camera.focalLength);
	request.Float("sensor_width", sensorWidth);
	request.Int("width", width);
	request.Int("height", height);
	maxon::Float64 clipStart = 0.0;
	maxon::Float64 clipEnd = 0.0;
	ClipRange(coords, camera, clipStart, clipEnd);
	request.Float("clip_start", clipStart);
	request.Float("clip_end", clipEnd);
	return true;
}

} // namespace cyclesrender
