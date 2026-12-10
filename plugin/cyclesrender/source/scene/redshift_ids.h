// SPDX-License-Identifier: Apache-2.0
// Ids of Redshift's own types and parameters that the exporter reads and that the SDK's headers do not
// list, or not in every supported SDK, or under a name that says less: one home for them. They are
// Redshift's, not this plugin's: never change one. Each says where it was found. The Redshift ids every
// SDK lists are used from its headers (orslight.h, drsfile.h).

#ifndef CYCLESRENDER_REDSHIFT_IDS_H__
#define CYCLESRENDER_REDSHIFT_IDS_H__

#include "c4d.h"

namespace cyclesrender
{

/// Redshift's file type, the data type of a light's texture parameters (the dome light's map, a
/// light's colour texture). Such a parameter is read with both levels of its id typed: this type, then
/// REDSHIFT_FILE_PATH (drsfile.h) as a string. The SDKs from 2026 on list it as CUSTOMDATATYPE_RSFILE
/// (ge_prepass.h); found by reading the dome light's description.
static const maxon::Int32 REDSHIFT_FILE_TYPE = 1036765;

/// Redshift's renderer: its video post in a document's render data, which holds Redshift's own render
/// settings (the SDK's VPrsrenderer, c4d_videopostdata.h).
static const maxon::Int32 REDSHIFT_RENDERER = 1036219;
/// Its render setting "Image Units Scale", from Redshift 2026 on, 100 by default (Redshift's
/// res/description/vprsrenderer.h, in no SDK).
static const maxon::Int32 REDSHIFT_RENDERER_IMAGE_UNITS_SCALE = 1803;
/// Its render setting "Global Illumination" on (7005; Redshift's res/description/vprsrenderer.h, in no SDK): off in
/// RS_Parity_PyroSmoke and RS_Parity_PyroFire, on in a new document. A Sun & Sky lights diffuse surfaces only through it
/// (measured, 0.3.0, F13 W20).
static const maxon::Int32 REDSHIFT_RENDERER_GI_ENABLED = 7005;
/// Its "Displacement" switch among the global overrides (REDSHIFT_RENDERER_DISPLACEMENT_ENABLE, on by default; Redshift's
/// res/description/vprsrenderer.h, 2027): off, nothing is displaced, whatever a Redshift Object tag says (measured, 0.4.0 N3a).
static const maxon::Int32 REDSHIFT_RENDERER_DISPLACEMENT_ENABLE = 5510;
/// The same in the Redshift of Cinema 4D 2024, where one switch stands for tessellation and displacement
/// (REDSHIFT_RENDERER_TESSELLATION_DISPLACEMENT_ENABLE; deprecated later).
static const maxon::Int32 REDSHIFT_RENDERER_DISPLACEMENT_ENABLE_OLD = 5504;

/// Its colour settings (Redshift's res/description/vprsrenderer.h, in no SDK; read from the description of Redshift
/// 2027.0, 0.3.0, F13 W1): the OCIO configuration (a file name, "$OCIO" by default), Rendering Color Space, Display
/// and View (strings: "ACEScg", "sRGB", "ACES 1.0 SDR-video" by default), "Compensate for View Transform" (on), and,
/// hidden, the configuration Redshift resolved (Redshift's own in a Basic document, the document's in an OCIO one).
static const maxon::Int32 REDSHIFT_RENDERER_OCIO_CONFIG = 1501;
static const maxon::Int32 REDSHIFT_RENDERER_OCIO_RENDER_SPACE = 1502;
static const maxon::Int32 REDSHIFT_RENDERER_OCIO_DISPLAY = 1503;
static const maxon::Int32 REDSHIFT_RENDERER_OCIO_VIEW = 1504;
static const maxon::Int32 REDSHIFT_RENDERER_OCIO_COMPENSATE = 1505;
static const maxon::Int32 REDSHIFT_RENDERER_OCIO_CONFIG_RESOLVED = 1509;

/// Its render settings "Units": the Mode (REDSHIFT_RENDERER_INTEGRATION_UNIT_MODE: Disabled 0, Custom 1,
/// Project Settings 2, the default of a new document) and the Export Units of "Custom"
/// (REDSHIFT_RENDERER_INTEGRATION_EXPORT_SCALE, a UnitScaleData, 1 cm by default). Redshift's
/// res/description/vprsrenderer.h (2027), in no SDK.
static const maxon::Int32 REDSHIFT_RENDERER_UNIT_MODE = 25007;
static const maxon::Int32 REDSHIFT_RENDERER_UNIT_MODE_DISABLED = 0;
static const maxon::Int32 REDSHIFT_RENDERER_UNIT_MODE_CUSTOM = 1;
static const maxon::Int32 REDSHIFT_RENDERER_UNIT_MODE_PROJECT = 2;
static const maxon::Int32 REDSHIFT_RENDERER_EXPORT_SCALE = 25002;

/// Redshift's Object tag (the SDK's Trsobject, ge_prepass.h), its Object ID and the switch that makes
/// the Object ID count (Redshift's res/description/trsobject.h, the same in 2024 to 2027; in no SDK).
static const maxon::Int32 REDSHIFT_OBJECT_TAG = 1036222;
static const maxon::Int32 REDSHIFT_OBJECT_OBJECTID_ID = 1000;
static const maxon::Int32 REDSHIFT_OBJECT_OBJECTID_OVERRIDE = 1999;
/// The tag's displacement Mode (REDSHIFT_OBJECT_GEOMETRY_DISPLACEMENT_MODE: Off 0, Render Settings 1, On 2;
/// Redshift's res/description/trsobject.h, 2027).
static const maxon::Int32 REDSHIFT_OBJECT_DISPLACEMENT_MODE = 5014;
static const maxon::Int32 REDSHIFT_OBJECT_DISPLACEMENT_MODE_OFF = 0;
static const maxon::Int32 REDSHIFT_OBJECT_DISPLACEMENT_MODE_ON = 2;
/// The tag's other geometry settings that count for a displacement (0.4.0, N3a; the same file): the switch that makes the
/// tag's Geometry tab count at all (REDSHIFT_OBJECT_GEOMETRY_OVERRIDE), Tessellation (..._SUBDIVISIONENABLED), the
/// Displacement Scale (..._DISPLACEMENTSCALE), the Maximum Displacement in document units (..._MAXDISPLACEMENT) and its
/// "Auto" (..._DISPLACEMENT_AUTOMAXDISPLACEMENT_ENABLED).
static const maxon::Int32 REDSHIFT_OBJECT_GEOMETRY_OVERRIDE = 5999;
static const maxon::Int32 REDSHIFT_OBJECT_TESSELLATION = 5000;
static const maxon::Int32 REDSHIFT_OBJECT_DISPLACEMENT_SCALE = 5009;
static const maxon::Int32 REDSHIFT_OBJECT_DISPLACEMENT_MAX = 5008;
static const maxon::Int32 REDSHIFT_OBJECT_DISPLACEMENT_AUTO_MAX = 5018;
/// The Redshift that ships with Cinema 4D 2024 has no mode and no "Auto" on the tag: its switch "Displacement"
/// (REDSHIFT_OBJECT_GEOMETRY_DISPLACEMENTENABLED, deprecated later) says whether the object is displaced. Which Redshift a
/// tag is of is asked of the tag (a parameter it does not have reads as nothing), not of the Cinema 4D version.
static const maxon::Int32 REDSHIFT_OBJECT_DISPLACEMENT_ENABLED_OLD = 5007;
/// The tag's Curves group, which makes Redshift render a spline (an X-Particles trail's line) as curves: its Mode
/// (REDSHIFT_OBJECT_CURVE_MODE: None 0, Hair 1, the meshes Box 32, Cylinder 33, Capsule 34, Cone 35, Strip 36), Thickness
/// (a whole width in document units, 1 in a new tag) and Scale (a SplineData along the curve, 0 at its first point). Read
/// from c4dpy 2027 with Redshift 2027.0 (the module's REDSHIFT_OBJECT_CURVE_* constants; internal/x1/probe_trail.py).
static const maxon::Int32 REDSHIFT_OBJECT_CURVE_MODE = 9000;
static const maxon::Int32 REDSHIFT_OBJECT_CURVE_MODE_NONE = 0;
static const maxon::Int32 REDSHIFT_OBJECT_CURVE_MODE_HAIR = 1;
static const maxon::Int32 REDSHIFT_OBJECT_CURVE_MODE_MESH_BOX = 32;
static const maxon::Int32 REDSHIFT_OBJECT_CURVE_MODE_MESH_CYLINDER = 33;
static const maxon::Int32 REDSHIFT_OBJECT_CURVE_MODE_MESH_CAPSULE = 34;
static const maxon::Int32 REDSHIFT_OBJECT_CURVE_MODE_MESH_CONE = 35;
static const maxon::Int32 REDSHIFT_OBJECT_CURVE_MODE_MESH_STRIP = 36;
static const maxon::Int32 REDSHIFT_OBJECT_CURVE_THICKNESS = 9001;
static const maxon::Int32 REDSHIFT_OBJECT_CURVE_SCALE = 9002;
/// The tag's Particles group (Redshift's res/description/trsobject.h and .res, 2027): its Mode (REDSHIFT_OBJECT_PARTICLE_MODE:
/// Disabled 0, a new tag's; Point Instances 1, Sphere Instances 2, Quad Instances 3, Custom Objects 4, Optimized Spheres 5)
/// and its "Scale Multiplier" of the particles' radius (1 in a new tag). Read for an X-Particles emitter (0.4.0, X2), whose
/// particles Redshift renders only through this tag; a particle group (Ofpgroup) renders whatever it says.
static const maxon::Int32 REDSHIFT_OBJECT_PARTICLE_MODE = 3000;
static const maxon::Int32 REDSHIFT_OBJECT_PARTICLE_MODE_NONE = 0;
static const maxon::Int32 REDSHIFT_OBJECT_PARTICLE_MODE_POINTS = 1;
static const maxon::Int32 REDSHIFT_OBJECT_PARTICLE_MODE_SPHERE_INSTANCES = 2;
static const maxon::Int32 REDSHIFT_OBJECT_PARTICLE_MODE_QUADS = 3;
static const maxon::Int32 REDSHIFT_OBJECT_PARTICLE_MODE_CUSTOM = 4;
static const maxon::Int32 REDSHIFT_OBJECT_PARTICLE_MODE_SPHERES = 5;
static const maxon::Int32 REDSHIFT_OBJECT_PARTICLE_SCALE = 3001;

/// The three switches of each object in a Redshift light's list (REDSHIFT_LIGHT_EXCLUSION_LIST, read with
/// InExcludeData::GetFlags): what the light lights, the shadows it throws, and the objects below the listed
/// one (Redshift's res/description/orslight.res, 2027: NUM_FLAGS 3, INIT_STATE 7; in no SDK).
static const maxon::Int32 REDSHIFT_LIST_ILLUMINATION = 1;
static const maxon::Int32 REDSHIFT_LIST_SHADOWS = 2;
static const maxon::Int32 REDSHIFT_LIST_HIERARCHY = 4;

/// A Redshift light's units "Luminous Intensity (cd)" and "Luminous Exitance (lm/m2)": values of
/// REDSHIFT_LIGHT_PHYSICAL_UNITSTYPE that no SDK's orslight.h lists (Redshift's own description of the
/// light lists them in Cinema 4D 2026 and 2027; Redshift 3.6.04, Cinema 4D 2024's, has neither).
static const maxon::Int32 REDSHIFT_UNITS_LUMINOUS_INTENSITY = 5;
static const maxon::Int32 REDSHIFT_UNITS_LUMINOUS_EXITANCE = 6;
/// A Redshift light's ray contribution "Camera" (REDSHIFT_LIGHT_CAMERA_RAY_CONTRIBUTION_SCALE in
/// orslight.h from the 2025 SDK on; not in the 2024 SDK).
static const maxon::Int32 REDSHIFT_CAMERA_CONTRIBUTION = 10042;
/// A Redshift dome light's "Map Source" (Texture 0, Shader 1) and its "Map Shader": from Redshift 2026 on, in no SDK
/// (read from the dome light's description in Cinema 4D 2027, internal/f13/probe_env.py, "describe").
static const maxon::Int32 REDSHIFT_LIGHT_DOME_MAP_SOURCE = 12027;
static const maxon::Int32 REDSHIFT_LIGHT_DOME_MAP_SOURCE_SHADER = 1;
/// Redshift's Sun & Sky object (Orssky, ge_prepass.h): its parameters, read from its description in Cinema 4D 2027
/// (internal/f13/probe_env.py, "describe"; Redshift's res/description/orssky.h, in no SDK). The sun is a Physical Sun
/// light linked in REDSHIFT_SKY_SUN; without one the sky's own direction counts.
static const maxon::Int32 REDSHIFT_SKY_MULTIPLIER = 10001;          ///< "Intensity Multiplier", 1
static const maxon::Int32 REDSHIFT_SKY_NONPHYSICAL = 10002;         ///< "Non-Physical Intensity", off
static const maxon::Int32 REDSHIFT_SKY_TURBIDITY = 10003;           ///< 2
static const maxon::Int32 REDSHIFT_SKY_OZONE = 10004;               ///< 0.35
static const maxon::Int32 REDSHIFT_SKY_HORIZON_HEIGHT = 10005;      ///< 0
static const maxon::Int32 REDSHIFT_SKY_HORIZON_BLUR = 10006;        ///< 0.1
static const maxon::Int32 REDSHIFT_SKY_GROUND_COLOR = 10007;        ///< (0.4845)
static const maxon::Int32 REDSHIFT_SKY_REDBLUE_SHIFT = 10009;       ///< 0
static const maxon::Int32 REDSHIFT_SKY_SATURATION = 10010;          ///< 1
static const maxon::Int32 REDSHIFT_SKY_DIRECTION = 10011;           ///< the sun's direction ("Directional Vector"), (0, 1, 0)
static const maxon::Int32 REDSHIFT_SKY_SUN = 10012;                 ///< the linked sun light
static const maxon::Int32 REDSHIFT_SKY_DISK_INTENSITY = 10013;      ///< 1
static const maxon::Int32 REDSHIFT_SKY_DISK_SCALE = 10014;          ///< 1
static const maxon::Int32 REDSHIFT_SKY_GLOW_INTENSITY = 10015;      ///< 1
static const maxon::Int32 REDSHIFT_SKY_BACKGROUND = 10017;          ///< "Ray Type Enable" Background, on
static const maxon::Int32 REDSHIFT_SKY_REFLECTION = 10018;          ///< "Ray Type Enable" Reflection, on
static const maxon::Int32 REDSHIFT_SKY_REFLECTION_INTENSITY = 10019;
static const maxon::Int32 REDSHIFT_SKY_REFRACTION = 10020;
static const maxon::Int32 REDSHIFT_SKY_REFRACTION_INTENSITY = 10021;
static const maxon::Int32 REDSHIFT_SKY_GI = 10022;
static const maxon::Int32 REDSHIFT_SKY_GI_INTENSITY = 10023;
static const maxon::Int32 REDSHIFT_SKY_MODEL = 10024;               ///< Hosek-Wilkie 0, Preetham 1, PRG Clear Sky 2 (the default)
static const maxon::Int32 REDSHIFT_SKY_TINT = 10025;                ///< the sun's tint, (1)
static const maxon::Int32 REDSHIFT_SKY_POSITION_MODE = 40008;       ///< Directional Vector 0, Viewport Widget 1, Time and Location 2, Altitude and Azimuth 3
static const maxon::Int32 REDSHIFT_SKY_ALTITUDE = 50015;            ///< radians
static const maxon::Int32 REDSHIFT_SKY_AZIMUTH = 50016;             ///< radians
static const maxon::Int32 REDSHIFT_SKY_NORMALIZATION = 50017;       ///< None 0, Lighting 1, Disk+Lighting 2 (the default)
static const maxon::Int32 REDSHIFT_SKY_ENABLE_MOON = 50001;         ///< on in a new sky
static const maxon::Int32 REDSHIFT_SKY_ENABLE_STARS = 50004;        ///< on in a new sky
static const maxon::Int32 REDSHIFT_SKY_FORCE_ALPHA_ZERO = 10016;
static const maxon::Int32 REDSHIFT_SKY_CAST_SHADOW = 40011;         ///< on
static const maxon::Int32 REDSHIFT_SKY_CAMERA_CONTRIBUTION = 40018; ///< then Diffuse 40019, Reflection 40020, Transmission 40021, GI 40025
static const maxon::Int32 REDSHIFT_SKY_DIFFUSE_CONTRIBUTION = 40019;
static const maxon::Int32 REDSHIFT_SKY_REFLECTION_CONTRIBUTION = 40020;
static const maxon::Int32 REDSHIFT_SKY_TRANSMISSION_CONTRIBUTION = 40021;
static const maxon::Int32 REDSHIFT_SKY_GI_CONTRIBUTION = 40025;

/// The legacy Redshift material "RS Shader Graph" (Redshift's Mrsgraph; the redshift Python module lists it) and the nodes
/// of its Xpresso graph: a Redshift shader node (GVrsshader), whose parameter REDSHIFT_GV_SHADER_CLASS names its class
/// ("StandardMaterial", "TextureSampler", ...), the Output node (GVrsoutput), and a node that holds a Cinema 4D shader in its
/// parameter REDSHIFT_GV_C4D_SHADER_LINK. Measured in RS_Parity_Realism and RS_Parity_Sweeps with Cinema 4D 2027 (0.3.0, F13
/// W17, internal/f13/probe_w17.py); in no SDK.
static const maxon::Int32 REDSHIFT_SHADER_GRAPH_MATERIAL = 1036224;
static const maxon::Int32 REDSHIFT_GV_SHADER = 1036227;
static const maxon::Int32 REDSHIFT_GV_SHADER_CLASS = 1001;
static const maxon::Int32 REDSHIFT_GV_OUTPUT = 1036746;
static const maxon::Int32 REDSHIFT_GV_C4D_SHADER = 1036762;
static const maxon::Int32 REDSHIFT_GV_C4D_SHADER_LINK = 1000;

/// The Redshift camera's "Auto Focus Distance" (RSCAMERAOBJECT_FOCUS_AUTO_DISTANCE of the 2027 SDK's orscamera.h; Redshift 2026
/// has it too, Redshift 3.6.04 of Cinema 4D 2024 not; read since 0.3.0, F13 W12).
static const maxon::Int32 REDSHIFT_CAMERA_AUTO_FOCUS = 1011;

/// Redshift's scene hook and its switch that makes Redshift use its own camera objects' depth of field only: on in every
/// document Cinema 4D 2027 makes, where the RS Camera tag's and RS Post-Effects' bokeh do nothing; off in scenes saved before
/// (RS_Parity_Realism, saved by 2025), where they act and a Redshift camera's own Bokeh does nothing. Found by comparing the scene
/// hooks of such documents and measured (0.3.0, F13 W12, internal/f13/probe_w12.py "diff" and "measure"); in no SDK.
static const maxon::Int32 REDSHIFT_SCENE_HOOK = 1036748;
static const maxon::Int32 REDSHIFT_HOOK_NATIVE_CAMERAS = 1000;

/// Redshift's Volume object (Orsvolume, ge_prepass.h): its "File", a parameter of REDSHIFT_FILE_TYPE whose REDSHIFT_FILE_PATH is
/// the .vdb file it loads. Read from the object's description in Cinema 4D 2027 (0.3.0, F13 W25, internal/f13/probe_w25_units.py,
/// "describe"); in no SDK.
static const maxon::Int32 REDSHIFT_VOLUME_FILE = 10000;

} // namespace cyclesrender

#endif // CYCLESRENDER_REDSHIFT_IDS_H__
