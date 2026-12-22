// SPDX-License-Identifier: Apache-2.0
// The plugin's connection to one Blender: launch, authenticate, request/reply, shut down.

#ifndef CYCLESRENDER_BRIDGE_CLIENT_H__
#define CYCLESRENDER_BRIDGE_CLIENT_H__

#include "c4d.h"

#include "blender_process.h"
#include "json_writer.h"
#include "protocol.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
/// Owns one Blender process and the socket to its bridge. Requests are synchronous: the
/// calling thread blocks until the reply has arrived, so use it from a worker or render
/// thread. Destroying the client kills Blender if Shutdown() was not called, which is also
/// how a running render is cancelled.
//----------------------------------------------------------------------------------------
class BridgeClient
{
	MAXON_DISALLOW_COPY_AND_ASSIGN(BridgeClient);

public:
	BridgeClient() = default;
	~BridgeClient();

	/// Starts Blender, connects and says hello.
	maxon::Result<void> Open(BRIDGEMODE mode);

	/// Sends one request and waits for its reply. An error reply from the bridge is returned
	/// as an error carrying the bridge's message.
	maxon::Result<BridgeMessage> Request(maxon::DataDictionary header, const BlobViews& blobs = BlobViews());

	/// The same for a header written with JsonWriter. Pass the writer with its top-level
	/// object still open: the request id is added and the object closed here.
	/// When @p cancel is given it is tested while waiting, and a cancelled wait returns
	/// maxon::OperationCancelledError; the connection is unusable afterwards.
	/// With @p errorReplies an error reply of the bridge is returned as the message it is (`ok` false, `error`
	/// with its code and message) instead of as an error: the connection stays usable after one.
	maxon::Result<BridgeMessage> Request(JsonWriter& header, const BlobViews& blobs = BlobViews(), cinema::BaseThread* cancel = nullptr,
		maxon::Bool errorReplies = false);

	/// Asks the bridge to quit, waits for Blender to exit and returns its exit code. A Blender that does not answer
	/// within a few seconds (it is busy with a request, or hangs), or whose connection a cancelled wait left unusable,
	/// is stopped at once instead, with an error: the caller never waits for longer than that.
	maxon::Result<maxon::Int> Shutdown();

	/// What the bridge reported about itself in its hello reply (version, mode, devices).
	const maxon::DataDictionary& GetHello() const { return _hello; }

	/// The version of the Blender at the other end, from its hello, as BlenderVersionCode()
	/// (major * 100 + minor, blender_install.h); 0 before Open().
	maxon::Int32 GetBlenderVersion() const { return _blenderVersion; }

	/// The same as Blender writes it ("5.2.3 LTS"); empty before Open().
	const maxon::String& GetBlenderVersionText() const { return _blenderVersionText; }

	/// The secret of this launch; it also names the shared-memory frame block.
	const maxon::String& GetToken() const { return _process.GetToken(); }

	/// The process id of Blender, 0 before Open().
	maxon::Int GetProcessId() const { return _process.GetProcessId(); }

	/// False once Blender has exited, whatever the reason.
	maxon::Bool IsAlive() const { return _process.IsRunning(); }

	/// Ends Blender at once without closing the session, as a crash would. For tests.
	void KillBlender() { _process.Kill(); }

private:
	/// @param[in] patience  Seconds to wait for the reply before giving up with an error; 0: without a limit.
	maxon::Result<BridgeMessage> AwaitReply(maxon::Int64 id, cinema::BaseThread* cancel, maxon::Bool errorReplies = false, maxon::Float64 patience = 0.0);
	/// Sends the shutdown request and waits, for a limited time, for its reply.
	maxon::Result<void> AskToQuit();

	BlenderProcess _process;
	platform::SocketHandle _socket = platform::NO_SOCKET;
	maxon::Int64 _nextId = 1;
	maxon::Bool _abandoned = false;		///< a wait was cancelled: the reply, or part of it, may still come, so nothing more is asked
	maxon::DataDictionary _hello;
	maxon::Int32 _blenderVersion = 0;
	maxon::String _blenderVersionText;
};

} // namespace cyclesrender

#endif // CYCLESRENDER_BRIDGE_CLIENT_H__
