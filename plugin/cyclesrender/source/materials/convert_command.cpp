// SPDX-License-Identifier: Apache-2.0
// The convert commands (convert_command.h). Reading order: DocumentKeeper (where pictures go), ConvertSelected (one run: every
// material made first, then inserted in one undo step), the options dialog, the command.

#include "c4d.h"
#include "c4d_basedocument.h"
#include "c4d_basematerial.h"
#include "c4d_basetag.h"
#include "c4d_commanddata.h"
#include "c4d_file.h"
#include "c4d_gui.h"
#include "c4d_resource.h"
#include "c4d_symbols.h"
#include "gui.h"

#include "../ids.h"
#include "convert_command.h"
#include "convert_material.h"
#include "material_export.h"

namespace cyclesrender
{

static const cinema::Int32 CONVERT_COMMAND_IDS[] = { ID_CONVERT_TO_CYCLES_MATERIAL, ID_CONVERT_TO_REDSHIFT_MATERIAL, ID_CONVERT_TO_OCTANE_MATERIAL,
	ID_CONVERT_TO_STANDARD_NODE_MATERIAL };

maxon::Block<const cinema::Int32> GetConvertCommandIds()
{
	return maxon::Block<const cinema::Int32>(CONVERT_COMMAND_IDS, sizeof(CONVERT_COMMAND_IDS) / sizeof(CONVERT_COMMAND_IDS[0]));
}

static ConvertRun g_lastRun;
static CONVERTFOLDER g_folderAnswer = CONVERTFOLDER::ASK;
static maxon::String g_folderGiven;

const ConvertRun& GetLastConvertRun()
{
	return g_lastRun;
}

void SetConvertFolderAnswer(CONVERTFOLDER answer, const maxon::String& folder)
{
	g_folderAnswer = answer;
	g_folderGiven = folder;
}

maxon::Bool GetConvertReplaceOnObjects()
{
	const cinema::BaseContainer* const stored = cinema::GetWorldPluginData(ID_CONVERT_TO_CYCLES_MATERIAL);
	return stored && stored->GetBool(CONVERT_OPTION_REPLACE_ON_OBJECTS, false);
}

static void SetConvertReplaceOnObjects(maxon::Bool replace)
{
	cinema::BaseContainer data;
	data.SetBool(CONVERT_OPTION_REPLACE_ON_OBJECTS, replace);
	cinema::SetWorldPluginData(ID_CONVERT_TO_CYCLES_MATERIAL, data, true);
}

//----------------------------------------------------------------------------------------
// Where the pictures of a conversion go (design G6, D7): "tex" beside a saved document, which Cinema 4D searches for textures
// by itself and the converted material names relatively; for a document never saved a folder the user chooses, asked once per
// run and only when a picture is there to keep. A file of the suggested name already there is used again: the name ends in the
// image id's hash, which follows from what the picture was made from (MaterialExporter::GetBakedImageId).
//----------------------------------------------------------------------------------------
class DocumentKeeper : public TextureKeeper
{
public:
	DocumentKeeper(cinema::BaseDocument* doc, ConvertRun& run) : _doc(doc), _run(run) { }

	virtual maxon::Result<maxon::String> Keep(const ImageInfo& image, const maxon::String& suggestedName) override
	{
		if (!_decided)
			Decide();
		if (!_folder.IsPopulated())
			return maxon::String();
		if (!cinema::GeFExist(_folder, true) && !cinema::GeFCreateDirRec(_folder))
		{
			_run.console.Append(FormatString("The folder \"@\" for the converted materials' pictures could not be made; they name files of this session.",
				_folder.GetString())) iferr_ignore("Said once more by the writer's line per picture.");
			_folder = cinema::Filename();
			return maxon::String();
		}
		const cinema::Filename target = _folder + cinema::Filename(suggestedName);
		if (cinema::GeFExist(target))
		{
			++_run.filesReused;
			return target.GetString();
		}
		if (!cinema::GeFCopyFile(cinema::Filename(image.path), target, GE_FCOPY_OVERWRITE))
			return maxon::String();
		++_run.filesCopied;
		return target.GetString();
	}

