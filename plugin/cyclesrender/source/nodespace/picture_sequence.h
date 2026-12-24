// SPDX-License-Identifier: Apache-2.0
// What a picture of the Image Texture and the Environment Texture node is: a single file, one of a numbered sequence, a movie or one of a set
// of UDIM tiles, judged by its name and the names of the files beside it; and the settings of the node that say so (tools/make_nodes.py, SEQUENCE_SETTINGS). They are Blender's,
// with Blender's rule for the file a frame shows: clamp(frame - Start Frame + 1, 0, Frames) + Offset, the number in the file's name. (So
// before the first frame it is the file numbered Offset, which mostly does not exist; Blender shows pink for a file that is not there. A
// movie shows its first picture there.)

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

/// Where a picture comes from: Blender's Image.source.
enum class IMAGESOURCE
{
	FILE = 0,			///< a single picture
	SEQUENCE,			///< a file per frame
	MOVIE,				///< a movie, a picture of it per frame of the document whatever the rates of the two
	TILED					///< UDIM tiles: a file per square of the UV plane
} MAXON_ENUM_LIST(IMAGESOURCE);

/// The source of an image node's or a texture map's picture and the settings of one that plays, in Blender's terms.
struct ImageSequence
{
	IMAGESOURCE source = IMAGESOURCE::FILE;
	maxon::Int32 frames = 100;				///< how many frames it has
	maxon::Int32 start = 1;						///< the frame of the document that shows the first
	maxon::Int32 offset = 0;					///< added to the number of the frame in the sequence, which begins at 1: the first file's number less 1
	maxon::Bool cyclic = false;
	maxon::Bool refresh = false;			///< the live render follows a changed frame
	/// Not of a node: how another material's settings, which Blender does not have, decide on the picture. The settings above then say which one
	/// shows at this frame alone and change with it, and this text, which does not, stands for them.
	maxon::String timing;

	maxon::Bool IsSingle() const { return source == IMAGESOURCE::FILE; }
	/// Whether another frame shows another picture, which is what the other settings are for.
	maxon::Bool Plays() const { return source == IMAGESOURCE::SEQUENCE || source == IMAGESOURCE::MOVIE; }
	/// Whether the numbers and Auto Refresh are still a new node's: nobody has set them, and "Detect Frames" has not been pressed.
	maxon::Bool IsUntouched() const;
	/// The number in the name of the file that Blender shows at @p frame.
	maxon::Int32 GetNumber(maxon::Int32 frame) const;
};

/// The settings on @p node, an image node of the Cycles space.
maxon::Result<ImageSequence> GetImageSequence(const maxon::GraphNode& node);

/// The files of a set of UDIM tiles.
struct ImageTiles
{
	maxon::Bool named = false;							///< the name has a tile number ("wood.1001.png") or a pair ("wood_u1_v1.png")
	maxon::String key;											///< the same for every file of the set and for no other
	maxon::BaseArray<cinema::Filename> files;	///< the tiles there are, by their number
	maxon::String outside;									///< a file beside it whose number is no tile's (1001 to 2000), for which Blender takes the files for no tiles

	maxon::Bool IsSet() const { return named && outside.IsEmpty() && files.IsPopulated(); }
};

//----------------------------------------------------------------------------------------
/// The tiles @p file is one of, by the rule of Blender's "Open Image" (measured: docs/reference/blender.md, "UDIM tiles"): the number is the last one of
/// four digits from 1000 to 2999 between two of the signs ". _ -", or else a pair "u1_v1"; and every file in the folder that begins as this
/// one does up to a number there has the number of a tile. One tile alone is a set. Reads the folder: main thread, not inside a change of the document.
//----------------------------------------------------------------------------------------
maxon::Result<ImageTiles> FindImageTiles(const cinema::Filename& file);

/// The file of the first tile there is for a name with Blender's token ("wood.<UDIM>.png", "wood_<UVTILE>.png"), looked for as a bitmap of @p doc is.
/// A name without a token, or without a file, is given back as it is.
maxon::String FillTileToken(const maxon::String& name, const cinema::BaseDocument* doc);

/// Whether Blender takes a file of this name for a movie.
maxon::Bool IsMovieFile(const maxon::String& name);

