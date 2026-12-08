// SPDX-License-Identifier: Apache-2.0
// The command "Create Cycles Proxy" (proxy_command.h). Reading order: the record of a run and the test hook's answers, which
// selected objects go into the file (TakeSelection), where the proxy stands (ProxyPlace), the file written from a copy of the
// document (WriteProxyFile), the run (CreateProxy: everything made first, then one undo step), the options dialog, the command.

#include "c4d.h"
#include "c4d_basedocument.h"
#include "c4d_commanddata.h"
#include "c4d_file.h"
#include "c4d_gui.h"
#include "c4d_resource.h"
#include "c4d_symbols.h"
#include "maxon/timevalue.h"

#include "ocyclesproxy.h"

#include "../ids.h"
#include "../prefs/settings.h"
#include "../scene/blend_export.h"
#include "../scene/blend_saver.h"
#include "../scene/proxy_export.h"
#include "../session/bridge_client.h"
#include "../session/json_writer.h"
#include "proxy_command.h"

namespace cyclesrender
{

static CreateProxyRun g_lastRun;
static CREATEPROXYFILE g_fileAnswer = CREATEPROXYFILE::ASK;
static maxon::String g_fileGiven;

const CreateProxyRun& GetLastCreateProxyRun()
{
	return g_lastRun;
}

void SetCreateProxyFileAnswer(CREATEPROXYFILE answer, const maxon::String& file)
{
	g_fileAnswer = answer;
	g_fileGiven = file;
}

maxon::Bool GetCreateProxyHideOriginals()
{
	const cinema::BaseContainer* const stored = cinema::GetWorldPluginData(ID_CREATE_PROXY_COMMAND);
	return !stored || stored->GetBool(CREATE_PROXY_OPTION_HIDE_ORIGINALS, true);
}

static void SetCreateProxyHideOriginals(maxon::Bool hide)
{
	cinema::BaseContainer data;
	data.SetBool(CREATE_PROXY_OPTION_HIDE_ORIGINALS, hide);
	cinema::SetWorldPluginData(ID_CREATE_PROXY_COMMAND, data, true);
}

maxon::String CreateProxyFileAnswer(const maxon::String& argument)
{
	if (argument == "ask"_s)
		SetCreateProxyFileAnswer(CREATEPROXYFILE::ASK, maxon::String());
	else if (argument == "refuse"_s)
		SetCreateProxyFileAnswer(CREATEPROXYFILE::REFUSE, maxon::String());
	else
		SetCreateProxyFileAnswer(CREATEPROXYFILE::FILE, argument);
	JsonWriter json;
	json.BeginObject();
	json.String("answer", g_fileAnswer == CREATEPROXYFILE::ASK ? "ask"_s : g_fileAnswer == CREATEPROXYFILE::REFUSE ? "refuse"_s : g_fileGiven);
	json.EndObject();
	return json.GetText();
}

static void WriteStrings(JsonWriter& json, const maxon::Char* key, const maxon::BaseArray<maxon::String>& values)
{
	json.BeginArray(key);
	for (const maxon::String& value : values)
		json.String(nullptr, value);
	json.EndArray();
}

maxon::String CreateProxyLastAnswer()
{
	const CreateProxyRun& run = g_lastRun;
	JsonWriter json;
	json.BeginObject();
	json.Bool("done", run.done);
	json.Bool("cancelled", run.cancelled);
	WriteStrings(json, "taken", run.taken);
	WriteStrings(json, "passed", run.passed);
	json.String("path", run.path);
	json.String("proxy", run.proxy);
	json.String("parent", run.parent);
	json.Int("hidden", run.hidden);
	json.Bool("hide", run.hide);
	json.Bool("hide_option", GetCreateProxyHideOriginals());
	json.Int("questions", run.questions);
	json.Int("bytes", run.bytes);
	json.Float("seconds", run.seconds);
	json.String("read", run.read);
	json.String("error", run.error);
	json.String("status", run.status);
	WriteStrings(json, "console", run.console);
	json.EndObject();
	return json.GetText();
}

static void Say(CreateProxyRun& run, const maxon::String& line)
{
	ApplicationOutput("Cycles Render: @", line);
	run.console.Append(line) iferr_ignore("The console has it already.");
}

// The run's last word: the status bar and the console.
static void Finish(CreateProxyRun& run, const maxon::String& status)
{
	run.status = status;
	cinema::StatusClear();
	cinema::StatusSetText("Cycles Render: "_s + status);
	ApplicationOutput("Cycles Render: @", status);
}

//----------------------------------------------------------------------------------------
// Which selected objects go into the file: the topmost of each chain of selected objects (one below another goes with it), in
// the document's order, less what a proxy cannot show for them.
//----------------------------------------------------------------------------------------
static maxon::Bool IsCamera(const cinema::BaseObject* op)
{
	// Orscamera is the camera Cinema 4D creates by default; it is no instance of Ocamera.
	return op->IsInstanceOf(Ocamera) || op->GetType() == Orscamera;
}

// Why @p op is passed over, or empty when it goes into the file.
static maxon::String PassReason(const cinema::BaseObject* op)
{
	if (IsCamera(op))
		return "a camera, which a proxy does not take (it is left as it is, with what is below it)"_s;
	const maxon::Int32 type = op->GetType();
	if (type == Osky || type == Obackground || type == ID_ENVIRONMENT_OBJECT)
		return "an environment, which renders as the world, and a proxy does not take its file's world (it is left as it is)"_s;
	if (op->GetBit(BIT_CONTROLOBJECT))
		return "the input of a generator above it, which makes what renders of it (select the generator instead)"_s;
	return maxon::String();
}

static maxon::Result<void> TakeSelection(cinema::BaseDocument* doc, maxon::BaseArray<cinema::BaseObject*>& taken, CreateProxyRun& run)
{
	iferr_scope;
	cinema::AutoAlloc<cinema::AtomArray> selection;
	if (!selection)
		return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
	doc->GetActiveObjects(*selection, cinema::GETACTIVEOBJECTFLAGS::NONE);
	for (cinema::Int32 i = 0; i < selection->GetCount(); ++i)
	{
		cinema::BaseObject* const op = static_cast<cinema::BaseObject*>(selection->GetIndex(i));
		if (!op)
			continue;
		const maxon::String why = PassReason(op);
		if (why.IsPopulated())
		{
			run.passed.Append(FormatString("\"@\": @", op->GetName(), why)) iferr_return;
			continue;
		}
		taken.Append(op) iferr_return;
		run.taken.Append(maxon::String(op->GetName())) iferr_return;
	}
	return maxon::OK;
}

// Where @p op is in its document, as positions among siblings from the top: the same object of a copy (GetClone) is found by it.
static maxon::Result<void> TreePosition(const cinema::BaseObject* op, maxon::BaseArray<maxon::Int>& position)
{
	iferr_scope;
	position.Reset();
	for (; op; op = op->GetUp())
	{
		maxon::Int index = 0;
		for (const cinema::BaseObject* before = op->GetPred(); before; before = before->GetPred())
			++index;
		position.Insert(0, index) iferr_return;
	}
	return maxon::OK;
}

static cinema::BaseObject* FindByPosition(cinema::BaseDocument* doc, const maxon::BaseArray<maxon::Int>& position)
{
	cinema::BaseObject* op = nullptr;
	for (maxon::Int level = 0; level < position.GetCount(); ++level)
	{
		op = level == 0 ? doc->GetFirstObject() : op->GetDown();
		for (maxon::Int i = 0; op && i < position[level]; ++i)
			op = op->GetNext();
		if (!op)
			return nullptr;
	}
	return op;
}

//----------------------------------------------------------------------------------------
// Where the proxy stands: at the first object's place, turned as it is, without its scale (its axes made of length 1 and square
// to each other). The file holds the objects relative to that place, so the proxy renders them where they were, and turning or
// moving the proxy turns or moves them about the first object's axis.
//----------------------------------------------------------------------------------------
static cinema::Matrix ProxyPlace(const cinema::Matrix& mg)
{
	cinema::Vector x = mg.sqmat.v1.GetNormalized();
	cinema::Vector z = Cross(x, mg.sqmat.v2).GetNormalized();
	if (x.IsZero() || z.IsZero())
		return cinema::Matrix(mg.off, cinema::Vector(1.0, 0.0, 0.0), cinema::Vector(0.0, 1.0, 0.0), cinema::Vector(0.0, 0.0, 1.0));
	const cinema::Vector y = Cross(z, x);
	return cinema::Matrix(mg.off, x, y, z);
}

//----------------------------------------------------------------------------------------
// The file: a copy of the document, everything in it put below a null that moves it by the inverse of the proxy's place (so
// that every global matrix, also those generators and effectors read, is the one relative to the proxy), exported with only the
// copies of @p taken (ExportSettings::only: what is outside is walked for what it hands down and treated as switched off), no
// camera, the stored settings (blend_saver.h, BlendDocumentOptions::proxyFile). @p client is left open for the proxy's reading.
//----------------------------------------------------------------------------------------
static maxon::Result<BlendExportResult> WriteProxyFile(BridgeClient& client, cinema::BaseDocument* doc, const maxon::BaseArray<cinema::BaseObject*>& taken,
	const cinema::Matrix& place, const maxon::String& path, maxon::BaseArray<maxon::String>& warnings)
{
	iferr_scope;
	maxon::BaseArray<maxon::BaseArray<maxon::Int>> positions;
	for (const cinema::BaseObject* op : taken)
	{
		maxon::BaseArray<maxon::Int>& position = positions.Append() iferr_return;
		TreePosition(op, position) iferr_return;
	}
	cinema::BaseDocument* copy = static_cast<cinema::BaseDocument*>(doc->GetClone(cinema::COPYFLAGS::NONE, nullptr));
	if (!copy)
		return maxon::IllegalStateError(MAXON_SOURCE_LOCATION, "the document could not be copied"_s);
	finally
	{
		cinema::BaseDocument::Free(copy);
	};
	maxon::HashSet<const cinema::BaseObject*> only;
	for (const maxon::BaseArray<maxon::Int>& position : positions)
	{
		const cinema::BaseObject* const found = FindByPosition(copy, position);
		if (!found)
			return maxon::IllegalStateError(MAXON_SOURCE_LOCATION, "the copy of the document differs from it"_s);
		only.Insert(found) iferr_return;
	}
	cinema::BaseObject* const holder = cinema::BaseObject::Alloc(Onull);
	if (!holder)
		return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
	while (cinema::BaseObject* const first = copy->GetFirstObject())
	{
		first->Remove();
		first->InsertUnderLast(holder);
	}
	copy->InsertObject(holder, nullptr, nullptr);
	holder->SetMl(~place);

	BlendDocumentOptions options;
	options.path = path;
	options.status = true;
	options.proxyFile = true;
	options.camera = false;
	options.only = &only;
	return ExportBlendDocument(client, copy, options, warnings);
}

// "Mug.blend" for an object "Mug": its name without what a file name cannot hold.
static maxon::String FileNameFor(const maxon::String& name)
{
	maxon::String clean;
	for (maxon::Int i = 0; i < name.GetLength(); ++i)
	{
		const maxon::String c = name.GetPart(i, 1);
		const maxon::Bool bad = c == "<"_s || c == ">"_s || c == ":"_s || c == "\""_s || c == "/"_s || c == "\\"_s || c == "|"_s || c == "?"_s || c == "*"_s;
		clean += bad ? "_"_s : c;
	}
	return (clean.IsEmpty() ? "Proxy"_s : clean) + ".blend"_s;
}

// The file to write: asked for (or answered by the test hook), starting beside the document with the first object's name; a
// document never saved starts in the user's documents folder. Empty: cancelled.
static maxon::String AskForFile(cinema::BaseDocument* doc, const maxon::String& firstName, CreateProxyRun& run)
{
	++run.questions;
	if (g_fileAnswer == CREATEPROXYFILE::REFUSE)
		return maxon::String();
	cinema::Filename file;
	if (g_fileAnswer == CREATEPROXYFILE::FILE)
	{
		file = cinema::Filename(g_fileGiven);
	}
	else
	{
		cinema::Filename folder = doc->GetDocumentPath();
		if (!folder.IsPopulated())
			folder = cinema::GeGetC4DPath(C4D_PATH_MYDOCUMENTS);
		file = folder + cinema::Filename(FileNameFor(firstName));
		if (!file.FileSelect(cinema::FILESELECTTYPE::ANYTHING, cinema::FILESELECT::SAVE, cinema::GeLoadString(IDS_CREATE_PROXY_COMMAND_NAME), "blend"_s))
			return maxon::String();
	}
	if (!file.CheckSuffix("blend"_s))
		file.SetSuffix("blend"_s);
	return file.GetString();
}

// Every object below @p op (not @p op itself) switched on for the editor or the render: an original switched off leaves those
// shown, so they are switched off too.
static maxon::Result<void> SwitchedOnBelow(cinema::BaseObject* op, maxon::BaseArray<cinema::BaseObject*>& found)
{
	iferr_scope;
	for (cinema::BaseObject* child = op->GetDown(); child; child = child->GetNext())
	{
		if (child->GetEditorMode() == MODE_ON || child->GetRenderMode() == MODE_ON)
		{
			found.Append(child) iferr_return;
		}
		SwitchedOnBelow(child, found) iferr_return;
	}
	return maxon::OK;
}

// What "Hide Originals" switches off: the originals, and what is switched on below them.
static maxon::Result<void> ToSwitchOff(const maxon::BaseArray<cinema::BaseObject*>& taken, maxon::BaseArray<cinema::BaseObject*>& switched)
{
	iferr_scope;
	for (cinema::BaseObject* op : taken)
	{
		switched.Append(op) iferr_return;
		SwitchedOnBelow(op, switched) iferr_return;
	}
	return maxon::OK;
}

// The parent the proxy goes below and the object it goes before: beside the first object, unless its parent makes something of
// its children (a Cloner, a Subdivision Surface: the proxy would be its input), then beside that parent, and so on up.
static void ProxyParent(cinema::BaseObject* first, cinema::BaseObject*& parent, cinema::BaseObject*& before)
{
	before = first;
	parent = first->GetUp();
	while (parent && (parent->GetInfo() & OBJECT_INPUT))
	{
		before = parent;
		parent = parent->GetUp();
	}
}

//----------------------------------------------------------------------------------------
// One run on the objects selected in @p doc: everything made before the document changes, then one undo step (the proxy inserted
// and selected, the originals switched off), so that an error leaves the document as it was and one undo brings it back.
//----------------------------------------------------------------------------------------
static void CreateProxy(cinema::BaseDocument* doc, maxon::Bool hide)
{
	CreateProxyRun& run = g_lastRun;
	run = CreateProxyRun();
	run.hide = hide;
	if (!doc)
		return;
	maxon::BaseArray<cinema::BaseObject*> taken;
	iferr (TakeSelection(doc, taken, run))
	{
		run.error = err.GetMessage();
		Finish(run, FormatString("No Cycles Proxy was made: @", run.error));
		return;
	}
	for (const maxon::String& line : run.passed)
		Say(run, "Create Cycles Proxy passes over "_s + line + "."_s);
	if (taken.IsEmpty())
	{
		run.error = run.passed.IsEmpty() ? "no object is selected in the Object Manager"_s : "none of the selected objects can go into a proxy"_s;
		Finish(run, FormatString("No Cycles Proxy was made: @.", run.error));
		return;
	}

	// No Blender that can be started: said before the file is asked for, in the words a render uses.
	const maxon::String problem = GetBlenderProblem();
	if (problem.IsPopulated())
	{
		run.error = problem;
		Finish(run, FormatString("No Cycles Proxy was made. @", problem));
		return;
	}

	run.path = AskForFile(doc, taken[0]->GetName(), run);
	if (run.path.IsEmpty())
	{
		run.cancelled = true;
		Finish(run, "Create Cycles Proxy was cancelled: nothing was made."_s);
		return;
	}
	const maxon::Float64 started = maxon::TimeValue::GetTime().GetSeconds();
	const cinema::Matrix place = ProxyPlace(taken[0]->GetMg());

	// The file, by a Blender of its own, which then reads it for the proxy's box and menu.
	maxon::BaseArray<maxon::String> warnings;
	BridgeClient client;
	const maxon::Result<BlendExportResult> written = WriteProxyFile(client, doc, taken, place, run.path, warnings);
	for (const maxon::String& warning : warnings)
		Say(run, warning);
	if (written == maxon::FAILED)
	{
		// (The client ends its Blender when it goes.)
		run.error = written.GetError().GetMessage();
		cinema::StatusClear();
		Finish(run, FormatString("No Cycles Proxy was made: the file @ could not be written. @", run.path, run.error));
		return;
	}
	const BlendExportResult& result = written.GetValue();
	run.bytes = result.bytes;
	for (const maxon::String& warning : result.warnings)
		Say(run, warning);

	cinema::BaseObject* proxy = cinema::BaseObject::Alloc(ID_PROXY_OBJECT);
	if (!proxy)
	{
		run.error = "the Cycles Proxy could not be made"_s;
		Finish(run, FormatString("No Cycles Proxy was made: @; the file @ is written.", run.error, run.path));
		return;
	}
	finally
	{
		cinema::BaseObject::Free(proxy);
	};
	const cinema::Filename file(run.path);
	cinema::Filename stem = file.GetFile();
	stem.ClearSuffix();
	run.proxy = stem.GetString();
	proxy->SetName(run.proxy);
	proxy->GetDataInstanceRef().SetFilename(CYCLESPROXY_FILE, file);
	const maxon::Result<maxon::String> read = StoreProxyContent(client, proxy, file, nullptr);
	if (read == maxon::FAILED)
	{
		run.read = read.GetError().GetMessage();
		Say(run, FormatString("The Cycles Proxy \"@\" shows a box of its own until its file is read (Read File): @", run.proxy, run.read));
	}
	else
	{
		run.read = read.GetValue();
	}
	client.Shutdown() iferr_ignore("Blender is ended with the client either way.");

	// What is switched off: the originals and what is switched on below them.
	maxon::BaseArray<cinema::BaseObject*> switched;
	if (hide)
	{
		iferr (ToSwitchOff(taken, switched))
		{
			run.error = err.GetMessage();
			Finish(run, FormatString("No Cycles Proxy was made: @; the file @ is written.", run.error, run.path));
			return;
		}
	}

	// One undo step: the proxy beside the first object, at its place, the originals switched off, the proxy selected (selected
	// after EndUndo it would be a step of its own: docs/reference/c4d-sdk.md, "Undo and selection").
	cinema::BaseObject* parent = nullptr;
	cinema::BaseObject* before = nullptr;
	ProxyParent(taken[0], parent, before);
	run.parent = parent ? maxon::String(parent->GetName()) : maxon::String();
	doc->StartUndo();
	doc->InsertObject(proxy, parent, before->GetPred());
	doc->AddUndo(cinema::UNDOTYPE::NEWOBJ, proxy);
	proxy->SetMg(place);
	for (cinema::BaseObject* op : switched)
	{
		doc->AddUndo(cinema::UNDOTYPE::CHANGE_SMALL, op);
		op->SetEditorMode(MODE_OFF);
		op->SetRenderMode(MODE_OFF);
	}
	doc->SetActiveObject(proxy, SELECTION_NEW);
	doc->EndUndo();
	run.hidden = switched.GetCount();
	proxy = nullptr;   // the document's now
	cinema::EventAdd();

	run.done = true;
	run.seconds = maxon::TimeValue::GetTime().GetSeconds() - started;
	Say(run, FormatString("@; @ (@)", DescribeBlendExport(result), run.read, result.path));
	maxon::String status = FormatString("Created the Cycles Proxy \"@\" of @ object@ in @ s", run.proxy, taken.GetCount(), taken.GetCount() == 1 ? ""_s : "s"_s,
		maxon::String::FloatToString(run.seconds, 1, 1));
	status += hide ? "; the originals are switched off (Undo brings them back; the file stays)"_s : "; the originals are left as they were"_s;
	if (!run.passed.IsEmpty())
		status += FormatString("; @ passed over (see the console)", run.passed.GetCount());
	if (!warnings.IsEmpty() || !result.warnings.IsEmpty())
		status += "; notes in the console"_s;
	Finish(run, status);
}

namespace
{

//----------------------------------------------------------------------------------------
// The options dialog (the cog beside the command's menu entry): "Hide Originals", remembered in the preferences.
//----------------------------------------------------------------------------------------
enum
{
	ID_PROXY_OPTION_HIDE = 1000,
	ID_PROXY_OPTION_TEXT
};

class CreateProxyOptionsDialog : public cinema::GeDialog
{
public:
	virtual cinema::Bool CreateLayout() override
	{
		SetTitle(cinema::GeLoadString(IDS_CREATE_PROXY_COMMAND_NAME));
		GroupBegin(0, cinema::BFH_SCALEFIT, 1, 0, maxon::String(), 0);
		GroupBorderSpace(10, 8, 10, 6);
		GroupSpace(4, 4);
		AddCheckbox(ID_PROXY_OPTION_HIDE, cinema::BFH_LEFT, 0, 0, "Hide Originals"_s);
		AddStaticText(ID_PROXY_OPTION_TEXT, cinema::BFH_LEFT, 0, 0, "Switches the objects off for the editor and the render; undo takes it back."_s, 0);
		GroupEnd();
		AddDlgGroup(cinema::DLG_OK | cinema::DLG_CANCEL);
		return true;
	}

