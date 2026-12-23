// SPDX-License-Identifier: Apache-2.0
// Frames of the bridge protocol (see protocol/protocol.md at the repository root).

#ifndef CYCLESRENDER_PROTOCOL_H__
#define CYCLESRENDER_PROTOCOL_H__

#include "c4d.h"
#include "maxon/datadictionary.h"
#include "maxon/timevalue.h"

#include "../platform/socket.h"

namespace cyclesrender
{

static const maxon::Int32 PROTOCOL_VERSION = 0;

/// One blob of a frame: raw bytes whose meaning the header describes.
using Blob = maxon::BaseArray<maxon::Char>;

//----------------------------------------------------------------------------------------
/// A received frame: the JSON header and the binary blobs that came with it.
//----------------------------------------------------------------------------------------
struct BridgeMessage
{
	maxon::DataDictionary header;
	maxon::BaseArray<Blob> blobs;
};

/// The blobs of an outgoing frame: views of memory the caller keeps alive during the call.
using BlobViews = maxon::Block<const maxon::Block<const maxon::Char>>;

/// Is told that an exchange with Blender still waits, on the thread that waits, about ten times a second. It must return
/// soon: a cancel is noticed only after it.
class ExchangeWatcher
{
public:
	virtual ~ExchangeWatcher() = default;
	virtual void Waiting() = 0;
};

//----------------------------------------------------------------------------------------
/// When an exchange with Blender is given up: once a thread is asked to end, once a time is over, or (as made by
/// default) never. Asked while a frame is sent and received, several times a second.
//----------------------------------------------------------------------------------------
struct ExchangeLimit
{
	ExchangeLimit() = default;

	/// @param[in] thread    Its break ends the exchange; may be nullptr.
	/// @param[in] patience  Seconds from now after which the exchange ends; 0: without a limit.
	ExchangeLimit(cinema::BaseThread* thread, maxon::Float64 patience);

	/// Whether the thread was asked to end.
	maxon::Bool IsCancelled() const { return cancel && cancel->TestBreak(); }

	/// Whether the time is over.
	maxon::Bool IsOver() const { return limited && maxon::TimeValue::GetTime() > deadline; }

	cinema::BaseThread* cancel = nullptr;	///< the thread whose break ends the exchange, or nullptr
	maxon::Bool limited = false;					///< whether deadline counts
	maxon::TimeValue deadline;						///< when the exchange ends
	ExchangeWatcher* watcher = nullptr;		///< told while the exchange waits, or nullptr
};

// The two calls below block until their frame is through or @p limit ends the wait: with maxon::OperationCancelledError
// after a break, with an error that says so when the time was over. The connection is of no more use then. One connection is
// for one thread at a time.

/// Sends one frame. @p headerJson is the header's text, a complete JSON object.
maxon::Result<void> WriteFrameText(platform::SocketHandle socket, const maxon::String& headerJson, const BlobViews& blobs = BlobViews(),
	const ExchangeLimit& limit = ExchangeLimit());

/// Receives one frame.
maxon::Result<BridgeMessage> ReadFrame(platform::SocketHandle socket, const ExchangeLimit& limit = ExchangeLimit());

} // namespace cyclesrender

#endif // CYCLESRENDER_PROTOCOL_H__
