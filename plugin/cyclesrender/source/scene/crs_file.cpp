// SPDX-License-Identifier: Apache-2.0
// Reads a Cycles Render Scene file (crs_file.h): the prefix, then the frame as session/protocol.cpp reads one from the
// socket, from memory and without the socket's limits.

#include "c4d.h"
#include "maxon/file_utilities.h"

#include "../session/protocol.h"
#include "crs_file.h"

namespace cyclesrender
{

static const maxon::Int CRS_PREFIX_LENGTH = 24;
static const maxon::UChar CRS_MAGIC[8] = { 'C', 'R', 'S', 'C', 'E', 'N', 'E', 0x1A };
static const maxon::Int64 CRS_MAX_HEADER = 0x7fffffff;
static const maxon::Int64 CRS_MAX_BLOBS = 1 << 24;

template <typename T> static T ReadLittleEndian(const maxon::Char* at)
{
	T value;
	maxon::MemCopy(&value, at, sizeof(T));
	return value;
}

maxon::Bool IsCrsFile(const maxon::UChar* probe, maxon::Int size)
{
	if (!probe || size < maxon::Int(SIZEOF(CRS_MAGIC)))
		return false;
	for (maxon::Int i = 0; i < maxon::Int(SIZEOF(CRS_MAGIC)); ++i)
	{
		if (probe[i] != CRS_MAGIC[i])
			return false;
	}
	return true;
}

// The frame that begins at @p at and is @p length bytes long. False for one that is not whole.
static maxon::Result<maxon::Bool> ReadFrameFromMemory(CrsFile& file, maxon::Int at, maxon::Int64 length, maxon::String& message)
{
	iferr_scope;
	const maxon::Char* const p = file.bytes.GetFirst() + at;
	if (length < 16 || p[0] != 'C' || p[1] != '4' || p[2] != 'D' || p[3] != 'B')
	{
		message = "its scene is not a frame of the bridge protocol"_s;
		return false;
	}
	const maxon::UInt16 protocol = ReadLittleEndian<maxon::UInt16>(p + 4);
	if (maxon::Int32(protocol) != PROTOCOL_VERSION)
	{
		message = FormatString("its scene is written in version @ of the bridge protocol, and this plugin reads version @", maxon::Int32(protocol), PROTOCOL_VERSION);
		return false;
	}
	const maxon::Int64 headerLength = ReadLittleEndian<maxon::UInt32>(p + 8);
	const maxon::Int64 blobCount = ReadLittleEndian<maxon::UInt32>(p + 12);
	const maxon::Int64 headerAt = 16 + blobCount * 8;
	if (headerLength > CRS_MAX_HEADER || blobCount > CRS_MAX_BLOBS || headerAt + headerLength > length)
	{
		message = "its scene's header does not fit the file"_s;
		return false;
	}
	maxon::Int64 blobAt = headerAt + headerLength;
	file.blobStart.EnsureCapacity(maxon::Int(blobCount)) iferr_return;
	file.blobLength.EnsureCapacity(maxon::Int(blobCount)) iferr_return;
	for (maxon::Int64 i = 0; i < blobCount; ++i)
	{
		const maxon::UInt64 blobLength = ReadLittleEndian<maxon::UInt64>(p + 16 + i * 8);
		if (blobLength > maxon::UInt64(length) || blobAt + maxon::Int64(blobLength) > length)
		{
			message = "its data does not fit the file"_s;
			return false;
		}
		file.blobStart.Append(at + maxon::Int(blobAt)) iferr_return;
		file.blobLength.Append(maxon::Int(blobLength)) iferr_return;
		blobAt += maxon::Int64(blobLength);
	}
	file.header = maxon::String(p + headerAt, maxon::Int(headerLength));
	return true;
}

CRSFILEERROR ReadCrsFile(const cinema::Filename& name, CrsFile& file, maxon::String& message)
{
	file = CrsFile();
	file.folder = name.GetDirectory();
	file.name = name.GetFile();
	const maxon::String shown = name.GetString();
	if (!cinema::GeFExist(name, false))
	{
		message = FormatString("The file @ is not there.", shown);
		return CRSFILEERROR::MISSING;
	}
	const maxon::Url url = cinema::MaxonConvert(name, cinema::MAXONCONVERTMODE::NONE);
	iferr (maxon::FileUtilities::ReadFileToMemory(url, file.bytes))
	{
		message = FormatString("The file @ could not be opened: @", shown, err.GetMessage());
		return CRSFILEERROR::MISSING;
	}
	const maxon::Int size = file.bytes.GetCount();
	const maxon::Char* const p = file.bytes.GetFirst();
	if (!IsCrsFile(reinterpret_cast<const maxon::UChar*>(p), size))
	{
		message = FormatString("The file @ is not a Cycles Render Scene.", shown);
		return CRSFILEERROR::UNREADABLE;
	}
	if (size < CRS_PREFIX_LENGTH)
	{
		message = FormatString("The Cycles Render Scene @ is cut short: it ends inside its first @ bytes.", shown, CRS_PREFIX_LENGTH);
		return CRSFILEERROR::UNREADABLE;
	}
	file.version = ReadLittleEndian<maxon::UInt32>(p + 8);
	file.compatible = ReadLittleEndian<maxon::UInt32>(p + 12);
	if (file.compatible > CRS_FORMAT_VERSION)
	{
		message = FormatString("The Cycles Render Scene @ needs a newer Cycles Render: it is written in format version @ and needs a reader of version @ or later; this plugin reads version @.",
			shown, file.version, file.compatible, CRS_FORMAT_VERSION);
		return CRSFILEERROR::NEWER;
	}
	const maxon::UInt64 frameLength = ReadLittleEndian<maxon::UInt64>(p + 16);
	if (frameLength > maxon::UInt64(size - CRS_PREFIX_LENGTH))
	{
		message = FormatString("The Cycles Render Scene @ is cut short: it holds @ of the @ bytes it says it has.", shown, size, maxon::Int64(frameLength) + CRS_PREFIX_LENGTH);
		return CRSFILEERROR::UNREADABLE;
	}
	maxon::String why;
	iferr (const maxon::Bool whole = ReadFrameFromMemory(file, CRS_PREFIX_LENGTH, maxon::Int64(frameLength), why))
	{
		message = FormatString("The Cycles Render Scene @ could not be read: @", shown, err.GetMessage());
		return CRSFILEERROR::UNREADABLE;
	}
	else if (!whole)
	{
		message = FormatString("The Cycles Render Scene @ could not be read: @.", shown, why);
		return CRSFILEERROR::UNREADABLE;
	}
	return CRSFILEERROR::NONE;
}

} // namespace cyclesrender
