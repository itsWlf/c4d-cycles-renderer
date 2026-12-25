// SPDX-License-Identifier: Apache-2.0
// The thread that talks to the IPR's Blender, so that Cinema 4D's interface does not wait for its replies. Only
// deleting the worker waits: for the thread, and when Cinema 4D quits for an idle Blender's goodbye, both for a
// limited time (IprWorker::~IprWorker).

#ifndef CYCLESRENDER_IPR_WORKER_H__
#define CYCLESRENDER_IPR_WORKER_H__

#include "c4d.h"
#include "maxon/atomictypes.h"
#include "maxon/spinlock.h"

#include "../platform/shared_memory.h"
#include "../scene/scene_writer.h"
#include "../session/bridge_client.h"

namespace cyclesrender
{

/// What renders, as the IPR's Blender reported it in its reply to the last `settings` request
/// (protocol/protocol.md, "Settings"): not what was asked for. For the window's status line.
struct IprDeviceInfo
{
	maxon::Bool known = false;		///< a reply has come
	maxon::String engine;					///< Blender's engine identifier: CYCLES, BLENDER_EEVEE
	maxon::String device;					///< CPU or GPU (Cycles)
	maxon::String backend;				///< OPTIX, CUDA, ...; NONE on the CPU
	maxon::String devices;				///< the names of the devices in use, joined with ", "
	maxon::Int32 threads = 0;			///< the CPU threads Cycles uses
	maxon::String displayGpu;			///< the graphics card Blender draws with (and Eevee renders on)
};

/// Whether the IPR's Blender shades the whole scene through Open Shading Language because something in it needs that, and the
/// sentence that says why (protocol/protocol.md, "OSL scripts"). For the console and the window's status line.
struct IprOslInfo
{
	maxon::Bool on = false;
	maxon::String notice;					///< empty until Blender said something of it
};

/// One piece of work for the worker, done in the order posted.
struct IprTask
{
	enum class KIND
	{
		OPEN,			///< start Blender if it is not running
		REQUEST,	///< send `request`
		SCENE			///< send `scene`
	} MAXON_ENUM_LIST_CLASS(KIND);

	KIND kind = KIND::REQUEST;
	JsonWriter request;						///< for REQUEST: a request with its top-level object still open
	SceneWriter* scene = nullptr;	///< for SCENE; owned by the task
	/// For REQUEST: not 0, the reply is kept for IprWorker::TakeAnswer() under this number, and an error reply of
	/// the bridge is kept as the answer instead of ending the session (a request the user asked for, such as
	/// `save_blend`, may fail without the render failing).
	maxon::Int32 answer = 0;

	~IprTask() { DeleteObj(scene); }
};

//----------------------------------------------------------------------------------------
/// Owns the windowed Blender of the IPR. The main thread posts tasks and polls the results;
/// every request to Blender is sent from this thread. When a task fails, or Blender exits by
/// itself, the session is dropped, waiting tasks are discarded and HasFailed() reports why. When an OPEN
/// is among the waiting tasks, only what was posted before it is discarded and nothing is reported: that
/// start needs nothing of the session that ended.
//----------------------------------------------------------------------------------------
class IprWorker : public cinema::C4DThread
{
public:
	IprWorker();
	//----------------------------------------------------------------------------------------
	/// Ends the thread and Blender. An idle Blender is asked to quit and stopped if it does not answer
	/// (BridgeClient::Shutdown). One that still owes a reply, or any after GiveUpBlender(), is stopped at
	/// once, so a Blender that hangs does not hold the caller up.
	//----------------------------------------------------------------------------------------
	virtual ~IprWorker();
	/// The destructor is to stop Blender without asking it to quit: for a Blender that may hang. Call it
	/// right before deleting the worker, on the same thread.
	void GiveUpBlender() { _giveUp = true; }

	virtual void Main() override;
	virtual const cinema::Char* GetThreadName() override { return "CyclesRenderIPR"; }

