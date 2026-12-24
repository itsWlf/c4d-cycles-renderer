// SPDX-License-Identifier: Apache-2.0
// Writes the camera a frame is rendered through as a `camera` item.

#ifndef CYCLESRENDER_CAMERA_EXPORT_H__
#define CYCLESRENDER_CAMERA_EXPORT_H__

#include "c4d.h"

#include "coords.h"
#include "lens_simulation.h"
#include "scene_writer.h"

namespace cyclesrender
{

/// The camera Cinema 4D would render through: the scene camera of the render view, or that
/// view's editor camera when no camera object is active. Null only for a document without views.
cinema::BaseObject* FindRenderCamera(cinema::BaseDocument* doc);

/// What kind of lens Blender gets.
enum class CAMERAKIND
{
	PERSPECTIVE,
	ORTHOGRAPHIC,
	PANORAMIC,
	CUSTOM,				///< (0.5.0) Blender's custom camera of an OSL script (CustomLens); Cycles only
	/// (0.5.0) The tag's lens simulation (LensSimulation, scene/lens_simulation.h): a perspective lens with the faults of old
	/// lenses. Cycles renders it as a custom camera of the plugin's own script; where it cannot, a camera of Blender's own
	/// stands in. The camera's focal length, sensor, shift and depth of field count as for a perspective camera.
	LENS_SIMULATION
} MAXON_ENUM_LIST(CAMERAKIND);

/// The custom lens of a Cycles Camera tag (0.5.0; CYCLESCAMERA_LENS_TYPE_CUSTOM): an OSL camera shader, from a file or typed into
/// the tag, and the values its parameters get. Blender compiles the script (Cycles' own compiler) and renders it with Cycles on the
/// CPU or with OptiX; on another GPU device and in Eevee it cannot (said in the console: scene/camera_export.cpp and the bridge).
struct CustomLens
{
	maxon::Bool fromFile = false;   ///< the script is the file; else the code
	maxon::String file;             ///< an .osl or .oso file, as the tag holds it (resolved against the document's folder when sent)
	maxon::String code;             ///< the script typed into the tag
	maxon::String parameters;       ///< "name = value" lines, as the tag holds them
};

/// Where depth of field comes from. A camera with a Cycles Camera tag is governed by the tag's
/// checkbox "Depth of Field", as Blender's camera is by its own; since 0.3.0
/// Redshift's own depth of field of the camera (its Bokeh, or the RS Camera tag's) counts too, and since 0.4.0
/// the Octane Camera tag's thin lens, unless the Cycles Camera tag's box is checked (scene/redshift_camera.h,
/// ReadRedshiftDepthOfField; scene/octane_camera.h, ReadOctaneDepthOfField).
enum class CAMERADOF
{
	RENDER_SETTINGS,	///< no tag, no Redshift bokeh, no Octane thin lens: the camera's own focus distance and f-stop, when the render setting asks for it
	ON,								///< the tag's box checked (the tag's values), or Redshift's bokeh or Octane's thin lens (their values): on, whatever the render setting says
	OFF								///< the tag's box unchecked and neither of the others: sharp, whatever the camera and the render setting say
} MAXON_ENUM_LIST(CAMERADOF);

/// Things about a camera the exporter can only approximate; each becomes a warning.
enum class CAMERANOTE
{
	NONE = 0,
	SPHERICAL_CROPPED = 1 << 1,		///< a spherical camera's range without "Fit Frame": rendered over the full range
	SPHERICAL_MAPPING = 1 << 2,		///< a spherical camera's cubic or dome mapping: rendered as lat-long
	SPHERICAL_PARALLEL = 1 << 3,	///< a spherical camera with a parallel projection: rendered as a parallel view
	// Redshift's depth of field (0.3.0; scene/redshift_camera.h):
	BOKEH_IMAGE = 1 << 4,					///< Redshift's diaphragm "Image" (or the RS Camera tag's bokeh image): rendered round
	BOKEH_ABERRATION = 1 << 5,		///< Redshift's spherical aberration: a uniform bokeh as wide in the mean
	BOKEH_AUTO_FOCUS = 1 << 6,		///< Redshift's Auto Focus Distance: the distance the camera holds
	BOKEH_BLADES = 1 << 7,				///< more blades than Blender's 16: rendered round
	BOKEH_POWER = 1 << 8,					///< the RS Camera tag's or RS Post-Effects' bokeh "Power": as the aberration
	// Octane's thin lens (0.4.0; scene/octane_camera.h):
	OCTANE_ROUNDNESS = 1 << 9,		///< a bokeh roundedness between 0 and 1: rendered as the polygon (below 0.5) or round
	OCTANE_EDGE = 1 << 10,				///< an aperture edge other than 1: the bokeh is even
	OCTANE_SIDES = 1 << 11,				///< more bokeh sides than Blender's 16 blades (or fewer than 3) with a roundedness below 0.5: round
	PROJECTION = 1 << 12					///< a Redshift camera's Fisheye, Cylindrical or Stereo Spherical projection: rendered as a perspective view
} MAXON_ENUM_FLAGS(CAMERANOTE);

/// Blender's panorama settings (Lens panel), angles in radians. Defaults are Blender's.
struct PanoramaValues
{
	maxon::Int32 type = 4;	///< CYCLESCAMERA_PANORAMA_... of res/description/tcyclescamera.h
	maxon::Float64 fisheyeFov = 3.14159265358979323846;
	maxon::Float64 fisheyeLens = 10.5;
	maxon::Float64 latitudeMin = -1.57079632679489661923;
	maxon::Float64 latitudeMax = 1.57079632679489661923;
	maxon::Float64 longitudeMin = -3.14159265358979323846;
	maxon::Float64 longitudeMax = 3.14159265358979323846;
	maxon::Float64 polynomial[5] = { 0.0, 0.0, 0.0, 0.0, 0.0 };
	maxon::Float64 cylinderUMin = -3.14159265358979323846;
	maxon::Float64 cylinderUMax = 3.14159265358979323846;
	maxon::Float64 cylinderVMin = -1.0;
	maxon::Float64 cylinderVMax = 1.0;
	maxon::Float64 cylinderRadius = 1.0;
};

/// The side of the picture a sensor's size spans: CYCLESCAMERA_LENS_SENSOR_FIT's numbers, Blender's Sensor Fit.
enum class SENSORFIT
{
	AUTO = 0,					///< the longer side, by the sensor's width
	HORIZONTAL = 1,		///< as Cinema 4D's cameras
	VERTICAL = 2			///< by the sensor's height
} MAXON_ENUM_LIST(SENSORFIT);

//----------------------------------------------------------------------------------------
/// What the exporter reads from a camera object and its Cycles Camera tag. Kept apart from the
/// object so that the IPR can go on rendering through a camera as it was (its camera lock).
//----------------------------------------------------------------------------------------
struct CameraValues
{
	maxon::String name;
	/// Where the view is and how it is turned. For Cinema 4D's fixed views (Left to Bottom, the
	/// axonometric ones) the camera's own rotation does not count: these are the view's axes.
	cinema::Matrix mg;
	CAMERAKIND kind = CAMERAKIND::PERSPECTIVE;
	maxon::Float64 focalLength = 36.0;	///< millimetres
	maxon::Float64 sensorWidth = 36.0;	///< millimetres; across the camera's picture unless sensorFit says otherwise (CameraFilm)
	maxon::Float64 parallelWidth = 1024.0;	///< width of an orthographic view, document units (the side sensorFit names)
	/// The tag's Override (0.5.0): Blender's Sensor Fit, its sensor height, and its shift in place of the film offset.
	SENSORFIT sensorFit = SENSORFIT::HORIZONTAL;
	maxon::Float64 sensorHeight = 24.0;	///< millimetres; counts with VERTICAL only
	maxon::Bool blenderShift = false;		///< shiftX and shiftY count, not filmOffsetX and filmOffsetY
	maxon::Float64 shiftX = 0.0;
	maxon::Float64 shiftY = 0.0;
	/// Slant of an oblique parallel projection: a point at depth z is drawn shifted by
	/// (x, y) * z across the picture. Zero for every other view.
	maxon::Float64 obliqueX = 0.0;
	maxon::Float64 obliqueY = 0.0;
	maxon::Float64 filmOffsetX = 0.0;	///< Cinema 4D's Film Offset: fractions of the picture's width (X) and height (Y)
	maxon::Float64 filmOffsetY = 0.0;
	/// False where Cinema 4D clips nothing at all, also behind the camera: its fixed views, and a
	/// parallel camera without near clipping.
	maxon::Bool clipsBehind = true;
	maxon::Bool nearEnabled = false;
	maxon::Bool farEnabled = false;
	maxon::Float64 nearClip = 0.0;			///< document units
	maxon::Float64 farClip = 0.0;
	CAMERADOF dof = CAMERADOF::RENDER_SETTINGS;
	maxon::Float64 focusDistance = 2000.0;	///< document units, along the view axis
	maxon::Float64 fStop = 8.0;
	maxon::Int32 blades = 0;	///< aperture blades; fewer than 3: a round aperture
	maxon::Float64 bladeRotation = 0.0;	///< radians
	maxon::Float64 ratio = 1.0;	///< Blender's aperture ratio (an anamorphic bokeh); 1: round
	/// Octane's auto focus (0.4.0): the focus is the distance to the first surface the camera sees at the picture's middle,
	/// worked out where the scene's meshes are known (SceneExporter::FocusAutomatically); focusDistance is the tag's focal depth
	/// until then, which counts where nothing is hit (as in Octane, measured).
	maxon::Bool autoFocus = false;
	PanoramaValues panorama;
	CustomLens custom;							///< CAMERAKIND::CUSTOM's script
	LensSimulation simulation;			///< CAMERAKIND::LENS_SIMULATION's settings
	CAMERANOTE notes = CAMERANOTE::NONE;

