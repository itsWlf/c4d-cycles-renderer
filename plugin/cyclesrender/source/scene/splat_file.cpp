// SPDX-License-Identifier: Apache-2.0
// A thinned sample of a Gaussian splat file (splat_file.h). Reading order: small helpers, the .ply (its header,
// then the sample), the .splat, the .spz, the function that chooses among them.

#include "c4d.h"
#include "maxon/datacompression.h"
#include "maxon/streamconversion.h"

#include "splat_file.h"

namespace cyclesrender
{

// The factor of the harmonics' degree 0 (3D Gaussian Splatting): a splat's colour is 0.5 + SH_C0 * f_dc.
static const maxon::Float64 SH_C0 = 0.28209479177387814;
// A splat fainter than this shows nothing and is left out of the sample.
static const maxon::Float64 ALPHA_SHOWN = 1.0 / 255.0;
// How much of a .ply is read to find the end of its header.
static const maxon::Int PLY_HEADER_LIMIT = 1 << 16;
// The most that is unpacked of an .spz (512 MB, the places, opacities and colours of 41 million splats): the packed
// size bounds nothing, a few megabytes of zeros unpack to gigabytes.
static const maxon::Int64 SPZ_UNPACKED_LIMIT = maxon::Int64(512) << 20;

SPLATFORMAT GetSplatFormat(const cinema::Filename& file)
{
	if (file.CheckSuffix("ply"_s))
		return SPLATFORMAT::PLY;
	if (file.CheckSuffix("spz"_s))
		return SPLATFORMAT::SPZ;
	if (file.CheckSuffix("splat"_s))
		return SPLATFORMAT::SPLAT;
	return SPLATFORMAT::NONE;
}

static maxon::Bool ReadAt(cinema::BaseFile* file, maxon::Int64 position, void* data, maxon::Int length)
{
	return file->Seek(position, cinema::FILESEEK::START) && file->TryReadBytes(data, length) == length;
}

// Bytes as a whole number, in the file's byte order.
static maxon::UInt64 Bits(const maxon::UChar* bytes, maxon::Int size, maxon::Bool bigEndian)
{
	maxon::UInt64 bits = 0;
	for (maxon::Int i = 0; i < size; ++i)
		bits |= maxon::UInt64(bytes[bigEndian ? size - 1 - i : i]) << (8 * i);
	return bits;
}

static maxon::Float32 FloatOf(const maxon::UChar* bytes, maxon::Bool bigEndian = false)
{
	const maxon::UInt32 bits = maxon::UInt32(Bits(bytes, 4, bigEndian));
	maxon::Float32 value = 0.0f;
	maxon::MemCopyType(reinterpret_cast<maxon::Char*>(&value), reinterpret_cast<const maxon::Char*>(&bits), 4);
	return value;
}

static maxon::Bool IsNumber(maxon::Float64 value)
{
	return value == value && value > -1e30 && value < 1e30;
}

// Takes one splat into the sample: its place, its colour as display values (held to 0..1), its opacity 0..1.
static maxon::Result<void> AddToSample(SplatSample& sample, const cinema::Vector& place, const cinema::Vector& color, maxon::Float64 alpha)
{
	iferr_scope;
	if (!IsNumber(place.x) || !IsNumber(place.y) || !IsNumber(place.z) || !(alpha >= ALPHA_SHOWN))
		return maxon::OK;
	if (sample.points.IsEmpty())
	{
		sample.boxMin = place;
		sample.boxMax = place;
	}
	sample.boxMin = cinema::Vector(maxon::Min(sample.boxMin.x, place.x), maxon::Min(sample.boxMin.y, place.y), maxon::Min(sample.boxMin.z, place.z));
	sample.boxMax = cinema::Vector(maxon::Max(sample.boxMax.x, place.x), maxon::Max(sample.boxMax.y, place.y), maxon::Max(sample.boxMax.z, place.z));
	sample.points.Append(cinema::Vector32(maxon::Float32(place.x), maxon::Float32(place.y), maxon::Float32(place.z))) iferr_return;
	for (maxon::Int channel = 0; channel < 3; ++channel)
	{
		// (A colour that is no number is black: Clamp01 would hand it on to the viewport.)
		sample.colors.Append(IsNumber(color[channel]) ? maxon::Float32(maxon::Clamp01(color[channel])) : 0.0f) iferr_return;
	}
	return maxon::OK;
}

// Which of @p count splats the sample takes as its @p index of @p taken: evenly spread.
static maxon::Int64 SampleIndex(maxon::Int64 index, maxon::Int64 taken, maxon::Int64 count)
{
	return taken >= count ? index : index * count / taken;
}

// --- .ply ---------------------------------------------------------------------------------------------

// The number types of a .ply's properties.
enum class PLYTYPE
{
	NONE,
	INT8,
	UINT8,
	INT16,
	UINT16,
	INT32,
	UINT32,
	FLOAT32,
	FLOAT64
} MAXON_ENUM_LIST(PLYTYPE);

// Where one property lies in a vertex.
struct PlyProperty
{
	PLYTYPE type = PLYTYPE::NONE;
	maxon::Int offset = 0;
};

// What the sample needs of a 3D Gaussian Splatting .ply.
struct PlyLayout
{
	maxon::Bool bigEndian = false;
	maxon::Int64 count = 0;       // vertices
	maxon::Int64 start = 0;       // where the first vertex lies in the file
	maxon::Int stride = 0;        // bytes per vertex
	PlyProperty place[3];
	PlyProperty color[3];         // f_dc_0..2
	PlyProperty opacity;
	maxon::Int rest = 0;          // the f_rest_* properties
};

static PLYTYPE PlyTypeOf(const maxon::String& name)
{
	if (name == "float"_s || name == "float32"_s)
		return PLYTYPE::FLOAT32;
	if (name == "double"_s || name == "float64"_s)
		return PLYTYPE::FLOAT64;
	if (name == "uchar"_s || name == "uint8"_s)
		return PLYTYPE::UINT8;
	if (name == "char"_s || name == "int8"_s)
		return PLYTYPE::INT8;
	if (name == "ushort"_s || name == "uint16"_s)
		return PLYTYPE::UINT16;
	if (name == "short"_s || name == "int16"_s)
		return PLYTYPE::INT16;
	if (name == "uint"_s || name == "uint32"_s)
		return PLYTYPE::UINT32;
	if (name == "int"_s || name == "int32"_s)
		return PLYTYPE::INT32;
	return PLYTYPE::NONE;
}

static maxon::Int PlySizeOf(PLYTYPE type)
{
	switch (type)
	{
		case PLYTYPE::INT8: case PLYTYPE::UINT8: return 1;
		case PLYTYPE::INT16: case PLYTYPE::UINT16: return 2;
		case PLYTYPE::INT32: case PLYTYPE::UINT32: case PLYTYPE::FLOAT32: return 4;
		case PLYTYPE::FLOAT64: return 8;
		case PLYTYPE::NONE: break;
	}
	return 0;
}

static maxon::Float64 PlyNumber(const maxon::UChar* vertex, const PlyProperty& property, maxon::Bool bigEndian, maxon::Float64 fallback)
{
	if (property.type == PLYTYPE::NONE)
		return fallback;
	const maxon::UChar* const bytes = vertex + property.offset;
	const maxon::UInt64 bits = Bits(bytes, PlySizeOf(property.type), bigEndian);
	switch (property.type)
	{
		case PLYTYPE::INT8: return maxon::Float64(maxon::Char(bits));
		case PLYTYPE::UINT8: return maxon::Float64(maxon::UChar(bits));
		case PLYTYPE::INT16: return maxon::Float64(maxon::Int16(bits));
		case PLYTYPE::UINT16: return maxon::Float64(maxon::UInt16(bits));
		case PLYTYPE::INT32: return maxon::Float64(maxon::Int32(bits));
		case PLYTYPE::UINT32: return maxon::Float64(maxon::UInt32(bits));
		case PLYTYPE::FLOAT32: return maxon::Float64(FloatOf(bytes, bigEndian));
		case PLYTYPE::FLOAT64:
		{
			maxon::Float64 value = 0.0;
			maxon::MemCopyType(reinterpret_cast<maxon::Char*>(&value), reinterpret_cast<const maxon::Char*>(&bits), 8);
			return value;
		}
		case PLYTYPE::NONE: break;
	}
	return fallback;
}

// The words of one header line, at most four.
static maxon::Int SplitLine(const maxon::Char* line, maxon::Int length, maxon::String words[4])
{
	maxon::Int count = 0;
	maxon::Int i = 0;
	while (i < length && count < 4)
	{
		while (i < length && (line[i] == ' ' || line[i] == '\t' || line[i] == '\r'))
			++i;
		maxon::Int end = i;
		while (end < length && line[end] != ' ' && line[end] != '\t' && line[end] != '\r')
			++end;
		if (end > i)
			words[count++] = maxon::String(line + i, end - i);
		i = end;
	}
	return count;
}

// Reads the header. False, with the reason in @p problem, for a file that is no binary 3D Gaussian Splatting .ply.
static maxon::Bool ReadPlyHeader(cinema::BaseFile* file, PlyLayout& layout, maxon::String& problem)
{
	maxon::Char header[PLY_HEADER_LIMIT];
	const maxon::Int64 length = file->GetLength();
	const maxon::Int have = maxon::Int(maxon::Min(length, maxon::Int64(PLY_HEADER_LIMIT)));
	if (have < 4 || !ReadAt(file, 0, header, have) || header[0] != 'p' || header[1] != 'l' || header[2] != 'y')
	{
		problem = "The file is not a .ply file."_s;
		return false;
	}
	maxon::Bool binary = false;
	maxon::Bool inVertex = false;
	maxon::Bool afterVertex = false;
	maxon::Bool done = false;
	maxon::Int64 before = 0;       // bytes of the elements written before the vertices
	maxon::Int64 elementCount = 0; // of the element being read, while it lies before the vertices
	maxon::Int lineStart = 0;
	for (maxon::Int i = 0; i < have && !done; ++i)
	{
		if (header[i] != '\n')
			continue;
		maxon::String words[4];
		const maxon::Int count = SplitLine(header + lineStart, i - lineStart, words);
		lineStart = i + 1;
		if (count == 0)
			continue;
		if (words[0] == "end_header"_s)
		{
			layout.start = lineStart + before;
			done = true;
		}
		else if (words[0] == "format"_s && count >= 2)
		{
			binary = words[1] != "ascii"_s;
			layout.bigEndian = words[1] == "binary_big_endian"_s;
		}
		else if (words[0] == "element"_s && count >= 3)
		{
			afterVertex = afterVertex || inVertex;
			inVertex = words[1] == "vertex"_s && !afterVertex;
			if (words[1] == "chunk"_s)
			{
				problem = "A compressed .ply is not read."_s;
				return false;
			}
			iferr (elementCount = words[2].ToInt64())
				elementCount = 0;
			// Every element takes at least a byte: no file holds more of them than its length. (Tested here, so that the products
			// with it below cannot overflow.)
			if (elementCount < 0 || elementCount > length)
			{
				problem = "The .ply file is cut short."_s;
				return false;
			}
			if (inVertex)
				layout.count = elementCount;
		}
		else if (words[0] == "property"_s && count >= 3 && !afterVertex)
		{
			const PLYTYPE type = PlyTypeOf(words[1]);
			if (type == PLYTYPE::NONE)
			{
				// A list (the faces of a mesh) has no fixed size: what lies behind it cannot be found without reading it.
				problem = inVertex ? "The .ply file's splats have a property that is no number; it is not read."_s
					: "The .ply file has a list before its splats; it is not read."_s;
				return false;
			}
			if (!inVertex)
			{
				before += elementCount * PlySizeOf(type);
				continue;
			}
			PlyProperty property;
			property.type = type;
			property.offset = layout.stride;
			layout.stride += PlySizeOf(type);
			const maxon::String& name = words[2];
			if (name == "x"_s)
				layout.place[0] = property;
			else if (name == "y"_s)
				layout.place[1] = property;
			else if (name == "z"_s)
				layout.place[2] = property;
			else if (name == "f_dc_0"_s)
				layout.color[0] = property;
			else if (name == "f_dc_1"_s)
				layout.color[1] = property;
			else if (name == "f_dc_2"_s)
				layout.color[2] = property;
			else if (name == "opacity"_s)
				layout.opacity = property;
			else if (name.StartsWith("f_rest_"_s))
				++layout.rest;
		}
	}
	if (!done)
	{
		problem = "The .ply file's header has no end."_s;
		return false;
	}
	if (!binary)
	{
		problem = "An ASCII .ply is not read."_s;
		return false;
	}
	if (layout.count <= 0 || layout.place[0].type == PLYTYPE::NONE || layout.place[1].type == PLYTYPE::NONE || layout.place[2].type == PLYTYPE::NONE)
	{
		problem = "The .ply file holds no points."_s;
		return false;
	}
	if (layout.color[0].type == PLYTYPE::NONE || layout.opacity.type == PLYTYPE::NONE)
	{
		problem = "The .ply file holds points, but no Gaussian splats (no f_dc_0 or no opacity)."_s;
		return false;
	}
	if (layout.start > length || layout.count > (length - layout.start) / layout.stride)
	{
		problem = "The .ply file is cut short."_s;
		return false;
	}
	return true;
}

static maxon::Result<void> ReadPly(cinema::BaseFile* file, maxon::Int limit, SplatSample& sample)
{
	iferr_scope;
	PlyLayout layout;
	if (!ReadPlyHeader(file, layout, sample.problem))
		return maxon::OK;
	sample.count = layout.count;
	sample.shDegree = layout.rest >= 45 ? 3 : layout.rest >= 24 ? 2 : layout.rest >= 9 ? 1 : 0;
	maxon::BaseArray<maxon::UChar> vertex;
	vertex.Resize(layout.stride) iferr_return;
	const maxon::Int64 taken = maxon::Min(layout.count, maxon::Int64(limit));
	for (maxon::Int64 i = 0; i < taken; ++i)
	{
		if (!ReadAt(file, layout.start + SampleIndex(i, taken, layout.count) * layout.stride, vertex.GetFirst(), layout.stride))
			break;
		const maxon::UChar* const bytes = vertex.GetFirst();
		const maxon::Bool big = layout.bigEndian;
		const cinema::Vector place(PlyNumber(bytes, layout.place[0], big, 0.0), PlyNumber(bytes, layout.place[1], big, 0.0), PlyNumber(bytes, layout.place[2], big, 0.0));
		const cinema::Vector color(0.5 + SH_C0 * PlyNumber(bytes, layout.color[0], big, 0.0), 0.5 + SH_C0 * PlyNumber(bytes, layout.color[1], big, 0.0),
			0.5 + SH_C0 * PlyNumber(bytes, layout.color[2], big, 0.0));
		// The file holds the opacity before its sigmoid.
		const maxon::Float64 alpha = 1.0 / (1.0 + maxon::Exp(-PlyNumber(bytes, layout.opacity, big, 0.0)));
		AddToSample(sample, place, color, alpha) iferr_return;
	}
	return maxon::OK;
}

// --- .splat -------------------------------------------------------------------------------------------

// 32 bytes per splat: the place (3 float32), the sigmas (3 float32), red, green, blue and opacity (4 bytes), the
// rotation (4 bytes); nothing before them.
static maxon::Result<void> ReadSplat(cinema::BaseFile* file, maxon::Int limit, SplatSample& sample)
{
	iferr_scope;
	static const maxon::Int STRIDE = 32;
	sample.count = file->GetLength() / STRIDE;
	if (sample.count <= 0)
	{
		sample.problem = "The .splat file holds no splats."_s;
		return maxon::OK;
	}
	const maxon::Int64 taken = maxon::Min(sample.count, maxon::Int64(limit));
	for (maxon::Int64 i = 0; i < taken; ++i)
	{
		maxon::UChar bytes[STRIDE];
		if (!ReadAt(file, SampleIndex(i, taken, sample.count) * STRIDE, bytes, STRIDE))
			break;
		const cinema::Vector place(FloatOf(bytes), FloatOf(bytes + 4), FloatOf(bytes + 8));
		const cinema::Vector color(bytes[24] / 255.0, bytes[25] / 255.0, bytes[26] / 255.0);
		AddToSample(sample, place, color, bytes[27] / 255.0) iferr_return;
	}
	return maxon::OK;
}

// --- .spz ---------------------------------------------------------------------------------------------

// Unpacks more of the stream @p packed into @p data, until it holds @p wanted bytes (or a little more) or the stream has
// ended. @p position is how much of @p packed the decoder has taken so far, @p finished whether it said it is done.
static maxon::Result<void> UnpackUntil(const maxon::StreamConversionRef& unpack, const maxon::BaseArray<maxon::Char>& packed, maxon::Int wanted,
	maxon::Int& position, maxon::Bool& finished, maxon::BaseArray<maxon::Char>& data)
{
	iferr_scope;
	static const maxon::Int STEP = 1 << 16;   // the hint ConvertAll() gives
	while (!finished && data.GetCount() < wanted)
	{
		const maxon::Int before = data.GetCount();
		const maxon::Block<const maxon::Char> rest(packed.GetFirst() + position, packed.GetCount() - position);
		const maxon::Int used = unpack.Convert(rest, data, STEP, true, finished) iferr_return;
		position += used;
		// Neither taken nor given anything: a stream cut short, which would go on like this for ever.
		if (used <= 0 && data.GetCount() == before)
			break;
	}
	return maxon::OK;
}

// A gzip stream. Unpacked: a header of 16 bytes (the magic number "NGSP", the version, the number of splats, then
// one byte each for the harmonics' degree, the fractional bits of a position and the flags, and one unused), the
// positions (three signed 24 bit numbers per splat, a fixed point value with that many fractional bits), the
// opacities (one byte per splat), the colours (three bytes per splat: 0.5 + 0.15 x f_dc), then scales, rotations
// and harmonics. Version 1 keeps its positions as half floats and is not read (the bridge reads 2 and 3). An .spz
// stores a capture with y and z negated against its .ply: turned back here, as the bridge does.
static maxon::Result<void> ReadSpz(cinema::BaseFile* file, maxon::Int limit, SplatSample& sample)
{
	iferr_scope;
	static const maxon::Int HEADER = 16;
	const maxon::Int64 length = file->GetLength();
	if (length > SPLAT_SPZ_LIMIT)
	{
		sample.problem = "The .spz file is too large to be shown as points."_s;
		return maxon::OK;
	}
	maxon::BaseArray<maxon::Char> packed;
	packed.Resize(maxon::Int(length)) iferr_return;
	if (length < 18 || !ReadAt(file, 0, packed.GetFirst(), maxon::Int(length)))
	{
		sample.problem = "The .spz file could not be read."_s;
		return maxon::OK;
	}
	maxon::BaseArray<maxon::Char> data;
	iferr (const maxon::StreamConversionRef unpack = maxon::StreamConversions::GZipDecoder().Create())
	{
		sample.problem = "The .spz file could not be unpacked."_s;
		return maxon::OK;
	}
	// The header first: it says how much there is to unpack.
	maxon::Int position = 0;
	maxon::Bool finished = false;
	iferr (UnpackUntil(unpack, packed, HEADER, position, finished, data))
	{
		sample.problem = "The .spz file could not be unpacked."_s;
		return maxon::OK;
	}
	const maxon::UChar* const header = reinterpret_cast<const maxon::UChar*>(data.GetFirst());
	if (data.GetCount() < HEADER || Bits(header, 4, false) != 0x5053474e)
	{
		sample.problem = "The file is not an .spz file."_s;
		return maxon::OK;
	}
	const maxon::Int64 version = maxon::Int64(Bits(header + 4, 4, false));
	sample.count = maxon::Int64(Bits(header + 8, 4, false));
	sample.shDegree = maxon::Int32(maxon::Min(maxon::Int(header[12]), maxon::Int(3)));
	const maxon::Int fractionalBits = header[13];
	if (version != 2 && version != 3)
	{
		sample.problem = FormatString("An .spz file of version @ is not read.", version);
		return maxon::OK;
	}
	// A position has 24 bits; a number no 64 bit shift takes is a damaged header.
	if (fractionalBits > 62)
	{
		sample.problem = "The .spz file's header is damaged."_s;
		return maxon::OK;
	}
	// Positions, opacities and colours: 9 + 1 + 3 bytes per splat. What lies behind them is not unpacked.
	const maxon::Int64 needed = HEADER + sample.count * 13;
	if (needed > SPZ_UNPACKED_LIMIT)
	{
		sample.problem = "The .spz file is too large to be shown as points."_s;
		return maxon::OK;
	}
	iferr (UnpackUntil(unpack, packed, maxon::Int(needed), position, finished, data))
	{
		sample.problem = "The .spz file could not be unpacked."_s;
		return maxon::OK;
	}
	packed.Reset();
	if (sample.count <= 0 || needed > data.GetCount())
	{
		sample.problem = "The .spz file is cut short."_s;
		return maxon::OK;
	}
	// (Asked for again: the array may have moved while it grew.)
	const maxon::UChar* const bytes = reinterpret_cast<const maxon::UChar*>(data.GetFirst());
	const maxon::UChar* const places = bytes + HEADER;
	const maxon::UChar* const alphas = places + sample.count * 9;
	const maxon::UChar* const colors = alphas + sample.count;
	const maxon::Float64 unit = 1.0 / maxon::Float64(maxon::Int64(1) << fractionalBits);
	const maxon::Int64 taken = maxon::Min(sample.count, maxon::Int64(limit));
	for (maxon::Int64 i = 0; i < taken; ++i)
	{
		const maxon::Int64 index = SampleIndex(i, taken, sample.count);
		maxon::Float64 place[3];
		for (maxon::Int axis = 0; axis < 3; ++axis)
		{
			maxon::Int32 fixed = maxon::Int32(Bits(places + index * 9 + axis * 3, 3, false));
			if (fixed & 0x800000)
				fixed -= 0x1000000;
			place[axis] = fixed * unit;
		}
		const maxon::UChar* const c = colors + index * 3;
		const cinema::Vector color(0.5 + SH_C0 * (c[0] / 255.0 - 0.5) / 0.15, 0.5 + SH_C0 * (c[1] / 255.0 - 0.5) / 0.15, 0.5 + SH_C0 * (c[2] / 255.0 - 0.5) / 0.15);
		AddToSample(sample, cinema::Vector(place[0], -place[1], -place[2]), color, alphas[index] / 255.0) iferr_return;
	}
	return maxon::OK;
}

// --- the file -----------------------------------------------------------------------------------------

maxon::Result<void> ReadSplatSample(const cinema::Filename& name, maxon::Int limit, SplatSample& sample)
{
	iferr_scope;
	sample = SplatSample();
	sample.format = GetSplatFormat(name);
	if (sample.format == SPLATFORMAT::NONE)
	{
		sample.problem = "The file's name ends in none of .ply, .spz and .splat."_s;
		return maxon::OK;
	}
	cinema::AutoAlloc<cinema::BaseFile> file;
	if (!file)
		return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
	if (!file->Open(name, cinema::FILEOPEN::READ, cinema::FILEDIALOG::NONE, cinema::BYTEORDER::V_INTEL))
	{
		sample.problem = "The file could not be opened."_s;
		return maxon::OK;
	}
	limit = maxon::Max(limit, maxon::Int(1));
	switch (sample.format)
	{
		case SPLATFORMAT::PLY: ReadPly(file, limit, sample) iferr_return; break;
		case SPLATFORMAT::SPLAT: ReadSplat(file, limit, sample) iferr_return; break;
		case SPLATFORMAT::SPZ: ReadSpz(file, limit, sample) iferr_return; break;
		case SPLATFORMAT::NONE: break;
	}
	file->Close();
	if (sample.problem.IsEmpty() && sample.points.IsEmpty())
		sample.problem = "None of the file's splats that were looked at shows anything."_s;
	return maxon::OK;
}

} // namespace cyclesrender
