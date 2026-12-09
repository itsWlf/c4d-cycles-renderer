// SPDX-License-Identifier: Apache-2.0
// Ids of Cycles 4D's own types and parameters that the exporter reads (0.4.0, Y0): one home for them, as scene/xparticles_ids.h
// is X-Particles' and scene/octane_ids.h Octane's. Cycles 4D is INSYDIUM's Cycles renderer that ships inside INSYDIUM Fused
// (libraries/Cycles 4D). The ids are INSYDIUM's, not this plugin's: never change one. No SDK lists them. Each says where it was
// found: the plugin ids as they register in c4dpy 2027 (FilterPluginList; internal/x0 and internal/y0); parameter ids, once the
// translation reads some (Y1 to Y3), from Cycles 4D's res/description/<file>.h (an enum) or, where no file lists them, from the
// description c4dpy reads (internal/y0, probe_inventory.py); all from the installation of INSYDIUM Fused 2025.4.2 (Cycles 4D build 563, its res/build.txt 1.0.0563),
// in Cinema 4D 2027. Only the numbers are kept here, no file of INSYDIUM's. What each holds, measured, is in
// docs/reference/c4d-sdk.md, "Cycles 4D". Cycles 4D's Instance tag, read since X2, keeps its ids in xparticles_ids.h.

#ifndef CYCLESRENDER_CYCLES4D_IDS_H__
#define CYCLESRENDER_CYCLES4D_IDS_H__

#include "c4d.h"

