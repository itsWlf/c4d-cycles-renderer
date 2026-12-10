// SPDX-License-Identifier: Apache-2.0
// OctaneRender's Gaussian Splat object (0.4.0) read as a `splats` item (splat_export.h): its file, its coordinate conversion and
// place, its numbered file sequence, its tint, intensity and lowest opacity. Blender 5.3 and newer render the file; what of the
// object has no counterpart there is named (docs/reference/c4d-sdk.md, "Gaussian splats"; the ids are in octane_ids.h).

#ifndef CYCLESRENDER_OCTANE_SPLAT_H__
#define CYCLESRENDER_OCTANE_SPLAT_H__

#include "c4d.h"
#include "maxon/basearray.h"

#include "document_colors.h"
#include "splat_export.h"

namespace cyclesrender
{

/// Whether @p op is OctaneRender's Gaussian Splat object (OCTANE_GAUSSIAN_SPLAT, scene/octane_ids.h).
maxon::Bool IsOctaneSplat(const cinema::BaseObject* op);

//----------------------------------------------------------------------------------------
/// Reads what Octane's Gaussian Splat object @p splat shows:
/// - its file, found as a bitmap's is (as named, next to the document, in the search paths); with "Enable Animation" the
///   file of the document's frame, by its start and end frame, playback and offset as a SplatSequence (splat_export.h):
///   the number is the frame plus the offset, held at the ends ("Single"), looped or played forwards and backwards, and
///   a file that is missing shows nothing, all as Octane renders it (measured: the test octane_splat, of the local suite);
/// - its place: with the conversion "None" a point (x, y, z) of the file lies at the object's (x, y, -z) x 100 document
///   units (measured in a centimetre document), "Rotate X 180" and "Rotate Z 180" (the default) turn the file half round
///   that axis first (measured against Octane's render: the same test);
/// - its tint colour (linear Rec.709, as Octane takes its colours) times its intensity, and its "Alpha min";
/// - every harmonics degree the file holds (Octane's "SH Level" is its viewport's alone), shown as captured (emissive).
/// @param[in] splat     The Gaussian Splat object; nullptr gives false.
/// @param[in] doc       Its document: the frame and where a relative file name is looked for.
/// @param[in] colors    Linear Rec.709 to the space the render calculates in, for the tint.
/// @param[out] source   Gets the file found, the turn, the unit and the look; untouched when false comes back.
/// @param[out] notes    A line for each setting that has no counterpart and is set away from a new object's value: a texture
///                      in the tint, the covariance bias and scale, the colour space, the shadow strength, the lighting
///                      mode, the clipping mode.
/// @param[out] problem  Why there is nothing to show (no file chosen, the file, or the frame's file of a sequence, not
///                      found), or empty.
/// @return              False when there is nothing to show.
//----------------------------------------------------------------------------------------
maxon::Result<maxon::Bool> ReadOctaneSplatSource(const cinema::BaseObject* splat, const cinema::BaseDocument* doc, const DocumentColors& colors, SplatSource& source,
	maxon::BaseArray<maxon::String>& notes, maxon::String& problem);

} // namespace cyclesrender

#endif // CYCLESRENDER_OCTANE_SPLAT_H__
