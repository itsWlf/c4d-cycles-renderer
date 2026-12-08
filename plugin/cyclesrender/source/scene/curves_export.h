// SPDX-License-Identifier: Apache-2.0
// Writes a Hair object as a `curves` item, curves made elsewhere (an X-Particles trail) too, and a particle group, or
// particles read elsewhere (an X-Particles emitter's), as a `pointcloud` item.

#ifndef CYCLESRENDER_CURVES_EXPORT_H__
#define CYCLESRENDER_CURVES_EXPORT_H__

#include "c4d.h"

#include "coords.h"
#include "element_data.h"
#include "scene_writer.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
/// Exports the hairs of a Hair object (the rendered hairs, not only its guides) as curves
/// with a radius per point, and a material for them.
///
/// The shape is the one Cinema 4D renders: the hairs are generated with the hair material applied,
/// so its bend, curl, frizz, kink, twist, clump, length and scale are in the points (since 0.3.0;
/// before, the hairs were generated without the material and followed the guides only). Thickness at
/// root and tip comes from the hair material too.
///
/// The colour: with @p ownMaterialId empty, a Principled Hair BSDF coloured from root to tip by the
/// hair material's colour gradient, all of its knots (the hair material's specular, transparency and
/// other shading channels are not translated; the console says so once for each Hair object with a
/// hair material). With @p ownMaterialId, that material is used instead and none is written: the
/// material of a texture tag on the Hair object, which then gives the colour and the shading while
/// the hair material still gives the shape and the thickness.
///
/// Generating the hairs is what a Hair object costs (measured, 50,000 hairs of 12 segments: 13 ms
/// without the material, 87 to 376 ms with it). With @p reuse the `curves` item is left as Blender
/// holds it when nothing it is made from has changed since it was noted (@p note): the Hair object and
/// its settings, guides and tags, the hair material, the object it grows on, their places and the document's unit.
///
/// @param[in] op      A Hair object (Ohair). It is locked while its hairs are generated.
/// @param[in] reuse   What Blender holds (the IPR), or nullptr: the hairs are generated.
/// @param[in] note    Notes what the item was made from, for a later @p reuse.
/// @param[out] kept   Set when the item was left as Blender holds it. May be nullptr.
/// @return            False when the object has no hairs and nothing was written.
//----------------------------------------------------------------------------------------
maxon::Result<maxon::Bool> ExportHair(SceneWriter& writer, const Coords& coords, cinema::BaseDocument* doc, cinema::BaseObject* op,
	const maxon::String& id, const maxon::String& ownMaterialId = maxon::String(), const SyncState* reuse = nullptr, maxon::Bool note = false,
	maxon::Bool* kept = nullptr);

//----------------------------------------------------------------------------------------
/// Writes a `curves` item from curves that are already made (0.4.0, X1: an X-Particles trail, xparticles_export.h):
/// @p points holds every curve's points one curve after the other, @p perCurve each (the item's `points_per_curve`),
/// its first point the root; @p widths the whole width at each point. Both in the document's units and world axes.
/// Nothing is written for fewer than one curve of two points.
///
/// @param[in] materialId  The material of the curves, written before (blobs belong to the item ended next).
/// @return                False when nothing was written.
//----------------------------------------------------------------------------------------
maxon::Result<maxon::Bool> ExportCurves(SceneWriter& writer, const Coords& coords, const maxon::String& id, maxon::Int perCurve,
	const maxon::BaseArray<cinema::Vector>& points, const maxon::BaseArray<maxon::Float64>& widths, const maxon::String& materialId);

//----------------------------------------------------------------------------------------
/// Exports a particle group (Ofpgroup) as points with a radius and, when the group has
/// colours, a colour each. A material reads the colour with an Attribute node named
/// `particle_color`; without @p materialId a plain material doing that is written. What else the
/// material reads per particle (@p reads: the particle names of element_data.h, such as
/// `particle_id` and `particle_age`) is sent as the item's `attributes`; a group whose material
/// reads nothing is sent as before.
///
/// @param[in] mg           Global matrix of the group.
/// @param[in] radiusScale  What every particle's radius is multiplied by (0.4.0, X4: the Size Multiplier of the Cycles
///                         Object tag on the group; 1 without one).
/// @param[in] materialId   The material of the group's texture tag, or empty.
/// @param[in] reads        The attributes that material reads (MaterialExporter::GetReads), or nullptr.
/// @param[in] elements     Reads the particles' data.
/// @return                 False when the group holds no particles and nothing was written.
//----------------------------------------------------------------------------------------
maxon::Result<maxon::Bool> ExportParticles(SceneWriter& writer, const Coords& coords, const cinema::BaseObject* op, const cinema::Matrix& mg,
	maxon::Float64 radiusScale, const maxon::String& id, const maxon::String& materialId, const maxon::BaseArray<maxon::String>* reads, ElementReader& elements);

//----------------------------------------------------------------------------------------
/// Exports the particles of @p table (0.4.0, X2: an X-Particles emitter @p op, read by xparticles_reader.h) as
/// ExportParticles does a particle group's: the same `pointcloud` item, the same default material, the same attributes
/// under the same names (and those of X-Particles' kinds a material reads), so every material that reads particle data
/// works on both. The places are world places; each radius is the table's times @p radiusScale (document units).
///
/// @param[in] elements  Reads the particles' data: the table must have been given to it (ElementReader::AddTable).
/// @return              False when the table holds no particles and nothing was written.
//----------------------------------------------------------------------------------------
maxon::Result<maxon::Bool> ExportParticleTable(SceneWriter& writer, const Coords& coords, const cinema::BaseObject* op, const ParticleTable& table,
	maxon::Float64 radiusScale, const maxon::String& id, const maxon::String& materialId, const maxon::BaseArray<maxon::String>* reads, ElementReader& elements);

} // namespace cyclesrender

#endif // CYCLESRENDER_CURVES_EXPORT_H__
