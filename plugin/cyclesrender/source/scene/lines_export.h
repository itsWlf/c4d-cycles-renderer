// SPDX-License-Identifier: Apache-2.0
// The Line Art tab of the Cycles Object tag as a `lines` item (0.3.0, F14).

#ifndef CYCLESRENDER_LINES_EXPORT_H__
#define CYCLESRENDER_LINES_EXPORT_H__

#include "c4d.h"

#include "camera_export.h"
#include "coords.h"
#include "document_colors.h"
#include "scene_writer.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
/// What the Line Art tab of a Cycles Object tag says (res/description/tcyclesobject.h, 1400 to 1421),
/// with the defaults of InitLineArt (tags/object_tag.h) for a tag of a scene saved before the tab.
//----------------------------------------------------------------------------------------
struct LineArtValues
{
	cinema::Vector color;                   ///< as the tag stores it
	maxon::Float64 opacity = 1.0;
	maxon::Bool usePixels = true;
	maxon::Float64 pixels = 2.0;            ///< the whole width of a line, in pixels of the picture
	maxon::Float64 width = 1.0;             ///< the whole width of a line, in document units
	maxon::Bool contour = true;             ///< outline and folds
	maxon::Bool crease = true;
	maxon::Float64 creaseAngle = 0.0;       ///< radians: faces meeting at this angle or sharper make a crease
	maxon::Bool intersection = true;
	maxon::Bool material = false;
	maxon::Int32 hidden = 0;                ///< also lines behind up to this many surfaces
	maxon::Bool custom = false;             ///< "Custom" chosen as the camera
	const cinema::BaseObject* camera = nullptr;   ///< the custom camera, when one is linked

	static LineArtValues Read(const cinema::BaseTag* tag, const cinema::BaseDocument* doc);
	/// A hash of every value, the camera's identity included: the key of lines made by tags that are
	/// no objects of the document (copies inside a generator's cache), so that equal copies are one item.
	maxon::UInt64 Hash() const;
};

/// True when the Line Art tab of @p tag is switched on.
maxon::Bool IsLineArtOn(const cinema::BaseTag* tag);

//----------------------------------------------------------------------------------------
/// Writes the `lines` item @p id: the lines of the items @p objects, drawn as @p values say.
/// @param[in] ignore   Items Line Art leaves out of every computation: they neither have lines nor hide
///                     any (a Cycles Fog's box, what the camera does not see). The same on every item.
/// @param[in] framing  The picture a custom camera frames (the image, or the IPR's window).
//----------------------------------------------------------------------------------------
maxon::Result<void> ExportLines(SceneWriter& writer, const Coords& coords, const DocumentColors& colors, const maxon::String& id,
	const LineArtValues& values, const maxon::BaseArray<maxon::String>& objects, const maxon::BaseArray<maxon::String>& ignore,
	const CameraFraming& framing);

} // namespace cyclesrender

#endif // CYCLESRENDER_LINES_EXPORT_H__
