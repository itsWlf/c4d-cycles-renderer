// SPDX-License-Identifier: Apache-2.0
// X-Particles (0.4.0): its trails as `curves` items with a width, what decides that an emitter's particles render
// (they are read by xparticles_reader.h and written as a `pointcloud`; a bare emitter too, and the Cycles Object tag's
// switch), and the console's names for what of X-Particles is
// not translated. What X-Particles' generator, sprites and planar mesher make needs nothing of its own: their caches hold
// ordinary objects, which the scene walk renders (measured, docs/reference/c4d-sdk.md, "X-Particles"). The ids are xparticles_ids.h.

#ifndef CYCLESRENDER_XPARTICLES_EXPORT_H__
#define CYCLESRENDER_XPARTICLES_EXPORT_H__

#include "c4d.h"

#include "coords.h"
#include "scene_writer.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
/// The particle Mode of the X-Particles emitter @p emitter's Redshift Object tag (REDSHIFT_OBJECT_PARTICLE_MODE,
/// redshift_ids.h), or REDSHIFT_OBJECT_PARTICLE_MODE_NONE ("Disabled") without such a tag. Redshift renders an emitter's
/// particles only with that tag in a mode other than "Disabled" (measured); Cycles Render renders each such
/// particle as a sphere, whatever the mode (Point and Quad Instances and Custom Objects are named by the writer).
//----------------------------------------------------------------------------------------
maxon::Int32 GetEmitterParticleMode(const cinema::BaseObject* emitter);

/// The Cycles 4D Instance tag (XP_CYCLES4D_INSTANCE_TAG, xparticles_ids.h) on the emitter @p emitter, or nullptr. With it,
/// Cycles 4D renders the emitter's particles (INSYDIUM's example scenes are set up so).
const cinema::BaseTag* GetCycles4DInstanceTag(const cinema::BaseObject* emitter);

/// What decides whether and how an X-Particles emitter's own particles render (0.4.0): the first of these that
/// applies, in this order.
enum class EMITTER_SPHERES
{
	CYCLES_TAG,         ///< a Cycles Object tag on it (tags/object_tag.h, FindParticlesTag), "Render Particles as Spheres" on
	OFF_CYCLES_TAG,     ///< a Cycles Object tag on it with that switch off: nothing, named
	REDSHIFT,           ///< its Redshift Object tag in a particle mode, as in Redshift
	CYCLES4D,           ///< Cycles 4D's Instance tag on it, as in Cycles 4D
	OFF_REDSHIFT,       ///< a Redshift Object tag on it whose particle mode is "Disabled": nothing, as in Redshift; named
	BARE                ///< none of these tags: spheres, unless a Generator, Sprite, Trail or Planar Mesher object that renders
	                    ///< links the emitter (XParticlesNotes::IsLinked), whose copies, sprites, trail or mesh render instead
} MAXON_ENUM_LIST(EMITTER_SPHERES);

//----------------------------------------------------------------------------------------
/// What decides how the particles of the emitter @p emitter render (EMITTER_SPHERES). Every kind but the two OFF_ kinds
/// renders each particle as a sphere of its radius times GetEmitterParticleScale, in the particle's colour where no
/// material says otherwise (curves_export.h, ExportParticleTable). The tag of this plugin decides first because it is the
/// one the artist sets for this renderer; Redshift's tag before Cycles 4D's, the order in which the two were built.
//----------------------------------------------------------------------------------------
EMITTER_SPHERES GetEmitterSpheres(const cinema::BaseObject* emitter);

/// True when the emitter @p emitter's particles may render themselves (every kind but the two OFF_ kinds of
/// GetEmitterSpheres). A BARE emitter that something links is dropped after the walk (XParticlesNotes::IsLinked).
maxon::Bool EmitterParticlesRender(const cinema::BaseObject* emitter);

/// What the particles' radius is multiplied by for their spheres: the Cycles Object tag's Size Multiplier where that tag
/// decides, the Redshift Object tag's Scale Multiplier where it does, the Cycles 4D Instance tag's Size Multiplier where it
/// does, else 1.
maxon::Float64 GetEmitterParticleScale(const cinema::BaseObject* emitter);

/// Says in the console what of the emitter @p emitter's Cycles 4D Instance tag is not translated, where that tag decides how
/// its particles render (GetEmitterSpheres gives CYCLES4D): objects in its list (the particles render as spheres) and a Size
/// Variation: with @p variation (the Render Settings' "Camera and Object Tags", 0.4.0) as a look-alike (VaryCycles4DSizes),
/// without it not translated (every sphere is the radius times the Size Multiplier).
void NoteCycles4DInstance(SceneWriter& writer, const cinema::BaseObject* emitter, maxon::Bool variation);

/// The Size Variation of the Cycles 4D Instance tag that decides how @p emitter's particles render (GetEmitterSpheres gives
/// CYCLES4D), and its Seed into @p seed; 0 for any other emitter.
maxon::Float64 GetCycles4DSizeVariation(const cinema::BaseObject* emitter, maxon::Int32& seed);

