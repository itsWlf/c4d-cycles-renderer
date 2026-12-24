// SPDX-License-Identifier: Apache-2.0
// Development only: the gestures and commands of the node graph panel, played by code on a real Cycles material from the hit test on
// (GraphCanvas::Play), each looked at in the graph read anew. What is not tried here: the mouse, the keyboard and the menus themselves.

#ifndef CYCLESRENDER_PANEL_CHECKS_H__
#define CYCLESRENDER_PANEL_CHECKS_H__

#include "c4d.h"
#include "maxon/delegate.h"

#include "../session/json_writer.h"
#include "graph_canvas.h"

namespace cyclesrender
{

class MaterialGraph;

// The measurement's own tools (panel_measurement.cpp).
void DrawNow(GraphCanvas& canvas);
void SavePicture(GraphCanvas& canvas, const maxon::String& folder, const maxon::String& name);

//----------------------------------------------------------------------------------------
/// The checks: each names what it looked at and what came out.
//----------------------------------------------------------------------------------------
class GestureCheck
{
	MAXON_DISALLOW_COPY_AND_ASSIGN(GestureCheck);

public:
	GestureCheck(GraphCanvas& shown, const maxon::String& pictures, JsonWriter& writer) : canvas(shown), folder(pictures), json(writer) { }

	void Expect(const maxon::Char* name, maxon::Bool good, const maxon::String& detail = maxon::String());

	/// The row called @p id of the node titled @p title.
	RowRef Find(const maxon::Char* title, const maxon::Char* id) const;
	/// Whether a wire goes from the output to the input, both named by title and id.
	maxon::Bool IsWired(const maxon::Char* from, const maxon::Char* output, const maxon::Char* to, const maxon::Char* input) const;

	/// Presses at (@p x, @p y) and drags by steps to (@p toX, @p toY).
	void Drag(cinema::Int32 channel, cinema::Int32 x, cinema::Int32 y, cinema::Int32 toX, cinema::Int32 toY, cinema::Int32 qualifier = 0, maxon::Bool escape = false);
	/// Presses at the place of @p from and goes over @p way one after the other, with the keys of each.
	struct Stop
	{
		GraphCanvas::PLACE place = GraphCanvas::PLACE::ROW;
		RowRef row;
		cinema::Int32 qualifier = 0;
		cinema::Int32 dx = 0;		///< beside the place, in pixels
		cinema::Int32 dy = 0;
	};
	void Travel(cinema::Int32 channel, const Stop& from, const maxon::BaseArray<Stop>& way, maxon::Bool escape = false);
	void Click(cinema::Int32 x, cinema::Int32 y, cinema::Int32 qualifier = 0, maxon::Bool twice = false);
	void ClickOn(GraphCanvas::PLACE place, const RowRef& ref, cinema::Int32 qualifier = 0, maxon::Bool twice = false);
	void Key(cinema::Int32 key);

	/// Undoes or redoes one step of the document.
	void Step(cinema::BaseDocument* doc, maxon::Bool undo);
	void Place(GraphCanvas::PLACE place, const RowRef& ref, cinema::Int32& x, cinema::Int32& y) const { canvas.GetPlace(place, ref, x, y); }

	//----------------------------------------------------------------------------------------
	/// An edit: runs @p gesture, asks @p verify, then checks that one undo brings exactly the graph from before and one redo the one from
	/// after (places, sizes, sections, values, wires).
	//----------------------------------------------------------------------------------------
	void Edit(const maxon::Char* name, const maxon::Delegate<void()>& gesture, const maxon::Delegate<maxon::Bool()>& verify);

	/// Everything of the graph shown that an edit can change, as text.
	maxon::String GetFingerprint() const;

