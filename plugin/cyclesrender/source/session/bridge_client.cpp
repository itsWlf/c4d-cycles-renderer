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
// other. That is harmless while both speak the same protocol version (BlenderProcess::Start refuses
// the bridge otherwise), but worth a line in the console: a feature of the newer part may be missing.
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

// How long Blender may take to end after it said it will: it frees the scene and the graphics card's memory first.
static const maxon::Float64 EXIT_SECONDS = 20.0;

BridgeClient::~BridgeClient()
{
	platform::SocketClose(_socket);
	_socket = platform::NO_SOCKET;
	// Blender ends here (if Shutdown() has not ended it already), and with it every hold it had
	// on baked files.
	_process.Kill();
	ForgetBakedFileClient(this);
}

maxon::Result<void> BridgeClient::Open(BRIDGEMODE mode, cinema::BaseThread* cancel)
{
	iferr_scope;

	iferr (Connect(mode, cancel))
	{
		// Cancelled, too slow or refused: that Blender serves nobody.
		platform::SocketClose(_socket);
		_socket = platform::NO_SOCKET;
		_process.Kill();
		return err;
	}
	return maxon::OK;
}

maxon::Result<void> BridgeClient::Connect(BRIDGEMODE mode, cinema::BaseThread* cancel)
{
	iferr_scope;

	_process.Start(mode, cancel) iferr_return;

	_socket = platform::SocketConnectLocal(static_cast<unsigned short>(_process.GetPort()));
	if (_socket == platform::NO_SOCKET)
		return maxon::IllegalStateError(MAXON_SOURCE_LOCATION, "Could not connect to the bridge in Blender."_s);

	maxon::DataDictionary hello;
	hello.Set("op"_s, "hello"_s) iferr_return;
	hello.Set("token"_s, _process.GetToken()) iferr_return;
	hello.Set("protocol"_s, maxon::Int64(PROTOCOL_VERSION)) iferr_return;
	hello.Set("client"_s, "cyclesrender"_s) iferr_return;
	const maxon::Int64 id = _nextId++;
	hello.Set("id"_s, id) iferr_return;
	const maxon::String text = WriteJson(hello) iferr_return;
	// The bridge listens before Blender's own loop runs, and a windowed Blender makes its window and asks for the render devices
	// before it answers: half as long again as the start may take (30 s by default).
	const ExchangeLimit limit(cancel, maxon::Max(maxon::Float64(GetBlenderStartLimit()) * 0.5, maxon::Float64(BLENDER_START_LIMIT_MIN)));
	BridgeMessage reply;
	iferr (reply = Exchange(id, text, BlobViews(), limit, false))
	{
		if (!limit.IsCancelled() && limit.IsOver())
			return maxon::IllegalStateError(MAXON_SOURCE_LOCATION, BlenderTooSlowText());
		return err;
	}
	_hello = reply.header;
	NoteBridgeVersion(_hello);

	// "5.2.3 LTS": the numbers before the first space.
	_blenderVersionText = GetJsonString(_hello, "blender"_s);
	maxon::Int32 numbers[3] = { 0, 0, 0 };
	maxon::Int index = 0;
	for (maxon::Int i = 0; i < _blenderVersionText.GetLength() && index < 3; ++i)
	{
		const maxon::Utf32Char c = _blenderVersionText[i];
		if (c >= '0' && c <= '9' && numbers[index] < 10000)	// (more digits are no version, and would overflow)
			numbers[index] = numbers[index] * 10 + maxon::Int32(c - '0');
		else if (c == '.')
			++index;
		else
			break;
	}
	_blenderVersion = BlenderVersionCode(numbers[0], numbers[1]);
	NoteBlenderVersion(_process.GetExecutable(), numbers[0], numbers[1], numbers[2], _blenderVersionText);
	return maxon::OK;
}

maxon::Result<BridgeMessage> BridgeClient::Request(maxon::DataDictionary header, const BlobViews& blobs)
{
	iferr_scope;

	const maxon::Int64 id = _nextId++;
	header.Set("id"_s, id) iferr_return;
	const maxon::String text = WriteJson(header) iferr_return;
	return Exchange(id, text, blobs, ExchangeLimit(), false);
}

maxon::Result<BridgeMessage> BridgeClient::Request(JsonWriter& header, const BlobViews& blobs, cinema::BaseThread* cancel, maxon::Bool errorReplies,
	maxon::Float64 patience, ExchangeWatcher* watcher)
{
	iferr_scope;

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
	ExchangeLimit limit(cancel, patience);
	limit.watcher = watcher;
	BridgeMessage reply = Exchange(id, header.GetText(), blobs, limit, errorReplies) iferr_return;
	if (IsCapturing())
	{
		const maxon::Result<maxon::String> text = WriteJson(reply.header);
		Capture("reply", text == maxon::OK ? text.GetValue() : "(could not be written as text)"_s);
	}
	return std::move(reply);
}

maxon::Result<BridgeMessage> BridgeClient::Exchange(maxon::Int64 id, const maxon::String& header, const BlobViews& blobs, const ExchangeLimit& limit,
	maxon::Bool errorReplies)
{
	iferr_scope;

	if (_socket == platform::NO_SOCKET)
		return maxon::IllegalStateError(MAXON_SOURCE_LOCATION, "Not connected to Blender."_s);
	// After an exchange that ended early Blender may still be at work on that request, and its reply, or the rest of a
	// frame, lies ahead of anything it would answer now.
	if (_abandoned)
		return maxon::IllegalStateError(MAXON_SOURCE_LOCATION, "Blender's last reply was not waited for: the connection cannot be used any more."_s);

	// Every way out before the whole reply is here leaves it set.
	_abandoned = true;
	WriteFrameText(_socket, header, blobs, limit) iferr_return;
	while (true)
	{
		BridgeMessage message = ReadFrame(_socket, limit) iferr_return;
		if (GetJsonString(message.header, "op"_s) != "reply"_s || GetJsonInt(message.header, "id"_s, -1) != id)
			continue; // An event, or a reply to something else: not handled yet.
		_abandoned = false;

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

	maxon::DataDictionary request;
	request.Set("op"_s, "shutdown"_s) iferr_return;
	const maxon::Int64 id = _nextId++;
	request.Set("id"_s, id) iferr_return;
	const maxon::String text = WriteJson(request) iferr_return;
	Exchange(id, text, BlobViews(), ExchangeLimit(nullptr, SHUTDOWN_REPLY_SECONDS), false) iferr_return;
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
	return _process.WaitForExit(EXIT_SECONDS);
}

} // namespace cyclesrender
