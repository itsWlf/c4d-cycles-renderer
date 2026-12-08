// SPDX-License-Identifier: Apache-2.0
// X-Particles (0.4.0, X1 and X2): its trails as `curves` items with a width, what decides that an emitter's particles render
// (X2: they are read by xparticles_reader.h and written as a `pointcloud`), and the console's names for what of X-Particles is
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
/// How the X-Particles emitter @p emitter renders its particles: the particle Mode of its Redshift Object tag
/// (REDSHIFT_OBJECT_PARTICLE_MODE, redshift_ids.h), or REDSHIFT_OBJECT_PARTICLE_MODE_NONE without such a tag. As in Redshift
/// (measured, X0 and X2), an emitter's particles render only with that tag in a mode other than "Disabled"; Cycles Render
/// renders each such particle as a sphere of its radius times the tag's Scale Multiplier, whatever the mode (Point and Quad
/// Instances and Custom Objects are named in the console by the writer). An emitter without it renders nothing of its own.
//----------------------------------------------------------------------------------------
maxon::Int32 GetEmitterParticleMode(const cinema::BaseObject* emitter);

/// The Cycles 4D Instance tag (XP_CYCLES4D_INSTANCE_TAG, xparticles_ids.h) on the emitter @p emitter, or nullptr. With it,
/// Cycles 4D renders the emitter's particles (INSYDIUM's example scenes are set up so).
const cinema::BaseTag* GetCycles4DInstanceTag(const cinema::BaseObject* emitter);

//----------------------------------------------------------------------------------------
/// True when the emitter @p emitter's particles render themselves, as spheres (0.4.0, X2): with a Redshift Object tag in a
/// particle mode (GetEmitterParticleMode), as in Redshift, or with a Cycles 4D Instance tag (GetCycles4DInstanceTag), as in
/// Cycles 4D. A bare emitter renders nothing of its own.
//----------------------------------------------------------------------------------------
maxon::Bool EmitterParticlesRender(const cinema::BaseObject* emitter);

/// What the particles' radius is multiplied by for their spheres: the Redshift Object tag's Scale Multiplier when that tag
/// renders them, else the Cycles 4D Instance tag's Size Multiplier, else 1.
maxon::Float64 GetEmitterParticleScale(const cinema::BaseObject* emitter);

/// Says in the console what of the emitter @p emitter's Cycles 4D Instance tag is not translated, where that tag decides how
/// its particles render (no Redshift Object tag in a particle mode, @p redshiftMode): objects in its list (the particles
/// render as spheres) and a Size Variation (every sphere is the radius times the Size Multiplier).
void NoteCycles4DInstance(SceneWriter& writer, const cinema::BaseObject* emitter, maxon::Int32 redshiftMode);

/// True when the trail @p trail is the input of the object above it, a generator that takes its children (a Sweep, an
/// Extrude, a Cloner; switched on), which then renders what it makes of it instead. X-Particles' objects carry Cinema 4D's
/// "used by a generator" mark themselves, a trail alone too (measured, X1), so that mark cannot tell.
maxon::Bool IsTrailInputOfParent(const cinema::BaseObject* trail);

//----------------------------------------------------------------------------------------
/// Writes what the cache of the X-Particles trail @p trail holds as one `curves` item: each segment of its line object a
/// curve, the oldest point first (the root) and the particle's place last; segments of one point are left out. A `curves`
/// item has one number of points per curve, so a shorter segment gets points added on its own straight pieces, spread
/// evenly by count: every point of the trail is kept where it is.
///
/// The width at a point, as Redshift draws it (measured with Redshift 2027.0 against the trail's settings, 0.4.0 X1):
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
	/// Notes @p op, an object that is seen (its render dot and layer): an emitter (one whose particles render, by
	/// EmitterParticlesRender, counts as rendered), what links one, a mesher, a fluid, ExplosiaFX, an X-Particles cloth
	/// tag or a texture tag with an X-Particles material on it. Anything else is passed over.
	maxon::Result<void> Note(const cinema::BaseObject* op, const cinema::BaseDocument* doc);

	/// Appends the lines to @p notes: the emitters whose particles render neither by themselves (no Redshift Object tag in a
	/// particle mode, no Cycles 4D Instance tag) nor through anything that renders and makes geometry of them, the meshers,
	/// fluids, ExplosiaFX, cloth tags and X-Particles materials.
	maxon::Result<void> Append(maxon::BaseArray<maxon::String>& notes) const;

private:
	maxon::BaseArray<const cinema::BaseObject*> _emitters;     ///< emitters that are seen
	maxon::BaseArray<const cinema::BaseObject*> _fed;          ///< emitters whose particles render, or that a generator, sprites, a trail or the planar mesher that is seen links
	maxon::BaseArray<maxon::String> _meshers;
	maxon::BaseArray<maxon::String> _fluids;
	maxon::BaseArray<maxon::String> _smoke;
	maxon::BaseArray<maxon::String> _cloth;                    ///< the objects with a cloth tag
	maxon::BaseArray<maxon::String> _materials;
};

} // namespace cyclesrender

#endif // CYCLESRENDER_XPARTICLES_EXPORT_H__
