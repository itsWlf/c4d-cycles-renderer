// SPDX-License-Identifier: Apache-2.0
// "Import Texture Folders" without its window (import_run.h). Reading order: the options, reading folders, the words for what was found, the run.

#include "c4d.h"
#include "c4d_basematerial.h"
#include "c4d_file.h"

#include "../ids.h"
#include "import_run.h"

namespace cyclesrender
{

// ---- The options -----------------------------------------------------------------------------------------------------

// Keys of the container under the command's id in Cinema 4D's preferences. Never renumber, never reuse.
enum
{
	OPTION_HEIGHT = 1000,							///< HEIGHTUSE
	OPTION_MULTIPLY_OCCLUSION = 1001,
	OPTION_DIRECTX = 1002,
	OPTION_SIZE = 1003
};

ImportOptions GetImportOptions()
{
	ImportOptions options;
	const cinema::BaseContainer* const stored = cinema::GetWorldPluginData(ID_IMPORT_TEXTURE_FOLDERS);
	if (!stored)
		return options;
	const cinema::Int32 height = stored->GetInt32(OPTION_HEIGHT, cinema::Int32(options.materials.height));
	if (height >= cinema::Int32(HEIGHTUSE::BOTH) && height <= cinema::Int32(HEIGHTUSE::UNWIRED))
		options.materials.height = HEIGHTUSE(height);
	options.materials.multiplyOcclusion = stored->GetBool(OPTION_MULTIPLY_OCCLUSION, options.materials.multiplyOcclusion);
	options.sets.directX = stored->GetBool(OPTION_DIRECTX, options.sets.directX);
	options.sets.size = stored->GetInt32(OPTION_SIZE, options.sets.size);
	return options;
}

void SetImportOptions(const ImportOptions& options)
{
	cinema::BaseContainer data;
	data.SetInt32(OPTION_HEIGHT, cinema::Int32(options.materials.height));
	data.SetBool(OPTION_MULTIPLY_OCCLUSION, options.materials.multiplyOcclusion);
	data.SetBool(OPTION_DIRECTX, options.sets.directX);
	data.SetInt32(OPTION_SIZE, options.sets.size);
	cinema::SetWorldPluginData(ID_IMPORT_TEXTURE_FOLDERS, data, true);
}

// ---- Reading folders -------------------------------------------------------------------------------------------------

// What a folder is read to at most: someone can drop a whole disk.
static const maxon::Int DEEPEST = 8;
static const maxon::Int MOST_PICTURES = 20000;

// The file types that are pictures for Cinema 4D and Blender alike.
static maxon::Bool IsPictureName(const maxon::String& name)
{
	static const maxon::Char* const TYPES[] = { ".png", ".jpg", ".jpeg", ".tif", ".tiff", ".exr", ".hdr", ".tga", ".bmp", ".psd", ".jp2", ".webp" };
	const maxon::String small = name.ToLower();
	for (const maxon::Char* const type : TYPES)
	{
		if (small.EndsWith(maxon::String(type)))
			return true;
	}
	return false;
}

static maxon::Bool IsTexturesName(const maxon::String& name)
{
	const maxon::String small = name.ToLower();
	return small == "textures"_s || small == "tex"_s || small == "maps"_s;
}

// (Types of this file alone.)
namespace
{

struct FolderEntry
{
	maxon::String name;
	maxon::Bool folder = false;
};

// What is in @p folder, by name.
maxon::Result<void> ListFolder(const cinema::Filename& folder, maxon::BaseArray<FolderEntry>& entries)
{
	iferr_scope;
	cinema::AutoAlloc<cinema::BrowseFiles> browse;
	if (!browse)
		return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
	browse->Init(folder, 0);
	while (browse->GetNext())
	{
		if (browse->IsHidden())
			continue;
		FolderEntry entry;
		entry.name = browse->GetFilename().GetString();
		entry.folder = browse->IsDir();
		// (Mostly listed in this order already: the place is looked for from the end.)
		maxon::Int at = entries.GetCount();
		while (at > 0 && entries[at - 1].name.ToLower().Compare(entry.name.ToLower()) == maxon::COMPARERESULT::GREATER)
			--at;
		entries.Insert(at, std::move(entry)) iferr_return;
	}
	return maxon::OK;
}

class FolderReader
{
public:
	explicit FolderReader(ImportFind& find) : _find(find) { }

