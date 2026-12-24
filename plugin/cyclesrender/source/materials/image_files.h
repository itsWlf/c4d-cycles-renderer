// SPDX-License-Identifier: Apache-2.0
// The files behind a picture that plays (nodespace/picture_sequence.h), for the export and for a project's assets: what the image nodes of
// the Cycles space and the maps of the Cycles Preset Material share.

#ifndef CYCLESRENDER_IMAGE_FILES_H__
#define CYCLESRENDER_IMAGE_FILES_H__

#include "c4d.h"

#include "../nodespace/picture_sequence.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
/// Looks whether there is a file for what @p sequence shows of @p path at @p frame. A name that cannot be one of a sequence makes it a single
/// picture again.
/// @return  What the user is to be told, going on from "... : ", or empty.
//----------------------------------------------------------------------------------------
maxon::String CheckImageFiles(const maxon::String& path, maxon::Int32 frame, ImageSequence& sequence);

//----------------------------------------------------------------------------------------
/// What the Timing page of the Bitmap shader @p shader plays at the time of @p doc, by the rule of Cinema 4D's Standard renderer (measured:
/// docs/reference/c4d-sdk.md, "A Bitmap shader that plays"). Simple and endless playback at the frame rate of the document are Blender's own
/// settings, the same for every frame; for the rest (ping-pong, a range, another frame rate) the picture of this frame is worked out here.
//----------------------------------------------------------------------------------------
ImageSequence GetBitmapSequence(const cinema::BaseShader* shader, const cinema::BaseDocument* doc);

/// How a file of Redshift's plays (REDSHIFT_FILE_ANIMATION_..., drsfile.h; the bundle "tex0" of its nodes has the same settings and numbers).
struct RedshiftTiming
{
	maxon::Int32 mode = 0;						///< off, simple, loop, ping-pong
	maxon::Int32 timing = 0;					///< exact frame, exact second, range
	maxon::Int32 from = 0;						///< the number of the first file, and of the last
	maxon::Int32 to = 0;
	maxon::Int32 rate = 30;						///< files a second, for the exact second
	maxon::Int32 loops = 0;						///< of a range: how often more than once it shows them all
	maxon::Int32 shift = 0;						///< Start Offset: files further on
	maxon::Float64 begin = 0.0;				///< the range, in seconds
	maxon::Float64 end = 0.0;
};

//----------------------------------------------------------------------------------------
/// What @p timing shows of the file @p path at the time of @p doc, by the rule of Redshift itself (measured: docs/reference/c4d-sdk.md, "A
/// Redshift texture that plays"). As GetBitmapSequence(): Blender's own settings where it has them, else the picture of this frame.
/// @param[out] problem  What the user is to be told, going on from "... : ", or empty.
//----------------------------------------------------------------------------------------
ImageSequence GetRedshiftSequence(const maxon::String& path, const RedshiftTiming& timing, const cinema::BaseDocument* doc, maxon::String& problem);

/// The files @p sequence can show besides @p file itself, in rising order; none for a single picture.
maxon::Result<void> ListOtherImageFiles(const cinema::Filename& file, const cinema::BaseDocument* doc, const ImageSequence& sequence, maxon::BaseArray<cinema::Filename>& others);

} // namespace cyclesrender

#endif // CYCLESRENDER_IMAGE_FILES_H__
