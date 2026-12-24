// SPDX-License-Identifier: Apache-2.0
// "Import Texture Folders" without its window (0.5.0): reading folders by names, the options, and the run that makes the materials. The window
// (import_dialog.h) and scripts (import_testhook.h) use the same functions.

#ifndef CYCLESRENDER_IMPORT_RUN_H__
#define CYCLESRENDER_IMPORT_RUN_H__

#include "c4d.h"

#include "set_material.h"
#include "texture_sets.h"

namespace cyclesrender
{

/// The options of the window.
struct ImportOptions
{
	TextureSetOptions sets;
	SetMaterialOptions materials;
};

/// The options as they were left last, in Cinema 4D's preferences under the command's id. Main thread.
ImportOptions GetImportOptions();
void SetImportOptions(const ImportOptions& options);

/// A folder's sets and what is not used of it.
struct FolderFind
{
	maxon::String folder;												///< its name
	TextureFolderSets found;
	maxon::BaseArray<maxon::String> others;			///< its files that are no pictures
};

/// What was found in a folder the user gave, and in the folders below it.
struct ImportFind
{
	maxon::BaseArray<FolderFind> folders;				///< those that hold pictures, by their path
	maxon::BaseArray<maxon::String> skipped;		///< folders of previews, by their names
	maxon::String problem;											///< for the user; empty: none

	maxon::Int CountSets() const;
	maxon::Int CountUnused() const;							///< pictures
};

//----------------------------------------------------------------------------------------
/// Finds the texture sets in @p root and the folders below it. Reads names only and opens no picture.
/// - Each folder that holds pictures is looked at by itself (texture_sets.h), so a folder of folders gives the materials of each.
/// - A folder named "textures", "tex" or "maps", or after a size or file type ("4K", "2K-PNG"), belongs to the one above it.
/// - A folder of previews ("Thumbs") is passed over and named.
/// Stops after 8 folders deep or 20000 pictures and says so. Main thread.
//----------------------------------------------------------------------------------------
maxon::Result<void> FindImport(const cinema::Filename& root, const TextureSetOptions& options, ImportFind& find);

/// @p find in a few words: "2 materials: brick (5 maps), wood (3 maps); 4 pictures not used".
maxon::String DescribeImport(const ImportFind& find);

/// @p find with every map's file and every picture not used, a line each, at most @p lines of them.
maxon::String DescribeImportInFull(const ImportFind& find, maxon::Int lines);

/// What a run did.
struct ImportRun
{
	maxon::BaseArray<maxon::String> made;				///< the materials' names
	maxon::Int failed = 0;
	maxon::Int unused = 0;											///< pictures
	maxon::String status;												///< for the status bar and the window
	maxon::BaseArray<maxon::String> console;		///< every line, without the plugin's name before it
};

//----------------------------------------------------------------------------------------
/// Makes the materials of @p folders, each read anew, and inserts them into @p doc before its others in one undo step, all of them selected and on no
/// object. The console gets a line for each material and for each file that was not used.
//----------------------------------------------------------------------------------------
void ImportTextureFolders(cinema::BaseDocument* doc, const maxon::BaseArray<cinema::Filename>& folders, const ImportOptions& options, ImportRun& run);

} // namespace cyclesrender

#endif // CYCLESRENDER_IMPORT_RUN_H__
