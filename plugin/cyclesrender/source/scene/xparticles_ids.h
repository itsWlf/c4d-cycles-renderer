// SPDX-License-Identifier: Apache-2.0
// Ids of X-Particles' own types and parameters that the exporter reads: one home for them, as scene/redshift_ids.h is
// Redshift's and scene/octane_ids.h Octane's (0.4.0, X1). They are INSYDIUM's, not this plugin's: never change one. No SDK
// lists them. Each says where it was found: the plugin ids as they register in c4dpy (FilterPluginList, internal/x0), the
// parameter ids in X-Particles' res/description/<file>.h (an enum), read from the installation of INSYDIUM Fused 2025.4.2,
// X-Particles release build 1882 (res/build.txt 4.0.1882), in Cinema 4D 2027. Only the numbers are kept here, no file of
// INSYDIUM's. What each object's cache holds, measured, is in docs/reference/c4d-sdk.md, "X-Particles".

#ifndef CYCLESRENDER_XPARTICLES_IDS_H__
#define CYCLESRENDER_XPARTICLES_IDS_H__

#include "c4d.h"

namespace cyclesrender
{

// --- Objects that make geometry (translated through their caches) ----------------------------------------------------

/// The emitter (xpEmitter). It holds its particles itself, with no cache and no particle group (X0): they are read through
/// X-Particles' Python module (0.4.0, X2: xparticles_reader.h) and render as spheres by the rule of GetEmitterSpheres
/// (xparticles_export.h, X4); what the four objects below make of them renders through their caches.
static const maxon::Int32 XP_EMITTER = 1027133;
/// The emitter's particle radius and its variation (oxparticle.h, PARTICLES_EMITTER_RADIUS, _RADIUS_VAR; document units).
static const maxon::Int32 XP_EMITTER_RADIUS = 22000;
static const maxon::Int32 XP_EMITTER_RADIUS_VAR = 22001;

/// The generator (xpGenerator): its cache is a Null with a copy of a child per particle, in its modes clone, instance and
/// render instance one object per particle (Instance objects for the second and later), in multi-instance mode one
/// multi-instance per child beside a real copy of each (measured, X1). The walk renders all of them as it does a Cloner's.
static const maxon::Int32 XP_GENERATOR = 1027654;
static const maxon::Int32 XP_GENERATOR_EMITTER_LINK = 17005;          ///< oxpgenerator.h, XGEN_EMITTER_LINK

/// Sprites (xpSprite): its cache is a Null with one polygon object per particle (measured, X1).
static const maxon::Int32 XP_SPRITE = 1027664;
static const maxon::Int32 XP_SPRITE_EMITTER_LINK = 18005;             ///< oxpsprite.h, XSP_EMITTER_LINK

/// The planar mesher (xpPlanarMesher): its cache is one polygon object (measured, X1).
static const maxon::Int32 XP_PLANAR_MESHER = 1037247;
static const maxon::Int32 XP_PLANAR_MESHER_EMITTER_LINK = 63000;      ///< oxpplanarmesh.h, XPLM_EMITTER_LINK

// --- The trail (scene/xparticles_export.h) ------------------------------------------------------------------------------

/// The trail (xpTrail): its cache is one line object (Oline) with a segment per particle, the oldest point first and the
/// particle's place last, in the trail object's own axes (measured, X1). The thickness is not in the cache: it is read from
/// these settings (oxptrail.h).
static const maxon::Int32 XP_TRAIL = 1027501;
static const maxon::Int32 XP_TRAIL_EMITTER_LINK = 11000;              ///< XTR_EMITTER_LINK
static const maxon::Int32 XP_TRAIL_THICKNESS_MODE = 11430;            ///< XTR_TRAIL_THICKNESS_MODE
static const maxon::Int32 XP_TRAIL_THICKNESS_MODE_SET = 0;            ///< THICKNESS_MODE_SET
static const maxon::Int32 XP_TRAIL_THICKNESS_MODE_SPLINE = 1;         ///< THICKNESS_MODE_SPLINE
static const maxon::Int32 XP_TRAIL_THICKNESS_MODE_NONE = 2;           ///< THICKNESS_MODE_NONE: a new trail's
static const maxon::Int32 XP_TRAIL_THICKNESS_MODE_SHADER = 3;         ///< THICKNESS_MODE_SHADER
static const maxon::Int32 XP_TRAIL_THICKNESS_MODE_RADIUS = 4;         ///< THICKNESS_MODE_RADIUS
static const maxon::Int32 XP_TRAIL_THICKNESS_MODE_RADIUS_VARIABLE = 5;  ///< THICKNESS_MODE_RADIUS_VARIABLE
static const maxon::Int32 XP_TRAIL_THICKNESS_VALUE = 11440;           ///< XTR_TRAIL_THICKNESS_VALUE (document units, 5 for a new trail)
static const maxon::Int32 XP_TRAIL_THICKNESS_VALUE_VAR = 11450;       ///< XTR_TRAIL_THICKNESS_VALUE_VAR
static const maxon::Int32 XP_TRAIL_THICKNESS_SPLINE = 11460;          ///< XTR_TRAIL_THICKNESS_SPLINE (a SplineData, 0 to 1 along the trail)
static const maxon::Int32 XP_TRAIL_THICKNESS_NONE = 11490;            ///< XTR_TRAIL_THICKNESS_NONE (a switch; off for a new trail)
static const maxon::Int32 XP_TRAIL_COLOUR_MODE = 11485;               ///< XTR_TRAIL_COLOUR_MODE
static const maxon::Int32 XP_TRAIL_COLOUR_MODE_MONO = 0;              ///< XTR_TRAIL_COLOUR_MODE_MONO: a new trail's

// --- Cycles 4D, INSYDIUM's own renderer (part of Fused) ------------------------------------------------------------------

/// Cycles 4D's Instance tag (cyInstance, as c4dpy lists the registered tag): on an emitter, Cycles 4D renders its particles,
/// as spheres or as the objects of its list (0.4.0, the maintainer's scenes: INSYDIUM's example scenes are set up so, for
/// Cycles 4D, with no Redshift Object tag). No res/description file lists its parameters: the ids are its description as
/// c4dpy 2027 reads it (internal/x_scenes, probe_inventory.py).
static const maxon::Int32 XP_CYCLES4D_INSTANCE_TAG = 1036452;
static const maxon::Int32 XP_CYCLES4D_INSTANCE_OBJECTS = 5001;        ///< "Objects" (an in/exclude list; empty: spheres)
static const maxon::Int32 XP_CYCLES4D_INSTANCE_SIZE = 5002;           ///< "Size Multiplier" (1 for a new tag)
static const maxon::Int32 XP_CYCLES4D_INSTANCE_SIZE_VAR = 5004;       ///< "Size Variation" (0 for a new tag)
static const maxon::Int32 XP_CYCLES4D_INSTANCE_SEED = 5005;           ///< "Seed" (1234 for a new tag; 0.4.0, Y3)

// --- What is named and not translated (scene/xparticles_export.h) ------------------------------------------------------

/// The meshers: OpenVDB Mesher (xpOpenVDBMesher), NeXus Mesher (nxMesher), Spline Mesher (xpSplineMesher), Branch
/// (xpBranch). Their caches were empty when built from a script (X0: their sources are lists a script could not fill).
static const maxon::Int32 XP_MESHERS[] = { 1036829, 1065720, 1032145, 1031838 };
/// The fluids: FluidFX (xpFluidFX), FLIP (xpFluidFLIP), PBD (xpFluidPBD), NeXus Fluids (nxFluids), Foam (xpFoam), Splash
/// (xpSplash), Ocean (xpOcean). No cache (X0).
static const maxon::Int32 XP_FLUIDS[] = { 1039102, 1033595, 1033824, 1059048, 1039948, 1050919, 1054871 };
/// Smoke and fire: ExplosiaFX (xpExplosiaFX) and NeXus ExplosiaFX (nxExplosiaFX). No cache (X0).
static const maxon::Int32 XP_SMOKE[] = { 1066421, 1039162 };
/// The cloth tag (xpCloth).
static const maxon::Int32 XP_CLOTH_TAG = 1036673;
/// X-Particles' materials: X-Particles Material and X-Particles Gaseous (a volume).
static const maxon::Int32 XP_MATERIALS[] = { 1027417, 1034684 };

} // namespace cyclesrender

#endif // CYCLESRENDER_XPARTICLES_IDS_H__
