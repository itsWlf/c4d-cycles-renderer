// SPDX-License-Identifier: Apache-2.0
// The convert commands (convert_command.h). Reading order: the commands' kinds (ConvertKind: what each makes, in its words),
// DocumentKeeper (where pictures go), ConvertSelected (one run: every material made first, then inserted in one undo step), the
// options dialog, the commands.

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
#include "convert_from_cycles.h"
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

//----------------------------------------------------------------------------------------
// What each command makes, in its words. The command that converts to Cycles looks at each material's kind
// (convert_material.h); the others take materials of Cycles nodes to their target (convert_from_cycles.h).
//----------------------------------------------------------------------------------------
struct ConvertKind
{
	cinema::Int32 id;
	maxon::Bool toCycles;
	CONVERT_TARGET target;      ///< for !toCycles
	const maxon::Char* word;    ///< "Cycles", "Redshift": "<name> (Redshift)", "a Redshift material"
	cinema::Int32 name;         ///< the command's name (c4d_symbols.h)
	const maxon::Char* help;
};

static const ConvertKind CONVERT_KINDS[] = {
	{ ID_CONVERT_TO_CYCLES_MATERIAL, true, CONVERT_TARGET::REDSHIFT, "Cycles", IDS_CONVERT_TO_CYCLES_MATERIAL_NAME,
		"Convert the selected Standard, Redshift, Standard node and Octane materials to materials of Cycles nodes" },
	{ ID_CONVERT_TO_REDSHIFT_MATERIAL, false, CONVERT_TARGET::REDSHIFT, "Redshift", IDS_CONVERT_TO_REDSHIFT_MATERIAL_NAME,
		"Convert the selected materials of Cycles nodes to Redshift materials" },
	{ ID_CONVERT_TO_OCTANE_MATERIAL, false, CONVERT_TARGET::OCTANE, "Octane", IDS_CONVERT_TO_OCTANE_MATERIAL_NAME,
		"Convert the selected materials of Cycles nodes to Octane materials" },
	{ ID_CONVERT_TO_STANDARD_NODE_MATERIAL, false, CONVERT_TARGET::STANDARD_NODES, "Standard Node", IDS_CONVERT_TO_STANDARD_NODE_MATERIAL_NAME,
		"Convert the selected materials of Cycles nodes to Standard node materials (look-alikes: that node space has no Principled BSDF)" },
};

static const ConvertKind& KindOf(cinema::Int32 command)
{
	for (const ConvertKind& kind : CONVERT_KINDS)
	{
		if (kind.id == command)
			return kind;
	}
	return CONVERT_KINDS[0];
}

// Where a command's options are kept: each command its own: converting to
// Cycles is mostly done to render with Cycles Render (the objects should then wear the conversion), converting to Redshift mostly
// to hand a material on (the objects should keep the original), so one remembered choice would be wrong for one of them half the
// time. To share one choice, return ID_CONVERT_TO_CYCLES_MATERIAL here.
static cinema::Int32 SettingsId(cinema::Int32 command)
{
	return command;
}

maxon::Bool GetConvertReplaceOnObjects(cinema::Int32 command)
{
	const cinema::BaseContainer* const stored = cinema::GetWorldPluginData(SettingsId(command));
	return stored && stored->GetBool(CONVERT_OPTION_REPLACE_ON_OBJECTS, false);
}

static void SetConvertReplaceOnObjects(cinema::Int32 command, maxon::Bool replace)
{
	cinema::BaseContainer data;
	data.SetBool(CONVERT_OPTION_REPLACE_ON_OBJECTS, replace);
	cinema::SetWorldPluginData(SettingsId(command), data, true);
}

static void Say(ConvertRun& run, const maxon::String& line)
{
	ApplicationOutput("Cycles Render: @", line);
	run.console.Append(line) iferr_ignore("The console has it already.");
}

//----------------------------------------------------------------------------------------
// Where the pictures of a conversion go (0.4.0): "tex" beside a saved document, which Cinema 4D searches for textures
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
			Say(_run, FormatString("The folder \"@\" for the pictures the conversion made could not be created: the converted materials name files of this session, which "
				"are deleted when the document is closed.", _folder.GetString()));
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

	/// True when a document never saved was given no folder (the dialog cancelled); not when a folder could not be made.
	maxon::Bool IsRefused() const { return _refused; }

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
			_refused = !_folder.IsPopulated();
		}
		_run.folder = _folder.GetString();
	}

	cinema::BaseDocument* _doc;
	ConvertRun& _run;
	maxon::Bool _decided = false;
	maxon::Bool _refused = false;
	cinema::Filename _folder;
};

