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
/// calling thread blocks until the reply has arrived, so long work belongs on a worker or render
/// thread; a caller on the main thread gives Request() a patience. For one thread at a time.
/// Destroying the client kills Blender if Shutdown() was not called, which is also how a running
/// render is cancelled.
//----------------------------------------------------------------------------------------
class BridgeClient
{
	MAXON_DISALLOW_COPY_AND_ASSIGN(BridgeClient);

public:
	BridgeClient() = default;
	~BridgeClient();

	/// Starts Blender, connects and says hello. @p cancel, when given, is tested while Blender starts and while the
	/// hello is awaited: a cancelled start returns maxon::OperationCancelledError and ends that Blender. So does, with
	/// an error, a start that takes too long: GetBlenderStartLimit() seconds (prefs/settings.h) until the bridge listens,
	/// half as many for the hello.
	maxon::Result<void> Open(BRIDGEMODE mode, cinema::BaseThread* cancel = nullptr);

	/// Sends one request and waits for its reply, without a limit. An error reply from the bridge is
	/// returned as an error carrying the bridge's message.
	maxon::Result<BridgeMessage> Request(maxon::DataDictionary header, const BlobViews& blobs = BlobViews());

	/// The same for a header written with JsonWriter. Pass the writer with its top-level
	/// object still open: the request id is added and the object closed here.
	/// When @p cancel is given it is tested while waiting, and a cancelled wait returns
	/// maxon::OperationCancelledError; the connection is unusable afterwards: later requests are
	/// refused, and Shutdown() stops Blender at once.
	/// With @p patience above 0 the exchange ends after that many seconds with an error, and the connection is
	/// unusable as after a cancelled wait. 0 waits without a limit.
	/// With @p errorReplies an error reply of the bridge is returned as the message it is (`ok` false, `error`
	/// with its code and message) instead of as an error: the connection stays usable after one.
	/// @p watcher, when given, is told while the reply is awaited.
	maxon::Result<BridgeMessage> Request(JsonWriter& header, const BlobViews& blobs = BlobViews(), cinema::BaseThread* cancel = nullptr,
		maxon::Bool errorReplies = false, maxon::Float64 patience = 0.0, ExchangeWatcher* watcher = nullptr);

	/// Asks the bridge to quit, waits for Blender to exit and returns its exit code. A Blender that does not answer
	/// within a few seconds (it is busy with a request, or hangs), or whose connection an unfinished request left
	/// unusable, is stopped at once instead, with an error; so is one that answers and has not ended 20 s later.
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

	/// Ends Blender at once without closing the session, as a crash would: a request another thread waits for returns with
	/// an error. May be called from another thread than the one that uses the client (the material previews do when
	/// Cinema 4D quits); also for tests.
	void KillBlender() { _process.Kill(); }

private:
	/// Starts Blender, connects and says hello, for Open(), which cleans up when this fails.
	maxon::Result<void> Connect(BRIDGEMODE mode, cinema::BaseThread* cancel);
	/// Sends the request @p id, whose header is @p header with that id in it, and waits for its reply until @p limit
	/// ends the wait.
	maxon::Result<BridgeMessage> Exchange(maxon::Int64 id, const maxon::String& header, const BlobViews& blobs, const ExchangeLimit& limit,
		maxon::Bool errorReplies);
	/// Sends the shutdown request and waits, for a limited time, for its reply.
	maxon::Result<void> AskToQuit();

	BlenderProcess _process;
	platform::SocketHandle _socket = platform::NO_SOCKET;
	maxon::Int64 _nextId = 1;
	maxon::Bool _abandoned = false;		///< a request ended before its whole reply had come: the rest may still come, so nothing more is asked
	maxon::DataDictionary _hello;
	maxon::Int32 _blenderVersion = 0;
	maxon::String _blenderVersionText;
};

} // namespace cyclesrender

#endif // CYCLESRENDER_BRIDGE_CLIENT_H__
