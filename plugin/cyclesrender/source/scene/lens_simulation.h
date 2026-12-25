// SPDX-License-Identifier: Apache-2.0
// The Cycles Camera tag's lens type "Lens Simulation" (0.5.0), for the exporter: the look of old lenses, which Cycles renders
// through a camera shader of the plugin's own (res/lenses: a thin lens with every fault as a setting, and real lens designs as
// fitted polynomials). This unit knows the tag's settings of it and what each is to the shaders, reads them, writes the
// `custom` of a `camera` item with the shader's text and its parameters (protocol.md), works out the camera of Blender's own
// that stands in where the shader cannot run, and says what the user is to be told.
//
// What the tag's Lens tab shows of it is tags/lens_tab.h. The measurements behind every rule here are in
// docs/reference/blender.md, "Lens simulation"; the reasons in docs/architecture.md, decision 77.

#ifndef CYCLESRENDER_LENS_SIMULATION_H__
#define CYCLESRENDER_LENS_SIMULATION_H__

#include "c4d.h"

#include "../session/json_writer.h"

namespace cyclesrender
{

class SceneWriter;

/// How many settings the model "Adjustable" has (GetLensSettings).
static constexpr maxon::Int LENS_SETTING_COUNT = 24;

/// What a setting of the model "Adjustable" is to the rest of the lens (LensSetting::flags).
namespace LENSFLAG
{
	static const maxon::UInt32 NEEDS_APERTURE = 1;	///< does nothing while the camera has no depth of field
	static const maxon::UInt32 DISTORTION = 2;			///< the camera that stands in for the shader shows it
	static const maxon::UInt32 VIGNETTE = 4;				///< darkens rays or stops them: opaque black on a transparent film
	static const maxon::UInt32 OF_SPLIT = 8;				///< a setting of the split diopter: counts while that is on
	static const maxon::UInt32 NO_PRESET = 16;			///< how the lens is rendered, not what it is: a preset leaves it alone
}

//----------------------------------------------------------------------------------------
/// One setting of the model "Adjustable": a slider, switch or menu of the tag, and the parameter of res/lenses/thin_lens.osl
/// it fills. The tag stores a value as the shader takes it (a share as 0 to 1, an angle in radians); only a length is in
/// document units where the shader takes metres.
//----------------------------------------------------------------------------------------
struct LensSetting
{
	maxon::Int32 id;								///< the tag's parameter (res/description/tcyclescamera.h)
	const maxon::Char* parameter;		///< the shader's
	maxon::Float64 value;						///< its default, at which it does nothing
	maxon::Char kind;								///< 'f' a number, 'b' a switch, 'e' a menu (a whole number), 'm' a length in document units
	maxon::UInt32 flags;						///< LENSFLAG
	const maxon::Char* name;				///< what the console calls it; nullptr: it only shapes another setting
};

/// The settings of the model "Adjustable", in the order LensSimulation::settings keeps their values.
maxon::Block<const LensSetting> GetLensSettings();

//----------------------------------------------------------------------------------------
/// A lens simulation as the tag has it.
//----------------------------------------------------------------------------------------
struct LensSimulation
{
	maxon::Int32 model = 0;																///< CYCLESCAMERA_LENSSIM_MODEL_ADJUSTABLE or _DESIGN
	maxon::Float64 settings[LENS_SETTING_COUNT] = { };		///< the model "Adjustable": as the tag stores them, GetLensSettings()'s order
	maxon::Int32 design = 0;															///< the model "Lens Design": the design's number in the generated table
	maxon::Float64 designVignetting = 1.0;								///< 0 to 1
	maxon::Float64 designChromatic = 1.0;									///< 0 to 2
	maxon::Bool designExactFringes = false;

