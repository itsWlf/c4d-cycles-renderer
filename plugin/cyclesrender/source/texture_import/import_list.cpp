// SPDX-License-Identifier: Apache-2.0
// The folders of the import window (import_list.h).

#include "c4d.h"
#include "c4d_file.h"

#include "../prefs/settings.h"
#include "import_list.h"

namespace cyclesrender
{

// The bubble over a row shows so many lines: a screen's height.
static const maxon::Int DETAIL_LINES = 40;

ImportList& ImportList::Get()
{
	static ImportList list;
	return list;
}

maxon::Int ImportList::CountSets() const
{
	maxon::Int count = 0;
	for (const ImportRow& row : _rows)
		count += row.sets;
	return count;
}

void ImportList::Look(ImportRow& row)
{
	ImportFind find;
	row.sets = 0;
	iferr (FindImport(row.folder, GetImportOptions().sets, find))
	{
		row.note = "could not be read: "_s + err.GetMessage();
		row.details = row.note;
		return;
	}
	row.sets = find.CountSets();
	row.note = DescribeImport(find);
	row.details = DescribeImportInFull(find, DETAIL_LINES);
}

maxon::Bool ImportList::Add(const cinema::Filename& folder, maxon::String& problem)
{
	// "C:\Textures\" is "C:\Textures".
	maxon::String path = folder.GetString();
	while (path.GetLength() > 3 && (path.EndsWith("\\"_s) || path.EndsWith("/"_s)))
		path = path.GetLeftPart(path.GetLength() - 1);
	const cinema::Filename plain(path);
	if (!cinema::GeFExist(plain, true))
	{
		problem = FormatString("\"@\" is no folder.", path);
		return false;
	}
	for (const ImportRow& row : _rows)
	{
		if (maxon::String(row.folder.GetString()).ToLower() == path.ToLower())
		{
			problem = FormatString("\"@\" is in the list already.", path);
			return false;
		}
	}
	ImportRow row;
	row.folder = plain;
	Look(row);
	iferr (_rows.Append(std::move(row)))
	{
		problem = err.GetMessage();
		return false;
	}
	return true;
}

void ImportList::Remove(maxon::Int row)
{
	if (row >= 0 && row < _rows.GetCount())
		_rows.Erase(row) iferr_ignore("Erasing a row that exists does not fail.");
}

void ImportList::Clear()
{
	_rows.Reset();
}

void ImportList::Free()
{
	_rows.Reset();
	_run = ImportRun();
}

void ImportList::Refresh()
{
	_words = GetTextureWordsVersion();
	for (ImportRow& row : _rows)
		Look(row);
}

maxon::Bool ImportList::FollowWords()
{
	if (_words == GetTextureWordsVersion())
		return false;
	Refresh();
	return true;
}

const ImportRun& ImportList::Create()
{
	maxon::BaseArray<cinema::Filename> folders;
	for (const ImportRow& row : _rows)
		folders.Append(row.folder) iferr_ignore("A folder left out of a run that has no memory.");
	ImportTextureFolders(cinema::GetActiveDocument(), folders, GetImportOptions(), _run);
	// (The maintainer, 2026-12-23: a second press is not to make the same materials again. A folder that gave none goes too: the console says why.)
	Clear();
	return _run;
}

maxon::String ImportList::AddDropped(const maxon::BaseArray<maxon::String>& names)
{
	maxon::String said;
	maxon::Int files = 0;
	for (const maxon::String& name : names)
	{
		maxon::String problem;
		if (cinema::GeFExist(cinema::Filename(name)) && !cinema::GeFExist(cinema::Filename(name), true))
			++files;
		else if (!Add(cinema::Filename(name), problem))
			said += (said.IsPopulated() ? " "_s : maxon::String()) + problem;
	}
	if (files > 0)
		said += (said.IsPopulated() ? " "_s : maxon::String()) + "Drop the folder that holds the pictures, not the files."_s;
	return said;
}

maxon::Result<void> SplitDroppedText(const maxon::String& text, maxon::BaseArray<maxon::String>& names)
{
	iferr_scope;
	maxon::String lines = text;
	// (Neither can be part of a path.)
	lines.Replace("|"_s, "\n"_s) iferr_return;
	lines.Replace("\r"_s, "\n"_s) iferr_return;
	maxon::BaseArray<maxon::String> parts;
	lines.Split("\n"_s, true, parts) iferr_return;
	for (const maxon::String& part : parts)
	{
		if (part.IsPopulated())
		{
			names.Append(part) iferr_return;
		}
	}
	return maxon::OK;
}

} // namespace cyclesrender