	/// Reads the camera, its projection, Redshift's and Octane's depth of field of it, with @p cycles4d Cycles 4D's cyCamera tag's
	/// (0.4.0: scene/cycles4d_tags.h; the Render Settings' "Camera and Object Tags"), and its Cycles Camera tag (tags/camera_tag.h).
	/// @param[in] withOverride  False: as if the tag's "Override" were off (for its button "Take from Camera").
	static CameraValues Read(const cinema::BaseObject* camera, maxon::Bool cycles4d = true, maxon::Bool withOverride = true);

	/// Whether the frame gets depth of field.
	/// @param[in] renderSetting  The render setting "Depth of Field" (it counts unless the tag decides).
	maxon::Bool HasDepthOfField(maxon::Bool renderSetting) const;
};

//----------------------------------------------------------------------------------------
/// Where the camera's picture lies in the rendered image. Normally it is the whole image.
/// The IPR can render an image of another shape (its window's): the camera's picture then
/// is the largest centred rectangle of the camera's aspect, and the image shows more of
/// the scene to the sides or above and below it, as Cinema 4D's views do.
//----------------------------------------------------------------------------------------
struct CameraFraming
{
	maxon::Int32 width = 0;						///< the rendered image, in pixels
	maxon::Int32 height = 0;
	maxon::Float64 frameWidth = 0.0;	///< the camera's picture inside it, in pixels
	maxon::Float64 frameHeight = 0.0;
	/// Width of an image pixel over its height (Cinema 4D's Pixel Aspect; Blender's pixel aspect X
	/// over Y, which the `render` request carries). The IPR renders square pixels and gives the
	/// picture the shape the pixel aspect gives it instead (CameraFraming::Fit).
	maxon::Float64 pixelAspect = 1.0;