	/// True when a document never saved was given no folder (the dialog cancelled).
	maxon::Bool IsRefused() const { return _decided && !_folder.IsPopulated(); }

private:
	void Decide()
	{
		_decided = true;
		const cinema::Filename documentFolder = _doc->GetDocumentPath();
		if (documentFolder.IsPopulated())
		{
			_folder = documentFolder + cinema::Filename("tex"_s);
		}
		else
		{
			++_run.questions;
			if (g_folderAnswer == CONVERTFOLDER::FOLDER)
			{
				_folder = cinema::Filename(g_folderGiven);
			}
			else if (g_folderAnswer == CONVERTFOLDER::ASK)
			{
				cinema::Filename chosen;
				if (chosen.FileSelect(cinema::FILESELECTTYPE::ANYTHING, cinema::FILESELECT::DIRECTORY,
					"The document was never saved: a folder for the pictures of the converted materials"_s))
					_folder = chosen;
			}
		}
		_run.folder = _folder.GetString();
	}

	cinema::BaseDocument* _doc;
	ConvertRun& _run;
	maxon::Bool _decided = false;
	cinema::Filename _folder;
};

// One material made, before it is inserted.
struct Converted
{
	cinema::BaseMaterial* original = nullptr;
	cinema::BaseMaterial* made = nullptr;
};

static void Say(ConvertRun& run, const maxon::String& line)
{
	ApplicationOutput("Cycles Render: @", line);
	run.console.Append(line) iferr_ignore("The console has it already.");
}

// The texture tags of @p op and of everything below it that wear @p original, pointed at @p made (undo recorded by the caller's
// step); what the converted material cannot keep of a tag said in the console.
static void ReplaceOnObjects(cinema::BaseDocument* doc, cinema::BaseObject* op, cinema::BaseMaterial* original, cinema::BaseMaterial* made, ConvertRun& run)
{
	for (; op; op = op->GetNext())
	{
		maxon::Bool below = false;   // a texture tag before this one: a material under it, which an alpha would let show
		for (cinema::BaseTag* tag = op->GetFirstTag(); tag; tag = tag->GetNext())
		{
			if (!tag->IsInstanceOf(Ttexture))
				continue;
			cinema::TextureTag* const texture = static_cast<cinema::TextureTag*>(tag);
			if (texture->GetMaterial() == original)
			{
				doc->AddUndo(cinema::UNDOTYPE::CHANGE_SMALL, texture);
				texture->SetMaterial(made);
				++run.tags;
				if (!TextureMapping::Read(texture).IsPlain())
				{
					Say(run, FormatString("Material \"@\": the texture tag on \"@\" places it with a projection, offset or tiles that a converted material does not "
						"hold (a conversion is made as on UVW mapping); with \"@\" the tag's placement is not used.", original->GetName(), op->GetName(), made->GetName()));
				}
				if (below && MaterialExporter::HasAlpha(original))
				{
					Say(run, FormatString("Material \"@\": on \"@\" its alpha let the material below show through; \"@\" has its alpha as transparency of its own, "
						"so the scene behind shows there instead.", original->GetName(), op->GetName(), made->GetName()));
				}
			}
			below = true;
		}
		ReplaceOnObjects(doc, op->GetDown(), original, made, run);
	}
}

// "3 nodes", "1 node".
static maxon::String Count(maxon::Int count, const maxon::Char* what)
{
	// (Not "@@": FormatString reads it as a literal "@".)
	return FormatString("@ @", count, maxon::String(what)) + (count == 1 ? maxon::String() : "s"_s);
}

// "Converted 3 materials to Cycles materials; 1 with notes in the console; 2 passed over (...)".
static maxon::String StatusLine(const ConvertRun& run)
{
	maxon::String line = run.converted == 1 ? "Converted 1 material to a Cycles material"_s
		: FormatString("Converted @ materials to Cycles materials", run.converted);
	if (run.withNotes > 0)
		line += FormatString("; @ with notes in the console", run.withNotes);
	if (run.failed > 0)
		line += FormatString("; @ could not be converted (see the console)", run.failed);
	const maxon::Int passed = run.passedCycles + run.passedNotLoaded + run.passedOther;
	if (passed > 0)
	{
		maxon::String why;
		if (run.passedCycles > 0)
			why += FormatString("@ already of Cycles nodes", run.passedCycles);
		if (run.passedNotLoaded > 0)
			why += (why.IsPopulated() ? ", "_s : maxon::String()) + FormatString("@ of a renderer that is not loaded", run.passedNotLoaded);
		if (run.passedOther > 0)
			why += (why.IsPopulated() ? ", "_s : maxon::String()) + FormatString("@ of a kind that cannot be converted", run.passedOther);
		line += FormatString("; @ passed over (@)", passed, why);
	}
	if (run.replace)
		line += FormatString("; @ texture tag@ now use@ them", run.tags, run.tags == 1 ? maxon::String() : "s"_s, run.tags == 1 ? "s"_s : maxon::String());
	return line;
}

// One run of "Convert to Cycles Material" on the materials selected in @p doc.
static void ConvertSelected(cinema::BaseDocument* doc, maxon::Bool replace)
{
	ConvertRun& run = g_lastRun;
	run = ConvertRun();
	run.replace = replace;
	if (!doc)
		return;
	// The selection in the Material Manager, in its order.
	maxon::BaseArray<cinema::BaseMaterial*> selected;
	for (cinema::BaseMaterial* material = doc->GetFirstMaterial(); material; material = material->GetNext())
	{
		if (material->GetBit(BIT_ACTIVE))
			selected.Append(material) iferr_ignore("A material left out of a run that has no memory.");
	}
	if (selected.IsEmpty())
	{
		run.status = "No material is selected in the Material Manager: nothing was converted."_s;
		cinema::StatusSetText("Cycles Render: "_s + run.status);
		return;
	}

	// Every material is made before the document changes, so the run is one undo step and an error leaves nothing half done.
	DocumentKeeper keeper(doc, run);
	ConvertOptions options = ConvertOptions::FromDocument(doc);
	options.keeper = &keeper;
	maxon::BaseArray<Converted> made;
	finally
	{
		for (Converted& one : made)
			cinema::BaseMaterial::Free(one.made);
	};
	for (maxon::Int i = 0; i < selected.GetCount(); ++i)
	{
		cinema::BaseMaterial* const original = selected[i];
		const CONVERTIBLE kind = GetConvertibleKind(original);
		if (!CanConvert(kind))
		{
			if (kind == CONVERTIBLE::IS_CYCLES)
				++run.passedCycles;
			else if (kind == CONVERTIBLE::OCTANE_NOT_LOADED || kind == CONVERTIBLE::REDSHIFT_NOT_LOADED)
				++run.passedNotLoaded;
			else
				++run.passedOther;
			Say(run, FormatString("\"@\" is not converted to a Cycles material: it is @.", original->GetName(), DescribeConvertibleKind(kind)));
			continue;
		}
		cinema::StatusSetText(FormatString("Cycles Render: converting \"@\" to a Cycles material", original->GetName()));
		cinema::StatusSetBar(cinema::Int32(100 * i / selected.GetCount()));
		ConvertReport report;
		iferr (cinema::BaseMaterial* material = ConvertToCyclesMaterial(doc, original, options, report))
		{
			++run.failed;
			Say(run, FormatString("\"@\" could not be converted to a Cycles material: @", original->GetName(), err.GetMessage()));
			continue;
		}
		if (!material)
		{
			++run.failed;
			for (const maxon::String& line : report.lines)
				Say(run, line);
			continue;
		}
		material->SetName(FormatString("@ (Cycles)", original->GetName()));
		Converted one;
		one.original = original;
		one.made = material;
		iferr (made.Append(one))
		{
			cinema::BaseMaterial::Free(material);
			++run.failed;
			continue;
		}
		++run.converted;
		if (report.lines.IsPopulated())
			++run.withNotes;
		run.made.Append(maxon::String(material->GetName())) iferr_ignore("Only for the tests' record.");
		Say(run, FormatString("Converted \"@\" (@) to the Cycles material \"@\": @, @, @ kept, @.", original->GetName(), DescribeConvertibleKind(kind),
			material->GetName(), Count(report.nodes, "node"), Count(report.wires, "wire"), Count(report.files, "picture"), Count(report.lines.GetCount(), "note")));
		for (const maxon::String& line : report.lines)
			Say(run, line);
	}
	if (keeper.IsRefused())
	{
		Say(run, "No folder was chosen for the pictures the conversion made: the converted materials name files of this session, which are deleted when the "
			"document is closed. Save the document and convert again to keep them in its \"tex\" folder."_s);
	}

	// One undo step: the new materials beside their originals, the tags, and the selection (selected after EndUndo it would be a
	// step of its own, docs/reference/c4d-sdk.md, "Undo and selection").
	if (!made.IsEmpty())
	{
		doc->StartUndo();
		for (maxon::Int i = 0; i < made.GetCount(); ++i)
		{
			Converted& one = made[i];
			doc->InsertMaterial(one.made, one.original);
			doc->AddUndo(cinema::UNDOTYPE::NEWOBJ, one.made);
			if (replace)
				ReplaceOnObjects(doc, doc->GetFirstObject(), one.original, one.made, run);
			doc->SetActiveMaterial(one.made, i == 0 ? SELECTION_NEW : SELECTION_ADD);
			one.made = nullptr;   // the document's now
		}
		doc->EndUndo();
		cinema::EventAdd();
	}
	run.status = StatusLine(run);
	cinema::StatusClear();
	cinema::StatusSetText("Cycles Render: "_s + run.status);
	ApplicationOutput("Cycles Render: @", run.status);
}

//----------------------------------------------------------------------------------------
// The options dialog (the cog beside the command's menu entry): "Replace on Objects", remembered in the preferences.
//----------------------------------------------------------------------------------------
enum
{
	ID_OPTION_REPLACE = 1000,
	ID_OPTION_TEXT_1,
	ID_OPTION_TEXT_2
};

class ConvertOptionsDialog : public cinema::GeDialog
{
public:
	virtual cinema::Bool CreateLayout() override
	{
		SetTitle(cinema::GeLoadString(IDS_CONVERT_TO_CYCLES_MATERIAL_NAME));
		GroupBegin(0, cinema::BFH_SCALEFIT, 1, 0, maxon::String(), 0);
		GroupBorderSpace(10, 8, 10, 6);
		GroupSpace(4, 4);
		AddCheckbox(ID_OPTION_REPLACE, cinema::BFH_LEFT, 0, 0, "Replace on Objects"_s);
		AddStaticText(ID_OPTION_TEXT_1, cinema::BFH_LEFT, 0, 0, "Points the texture tags of each material at its conversion; undo takes it back."_s, 0);
		AddStaticText(ID_OPTION_TEXT_2, cinema::BFH_LEFT, 0, 0, "A tag's projection, offset and tiles are not converted."_s, 0);
		GroupEnd();
		AddDlgGroup(cinema::DLG_OK | cinema::DLG_CANCEL);
		return true;
	}

