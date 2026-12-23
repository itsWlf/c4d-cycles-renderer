// SPDX-License-Identifier: Apache-2.0
// "Pick in View" of the Cycles Camera tag (focus_picker.h). Reading order: the pick that waits, the surface under the
// pointer, then what the hooks hand on.

#include "c4d.h"

#include "tcyclescamera.h"

#include "../ipr/ipr_navigation.h"
#include "../scene/scene_exporter.h"
#include "camera_tag.h"
#include "focus_picker.h"

namespace cyclesrender
{

// How often the timer looks at the mouse button and at Escape while a pick waits: shorter than any click.
static const cinema::Int32 TIMER_WAITING = 20;
// A press the views did not take within this time was elsewhere. (The timer can see the button before the view's message
// arrives.) Milliseconds.
static const cinema::Int32 PRESS_GRACE = 80;
// How far a ray reaches, and how far behind a parallel view it starts, in document units.
static const maxon::Float RAY_LENGTH = 1.0e9;
static const maxon::Float RAY_BEHIND = 1.0e6;

// The pick that waits; main thread only.
struct FocusPick
{
	maxon::Bool waiting = false;
	cinema::BaseLink* tag = nullptr;					///< whose distance is wanted; there while waiting only
	maxon::Bool pressSeen = false;						///< the timer saw the button go down
	cinema::Int32 pressTime = 0;							///< when
	maxon::Bool pressKnown = false;						///< that press is accounted for (the button's own, or one in a view)
	maxon::Bool escapeHeld = false;						///< Escape has been down since before the pick: it is not the pick's
	maxon::Int32 presses = 0;									///< for FocusPickAnswer(): calls of FocusPickMouse()
	maxon::Int32 pointers = 0;								///< and of FocusPickCursor()
};

static FocusPick& Pick()
{
	static FocusPick pick;
	return pick;
}

static void EndPick(const maxon::String& said)
{
	FocusPick& pick = Pick();
	pick.waiting = false;
	cinema::BaseLink::Free(pick.tag);
	cinema::StatusSetText(said);
}

void StartFocusPick(cinema::BaseTag* tag)
{
	FocusPick& pick = Pick();
	if (!tag)
		return;
	const maxon::Bool again = pick.waiting && pick.tag->GetLink(tag->GetDocument()) == tag;
	EndPick(maxon::String());
	if (again)
		return;
	pick.tag = cinema::BaseLink::Alloc();
	if (!pick.tag)
		return;
	pick.tag->SetLink(tag);
	pick.waiting = true;
	// The press of the button itself may still be down.
	pick.pressSeen = true;
	pick.pressKnown = true;
	pick.escapeHeld = true;
	cinema::StatusSetText("Click the surface to focus on in a view or in the IPR's picture (Escape: cancel)."_s);
	// (The message hook is asked for its timer again after each message: this is one.)
	cinema::EventAdd();
}

// The ray through the point (@p x, @p y) of the view.
static PictureRay ViewRay(cinema::BaseDraw* bd, maxon::Float x, maxon::Float y)
{
	// Two points under the pointer, at the depths 0 and 1000 of the view.
	const cinema::Vector farPoint = bd->SW(cinema::Vector(x, y, 1000.0));
	cinema::Vector origin = bd->SW(cinema::Vector(x, y, 0.0));
	const maxon::Bool parallel = bd->GetProjection() != Pperspective;
	if (!parallel)
		origin = bd->GetMg().off;
	PictureRay ray;
	ray.direction = (farPoint - origin).GetNormalized();
	ray.origin = parallel ? origin - ray.direction * RAY_BEHIND : origin;
	ray.length = RAY_LENGTH;
	return ray;
}

// The first surface that renders on @p ray.
static maxon::Bool SurfaceOn(const PictureRay& ray, cinema::BaseDocument* doc, const cinema::BaseObject* camera, cinema::Vector& hit)
{
	if (ray.direction.IsZero())
		return false;
	ExportSettings settings;
	settings.camera = const_cast<cinema::BaseObject*>(camera);
	SceneExporter exporter(doc, settings);
	iferr (exporter.Collect())
		return false;
	maxon::Float64 distance = 0.0;
	if (!exporter.FindNearestHit(ray.origin, ray.direction, ray.length, maxon::Delegate<maxon::Bool(const cinema::BaseObject*)>(), distance))
		return false;
	hit = ray.origin + ray.direction * distance;
	return true;
}

// Whether a press while a pick waits is the pick's. Known also when it is not: moving the view or the picture (Alt, or another
// button) does not end the pick.
static maxon::Bool IsPickPress(const cinema::BaseContainer& msg)
{
	Pick().pressSeen = true;
	Pick().pressKnown = true;
	return msg.GetInt32(cinema::BFM_INPUT_CHANNEL) == cinema::BFM_INPUT_MOUSELEFT && !(msg.GetInt32(cinema::BFM_INPUT_QUALIFIER) & cinema::QALT);
}

// The click on @p ray: the distance into the tag, or a word about why not, with the pick waiting on.
static void PickOn(const PictureRay& ray, cinema::BaseDocument* doc)
{
	cinema::BaseTag* const tag = static_cast<cinema::BaseTag*>(Pick().tag->GetLink(doc));
	cinema::BaseObject* const camera = tag ? tag->GetObject() : nullptr;
	if (!camera)
	{
		EndPick("The camera of the focus to pick is not in this document."_s);
		return;
	}
	cinema::Vector hit;
	if (!SurfaceOn(ray, doc, camera, hit))
	{
		cinema::StatusSetText("Nothing that renders is there: click a surface (Escape: cancel)."_s);
		return;
	}
	const cinema::Matrix mg = camera->GetMg();
	const maxon::Float distance = Dot(mg.sqmat.v3.GetNormalized(), hit - mg.off);
	if (distance <= 0.0)
	{
		cinema::StatusSetText("That surface lies behind the camera: click one in front of it (Escape: cancel)."_s);
		return;
	}
	doc->StartUndo();
	doc->AddUndo(cinema::UNDOTYPE::CHANGE_SMALL, tag);
	tag->SetParameter(CreateDescID(cinema::DescLevel(CYCLESCAMERA_DOF_FOCUS_DISTANCE)), cinema::GeData(distance), cinema::DESCFLAGS_SET::NONE);
	doc->EndUndo();
	EndPick(FormatString("Focus distance of \"@\": @{.2}", camera->GetName(), distance));
	cinema::EventAdd();
}

maxon::Bool FocusPickMouse(cinema::BaseDocument* doc, cinema::BaseDraw* bd, const cinema::BaseContainer& msg)
{
	FocusPick& pick = Pick();
	++pick.presses;
	if (!pick.waiting || !doc || !bd)
		return false;
	if (!IsPickPress(msg))
		return false;
	PickOn(ViewRay(bd, msg.GetFloat(cinema::BFM_INPUT_X), msg.GetFloat(cinema::BFM_INPUT_Y)), doc);
	return true;
}

maxon::Bool IsFocusPickWaiting()
{
	return Pick().waiting;
}

maxon::Bool FocusPickPicture(const cinema::BaseContainer& msg, maxon::Float64 imageX, maxon::Float64 imageY, maxon::Int32 shownWidth, maxon::Int32 shownHeight)
{
	if (!Pick().waiting || !IsPickPress(msg))
		return false;
	PictureRay ray;
	const maxon::String refused = IprPictureRay(imageX, imageY, shownWidth, shownHeight, ray);
	if (refused.IsPopulated())
		cinema::StatusSetText(refused + " (Escape: cancel)."_s);
	else
		PickOn(ray, cinema::GetActiveDocument());
	return true;
}

maxon::Bool FocusPickKey(const cinema::BaseContainer& msg)
{
	if (!Pick().waiting || msg.GetInt32(cinema::BFM_INPUT_CHANNEL) != cinema::KEY_ESC)
		return false;
	EndPick(maxon::String());
	return true;
}

maxon::Bool FocusPickCursor(cinema::BaseContainer& bc)
{
	++Pick().pointers;
	if (!Pick().waiting)
		return false;
	bc.SetInt32(cinema::RESULT_CURSOR, cinema::MOUSE_CROSS);
	bc.SetString(cinema::RESULT_BUBBLEHELP, "Click the surface to focus on"_s);
	return true;
}

cinema::Int32 GetFocusPickTimer(cinema::Int32 otherwise)
{
	return Pick().waiting ? TIMER_WAITING : otherwise;
}

void FocusPickTimer()
{
	FocusPick& pick = Pick();
	if (!pick.waiting)
		return;
	cinema::BaseContainer state;
	const maxon::Bool escape = cinema::GetInputState(cinema::BFM_INPUT_KEYBOARD, cinema::KEY_ESC, state) && state.GetInt32(cinema::BFM_INPUT_VALUE);
	if (!escape)
		pick.escapeHeld = false;
	if (escape && !pick.escapeHeld)
	{
		EndPick(maxon::String());
		return;
	}
	const maxon::Bool down = cinema::GetInputState(cinema::BFM_INPUT_MOUSE, cinema::BFM_INPUT_MOUSELEFT, state) && state.GetInt32(cinema::BFM_INPUT_VALUE);
	if (down && !pick.pressSeen)
	{
		pick.pressSeen = true;
		pick.pressKnown = false;
		pick.pressTime = cinema::GeGetTimer();
	}
	if (pick.pressSeen && !pick.pressKnown && cinema::GeGetTimer() - pick.pressTime >= PRESS_GRACE)
	{
		// No view was told of that press.
		EndPick(maxon::String());
		return;
	}
	if (!down && pick.pressKnown)
		pick.pressSeen = false;
}

maxon::String FocusPickAnswer(const maxon::String& argument)
{
	maxon::BaseArray<maxon::String> words;
	iferr (argument.Split(" "_s, true, words))
		return maxon::String();
	auto number = [&words](maxon::Int index, maxon::Float otherwise) -> maxon::Float
	{
		if (index >= words.GetCount())
			return otherwise;
		iferr (const maxon::Float value = words[index].ToFloat())
			return otherwise;
		return value;
	};
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	maxon::Bool taken = false;
	if (words.IsPopulated() && words[0] == "press"_s)
	{
		cinema::BaseContainer msg(cinema::BFM_INPUT);
		msg.SetInt32(cinema::BFM_INPUT_DEVICE, cinema::BFM_INPUT_MOUSE);
		msg.SetInt32(cinema::BFM_INPUT_CHANNEL, cinema::Int32(number(3, cinema::BFM_INPUT_MOUSELEFT)));
		msg.SetInt32(cinema::BFM_INPUT_QUALIFIER, cinema::Int32(number(4, 0.0)));
		msg.SetFloat(cinema::BFM_INPUT_X, number(1, 0.0));
		msg.SetFloat(cinema::BFM_INPUT_Y, number(2, 0.0));
		taken = FocusPickMouse(doc, doc ? doc->GetActiveBaseDraw() : nullptr, msg);
	}
	else if (words.IsPopulated() && words[0] == "key"_s)
	{
		cinema::BaseContainer msg(cinema::BFM_INPUT);
		msg.SetInt32(cinema::BFM_INPUT_CHANNEL, cinema::Int32(number(1, 0.0)));
		taken = FocusPickKey(msg);
	}
	const FocusPick& pick = Pick();
	return FormatString("{\"taken\":@,\"waiting\":@,\"presses\":@,\"pointers\":@}", taken ? "true"_s : "false"_s, pick.waiting ? "true"_s : "false"_s, pick.presses, pick.pointers);
}

} // namespace cyclesrender
