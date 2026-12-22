// SPDX-License-Identifier: Apache-2.0
// What the IPR window's menus "Objects" and "Materials" add, and the command "Cycles Camera" (ipr_add.h).

#include "c4d.h"
#include "c4d_basematerial.h"
#include "c4d_commanddata.h"
#include "c4d_resource.h"
#include "c4d_symbols.h"
#include "ocamera.h"

#include "../ids.h"
#include "../lights/light_tag.h"
#include "../materials/cycles_material.h"
#include "../nodespace/cycles_nodes.h"
#include "ipr_add.h"

namespace cyclesrender
{

static maxon::Bool IsCamera(const cinema::BaseObject* op)
{
	// Orscamera is the camera Cinema 4D creates by default; it is no instance of Ocamera.
	return op && (op->IsInstanceOf(Ocamera) || op->GetType() == Orscamera);
}

static maxon::Bool HasTag(const cinema::BaseObject* op, cinema::Int32 type)
{
	for (const cinema::BaseTag* tag = op->GetFirstTag(); tag; tag = tag->GetNext())
	{
		if (tag->GetType() == type)
			return true;
	}
	return false;
}

// A material of Cycles nodes, as the command "Cycles Material" makes it (materials/cycles_material.cpp).
static maxon::Int AddCyclesMaterial(cinema::BaseDocument* doc, maxon::String& message)
{
	cinema::BaseMaterial* material = cinema::BaseMaterial::Alloc(Mmaterial);
	if (!material)
		return 0;
	material->SetName(cinema::GeLoadString(IDS_CYCLES_MATERIAL_NAME));
	iferr (static_cast<cinema::NodeMaterial*>(material)->CreateDefaultGraph(maxon::Id(CYCLES_NODESPACE_ID)))
	{
		message = FormatString("The new material could not be given its Cycles node graph: @", err.GetMessage());
		cinema::BaseMaterial::Free(material);
		return 0;
	}
	doc->StartUndo();
	doc->InsertMaterial(material);
	doc->AddUndo(cinema::UNDOTYPE::NEWOBJ, material);
	// Selecting it inside the undo step: Cinema 4D records a selection as a step of its own
	// otherwise, and the first undo would only take the selection back.
	doc->SetActiveMaterial(material);
	doc->EndUndo();
	message = "Added a Cycles Material."_s;
	return 1;
}

// A material of Cycles nodes set up as a world (materials/cycles_material.h).
static maxon::Int AddCyclesWorldMaterial(cinema::BaseDocument* doc, maxon::String& message)
{
	iferr (cinema::BaseMaterial* const material = CreateCyclesWorldMaterial())
	{
		message = FormatString("The new world material could not be made: @", err.GetMessage());
		return 0;
	}
	doc->StartUndo();
	doc->InsertMaterial(material);
	doc->AddUndo(cinema::UNDOTYPE::NEWOBJ, material);
	doc->SetActiveMaterial(material);
	doc->EndUndo();
	message = "Added a Cycles World Material; drag it onto a Cycles Environment of the type Material."_s;
	return 1;
}

// The camera the render view looks through: its scene camera, or its editor camera.
static const cinema::BaseObject* RenderViewCamera(cinema::BaseDocument* doc, cinema::BaseDraw*& view)
{
	view = doc->GetRenderBaseDraw() ? doc->GetRenderBaseDraw() : doc->GetActiveBaseDraw();
	const cinema::BaseObject* looking = view ? view->GetSceneCamera(doc) : nullptr;
	if (!looking && view)
		looking = view->GetEditorCamera();
	return looking;
}

// One of the plugin's objects (@p type, named by the string @p nameId): a Cycles Light
// (lights/light_object.h, Blender's defaults: a point light of 10 W) or a Cycles Fog
// (objects/fog_object.h), a Cycles Environment (objects/environment_object.h), a Cycles Scatter
// (objects/scatter_object.h), a Cycles Proxy (objects/proxy_object.h) or a Cycles Splat (objects/splat_object.h), as Cinema 4D's own Create
// menu makes an object: through the object's
// command (its plugin id), so that it lands where Cinema 4D's light lands, at the workplane's origin
// and turned as the workplane, with Cinema 4D's preferences for new objects, selected, in one undo
// step (measured in 2024 and 2027: Cinema 4D's light and the Cycles Light from their commands land
// alike). The command works on the active document; for another one (not seen: the IPR shows the
// active document) the object is inserted at the world's origin.
static maxon::Int AddPluginObject(cinema::BaseDocument* doc, cinema::Int32 type, cinema::Int32 nameId, maxon::String& message)
{
	const maxon::String name = cinema::GeLoadString(nameId);
	if (doc == cinema::GetActiveDocument())
	{
		const cinema::BaseObject* const before = doc->GetActiveObject();
		cinema::CallCommand(type);
		const cinema::BaseObject* const made = doc->GetActiveObject();
		if (made && made != before && made->GetType() == type)
		{
			message = FormatString("Added a @.", name);
			return 1;
		}
	}
	cinema::BaseObject* const object = cinema::BaseObject::Alloc(type);
	if (!object)
	{
		message = FormatString("The @ could not be made.", name);
		return 0;
	}
	object->SetName(name);
	doc->StartUndo();
	doc->InsertObject(object, nullptr, nullptr);
	doc->AddUndo(cinema::UNDOTYPE::NEWOBJ, object);
	doc->SetActiveObject(object, SELECTION_NEW);
	doc->EndUndo();
	message = FormatString("Added a @.", name);
	return 1;
}

// --- the render view's camera through undo and redo -------------------------------------------
//
// Cinema 4D's undo cannot hold a view (measured in c4dpy and in the application, 2026-11-12): after
// undoing a step that recorded the render view with AddUndo (CHANGE, CHANGE_NOCHILDREN or
// CHANGE_SMALL, the camera set with SetSceneCamera or as BASEDRAW_DATA_CAMERA), the document's view
// has no camera link at all and looks through its own editor camera (an "RS Camera" that is no object
// of the document), redo does not bring the link back, and the view object held before the undo is
// no longer the document's. Left out of the undo step, the view keeps its link: while the camera it
// names is gone (undone) the view falls back to its editor camera, and once the camera is back
// (redone) the link finds it again. So the view is kept out of the step, and the plugin itself puts
// the view back on the camera it had before while the added camera is gone, and on the added camera
// again when it returns: FollowAddedCameras(), on every change of a document.

namespace
{
/// One "Camera with Cycles Camera Tag": which view was switched, from which camera, to which.
struct CameraSwitch
{
	cinema::BaseDocument* doc = nullptr;		///< compared with the document list; used only while it is in it
	cinema::BaseDraw* view = nullptr;				///< compared with the document's views; used only while it is one
	cinema::BaseLink* previous = nullptr;		///< the camera the view looked through; empty: its editor camera
	cinema::BaseLink* added = nullptr;			///< the camera that was added
	maxon::Bool reverted = false;						///< the view was put back on the previous camera
};
}

// Main thread only. The newest last; a few are enough (each lasts while its undo step can come back).
static maxon::BaseArray<CameraSwitch> g_switches;
static const maxon::Int MAX_SWITCHES = 16;

static void FreeSwitch(CameraSwitch& entry)
{
	cinema::BaseLink::Free(entry.previous);
	cinema::BaseLink::Free(entry.added);
}

static void RememberSwitch(cinema::BaseDocument* doc, cinema::BaseDraw* view, cinema::BaseObject* previous, cinema::BaseObject* added)
{
	CameraSwitch entry;
	entry.doc = doc;
	entry.view = view;
	entry.previous = previous ? cinema::BaseLink::Alloc() : nullptr;
	entry.added = cinema::BaseLink::Alloc();
	if (entry.previous)
		entry.previous->SetLink(previous);
	if (!entry.added || (previous && !entry.previous))
	{
		FreeSwitch(entry);
		return;
	}
	entry.added->SetLink(added);
	if (g_switches.GetCount() >= MAX_SWITCHES)
	{
		FreeSwitch(g_switches[0]);
		g_switches.Erase(0) iferr_ignore("Erasing the first of a non-empty array cannot fail.");
	}
	iferr (g_switches.Append(entry))
		FreeSwitch(entry);
}

static maxon::Bool IsOpenDocument(const cinema::BaseDocument* doc)
{
	for (const cinema::BaseDocument* open = cinema::GetFirstDocument(); open; open = open->GetNext())
	{
		if (open == doc)
			return true;
	}
	return false;
}

static maxon::Bool IsViewOf(cinema::BaseDocument* doc, const cinema::BaseDraw* view)
{
	for (cinema::Int32 i = 0; i < doc->GetBaseDrawCount(); ++i)
	{
		if (doc->GetBaseDraw(i) == view)
			return true;
	}
	return false;
}

// Whether @p camera is what a newer switch of the same view than the one at @p index added.
static maxon::Bool IsAddedLater(maxon::Int index, const cinema::BaseObject* camera)
{
	const CameraSwitch& entry = g_switches[index];
	for (maxon::Int i = index + 1; camera && i < g_switches.GetCount(); ++i)
	{
		const CameraSwitch& later = g_switches[i];
		if (later.doc == entry.doc && later.view == entry.view && later.added->GetLink(entry.doc, Obase) == camera)
			return true;
	}
	return false;
}

maxon::Int FollowAddedCameras()
{
	maxon::Int changed = 0;
	for (maxon::Int i = g_switches.GetCount() - 1; i >= 0; --i)
	{
		CameraSwitch& entry = g_switches[i];
		maxon::Bool keep = IsOpenDocument(entry.doc) && IsViewOf(entry.doc, entry.view);
		if (keep)
		{
			cinema::BaseDocument* const doc = entry.doc;
			cinema::BaseObject* const added = static_cast<cinema::BaseObject*>(entry.added->GetLink(doc, Obase));
			cinema::BaseObject* const previous = entry.previous ? static_cast<cinema::BaseObject*>(entry.previous->GetLink(doc, Obase)) : nullptr;
			// What the view's link names now; nothing while it names no camera of the document (its
			// editor camera, or a camera that is gone).
			cinema::BaseObject* const current = entry.view->HasCameraLink() ? entry.view->GetSceneCamera(doc) : nullptr;
			if (!entry.reverted)
			{
				if (added)
				{
					// Still added: as long as the view looks through it, or through a camera added after it
					// (whose undo brings the view back to this one), there is nothing to do; when the user chose
					// another camera the switch is theirs now.
					keep = current == added || IsAddedLater(i, current);
				}
				else if (!current)
				{
					// Undone (or deleted): the view goes back to where it looked before.
					entry.view->SetSceneCamera(previous);
					entry.reverted = true;
					++changed;
				}
				else
				{
					keep = false;
				}
			}
			else if (added)
			{
				// Redone: as the step did, the view looks through the added camera, unless the user has
				// chosen another one since.
				if (current == previous)
				{
					entry.view->SetSceneCamera(added);
					entry.reverted = false;
					++changed;
				}
				else
				{
					keep = false;
				}
			}
		}
		if (!keep)
		{
			FreeSwitch(entry);
			g_switches.Erase(i) iferr_ignore("Erasing an element of the array cannot fail.");
		}
	}
	if (changed > 0)
		cinema::EventAdd();
	return changed;
}

maxon::Int GetAddedCameraSwitchCount()
{
	return g_switches.GetCount();
}

void FreeAddedCameraSwitches()
{
	for (CameraSwitch& entry : g_switches)
		FreeSwitch(entry);
	g_switches.Reset();
}

// A camera where the render view looks from, with the view's focal length, and a Cycles Camera tag.
// It becomes the camera of the render view: the IPR (on "Render View") then shows it, and the
// tag's settings, at once, from where the view was. The view is not part of the undo step (see
// above): FollowAddedCameras() follows the step's undo and redo.
static maxon::Int AddCameraWithTag(cinema::BaseDocument* doc, maxon::String& message)
{
	cinema::BaseObject* const camera = cinema::BaseObject::Alloc(Ocamera);
	if (!camera)
		return 0;
	cinema::BaseDraw* view = nullptr;
	const cinema::BaseObject* const looking = RenderViewCamera(doc, view);
	if (looking)
	{
		camera->SetMg(looking->GetMg());
		cinema::GeData focus;
		if (looking->GetParameter(CreateDescID(cinema::DescLevel(CAMERA_FOCUS)), focus, cinema::DESCFLAGS_GET::NONE) && focus.GetType() == cinema::DA_REAL)
			camera->SetParameter(CreateDescID(cinema::DescLevel(CAMERA_FOCUS)), focus, cinema::DESCFLAGS_SET::NONE);
	}
	camera->SetName("Cycles Camera"_s);
	cinema::BaseTag* const tag = camera->MakeTag(ID_CAMERA_TAG);
	// The camera the view's link names before, if any (without one it looks through its editor camera).
	cinema::BaseObject* const previous = view && view->HasCameraLink() ? view->GetSceneCamera(doc) : nullptr;
	doc->StartUndo();
	doc->InsertObject(camera, nullptr, nullptr);
	doc->AddUndo(cinema::UNDOTYPE::NEWOBJ, camera);
	if (view)
	{
		view->SetSceneCamera(camera);
		RememberSwitch(doc, view, previous, camera);
	}
	doc->SetActiveObject(camera, SELECTION_NEW);
	if (tag)
		doc->SetActiveTag(tag, SELECTION_NEW);
	doc->EndUndo();
	message = tag ? "Added a camera with a Cycles Camera tag; the render view looks through it."_s
		: "Added a camera; its Cycles Camera tag could not be made."_s;
	return 1;
}

// Which selected objects a tag goes on.
enum class TAGGED
{
	ANY,
	CAMERAS,
	LIGHTS
} MAXON_ENUM_LIST(TAGGED);

// A tag of @p type on every selected object that @p accepts and has none.
static maxon::Int AddTagToSelection(cinema::BaseDocument* doc, cinema::Int32 type, TAGGED accepts, maxon::String& message)
{
	cinema::AutoAlloc<cinema::AtomArray> selection;
	if (!selection)
		return 0;
	doc->GetActiveObjects(selection, cinema::GETACTIVEOBJECTFLAGS::CHILDREN);
	const maxon::String tagName = accepts == TAGGED::CAMERAS ? "Cycles Camera tag"_s : accepts == TAGGED::LIGHTS ? "Cycles Light tag"_s : "Cycles Object tag"_s;
	const maxon::String kind = accepts == TAGGED::CAMERAS ? "camera"_s : accepts == TAGGED::LIGHTS ? "light"_s : "object"_s;
	maxon::Int added = 0;
	maxon::Int skipped = 0;
	cinema::BaseTag* last = nullptr;
	doc->StartUndo();
	for (cinema::Int32 i = 0; i < selection->GetCount(); ++i)
	{
		cinema::BaseObject* const op = static_cast<cinema::BaseObject*>(selection->GetIndex(i));
		if (!op || (accepts == TAGGED::CAMERAS && !IsCamera(op)) || (accepts == TAGGED::LIGHTS && !IsTaggableLight(op)))
			continue;
		if (HasTag(op, type))
		{
			++skipped;
			continue;
		}
		cinema::BaseTag* const tag = op->MakeTag(type);
		if (!tag)
			continue;
		doc->AddUndo(cinema::UNDOTYPE::NEWOBJ, tag);
		last = tag;
		++added;
	}
	if (last)
		doc->SetActiveTag(last, SELECTION_NEW);
	doc->EndUndo();
	if (added > 0)
		message = FormatString("Added @ @(s).", added, tagName);
	else if (skipped > 0)
		message = FormatString("Every selected @ has a @ already.", kind, tagName);
	else
		message = FormatString("Select @ first.", accepts == TAGGED::CAMERAS ? "a camera"_s : accepts == TAGGED::LIGHTS ? "a light of Cinema 4D or Redshift"_s : "an object"_s);
	return added;
}

maxon::Int AddToDocument(cinema::BaseDocument* doc, IPRADD what, maxon::String& message)
{
	message = maxon::String();
	if (!doc)
		return 0;
	// Called from the IPR window's menu, a dialog that does not wait: Cinema 4D's own threads that may still read
	// the document (a view being drawn) are stopped before it is changed, as the SDK asks of a dialog
	// (GeDialog::Command, c4d_gui.h: "StopAllThreads() must be called before making modifications to the scene").
	cinema::StopAllThreads();
	maxon::Int added = 0;
	switch (what)
	{
		case IPRADD::CYCLES_MATERIAL: added = AddCyclesMaterial(doc, message); break;
		case IPRADD::CYCLES_WORLD_MATERIAL: added = AddCyclesWorldMaterial(doc, message); break;
		case IPRADD::CAMERA_WITH_TAG: added = AddCameraWithTag(doc, message); break;
		case IPRADD::CAMERA_TAG: added = AddTagToSelection(doc, ID_CAMERA_TAG, TAGGED::CAMERAS, message); break;
		case IPRADD::OBJECT_TAG: added = AddTagToSelection(doc, ID_OBJECT_TAG, TAGGED::ANY, message); break;
		case IPRADD::CYCLES_LIGHT: added = AddPluginObject(doc, ID_LIGHT_OBJECT, IDS_LIGHT_OBJECT_NAME, message); break;
		case IPRADD::LIGHT_TAG: added = AddTagToSelection(doc, ID_LIGHT_TAG, TAGGED::LIGHTS, message); break;
		case IPRADD::CYCLES_FOG: added = AddPluginObject(doc, ID_FOG_OBJECT, IDS_FOG_OBJECT_NAME, message); break;
		case IPRADD::CYCLES_ENVIRONMENT: added = AddPluginObject(doc, ID_ENVIRONMENT_OBJECT, IDS_ENVIRONMENT_OBJECT_NAME, message); break;
		case IPRADD::CYCLES_SCATTER: added = AddPluginObject(doc, ID_SCATTER_OBJECT, IDS_SCATTER_OBJECT_NAME, message); break;
		case IPRADD::CYCLES_PROXY: added = AddPluginObject(doc, ID_PROXY_OBJECT, IDS_PROXY_OBJECT_NAME, message); break;
		case IPRADD::CYCLES_SPLAT: added = AddPluginObject(doc, ID_SPLAT_OBJECT, IDS_SPLAT_OBJECT_NAME, message); break;
	}
	cinema::EventAdd();
	return added;
}

namespace
{
/// The command "Cycles Camera": what the IPR window's "Objects > Cycles Camera" does, from anywhere.
class CameraCommand : public cinema::CommandData
{
public:
	virtual cinema::Bool Execute(cinema::BaseDocument* doc, cinema::GeDialog* parentManager) override
	{
		maxon::String message;
		const maxon::Int added = AddToDocument(doc, IPRADD::CAMERA_WITH_TAG, message);
		if (message.IsPopulated())
			cinema::StatusSetText(message);
		return added > 0;
	}
};
}

cinema::Bool RegisterCameraCommand()
{
	CameraCommand* const command = NewObjClear(CameraCommand);
	if (!command)
		return false;
	// The Cycles Camera tag's icon: what the command adds is a camera that wears one.
	cinema::BaseBitmap* icon = cinema::BaseBitmap::Alloc();
	if (icon && icon->Init(cinema::GeGetPluginResourcePath() + cinema::Filename("icons"_s) + cinema::Filename("camera_tag.png"_s)) != cinema::IMAGERESULT::OK)
		cinema::BaseBitmap::Free(icon);
	// Listed by the plugin's own submenu of the Extensions menu (plugin_menu.h), not by Cinema 4D.
	const cinema::Bool registered = cinema::RegisterCommandPlugin(ID_CAMERA_COMMAND, cinema::GeLoadString(IDS_CAMERA_COMMAND_NAME), PLUGINFLAG_HIDEPLUGINMENU,
		icon, "Add a camera where the view looks from, with a Cycles Camera tag, and look through it"_s, command);
	cinema::BaseBitmap::Free(icon);
	return registered;
}

} // namespace cyclesrender