	virtual cinema::Bool InitValues() override
	{
		SetBool(ID_OPTION_REPLACE, GetConvertReplaceOnObjects());
		_accepted = false;
		return true;
	}

	virtual cinema::Bool Command(cinema::Int32 id, const cinema::BaseContainer& msg) override
	{
		if (id == IDC_OK)
		{
			cinema::Bool replace = false;
			GetBool(ID_OPTION_REPLACE, replace);
			SetConvertReplaceOnObjects(replace);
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

static ConvertOptionsDialog* g_optionsShown = nullptr;   // ShowConvertOptionsDialog's, not waited for

maxon::Bool ShowConvertOptionsDialog(maxon::Bool show)
{
	if (show)
	{
		if (!g_optionsShown)
			g_optionsShown = NewObjClear(ConvertOptionsDialog);
		return g_optionsShown && (g_optionsShown->IsOpen() || g_optionsShown->Open(cinema::DLG_TYPE::ASYNC, ID_CONVERT_TO_CYCLES_MATERIAL, -1, -1, 0, 0, 1));
	}
	if (g_optionsShown)
		g_optionsShown->Close();
	return false;
}

void FreeConvertOptionsDialog()
{
	if (g_optionsShown)
		g_optionsShown->Close();
	DeleteObj(g_optionsShown);
}

//----------------------------------------------------------------------------------------
// The command.
//----------------------------------------------------------------------------------------
static maxon::Bool HasSelectedMaterial(cinema::BaseDocument* doc)
{
	for (cinema::BaseMaterial* material = doc ? doc->GetFirstMaterial() : nullptr; material; material = material->GetNext())
	{
		if (material->GetBit(BIT_ACTIVE))
			return true;
	}
	return false;
}

class ConvertToCyclesCommand : public cinema::CommandData
{
public:
	virtual cinema::Bool Execute(cinema::BaseDocument* doc, cinema::GeDialog* parentManager) override
	{
		ConvertSelected(doc, GetConvertReplaceOnObjects());
		return true;
	}

	// The cog: the options, then the conversion with them (as Cinema 4D's commands with options do); Cancel converts nothing.
	virtual cinema::Bool ExecuteOptionID(cinema::BaseDocument* doc, cinema::Int32 plugid, cinema::Int32 subid, cinema::GeDialog* parentManager) override
	{
		ConvertOptionsDialog dialog;
		dialog.Open(cinema::DLG_TYPE::MODAL, ID_CONVERT_TO_CYCLES_MATERIAL, -1, -1, 0, 0, 0);
		if (dialog.IsAccepted())
			ConvertSelected(doc, GetConvertReplaceOnObjects());
		return true;
	}

	// Greyed while nothing is selected in the Material Manager.
	virtual cinema::Int32 GetState(cinema::BaseDocument* doc, cinema::GeDialog* parentManager) override
	{
		return HasSelectedMaterial(doc) ? cinema::CMD_ENABLED : 0;
	}
};

cinema::Bool RegisterConvertCommands()
{
	ConvertToCyclesCommand* const command = NewObjClear(ConvertToCyclesCommand);
	if (!command)
		return false;
	// The icon of the command "Cycles Material": what it makes.
	cinema::BaseBitmap* icon = cinema::BaseBitmap::Alloc();
	if (icon && icon->Init(cinema::GeGetPluginResourcePath() + cinema::Filename("icons"_s) + cinema::Filename("cyclesrender_grey.png"_s)) != cinema::IMAGERESULT::OK)
		cinema::BaseBitmap::Free(icon);
	const cinema::Bool registered = cinema::RegisterCommandPlugin(ID_CONVERT_TO_CYCLES_MATERIAL, cinema::GeLoadString(IDS_CONVERT_TO_CYCLES_MATERIAL_NAME),
		PLUGINFLAG_HIDEPLUGINMENU | PLUGINFLAG_COMMAND_OPTION_DIALOG, icon,
		"Convert the selected Standard, Redshift, Standard node and Octane materials to materials of Cycles nodes"_s, command);
	cinema::BaseBitmap::Free(icon);
	return registered;
}

} // namespace cyclesrender
