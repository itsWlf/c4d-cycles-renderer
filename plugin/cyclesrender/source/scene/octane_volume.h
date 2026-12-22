// SPDX-License-Identifier: Apache-2.0
// OctaneRender's volume object (0.4.0): the generator type (the "fog volume") as a box whose volume material is its Volume
// Medium, or as a grid sampled from a Cinema 4D shader in its texture; the VDB type as its .vdb file. The walk adds its leaf
// (SceneExporter::AddOctaneVolumeLeaf, in octane_volume.cpp), the whole export writes it (ExportOctaneVolume). Each rule was measured
// against Octane's render (docs/reference/c4d-sdk.md, "Octane", "Volumes").

#ifndef CYCLESRENDER_OCTANE_VOLUME_H__
#define CYCLESRENDER_OCTANE_VOLUME_H__

#include "c4d.h"

#include "coords.h"
#include "scene_writer.h"

namespace cyclesrender
{

class MaterialExporter;

/// Whether @p op is OctaneRender's volume object (OCTANE_VOLUME_OBJECT, scene/octane_ids.h).
maxon::Bool IsOctaneVolume(const cinema::BaseObject* op);

/// What ExportOctaneVolume() wrote.
struct OctaneVolumeWritten
{
	maxon::Bool written = false;	///< an item was written: a `volume`, or the box's `mesh` below
	/// A box `mesh` (and its points) the caller shows with an `object` item at the volume's place, with the material @p materialId:
	/// a fog volume whose texture is none or Octane's. Empty when a `volume` item was written, or nothing.
	maxon::String meshId;
	maxon::String materialId;
};

//----------------------------------------------------------------------------------------
/// Writes Octane's volume object @p volume (its global matrix @p mg as the walk formed it) in its Volume Medium (MaterialExporter's
/// Octane walker, OctaneShaders::Medium; the medium's material is `<id>.material`):
///
/// - The generator (a "fog volume") is a box of its Size around its origin (measured: centred), its medium times what its texture
///   gives at each place, as Octane samples it: the place as 0..1 of the box's edges along X, Y and Z (the default sampler; -1..1 and
///   "legacy", the object's place over 100 document units, as measured in a centimetre document), the texture's mean, held to 0..1,
///   raised to 1 / its "Sampler gamma" (measured: 0.5 at gamma 2 gives 0.707), times the edge feather: per axis a linear ramp from
///   each face over the feather times half the box's edge (measured: the ramp's width and the plateau's loss along the ray). An
///   Octane texture is looked up in Blender's nodes on the box (U along X, V up the box, from its bottom: Octane's image textures
///   show their top at the box's bottom, measured); a Cinema 4D shader is sampled at the centres of a grid of the object's voxel
///   size (its "Voxel size" over its render multiplier, held to 1024 voxels along the longest edge as the Cycles Fog's, and to 2^27
///   in all; named where that makes the voxels larger) with p as Octane gives it and written as a `volume` of that grid. Octane renders no emission from a fog volume (measured with every
///   mapping and scale), so neither does the translation, and says so.
/// - The VDB type is its file at the document's frame (OctaneVolumeFile), placed by the object's matrix at its import unit: one unit
///   of the file is the unit's length in metres in document units (measured: in a centimetre document "Meters" draws a file's 100
///   units 100 cm wide, "Centimeters" 1 cm; in a metre document "Centimeters" 1 m), as a `volume` item (volume_export.h). The
///   medium's absorption, scattering and emission are each times the grid named by its mapping (density, fuel, heat, burn,
///   temperature, vel.x, vel.y, vel.z) and its scale (measured: twice the scale, twice the optical depth; a mapping to a grid the
///   file lacks, none).
/// - The SDF type is named and left out; a material tag on the object is named as unused (measured: Octane ignores it).
///
/// @param[in] writer     Gets the items and the warnings.
/// @param[in] materials  The material exporter, whose Octane walker reads the medium and the texture.
/// @param[in] coords     The document's units and axes to Blender's.
/// @param[in] doc        The document: its frame, and where a file is looked for.
/// @param[in] volume     The volume object; not nullptr.
/// @param[in] mg         Its global matrix.
/// @param[in] id         The id of the item (the `volume`, or the box's `mesh`); the material's is `<id>.material`.
/// @return  What was written; nothing (with a warning) for a box of no volume, a file that is not found, an SDF, a medium that
///          is no Volume Medium, a texture that cannot be sampled.
//----------------------------------------------------------------------------------------
maxon::Result<OctaneVolumeWritten> ExportOctaneVolume(SceneWriter& writer, MaterialExporter& materials, const Coords& coords, cinema::BaseDocument* doc,
	const cinema::BaseObject* volume, const cinema::Matrix& mg, const maxon::String& id);

//----------------------------------------------------------------------------------------
/// The .vdb file of a VDB-type volume object at the document's frame: its File, found as a bitmap is (as named, next to the document);
/// with an End frame after the Start, a sequence: the last run of digits in the file's name replaced by the frame plus the Offset,
/// held to Start..End or, with Loop, wrapped into it, padded to the run's width or to Digits [untested against Octane]. Empty, with
/// @p problem said, when it is not found. @p note says when a sequence stays on one file, its name having no number.
//----------------------------------------------------------------------------------------
cinema::Filename OctaneVolumeFile(const cinema::BaseObject* volume, const cinema::BaseDocument* doc, maxon::String& problem, maxon::String& note);

/// Document units per unit of a .vdb file at the volume object's import unit (VOLOBJ_VDB_UNIT: 1 millimetre .. 12 miles): the unit's
/// length in metres (measured for millimetres, centimetres, decimetres and metres; the others by the same rule).
maxon::Float64 OctaneVolumeUnitScale(maxon::Int32 unit);

} // namespace cyclesrender

#endif // CYCLESRENDER_OCTANE_VOLUME_H__
