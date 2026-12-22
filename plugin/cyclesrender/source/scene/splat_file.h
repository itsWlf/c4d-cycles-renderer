// SPDX-License-Identifier: Apache-2.0
// A look into a Gaussian splat file for the viewport: how many splats it holds and a thinned sample of their
// places and colours, which a Cycles Splat object is drawn as (objects/splat_object.h). Blender renders the file
// (the bridge reads it whole); nothing read here goes to the render.

#ifndef CYCLESRENDER_SPLAT_FILE_H__
#define CYCLESRENDER_SPLAT_FILE_H__

#include "c4d.h"

namespace cyclesrender
{

/// The formats a `splats` item can name (protocol/protocol.md, "Gaussian splats").
enum class SPLATFORMAT
{
	NONE,    ///< the name ends in none of the three
	PLY,     ///< the layout of the 3D Gaussian Splatting reference code
	SPZ,     ///< Niantic's compressed format
	SPLAT    ///< 32 bytes per splat
} MAXON_ENUM_LIST(SPLATFORMAT);

/// The format a file's name says (its extension, in any case).
SPLATFORMAT GetSplatFormat(const cinema::Filename& file);

/// What ReadSplatSample() found.
struct SplatSample
{
	SPLATFORMAT format = SPLATFORMAT::NONE;
	/// Why there is no sample, in words for the Attribute Manager ("An ASCII .ply is not read."), or empty. The count may
	/// be known all the same (a file whose header was read and whose points were not).
	maxon::String problem;
	maxon::Int64 count = 0;          ///< the splats in the file
	maxon::Int32 shDegree = 0;       ///< the degree of the spherical harmonics the file holds, 0 to 3
	/// The sample, evenly thinned over the file: each splat's centre in the file's own axes and units (for every format
	/// those of the .ply: an .spz is turned back, as the bridge turns it) and its colour as three display values 0..1
	/// (0.5 + 0.2821 x f_dc: the colour without the harmonics, as 3D Gaussian Splatting means it).
	maxon::BaseArray<cinema::Vector32> points;
	maxon::BaseArray<maxon::Float32> colors;
	/// The box around the sample, in the file's axes. Splats the thinning left out may lie outside it.
	cinema::Vector boxMin;
	cinema::Vector boxMax;
};

//----------------------------------------------------------------------------------------
/// Reads the header of @p file and at most @p limit of its splats, evenly spread over the file. A .ply and a
/// .splat are read where the sample lies (a seek and a read per splat: 0.1 to 0.2 s for 20 000 up to all of a
/// million splats of a 248 MB .ply, measured: docs/reference/c4d-sdk.md, "Gaussian splats"); an .spz is a gzip stream and is
/// unpacked up to the end of its colours (up to SPLAT_SPZ_LIMIT bytes of file, and 512 MB unpacked). Splats of an opacity below 1/255 are left out of the
/// sample (they show nothing), a place that is no number too.
/// Written from the formats' descriptions: the .ply of the 3D Gaussian Splatting reference code (binary, either
/// byte order; `x y z`, `f_dc_0..2`, `opacity` among any other scalar properties of the element `vertex`), the
/// .splat layout (position and scale as 3 + 3 float32, colour and opacity as 4 bytes, the rotation as 4 bytes) and
/// .spz versions 2 and 3 (a 16 byte header, positions as 24 bit fixed point, then opacities and colours as bytes).
/// @return  An error only when memory runs out; anything wrong with the file is SplatSample::problem.
//----------------------------------------------------------------------------------------
maxon::Result<void> ReadSplatSample(const cinema::Filename& file, maxon::Int limit, SplatSample& sample);

/// An .spz larger than this is not unpacked for its sample (256 MB, about six million splats): it is drawn as a box.
static const maxon::Int64 SPLAT_SPZ_LIMIT = maxon::Int64(256) << 20;

} // namespace cyclesrender

#endif // CYCLESRENDER_SPLAT_FILE_H__