//----------------------------------------------------------------------------------------
/// The Cycles 4D Instance tag's Size Variation @p variation as a look-alike (0.4.0): every radius of @p radii (one per
/// particle) times 1 + v (u - 1/2), held at 0 or more, u the mean of two numbers in [0, 1) drawn from the particle's id (@p ids, one
/// per particle) and @p seed. Measured in Cycles 4D (27 lone spheres, variations 1 and 2, seeds 1234 and 99): each sphere's size is
/// that of its radius times 1 + v (u - 1/2), the same u at either variation, a new u for another seed; u lies in 0.13 to 0.97 with
/// a mean of 0.46 and 0.54 and a standard deviation of 0.19 and 0.21 (a triangle on [0, 1]: 0.204). Cycles 4D's own numbers are
/// not reproduced: the spread is the same, which particle gets which size not.
//----------------------------------------------------------------------------------------
void VaryCycles4DSizes(maxon::Float32* radii, const maxon::Float32* ids, maxon::Int count, maxon::Float64 variation, maxon::Int32 seed);

/// True when the trail @p trail is the input of the object above it, a generator that takes its children (a Sweep, an
/// Extrude, a Cloner; switched on), which then renders what it makes of it instead. X-Particles' objects carry Cinema 4D's
/// "used by a generator" mark themselves, a trail alone too (measured), so that mark cannot tell.
maxon::Bool IsTrailInputOfParent(const cinema::BaseObject* trail);

//----------------------------------------------------------------------------------------
/// Writes what the cache of the X-Particles trail @p trail holds as one `curves` item: each segment of its line object a
/// curve, the oldest point first (the root) and the particle's place last; segments of one point are left out. A `curves`
/// item has one number of points per curve, so a shorter segment gets points added on its own straight pieces, spread
/// evenly by count: every point of the trail is kept where it is.
///
/// The width at a point, as Redshift draws it (measured with Redshift 2027.0 against the trail's settings, 0.4.0):
/// the Redshift Object tag's curve Thickness (1 without the tag) times its Scale spline at the point's place along the
/// trail (0 at the root, by length) times, in its mode Cone, one less that place, times X-Particles' thickness: in the
/// trail's Thickness mode "Set" its value (each trail its own within the Variation, as X-Particles varies it; not the
/// same values), "Spline" the spline at the place, "Radius" and "Radius Variable" the linked emitter's particle radius (each
/// particle's own is not read yet: said in the console when it varies), "Shader" its value (the shader is not evaluated:
/// said), "None" 0.5; with the trail's switch "None" on, 1. All in document units.
///
/// @param[in] mg          The trail object's global matrix (the points are in its axes).
/// @param[in] materialId  The material of the curves, written before.
/// @return                False when the cache holds no curve and nothing was written.
//----------------------------------------------------------------------------------------
maxon::Result<maxon::Bool> ExportTrail(SceneWriter& writer, const Coords& coords, cinema::BaseDocument* doc, cinema::BaseObject* trail,
	const cinema::Matrix& mg, const maxon::String& id, const maxon::String& materialId);

//----------------------------------------------------------------------------------------
/// What of X-Particles the scene walk met that renders, for the console's lines (XParticlesNotes::Append): one line per kind
/// of thing not translated, whatever the number of objects.
//----------------------------------------------------------------------------------------
class XParticlesNotes
{
public:
	/// Notes @p op, an object that is seen (its render dot and layer): an emitter, a Generator, Sprite, Trail or Planar
	/// Mesher object that links one (switched on), a mesher, a fluid, ExplosiaFX, an X-Particles cloth tag or a texture tag
	/// with an X-Particles material on it. Anything else is passed over.
	maxon::Result<void> Note(const cinema::BaseObject* op, const cinema::BaseDocument* doc);

	/// True when a Generator, Sprite, Trail or Planar Mesher object that is seen and switched on links the emitter
	/// @p emitter (0.4.0): a BARE emitter's own particles then do not render (what is made of them does), as in Redshift,
	/// Cycles 4D, Octane and the Standard renderer. Known once the walk has noted every object.
	maxon::Bool IsLinked(const cinema::BaseObject* emitter) const;

	/// Appends the lines to @p notes: the emitters whose own particles a tag switches off (a Cycles Object tag's "Render
	/// Particles as Spheres" off; a Redshift Object tag in "Disabled" where nothing links the emitter), the meshers, fluids,
	/// ExplosiaFX, cloth tags and X-Particles materials, and emitters switched off by their green check whose particles render
	/// all the same. A bare emitter is not named: it renders, or what links it does.
	maxon::Result<void> Append(maxon::BaseArray<maxon::String>& notes) const;

private:
	maxon::BaseArray<const cinema::BaseObject*> _emitters;     ///< emitters that are seen
	maxon::BaseArray<const cinema::BaseObject*> _emittersOff;  ///< emitters that are seen but switched off (the green check)
	maxon::BaseArray<const cinema::BaseObject*> _linked;       ///< emitters that a generator, sprites, a trail or the planar mesher that is seen links
	maxon::BaseArray<maxon::String> _meshers;
	maxon::BaseArray<maxon::String> _fluids;
	maxon::BaseArray<maxon::String> _smoke;
	maxon::BaseArray<maxon::String> _cloth;                    ///< the objects with a cloth tag
	maxon::BaseArray<maxon::String> _materials;
};

} // namespace cyclesrender

#endif // CYCLESRENDER_XPARTICLES_EXPORT_H__
