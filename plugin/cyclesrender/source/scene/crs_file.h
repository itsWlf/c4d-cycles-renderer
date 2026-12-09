// SPDX-License-Identifier: Apache-2.0
// A Cycles Render Scene file (.crs) read into memory (0.4.0, R2): the file Blender's File > Export > "Cycles Render Scene
// (.crs)" writes, a prefix of 24 bytes and one frame of the bridge protocol (protocol/protocol.md, "A Cycles Render Scene
// file"). Only the reading: scene/crs_builder.h builds a document from it.

#ifndef CYCLESRENDER_CRS_FILE_H__
#define CYCLESRENDER_CRS_FILE_H__

#include "c4d.h"

namespace cyclesrender
{

/// The format version this plugin reads: a file whose `compatible` is above it is refused.
static const maxon::UInt32 CRS_FORMAT_VERSION = 1;

/// Why a file could not be read.
enum class CRSFILEERROR
{
	NONE,
	MISSING,      ///< not there, or it cannot be opened
	UNREADABLE,   ///< not a Cycles Render Scene, cut short, or its frame is not one of the protocol's
	NEWER         ///< it needs a newer plugin (its `compatible` is above CRS_FORMAT_VERSION)
} MAXON_ENUM_LIST(CRSFILEERROR);

//----------------------------------------------------------------------------------------
/// A file read whole. The blobs are views into @p bytes, by their index in the frame.
//----------------------------------------------------------------------------------------
struct CrsFile
{
	maxon::BaseArray<maxon::Char> bytes;        ///< the whole file
	maxon::String header;                       ///< the frame's JSON header
	maxon::BaseArray<maxon::Int> blobStart;     ///< where each blob begins in bytes
	maxon::BaseArray<maxon::Int> blobLength;    ///< its length in bytes
	maxon::UInt32 version = 0;                  ///< the format version it was written in
	maxon::UInt32 compatible = 0;               ///< the oldest reader that reads it correctly
	cinema::Filename folder;                    ///< the folder the file is in: relative paths are resolved against it
	cinema::Filename name;                      ///< the file's name without its folder
};

/// True when @p probe, the first @p size bytes of a file, begins with the magic of a Cycles Render Scene.
maxon::Bool IsCrsFile(const maxon::UChar* probe, maxon::Int size);

//----------------------------------------------------------------------------------------
/// Reads @p name. Without the socket's limits (a header of any length below 2 GiB, up to 2^24 blobs).
/// @param[out] message  For CRSFILEERROR other than NONE: one sentence for the user.
//----------------------------------------------------------------------------------------
CRSFILEERROR ReadCrsFile(const cinema::Filename& name, CrsFile& file, maxon::String& message);

} // namespace cyclesrender

#endif // CYCLESRENDER_CRS_FILE_H__