	/// Reads the tag's container @p data; a setting it lacks (a tag saved before) has its default.
	static LensSimulation Read(const cinema::BaseContainer& data);
};

/// The lens designs the model "Lens Design" offers, for the tag's menu: how many, and of each the number the tag stores and
/// the label the menu shows. The first is the one a new tag has.
maxon::Int GetLensDesignCount();
maxon::Int32 GetLensDesignNumber(maxon::Int index);
maxon::String GetLensDesignLabel(maxon::Int index);

//----------------------------------------------------------------------------------------
/// What a lens simulation gets from the camera and the Depth of Field tab, and where the camera's picture lies on Blender's
/// sensor: worked out by the camera's exporter (scene/camera_export.cpp).
//----------------------------------------------------------------------------------------
struct LensFrame
{
	maxon::Float64 focalLength = 50.0;		///< millimetres
	maxon::Float64 pictureWidth = 36.0;		///< the camera's picture on the sensor, millimetres
	maxon::Float64 pictureHeight = 24.0;
	maxon::Float64 imageWidth = 36.0;			///< the whole image on the sensor: larger than the picture where a live view shows more
	maxon::Float64 imageHeight = 24.0;
	maxon::Float64 shiftX = 0.0;					///< the lens shift, in image widths (to the right) and image heights (upwards)
	maxon::Float64 shiftY = 0.0;
	maxon::Bool depthOfField = false;			///< the camera has an aperture; false: a pinhole
	maxon::Float64 fStop = 2.8;
	maxon::Float64 focusDistance = 0.0;		///< metres, as the camera item's depth of field has it; nothing without depth of field
	maxon::Int32 blades = 0;							///< 0: round
	maxon::Float64 bladeRotation = 0.0;		///< radians
	maxon::Float64 ratio = 1.0;						///< Blender's aperture ratio
	maxon::Float64 metresPerUnit = 0.01;	///< of the document's lengths
};

/// How a lens simulation reaches Blender.
enum class LENSTARGET
{
	SHADER,				///< Cycles: Blender's custom camera of the shader, with the camera that stands in where the device runs no OSL
	STAND_IN,			///< Cycles where the shader's file is gone: the stand-in camera itself
	EEVEE,				///< an Eevee that renders panoramic cameras (Blender 5.3 and later): the stand-in camera itself, a panoramic one
								///< only without depth of field (Eevee does not blur a panoramic camera: docs/reference/blender.md, "Lens simulation")
	PERSPECTIVE		///< an Eevee that renders none, and Line Art's own camera: a perspective camera
} MAXON_ENUM_LIST(LENSTARGET);

//----------------------------------------------------------------------------------------
/// The camera of Blender's own that stands in for the shader: a perspective camera with the tab's depth of field, or, where
/// the lens distorts and a panoramic camera is possible, Blender's Fisheye Lens Polynomial camera fitted to the distortion.
/// For a lens design its focal length is the longer one of the design's narrower view when it is focused near.
//----------------------------------------------------------------------------------------
struct LensStandIn
{
	maxon::Bool panoramic = false;																	///< the Fisheye Lens Polynomial camera
	maxon::Float64 focalLength = 50.0;															///< its `lens`, millimetres: the camera's, or longer for a design focused near
	maxon::Float64 polynomial[5] = { 0.0, 0.0, 0.0, 0.0, 0.0 };		///< its k0 to k4
	maxon::String shown;																						///< what it is, as the rest of a sentence: "Blender's own camera stands in, ..."
	maxon::String leftOut;																					///< what of the lens it does not show, for the console; empty: nothing

	/// @param[in] target  Where the lens goes: it says whether a panoramic camera can be used (LENSTARGET).
	static LensStandIn Of(const LensSimulation& lens, const LensFrame& frame, LENSTARGET target);
};

//----------------------------------------------------------------------------------------
/// Blender's Fisheye Lens Polynomial for a perspective lens that distorts: the five numbers @p k of the angle
/// k0 + k1 r + k2 r^2 + k3 r^3 + k4 r^4 (r millimetres from the sensor's middle), fitted by least squares to
/// -atan(r / focal (1 + barrel (r / corner)^2 + corners (r / corner)^4 + edge (r / corner)^6)) for r from 0 to @p reach
/// (@p edge: a lens design's third number; 0 for the sliders of "Adjustable", which are two).
/// Measured against the shader's distortion: docs/reference/blender.md, "Lens simulation".
//----------------------------------------------------------------------------------------
void FitFisheyePolynomial(maxon::Float64 focal, maxon::Float64 corner, maxon::Float64 barrel, maxon::Float64 corners, maxon::Float64 edge, maxon::Float64 reach,
	maxon::Float64* k);

/// Whether the shader of @p lens is there to be sent: its file in the plugin's res/lenses. Without it the stand-in is sent.
maxon::Bool HasLensShader(const LensSimulation& lens);

//----------------------------------------------------------------------------------------
/// Writes the `custom` object of a `camera` item for the shader of @p lens into the open item @p json: the script's text, the
/// parameters' values, what the bridge is to call the lens, and @p standIn as its `fallback`.
/// @param[in] perspectiveShiftY  The item's `shift_y` as a perspective camera counts it (in image widths), which a
///                               perspective stand-in gets: the item itself carries a custom camera's.
//----------------------------------------------------------------------------------------
void WriteLensShader(JsonWriter& json, const maxon::String& camera, const LensSimulation& lens, const LensFrame& frame, const LensStandIn& standIn,
	maxon::Float64 perspectiveShiftY);

/// The `panorama` object of a stand-in camera that is panoramic, into the open item or object @p json.
void WriteLensPanorama(JsonWriter& json, const LensStandIn& standIn);

/// What the render asks for that a camera shader answers otherwise than Blender's own camera (docs/reference/blender.md).
struct LensPasses
{
	maxon::Bool depth = false;				///< the Depth pass is rendered
	maxon::Bool vector = false;				///< the Vector pass
	maxon::Bool transparent = false;	///< the film is transparent
};

//----------------------------------------------------------------------------------------
/// Tells the user what a lens simulation does not do in this render, each line once (SceneWriter::Warn): that another camera
/// stands in in Eevee and what it leaves out, that the lens is a pinhole without depth of field, what a design's limits cut
/// off, and what the passes and a transparent film hold with a camera shader.
/// @param[in] camera  The camera's name.
/// @param[in] target  As the item was written: SHADER only where the shader is there (HasLensShader).
//----------------------------------------------------------------------------------------
void WarnLensSimulation(SceneWriter& writer, const maxon::String& camera, const LensSimulation& lens, const LensFrame& frame, LENSTARGET target,
	const LensPasses& passes);

/// The f-stop the camera item of a simulated lens carries: @p fStop, or a lens design's largest aperture where that is the
/// narrower one. The shader opens no wider than the design anyway; the camera that stands in for it would.
maxon::Float64 GetLensFStop(const LensSimulation& lens, maxon::Float64 fStop);

/// Frees the shaders' texts kept in memory. Called from PluginEnd().
void FreeLensShaders();

} // namespace cyclesrender

#endif // CYCLESRENDER_LENS_SIMULATION_H__
