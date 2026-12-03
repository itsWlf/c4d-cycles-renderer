// SPDX-License-Identifier: Apache-2.0
// The worker thread that owns one windowed Blender and sends every request to it
// (ipr_worker.h).

#include "c4d.h"

#include "../platform/shared_memory.h"
#include "../session/json.h"
#include "ipr_trace.h"
#include "ipr_worker.h"

namespace cyclesrender
{

// How long the idle worker sleeps before it checks again that Blender is still alive.
static const int IDLE_MILLISECONDS = 20;

IprWorker::IprWorker()
{
	platform::SignalCreate(nullptr, _wake);
}

IprWorker::~IprWorker()
{
	// Ends the thread; a request in flight notices the break and returns.
	End(true);

	if (_client)
	{
		iferr (_client->Shutdown())
		{
			// Destroying the client below stops Blender in any case.
		}
		DeleteObj(_client);
	}
	for (IprTask*& task : _queue)
		DeleteObj(task);
	platform::SignalClose(_wake);
}

void IprWorker::Post(IprTask* task)
{
	if (!task)
		return;
	maxon::ScopedLock guard(_lock);
	iferr (_queue.Append(task))
	{
		DeleteObj(task);
		return;
	}
	_pending.SwapIncrement();
	platform::SignalSet(_wake);
}

void IprWorker::PostRequest(const JsonWriter& request)
{
	iferr (IprTask* const task = NewObj(IprTask))
		return;
	task->kind = IprTask::KIND::REQUEST;
	task->request = request;
	Post(task);
}

void IprWorker::PostRequest(const JsonWriter& request, maxon::Int32 answer)
{
	iferr (IprTask* const task = NewObj(IprTask))
		return;
	task->kind = IprTask::KIND::REQUEST;
	task->request = request;
	task->answer = answer;
	{
		maxon::ScopedLock guard(_lock);
		_awaited = answer;
		_answered = false;
		_answer = maxon::DataDictionary();
		_answerFailure = maxon::String();
	}
	Post(task);
}

maxon::Bool IprWorker::TakeAnswer(maxon::Int32 answer, maxon::DataDictionary& reply, maxon::String& failure)
{
	maxon::ScopedLock guard(_lock);
	if (answer == 0 || _awaited != answer || !_answered)
		return false;
	reply = _answer;
	failure = _answerFailure;
	_awaited = 0;
	_answered = false;
	_answer = maxon::DataDictionary();
	_answerFailure = maxon::String();
	return true;
}

IprTask* IprWorker::Pop()
{
	maxon::ScopedLock guard(_lock);
	if (_queue.IsEmpty())
		return nullptr;
	IprTask* const task = _queue[0];
	_queue.Erase(0) iferr_ignore("Erasing the first of a non-empty array cannot fail.");
	return task;
}

maxon::Bool IprWorker::HasFailed(maxon::String& message)
{
	maxon::ScopedLock guard(_lock);
	if (_failed)
		message = _failure;
	return _failed;
}

void IprWorker::ClearFailure()
{
	maxon::ScopedLock guard(_lock);
	_failed = false;
	_failure = maxon::String();
}

maxon::Bool IprWorker::GetSession(maxon::String& token, maxon::Int& processId)
{
	maxon::ScopedLock guard(_lock);
	if (_token.IsEmpty())
		return false;
	token = _token;
	processId = _processId;
	return true;
}

void IprWorker::TakeWarnings(maxon::BaseArray<maxon::String>& warnings)
{
	maxon::ScopedLock guard(_lock);
	warnings = std::move(_warnings);
	_warnings.Reset();
}

IprDeviceInfo IprWorker::GetDeviceInfo()
{
	maxon::ScopedLock guard(_lock);
	return _device;
}

maxon::Float64 IprWorker::GetLastSceneAnswerTime()
{
	maxon::ScopedLock guard(_lock);
	return _sceneAnswerTime;
}

void IprWorker::KillBlenderForTest()
{
	_killRequested.Set(1);
	platform::SignalSet(_wake);
}

void IprWorker::DropSession()
{
	DeleteObj(_client);	// kills Blender if it still runs
	maxon::ScopedLock guard(_lock);
	_token = maxon::String();
	_processId = 0;
	_device = IprDeviceInfo();
}

void IprWorker::Fail(const maxon::String& message)
{
	DropSession();

	maxon::ScopedLock guard(_lock);
	_failed = true;
	_failure = message;
	// A request whose answer is awaited gets none: say why.
	if (_awaited != 0 && !_answered)
	{
		_answerFailure = message;
		_answered = true;
	}
	for (IprTask*& task : _queue)
	{
		DeleteObj(task);
		_pending.SwapDecrement();
	}
	_queue.Reset();
}

maxon::Result<void> IprWorker::Run(IprTask& task)
{
	iferr_scope;

	switch (task.kind)
	{
		case IprTask::KIND::OPEN:
		{
			if (_client)
				return maxon::OK;
			_client = NewObj(BridgeClient) iferr_return;
			iferr (_client->Open(BRIDGEMODE::VIEWPORT))
			{
				// Without this the failure would look like a Blender that had stopped (Main() reads a client
				// that is not alive so), and the IPR would say "Blender has stopped unexpectedly." whatever
				// the reason was: no Blender selected, none at that path, not supported.
				DeleteObj(_client);
				return err;
			}
			maxon::ScopedLock guard(_lock);
			_token = _client->GetToken();
			_processId = _client->GetProcessId();
			return maxon::OK;
		}
		case IprTask::KIND::CLOSE:
		{
			if (!_client)
				return maxon::OK;
			iferr (_client->Shutdown())
			{
				// Dropping the session below stops Blender in any case.
			}
			DropSession();
			return maxon::OK;
		}
		case IprTask::KIND::REQUEST:
		{
			// Without a session there is nobody to tell; the failure that ended it was reported.
			if (!_client)
			{
				maxon::ScopedLock guard(_lock);
				if (task.answer != 0 && _awaited == task.answer && !_answered)
				{
					_answerFailure = "Blender is not running."_s;
					_answered = true;
				}
				return maxon::OK;
			}
			const BridgeMessage reply = _client->Request(task.request, BlobViews(), Get(), task.answer != 0) iferr_return;
			_requestsSent.SwapIncrement();
			if (task.answer != 0)
			{
				// The caller reads the whole reply, its warnings included (IprController::ExportBlendFile).
				maxon::ScopedLock guard(_lock);
				if (_awaited == task.answer)
				{
					_answer = reply.header;
					_answered = true;
				}
				return maxon::OK;
			}
			// What Blender could not honour (a `settings` request: a GPU it does not have, an option it lacks)
			// is said in the console like a scene's warnings, so that a GPU render that fell back to the CPU
			// says so in the IPR too.
			const maxon::BaseArray<maxon::String> warnings = GetJsonStrings(reply.header, "warnings"_s);
			maxon::ScopedLock guard(_lock);
			for (const maxon::String& warning : warnings)
			{
				_warnings.Append(warning) iferr_return;
			}
			// The reply to `settings` says what renders.
			if (GetJsonString(reply.header, "device"_s).IsPopulated())
			{
				_device.known = true;
				_device.engine = GetJsonString(reply.header, "engine"_s);
				_device.device = GetJsonString(reply.header, "device"_s);
				_device.backend = GetJsonString(reply.header, "device_type"_s);
				_device.threads = maxon::Int32(GetJsonInt(reply.header, "threads"_s, 0));
				_device.displayGpu = GetJsonString(reply.header, "display_gpu"_s);
				_device.devices = maxon::String();
				for (const maxon::String& name : GetJsonStrings(reply.header, "devices"_s))
					_device.devices += (_device.devices.IsEmpty() ? ""_s : ", "_s) + name;
			}
			return maxon::OK;
		}
		case IprTask::KIND::SCENE:
		{
			if (!_client || !task.scene)
				return maxon::OK;
			task.scene->Send(*_client, Get()) iferr_return;
			_scenesSent.SwapIncrement();
			maxon::ScopedLock guard(_lock);
			_sceneAnswerTime = platform::UnixTime();
			for (const maxon::String& warning : task.scene->GetWarnings())
			{
				_warnings.Append(warning) iferr_return;
			}
			return maxon::OK;
		}
	}
	return maxon::OK;
}

void IprWorker::Main()
{
	while (!TestBreak())
	{
		if (_killRequested.Swap(0) != 0 && _client)
			_client->KillBlender();	// the lines below then find a session whose Blender is gone

		IprTask* task = Pop();
		if (!task)
		{
			if (_client && !_client->IsAlive())
				Fail("Blender has stopped unexpectedly."_s);
			platform::SignalWait(_wake, IDLE_MILLISECONDS);
			continue;
		}

		iferr (Run(*task))
		{
			if (!TestBreak())
			{
				const maxon::Bool blenderGone = _client && !_client->IsAlive();
				Fail(blenderGone ? "Blender has stopped unexpectedly."_s : err.GetMessage());
			}
		}
		TraceIpr("answered", task->kind == IprTask::KIND::SCENE ? 2.0 : task->kind == IprTask::KIND::REQUEST ? 1.0 : 0.0);
		DeleteObj(task);
		_pending.SwapDecrement();
	}
}

} // namespace cyclesrender