	/// Reads @p folder and the ones below it. @p above: the folder its pictures belong to; nullptr: they are its own. @p size: said by a folder.
	maxon::Result<void> Read(const cinema::Filename& folder, const maxon::String& name, TextureFolder* above, maxon::Int32 size, maxon::Int depth)
	{
		iferr_scope;
		maxon::BaseArray<FolderEntry> entries;
		ListFolder(folder, entries) iferr_return;
		TextureFolder own;
		own.name = name;
		own.path = folder;
		TextureFolder& target = above ? *above : own;
		maxon::BaseArray<maxon::Int> below;
		for (maxon::Int i = 0; i < entries.GetCount(); ++i)
		{
			const FolderEntry& entry = entries[i];
			const cinema::Filename path = folder + cinema::Filename(entry.name);
			if (!entry.folder)
			{
				if (!IsPictureName(entry.name))
				{
					target.others.Append(entry.name) iferr_return;
				}
				else if (_pictures++ < MOST_PICTURES)
				{
					TextureFile& file = target.pictures.Append() iferr_return;
					file.name = entry.name;
					file.path = path;
					file.size = size;
				}
				else
				{
					_find.problem = FormatString("more than @ pictures: the rest was not looked at", MOST_PICTURES);
				}
				continue;
			}
			if (MapWords::IsPreviewWord(entry.name.ToLower()))
			{
				_find.skipped.Append(entry.name) iferr_return;
				continue;
			}
			if (depth >= DEEPEST)
			{
				_find.problem = FormatString("folders more than @ deep were not looked at", DEEPEST);
				continue;
			}
			maxon::Int32 said = size;
			if (IsTexturesName(entry.name) || IsSizeName(entry.name, said))
			{
				Read(path, entry.name, &target, said, depth + 1) iferr_return;
			}
			else
			{
				below.Append(i) iferr_return;
			}
		}
		if (!above && own.pictures.IsPopulated())
		{
			_folders.Append(std::move(own)) iferr_return;
		}
		for (const maxon::Int i : below)
		{
			Read(folder + cinema::Filename(entries[i].name), entries[i].name, nullptr, 0, depth + 1) iferr_return;
		}
		return maxon::OK;
	}

