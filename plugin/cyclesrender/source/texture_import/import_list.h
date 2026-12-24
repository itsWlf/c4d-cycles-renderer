// SPDX-License-Identifier: Apache-2.0
// The folders the import window lists: the paths, what was found in each, and what a drop on the window brings. Without a window, so that
// scripts can use it too.

#ifndef CYCLESRENDER_IMPORT_LIST_H__
#define CYCLESRENDER_IMPORT_LIST_H__

#include "c4d.h"

#include "import_run.h"

namespace cyclesrender
{

/// A row of the list.
struct ImportRow
{
	cinema::Filename folder;
	maxon::String note;					///< what was found, in a few words
	maxon::String details;			///< the same with every file
	maxon::Int sets = 0;				///< how many materials it would give
};

//----------------------------------------------------------------------------------------
/// The list. There is one, which stays while Cinema 4D runs, whether its window is open or not. Main thread.
//----------------------------------------------------------------------------------------
class ImportList
{
public:
	static ImportList& Get();

	const maxon::BaseArray<ImportRow>& GetRows() const { return _rows; }
	maxon::Int CountSets() const;

	/// Adds a folder and looks into it. False, with a sentence in @p problem, when it is no folder or in the list already.
	maxon::Bool Add(const cinema::Filename& folder, maxon::String& problem);
	void Remove(maxon::Int row);
	void Clear();
	/// Forgets everything, at the plugin's end.
	void Free();

	/// Looks into every folder again, after other options or other words.
	void Refresh();

	/// Refresh() when the words of the Preferences have changed since the last look. True when it did.
	maxon::Bool FollowWords();

	/// Makes the materials of all folders in the active document (ImportTextureFolders()), and empties the list.
	const ImportRun& Create();
	const ImportRun& GetLastRun() const { return _run; }

	//----------------------------------------------------------------------------------------
	/// Adds the folders among @p names, the paths a drop brought.
	/// @return  What to tell the user; empty when every one was added.
	//----------------------------------------------------------------------------------------
	maxon::String AddDropped(const maxon::BaseArray<maxon::String>& names);

private:
	void Look(ImportRow& row);

	maxon::BaseArray<ImportRow> _rows;
	maxon::Int32 _words = 0;			///< GetTextureWordsVersion() at the last look
	ImportRun _run;
};

/// The parameter @p text of a drop taken apart: one path on each line, or divided by "|".
maxon::Result<void> SplitDroppedText(const maxon::String& text, maxon::BaseArray<maxon::String>& names);

} // namespace cyclesrender

#endif // CYCLESRENDER_IMPORT_LIST_H__