	virtual cinema::Bool InitValues() override
	{
		SetBool(ID_PROXY_OPTION_HIDE, GetCreateProxyHideOriginals());
		_accepted = false;
		return true;
	}

	virtual cinema::Bool Command(cinema::Int32 id, const cinema::BaseContainer& msg) override
	{
		if (id == IDC_OK)
		{
			cinema::Bool hide = true;
			GetBool(ID_PROXY_OPTION_HIDE, hide);
			SetCreateProxyHideOriginals(hide);
			_accepted = true;
			Close();
		}
		else if (id == IDC_CANCEL)
		{
			Close();
		}
		return true;
	}

	maxon::Bool IsAccepted() const { return _accepted; }

private:
	maxon::Bool _accepted = false;
};

//----------------------------------------------------------------------------------------
// The command.
//----------------------------------------------------------------------------------------
class CreateProxyCommand : public cinema::CommandData
{
public:
	virtual cinema::Bool Execute(cinema::BaseDocument* doc, cinema::GeDialog* parentManager) override
	{
		CreateProxy(doc, GetCreateProxyHideOriginals());
		return true;
	}

	// The cog: the option, then the proxy with it; Cancel makes nothing.
	virtual cinema::Bool ExecuteOptionID(cinema::BaseDocument* doc, cinema::Int32 plugid, cinema::Int32 subid, cinema::GeDialog* parentManager) override
	{
		CreateProxyOptionsDialog dialog;
		dialog.Open(cinema::DLG_TYPE::MODAL, ID_CREATE_PROXY_COMMAND, -1, -1, 0, 0, 0);
		if (dialog.IsAccepted())
			CreateProxy(doc, GetCreateProxyHideOriginals());
		return true;
	}

