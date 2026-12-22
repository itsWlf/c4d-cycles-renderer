// SPDX-License-Identifier: Apache-2.0
// Writes the volume grids one object produces (Volume Loader, Volume Builder, Pyro Output) as
// a `volume` item with its material.

#ifndef CYCLESRENDER_VOLUME_EXPORT_H__
#define CYCLESRENDER_VOLUME_EXPORT_H__

#include "c4d.h"
#include "lib_volumeobject.h"
#include "maxon/volume.h"

#include "coords.h"
#include "scene_writer.h"

namespace cyclesrender
{

/// The grids of one volume, as the scene walk found them in an object's cache.
struct VolumeSource
{
	const cinema::BaseObject* owner = nullptr;   ///< the object of the document that produced them; carries the Cycles Object tag
	cinema::BaseMaterial* material = nullptr;    ///< the material the owner wears (its texture tags), or nullptr
	const cinema::BaseObject* set = nullptr;     ///< the Volume Set (a loaded .vdb file) the grids sit in, or nullptr
	cinema::Matrix mg;                           ///< global matrix of what holds the grids (their parent in the cache)
	maxon::BaseArray<const cinema::VolumeObject*> grids;
	/// A .vdb file named directly, without grids in Cinema 4D's memory: the file of a Redshift Volume object (0.3.0),
	/// in document units as Redshift reads it (measured), placed by the object's matrix @p mg.
	cinema::Filename file;
	/// Document units per unit of @p file: 1 for Redshift's Volume object; the import unit of Octane's volume object (0.4.0:
	/// its unit in metres, measured; scene/octane_volume.h).
	maxon::Float64 fileScale = 1.0;
};

//----------------------------------------------------------------------------------------
/// Blender reads volumes from .vdb files only, so:
///
/// - Grids a Volume Loader read from a file are not written again: the item names that file.
/// - Any other grids (Volume Builder, Pyro without a cache on disk) are saved to a .vdb file
///   (SaveVolumeFile). Nothing is written while the grids are the same objects as at the last
///   export, so a volume that stands still is saved and sent once per render job; a new file of
///   the same item replaces the one before.
///
/// Only fog volumes render; a signed distance field is skipped (Cinema 4D meshes those).
/// The file keeps Cinema 4D's axes and units; the item's matrix converts them. A volume
/// object's own matrix is its grid's transform, global for grids built in the scene: a saved
/// file therefore needs no placing, and a loaded file is placed by the loader.
///
/// The material is @p materialId when one is given (a Redshift volume material or a material of
/// Cycles nodes on the owner, by MaterialExporter::GetVolumeMaterialId; 0.3.0). Otherwise it is a
/// Principled Volume that reads the grid named "density" (or the first fog grid), and
/// "temperature" (as fire) and "color" when they exist; a Cycles Object tag on the owner sets
/// its density, colour, emission and blackbody strength.
///
/// @param[in] id          Id of the `volume` item; its own material item is `<id>.material`.
/// @param[in] materialId  The material to render it in, or empty for its own.
/// @return                False when there is no fog grid and nothing was written (grids that are all distance fields: with
///                        a warning).
//----------------------------------------------------------------------------------------
maxon::Result<maxon::Bool> ExportVolume(SceneWriter& writer, const Coords& coords, cinema::BaseDocument* doc, const maxon::String& id,
	const VolumeSource& source, const maxon::String& materialId = maxon::String());

//----------------------------------------------------------------------------------------
/// The .vdb file last saved for the volume item @p id (SaveVolumeFile), if it was made from
/// @p sourceKey (a hash of everything its grids follow from) and still exists; otherwise an empty
/// name: the grids are to be made and saved anew.
//----------------------------------------------------------------------------------------
cinema::Filename FindVolumeFile(const maxon::String& id, maxon::UInt64 sourceKey);

//----------------------------------------------------------------------------------------
/// Saves @p volumes in a file named after @p id and its content, as ExportVolume() saves the grids of a
/// Volume Builder, in a folder of this running Cinema 4D's own below <preferences>/cyclesrender/volumes
/// (`session-<process id>-<time>`, with a lock file, as the baked textures': materials/baked_files.h). The
/// file saved before for @p id is deleted (one Blender is reading: at a later save, or at the end), and
/// FindVolumeFile() gives the new one while @p sourceKey stays the same. A render job works on a copy of the
/// document with ids of its own, so the last file of each of its volumes stays until Cinema 4D quits. The grids keep
/// the axes and units Cinema 4D gives them (Coords::RawMatrix places them). Also for the noise of a
/// Cycles Fog (fog_export.h).
//----------------------------------------------------------------------------------------
maxon::Result<cinema::Filename> SaveVolumeFile(const maxon::String& id, maxon::BaseArray<maxon::Volume>& volumes, maxon::UInt64 sourceKey);

/// Deletes the .vdb files this process wrote and its folder. Call when the plugin is unloaded, once no Blender the
/// plugin started runs any more. A file that cannot be deleted then goes at the next start.
void FreeVolumeFiles();

/// At start-up, once the preferences folder is known (C4DPL_STARTACTIVITY): deletes the .vdb files that sessions which are
/// not running any more left behind (a crash), and those that lie in the volumes folder itself, where they were written
/// before each session had a folder. Says in the console when it fails.
void RemoveVolumeFilesOfEarlierSessions();

/// The folder the session folders of SaveVolumeFile() lie in (<preferences>/cyclesrender/volumes): their files do not last, so a
/// Blender file saved from a scene gets copies of the volumes it holds from there (scene/blend_export.h).
cinema::Filename GetVolumeFilesFolder();

} // namespace cyclesrender

#endif // CYCLESRENDER_VOLUME_EXPORT_H__
