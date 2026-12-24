// SPDX-License-Identifier: Apache-2.0
// Which pictures of a folder belong together as a material, and which map each of them is, judged by their names alone. No file is opened
// or listed here: the folder comes in as names (import_run.h reads it), so the rules can be tried on any list of them.

#ifndef CYCLESRENDER_TEXTURE_SETS_H__
#define CYCLESRENDER_TEXTURE_SETS_H__

#include "c4d.h"
#include "maxon/delegate.h"

#include "../nodespace/picture_sequence.h"
#include "map_words.h"

namespace cyclesrender
{

/// A picture file as it was found.
struct TextureFile
{
	maxon::String name;						///< with its extension
	cinema::Filename path;
	maxon::Int32 size = 0;				///< its width, where a folder around it says so ("4K"); 0: it does not
};

/// The pictures of a folder, those of its folder "textures" among them.
struct TextureFolder
{
	maxon::String name;												///< the folder's own, which a set can take
	cinema::Filename path;
	maxon::BaseArray<TextureFile> pictures;
	maxon::BaseArray<maxon::String> others;		///< the names of what is no picture
};

/// What the user chose for finding sets.
struct TextureSetOptions
{
	maxon::Int32 size = 0;							///< the width preferred where a map is there in several; 0, or not there: the largest
	maxon::Bool directX = false;				///< a normal map without a mark is DirectX's, not OpenGL's
};

/// What a file with a number is, as the image nodes' own detection has it (nodespace/picture_sequence.h), and the files it stands for.
struct NumberedPicture
{
	DetectedImage image;												///< a sequence, tiles, or a single picture after all
	maxon::BaseArray<cinema::Filename> tiles;		///< of tiles: the files there are, by their number
	maxon::String outside;											///< its number is a tile's, but this file beside it has one that is none: for Blender they are no tiles then
};

/// A picture used in a set.
struct TextureSetMap
{
	TEXTUREMAP map = TEXTUREMAP::NONE;
	maxon::String name;
	cinema::Filename path;
	maxon::Int32 size = 0;							///< the width its name says; 0: none
	maxon::Bool directX = false;				///< of a normal map: its green channel goes DirectX's way
	maxon::Bool opacityInAlpha = false;	///< of a colour picture: its alpha is the opacity
	const PackedLayout* packed = nullptr;	///< of a packed picture: what its channels hold
	const maxon::Char* colorSpace = "DATA";	///< an option of the Image Texture node's Color Space
	maxon::Bool guessedLinear = false;	///< a colour picture whose type is read as linear values, which its name does not say
	DetectedImage image;								///< whether it is a single picture, or the first of a sequence or of UDIM tiles
	maxon::Int tiles = 0;								///< how many tiles there are, of tiles
	maxon::String tileNumbers;					///< and which ("1001-1004, 1011")
};

/// A material's pictures: at most one for each map, and one for each packed layout.
struct TextureSet
{
	maxon::String name;
	maxon::String fullName;							///< where the name is the folder's without a size: the folder's whole name; else empty
	maxon::BaseArray<TextureSetMap> maps;
	maxon::BaseArray<maxon::String> notes;	///< what the console should say of it, a sentence each

	/// The picture for @p map alone, or nullptr.
	const TextureSetMap* Find(TEXTUREMAP map) const;

	/// The first packed picture one of whose channels holds @p map, and that @p channel; or nullptr.
	const TextureSetMap* FindPacked(TEXTUREMAP map, maxon::Int& channel) const;

	/// A packed picture none of whose channels is known, which the user has to wire; or nullptr.
	const TextureSetMap* FindUnknownPacked() const;

	/// Whether the set has @p map, in a picture of its own or in a packed one.
	maxon::Bool Has(TEXTUREMAP map) const;
};

/// A picture no material uses.
struct UnusedPicture
{
	maxon::String name;
	maxon::String reason;								///< for the user, to stand behind "is not used: "
};

/// What a folder's names gave.
struct TextureFolderSets
{
	maxon::BaseArray<TextureSet> sets;
	maxon::BaseArray<UnusedPicture> unused;
};

/// "4 tiles" or "24 files, frames 1 to 24" for a picture that stands for several; empty for a single one.
maxon::String DescribeNumbered(const DetectedImage& image, maxon::Int tiles);

/// Asks what a file with a number is.
using NumberedFinder = maxon::Delegate<maxon::Result<void>(const cinema::Filename& file, NumberedPicture& found)>;

//----------------------------------------------------------------------------------------
/// Finds the sets in @p folder. The rules, in the order they are applied (docs/architecture.md, decision 76):
/// - a size ("2K", "512px"), a file type ("2K-JPG"), a colour space and a number at the end are no part of a set's name; neither is a last word
///   that every picture of a set has beside its map's ("_COL_2K_METALNESS");
/// - of a name's map words the one that ends last counts, and of those the longest, unless a shorter one gives the name of a set other
///   pictures have ("rain_coat_normal" beside "rain_coat_color"); only that word is taken out, and what is left is the set's name;
/// - a set alone in its folder, or without a name of its own, is called like the folder;
/// - pictures that differ in a short number ("_col_01", "_col_02") give a material for each number: it takes the maps of its number, and shares the ones without
///   a number; a map that is there for other numbers only is left out of it and said (TextureSet::notes);
/// - with longer numbers, or more of them, they are frames, one picture, where @p finder says so;
/// - a number of four digits from 1001 to 2000 is a tile's where @p finder says so, also of a single file; beside the set's name, before
///   or behind it, only where the name is there with several of them, 1001 among them ("robot_1001_BaseColor", not "Brick_1225_BaseColor"); tiles are one picture and no variants;
/// - 512, 1024, 2048 and the like at the end are a size, unless the number goes on beside it (1023, 1025), or for 1024 another tile's number is there;
/// - a packed picture is always taken; for what it holds a picture of its own wins, which is for the material to say (set_material.h);
/// - of a map that is there more than once the size wanted is used, then the largest, then the better file type;
/// - what is not used is named with its reason.
//----------------------------------------------------------------------------------------
maxon::Result<void> FindTextureSets(const TextureFolder& folder, const MapWords& words, const TextureSetOptions& options, const NumberedFinder& finder, TextureFolderSets& found);

/// Whether @p name, a folder's, says only a size or a file type ("4K", "2K-PNG"): its pictures belong to the folder above. @p size is the size.
maxon::Bool IsSizeName(const maxon::String& name, maxon::Int32& size);

} // namespace cyclesrender

#endif // CYCLESRENDER_TEXTURE_SETS_H__