// One material made, before it is inserted.
struct Converted
{
	cinema::BaseMaterial* original = nullptr;
	cinema::BaseMaterial* made = nullptr;
	maxon::Bool part = false;   ///< a material the conversion of the one before needs (an Octane Mix's); inserted after it, not on the objects
};

// The texture tags of @p op and of everything below it that wear @p original, pointed at @p made (undo recorded by the caller's
// step); what the converted material cannot keep of a tag said in the console. The tag's placement: a material of Cycles nodes
// ignores it; the other renderers place their materials by it (docs/reference/c4d-sdk.md, "A texture tag on a Redshift material").
static void ReplaceOnObjects(cinema::BaseDocument* doc, cinema::BaseObject* op, cinema::BaseMaterial* original, cinema::BaseMaterial* made, const ConvertKind& kind,
	ConvertRun& run)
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
				const maxon::Bool plain = TextureMapping::Read(texture).IsPlain();
				if (!plain && kind.toCycles)
				{
					Say(run, FormatString("Material \"@\": the texture tag on \"@\" places it with a projection, offset or tiles that a converted material does not "
						"hold (a conversion is made as on UVW mapping); with \"@\" the tag's placement is not used.", original->GetName(), op->GetName(), made->GetName()));
				}
				else if (!plain)
				{
					const maxon::String renderer = kind.target == CONVERT_TARGET::STANDARD_NODES ? "Cinema 4D's Standard renderer"_s : maxon::String(kind.word);
					Say(run, FormatString("Material \"@\": the texture tag on \"@\" has a projection, offset or tiles, which a material of Cycles nodes ignores; @ places \"@\" by "
						"them, so its pictures may lie differently than before. Set the tag to UVW Mapping without offset and tiles to keep the look.", original->GetName(),
						op->GetName(), renderer, made->GetName()));
				}
				if (below && MaterialExporter::HasAlpha(original))
				{
					Say(run, FormatString("Material \"@\": on \"@\" its alpha let the material below show through; \"@\" has its alpha as transparency of its own, "
						"so the scene behind shows there instead.", original->GetName(), op->GetName(), made->GetName()));
				}
			}
			below = true;
		}
		ReplaceOnObjects(doc, op->GetDown(), original, made, kind, run);
	}
}

// "3 nodes", "1 node".
static maxon::String Count(maxon::Int count, const maxon::Char* what)
{
	// (Not "@@": FormatString reads it as a literal "@".)
	return FormatString("@ @", count, maxon::String(what)) + (count == 1 ? maxon::String() : "s"_s);
}

// "Converted 3 materials to Cycles materials; 1 with notes in the console; 2 passed over (...)".
static maxon::String StatusLine(const ConvertRun& run, const ConvertKind& kind)
{
	const maxon::String word(kind.word);
	maxon::String line = run.converted == 1 ? FormatString("Converted 1 material to @ material", WithArticle(word))
		: FormatString("Converted @ materials to ", run.converted) + word + " materials"_s;
	if (run.withNotes > 0)
		line += FormatString("; @ with notes in the console", run.withNotes);
	if (run.failed > 0)
		line += FormatString("; @ could not be converted (see the console)", run.failed);
	const maxon::Int passed = run.passedCycles + run.passedNotLoaded + run.passedOther + run.passedNotCycles + run.passedWorld;
	if (passed > 0)
	{
		maxon::String why;
		if (run.passedNotCycles > 0)
			why += FormatString("@ not of Cycles nodes", run.passedNotCycles);
		if (run.passedWorld > 0)
			why += (why.IsPopulated() ? ", "_s : maxon::String()) + Count(run.passedWorld, "world material");
		if (run.passedCycles > 0)
			why += FormatString("@ already of Cycles nodes", run.passedCycles);
		if (run.passedNotLoaded > 0)
			why += (why.IsPopulated() ? ", "_s : maxon::String()) + FormatString("@ of a renderer that is not loaded", run.passedNotLoaded);
		if (run.passedOther > 0)
			why += (why.IsPopulated() ? ", "_s : maxon::String()) + FormatString("@ of a kind that cannot be converted", run.passedOther);
		line += FormatString("; @ passed over (@)", passed, why);
	}
	if (run.replace && run.converted > 0)
		line += FormatString("; @ texture tag@ now use@ them", run.tags, run.tags == 1 ? maxon::String() : "s"_s, run.tags == 1 ? "s"_s : maxon::String());
	return line;
}