	/// Queues a task; the worker takes ownership.
	void Post(IprTask* task);
	void PostRequest(const JsonWriter& request);
	/// Queues a request whose reply the main thread collects with TakeAnswer(@p answer) (IprTask::answer). One
	/// answer is kept at a time: a later one replaces an earlier one nobody took.
	void PostRequest(const JsonWriter& request, maxon::Int32 answer);
	//----------------------------------------------------------------------------------------
	/// The reply to the request posted with @p answer, once it has come: true, with @p reply its header (`ok` false
	/// with `error` for an error reply of the bridge), or with @p failure why there is none (the request could
	/// not be sent, the session ended meanwhile). The answer is handed over once.
	//----------------------------------------------------------------------------------------
	maxon::Bool TakeAnswer(maxon::Int32 answer, maxon::DataDictionary& reply, maxon::String& failure);

	/// Tasks posted and not finished yet. 0 means Blender has everything that was sent.
	maxon::Int32 GetPendingCount() const { return _pending.LoadRelaxed(); }

	/// How long the request in progress has been waiting for Blender's reply, in seconds; 0 while none is.
	/// (Starting Blender does not count: that has a time limit of its own, BridgeClient::Open.)
	maxon::Float64 GetWaitingSeconds();

	/// True after a failure, until ClearFailure(). @p message says what went wrong, for the user.
	maxon::Bool HasFailed(maxon::String& message);
	void ClearFailure();

	/// The running session: the token names its frame block. False while no Blender is open.
	maxon::Bool GetSession(maxon::String& token, maxon::Int& processId);

	/// Moves the warnings collected since the last call into @p warnings.
	void TakeWarnings(maxon::BaseArray<maxon::String>& warnings);

	/// What renders, from Blender's reply to the last `settings` request (IprDeviceInfo).
	IprDeviceInfo GetDeviceInfo();

	/// What Blender said last of Open Shading Language (IprOslInfo).
	IprOslInfo GetOslInfo();

	/// When the last `scene` request was answered by Blender (Unix seconds), for latency measurements.
	maxon::Float64 GetLastSceneAnswerTime();

	/// Totals since the worker started, for tests.
	maxon::Int32 GetSentSceneCount() const { return _scenesSent.LoadRelaxed(); }
	maxon::Int32 GetSentRequestCount() const { return _requestsSent.LoadRelaxed(); }

	/// Ends the Blender process at once, as a crash would. For tests.
	void KillBlenderForTest();

private:
	IprTask* Pop();
	maxon::Result<void> Run(IprTask& task);
	void Fail(const maxon::String& message);
	void DropSession();

	maxon::Spinlock _lock;								///< guards everything below except the atomics
	maxon::BaseArray<IprTask*> _queue;
	maxon::String _failure;
	maxon::Bool _failed = false;
	maxon::String _token;
	maxon::Int _processId = 0;
	maxon::BaseArray<maxon::String> _warnings;
	maxon::Float64 _sceneAnswerTime = 0.0;
	IprDeviceInfo _device;
	IprOslInfo _osl;
	maxon::Int32 _awaited = 0;						///< the number of the answer a request was posted for (PostRequest), 0: none
	maxon::Bool _answered = false;				///< it has come
	maxon::DataDictionary _answer;
	maxon::String _answerFailure;
	maxon::Float64 _waitingSince = 0.0;		///< when the request in progress was begun (seconds of maxon::TimeValue); 0: none is

	maxon::AtomicInt32 _pending;
	maxon::AtomicInt32 _scenesSent;
	maxon::AtomicInt32 _requestsSent;
	maxon::AtomicInt32 _killRequested;
	platform::Signal _wake;								///< raised when there is something to do
	maxon::Bool _giveUp = false;					///< GiveUpBlender(); used by the thread that deletes the worker only
	BridgeClient* _client = nullptr;			///< used by the worker thread only, and by the destructor once that has ended
};

} // namespace cyclesrender

#endif // CYCLESRENDER_IPR_WORKER_H__
