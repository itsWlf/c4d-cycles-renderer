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

} // namespace cyclesrender

#endif // CYCLESRENDER_CYCLES4D_IDS_H__