	/// The camera's picture fills the image.
	static CameraFraming Full(maxon::Int32 width, maxon::Int32 height, maxon::Float64 pixelAspect = 1.0);
	/// The camera's picture has the aspect @p frameAspect (width / height) and is fitted into the image.
	static CameraFraming Fit(maxon::Int32 width, maxon::Int32 height, maxon::Float64 frameAspect);
};

//----------------------------------------------------------------------------------------
/// A camera's film as it lies over its picture (0.5.0): Sensor Fit and Blender's shift worked out for the picture's shape. The
/// bridge's camera always has a sensor fitted across, so this is what is sent, measured the same picture as Blender's own Sensor
/// Fit to the bit (docs/reference/blender.md, "Cameras").
//----------------------------------------------------------------------------------------
struct CameraFilm
{
	maxon::Float64 sensorWidth = 0.0;		///< millimetres across the camera's picture
	maxon::Float64 parallelWidth = 0.0;	///< document units across it
	maxon::Float64 offsetX = 0.0;				///< Cinema 4D's Film Offset: fractions of the picture's width and height
	maxon::Float64 offsetY = 0.0;

	static CameraFilm Of(const CameraValues& camera, const CameraFraming& framing);
};

//----------------------------------------------------------------------------------------
/// What a camera supplies to the tag's lens, as the settings under the tag's "Override" (0.5.0): for "Take from Camera".
/// Sensor Fit Horizontal, the height the one the picture's shape gives (@p camera's document's render settings), so that
/// ticking Override afterwards renders the same picture. Clipping and shift as they are sent; the clipping of a parallel camera
/// that clips nothing starts at 0, which says so.
//----------------------------------------------------------------------------------------
struct CameraLens
{
	maxon::Float64 focalLength = 50.0;	///< millimetres
	maxon::Float64 sensorWidth = 36.0;
	maxon::Float64 sensorHeight = 24.0;
	maxon::Float64 shiftX = 0.0;				///< Blender's
	maxon::Float64 shiftY = 0.0;
	maxon::Float64 clipStart = 0.0;			///< document units
	maxon::Float64 clipEnd = 0.0;
	maxon::Float64 parallelWidth = 0.0;	///< document units: the width of a parallel view

