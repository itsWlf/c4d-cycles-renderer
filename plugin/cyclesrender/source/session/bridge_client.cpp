// SPDX-License-Identifier: Apache-2.0
// The connection to one Blender (bridge_client.h): open, request and reply, shut down.

#include "c4d.h"
#include "maxon/atomictypes.h"

#include "../materials/baked_files.h"
#include "../prefs/settings.h"
#include "../version.h"
#include "bridge_client.h"
#include "capture.h"
#include "json.h"

namespace cyclesrender
{

// The plugin and the bridge are installed separately, so one can be updated without the
// other. That is harmless while both speak the same protocol version (the bridge refuses the
// hello otherwise), but worth a line in the console: a feature of the newer part may be missing.
static void NoteBridgeVersion(const maxon::DataDictionary& hello)
{
	// Clients are opened on render and worker threads. Should two of them get here at the same
	// moment the line appears twice, which does no harm.
	static maxon::AtomicBool noted;
	const maxon::String bridge = GetJsonString(hello, "bridge"_s);
	if (noted.Get() || bridge.IsEmpty() || bridge == maxon::String(CYCLESRENDER_VERSION))
		return;
	noted.Set(true);
	ApplicationOutput("Cycles Render: the bridge installed in Blender is version @, this plugin is version @. "
		"They work together, but installing both from the same release is recommended.", bridge, maxon::String(CYCLESRENDER_VERSION));
}

// How long Shutdown() waits for Blender's answer before it stops Blender. An idle Blender answers within milliseconds;
// one that is busy with a request, or hangs, would otherwise keep the caller waiting for as long as it likes, and one
// caller is Cinema 4D's quit.
static const maxon::Float64 SHUTDOWN_REPLY_SECONDS = 5.0;

BridgeClient::~BridgeClient()
{
	platform::SocketClose(_socket);
	_socket = platform::NO_SOCKET;
	// Blender ends here (if Shutdown() has not ended it already), and with it every hold it had
	// on baked files.
	_process.Kill();
	ForgetBakedFileClient(this);
}

maxon::Result<void> BridgeClient::Open(BRIDGEMODE mode)
{
	iferr_scope;

	_process.Start(mode) iferr_return;

	_socket = platform::SocketConnectLocal(static_cast<unsigned short>(_process.GetPort()));
	if (_socket == platform::NO_SOCKET)
		return maxon::IllegalStateError(MAXON_SOURCE_LOCATION, "Could not connect to the bridge in Blender."_s);

	maxon::DataDictionary hello;
	hello.Set("op"_s, "hello"_s) iferr_return;
	hello.Set("token"_s, _process.GetToken()) iferr_return;
	hello.Set("protocol"_s, maxon::Int64(PROTOCOL_VERSION)) iferr_return;
	hello.Set("client"_s, "cyclesrender"_s) iferr_return;
	BridgeMessage reply = Request(std::move(hello)) iferr_return;
	_hello = reply.header;
	NoteBridgeVersion(_hello);

	// "5.2.3 LTS": the numbers before the first space.
	_blenderVersionText = GetJsonString(_hello, "blender"_s);
	maxon::Int32 numbers[3] = { 0, 0, 0 };
	maxon::Int index = 0;
	for (maxon::Int i = 0; i < _blenderVersionText.GetLength() && index < 3; ++i)
	{
		const maxon::Utf32Char c = _blenderVersionText[i];
		if (c >= '0' && c <= '9')
			numbers[index] = numbers[index] * 10 + maxon::Int32(c - '0');
		else if (c == '.')
			++index;
		else
			break;
	}
	_blenderVersion = BlenderVersionCode(numbers[0], numbers[1]);
	NoteBlenderVersion(GetBlenderPathOrDetect(), numbers[0], numbers[1], numbers[2], _blenderVersionText);
	return maxon::OK;
}

maxon::Result<BridgeMessage> BridgeClient::Request(maxon::DataDictionary header, const BlobViews& blobs)
{
	iferr_scope;

	if (_socket == platform::NO_SOCKET)
		return maxon::IllegalStateError(MAXON_SOURCE_LOCATION, "Not connected to Blender."_s);

	const maxon::Int64 id = _nextId++;
	header.Set("id"_s, id) iferr_return;
	WriteFrame(_socket, header, blobs) iferr_return;
	return AwaitReply(id, nullptr);
}

maxon::Result<BridgeMessage> BridgeClient::Request(JsonWriter& header, const BlobViews& blobs, cinema::BaseThread* cancel, maxon::Bool errorReplies)
{
	iferr_scope;

	if (_socket == platform::NO_SOCKET)
		return maxon::IllegalStateError(MAXON_SOURCE_LOCATION, "Not connected to Blender."_s);

	const maxon::Int64 id = _nextId++;
	header.Int("id", id);
	header.EndObject();
	if (IsCapturing())
	{
		maxon::String lengths;
		for (const maxon::Block<const maxon::Char>& blob : blobs)
			lengths += (lengths.IsEmpty() ? ""_s : ","_s) + maxon::String::IntToString(blob.GetCount());
		Capture("request", header.GetText() + " blobs=["_s + lengths + "]"_s);
	}
	WriteFrameText(_socket, header.GetText(), blobs) iferr_return;
	BridgeMessage reply = AwaitReply(id, cancel, errorReplies) iferr_return;
	if (IsCapturing())
	{
		const maxon::Result<maxon::String> text = WriteJson(reply.header);
		Capture("reply", text == maxon::OK ? text.GetValue() : "(could not be written as text)"_s);
	}
	return std::move(reply);
}

maxon::Result<BridgeMessage> BridgeClient::AwaitReply(maxon::Int64 id, cinema::BaseThread* cancel, maxon::Bool errorReplies, maxon::Float64 patience)
{
	iferr_scope;

	const maxon::TimeValue deadline = maxon::TimeValue::GetTime() + maxon::Seconds(patience);
	while (true)
	{
		if (cancel || patience > 0.0)
		{
			// Wake up regularly so a cancelled render does not wait for Blender to finish, and a wait with a limit ends.
			while (!platform::SocketWaitReadable(_socket, 100))
			{
				if (cancel && cancel->TestBreak())
				{
					_abandoned = true;
					return maxon::OperationCancelledError(MAXON_SOURCE_LOCATION);
				}
				if (patience > 0.0 && maxon::TimeValue::GetTime() > deadline)
					return maxon::IllegalStateError(MAXON_SOURCE_LOCATION, "Blender did not answer in time."_s);
			}
		}

		BridgeMessage message = ReadFrame(_socket) iferr_return;
		if (GetJsonString(message.header, "op"_s) != "reply"_s || GetJsonInt(message.header, "id"_s, -1) != id)
			continue; // An event, or a reply to something else: not handled yet.

		if (!GetJsonBool(message.header, "ok"_s, false) && !errorReplies)
		{
			maxon::String code = "unknown"_s;
			maxon::String text;
			maxon::Result<maxon::DataDictionary> error = message.header.Get<maxon::DataDictionary>("error"_s);
			if (error == maxon::OK)
			{
				code = GetJsonString(error.GetValue(), "code"_s);
				text = GetJsonString(error.GetValue(), "message"_s);
			}
			return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, FormatString("Blender bridge error (@): @", code, text));
		}
		return std::move(message);
	}
}

