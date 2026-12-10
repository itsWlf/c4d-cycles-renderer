// SPDX-License-Identifier: Apache-2.0
// What a Gaussian splat object shows, as the protocol's `splats` item says it (0.4.0, G1 and G2; protocol/protocol.md,
// "Gaussian splats"): the file found on disk, the matrix that places the file's own axes and units, the harmonics'
// degree, the tint, lit or as captured, the lowest opacity. Read from a Cycles Splat object here (objects/splat_object.h)
// and from OctaneRender's Gaussian Splat object in octane_splat.h; the exporter writes both the same way
// (scene_exporter.h). The plugin sends the file's path and never the splats: Blender 5.3 and newer read and render the
// file, an older Blender renders none of it, which the exporter says in the console.

#ifndef CYCLESRENDER_SPLAT_EXPORT_H__
#define CYCLESRENDER_SPLAT_EXPORT_H__

#include "c4d.h"

#include "../session/json_writer.h"
#include "coords.h"
#include "document_colors.h"

namespace cyclesrender
{

/// The first Blender that renders Gaussian splats, as BlenderVersionCode() (session/blender_install.h): 5.3.
static const maxon::Int32 SPLAT_BLENDER_VERSION = 503;

/// What a new Cycles Splat is set to (objects/splat_object.cpp, Init); the `splats` item's own defaults are the same but
/// for the conversion, which the item does not know.
static const maxon::Int32 SPLAT_DEFAULT_SH_DEGREE = 3;
static const maxon::Int32 SPLAT_DEFAULT_DISPLAY_COUNT = 20000;

/// Everything a `splats` item says. A point (x, y, z) of the file lies at the object's
/// `turn * ((x, y, -z) * unit)`, in document units: the rule measured for OctaneRender's Gaussian Splat object with its
/// conversion "None" in a centimetre document, where unit is 100 (docs/reference/c4d-sdk.md, "Gaussian splats"), and
/// the rule a .vdb file's grids follow (Coords::RawMatrix).
struct SplatSource
{
	maxon::String path;                 ///< the file, absolute, as found on disk
	cinema::Matrix turn;                ///< the object's coordinate conversion: a half turn, or nothing
	maxon::Float64 unit = 100.0;        ///< document units per unit of the file
	maxon::Int32 shDegree = SPLAT_DEFAULT_SH_DEGREE;   ///< 0 to 3
	cinema::Vector tint = cinema::Vector(1.0);         ///< colour times intensity, in the space Blender calculates in
	maxon::Bool lit = false;            ///< the scene's lights light the splats; false: they emit their colour as captured
	maxon::Float64 alphaMin = 0.0;      ///< splats of a lower opacity are left out, 0 to 1
	maxon::String materialId;           ///< the `material` item the splats wear in place of tint and lit, or empty (the exporter's)
	maxon::String label;                ///< the object's name, for messages and the item's `name`
};

/// Whether @p splat (a Cycles Splat) is switched on by its green check in the Object Manager (the object's deform mode,
/// as for the Cycles Proxy). The check counts for the object itself only, not for the objects below it.
maxon::Bool IsSplatSwitchedOn(const cinema::BaseObject* splat);

/// The half turn a Cycles Splat's "Coordinate Conversion" stands for (CYCLESSPLAT_CONVERSION_...): the identity, or
/// the file's (x, y, z) taken as (x, -y, -z) (Rotate X 180) or as (-x, -y, z) (Rotate Z 180) before it is placed.
cinema::Matrix GetSplatTurn(maxon::Int32 conversion);

/// Document units per unit of a Cycles Splat's file: one unit is a metre (100 in a centimetre document, where
/// OctaneRender's object puts the same file at the same size).
maxon::Float64 GetSplatUnit(const cinema::BaseDocument* doc);

/// The file a Cycles Splat names, as found on disk as a bitmap's is: as it is named, next to the document, in its "tex"
/// folder, in the search paths (GenerateTexturePath). False when none is chosen (@p named empty) or it is not found.
maxon::Bool FindSplatFile(const cinema::BaseObject* splat, const cinema::BaseDocument* doc, cinema::Filename& named, cinema::Filename& found);

//----------------------------------------------------------------------------------------
/// Reads what the Cycles Splat @p splat shows.
/// @param[out] problem  Why there is nothing to show, in a sentence for the console (no file chosen, the file not
///                      found), or empty. A file that is found and cannot be read is the bridge's to name: it reads it.
/// @return              False when there is nothing to show.
//----------------------------------------------------------------------------------------
maxon::Bool ReadSplatSource(const cinema::BaseObject* splat, const cinema::BaseDocument* doc, const DocumentColors& colors, SplatSource& source, maxon::String& problem);

/// The item's `matrix` for a splat object whose global matrix is @p mg: 16 numbers, row-major, Blender's axes and metres.
void GetSplatMatrix(const Coords& coords, const cinema::Matrix& mg, const SplatSource& source, maxon::Float64* out);

/// Where a point of the file lies in the object's own axes, in document units: what the viewport draws.
cinema::Vector GetSplatLocalPoint(const cinema::Matrix& turn, maxon::Float64 unit, const cinema::Vector& filePoint);

/// The fields of a `splats` item but its id, kind, matrix and visibility; a field at the protocol's default is left out.
void WriteSplatFields(JsonWriter& json, const SplatSource& source);

} // namespace cyclesrender

#endif // CYCLESRENDER_SPLAT_EXPORT_H__
