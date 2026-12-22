// SPDX-License-Identifier: Apache-2.0
// The "Cycles Splat" object: names a Gaussian splat file (a capture of a real place or thing), which Blender 5.3
// and newer render at the object's place.

#ifndef CYCLESRENDER_SPLAT_OBJECT_H__
#define CYCLESRENDER_SPLAT_OBJECT_H__

#include "c4d.h"

namespace cyclesrender
{

/// Registers the object with Cinema 4D. Called once from PluginStart(). The object holds a splat file's name (.ply,
/// .spz or .splat; absolute, or relative to the document, with the "Make Relative" and "Make Absolute" buttons of the
/// Cycles Proxy), how the file's axes are turned ("Coordinate Conversion", as OctaneRender's object of the kind has
/// it), the highest degree of the spherical harmonics used, the lowest opacity shown, a tint and an intensity, and
/// whether the scene's lights light the splats (res/description/ocyclessplat.h): the fields of the protocol's `splats`
/// item, which the exporter writes at the object's place (scene/scene_exporter.h, scene/splat_export.h). One unit of
/// the file is a metre. Blender 5.3 and newer render it; with an older Blender the exporter says so in the console and
/// the object shows nothing, which a line in the Attribute Manager says beforehand.
///
/// With "Sequence (a File per Frame)" the file named is one of a numbered sequence (0.4.0; SplatSequence in
/// scene/splat_export.h): the last digits in its name are its number, and the frame f of the document shows the file of
/// the number f + "Frame Offset". "First File" and "Last File" are the range's numbers, set to the files there are
/// when the sequence is switched on or another file is chosen, and by "Detect Range"; "Outside the Range" says what a
/// frame beyond them shows (the nearer end held, the range looped or played forwards and backwards, or nothing). A file
/// of the range that is missing is named in the console when it is rendered, and the file before it is held ("Nothing":
/// nothing is shown). A second line of text says how many of the range's files are there and which the current frame shows.
///
/// In the viewport it is a thinned sample of the file's splats, each a point at its centre in its colour, and the box
/// around them, in the object's colour (the Viewport tab chooses which, and how many points). The object reads the
/// sample itself (scene/splat_file.h), once per file: it is read again when the object names another file, another
/// number of points, or the file's date changes (looked at when the object changes and at most every two seconds).
/// Of a sequence it shows the file of the document's frame and keeps the samples of the files shown so far (up to two
/// million points together), so playing or scrubbing reads each file once and a redraw reads nothing.
/// A file that cannot be sampled (a compressed .ply, an unknown layout) is drawn as a cube of two metres and the
/// Attribute Manager says why; Blender may still render it. The object builds no cache and shows nothing in Cinema
/// 4D's own renderers. It has the green "enabled" check in the Object Manager. The file is reported as an asset of the
/// scene (Save Project with Assets, Team Render), of a sequence every file of the range that is there.
///
/// Threads: Cinema 4D draws the object on a drawing thread while the main thread asks for its status lines. What the
/// object shows (the sample's points, the box, the lines) is made aside and published whole, and never changed
/// afterwards: a reader on any thread holds its own reference. One thread at a time reads the file, under a lock nobody
/// waits for: who asks meanwhile gets what was published last (before the first, nothing is drawn and the status line
/// says that the file is being read).
cinema::Bool RegisterSplatObject();

/// For tests: what the Cycles Splat @p op holds of its file and draws, as JSON: {"status" (the Attribute Manager's
/// line), "count" (splats in the file), "sh_degree", "problem", "shown" (points drawn), "reads" (how often this object
/// read a file since it was made), "kept" (the samples it keeps), "file" (the name of the file shown at the document's
/// frame), "sequence": {"on", "status" (the sequence's line), "listed" (its files there are), "in_range", "frame",
/// "wanted" and "number" (the number the frame asks for, and the one shown), "held", "missing", "outside"},
/// "box": {"own" (false: the default cube), "centre", "radius"} in the object's axes
/// and document units, "first": the first point drawn [x, y, z, r, g, b]}. An empty object for any other object.
maxon::String DescribeSplat(cinema::BaseObject* op);

} // namespace cyclesrender

#endif // CYCLESRENDER_SPLAT_OBJECT_H__