	static CameraLens Of(const cinema::BaseObject* camera);
};

/// The first Blender whose Eevee renders panoramic cameras, as BlenderVersionCode(). Measured: Eevee
/// of 5.3.0 renders all seven panorama types as Cycles does (a world coloured by direction, mean
/// difference at most 0.006), Eevee of 5.2.3 renders every one as a perspective camera.
static constexpr maxon::Int32 EEVEE_PANORAMA_VERSION = 503;

//----------------------------------------------------------------------------------------
/// Exports @p camera as the active camera.
/// @param[in] depthOfField  The render setting "Depth of Field": send the camera's own focus
///                          distance and f-stop (a Cycles Camera tag may decide otherwise).
/// @param[in] eevee         The frame is rendered by an Eevee that has no panoramic camera (before
///                          EEVEE_PANORAMA_VERSION): a panoramic camera is named in a warning.
/// @param[in] framing       Image size and where the camera's picture lies in it.
/// @param[in] motion        For motion blur: two matrices, the camera's view matrix (CameraValues::mg)
///                          when the shutter opens and when it closes; nullptr for a camera at rest.
/// @param[in] eeveeEngine   The frame is rendered by Eevee of any version (0.5.0): a custom lens (CAMERAKIND::CUSTOM), which Eevee
///                          renders as the camera's perspective (measured with 5.2.3), is named in a warning, and a lens
///                          simulation is sent as the camera of Blender's own that stands in for it (a panoramic one only
///                          where @p eevee is false).
/// @param[in] passes        What of the render a lens simulation's camera answers otherwise than Blender's own: named in warnings.
//----------------------------------------------------------------------------------------
maxon::Result<void> ExportCamera(SceneWriter& writer, const Coords& coords, const CameraValues& camera,
	maxon::Bool depthOfField, maxon::Bool eevee, const CameraFraming& framing, const cinema::Matrix* motion = nullptr, maxon::Bool eeveeEngine = false,
	const LensPasses& passes = LensPasses());

//----------------------------------------------------------------------------------------
/// Writes the fields of a `camera` item that place and frame @p camera (its matrix, with @p motion its
/// `motion`, its lens, sensor, parallel width, panorama, shift and clipping) into the open object
/// @p json: ExportCamera's, and a `lines` item's own camera (lines_export.h).
/// @param[in] lensTarget  How a lens simulation (CAMERAKIND::LENS_SIMULATION) is written: as its shader, as the camera that
///                        stands in, or as a perspective camera (Line Art's own camera, which knows no other).
//----------------------------------------------------------------------------------------
void WriteCameraFields(JsonWriter& json, const Coords& coords, const CameraValues& camera, const CameraFraming& framing,
	const cinema::Matrix* motion = nullptr, LENSTARGET lensTarget = LENSTARGET::PERSPECTIVE);

/// What a lens simulation gets from @p camera, framed by @p framing (CameraValues::kind LENS_SIMULATION).
LensFrame GetLensFrame(const Coords& coords, const CameraValues& camera, const CameraFraming& framing);

//----------------------------------------------------------------------------------------
/// The way back from the picture to the scene, for navigating from the IPR's picture:
/// the ray that renders the point (@p x, @p y) of the image (pixels from its top left corner, the
/// image framed by @p framing), as ExportCamera and WriteFreeView frame it: the camera's sensor (or
/// parallel width) spans the camera's picture, which is centred in the image, and the film offset
/// shifts it. In document coordinates; @p direction is normalised. A parallel view that sees
/// behind its plane gets a ray that starts far behind it (CameraValues::clipsBehind false). False for a panoramic
/// camera, whose rays are not worked out here. A lens simulation's ray is its perspective lens's, without its faults.
//----------------------------------------------------------------------------------------
maxon::Bool CameraRay(const CameraValues& camera, const CameraFraming& framing, maxon::Float64 x, maxon::Float64 y, cinema::Vector& origin,
	cinema::Vector& direction);

/// Document units one image pixel spans across the picture, at @p depth (document units along the
/// view axis) for a perspective camera, at any depth for a parallel one. A panorama is taken as a
/// perspective view of its horizontal angle (an approximation, for panning it).
maxon::Float64 UnitsPerPixel(const CameraValues& camera, const CameraFraming& framing, maxon::Float64 depth);

//----------------------------------------------------------------------------------------
/// For the live viewport: writes a `view_camera` request that places Blender's own view
/// like @p camera, which is much cheaper to move than a camera object (protocol.md,
/// "Viewport"). Possible for a perspective camera without film offset and without depth of
/// field whose framing fits the viewport's lens range.
/// @return  False, with nothing written, when this camera needs a real camera object.
//----------------------------------------------------------------------------------------
maxon::Bool WriteFreeView(JsonWriter& request, const Coords& coords, const CameraValues& camera,
	maxon::Bool depthOfField, const CameraFraming& framing);

} // namespace cyclesrender

#endif // CYCLESRENDER_CAMERA_EXPORT_H__
