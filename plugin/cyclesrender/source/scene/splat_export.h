// SPDX-License-Identifier: Apache-2.0
// What a Gaussian splat object shows, as the protocol's `splats` item says it (0.4.0, G1 and G2; protocol/protocol.md,
// "Gaussian splats"): the file found on disk, the matrix that places the file's own axes and units, the harmonics'
// degree, the tint, lit or as captured, the lowest opacity. Read from a Cycles Splat object here (objects/splat_object.h)
// and from OctaneRender's Gaussian Splat object in octane_splat.h; the exporter writes both the same way
// (scene_exporter.h). The plugin sends the file's path and never the splats: Blender 5.3 and newer read and render the
// file, an older Blender renders none of it, which the exporter says in the console.
//
// A numbered file sequence (G2b) is the plugin's alone: the item has no field for one. The file of the document's frame
// is found here (SplatSequence, FindSplatFrameFile) and its path is the item's `path`; every whole export, which a
// change of the document's time is in the live render and every frame is in a final one, names the frame's file.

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
/// This is the file named, whatever the frame: a sequence's file of a frame is FindSplatFrameFile's.
maxon::Bool FindSplatFile(const cinema::BaseObject* splat, const cinema::BaseDocument* doc, cinema::Filename& named, cinema::Filename& found);

/// A numbered file sequence, as a Cycles Splat describes it and OctaneRender's Gaussian Splat object is read into
/// (octane_splat.h). The file named is one of the sequence: the last run of digits in its name, before the extension, is
/// the number ("capture_0012.ply": 12, four digits wide). At the document's frame f the file of the number f + offset is
/// shown, its number written as wide as the named file's or wider when it needs more digits. A number outside
/// first..last (in either order) is brought into the range as `outside` says (CYCLESSPLAT_SEQUENCE_OUTSIDE_...): held
/// at the nearer end; looped; played forwards and backwards with each end shown twice (1 2 3 3 2 1 1 2 3; before the
/// first file mirrored at it: 3 2 | 1 2 3), which is OctaneRender's rule, measured; or nothing is shown. A file of the
/// range that is missing shows nothing, or with `holdMissing` the nearest file before it, within the range, that is there.
struct SplatSequence
{
	maxon::Bool on = false;         ///< false: the file named is shown at every frame
	maxon::Int32 first = 0;         ///< the number of the first file
	maxon::Int32 last = 0;          ///< the number of the last file
	maxon::Int32 offset = 0;        ///< added to the document's frame
	maxon::Int32 outside = 0;       ///< CYCLESSPLAT_SEQUENCE_OUTSIDE_HOLD, _LOOP, _PINGPONG or _NOTHING
	maxon::Bool holdMissing = false; ///< a missing file holds the one before it (a Cycles Splat: unless `outside` is "nothing"; Octane's: never)
};

/// What FindSplatFrameFile() found for a frame.
struct SplatFrameFile
{
	cinema::Filename named;         ///< the file the frame asks for, as the object names it (a sequence's: with the frame's number)
	cinema::Filename found;         ///< the file shown, as found on disk; empty when nothing is shown
	maxon::Bool sequence = false;   ///< the file is one of a sequence (the sequence is on and the name has a number)
	maxon::Bool unnumbered = false; ///< the sequence is on, but the name has no number: the file named is shown at every frame
	maxon::Bool outside = false;    ///< the frame's number is outside the range and nothing is shown there
	maxon::Bool missing = false;    ///< @c named was not found
	maxon::Bool held = false;       ///< @c named was not found and an earlier file of the sequence is shown in its place
	maxon::Int32 frame = 0;         ///< the document's frame
	maxon::Int32 wanted = 0;        ///< a sequence's: the number of @c named
	maxon::Int32 number = 0;        ///< a sequence's: the number of the file shown (another than @c wanted when held)
};

/// The number in a file's name: the last run of digits before the extension (at most nine digits). @p before and
/// @p after are the name's parts around it (the folder is in @p before), @p width the run's length.
/// False when the name has no such run.
maxon::Bool SplitSplatSequenceName(const cinema::Filename& name, maxon::String& before, maxon::String& after, maxon::Int& width, maxon::Int32& number);