maxon::Result<void> BridgeClient::AskToQuit()
{
	iferr_scope;

	if (_socket == platform::NO_SOCKET)
		return maxon::IllegalStateError(MAXON_SOURCE_LOCATION, "Not connected to Blender."_s);
	// After a cancelled wait Blender may still be at work on that request, and its reply lies ahead of anything it
	// would answer now.
	if (_abandoned)
		return maxon::IllegalStateError(MAXON_SOURCE_LOCATION, "The wait for Blender's last reply was cancelled."_s);

	maxon::DataDictionary request;
	request.Set("op"_s, "shutdown"_s) iferr_return;
	const maxon::Int64 id = _nextId++;
	request.Set("id"_s, id) iferr_return;
	WriteFrame(_socket, request, BlobViews()) iferr_return;
	AwaitReply(id, nullptr, false, SHUTDOWN_REPLY_SECONDS) iferr_return;
	return maxon::OK;
}

maxon::Result<maxon::Int> BridgeClient::Shutdown()
{
	iferr_scope;

	iferr (AskToQuit())
	{
		// Not asked, or no answer in time: Blender is stopped here as the destructor would stop it.
		platform::SocketClose(_socket);
		_socket = platform::NO_SOCKET;
		_process.Kill();
		return err;
	}

	platform::SocketClose(_socket);
	_socket = platform::NO_SOCKET;
	return _process.WaitForExit(20.0);
}

} // namespace cyclesrender
