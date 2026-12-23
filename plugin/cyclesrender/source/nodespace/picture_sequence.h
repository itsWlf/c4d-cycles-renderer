// SPDX-License-Identifier: Apache-2.0
// Image sequences on the Image Texture and the Environment Texture node: whether a picture file is one of a numbered sequence, judged by
// the names of the files beside it, and the settings of the node that say so (tools/make_nodes.py, SEQUENCE_SETTINGS). They are Blender's,
// with Blender's rule for the file a frame shows: clamp(frame - Start Frame + 1, 0, Frames) + Offset, the number in the file's name. (So
// before the first frame it is the file numbered Offset, which mostly does not exist; Blender shows pink for a file that is not there.)

#ifndef CYCLESRENDER_PICTURE_SEQUENCE_H__
#define CYCLESRENDER_PICTURE_SEQUENCE_H__

#include "c4d.h"
#include "maxon/graph.h"
#include "maxon/url.h"

namespace cyclesrender
{

struct PictureSequence
{
	maxon::Bool found = false;				///< The file is one of a sequence; the rest is only filled in then.
	maxon::Int32 first = 0;						///< The lowest and the highest number in the files' names.
	maxon::Int32 last = 0;
	maxon::Int files = 0;							///< How many of the numbers have a file.
	maxon::String missing;						///< The numbers without one as text ("4, 7-9"), empty without a gap.
	maxon::String key;								///< The same for every file of the sequence and for no other.
};

//----------------------------------------------------------------------------------------
/// The sequence @p file is one of. A frame's number is the last thing in the name before the extension, and the other files differ in it
/// alone, with the same padding. Not a sequence:
/// - a file without such others beside it;
/// - a number that is a version ("wood_v2.png");
/// - less than three files where the number is a single digit ("wood1.png", "wood2.png");
/// - files for less than half of the numbers between the first and the last ("wood_1024.png", "wood_4096.png").
/// Reads the file's folder: main thread, not inside a change of the document.
//----------------------------------------------------------------------------------------
maxon::Result<PictureSequence> FindPictureSequence(const maxon::Url& file);

/// The settings of a sequence on an image node, in Blender's terms.
struct ImageSequence
{
	maxon::Bool on = false;						///< Source is "Image Sequence"
	maxon::Int32 frames = 100;				///< how many frames it has
	maxon::Int32 start = 1;						///< the frame of the document that shows the first
	maxon::Int32 offset = 0;					///< added to the number of the frame in the sequence, which begins at 1: the first file's number less 1
	maxon::Bool cyclic = false;
	maxon::Bool refresh = false;			///< the live render follows a changed frame

	/// The number in the name of the file that Blender shows at @p frame.
	maxon::Int32 GetNumber(maxon::Int32 frame) const;
};

/// The settings on @p node, an image node of the Cycles space.
maxon::Result<ImageSequence> GetImageSequence(const maxon::GraphNode& node);

//----------------------------------------------------------------------------------------
/// Stores @p found on @p node: its first file at the first frame of @p doc, its number of frames, Auto Refresh on. Not found: a single
/// image, with every setting as on a new node. For a transaction that is open.
//----------------------------------------------------------------------------------------
maxon::Result<void> SetImageSequence(const maxon::GraphNode& node, const PictureSequence& found, const cinema::BaseDocument* doc);

/// The file @p node names, as the render finds it for @p doc: a relative path beside the document or in its "tex" folder. An error in words
/// for the user when it names none.
maxon::Result<maxon::Url> FindImageFile(const maxon::GraphNode& node, const cinema::BaseDocument* doc);

/// The command of the button "Detect Frames" (maxon::CommandClasses; no plugin id).
#define CYCLES_COMMAND_DETECT_FRAMES "com.wolfnimations.cyclesrender.command.image.detectframes"

//----------------------------------------------------------------------------------------
/// What "Detect Frames" does: SetImageSequence() with the files beside the one @p node names, as one change of @p graph. A file that is
/// not one of a sequence changes nothing and is an error in words for the user. Main thread.
/// @return  What was found, for the status bar.
//----------------------------------------------------------------------------------------
maxon::Result<maxon::String> DetectImageFrames(const maxon::GraphModelRef& graph, const maxon::GraphNode& node, const cinema::BaseDocument* doc);

/// @p found in words: "6 files, frames 8 to 13, without 11-12".
maxon::String DescribeSequence(const PictureSequence& found);

} // namespace cyclesrender

#endif // CYCLESRENDER_PICTURE_SEQUENCE_H__