// One material converted the way of @p kind, or passed over (counted in @p run, said in the console).
// @return  The material made (the caller owns it), or nullptr.
static cinema::BaseMaterial* ConvertOne(cinema::BaseDocument* doc, cinema::BaseMaterial* original, const ConvertKind& kind, const ConvertOptions& options,
	ConvertRun& run, ConvertReport& report, maxon::String& described, maxon::BaseArray<cinema::BaseMaterial*>& parts);

// One run of a convert command on the materials selected in @p doc.
static void ConvertSelected(cinema::BaseDocument* doc, maxon::Bool replace, const ConvertKind& kind)
{
	ConvertRun& run = g_lastRun;
	run = ConvertRun();
	run.command = kind.id;
	run.replace = replace;
	const maxon::String word(kind.word);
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
		cinema::StatusSetBar(cinema::Int32(100 * i / selected.GetCount()));
		ConvertReport report;
		maxon::String described;
		maxon::BaseArray<cinema::BaseMaterial*> parts;
		cinema::BaseMaterial* material = ConvertOne(doc, original, kind, options, run, report, described, parts);
		if (!material)
			continue;
		material->SetName(FormatString("@ (", original->GetName()) + word + ")"_s);
		Converted one;
		one.original = original;
		one.made = material;
		iferr (made.Append(one))
		{
			cinema::BaseMaterial::Free(material);
			for (cinema::BaseMaterial* part : parts)
				cinema::BaseMaterial::Free(part);
			++run.failed;
			continue;
		}
		for (cinema::BaseMaterial* part : parts)
		{
			// "Gold (Octane) A": a part is named after the material it belongs to (the writer names it "A", "B", ...).
			part->SetName(FormatString("@ @", material->GetName(), part->GetName()));
			Converted piece;
			piece.original = original;
			piece.made = part;
			piece.part = true;
			iferr (made.Append(piece))
				cinema::BaseMaterial::Free(part);
		}
		++run.converted;
		if (report.lines.IsPopulated())
			++run.withNotes;
		run.made.Append(maxon::String(material->GetName())) iferr_ignore("Only for the tests' record.");
		Say(run, FormatString("Converted \"@\" (@) to the ", original->GetName(), described) + word + FormatString(" material \"@\": @, @, @ kept, @.",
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
		cinema::BaseMaterial* previous = nullptr;
		for (maxon::Int i = 0; i < made.GetCount(); ++i)
		{
			Converted& one = made[i];
			doc->InsertMaterial(one.made, one.part && previous ? previous : one.original);
			previous = one.made;
			doc->AddUndo(cinema::UNDOTYPE::NEWOBJ, one.made);
			if (replace && !one.part)
				ReplaceOnObjects(doc, doc->GetFirstObject(), one.original, one.made, kind, run);
			doc->SetActiveMaterial(one.made, i == 0 ? SELECTION_NEW : SELECTION_ADD);
			one.made = nullptr;   // the document's now
		}
		doc->EndUndo();
		cinema::EventAdd();
	}
	run.status = StatusLine(run, kind);
	cinema::StatusClear();
	cinema::StatusSetText("Cycles Render: "_s + run.status);
	ApplicationOutput("Cycles Render: @", run.status);
}

static cinema::BaseMaterial* ConvertOne(cinema::BaseDocument* doc, cinema::BaseMaterial* original, const ConvertKind& kind, const ConvertOptions& options,
	ConvertRun& run, ConvertReport& report, maxon::String& described, maxon::BaseArray<cinema::BaseMaterial*>& parts)
{
	const maxon::String word(kind.word);
	if (kind.toCycles)
	{
		const CONVERTIBLE convertible = GetConvertibleKind(original);
		if (!CanConvert(convertible))
		{
			if (convertible == CONVERTIBLE::IS_CYCLES)
				++run.passedCycles;
			else if (convertible == CONVERTIBLE::OCTANE_NOT_LOADED || convertible == CONVERTIBLE::REDSHIFT_NOT_LOADED)
				++run.passedNotLoaded;
			else
				++run.passedOther;
			Say(run, FormatString("\"@\" is not converted to a Cycles material: it is @.", original->GetName(), DescribeConvertibleKind(convertible)));
			return nullptr;
		}
		described = DescribeConvertibleKind(convertible);
		cinema::StatusSetText(FormatString("Cycles Render: converting \"@\" to a Cycles material", original->GetName()));
		iferr (cinema::BaseMaterial* material = ConvertToCyclesMaterial(doc, original, options, report))
		{
			++run.failed;
			for (const maxon::String& line : report.lines)
				Say(run, line);
			Say(run, FormatString("\"@\" could not be converted to a Cycles material: @", original->GetName(), err.GetMessage()));
			return nullptr;
		}
		if (!material)
		{
			++run.failed;
			for (const maxon::String& line : report.lines)
				Say(run, line);
		}
		return material;
	}

	// From Cycles nodes: only materials of Cycles nodes with a surface.
	const CONVERT_FROM_REFUSAL refusal = GetConvertFromRefusal(original);
	if (refusal != CONVERT_FROM_REFUSAL::NONE)
	{
		if (refusal == CONVERT_FROM_REFUSAL::WORLD)
			++run.passedWorld;
		else
			++run.passedNotCycles;
		const maxon::String why = refusal == CONVERT_FROM_REFUSAL::WORLD ? "a world material, which has no surface to convert"_s
			: DescribeConvertibleKind(GetConvertibleKind(original)) + ", not a material of Cycles nodes"_s;
		Say(run, FormatString("\"@\" is not converted to ", original->GetName()) + WithArticle(word) + FormatString(" material: it is @.", why));
		return nullptr;
	}
	described = "a material of Cycles nodes"_s;
	cinema::StatusSetText(FormatString("Cycles Render: converting \"@\" to ", original->GetName()) + WithArticle(word) + " material"_s);
	ConvertFromCyclesOptions from;
	from.keeper = options.keeper;
	from.eevee = options.eevee;
	from.places = options.places;
	from.names = options.names;
	maxon::BaseArray<cinema::BaseMaterial*> made;
	iferr (ConvertFromCyclesMaterial(doc, original, kind.target, from, made, report))
	{
		for (cinema::BaseMaterial* material : made)
			cinema::BaseMaterial::Free(material);
		++run.failed;
		for (const maxon::String& line : report.lines)
			Say(run, line);
		Say(run, FormatString("\"@\" could not be converted to ", original->GetName()) + WithArticle(word) + FormatString(" material: @", err.GetMessage()));
		return nullptr;
	}
	if (made.IsEmpty())
	{
		++run.failed;
		for (const maxon::String& line : report.lines)
			Say(run, line);
		return nullptr;
	}
	for (maxon::Int i = 1; i < made.GetCount(); ++i)
	{
		iferr (parts.Append(made[i]))
			cinema::BaseMaterial::Free(made[i]);
	}
	return made[0];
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
	explicit ConvertOptionsDialog(cinema::Int32 command) : _command(command) { }

	virtual cinema::Bool CreateLayout() override
	{
		SetTitle(cinema::GeLoadString(KindOf(_command).name));
		GroupBegin(0, cinema::BFH_SCALEFIT, 1, 0, maxon::String(), 0);
		GroupBorderSpace(10, 8, 10, 6);
		GroupSpace(4, 4);
		AddCheckbox(ID_OPTION_REPLACE, cinema::BFH_LEFT, 0, 0, "Replace on Objects"_s);
		AddStaticText(ID_OPTION_TEXT_1, cinema::BFH_LEFT, 0, 0, "Points the texture tags of each material at its conversion; undo takes it back."_s, 0);
		AddStaticText(ID_OPTION_TEXT_2, cinema::BFH_LEFT, 0, 0, KindOf(_command).toCycles
			? "A tag's projection, offset and tiles are not converted."_s
			: "A tag's projection, offset and tiles, which Cycles nodes ignore, place the converted material."_s, 0);
		GroupEnd();
		AddDlgGroup(cinema::DLG_OK | cinema::DLG_CANCEL);
		return true;
	}

	virtual cinema::Bool InitValues() override
	{
		SetBool(ID_OPTION_REPLACE, GetConvertReplaceOnObjects(_command));
		_accepted = false;
		return true;
	}

	virtual cinema::Bool Command(cinema::Int32 id, const cinema::BaseContainer& msg) override
	{
		if (id == IDC_OK)
		{
			cinema::Bool replace = false;
			GetBool(ID_OPTION_REPLACE, replace);
			SetConvertReplaceOnObjects(_command, replace);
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
	cinema::Int32 GetCommand() const { return _command; }

private:
	cinema::Int32 _command;
	maxon::Bool _accepted = false;
};

static ConvertOptionsDialog* g_optionsShown = nullptr;   // ShowConvertOptionsDialog's, not waited for

maxon::Bool ShowConvertOptionsDialog(maxon::Bool show, cinema::Int32 command)
{
	if (show)
	{
		if (g_optionsShown && g_optionsShown->GetCommand() != command)
		{
			g_optionsShown->Close();
			DeleteObj(g_optionsShown);
		}
		if (!g_optionsShown)
			g_optionsShown = NewObjClear(ConvertOptionsDialog, command);
		return g_optionsShown && (g_optionsShown->IsOpen() || g_optionsShown->Open(cinema::DLG_TYPE::ASYNC, command, -1, -1, 0, 0, 1));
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
// The commands: one class, one instance per command.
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

class ConvertCommand : public cinema::CommandData
{
public:
	explicit ConvertCommand(cinema::Int32 command) : _command(command) { }

	virtual cinema::Bool Execute(cinema::BaseDocument* doc, cinema::GeDialog* parentManager) override
	{
		ConvertSelected(doc, GetConvertReplaceOnObjects(_command), KindOf(_command));
		return true;
	}

	// The cog: the options, then the conversion with them (as Cinema 4D's commands with options do); Cancel converts nothing.
	virtual cinema::Bool ExecuteOptionID(cinema::BaseDocument* doc, cinema::Int32 plugid, cinema::Int32 subid, cinema::GeDialog* parentManager) override
	{
		ConvertOptionsDialog dialog(_command);
		dialog.Open(cinema::DLG_TYPE::MODAL, _command, -1, -1, 0, 0, 0);
		if (dialog.IsAccepted())
			ConvertSelected(doc, GetConvertReplaceOnObjects(_command), KindOf(_command));
		return true;
	}

	// Greyed while nothing is selected in the Material Manager, and while the renderer it makes materials for is not loaded.
	virtual cinema::Int32 GetState(cinema::BaseDocument* doc, cinema::GeDialog* parentManager) override
	{
		const ConvertKind& kind = KindOf(_command);
		if (!kind.toCycles && !IsConvertTargetAvailable(kind.target))
			return 0;
		return HasSelectedMaterial(doc) ? cinema::CMD_ENABLED : 0;
	}

private:
	cinema::Int32 _command;
};

cinema::Bool RegisterConvertCommands()
{
	cinema::Bool all = true;
	for (const ConvertKind& kind : CONVERT_KINDS)
	{
		ConvertCommand* const command = NewObjClear(ConvertCommand, kind.id);
		if (!command)
			return false;
		// The plugin's grey icon: the commands are Cycles Render's, whatever they make.
		cinema::BaseBitmap* icon = cinema::BaseBitmap::Alloc();
		if (icon && icon->Init(cinema::GeGetPluginResourcePath() + cinema::Filename("icons"_s) + cinema::Filename("cyclesrender_grey.png"_s)) != cinema::IMAGERESULT::OK)
			cinema::BaseBitmap::Free(icon);
		const cinema::Bool registered = cinema::RegisterCommandPlugin(kind.id, cinema::GeLoadString(kind.name), PLUGINFLAG_HIDEPLUGINMENU | PLUGINFLAG_COMMAND_OPTION_DIALOG,
			icon, maxon::String(kind.help), command);
		cinema::BaseBitmap::Free(icon);
		all = all && registered;
	}
	return all;
}

} // namespace cyclesrender
