// SPDX-License-Identifier: Apache-2.0
// The scene loader "Cycles Render Scene (*.crs)" and the conversion from a command line (crs_loader.h). Both read the file
// (crs_file.h), build the document (crs_builder.h) and say what came of it: the loader in the console and the status bar,
// the command line in the console, an exit code and a result file for the program that started Cinema 4D.

#include "c4d.h"
#include "c4d_symbols.h"
#include "lib_scene_color_converter.h"

#include "../ids.h"
#include "../sdk_compat.h"
#include "../session/json_writer.h"
#include "../version.h"
#include "crs_builder.h"
#include "crs_file.h"
#include "crs_loader.h"

namespace cyclesrender
{

// What a build made and left out, in the console: one line of what was built, then a line per thing left out, then the
// file's own report (what Blender could not write).
static void PrintResult(const maxon::String& file, const CrsBuildResult& result)
{
	ApplicationOutput("Cycles Render: built from the Cycles Render Scene @: @.", file, result.Summary());
	if (!result.leftOut.IsEmpty())
		ApplicationOutput("Cycles Render: left out of the file or built otherwise (@):", result.leftOut.GetCount());
	for (const maxon::String& sentence : result.leftOut)
		ApplicationOutput("Cycles Render:   @", sentence);
	if (!result.report.IsEmpty())
		ApplicationOutput("Cycles Render: what Blender did not write into the file (@):", result.report.GetCount());
	for (const maxon::String& sentence : result.report)
		ApplicationOutput("Cycles Render:   @", sentence);
}

// ---- The scene loader ----------------------------------------------------------------------------------------------------

// The document's objects from @p op (its first) on, each with its tags. Without recursion: the file sets how deep they lie.
static maxon::Result<void> CollectNodes(cinema::BaseObject* op, maxon::BaseArray<cinema::BaseList2D*>& nodes)
{
	iferr_scope;
	while (op)
	{
		nodes.Append(op) iferr_return;
		for (cinema::BaseTag* tag = op->GetFirstTag(); tag; tag = tag->GetNext())
		{
			nodes.Append(tag) iferr_return;
		}
		// Down, else to the next one, else to the next one of the nearest object above that has one.
		cinema::BaseObject* next = op->GetDown();
		while (op && !next)
		{
			next = op->GetNext();
			if (!next)
				op = op->GetUp();
		}
		op = next;
	}
	return maxon::OK;
}

namespace
{
// Cinema 4D converts the colours of every document a scene loader hands it, from the colour space of the Preferences'
// Files > Import (sRGB unless the user chose another; Cinema 4D 2025 and later) into the document's render space: it takes a loader's colours for
// those of a file without colour management. The builder's colours are in the render space already, so the loader converts
// them the other way first, with the same tool (SceneColorConverter), and Cinema 4D's conversion puts them back
// (measured: docs/reference/c4d-sdk.md, "A scene loader"). The colours of objects, tags and materials are converted when
// the document is built (Objects); those of a material's nodes, which that pass does not reach and Cinema 4D's own does,
// one by one as they are written (Store). Not for the command line, whose document nobody converts.
class ImportColorUndo : public ColorStore
{
public:
	explicit ImportColorUndo(cinema::BaseDocument* doc) : _doc(doc) { }
	virtual ~ImportColorUndo()
	{
		cinema::SceneColorConverter::Free(_converter);
	}

	virtual cinema::Vector Store(const cinema::Vector& color) override
	{
		if (!Ready())
			return color;
		cinema::GeData data(color);
		iferr (_converter->ConvertData(data, true))
			return color;
		return data.GetVector();
	}

	maxon::Result<void> Objects()
	{
		iferr_scope;
		if (!Ready())
			return maxon::OK;
		maxon::BaseArray<cinema::BaseList2D*> nodes;
		CollectNodes(_doc->GetFirstObject(), nodes) iferr_return;
		for (cinema::BaseMaterial* material = _doc->GetFirstMaterial(); material; material = material->GetNext())
		{
			nodes.Append(material) iferr_return;
		}
		maxon::HashSet<cinema::BaseList2D*> processed;
		_converter->ConvertObjects(_doc, nodes.ToBlock(), processed) iferr_return;
		return maxon::OK;
	}

private:
	// Made at the first colour: the document has its render space by then (the builder sets it before anything else).
	maxon::Bool Ready()
	{
		if (_tried)
			return _converter != nullptr;
		_tried = true;
		maxon::CString render, display, view, thumbnails;
		_doc->GetActiveOcioColorSpacesNames(render, display, view, thumbnails);
		// Without a name there is nothing to undo: Cinema 4D 2024 has no such preference and converts nothing after a load
		// (measured in 2024.5.1: a colour undone here stayed undone).
		const maxon::String import = cinema::GetWorldContainerInstance()->GetString(IMPORT_COLOR_SPACE_NAME_PREFERENCE);
		if (import.IsEmpty() || import == maxon::String(render))
			return false;
		iferr (const maxon::BaseArray<maxon::Char> importChars = import.GetCString())
			return false;
		const maxon::CString importName(importChars.GetFirst(), importChars.GetCount());
		_converter = cinema::SceneColorConverter::Alloc();
		if (!_converter)
			return false;
		// The converter takes a colour from its "low" input space into its render space (measured: low sRGB and render
		// scene-linear Rec.709 made 0.9 into 0.787, as Cinema 4D's own conversion after a load does): here the other way.
		iferr (_converter->Init(_doc, render, render, importName, cinema::SceneColorConverter::CONVERSION_FLAGS::NONE))
		{
			cinema::SceneColorConverter::Free(_converter);
			return false;
		}
		return true;
	}

