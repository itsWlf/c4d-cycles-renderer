// SPDX-License-Identifier: Apache-2.0
// Reading and writing frames of the bridge protocol (protocol.h). The format is defined in
// protocol/protocol.md; the bridge's side of it is bridge/c4d_bridge/protocol.py.

#include "c4d.h"

#include "json.h"
#include "protocol.h"

namespace cyclesrender
{

// The frame prefix as it travels: all fields little-endian. Cinema 4D only runs on
// little-endian machines, so the struct is sent as it lies in memory.
#pragma pack(push, 1)
struct FramePrefix
{
	maxon::Char magic[4];
	maxon::UInt16 version;
	maxon::UInt16 flags;
	maxon::UInt32 headerLength;
	maxon::UInt32 blobCount;
};
#pragma pack(pop)

// A scene travels in one request, by estimate 500 bytes of header for each separate object (900 with motion blur): enough
// for a few hundred thousand of them. The 16 MiB of the versions up to 0.4.0 were reached by some tens of thousands.
static const maxon::UInt32 MAX_HEADER_BYTES = 256 * 1024 * 1024;
// A scene of a few thousand meshes has five blobs per mesh (protocol/protocol.md, "Frames"); the
// 4096 of protocol version 0 as released in 0.1.0 were reached by 820 meshes.
static const maxon::UInt32 MAX_BLOBS = 1048576;

ExchangeLimit::ExchangeLimit(cinema::BaseThread* thread, maxon::Float64 patience) : cancel(thread), limited(patience > 0.0)
{
	deadline = maxon::TimeValue::GetTime() + maxon::Seconds(patience);
}

// The question the socket asks while it waits (platform::SocketGoOn). @p context is the ExchangeLimit.
static bool GoesOn(const void* context)
{
	const ExchangeLimit* const limit = static_cast<const ExchangeLimit*>(context);
	if (limit->IsCancelled() || limit->IsOver())
		return false;
	if (limit->watcher)
		limit->watcher->Waiting();
	return true;
}

// Why a transfer ended early: the limit, or else what @p lost says of the connection.
static maxon::Result<void> Ended(const ExchangeLimit& limit, const maxon::String& lost)
{
	if (limit.IsCancelled())
		return maxon::OperationCancelledError(MAXON_SOURCE_LOCATION);
	if (limit.IsOver())
		return maxon::IllegalStateError(MAXON_SOURCE_LOCATION, "Blender did not answer in time."_s);
	return maxon::IllegalStateError(MAXON_SOURCE_LOCATION, lost);
}

static maxon::Result<void> Send(platform::SocketHandle socket, const void* data, maxon::Int size, const ExchangeLimit& limit)
{
	if (size > 0 && !platform::SocketSend(socket, data, size, GoesOn, &limit))
		return Ended(limit, "The connection to Blender was lost while sending."_s);
	return maxon::OK;
}

static maxon::Result<void> Receive(platform::SocketHandle socket, void* data, maxon::Int size, const ExchangeLimit& limit)
{
	if (size > 0 && !platform::SocketReceive(socket, data, size, GoesOn, &limit))
		return Ended(limit, "The connection to Blender was lost while receiving."_s);
	return maxon::OK;
}

maxon::Result<void> WriteFrameText(platform::SocketHandle socket, const maxon::String& headerJson, const BlobViews& blobs, const ExchangeLimit& limit)
{
	iferr_scope;

	const maxon::BaseArray<maxon::Char> headerBytes = headerJson.GetCString() iferr_return;

	// The limits hold for what is sent as for what is received (protocol/protocol.md, "Frames"). The bridge ends the
	// connection on a frame that breaks one, and all the user would learn is that the connection was lost.
	if (headerBytes.GetCount() > maxon::Int(MAX_HEADER_BYTES) || blobs.GetCount() > maxon::Int(MAX_BLOBS))
	{
		return maxon::IllegalStateError(MAXON_SOURCE_LOCATION, FormatString("The request is too large to send to Blender in one piece: @ MB of description "
			"(the limit is @ MB) and @ blocks of data (the limit is @). A scene of very many separate objects can reach this.",
			headerBytes.GetCount() / (1024 * 1024), MAX_HEADER_BYTES / (1024 * 1024), blobs.GetCount(), MAX_BLOBS));
	}

	FramePrefix prefix;
	prefix.magic[0] = 'C';
	prefix.magic[1] = '4';
	prefix.magic[2] = 'D';
	prefix.magic[3] = 'B';
	prefix.version = maxon::UInt16(PROTOCOL_VERSION);
	prefix.flags = 0;
	prefix.headerLength = maxon::UInt32(headerBytes.GetCount());
	prefix.blobCount = maxon::UInt32(blobs.GetCount());

	maxon::BaseArray<maxon::UInt64> lengths;
	for (const maxon::Block<const maxon::Char>& blob : blobs)
	{
		lengths.Append(maxon::UInt64(blob.GetCount())) iferr_return;
	}

	Send(socket, &prefix, SIZEOF(prefix), limit) iferr_return;
	Send(socket, lengths.GetFirst(), lengths.GetCount() * SIZEOF(maxon::UInt64), limit) iferr_return;
	Send(socket, headerBytes.GetFirst(), headerBytes.GetCount(), limit) iferr_return;
	for (const maxon::Block<const maxon::Char>& blob : blobs)
	{
		Send(socket, blob.GetFirst(), blob.GetCount(), limit) iferr_return;
	}
	return maxon::OK;
}

maxon::Result<BridgeMessage> ReadFrame(platform::SocketHandle socket, const ExchangeLimit& limit)
{
	iferr_scope;

	FramePrefix prefix;
	Receive(socket, &prefix, SIZEOF(prefix), limit) iferr_return;
	if (prefix.magic[0] != 'C' || prefix.magic[1] != '4' || prefix.magic[2] != 'D' || prefix.magic[3] != 'B')
		return maxon::IllegalStateError(MAXON_SOURCE_LOCATION, "Blender sent data that is not a bridge frame."_s);
	if (prefix.version != PROTOCOL_VERSION)
		return maxon::IllegalStateError(MAXON_SOURCE_LOCATION, "Blender speaks a different bridge protocol version."_s);
	if (prefix.headerLength > MAX_HEADER_BYTES || prefix.blobCount > MAX_BLOBS)
		return maxon::IllegalStateError(MAXON_SOURCE_LOCATION, "Blender sent a frame that exceeds the protocol limits."_s);

	maxon::BaseArray<maxon::UInt64> lengths;
	lengths.Resize(prefix.blobCount) iferr_return;
	Receive(socket, lengths.GetFirst(), lengths.GetCount() * SIZEOF(maxon::UInt64), limit) iferr_return;

	maxon::BaseArray<maxon::Char> headerBytes;
	headerBytes.Resize(prefix.headerLength) iferr_return;
	Receive(socket, headerBytes.GetFirst(), headerBytes.GetCount(), limit) iferr_return;

	BridgeMessage message;
	message.header = ParseJson(maxon::String(headerBytes.GetFirst(), headerBytes.GetCount())) iferr_return;
	for (const maxon::UInt64 length : lengths)
	{
		Blob blob;
		blob.Resize(maxon::Int(length)) iferr_return;
		Receive(socket, blob.GetFirst(), blob.GetCount(), limit) iferr_return;
		message.blobs.Append(std::move(blob)) iferr_return;
	}
	return std::move(message);
}

} // namespace cyclesrender