	// Greyed while no object is selected.
	virtual cinema::Int32 GetState(cinema::BaseDocument* doc, cinema::GeDialog* parentManager) override
	{
		if (!doc)
			return 0;
		cinema::AutoAlloc<cinema::AtomArray> selection;
		if (!selection)
			return 0;
		doc->GetActiveObjects(*selection, cinema::GETACTIVEOBJECTFLAGS::NONE);
		return selection->GetCount() > 0 ? cinema::CMD_ENABLED : 0;
	}
};

} // namespace

cinema::Bool RegisterCreateProxyCommand()
{
	// The Cycles Proxy's icon (tools/make_icons.py, proxy_object): the command makes one.
	cinema::BaseBitmap* icon = cinema::BaseBitmap::Alloc();
	if (icon && icon->Init(cinema::GeGetPluginResourcePath() + cinema::Filename("icons"_s) + cinema::Filename("proxy_object.png"_s)) != cinema::IMAGERESULT::OK)
		cinema::BaseBitmap::Free(icon);
	const cinema::Bool registered = cinema::RegisterCommandPlugin(ID_CREATE_PROXY_COMMAND, cinema::GeLoadString(IDS_CREATE_PROXY_COMMAND_NAME),
		PLUGINFLAG_HIDEPLUGINMENU | PLUGINFLAG_COMMAND_OPTION_DIALOG, icon,
		"Write the selected objects into a Blender file and put a Cycles Proxy of that file in their place"_s, NewObjClear(CreateProxyCommand));
	cinema::BaseBitmap::Free(icon);
	return registered;
}

} // namespace cyclesrender