	cinema::BaseDocument* _doc;
	cinema::SceneColorConverter* _converter = nullptr;
	maxon::Bool _tried = false;
};
} // namespace

cinema::Bool CrsLoader::Identify(cinema::BaseSceneLoader* node, const cinema::Filename& name, cinema::UChar* probe, cinema::Int32 size)
{
	return IsCrsFile(probe, size);
}

cinema::FILEERROR CrsLoader::Load(cinema::BaseSceneLoader* node, const cinema::Filename& name, cinema::BaseDocument* doc, cinema::SCENEFILTER filterflags,
	maxon::String* error, cinema::BaseThread* bt)
{
	if (!doc)
		return cinema::FILEERROR::INVALID;
	// Only a preview picture or the kind of file is asked for: a .crs has no preview, and Identify() has said what it is.
	if ((filterflags & (cinema::SCENEFILTER::PREVIEWONLY | cinema::SCENEFILTER::IDENTIFY_ONLY)) != cinema::SCENEFILTER::NONE)
		return cinema::FILEERROR::NONE;
	const maxon::Bool status = (filterflags & cinema::SCENEFILTER::PROGRESSALLOWED) != cinema::SCENEFILTER::NONE && cinema::GeIsMainThread();
	CrsFile file;
	maxon::String message;
	const CRSFILEERROR read = ReadCrsFile(name, file, message);
	if (read != CRSFILEERROR::NONE)
	{
		ApplicationOutput("Cycles Render: @", message);
		if (error)
			*error = message;
		return read == CRSFILEERROR::MISSING ? cinema::FILEERROR::OPEN : read == CRSFILEERROR::NEWER ? cinema::FILEERROR::WRONG_VALUE : cinema::FILEERROR::INVALID;
	}
	// File > Merge hands Load() a new document (measured in c4dpy), which gets the file's settings and which Cinema 4D then
	// merges. Should it ever hand the user's own scene, that scene keeps its settings and its colours.
	const maxon::Bool ownDocument = (filterflags & cinema::SCENEFILTER::MERGESCENE) == cinema::SCENEFILTER::NONE || (!doc->GetFirstObject() && !doc->GetFirstMaterial());
	CrsBuildResult result;
	ImportColorUndo colors(doc);
	iferr (BuildCrsDocument(doc, file, result, ownDocument ? &colors : nullptr, ownDocument, bt))
	{
		if (bt && bt->TestBreak())
			return cinema::FILEERROR::USERBREAK;
		message = FormatString(result.unreadable ? "The Cycles Render Scene @ could not be read: @"_s : "The Cycles Render Scene @ could not be built: @"_s, name.GetString(),
			err.GetMessage());
		ApplicationOutput("Cycles Render: @", message);
		if (error)
			*error = message;
		return cinema::FILEERROR::INVALID;
	}
	if (ownDocument)
	{
		iferr (colors.Objects())
		{
			ApplicationOutput("Cycles Render: the colours of @ may be off: Cinema 4D converts an opened file's colours from the Preferences' import colour space, and that could not be undone (@).",
				name.GetFileString(), err.GetMessage());
		}
	}
	PrintResult(name.GetFileString(), result);
	if (status)
	{
		cinema::StatusSetText(result.leftOut.IsEmpty() ? FormatString("Cycles Render Scene opened: @", result.Summary()) :
			FormatString("Cycles Render Scene opened; @ things were left out or built otherwise (see the console)", result.leftOut.GetCount()));
	}
	return cinema::FILEERROR::NONE;
}

cinema::Bool RegisterCrsLoader()
{
	return cinema::RegisterSceneLoaderPlugin(ID_CRS_LOADER, cinema::GeLoadString(IDS_CRS_LOADER_NAME), 0, CrsLoader::Alloc, maxon::String());
}

// ---- The command line ------------------------------------------------------------------------------------------------------

namespace
{
// What a conversion came to, for the result file.
struct ConvertOutcome
{
	maxon::Int32 code = CRSEXIT::CONVERTED;
	maxon::String message;
	CrsBuildResult result;
};
} // namespace

static ConvertOutcome Convert(const maxon::String& input, const maxon::String& output)
{
	ConvertOutcome outcome;
	CrsFile file;
	const CRSFILEERROR read = ReadCrsFile(cinema::Filename(input), file, outcome.message);
	if (read != CRSFILEERROR::NONE)
	{
		outcome.code = read == CRSFILEERROR::MISSING ? CRSEXIT::MISSING : read == CRSFILEERROR::NEWER ? CRSEXIT::NEWER : CRSEXIT::UNREADABLE;
		return outcome;
	}
	cinema::BaseDocument* doc = cinema::BaseDocument::Alloc();
	if (!doc)
	{
		outcome.code = CRSEXIT::BUILD;
		outcome.message = "Cinema 4D could not make a document."_s;
		return outcome;
	}
	const cinema::Filename target(output);
	doc->SetDocumentPath(target.GetDirectory());
	doc->SetDocumentName(target.GetFile());
	iferr (BuildCrsDocument(doc, file, outcome.result))
	{
		outcome.code = outcome.result.unreadable ? CRSEXIT::UNREADABLE : CRSEXIT::BUILD;
		outcome.message = FormatString(outcome.result.unreadable ? "The Cycles Render Scene @ could not be read: @"_s : "The Cycles Render Scene @ could not be built: @"_s, input,
			err.GetMessage());
	}
	else if (!cinema::SaveDocument(doc, target, cinema::SAVEDOCUMENTFLAGS::DONTADDTORECENTLIST, FORMAT_C4DEXPORT))
	{
		outcome.code = CRSEXIT::SAVE;
		outcome.message = FormatString("The document was built, and Cinema 4D could not save it as @.", output);
	}
	else
	{
		outcome.message = FormatString("Written @: @.", target.GetFileString(), outcome.result.Summary());
	}
	cinema::BaseDocument::Free(doc);
	return outcome;
}

// The result file beside the output (protocol.md, "Converting without a window").
static maxon::Bool WriteResultFile(const maxon::String& input, const maxon::String& output, const ConvertOutcome& outcome, maxon::Float64 seconds)
{
	JsonWriter json;
	json.BeginObject();
	json.Int("result", 1);
	json.Bool("ok", outcome.code == CRSEXIT::CONVERTED);
	json.Int("code", outcome.code);
	json.String("message", outcome.message);
	json.String("input", input);
	json.String("output", output);
	json.String("plugin", maxon::String(CYCLESRENDER_VERSION));
	json.Int("cinema4d", cinema::GetC4DVersion());
	json.BeginArray("built");
	for (const CrsBuildResult::Count& entry : outcome.result.built)
	{
		json.BeginArray();
		json.String(nullptr, entry.what);
		json.Int(nullptr, entry.count);
		json.EndArray();
	}
	json.EndArray();
	json.BeginArray("left_out");
	for (const maxon::String& sentence : outcome.result.leftOut)
		json.String(nullptr, sentence);
	json.EndArray();
	json.BeginArray("report");
	for (const maxon::String& sentence : outcome.result.report)
		json.String(nullptr, sentence);
	json.EndArray();
	json.Float("seconds", seconds);
	json.EndObject();

	iferr (const maxon::BaseArray<maxon::Char> text = json.GetText().GetCString())
		return false;
	cinema::AutoAlloc<cinema::BaseFile> file;
	if (!file || !file->Open(cinema::Filename(output + ".result.json"_s), cinema::FILEOPEN::WRITE, cinema::FILEDIALOG::NONE))
		return false;
	return text.IsEmpty() || file->WriteBytes(text.GetFirst(), text.GetCount());
}

cinema::Bool HandleConvertCommandLine(cinema::C4DPL_CommandLineArgs* args)
{
	if (!args)
		return false;
	for (cinema::Int32 i = 0; i < args->argc; ++i)
	{
		if (!args->argv[i] || !(maxon::CString(args->argv[i]) == "-cyclesrender-convert"_cs))
			continue;
		const maxon::Bool both = i + 2 < args->argc && args->argv[i + 1] && args->argv[i + 2];
		const maxon::String input = both ? maxon::String(args->argv[i + 1]) : maxon::String();
		const maxon::String output = both ? maxon::String(args->argv[i + 2]) : maxon::String();
		// Taken out of the list, so that Cinema 4D does not try to load the paths as documents.
		for (cinema::Int32 k = i; k < args->argc && k <= i + 2; ++k)
			args->argv[k] = nullptr;
		if (!both || input.IsEmpty() || output.IsEmpty())
		{
			ApplicationOutput("Cycles Render: -cyclesrender-convert needs two paths: the Cycles Render Scene to read and the .c4d file to write.");
			cinema::SetExitCode(CRSEXIT::USAGE);
			return true;
		}
		const maxon::Float64 started = maxon::TimeValue::GetTime().GetSeconds();
		const ConvertOutcome outcome = Convert(input, output);
		const maxon::Float64 seconds = maxon::TimeValue::GetTime().GetSeconds() - started;
		if (outcome.code == CRSEXIT::CONVERTED)
			PrintResult(cinema::Filename(input).GetFileString(), outcome.result);
		ApplicationOutput("Cycles Render: @ (@ s, exit code @)", outcome.message, maxon::String::FloatToString(seconds, 1, 2), outcome.code);
		if (!WriteResultFile(input, output, outcome, seconds))
			ApplicationOutput("Cycles Render: the result file @.result.json could not be written.", output);
		cinema::SetExitCode(outcome.code);
		return true;
	}
	return false;
}

} // namespace cyclesrender
