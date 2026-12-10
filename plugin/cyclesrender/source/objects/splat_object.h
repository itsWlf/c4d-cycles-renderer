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
/// In the viewport it is a thinned sample of the file's splats, each a point at its centre in its colour, and the box
/// around them, in the object's colour (the Viewport tab chooses which, and how many points). The object reads the
/// sample itself (scene/splat_file.h), once per file: it is read again when the object names another file, another
/// number of points, or the file's date changes (looked at when the object changes and at most every two seconds).
/// A file that cannot be sampled (a compressed .ply, an unknown layout) is drawn as a cube of two metres and the
/// Attribute Manager says why; Blender may still render it. The object builds no cache and shows nothing in Cinema
/// 4D's own renderers. It has the green "enabled" check in the Object Manager. The file is reported as an asset of the
/// scene (Save Project with Assets, Team Render).
cinema::Bool RegisterSplatObject();

/// For tests: what the Cycles Splat @p op holds of its file and draws, as JSON: {"status" (the Attribute Manager's
/// line), "count" (splats in the file), "sh_degree", "problem", "shown" (points drawn), "reads" (how often this object
/// read a file since it was made), "box": {"own" (false: the default cube), "centre", "radius"} in the object's axes
/// and document units, "first": the first point drawn [x, y, z, r, g, b]}. An empty object for any other object.
maxon::String DescribeSplat(cinema::BaseObject* op);

} // namespace cyclesrender

#endif // CYCLESRENDER_SPLAT_OBJECT_H__