/// The file of @p number in the sequence @p named is one of: its name with that number, as wide as its own or wider when
/// the number needs more digits. Empty when the name has no number.
cinema::Filename GetSplatSequenceFile(const cinema::Filename& named, maxon::Int32 number);

/// The number a sequence shows at @p frame of the document. False: nothing is shown (outside the range, with "nothing").
maxon::Bool GetSplatSequenceNumber(const SplatSequence& sequence, maxon::Int32 frame, maxon::Int32& number);

/// The sequence a Cycles Splat describes (its Frame Offset as animated at the document's time; a missing file is held
/// unless "Outside the Range" is "Nothing").
SplatSequence ReadSplatSequence(const cinema::BaseObject* splat);

//----------------------------------------------------------------------------------------
/// The numbers of the files there are of the sequence @p named is one of, in rising order: the files beside the one named
/// (in its folder where it is found or the folder exists; else beside the document and in its "tex" folder) whose names
/// differ from it in the number alone. Empty for a name without a number.
//----------------------------------------------------------------------------------------
maxon::Result<void> ListSplatSequence(const cinema::Filename& named, const cinema::BaseDocument* doc, maxon::BaseArray<maxon::Int32>& numbers);

//----------------------------------------------------------------------------------------
/// The file a splat object shows at the document's frame: @p named itself, or with @p sequence on the file of the
/// frame's number, each looked for as FindSplatFile() does.
/// @param[in] numbers   ListSplatSequence()'s answer where the caller has it (the object keeps one for the viewport);
///                      nullptr: the folder is listed here when a missing file's stand-in must be looked for.
/// @return              False when nothing is shown: no file named, the file not found (and none held), outside the range.
//----------------------------------------------------------------------------------------
maxon::Bool FindSplatFrameFile(const cinema::Filename& named, const SplatSequence& sequence, const cinema::BaseDocument* doc, SplatFrameFile& file,
	const maxon::BaseArray<maxon::Int32>* numbers = nullptr);

//----------------------------------------------------------------------------------------
/// What the console says of FindSplatFrameFile()'s answer for the object @p label (@p kind: "" for a Cycles Splat,
/// " of Octane's Gaussian Splat" for Octane's).
/// @param[out] problem  Why nothing is shown (no file, the file not found), or empty: outside the range with "nothing" is
///                      what was asked for and gets no line.
/// @param[out] note     A line beside what is shown (a missing file held, a sequence whose name has no number), or empty.
//----------------------------------------------------------------------------------------
void DescribeSplatFrameFile(const maxon::String& label, const maxon::String& kind, const SplatFrameFile& file, maxon::String& problem, maxon::String& note);

//----------------------------------------------------------------------------------------
/// Reads what the Cycles Splat @p splat shows at the document's frame (with its sequence on: that frame's file).
/// @param[out] problem  Why there is nothing to show, in a sentence for the console (no file chosen, the file not
///                      found), or empty (also for a frame outside a sequence's range that is to show nothing). A file
///                      that is found and cannot be read is the bridge's to name: it reads it.
/// @param[out] note     A line for the console beside what is shown (DescribeSplatFrameFile), or empty.
/// @return              False when there is nothing to show.
//----------------------------------------------------------------------------------------
maxon::Bool ReadSplatSource(const cinema::BaseObject* splat, const cinema::BaseDocument* doc, const DocumentColors& colors, SplatSource& source, maxon::String& problem,
	maxon::String& note);

/// The item's `matrix` for a splat object whose global matrix is @p mg: 16 numbers, row-major, Blender's axes and metres.
void GetSplatMatrix(const Coords& coords, const cinema::Matrix& mg, const SplatSource& source, maxon::Float64* out);

/// Where a point of the file lies in the object's own axes, in document units: what the viewport draws.
cinema::Vector GetSplatLocalPoint(const cinema::Matrix& turn, maxon::Float64 unit, const cinema::Vector& filePoint);

/// The fields of a `splats` item but its id, kind, matrix and visibility; a field at the protocol's default is left out.
void WriteSplatFields(JsonWriter& json, const SplatSource& source);

} // namespace cyclesrender

#endif // CYCLESRENDER_SPLAT_EXPORT_H__