//----------------------------------------------------------------------------------------
/// How many pictures the movie @p path has, asked of a Blender started for the question; kept for the file while it stays the same. Main thread;
/// blocks for as long as Blender takes to start (some seconds). A movie Blender cannot read is an error in words for the user.
//----------------------------------------------------------------------------------------
maxon::Result<maxon::Int32> GetMovieLength(const cinema::Filename& path);

/// What a file dropped on a picture is.
struct DetectedImage
{
	IMAGESOURCE source = IMAGESOURCE::FILE;
	PictureSequence sequence;				///< SEQUENCE: the files
	maxon::Int32 frames = 0;				///< MOVIE: its length, asked by "Detect Frames" alone (DetectFrames()); 0 from DetectImage()
	maxon::String key;							///< SEQUENCE and TILED: the same for every file of it
	maxon::String text;							///< in words for the user, empty for a single picture
};

/// A movie by its name, else tiles as Blender decides, else a sequence, else a single picture. Never asks Blender: a movie's length stays open.
maxon::Result<DetectedImage> DetectImage(const maxon::Url& file);

/// Frames of a movie whose length nobody has asked for: more than it has, with which Blender plays it to its end and holds the last picture.
/// Only Cyclic needs the true length (measured: docs/reference/blender.md, "Movies").
static const maxon::Int32 WHOLE_MOVIE_FRAMES = 100000;

/// The settings that show @p found: a sequence or a movie from its first picture at the first frame of @p doc, with its number of frames
/// (WHOLE_MOVIE_FRAMES for a movie of open length) and Auto Refresh on; anything else with every other setting as on a new node.
ImageSequence MakeImageSequence(const DetectedImage& found, const cinema::BaseDocument* doc);

//----------------------------------------------------------------------------------------
/// What a user's choice of a file or of a source makes of the settings @p sequence, so that a movie plays at once: a movie on a single picture
/// becomes a movie, another file on a movie a single picture, another movie gets an open length again, and so does a source set to Movie while
/// Frames is still a new node's.
/// @param[in] file  The file there is after the change.
/// @param[in] newFile  True when the file was chosen, false when the source was.
/// @return  False when the settings stay as they are.
//----------------------------------------------------------------------------------------
maxon::Bool FollowMovie(const maxon::String& file, maxon::Bool newFile, const cinema::BaseDocument* doc, ImageSequence& sequence);

//----------------------------------------------------------------------------------------
/// Stores @p wanted on @p node, but for Cyclic, which one that plays keeps from before. For a transaction that is open.
//----------------------------------------------------------------------------------------
maxon::Result<void> SetImageSequence(const maxon::GraphNode& node, const ImageSequence& wanted);

//----------------------------------------------------------------------------------------
/// What "Detect Frames" finds for the file @p file of a node or a map set to @p source: the frames of its sequence, or its length as a movie. The
/// source stays what the user has set. An error in words for the user when there is nothing to find.
//----------------------------------------------------------------------------------------
maxon::Result<DetectedImage> DetectFrames(const cinema::Filename& file, IMAGESOURCE source);

/// The file @p node names, as the render finds it for @p doc: a relative path beside the document or in its "tex" folder. An error in words
/// for the user when it names none.
maxon::Result<maxon::Url> FindImageFile(const maxon::GraphNode& node, const cinema::BaseDocument* doc);

/// The command of the button "Detect Frames" (maxon::CommandClasses; no plugin id).
#define CYCLES_COMMAND_DETECT_FRAMES "com.wolfnimations.cyclesrender.command.image.detectframes"

//----------------------------------------------------------------------------------------
/// What "Detect Frames" does on a node: DetectFrames() for the file @p node names, stored as one change of @p graph. Nothing found changes
/// nothing and is an error in words for the user. Main thread.
/// @return  What was found, for the status bar.
//----------------------------------------------------------------------------------------
maxon::Result<maxon::String> DetectImageFrames(const maxon::GraphModelRef& graph, const maxon::GraphNode& node, const cinema::BaseDocument* doc);

/// @p found in words: "6 files, frames 8 to 13, without 11-12".
maxon::String DescribeSequence(const PictureSequence& found);

} // namespace cyclesrender

#endif // CYCLESRENDER_PICTURE_SEQUENCE_H__