namespace cyclesrender
{

// --- The renderer -----------------------------------------------------------------------------------------------------------

/// Cycles 4D's render engine and video post ("Cycles 4D", registered as a video post): a document whose render data's engine
/// (RDATA_RENDERENGINE) is this is set up for Cycles 4D.
static const maxon::Int32 CYCLES4D_RENDERER = 1035287;

// --- Materials (registered as materials) -------------------------------------------------------------------------------------

static const maxon::Int32 CYCLES4D_OBJECT_MATERIAL = 1035291;       ///< "Object Material": a surface, volume and displacement graph
static const maxon::Int32 CYCLES4D_BACKGROUND_MATERIAL = 1035438;   ///< "Background Material": the world's graph (on a cySky or cyEnvironment)
static const maxon::Int32 CYCLES4D_LIGHT_MATERIAL = 1035439;        ///< "Light Material": a light's emission graph (the "Material" link of a cyLight tag or a light object)

// --- Objects (registered as objects) -----------------------------------------------------------------------------------------

static const maxon::Int32 CYCLES4D_SOFTBOX = 1053076;               ///< cySoftBox (ocylksoftbox.h): a box whose front face emits
static const maxon::Int32 CYCLES4D_RINGLIGHT = 1053083;             ///< cyRingLight (ocylkring.h)
static const maxon::Int32 CYCLES4D_SPOTLIGHT = 1053611;             ///< cySpotLight (ocylkspot.h)
static const maxon::Int32 CYCLES4D_SKY = 1056015;                   ///< cySky (ocy4dsky.h: no parameters of its own)
static const maxon::Int32 CYCLES4D_ENVIRONMENT = 1037688;           ///< cyEnvironment (ocy4denv.h)
static const maxon::Int32 CYCLES4D_VOLUME = 1055680;                ///< cyVolume (ovol.h)

// --- Tags (registered as tags; none has parameters in a res/description file) -----------------------------------------------

static const maxon::Int32 CYCLES4D_CAMERA_TAG = 1035293;            ///< cyCamera
static const maxon::Int32 CYCLES4D_LIGHT_TAG = 1035292;             ///< cyLight
static const maxon::Int32 CYCLES4D_OBJECT_TAG = 1035296;            ///< cyObject
static const maxon::Int32 CYCLES4D_CURVE_TAG = 1036451;             ///< cyCurve
static const maxon::Int32 CYCLES4D_ATTRIBUTE_TAG = 1037567;         ///< cyAttribute

// --- The light objects' parameters (0.4.0, Y2; ocylksoftbox.h, ocylkring.h, ocylkspot.h) -------------------------------------

static const maxon::Int32 CYCLES4D_SOFTBOX_COLOR = 20070;           ///< soft box and spot light: Color (a colour, sRGB-encoded as Cycles 4D reads it)
static const maxon::Int32 CYCLES4D_SOFTBOX_STRENGTH = 20080;        ///< soft box and spot light: Strength (the screen's radiance)
static const maxon::Int32 CYCLES4D_SOFTBOX_MATERIAL = 20052;        ///< soft box and spot light: Material (a link; measured to change nothing)
static const maxon::Int32 CYCLES4D_RING_COLOR = 21040;              ///< ring light: Color
static const maxon::Int32 CYCLES4D_RING_STRENGTH = 21050;           ///< ring light: Strength
static const maxon::Int32 CYCLES4D_RING_MATERIAL = 21032;           ///< ring light: Material
static const maxon::Int32 CYCLES4D_SPOT_SIZE = 20000;               ///< spot light: Size (the disc's diameter)
static const maxon::Int32 CYCLES4D_SPOT_OPEN = 20030;               ///< spot light: Open/Close (radians: the barn doors' angle)

// --- The sky and environment (ocy4denv.h; the cySky's page is the same, read in c4dpy) ------------------------------------------

static const maxon::Int32 CYCLES4D_SKY_HDR = 5018;                  ///< HDR (a link: a shader)
static const maxon::Int32 CYCLES4D_SKY_VISIBLE_CAMERA = 5008;       ///< Ray Visibility: Camera
static const maxon::Int32 CYCLES4D_SKY_VISIBLE_DIFFUSE = 5009;      ///< Ray Visibility: Diffuse
static const maxon::Int32 CYCLES4D_SKY_VISIBLE_GLOSSY = 5010;       ///< Ray Visibility: Glossy
static const maxon::Int32 CYCLES4D_SKY_VISIBLE_TRANSMISSION = 5011; ///< Ray Visibility: Transmission

/// The group "Node Settings" of a Cycles 4D material's description (every node's inputs, built at run time; read in c4dpy).
static const maxon::Int32 CYCLES4D_MATERIAL_NODE_SETTINGS = 5020;

// --- The cyLight tag (its description built at run time; read in c4dpy, internal/y0 and internal/y2) -------------------------

static const maxon::Int32 CYCLES4D_LIGHTTAG_TYPE = 5003;            ///< Light Type: 0 point (a new tag's), 1 spot, 2 area, 3 infinite / sun
static const maxon::Int32 CYCLES4D_LIGHTTAG_COLOR = 5004;           ///< Color
static const maxon::Int32 CYCLES4D_LIGHTTAG_MULTIPLIER = 5005;      ///< Intensity Strength Multiplier (100)
static const maxon::Int32 CYCLES4D_LIGHTTAG_SIZE = 5009;            ///< Size (0.1, document units)
static const maxon::Int32 CYCLES4D_LIGHTTAG_SHADOW = 5015;          ///< Cast Shadow
static const maxon::Int32 CYCLES4D_LIGHTTAG_DIFFUSE = 5019;         ///< Ray Visibility: Diffuse
static const maxon::Int32 CYCLES4D_LIGHTTAG_GLOSSY = 5020;          ///< Ray Visibility: Glossy
static const maxon::Int32 CYCLES4D_LIGHTTAG_TRANSMISSION = 5021;    ///< Ray Visibility: Transmission
static const maxon::Int32 CYCLES4D_LIGHTTAG_VOLUME = 5022;          ///< Ray Visibility: Volume Scatter
static const maxon::Int32 CYCLES4D_LIGHTTAG_MATERIAL = 5002;        ///< Material (a Light Material: its graph is not read)

// --- The cyCamera tag (read in c4dpy) -----------------------------------------------------------------------------------------

static const maxon::Int32 CYCLES4D_CAMERATAG_EXPOSURE = 5127;       ///< Exposure (a linear factor)
static const maxon::Int32 CYCLES4D_CAMERATAG_TYPE = 5001;           ///< Camera Type: 0 perspective, 1 orthographic, 2 to 5 panoramas, 6 custom
static const maxon::Int32 CYCLES4D_CAMERATAG_DOF = 5128;            ///< DoF (on in a new tag)
static const maxon::Int32 CYCLES4D_CAMERATAG_APERTURE = 5009;       ///< Aperture: 0 Radius, 1 F-Stop
static const maxon::Int32 CYCLES4D_CAMERATAG_SIZE = 5010;           ///< Size: the radius in metres, or the f-number
static const maxon::Int32 CYCLES4D_CAMERATAG_BLADES = 5012;         ///< Blades
static const maxon::Int32 CYCLES4D_CAMERATAG_ROTATION = 5013;       ///< Rotation (radians)
static const maxon::Int32 CYCLES4D_CAMERATAG_RATIO = 5014;          ///< Ratio
static const maxon::Int32 CYCLES4D_CAMERATAG_MOTION_BLUR = 5129;    ///< Motion Blur
static const maxon::Int32 CYCLES4D_CAMERATAG_BLOOM = 5126;          ///< Bloom
static const maxon::Int32 CYCLES4D_CAMERATAG_GLARE = 5102;          ///< Glare
static const maxon::Int32 CYCLES4D_CAMERATAG_VIGNETTE = 5115;       ///< Vignette
static const maxon::Int32 CYCLES4D_CAMERATAG_FILMIC = 5121;         ///< Filmic Filter
static const maxon::Int32 CYCLES4D_CAMERATAG_ABERRATION = 5132;     ///< Chromatic Aberration

// --- The cyObject tag (read in c4dpy) -----------------------------------------------------------------------------------------

static const maxon::Int32 CYCLES4D_OBJECTTAG_CAMERA = 5001;         ///< Visibility: Camera
static const maxon::Int32 CYCLES4D_OBJECTTAG_DIFFUSE = 5002;        ///< Visibility: Diffuse
static const maxon::Int32 CYCLES4D_OBJECTTAG_GLOSSY = 5003;         ///< Visibility: Glossy
static const maxon::Int32 CYCLES4D_OBJECTTAG_TRANSMISSION = 5004;   ///< Visibility: Transmission
static const maxon::Int32 CYCLES4D_OBJECTTAG_VOLUME = 5005;         ///< Visibility: Volume Scatter
static const maxon::Int32 CYCLES4D_OBJECTTAG_SHADOW = 5006;         ///< Visibility: Shadow
static const maxon::Int32 CYCLES4D_OBJECTTAG_CATCHER = 5018;        ///< Shadow Catcher
static const maxon::Int32 CYCLES4D_OBJECTTAG_SUBDIVISION = 5010;    ///< Subdivision Type (0 none)
static const maxon::Int32 CYCLES4D_OBJECTTAG_MOTION_BLUR = 5012;    ///< Motion Blur

} // namespace cyclesrender

#endif // CYCLESRENDER_CYCLES4D_IDS_H__