	GraphCanvas& canvas;
	const maxon::String folder;
	JsonWriter& json;
};

/// A new material as the active one, shown in the canvas, with a few wired nodes around its shader.
maxon::Result<MaterialGraph*> MakeMaterial(GestureCheck& check, const maxon::String& name);

/// The first checks: moving, a slider, wires, the selection, the view, the graph changed by others.
maxon::Result<void> CheckGestures(GestureCheck& check, const maxon::Delegate<void()>& follow);

/// Sizes, copies, lines, chains, several values, the arrow keys, menus, folders, typed values, drops, the solo.
maxon::Result<void> CheckCommands(GestureCheck& check, const maxon::Delegate<void()>& follow);

/// The width of nodes: both edges, how far it goes, the rows, what keeps it.
maxon::Result<void> CheckWidths(GestureCheck& check);

/// The buttons above a node stay while the mouse goes up to them.
maxon::Result<void> CheckHover(GestureCheck& check);

/// The panel beside Cinema 4D's Standard renderer and Redshift: shown by the window itself, a value, a wire, a node.
maxon::Result<void> CheckRenderers(GestureCheck& check, const maxon::Delegate<void()>& follow);

/// The OSL Script node: rows from its script, its button, a script that changes. Starts a Blender.
maxon::Result<void> CheckOslScript(GestureCheck& check);

/// The active output, drop-downs, and folders from the inside: their button, the names at the top, their inputs and outputs.
maxon::Result<void> CheckFolderInside(GestureCheck& check);

//----------------------------------------------------------------------------------------
/// How long the steps of a slider's drag take: with the material shown nowhere else, on its page in the Attribute Manager, and with the
/// live render; each with every step stored, as it was, and as it is now. Over several ticks.
//----------------------------------------------------------------------------------------
class SliderCheck
{
	MAXON_DISALLOW_COPY_AND_ASSIGN(SliderCheck);

public:
	explicit SliderCheck(GestureCheck& check) : _check(check) { }

	/// The next step. False: there is none.
	maxon::Bool Next(const maxon::Delegate<void()>& follow);

private:
	void Measure(const maxon::Char* situation);

	GestureCheck& _check;
	maxon::Int _step = 0;
	maxon::Int _wait = 0;
	maxon::Int _since = 0;
};

//----------------------------------------------------------------------------------------
/// A session as by hand: hundreds of mixed edits, some at each tick of the window's timer, with pauses, while the window follows the active
/// material and fetches its picture, and Cinema 4D's managers show the material and have its thumbnail rendered. What is damaged on the
/// way shows as a crash or as "Damaged block" in the console, which whoever started the run looks for.
//----------------------------------------------------------------------------------------
class SessionCheck
{
	MAXON_DISALLOW_COPY_AND_ASSIGN(SessionCheck);

public:
	explicit SessionCheck(GestureCheck& check) : _check(check) { }

	/// The next tick's edits. False: the session is over.
	maxon::Bool Next(const maxon::Delegate<void()>& follow);

private:
	maxon::Result<void> Start(const maxon::Delegate<void()>& follow);
	void Edit(maxon::Int kind, maxon::Int round);

	GestureCheck& _check;
	maxon::BaseArray<AddableNode> _givers;	///< the nodes the menu has for a wire into a colour
	maxon::BaseArray<AddableNode> _takers;	///< and for one out of a colour
	maxon::Int _rounds = 0;									///< of all kinds of edit; 0: not started
	maxon::Int _edits = 0;
	maxon::Int _without = 0;								///< edits that changed nothing
	maxon::Int _pause = 0;									///< ticks to wait
	maxon::Float64 _milliseconds[32] = {};	///< each kind of edit took in all
	maxon::String _kinds;										///< which those were
};

//----------------------------------------------------------------------------------------
/// What needs Windows' messages: the field over a value typed into, a drag by posted mouse messages, and pictures of other windows
/// (the material's page, the Node Editor). Whoever started the run does it (internal/node-graph/run_measurement.ps1): it reads what to
/// do from the file "do", and deletes that when it is done. One step per tick of the window's timer.
//----------------------------------------------------------------------------------------
class WindowCheck
{
	MAXON_DISALLOW_COPY_AND_ASSIGN(WindowCheck);

public:
	explicit WindowCheck(GestureCheck& check) : _check(check) { }

	/// The next step. False: there is none.
	maxon::Bool Next();

private:
	void Ask(const maxon::String& what);
	/// Whether the typing field takes keys by now. False: the step is to be tried again at the next tick; after a while it goes on without, and
	/// the check says that the field did not open.
	maxon::Bool IsFieldReady();
	/// Whether what the script's keys or clicks should bring about is there (@p done). False: the step is to be tried again at the next tick. After
	/// a while it is true all the same, and the check says what is wrong: on a busy machine a posted message arrives late, not never.
	maxon::Bool HasSettled(maxon::Bool done);
	/// Wires the shader into the output's Volume and back.
	maxon::Bool WireVolume(maxon::Int round);

	GestureCheck& _check;
	maxon::Int _step = 0;
	maxon::String _before;		///< the graph before the Node Editor was opened, or the option before a list was
	maxon::Int _patience = 0;		///< ticks a step has been waited for
	maxon::Float64 _since = 0.0;		///< when something was asked for
	maxon::Int _wait = 0;			///< ticks until the next step, for what was asked to arrive
};

} // namespace cyclesrender

#endif // CYCLESRENDER_PANEL_CHECKS_H__