	maxon::BaseArray<TextureFolder>& GetFolders() { return _folders; }

private:
	ImportFind& _find;
	maxon::BaseArray<TextureFolder> _folders;
	maxon::Int _pictures = 0;
};

} // namespace

// What a file with a number is: one of a sequence, one of a set of tiles, or a single picture. THE ONE PLACE where the import asks this: the rule is the image
// nodes' own (DetectImage), and what it answers is written into the node as it is (set_material.cpp, AddPicture).
// (For a movie DetectImage would ask a Blender for its length, which takes seconds. No movie comes here: IsPictureName() knows no such file type.)
static maxon::Result<void> DetectNumbered(const cinema::Filename& file, NumberedPicture& found)
{
	iferr_scope;
	found.image = DetectImage(cinema::MaxonConvert(file, cinema::MAXONCONVERTMODE::NONE)) iferr_return;
	ImageTiles tiles = FindImageTiles(file) iferr_return;
	if (found.image.source == IMAGESOURCE::TILED)
		found.tiles = std::move(tiles.files);
	else if (tiles.named)
		found.outside = tiles.outside;
	return maxon::OK;
}

maxon::Result<void> FindImport(const cinema::Filename& root, const TextureSetOptions& options, ImportFind& find)
{
	iferr_scope;
	find.folders.Reset();
	find.skipped.Reset();
	find.problem = maxon::String();
	if (!cinema::GeFExist(root, true))
	{
		find.problem = "the folder is not there"_s;
		return maxon::OK;
	}
	// A folder "textures" is called like the one it is in.
	maxon::String name = root.GetFileString();
	if (IsTexturesName(name) && root.GetDirectory().GetFileString().IsPopulated())
		name = root.GetDirectory().GetFileString();
	FolderReader reader(find);
	reader.Read(root, name, nullptr, 0, 0) iferr_return;

	MapWords words;
	words.AddPreferences() iferr_return;
	const NumberedFinder finder = DetectNumbered;
	for (TextureFolder& folder : reader.GetFolders())
	{
		FolderFind& one = find.folders.Append() iferr_return;
		one.folder = folder.name;
		one.others = std::move(folder.others);
		FindTextureSets(folder, words, options, finder, one.found) iferr_return;
	}
	// "wood_1K" and "wood_2K" are both called "wood": such sets get their folders' whole names.
	maxon::BaseArray<TextureSet*> sets;
	for (FolderFind& folder : find.folders)
	{
		for (TextureSet& set : folder.found.sets)
		{
			sets.Append(&set) iferr_return;
		}
	}
	maxon::HashMap<maxon::String, maxon::Int> names;
	for (const TextureSet* const set : sets)
	{
		maxon::Bool created = false;
		maxon::Int& count = names.InsertKey(set->name, created) iferr_return;
		count = created ? 1 : count + 1;
	}
	for (TextureSet* const set : sets)
	{
		const auto* const known = names.Find(set->name);
		if (known && known->GetValue() > 1 && set->fullName.IsPopulated())
			set->name = set->fullName;
	}
	return maxon::OK;
}

// ---- What was found, in words ----------------------------------------------------------------------------------------

maxon::Int ImportFind::CountSets() const
{
	maxon::Int count = 0;
	for (const FolderFind& folder : folders)
		count += folder.found.sets.GetCount();
	return count;
}

maxon::Int ImportFind::CountUnused() const
{
	maxon::Int count = 0;
	for (const FolderFind& folder : folders)
		count += folder.found.unused.GetCount();
	return count;
}

// "3 maps", "1 map".
static maxon::String Count(maxon::Int count, const maxon::Char* what)
{
	return FormatString("@ @", count, maxon::String(what)) + (count == 1 ? maxon::String() : "s"_s);
}

// "5 maps", "5 maps, 4 tiles", "2 maps, 24 frames": tiles and frames are guesses too, to be seen before anything is made.
static maxon::String CountMaps(const TextureSet& set)
{
	maxon::Int tiles = 0;
	maxon::Int frames = 0;
	for (const TextureSetMap& map : set.maps)
	{
		tiles = maxon::Max(tiles, map.tiles);
		if (map.image.source == IMAGESOURCE::SEQUENCE)
			frames = maxon::Max(frames, map.image.sequence.files);
	}
	return Count(set.maps.GetCount(), "map") + (tiles > 0 ? ", "_s + Count(tiles, "tile") : maxon::String()) + (frames > 0 ? ", "_s + Count(frames, "frame") : maxon::String());
}

maxon::String DescribeImport(const ImportFind& find)
{
	// So many sets are named.
	static const maxon::Int NAMED = 4;
	const maxon::Int sets = find.CountSets();
	maxon::String text;
	if (find.folders.IsEmpty())
	{
		text = find.problem.IsPopulated() ? maxon::String() : "no pictures"_s;
	}
	else if (sets == 0)
	{
		text = "no material: no picture's name says which map it is"_s;
	}
	else
	{
		text = Count(sets, "material") + ": "_s;
		maxon::Int named = 0;
		for (const FolderFind& folder : find.folders)
		{
			for (const TextureSet& set : folder.found.sets)
			{
				if (named++ < NAMED)
					text += (named > 1 ? ", "_s : maxon::String()) + set.name + " ("_s + CountMaps(set) + ")"_s;
			}
		}
		if (sets > NAMED)
			text += FormatString(" and @ more", sets - NAMED);
	}
	for (const FolderFind& folder : find.folders)
	{
		for (const TextureSet& set : folder.found.sets)
		{
			if (const TextureSetMap* const packed = set.FindUnknownPacked())
				text += FormatString("; @ (@) is to be wired by hand", packed->name, maxon::String(packed->packed->name));
		}
	}
	const maxon::Int unused = find.CountUnused();
	if (unused > 0)
		text += "; "_s + Count(unused, "picture") + " not used"_s;
	if (find.problem.IsPopulated())
		text += (text.IsPopulated() ? "; "_s : maxon::String()) + find.problem;
	return text;
}

// A picture as the console and the bubble name it: "Normal wood_nor_dx.png (DirectX)".
static maxon::String DescribeMap(const TextureSetMap& map)
{
	maxon::String text = FormatString("@ @", GetTextureMapName(map.map), map.name);
	if (map.packed)
		text += FormatString(" (@)", maxon::String(map.packed->name));
	if (map.directX)
		text += " (DirectX)"_s;
	const maxon::String numbered = DescribeNumbered(map.image, map.tiles);
	if (numbered.IsPopulated())
		text += " ("_s + numbered + ")"_s;
	return text;
}

maxon::String DescribeImportInFull(const ImportFind& find, maxon::Int lines)
{
	maxon::BaseArray<maxon::String> all;
	iferr_scope_handler
	{
		return DescribeImport(find);
	};
	for (const FolderFind& folder : find.folders)
	{
		for (const TextureSet& set : folder.found.sets)
		{
			all.Append(set.name + ":"_s) iferr_return;
			for (const TextureSetMap& map : set.maps)
			{
				all.Append("   "_s + DescribeMap(map)) iferr_return;
			}
			for (const maxon::String& note : set.notes)
			{
				all.Append("   "_s + note) iferr_return;
			}
		}
		for (const UnusedPicture& unused : folder.found.unused)
		{
			all.Append(FormatString("Not used: @ (@)", unused.name, unused.reason)) iferr_return;
		}
	}
	maxon::String text;
	for (maxon::Int i = 0; i < maxon::Min(all.GetCount(), lines); ++i)
		text += (i > 0 ? "\n"_s : maxon::String()) + all[i];
	if (all.GetCount() > lines)
		text += FormatString("\nand @ lines more", all.GetCount() - lines);
	return text;
}

// ---- The run ---------------------------------------------------------------------------------------------------------

static void Say(ImportRun& run, const maxon::String& line)
{
	ApplicationOutput("Cycles Render: @", line);
	run.console.Append(line) iferr_ignore("The console has it already.");
}

// The lines for the files of @p folder that no material uses.
static void SayUnused(ImportRun& run, const FolderFind& folder)
{
	for (const UnusedPicture& unused : folder.found.unused)
	{
		++run.unused;
		Say(run, FormatString("\"@\" in \"@\" is not used: @.", unused.name, folder.folder, unused.reason));
	}
	if (folder.others.IsEmpty())
		return;
	// (Beside the pictures lie a .blend, a .mtlx, a licence; in someone's own folder it can be anything.)
	static const maxon::Int NAMED = 12;
	maxon::String names;
	for (maxon::Int i = 0; i < maxon::Min(folder.others.GetCount(), NAMED); ++i)
		names += (i > 0 ? ", "_s : maxon::String()) + folder.others[i];
	if (folder.others.GetCount() > NAMED)
		names += FormatString(" and @ more", folder.others.GetCount() - NAMED);
	Say(run, FormatString("In \"@\" ", folder.folder) + Count(folder.others.GetCount(), "file") + (folder.others.GetCount() == 1 ? " is no picture: "_s : " are no pictures: "_s) + names + "."_s);
}

// The material of one set, with its lines in the console; nullptr when it could not be made.
static cinema::BaseMaterial* MakeOne(cinema::BaseDocument* doc, const TextureSet& set, const ImportOptions& options, ImportRun& run)
{
	maxon::BaseArray<maxon::String> notes;
	iferr (cinema::BaseMaterial* const material = MakeSetMaterial(set, options.materials, doc, notes))
	{
		++run.failed;
		Say(run, FormatString("The material \"@\" could not be made: @", set.name, err.GetMessage()));
		return nullptr;
	}
	maxon::String maps;
	for (const TextureSetMap& map : set.maps)
		maps += (maps.IsPopulated() ? ", "_s : maxon::String()) + DescribeMap(map);
	Say(run, FormatString("Material \"@\" of ", set.name) + Count(set.maps.GetCount(), "map") + ": "_s + maps + "."_s);
	for (const maxon::String& note : set.notes)
		Say(run, FormatString("Material \"@\": @", set.name, note));
	for (const maxon::String& note : notes)
		Say(run, FormatString("Material \"@\": @", set.name, note));
	return material;
}

void ImportTextureFolders(cinema::BaseDocument* doc, const maxon::BaseArray<cinema::Filename>& folders, const ImportOptions& options, ImportRun& run)
{
	run = ImportRun();
	if (!doc)
		return;
	// Every material is made before the document changes, so the run is one undo step.
	maxon::BaseArray<cinema::BaseMaterial*> made;
	finally
	{
		for (cinema::BaseMaterial*& material : made)
			cinema::BaseMaterial::Free(material);
	};
	maxon::Bool displaced = false;
	for (const cinema::Filename& root : folders)
	{
		ImportFind find;
		iferr (FindImport(root, options.sets, find))
		{
			++run.failed;
			Say(run, FormatString("The folder \"@\" could not be read: @", root.GetString(), err.GetMessage()));
			continue;
		}
		if (find.problem.IsPopulated())
			Say(run, FormatString("The folder \"@\": @.", root.GetString(), find.problem));
		else if (find.folders.IsEmpty())
			Say(run, FormatString("The folder \"@\" holds no pictures.", root.GetString()));
		for (const maxon::String& skipped : find.skipped)
			Say(run, FormatString("The folder \"@\" in \"@\" is passed over: previews, by its name.", skipped, root.GetFileString()));
		for (const FolderFind& folder : find.folders)
		{
			for (const TextureSet& set : folder.found.sets)
			{
				cinema::StatusSetText(FormatString("Cycles Render: making the material \"@\"", set.name));
				cinema::BaseMaterial* material = MakeOne(doc, set, options, run);
				if (!material)
					continue;
				iferr (made.Append(material))
				{
					cinema::BaseMaterial::Free(material);
					++run.failed;
					continue;
				}
				run.made.Append(set.name) iferr_ignore("Only for the record.");
				displaced = displaced || (set.Has(TEXTUREMAP::HEIGHT) && options.materials.height != HEIGHTUSE::UNWIRED && options.materials.height != HEIGHTUSE::BUMP);
			}
			SayUnused(run, folder);
		}
	}
	if (displaced)
		Say(run, "The height maps displace the mesh, by 1 cm from black to white (Scale of the Displacement node, in metres): the mesh needs a fine subdivision to show them."_s);

	if (made.IsPopulated())
	{
		// (A window's button changes the document while Cinema 4D may be drawing it.)
		cinema::StopAllThreads();
		doc->StartUndo();
		cinema::BaseMaterial* previous = nullptr;
		for (maxon::Int i = 0; i < made.GetCount(); ++i)
		{
			doc->InsertMaterial(made[i], previous);
			doc->AddUndo(cinema::UNDOTYPE::NEWOBJ, made[i]);
			// (Selected inside the step: after it the selection would be a step of its own.)
			doc->SetActiveMaterial(made[i], i == 0 ? SELECTION_NEW : SELECTION_ADD);
			previous = made[i];
		}
		doc->EndUndo();
		// The document's now.
		made.Reset();
		cinema::EventAdd();
	}
	run.status = Count(run.made.GetCount(), "material") + " made"_s;
	if (run.unused > 0)
		run.status += "; "_s + Count(run.unused, "picture") + " not used"_s;
	if (run.failed > 0)
		run.status += FormatString("; @ failed", run.failed);
	if (run.console.IsPopulated())
		run.status += " (see the console)"_s;
	cinema::StatusClear();
	cinema::StatusSetText("Cycles Render: "_s + run.status);
	ApplicationOutput("Cycles Render: @", run.status);
}

} // namespace cyclesrender
