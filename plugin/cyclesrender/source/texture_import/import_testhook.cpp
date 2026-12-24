// SPDX-License-Identifier: Apache-2.0
// "Import Texture Folders" for a script (import_testhook.h).

#include "c4d.h"

#include "../session/json_writer.h"
#include "import_dialog.h"
#include "import_list.h"
#include "import_testhook.h"

namespace cyclesrender
{

static void WriteTexts(JsonWriter& json, const maxon::Char* key, const maxon::BaseArray<maxon::String>& texts)
{
	json.BeginArray(key);
	for (const maxon::String& text : texts)
		json.String(nullptr, text);
	json.EndArray();
}

static maxon::Result<maxon::String> FindAnswer(const maxon::String& folder)
{
	iferr_scope;
	ImportFind find;
	FindImport(cinema::Filename(folder), GetImportOptions().sets, find) iferr_return;
	JsonWriter json;
	json.BeginObject();
	json.String("problem", find.problem);
	json.String("note", DescribeImport(find));
	WriteTexts(json, "skipped", find.skipped);
	json.BeginArray("folders");
	for (const FolderFind& one : find.folders)
	{
		json.BeginObject();
		json.String("name", one.folder);
		WriteTexts(json, "others", one.others);
		json.BeginArray("sets");
		for (const TextureSet& set : one.found.sets)
		{
			json.BeginObject();
			json.String("name", set.name);
			WriteTexts(json, "notes", set.notes);
			json.BeginArray("maps");
			for (const TextureSetMap& map : set.maps)
			{
				json.BeginObject();
				json.String("map", map.packed ? maxon::String(map.packed->name) : GetTextureMapName(map.map));
				json.String("file", map.name);
				json.Int("size", map.size);
				json.String("space", maxon::String(map.colorSpace));
				json.Bool("directx", map.directX);
				json.Bool("alpha", map.opacityInAlpha);
				json.Int("frames", map.image.source == IMAGESOURCE::SEQUENCE ? map.image.sequence.files : 0);
				json.String("tiles", map.tileNumbers);
				json.EndObject();
			}
			json.EndArray();
			json.EndObject();
		}
		json.EndArray();
		json.BeginArray("unused");
		for (const UnusedPicture& unused : one.found.unused)
		{
			json.BeginObject();
			json.String("file", unused.name);
			json.String("reason", unused.reason);
			json.EndObject();
		}
		json.EndArray();
		json.EndObject();
	}
	json.EndArray();
	json.EndObject();
	return json.GetText();
}

static maxon::String StateAnswer(maxon::Bool open, const maxon::String& said)
{
	const ImportList& list = ImportList::Get();
	const ImportOptions options = GetImportOptions();
	JsonWriter json;
	json.BeginObject();
	json.Bool("open", open);
	json.String("said", said);
	const maxon::Float64 numbers[4] = { maxon::Float64(maxon::Int(options.materials.height)), options.materials.multiplyOcclusion ? 1.0 : 0.0, options.sets.directX ? 1.0 : 0.0, maxon::Float64(options.sets.size) };
	json.Floats("options", numbers, 4);
	json.BeginArray("rows");
	for (const ImportRow& row : list.GetRows())
	{
		json.BeginObject();
		json.String("folder", row.folder.GetString());
		json.String("note", row.note);
		json.String("details", row.details);
		json.Int("sets", row.sets);
		json.EndObject();
	}
	json.EndArray();
	const ImportRun& run = list.GetLastRun();
	json.BeginObject("run");
	WriteTexts(json, "made", run.made);
	json.Int("failed", run.failed);
	json.Int("unused", run.unused);
	json.String("status", run.status);
	WriteTexts(json, "console", run.console);
	json.EndObject();
	json.EndObject();
	return json.GetText();
}

static maxon::Result<maxon::String> RunCommand(const maxon::String& command)
{
	iferr_scope;
	maxon::Int space = 0;
	const maxon::String word = command.Find(" "_s, &space) ? command.GetLeftPart(space) : command;
	const maxon::String rest = word.GetLength() < command.GetLength() ? command.GetPart(space + 1, command.GetLength() - space - 1) : maxon::String();
	ImportList& list = ImportList::Get();
	maxon::Bool open = false;
	maxon::String said;
	if (word == "find"_s)
		return FindAnswer(rest);
	if (word == "options"_s)
	{
		maxon::BaseArray<maxon::String> numbers;
		rest.Split(" "_s, true, numbers) iferr_return;
		if (numbers.GetCount() != 4)
			return maxon::IllegalArgumentError(MAXON_SOURCE_LOCATION, "options takes four numbers"_s);
		ImportOptions options;
		const maxon::Int32 height = numbers[0].ToInt32() iferr_return;
		const maxon::Int32 multiply = numbers[1].ToInt32() iferr_return;
		const maxon::Int32 directX = numbers[2].ToInt32() iferr_return;
		options.sets.size = numbers[3].ToInt32() iferr_return;
		options.materials.height = HEIGHTUSE(maxon::ClampValue(height, maxon::Int32(0), maxon::Int32(3)));
		options.materials.multiplyOcclusion = multiply != 0;
		options.sets.directX = directX != 0;
		SetImportOptions(options);
		list.Refresh();
	}
	else if (word == "drop"_s)
	{
		maxon::BaseArray<maxon::String> names;
		SplitDroppedText(rest, names) iferr_return;
		said = list.AddDropped(names);
	}
	else if (word == "dropmessage"_s)
	{
		maxon::Int second = 0;
		if (!rest.Find(" "_s, &second))
			return maxon::IllegalArgumentError(MAXON_SOURCE_LOCATION, "dropmessage takes a type and a path"_s);
		const maxon::Int32 type = rest.GetLeftPart(second).ToInt32() iferr_return;
		said = SendDropToImportDialog(type, rest.GetPart(second + 1, rest.GetLength() - second - 1)) ? "taken"_s : "not taken"_s;
	}
	else if (word == "remove"_s)
	{
		const maxon::Int row = rest.ToInt() iferr_return;
		list.Remove(row);
	}
	else if (word == "clear"_s)
	{
		list.Clear();
	}
	else if (word == "create"_s)
	{
		said = list.Create().status;
	}
	else if (word == "open"_s)
	{
		open = OpenImportDialog();
	}
	else if (word == "close"_s)
	{
		CloseImportDialog();
	}
	else if (word != "state"_s)
	{
		return maxon::IllegalArgumentError(MAXON_SOURCE_LOCATION, FormatString("no command \"@\"", word));
	}
	list.FollowWords();
	UpdateImportDialog();
	return StateAnswer(open, said);
}

maxon::String TextureImportAnswer(const maxon::String& command)
{
	iferr (const maxon::String answer = RunCommand(command))
		return FormatString("{\"error\":@}", JsonQuoted(err.GetMessage()));
	return answer;
}

} // namespace cyclesrender
