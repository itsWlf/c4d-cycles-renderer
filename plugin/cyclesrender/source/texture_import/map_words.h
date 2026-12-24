// SPDX-License-Identifier: Apache-2.0
// The words that tell which map a picture is ("BaseColor", "nor_gl"), and a file's name taken apart into the pieces they are
// looked for in. Text only: no file is read here.

#ifndef CYCLESRENDER_MAP_WORDS_H__
#define CYCLESRENDER_MAP_WORDS_H__

#include "c4d.h"
#include "maxon/hashmap.h"

namespace cyclesrender
{

/// What a picture of a texture set can be. The numbers are stored: the Preferences keep the user's words for a map under its number
/// (prefs/settings.h, GetTextureWords). Never renumber; a new map goes to the end, before UNUSED.
enum class TEXTUREMAP
{
	COLOR = 0,
	ROUGHNESS = 1,
	GLOSS = 2,							///< roughness, inverted
	METALNESS = 3,
	SPECULAR = 4,
	NORMAL = 5,
	BUMP = 6,
	HEIGHT = 7,
	OCCLUSION = 8,
	OPACITY = 9,
	EMISSION = 10,
	TRANSMISSION = 11,
	SUBSURFACE = 12,				///< subsurface or translucency colour
	SHEEN = 13,
	COAT = 14,
	COAT_ROUGHNESS = 15,
	COAT_NORMAL = 16,
	PACKED = 17,						///< several maps in the channels of one picture (PackedLayout); the user's words for it mean the first layout, ORM
	UNUSED = 100,						///< a known picture no material takes (an ID map)
	NONE = 101
} MAXON_ENUM_LIST(TEXTUREMAP);

/// How many maps there are: those with a number below this one.
static const maxon::Int TEXTUREMAP_COUNT = 18;

/// The map's name as the user reads it ("Base Color").
maxon::String GetTextureMapName(TEXTUREMAP map);

/// Whether the map holds colours to look at; the others hold numbers ("Non-Color").
maxon::Bool IsColorMap(TEXTUREMAP map);

/// Which way the green channel of a normal map goes.
enum class NORMALKIND
{
	UNMARKED = 0,			///< its name does not say
	OPENGL = 1,
	DIRECTX = 2
} MAXON_ENUM_LIST(NORMALKIND);

//----------------------------------------------------------------------------------------
/// What the channels of a packed picture hold. The layouts are the rows of a table (map_words.cpp, PACKED_LAYOUTS): another one is another row, for a
/// layout its source publishes or that was measured on the source's files.
//----------------------------------------------------------------------------------------
struct PackedLayout
{
	const maxon::Char* id;						///< of its nodes in a graph
	const maxon::Char* name;					///< what it holds, for the user
	const maxon::Char* words[3];			///< the words for it; nullptr where there are fewer
	TEXTUREMAP channels[3];						///< red, green, blue; NONE where nobody says what a channel holds
	maxon::Float powers[3];						///< the map is the channel to this power: 1 for a channel that holds the map as it is
};

/// How many layouts there are, and the one of number @p index.
static const maxon::Int PACKED_LAYOUT_COUNT = 3;
const PackedLayout& GetPackedLayout(maxon::Int index);

/// "red", "green" or "blue".
maxon::String GetChannelName(maxon::Int channel);

/// What a word says.
struct MapWord
{
	TEXTUREMAP map = TEXTUREMAP::NONE;
	NORMALKIND normal = NORMALKIND::UNMARKED;
	maxon::Bool opacityInAlpha = false;			///< a colour picture whose alpha is the opacity
	maxon::Int layout = 0;									///< of PACKED: which layout
	const maxon::Char* reason = nullptr;		///< of UNUSED: why no material takes it
};

//----------------------------------------------------------------------------------------
/// The built-in words and the user's own. A word is looked up in small letters and without separators: "base_color" is "basecolor".
//----------------------------------------------------------------------------------------
class MapWords
{
public:
	/// Adds the user's words for @p map: @p text holds them separated by spaces, commas or semicolons.
	maxon::Result<void> AddUserWords(TEXTUREMAP map, const maxon::String& text);

	/// The user's words of the Preferences ("Texture Import").
	maxon::Result<void> AddPreferences();

	/// Whether the user added @p text; @p word is what it says. These win over the built-in ones.
	maxon::Bool FindUserWord(const maxon::String& text, MapWord& word) const;

	/// Whether @p text is a built-in word, alone or with "map" or "texture" behind it, or for a normal map with the mark of its kind before
	/// or behind it ("normalgl", "nor_dx", "directx_normal").
	static maxon::Bool FindBuiltInWord(const maxon::String& text, MapWord& word);

	/// The map a single letter at the end of a name can stand for ("_n"). A guess that needs a second sign (texture_sets.cpp).
	static maxon::Bool FindLetter(const maxon::String& text, MapWord& word);

	/// Whether @p text as the last word of a name says that the picture shows the material and is no map ("preview").
	static maxon::Bool IsPreviewWord(const maxon::String& text);

private:
	maxon::HashMap<maxon::String, TEXTUREMAP> _user;
};

/// What a piece of a name is made of.
enum class PIECE
{
	LATIN = 0,
	DIGITS = 1,
	OTHER = 2				///< letters of another script
} MAXON_ENUM_LIST(PIECE);

/// A piece of a file's name.
struct NamePiece
{
	maxon::String text;				///< in small letters
	maxon::String shown;			///< as the name has it
	maxon::String before;			///< the separators between it and the piece before; empty where they touch ("NormalGL")
	PIECE kind = PIECE::LATIN;
};

//----------------------------------------------------------------------------------------
/// Takes @p name (without folder and extension) apart: at everything that is no letter or digit, where a capital letter follows a small one or
/// begins a word after capitals ("BaseColor", "AORoughness"), between letters and digits, and between Latin letters and others.
//----------------------------------------------------------------------------------------
maxon::Result<void> SplitName(const maxon::String& name, maxon::BaseArray<NamePiece>& pieces);

/// @p pieces from @p first on as one word, @p count of them.
maxon::String JoinPieces(const maxon::BaseArray<NamePiece>& pieces, maxon::Int first, maxon::Int count);

/// @p pieces as a name again, with the separators they had.
maxon::String ShowPieces(const maxon::BaseArray<NamePiece>& pieces);

} // namespace cyclesrender

#endif // CYCLESRENDER_MAP_WORDS_H__
