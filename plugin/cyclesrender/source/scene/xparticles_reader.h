// SPDX-License-Identifier: Apache-2.0
// The particles of an X-Particles emitter (0.4.0, X2), read through X-Particles' own Python module `xparticles` in
// Cinema 4D's Python: a small script of this plugin's (Apache-2.0, in xparticles_reader.cpp) walks the emitter's live
// particles and copies their numbers in one piece into memory the plugin owns. Nothing of INSYDIUM's is used but the
// module X-Particles installs; the bridge receives a `pointcloud` as for Cinema 4D's own particles. What it costs and
// from which threads it works is measured in docs/reference/c4d-sdk.md, "X-Particles".

#ifndef CYCLESRENDER_XPARTICLES_READER_H__
#define CYCLESRENDER_XPARTICLES_READER_H__

#include "c4d.h"

#include "element_data.h"

namespace cyclesrender
{

/// How reading an emitter went (ReadXParticles).
enum class XPREAD
{
	OK,             ///< the table holds the emitter's live, visible particles (maybe none)
	NO_PYTHON,      ///< Cinema 4D's Python could not be started or did not run the script
	NO_MODULE,      ///< `import xparticles` failed: X-Particles is not installed, or a version without the module
	NOT_EMITTER,    ///< the module did not take the object as an emitter
	FAILED          ///< the script ran but did not hand over the numbers
} MAXON_ENUM_LIST(XPREAD);

//----------------------------------------------------------------------------------------
/// Reads the live particles of the X-Particles emitter @p emitter into @p table (element_data.h): every particle's
/// place (world axes, document units: X-Particles holds world places), its radius and its colour (as X-Particles holds
/// it, an alpha of 1), and of the other kinds of particle data those listed in @p wanted that X-Particles has (id,
/// age, lifetime, distance travelled, velocity, speed, mass, temperature, density, fire, fuel, smoke, group). A particle
/// marked invisible (XPARTICLE_FLAGS_INVISIBLE) is left out. Each kind costs a call per particle in Python (measured:
/// docs/reference/c4d-sdk.md, "X-Particles"), so only what a material reads is asked for.
///
/// Calls Cinema 4D's Python on the calling thread, holding Python's lock while it reads. Never call it on a thread
/// while the thread that holds that lock waits for this one.
///
/// @param[in] wanted   The kinds to read besides place, radius and colour (ELEMENT values; others are ignored).
/// @param[out] table   Filled on XPREAD::OK; emptied otherwise.
/// @param[out] seconds The time the read took, or nullptr.
//----------------------------------------------------------------------------------------
maxon::Result<XPREAD> ReadXParticles(const cinema::BaseObject* emitter, const maxon::BaseArray<ELEMENT>& wanted, ParticleTable& table,
	maxon::Float64* seconds = nullptr);

} // namespace cyclesrender

#endif // CYCLESRENDER_XPARTICLES_READER_H__
