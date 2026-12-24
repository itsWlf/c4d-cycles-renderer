// SPDX-License-Identifier: Apache-2.0
// The rules that make sets of picture names (texture_sets.h). Reading order: a name's endings, the ways to read what is left, then SetFinder,
// whose Run() names the steps.

#include "c4d.h"
#include "maxon/hashmap.h"

#include "texture_sets.h"

namespace cyclesrender
{

// A map's name is of so many pieces at most ("Normal Map Direct X" has four).
static const maxon::Int WORD_PIECES = 5;
// More digits than this are a date or a serial number.
static const maxon::Int NUMBER_DIGITS = 8;
// Numbered pictures of a map are variants, a material each, up to so many and with so many digits; beyond it they are frames (the maintainer,
// 2026-12-23: "frames for now", "One material each" for "_col_01" and "_col_02", and "two materials" for colour and normal maps numbered alike).
static const maxon::Int VARIANT_COUNT = 9;
static const maxon::Int VARIANT_DIGITS = 2;
// Where the number is not at the end of the name so many may give a material each. More are no variants, whatever they are.
static const maxon::Int MOST_VARIANTS = 24;
// The numbers of UDIM tiles, by Blender's rule (nodespace/picture_sequence.h).
static const maxon::Int32 FIRST_TILE = 1001;
static const maxon::Int32 LAST_TILE = 2000;
static const maxon::Int TILE_DIGITS = 4;
// A set's pictures by what they are for: each map, and each packed layout by itself.
static const maxon::Int SLOT_COUNT = TEXTUREMAP_COUNT + PACKED_LAYOUT_COUNT - 1;

maxon::String DescribeNumbered(const DetectedImage& image, maxon::Int tiles)
{
	if (image.source == IMAGESOURCE::TILED)
		return tiles == 1 ? "1 tile"_s : FormatString("@ tiles", tiles);
	return image.source == IMAGESOURCE::SEQUENCE ? DescribeSequence(image.sequence) : maxon::String();
}

const TextureSetMap* TextureSet::Find(TEXTUREMAP map) const
{
	for (const TextureSetMap& entry : maps)
	{
		if (entry.map == map)
			return &entry;
	}
	return nullptr;
}

const TextureSetMap* TextureSet::FindPacked(TEXTUREMAP map, maxon::Int& channel) const
{
	for (const TextureSetMap& entry : maps)
	{
		for (maxon::Int i = 0; entry.packed && i < 3; ++i)
		{
			if (entry.packed->channels[i] == map)
			{
				channel = i;
				return &entry;
			}
		}
	}
	return nullptr;
}

const TextureSetMap* TextureSet::FindUnknownPacked() const
{
	for (const TextureSetMap& entry : maps)
	{
		if (entry.packed && entry.packed->channels[0] == TEXTUREMAP::NONE && entry.packed->channels[1] == TEXTUREMAP::NONE && entry.packed->channels[2] == TEXTUREMAP::NONE)
			return &entry;
	}
	return nullptr;
}

maxon::Bool TextureSet::Has(TEXTUREMAP map) const
{
	maxon::Int channel = 0;
	return Find(map) || FindPacked(map, channel);
}

// (Types of this file alone.)
namespace
{

// ---- The endings of a name -------------------------------------------------------------------------------------------

// One way to read a picture's name.
struct Reading
{
	MapWord word;
	maxon::Int first = 0;						// where the word is among the pieces
	maxon::Int count = 0;
	maxon::String key;							// what is left, in small letters: the same for every picture of a set
	maxon::String shown;						// the same as the name has it
	maxon::Bool numbered = false;		// the number at the end belongs to what is left ("color_brick_02")
};

struct Picture
{
	const TextureFile* file = nullptr;
	maxon::String suffix;
	maxon::BaseArray<NamePiece> pieces;		// without the endings taken off
	maxon::String whole;									// all of the name but its size, as a Reading's key
	maxon::Int32 size = 0;
	maxon::Int32 bits = 0;
	const maxon::Char* colorSpace = nullptr;	// as its name says it
	maxon::String number;									// what the name ends in, until it is known what for
	maxon::Int32 numberValue = 0;
	maxon::String tile;										// a number that can be a tile's and is not the last thing in the name
	maxon::Int32 tileValue = 0;
	maxon::String variant;								// a number that is no frame's, without zeros before it: "1" and "01" are the same
	maxon::String variantShown;						// as the name has it
	maxon::BaseArray<Reading> readings;		// by its map words
	Reading letter;												// by its last letter, or none
	Reading chosen;
	DetectedImage image;									// what it is, when it stands for several files
	maxon::Int tiles = 0;									// how many, when they are tiles
	maxon::String tileNumbers;
	maxon::Int follows = NOTOK;						// a further file of the sequence or the tiles that picture begins
	maxon::Bool out = false;							// no material takes it by itself, whatever the others are
	maxon::Bool used = false;
	maxon::String reason;									// why not
};

static maxon::Int32 NumberOf(const NamePiece& piece)
{
	maxon::Int32 value = 0;
	for (maxon::Int i = 0; i < piece.text.GetLength() && i < NUMBER_DIGITS; ++i)
		value = value * 10 + maxon::Int32(piece.text[i] - '0');
	return value;
}

static maxon::Bool IsOneOf(const maxon::String& text, const maxon::Char* const* words, maxon::Int count)
{
	for (maxon::Int i = 0; i < count; ++i)
	{
		if (text == maxon::String(words[i]))
			return true;
	}
	return false;
}

static maxon::Bool IsFileType(const maxon::String& text)
{
	static const maxon::Char* const TYPES[] = { "jpg", "jpeg", "png", "tif", "tiff", "exr", "hdr", "tga", "webp" };
	return IsOneOf(text, TYPES, sizeof(TYPES) / sizeof(TYPES[0]));
}

// "4096" alone: a size, where it is no frame.
static maxon::Bool IsSizeNumber(maxon::Int32 value)
{
	return value >= 128 && value <= 16384 && (value & (value - 1)) == 0;
}

static maxon::Bool IsTileNumber(const maxon::String& text, maxon::Int32 value)
{
	return text.GetLength() == TILE_DIGITS && value >= FIRST_TILE && value <= LAST_TILE;
}

// Whether @p separators holds one of the signs Blender wants on either side of a tile's number.
static maxon::Bool HasTileSign(const maxon::String& separators)
{
	return separators.Find("."_s, nullptr) || separators.Find("_"_s, nullptr) || separators.Find("-"_s, nullptr);
}

// Takes the sizes out of a name, wherever they stand: "2K", "2K-JPG", "512px", "2048x1024", "16bit". @p atEnd: one stood at its end.
static maxon::Result<void> TakeSizes(maxon::BaseArray<NamePiece>& pieces, maxon::Int32& size, maxon::Int32& bits, maxon::Bool& atEnd)
{
	iferr_scope;
	for (maxon::Int i = 0; i + 1 < pieces.GetCount(); ++i)
	{
		const NamePiece& next = pieces[i + 1];
		if (pieces[i].kind != PIECE::DIGITS)
			continue;
		const maxon::Int32 value = NumberOf(pieces[i]);
		const maxon::Bool touches = next.before.IsEmpty();
		maxon::Int count = 0;
		if (touches && next.text == "k"_s && value >= 1 && value <= 32)
		{
			count = 2;
			size = value * 1024;
		}
		else if (next.text == "px"_s && value >= 16)
		{
			count = 2;
			size = value;
		}
		else if ((next.text == "bit"_s || next.text == "bits"_s) && (value == 8 || value == 16 || value == 32))
		{
			count = 2;
			bits = value;
		}
		else if (touches && next.text == "x"_s && value >= 64 && i + 2 < pieces.GetCount() && pieces[i + 2].kind == PIECE::DIGITS && pieces[i + 2].before.IsEmpty() && NumberOf(pieces[i + 2]) >= 64 &&
			(i + 3 == pieces.GetCount() || pieces[i + 3].before.IsPopulated()))
		{
			// (Not "200x200cm".)
			count = 3;
			size = maxon::Max(value, NumberOf(pieces[i + 2]));
		}
		if (count == 0)
			continue;
		if (i + count < pieces.GetCount() && IsFileType(pieces[i + count].text))
			++count;
		atEnd = atEnd || i + count == pieces.GetCount();
		pieces.Erase(i, count) iferr_return;
		--i;
	}
	return maxon::OK;
}


// ---- The finder ------------------------------------------------------------------------------------------------------

// How many pictures could belong to a set of one name, and which maps they are.
struct KeyVotes
{
	maxon::Int pictures = 0;
	maxon::UInt64 maps = 0;

	maxon::Int CountMaps() const
	{
		maxon::Int count = 0;
		for (maxon::UInt64 rest = maps; rest; rest &= rest - 1)
			++count;
		return count;
	}
};

// A set while its pictures are being sorted out.
struct SetDraft
{
	maxon::String shown;
	maxon::BaseArray<maxon::Int> pictures;
};

// A slot of a set: the map's number, or for a packed layout after the first one behind the last map (PACKED is the last).
static maxon::Int SlotOf(const Picture& picture)
{
	return maxon::Int(picture.chosen.word.map) + (picture.chosen.word.map == TEXTUREMAP::PACKED ? picture.chosen.word.layout : 0);
}

// The map as the user reads it, a packed picture by what it holds.
static maxon::String NameOf(const MapWord& word)
{
	return word.map == TEXTUREMAP::PACKED ? maxon::String(GetPackedLayout(word.layout).name) : GetTextureMapName(word.map);
}

// Adds @p number to what tells a picture from its variants.
static void AddVariant(Picture& picture, const maxon::String& number)
{
	maxon::Int zeros = 0;
	while (zeros + 1 < number.GetLength() && number[zeros] == '0')
		++zeros;
	const maxon::String divider = picture.variant.IsPopulated() ? "_"_s : maxon::String();
	picture.variant += divider + number.GetPart(zeros, number.GetLength() - zeros);
	picture.variantShown += divider + number;
}

static maxon::UInt64 BitOf(TEXTUREMAP map)
{
	return maxon::Int(map) < TEXTUREMAP_COUNT ? maxon::UInt64(1) << maxon::Int(map) : 0;
}

class SetFinder
{
public:
	SetFinder(const TextureFolder& folder, const MapWords& words, const TextureSetOptions& options, const NumberedFinder& finder, TextureFolderSets& found)
		: _folder(folder), _words(words), _options(options), _finder(finder), _found(found) { }

	maxon::Result<void> Run()
	{
		iferr_scope;
		ReadNames() iferr_return;
		TellInnerTiles() iferr_return;
		CountVotes() iferr_return;
		TakeSharedEndings() iferr_return;
		CountVotes() iferr_return;
		ChooseReadings();
		MakeDrafts() iferr_return;
		for (SetDraft& draft : _drafts)
		{
			SortNumbers(draft) iferr_return;
			MakeSets(draft) iferr_return;
		}
		LeaveOutLoosePictures() iferr_return;
		NameSets() iferr_return;
		return ReportUnused();
	}

private:
	maxon::Result<void> ReadNames();
	maxon::Result<void> TellInnerTiles();
	maxon::Bool EndsInWord(const maxon::BaseArray<NamePiece>& pieces, maxon::Int end) const;
	maxon::Result<maxon::Bool> TakeColorSpace(Picture& picture);
	maxon::Result<maxon::Bool> TakeEnding(Picture& picture, maxon::Bool& atEnd);
	maxon::Result<Reading> MakeReading(const Picture& picture, const MapWord& word, maxon::Int first, maxon::Int count) const;
	maxon::Result<void> FindReadings(Picture& picture);

	maxon::Result<void> CountVotes();
	KeyVotes GetVotes(const maxon::String& key) const;
	maxon::Result<void> TakeSharedEndings();
	maxon::Result<void> TryWithoutEnding(const maxon::BaseArray<maxon::Int>& sharing, maxon::Bool preview);
	void ChooseReadings();

	maxon::Result<void> MakeDrafts();
	maxon::Result<void> SortNumbers(SetDraft& draft);
	maxon::Result<maxon::Bool> TakeAsOne(const maxon::BaseArray<maxon::Int>& pictures, maxon::Bool tiles);
	maxon::Bool HasNeighbour(const SetDraft& draft, const Picture& picture) const;
	maxon::Result<void> LimitVariants(const SetDraft& draft);
	maxon::Result<void> MakeSets(const SetDraft& draft);
	maxon::Result<void> MakeSet(const SetDraft& draft, const maxon::String* variant, const maxon::String& variantShown);
	maxon::Bool IsBetter(const Picture& a, const Picture& b, maxon::Bool opacityPicture) const;
	maxon::String WhyNot(const Picture& picture, const Picture& taken) const;
	maxon::Result<void> LeaveOutLoosePictures();
	maxon::Result<void> NameSets();
	maxon::Result<void> ReportUnused();
	maxon::Result<TextureSetMap> MakeMap(const Picture& picture) const;

	// A set found, with what naming it needs.
	struct MadeSet
	{
		TextureSet set;
		maxon::BaseArray<maxon::Int> pictures;		// those of its maps
		maxon::String variant;										// of several, which, as the names have it
	};

	const TextureFolder& _folder;
	const MapWords& _words;
	const TextureSetOptions& _options;
	const NumberedFinder& _finder;
	TextureFolderSets& _found;

	maxon::BaseArray<Picture> _pictures;				// by name
	maxon::HashMap<maxon::String, KeyVotes> _votes;
	maxon::BaseArray<SetDraft> _drafts;
	maxon::BaseArray<MadeSet> _made;
};

// ---- Reading the names -----------------------------------------------------------------------------------------------

static maxon::String KeyOf(const maxon::BaseArray<NamePiece>& pieces)
{
	maxon::String key;
	for (maxon::Int i = 0; i < pieces.GetCount(); ++i)
		key += (i > 0 ? " "_s : maxon::String()) + pieces[i].text;
	return key;
}

maxon::Result<void> SetFinder::ReadNames()
{
	iferr_scope;
	for (const TextureFile& file : _folder.pictures)
	{
		Picture picture;
		picture.file = &file;
		picture.size = file.size;
		maxon::Int dot = 0;
		maxon::String name = file.name;
		if (name.FindLast("."_s, &dot))
		{
			picture.suffix = name.GetPart(dot + 1, name.GetLength() - dot - 1).ToLower();
			name = name.GetLeftPart(dot);
		}
		SplitName(name, picture.pieces) iferr_return;
		const maxon::Bool endsInNumber = picture.pieces.IsPopulated() && picture.pieces.GetLast()->kind == PIECE::DIGITS;
		maxon::Bool sizeAtEnd = false;
		TakeSizes(picture.pieces, picture.size, picture.bits, sizeAtEnd) iferr_return;
		picture.whole = KeyOf(picture.pieces);
		maxon::Bool atEnd = endsInNumber && !sizeAtEnd;
		for (maxon::Bool taken = true; taken;)
		{
			taken = TakeEnding(picture, atEnd) iferr_return;
		}
		FindReadings(picture) iferr_return;
		// (In the order of their names, whatever order the folder gave: the result does not hang on it. A folder is mostly listed so.)
		maxon::Int at = _pictures.GetCount();
		while (at > 0 && _pictures[at - 1].file->name.ToLower().Compare(file.name.ToLower()) == maxon::COMPARERESULT::GREATER)
			--at;
		_pictures.Insert(at, std::move(picture)) iferr_return;
	}
	return maxon::OK;
}

// "robot_1001_BaseColor.png", "BaseColor_robot_1001.png": a number beside the set's name can be a tile's and can be the name's own ("Brick_1225_Normal"). It is
// a tile's where the same name is there with several, the first tile among them.
maxon::Result<void> SetFinder::TellInnerTiles()
{
	iferr_scope;
	struct Member
	{
		maxon::Int picture = 0;
		maxon::Int place = NOTOK;			// of the number among the pieces; NOTOK: it was taken off the end
		maxon::Int32 value = 0;
	};
	struct Group
	{
		maxon::BaseArray<Member> members;
		maxon::Bool first = false;		// 1001 is there
		maxon::Bool several = false;
	};
	maxon::BaseArray<Group> groups;
	maxon::HashMap<maxon::String, maxon::Int> known;
	for (maxon::Int i = 0; i < _pictures.GetCount(); ++i)
	{
		const Picture& picture = _pictures[i];
		const maxon::BaseArray<NamePiece>& pieces = picture.pieces;
		const maxon::Bool last = IsTileNumber(picture.number, picture.numberValue);
		Member member;
		member.picture = i;
		maxon::BaseArray<NamePiece> rest;
		rest.CopyFrom(pieces) iferr_return;
		if (last || picture.tile.IsPopulated())
		{
			// (Behind the map's word it is no part of a name. A tile and a frame: SortNumbers.)
			if (picture.readings.IsEmpty() || picture.readings[0].first + picture.readings[0].count == pieces.GetCount() || (picture.tile.IsPopulated() && picture.number.IsPopulated()))
				continue;
			member.value = last ? picture.numberValue : picture.tileValue;
		}
		else
		{
			maxon::Int place = pieces.GetCount() - 2;
			while (place > 0 && !(pieces[place].kind == PIECE::DIGITS && IsTileNumber(pieces[place].text, NumberOf(pieces[place])) && HasTileSign(pieces[place].before) && HasTileSign(pieces[place + 1].before)))
				--place;
			if (place <= 0)
				continue;
			member.place = place;
			member.value = NumberOf(pieces[place]);
			rest.Erase(place) iferr_return;
		}
		maxon::Bool created = false;
		maxon::Int& index = known.InsertKey(FormatString("@|@|@|@|@", KeyOf(rest), last ? maxon::String() : picture.number, picture.variant, picture.size, picture.suffix), created) iferr_return;
		if (created)
		{
			index = groups.GetCount();
			groups.Append() iferr_return;
		}
		Group& group = groups[index];
		group.several = group.several || (group.members.IsPopulated() && group.members[0].value != member.value);
		group.first = group.first || member.value == FIRST_TILE;
		group.members.Append(member) iferr_return;
	}
	for (const Group& group : groups)
	{
		const maxon::Bool tiles = group.first && group.several;
		for (const Member& member : group.members)
		{
			Picture& picture = _pictures[member.picture];
			if (tiles == (member.place == NOTOK))
				continue;
			if (tiles)
			{
				picture.tile = picture.pieces[member.place].text;
				picture.tileValue = member.value;
				picture.pieces.Erase(member.place) iferr_return;
			}
			else
			{
				// The name's own again.
				maxon::String& number = picture.tile.IsPopulated() ? picture.tile : picture.number;
				NamePiece& piece = picture.pieces.Append() iferr_return;
				piece.text = number;
				piece.shown = number;
				piece.before = "_"_s;
				piece.kind = PIECE::DIGITS;
				number = maxon::String();
			}
			FindReadings(picture) iferr_return;
		}
	}
	return maxon::OK;
}

maxon::Bool SetFinder::EndsInWord(const maxon::BaseArray<NamePiece>& pieces, maxon::Int end) const
{
	MapWord word;
	for (maxon::Int count = 1; count <= maxon::Min(WORD_PIECES, end); ++count)
	{
		const maxon::String text = JoinPieces(pieces, end - count, count);
		if (_words.FindUserWord(text, word) || MapWords::FindBuiltInWord(text, word))
			return true;
	}
	return false;
}

// "BaseColor_ACEScg", "Normal_Utility - Raw": only right behind a map's word, since a set can be called "raw concrete" too.
maxon::Result<maxon::Bool> SetFinder::TakeColorSpace(Picture& picture)
{
	iferr_scope;
	static const struct { const maxon::Char* word; const maxon::Char* option; } SPACES[] =
	{
		{ "srgbtexture", "SRGB" }, { "srgb", "SRGB" }, { "acescg", "ACESCG" }, { "aces20651", "ACES2065_1" }, { "raw", "DATA" }, { "noncolor", "DATA" },
		{ "linearrec709", "LINEAR_REC709" }, { "linrec709", "LINEAR_REC709" }, { "linearsrgb", "LINEAR_REC709" }, { "linsrgb", "LINEAR_REC709" },
		{ "linear", "LINEAR_REC709" }, { "lin", "LINEAR_REC709" },
	};
	maxon::BaseArray<NamePiece>& pieces = picture.pieces;
	for (const auto& space : SPACES)
	{
		for (maxon::Int count = 1; count < pieces.GetCount() && count <= WORD_PIECES; ++count)
		{
			maxon::Int end = pieces.GetCount() - count;
			if (JoinPieces(pieces, end, count) != maxon::String(space.word))
				continue;
			// The family's name before it, as OCIO configurations have it.
			if (end > 1 && (pieces[end - 1].text == "utility"_s || pieces[end - 1].text == "aces"_s))
				--end;
			if (!EndsInWord(pieces, end))
				continue;
			picture.colorSpace = space.option;
			pieces.Erase(end, pieces.GetCount() - end) iferr_return;
			return true;
		}
	}
	return false;
}

// Takes one thing off the end of a name that is no part of the set's name. @p atEnd: what is there now is what the file's name ends in.
maxon::Result<maxon::Bool> SetFinder::TakeEnding(Picture& picture, maxon::Bool& atEnd)
{
	iferr_scope;
	maxon::BaseArray<NamePiece>& pieces = picture.pieces;
	// Something has to be left.
	if (pieces.GetCount() < 2)
		return false;
	const maxon::Bool spaceTaken = TakeColorSpace(picture) iferr_return;
	if (spaceTaken)
	{
		atEnd = false;
		return true;
	}
	// "u1_v1": a tile by its column and row.
	const maxon::Int all = pieces.GetCount();
	if (all > 4 && pieces[all - 4].text == "u"_s && pieces[all - 2].text == "v"_s && pieces[all - 2].before == "_"_s && picture.tile.IsEmpty())
	{
		const NamePiece& u = pieces[all - 3];
		const NamePiece& v = pieces[all - 1];
		if (u.kind == PIECE::DIGITS && v.kind == PIECE::DIGITS && u.before.IsEmpty() && v.before.IsEmpty() && u.text.GetLength() <= 2 && v.text.GetLength() <= 2)
		{
			picture.tile = FormatString("u@_v@", u.text, v.text);
			picture.tileValue = FIRST_TILE + NumberOf(u) - 1 + 10 * (NumberOf(v) - 1);
			pieces.Erase(all - 4, 4) iferr_return;
			atEnd = false;
			return true;
		}
	}
	const NamePiece last = pieces[pieces.GetCount() - 1];
	if (last.kind != PIECE::DIGITS)
	{
		if (!IsFileType(last.text))
			return false;
		atEnd = false;
		pieces.Pop();
		return true;
	}
	// A word of the user's that ends in a number.
	MapWord word;
	for (maxon::Int count = 2; count <= maxon::Min(WORD_PIECES, pieces.GetCount()); ++count)
	{
		if (_words.FindUserWord(JoinPieces(pieces, pieces.GetCount() - count, count), word))
			return false;
	}
	if (last.text.GetLength() > NUMBER_DIGITS)
		return false;
	const maxon::Int32 value = NumberOf(last);
	const maxon::Bool frame = atEnd;
	atEnd = false;
	// "NRM16": bits of a colour.
	if (last.before.IsEmpty() && (value == 16 || value == 32) && EndsInWord(pieces, pieces.GetCount() - 1))
	{
		picture.bits = value;
		pieces.Pop();
		return true;
	}
	if (!frame && IsSizeNumber(value) && picture.size == 0)
	{
		picture.size = value;
		pieces.Pop();
		return true;
	}
	// "color_1001_2k": tiles are known wherever their number stands.
	if (!frame && picture.tile.IsEmpty() && IsTileNumber(last.text, value))
	{
		picture.tile = last.text;
		picture.tileValue = value;
		pieces.Pop();
		return true;
	}
	if (!frame && picture.variant.IsPopulated())
		return false;
	pieces.Pop();
	// "v2", "VAR2": a version is no frame.
	static const maxon::Char* const VERSIONS[] = { "v", "var", "variant", "variation", "version" };
	const maxon::Bool version = pieces.GetCount() > 1 && IsOneOf(pieces.GetLast()->text, VERSIONS, sizeof(VERSIONS) / sizeof(VERSIONS[0]));
	if (version)
		pieces.Pop();
	if (frame && !version)
	{
		picture.number = last.text;
		picture.numberValue = value;
	}
	else
	{
		AddVariant(picture, last.text);
	}
	return true;
}

maxon::Result<Reading> SetFinder::MakeReading(const Picture& picture, const MapWord& word, maxon::Int first, maxon::Int count) const
{
	iferr_scope;
	Reading reading;
	reading.word = word;
	reading.first = first;
	reading.count = count;
	maxon::BaseArray<NamePiece> rest;
	rest.CopyFrom(picture.pieces) iferr_return;
	rest.Erase(first, count) iferr_return;
	reading.key = KeyOf(rest);
	reading.shown = ShowPieces(rest);
	// "color_brick_02": behind the set's name a number is part of it, but for the long ones of frames.
	if (first + count < picture.pieces.GetCount())
	{
		if (picture.variant.IsPopulated())
		{
			reading.key += " "_s + picture.variant;
			reading.shown += "_"_s + picture.variantShown;
		}
		reading.numbered = picture.number.IsPopulated() && picture.number.GetLength() <= VARIANT_DIGITS;
		if (reading.numbered)
		{
			reading.key += " "_s + picture.number;
			reading.shown += "_"_s + picture.number;
		}
	}
	return reading;
}

// The map words that end last, the longest first; and what a single letter at the end would say.
maxon::Result<void> SetFinder::FindReadings(Picture& picture)
{
	iferr_scope;
	picture.readings.Reset();
	picture.letter = Reading();
	const maxon::BaseArray<NamePiece>& pieces = picture.pieces;
	const maxon::Int all = pieces.GetCount();
	MapWord word;
	for (maxon::Int end = all; end > 0 && picture.readings.IsEmpty(); --end)
	{
		// (A letter alone counts only as the last word: "Set_D_wood" is no colour.)
		const NamePiece& last = pieces[end - 1];
		const maxon::Bool lost = last.kind == PIECE::LATIN && last.text.GetLength() == 1 && (end < all || (all > 1 && last.before.IsEmpty()));
		for (const maxon::Bool own : { true, false })
		{
			// The user's words win.
			if (picture.readings.IsPopulated())
				break;
			for (maxon::Int count = maxon::Min(WORD_PIECES, end); count > 0; --count)
			{
				const maxon::String text = JoinPieces(pieces, end - count, count);
				if ((count == 1 && lost) || !(own ? _words.FindUserWord(text, word) : MapWords::FindBuiltInWord(text, word)))
					continue;
				Reading reading = MakeReading(picture, word, end - count, count) iferr_return;
				picture.readings.Append(std::move(reading)) iferr_return;
			}
		}
	}
	if (all > 1 && pieces[all - 1].before.IsPopulated() && MapWords::FindLetter(pieces[all - 1].text, word))
	{
		picture.letter = MakeReading(picture, word, all - 1, 1) iferr_return;
	}
	return maxon::OK;
}

// ---- Choosing among the ways to read ---------------------------------------------------------------------------------

maxon::Result<void> SetFinder::CountVotes()
{
	iferr_scope;
	_votes.Reset();
	for (const Picture& picture : _pictures)
	{
		for (const Reading& reading : picture.readings)
		{
			KeyVotes& votes = _votes.InsertKey(reading.key) iferr_return;
			++votes.pictures;
			votes.maps |= BitOf(reading.word.map);
		}
	}
	return maxon::OK;
}

KeyVotes SetFinder::GetVotes(const maxon::String& key) const
{
	const auto* const found = _votes.Find(key);
	return found ? found->GetValue() : KeyVotes();
}

// "_COL_2K_METALNESS", "_NRM_2K_METALNESS": a last word that says something of the whole set. It is looked for word by word: pictures that
// end in the same one are read without it, and that holds where they then make a set of several maps.
maxon::Result<void> SetFinder::TakeSharedEndings()
{
	iferr_scope;
	struct Sharing
	{
		maxon::String word;
		maxon::Bool preview = false;
		maxon::BaseArray<maxon::Int> pictures;
	};
	maxon::BaseArray<Sharing> endings;
	for (maxon::Int i = 0; i < _pictures.GetCount(); ++i)
	{
		const Picture& picture = _pictures[i];
		const maxon::Int count = picture.pieces.GetCount();
		if (count < 2)
			continue;
		maxon::String word;
		maxon::Bool preview = false;
		if (picture.readings.IsPopulated() && picture.readings[0].first + picture.readings[0].count == count)
		{
			word = JoinPieces(picture.pieces, picture.readings[0].first, picture.readings[0].count);
		}
		else if (MapWords::IsPreviewWord(picture.pieces[count - 1].text))
		{
			word = picture.pieces[count - 1].text;
			preview = true;
		}
		if (word.IsEmpty())
			continue;
		maxon::Int place = 0;
		while (place < endings.GetCount() && endings[place].word != word)
			++place;
		if (place == endings.GetCount())
		{
			Sharing& sharing = endings.Append() iferr_return;
			sharing.word = word;
			sharing.preview = preview;
		}
		endings[place].pictures.Append(i) iferr_return;
	}
	for (const Sharing& sharing : endings)
	{
		if (sharing.pictures.GetCount() > 1)
		{
			TryWithoutEnding(sharing.pictures, sharing.preview) iferr_return;
		}
	}
	return maxon::OK;
}

maxon::Result<void> SetFinder::TryWithoutEnding(const maxon::BaseArray<maxon::Int>& sharing, maxon::Bool preview)
{
	iferr_scope;
	struct Trial
	{
		maxon::Int index = 0;
		Picture picture;
	};
	struct Group
	{
		maxon::BaseArray<Trial> trials;
		KeyVotes votes;
		maxon::Int others = 0;			// at most so many pictures share a set's name with one of them as they are read now
	};
	maxon::BaseArray<Group> groups;
	maxon::HashMap<maxon::String, maxon::Int> places;
	for (const maxon::Int index : sharing)
	{
		const Picture& now = _pictures[index];
		Trial trial;
		trial.index = index;
		Picture& picture = trial.picture;
		picture.file = now.file;
		picture.suffix = now.suffix;
		picture.pieces.CopyFrom(now.pieces) iferr_return;
		picture.whole = now.whole;
		picture.size = now.size;
		picture.bits = now.bits;
		picture.colorSpace = now.colorSpace;
		picture.number = now.number;
		picture.numberValue = now.numberValue;
		picture.tile = now.tile;
		picture.tileValue = now.tileValue;
		picture.variant = now.variant;
		picture.variantShown = now.variantShown;
		const maxon::Int count = preview ? 1 : now.readings[0].count;
		picture.pieces.Erase(picture.pieces.GetCount() - count, count) iferr_return;
		maxon::Bool atEnd = false;
		for (maxon::Bool taken = true; taken;)
		{
			taken = TakeEnding(picture, atEnd) iferr_return;
		}
		FindReadings(picture) iferr_return;
		if (picture.readings.IsEmpty())
			continue;
		const Reading& reading = picture.readings[0];
		maxon::Bool created = false;
		maxon::Int& place = places.InsertKey(reading.key, created) iferr_return;
		if (created)
		{
			place = groups.GetCount();
			groups.Append() iferr_return;
		}
		Group& group = groups[place];
		++group.votes.pictures;
		group.votes.maps |= BitOf(reading.word.map);
		if (!preview)
			group.others = maxon::Max(group.others, GetVotes(now.readings[0].key).pictures - 1);
		group.trials.Append(std::move(trial)) iferr_return;
	}
	for (Group& group : groups)
	{
		// A preview beside the real map is one ("wood_color_thumb"); a word like "metal" can be the set's name as well.
		const maxon::Bool taken = preview ? GetVotes(group.trials[0].picture.readings[0].key).pictures == 0 : group.votes.pictures - 1 > group.others;
		if (group.votes.CountMaps() < 2 || !taken)
			continue;
		for (Trial& trial : group.trials)
			_pictures[trial.index] = std::move(trial.picture);
	}
	return maxon::OK;
}

// The way each name is read. All are judged by the same votes, so that the order of the files does not matter.
void SetFinder::ChooseReadings()
{
	for (Picture& picture : _pictures)
	{
		const Reading* best = nullptr;
		maxon::Int others = 0;
		for (const Reading& reading : picture.readings)
		{
			const maxon::Int votes = GetVotes(reading.key).pictures - 1;
			if (!best || votes > others)
			{
				best = &reading;
				others = votes;
			}
		}
		if (others == 0 && picture.letter.word.map != TEXTUREMAP::NONE && GetVotes(picture.letter.key).pictures > 0)
			best = &picture.letter;
		const maxon::Int count = picture.pieces.GetCount();
		const maxon::Bool atEnd = best && best->first + best->count == count;
		const KeyVotes whole = GetVotes(picture.whole);
		if (whole.CountMaps() > 1 && whole.pictures > others)
		{
			// "MetalPlates006.png" beside "MetalPlates006_Color.png".
			picture.reason = "it has a set's whole name and no word for a map (mostly a preview)"_s;
		}
		else if (!atEnd && count > 0 && MapWords::IsPreviewWord(picture.pieces[count - 1].text))
		{
			picture.reason = "a preview, by its name"_s;
		}
		else if (!best)
		{
			picture.reason = "no word in its name says which map it is"_s;
			if (picture.letter.word.map != TEXTUREMAP::NONE)
				picture.reason += FormatString(" (\"@\" could be @, but no other picture of its set is named in full)", picture.pieces[count - 1].shown, GetTextureMapName(picture.letter.word.map));
		}
		else if (best->word.map == TEXTUREMAP::UNUSED)
		{
			picture.reason = maxon::String(best->word.reason);
		}
		picture.out = picture.reason.IsPopulated();
		if (picture.out)
			continue;
		picture.chosen = *best;
		if (picture.chosen.numbered)
			picture.number = maxon::String();
		if (picture.chosen.first + picture.chosen.count < count)
		{
			picture.variant = maxon::String();
			picture.variantShown = maxon::String();
		}
	}
}

// ---- The sets --------------------------------------------------------------------------------------------------------

maxon::Result<void> SetFinder::MakeDrafts()
{
	iferr_scope;
	maxon::HashMap<maxon::String, maxon::Int> places;
	for (maxon::Int i = 0; i < _pictures.GetCount(); ++i)
	{
		const Picture& picture = _pictures[i];
		if (picture.out)
			continue;
		maxon::Bool created = false;
		maxon::Int& place = places.InsertKey(picture.chosen.key, created) iferr_return;
		if (created)
		{
			place = _drafts.GetCount();
			SetDraft& draft = _drafts.Append() iferr_return;
			draft.shown = picture.chosen.shown;
		}
		_drafts[place].pictures.Append(i) iferr_return;
	}
	// "roughness.png" beside the one set of the folder belongs to it.
	const auto* const nameless = places.Find(maxon::String());
	if (nameless && _drafts.GetCount() == 2)
	{
		const maxon::Int from = nameless->GetValue();
		SetDraft& named = _drafts[1 - from];
		for (const maxon::Int index : _drafts[from].pictures)
		{
			named.pictures.Append(index) iferr_return;
		}
		_drafts.Erase(from) iferr_return;
	}
	return maxon::OK;
}

// "1001-1004, 1011" for numbers in rising order.
static maxon::String DescribeNumbers(const maxon::BaseArray<maxon::Int32>& numbers)
{
	maxon::String text;
	for (maxon::Int i = 0; i < numbers.GetCount();)
	{
		maxon::Int end = i;
		while (end + 1 < numbers.GetCount() && numbers[end + 1] == numbers[end] + 1)
			++end;
		text += (i > 0 ? ", "_s : maxon::String()) + (end > i ? FormatString("@-@", numbers[i], numbers[end]) : FormatString("@", numbers[i]));
		i = end + 1;
	}
	return text;
}

// Whether the number @p picture ends in goes on in another picture of the same map: "1024" between 1023 and 1025 is no size, and neither is it beside another
// tile's number, since no other size is one ("1001", "1011", "1024").
maxon::Bool SetFinder::HasNeighbour(const SetDraft& draft, const Picture& picture) const
{
	const maxon::Bool tile = IsTileNumber(picture.number, picture.numberValue);
	for (const maxon::Int index : draft.pictures)
	{
		const Picture& other = _pictures[index];
		if (other.number.IsEmpty() || SlotOf(other) != SlotOf(picture) || other.suffix != picture.suffix)
			continue;
		if (maxon::Abs(other.numberValue - picture.numberValue) == 1 || (tile && other.numberValue != picture.numberValue && IsTileNumber(other.number, other.numberValue)))
			return true;
	}
	return false;
}

// Asks what the @p pictures are, which differ in their number alone, the lowest first. As a sequence or as tiles the first stands for all of them.
// @param[in] tiles  Their numbers are tiles'.
// @return  False: they are single pictures.
maxon::Result<maxon::Bool> SetFinder::TakeAsOne(const maxon::BaseArray<maxon::Int>& pictures, maxon::Bool tiles)
{
	iferr_scope;
	Picture& first = _pictures[pictures[0]];
	NumberedPicture found;
	_finder(first.file->path, found) iferr_return;
	if (found.image.source == IMAGESOURCE::FILE && (!tiles || pictures.GetCount() == 1))
		return false;
	first.image = found.image;
	const maxon::Bool tiled = found.image.source == IMAGESOURCE::TILED;
	maxon::BaseArray<maxon::Int32> numbers;
	for (const maxon::Int index : pictures)
	{
		Picture& picture = _pictures[index];
		maxon::Bool belongs = !tiled && found.image.source != IMAGESOURCE::FILE;
		for (const cinema::Filename& file : found.tiles)
			belongs = belongs || file == picture.file->path;
		if (belongs && tiled)
		{
			numbers.Append(picture.numberValue) iferr_return;
		}
		if (index == pictures[0])
			continue;
		picture.out = true;
		if (belongs)
			picture.follows = pictures[0];
		else if (tiled)
			picture.reason = FormatString("numbered like a tile of \"@\", but its name differs from that in more than the number (capitals count)", first.file->name);
		else
			picture.reason = FormatString("one of @ pictures numbered like UDIM tiles, which are none for Blender", pictures.GetCount()) + (found.outside.IsPopulated() ? FormatString(" because of \"@\" beside them", found.outside) : maxon::String());
	}
	first.tiles = numbers.GetCount();
	first.tileNumbers = DescribeNumbers(numbers);
	return true;
}

// What the numbers of the names are: sizes, tiles, frames or variants.
maxon::Result<void> SetFinder::SortNumbers(SetDraft& draft)
{
	iferr_scope;
	for (const maxon::Int index : draft.pictures)
	{
		Picture& picture = _pictures[index];
		// (With its size said already, "color_2k_1024" ends in a tile.)
		if (picture.number.IsPopulated() && picture.size == 0 && IsSizeNumber(picture.numberValue) && !HasNeighbour(draft, picture))
		{
			picture.size = picture.numberValue;
			picture.number = maxon::String();
		}
	}
	// The pictures that differ in the number alone, in the order of their numbers.
	struct Numbered
	{
		maxon::String key;
		maxon::BaseArray<maxon::Int> pictures;
		maxon::Bool tiles = true;		// all the numbers are tiles'
	};
	maxon::BaseArray<Numbered> groups;
	for (const maxon::Int index : draft.pictures)
	{
		Picture& picture = _pictures[index];
		maxon::Bool tile = IsTileNumber(picture.number, picture.numberValue);
		if (picture.tile.IsPopulated())
		{
			if (picture.number.IsPopulated())
			{
				// A tile and a frame: no node plays tiles.
				AddVariant(picture, picture.tile);
				tile = false;
			}
			else
			{
				picture.number = picture.tile;
				picture.numberValue = picture.tileValue;
				tile = true;
			}
		}
		if (picture.number.IsEmpty())
			continue;
		const maxon::String key = FormatString("@ @ @ @ @ @", SlotOf(picture), maxon::Int(picture.chosen.word.normal), picture.chosen.word.opacityInAlpha, picture.size, picture.variant, picture.suffix);
		maxon::Int place = 0;
		while (place < groups.GetCount() && groups[place].key != key)
			++place;
		if (place == groups.GetCount())
		{
			Numbered& group = groups.Append() iferr_return;
			group.key = key;
		}
		groups[place].tiles = groups[place].tiles && tile;
		maxon::BaseArray<maxon::Int>& members = groups[place].pictures;
		maxon::Int at = members.GetCount();
		while (at > 0 && _pictures[members[at - 1]].numberValue > picture.numberValue)
			--at;
		members.Insert(at, index) iferr_return;
	}
	// (Variants or frames is decided for the set as a whole: one that moves has no variants. Tiles do not move.)
	maxon::Bool variants = true;
	for (const Numbered& group : groups)
	{
		if (group.pictures.GetCount() > 1 && !group.tiles)
			variants = variants && group.pictures.GetCount() <= VARIANT_COUNT && _pictures[*group.pictures.GetLast()].number.GetLength() <= VARIANT_DIGITS;
	}
	for (const Numbered& group : groups)
	{
		maxon::Bool taken = false;
		if (group.tiles || (group.pictures.GetCount() > 1 && !variants))
		{
			taken = TakeAsOne(group.pictures, group.tiles) iferr_return;
		}
		if (taken)
			continue;
		for (const maxon::Int index : group.pictures)
			AddVariant(_pictures[index], _pictures[index].number);
	}
	return maxon::OK;
}

// "fire_color_0001_2k.png": frames whose number is not at the end cannot be played, and are no hundred materials. The first one is taken.
maxon::Result<void> SetFinder::LimitVariants(const SetDraft& draft)
{
	iferr_scope;
	for (maxon::Int slot = 0; slot < SLOT_COUNT; ++slot)
	{
		maxon::HashSet<maxon::String> numbers;
		Picture* first = nullptr;
		for (const maxon::Int index : draft.pictures)
		{
			Picture& picture = _pictures[index];
			if (picture.out || SlotOf(picture) != slot || picture.variant.IsEmpty())
				continue;
			numbers.Insert(picture.variant) iferr_return;
			if (!first)
				first = &picture;
		}
		if (numbers.GetCount() <= MOST_VARIANTS)
			continue;
		const maxon::String kept = first->variant;
		for (const maxon::Int index : draft.pictures)
		{
			Picture& picture = _pictures[index];
			if (picture.out || SlotOf(picture) != slot || picture.variant.IsEmpty())
				continue;
			picture.out = picture.variant != kept;
			if (picture.out)
				picture.reason = FormatString("one of @ @ pictures that differ in a number: too many for variants, and frames are known by a number that is the last thing in the name", numbers.GetCount(), NameOf(picture.chosen.word));
			picture.variant = maxon::String();
			picture.variantShown = maxon::String();
		}
	}
	return maxon::OK;
}

maxon::Result<void> SetFinder::MakeSets(const SetDraft& draft)
{
	iferr_scope;
	LimitVariants(draft) iferr_return;
	// The numbers count where a map is there with two of them; one alone ("wood_normal_02") says nothing.
	maxon::Bool several = false;
	maxon::Bool plain = false;			// a map is there with a number and without: that is a material of its own
	for (maxon::Int slot = 0; slot < SLOT_COUNT; ++slot)
	{
		const maxon::String* first = nullptr;
		for (const maxon::Int index : draft.pictures)
		{
			const Picture& picture = _pictures[index];
			if (picture.out || SlotOf(picture) != slot)
				continue;
			if (first && *first != picture.variant)
			{
				several = true;
				plain = plain || first->IsEmpty() || picture.variant.IsEmpty();
			}
			else
			{
				first = &picture.variant;
			}
		}
	}
	if (!several)
		return MakeSet(draft, nullptr, maxon::String());
	// (Those of the colours first: their numbers name the materials.)
	struct Variant
	{
		maxon::String key;
		maxon::String shown;
	};
	maxon::BaseArray<Variant> variants;
	for (const maxon::Bool colors : { true, false })
	{
		for (const maxon::Int index : draft.pictures)
		{
			const Picture& picture = _pictures[index];
			if (picture.out || (picture.chosen.word.map == TEXTUREMAP::COLOR) != colors || (picture.variant.IsEmpty() && !plain))
				continue;
			maxon::Bool known = false;
			for (const Variant& variant : variants)
				known = known || variant.key == picture.variant;
			if (known)
				continue;
			Variant& variant = variants.Append() iferr_return;
			variant.key = picture.variant;
			variant.shown = picture.variantShown;
		}
	}
	for (const Variant& variant : variants)
	{
		MakeSet(draft, &variant.key, variant.shown) iferr_return;
	}
	return maxon::OK;
}

static maxon::Int RankOf(const maxon::String& suffix, maxon::Bool color)
{
	// For colours the types whose colour space is certain first, for numbers those that hold more bits.
	static const maxon::Char* const COLORS[] = { "png", "jpg", "jpeg", "webp", "tif", "tiff", "tga", "bmp", "psd", "jp2" };
	static const maxon::Char* const NUMBERS[] = { "exr", "tif", "tiff", "png", "psd", "jp2", "hdr", "tga", "bmp", "webp" };
	const maxon::Int count = 10;
	for (maxon::Int i = 0; i < count; ++i)
	{
		if (suffix == maxon::String(color ? COLORS[i] : NUMBERS[i]))
			return i;
	}
	return count;
}

// Which of two pictures of the same map is taken.
maxon::Bool SetFinder::IsBetter(const Picture& a, const Picture& b, maxon::Bool opacityPicture) const
{
	const MapWord& wordA = a.chosen.word;
	const MapWord& wordB = b.chosen.word;
	if (wordA.normal != wordB.normal)
	{
		// OpenGL's before one that says nothing, DirectX's last.
		auto order = [](NORMALKIND kind) { return kind == NORMALKIND::OPENGL ? 0 : kind == NORMALKIND::UNMARKED ? 1 : 2; };
		return order(wordA.normal) < order(wordB.normal);
	}
	// A colour picture that brings the opacity is wanted where no picture of its own does.
	if (wordA.opacityInAlpha != wordB.opacityInAlpha)
		return wordA.opacityInAlpha != opacityPicture;
	if (a.size != b.size)
	{
		if (_options.size > 0 && (a.size == _options.size || b.size == _options.size))
			return a.size == _options.size;
		return a.size > b.size;
	}
	const maxon::Bool color = IsColorMap(wordA.map);
	if (!color && a.bits != b.bits)
		return a.bits > b.bits;
	const maxon::Int rankA = RankOf(a.suffix, color);
	const maxon::Int rankB = RankOf(b.suffix, color);
	// (Alike in everything: the first by its name, which is the one looked at first.)
	return rankA < rankB;
}

maxon::String SetFinder::WhyNot(const Picture& picture, const Picture& taken) const
{
	const maxon::String& name = taken.file->name;
	const maxon::String map = NameOf(picture.chosen.word);
	if (picture.chosen.word.normal != taken.chosen.word.normal && picture.chosen.word.normal == NORMALKIND::DIRECTX)
		return FormatString("the DirectX version of the @ map; \"@\" is taken", map, name);
	if (picture.size != taken.size)
		return FormatString("another size of the @ map; \"@\" is taken", map, name);
	if (picture.suffix != taken.suffix)
		return FormatString("the @ map in another file type; \"@\" is taken", map, name);
	return FormatString("another picture of the @ map; \"@\" is taken", map, name);
}

maxon::Result<TextureSetMap> SetFinder::MakeMap(const Picture& picture) const
{
	iferr_scope;
	const MapWord& word = picture.chosen.word;
	TextureSetMap map;
	map.map = word.map;
	map.name = picture.file->name;
	map.path = picture.file->path;
	map.size = picture.size;
	map.directX = word.normal == NORMALKIND::DIRECTX || (word.normal == NORMALKIND::UNMARKED && _options.directX && (word.map == TEXTUREMAP::NORMAL || word.map == TEXTUREMAP::COAT_NORMAL));
	map.opacityInAlpha = word.opacityInAlpha;
	map.packed = word.map == TEXTUREMAP::PACKED ? &GetPackedLayout(word.layout) : nullptr;
	map.image = picture.image;
	map.tiles = picture.tiles;
	map.tileNumbers = picture.tileNumbers;
	if (!IsColorMap(word.map))
	{
		// (A linear space of colours says of numbers only that they are not encoded.)
		map.colorSpace = picture.colorSpace && maxon::CString(picture.colorSpace) == "SRGB"_cs ? "SRGB" : "DATA";
	}
	else if (picture.colorSpace)
	{
		map.colorSpace = picture.colorSpace;
	}
	else
	{
		map.colorSpace = "COLOR";
		if (picture.suffix == "exr"_s || picture.suffix == "hdr"_s)
		{
			// The plugin reads these as linear values ("Color"). Poliigon says of its own that they are sRGB encoded.
			if (picture.file->name.ToLower().StartsWith("poliigon"_s))
				map.colorSpace = "SRGB";
			else
				map.guessedLinear = true;
		}
	}
	return map;
}

// One material of the pictures of @p draft; with @p variant the one of that number.
maxon::Result<void> SetFinder::MakeSet(const SetDraft& draft, const maxon::String* variant, const maxon::String& variantShown)
{
	iferr_scope;
	maxon::Bool opacityPicture = false;
	for (const maxon::Int index : draft.pictures)
		opacityPicture = opacityPicture || (!_pictures[index].out && _pictures[index].chosen.word.map == TEXTUREMAP::OPACITY);

	MadeSet made;
	made.set.name = draft.shown;
	if (variant)
		made.variant = variantShown;
	maxon::Int taken[SLOT_COUNT];
	maxon::Int numbered = 0;				// maps with the number itself
	maxon::Bool colorMissing = false;	// there are colours, but not for this number
	for (maxon::Int slot = 0; slot < SLOT_COUNT; ++slot)
	{
		taken[slot] = NOTOK;
		// A map with the number, else the one without any; with other numbers only there is none for this material.
		maxon::Bool own = false;
		maxon::Bool shared = false;
		maxon::String others;
		maxon::String lastOther;
		for (const maxon::Int index : draft.pictures)
		{
			const Picture& picture = _pictures[index];
			if (picture.out || SlotOf(picture) != slot || !variant)
				continue;
			own = own || picture.variant == *variant;
			shared = shared || picture.variant.IsEmpty();
			if (picture.variant != lastOther)
				others += (others.IsPopulated() ? ", "_s : maxon::String()) + picture.variantShown;
			lastOther = picture.variant;
		}
		maxon::Int first = NOTOK;
		for (const maxon::Int index : draft.pictures)
		{
			const Picture& picture = _pictures[index];
			if (picture.out || SlotOf(picture) != slot)
				continue;
			first = index;
			if (variant && (own ? picture.variant != *variant : picture.variant.IsPopulated()))
				continue;
			if (taken[slot] == NOTOK || IsBetter(picture, _pictures[taken[slot]], opacityPicture))
				taken[slot] = index;
		}
		if (taken[slot] == NOTOK)
		{
			if (first != NOTOK)
			{
				colorMissing = colorMissing || slot == maxon::Int(TEXTUREMAP::COLOR);
				made.set.notes.Append(FormatString("it has no @ map: those there are have other numbers (@).", NameOf(_pictures[first].chosen.word), others)) iferr_return;
			}
			continue;
		}
		numbered += own && variant && variant->IsPopulated() ? 1 : 0;
		for (const maxon::Int index : draft.pictures)
		{
			Picture& picture = _pictures[index];
			if (!picture.out && SlotOf(picture) == slot && index != taken[slot] && picture.variant == _pictures[taken[slot]].variant && picture.reason.IsEmpty())
				picture.reason = WhyNot(picture, _pictures[taken[slot]]);
		}
	}

	// "wood_normal_03" beside colours of 01 and 02 alone makes no material.
	if (colorMissing && numbered < 2)
	{
		for (const maxon::Int index : taken)
		{
			if (index != NOTOK && _pictures[index].variant == *variant && _pictures[index].reason.IsEmpty())
				_pictures[index].reason = FormatString("the only map with the number @, which no base colour has", variantShown);
		}
		return maxon::OK;
	}

	for (const maxon::Int index : taken)
	{
		if (index == NOTOK)
			continue;
		TextureSetMap map = MakeMap(_pictures[index]) iferr_return;
		made.set.maps.Append(std::move(map)) iferr_return;
		made.pictures.Append(index) iferr_return;
	}
	// Any roughness wins over a gloss, which would have to be turned over. (A packed picture is taken whatever else there is: which of its channels are
	// used is the material's to say.)
	if (made.set.Find(TEXTUREMAP::GLOSS) && made.set.Has(TEXTUREMAP::ROUGHNESS))
	{
		for (maxon::Int i = made.pictures.GetCount() - 1; i >= 0; --i)
		{
			Picture& picture = _pictures[made.pictures[i]];
			if (picture.chosen.word.map != TEXTUREMAP::GLOSS)
				continue;
			picture.reason = "there is a roughness map"_s;
			made.set.maps.Erase(i) iferr_return;
			made.pictures.Erase(i) iferr_return;
		}
	}
	for (const maxon::Int index : made.pictures)
		_pictures[index].used = true;
	// A map that lacks a tile another has.
	const TextureSetMap* most = nullptr;
	for (const TextureSetMap& map : made.set.maps)
	{
		if (map.tiles > 0 && (!most || map.tiles > most->tiles))
			most = &map;
	}
	for (const TextureSetMap& map : made.set.maps)
	{
		if (map.tiles > 0 && map.tileNumbers != most->tileNumbers)
		{
			made.set.notes.Append(FormatString("its maps have different tiles (@ @, @ @): Blender shows pink where one is missing.", GetTextureMapName(most->map), most->tileNumbers, GetTextureMapName(map.map), map.tileNumbers)) iferr_return;
		}
	}
	if (made.set.maps.IsPopulated())
	{
		_made.Append(std::move(made)) iferr_return;
	}
	return maxon::OK;
}

// A lone roughness or normal map beside other sets is mostly a picture whose name went astray: no material is worth making of it. A packed picture is
// several maps.
maxon::Result<void> SetFinder::LeaveOutLoosePictures()
{
	iferr_scope;
	if (_made.GetCount() < 2)
		return maxon::OK;
	for (maxon::Int i = _made.GetCount() - 1; i >= 0; --i)
	{
		const MadeSet& made = _made[i];
		if (made.pictures.GetCount() > 1 || made.set.maps[0].map == TEXTUREMAP::COLOR || made.set.maps[0].packed)
			continue;
		Picture& picture = _pictures[made.pictures[0]];
		picture.used = false;
		picture.reason = FormatString("the only map (@) of ", GetTextureMapName(made.set.maps[0].map)) + (made.set.name.IsPopulated() ? FormatString("a set \"@\"", made.set.name) : "a set without a name"_s) + ", which makes no material beside the others"_s;
		_made.Erase(i) iferr_return;
	}
	return maxon::OK;
}

maxon::Result<void> SetFinder::NameSets()
{
	iferr_scope;
	// The folder's name without a size: "MetalPlates006_1K-JPG".
	maxon::String folder = _folder.name;
	maxon::BaseArray<NamePiece> pieces;
	SplitName(folder, pieces) iferr_return;
	maxon::Int32 size = 0;
	maxon::Int32 bits = 0;
	maxon::Bool atEnd = false;
	const maxon::Int before = pieces.GetCount();
	TakeSizes(pieces, size, bits, atEnd) iferr_return;
	if (pieces.IsPopulated() && pieces.GetCount() != before)
		folder = ShowPieces(pieces);

	// (Variants of one set are one set.)
	maxon::Bool alone = true;
	for (const MadeSet& made : _made)
		alone = alone && made.set.name == _made[0].set.name;
	for (MadeSet& made : _made)
	{
		TextureSet& set = made.set;
		const maxon::String variant = made.variant.IsPopulated() ? "_"_s + made.variant : maxon::String();
		if (alone || set.name.IsEmpty())
		{
			set.name = folder + variant;
			if (folder != _folder.name)
				set.fullName = _folder.name + variant;
		}
		else
		{
			set.name += variant;
		}
		_found.sets.Append(std::move(set)) iferr_return;
	}
	return maxon::OK;
}

maxon::Result<void> SetFinder::ReportUnused()
{
	iferr_scope;
	for (const Picture& picture : _pictures)
	{
		// (A sequence or a set of tiles is used or not as a whole: one line tells of it.)
		if (picture.used || picture.follows != NOTOK)
			continue;
		UnusedPicture& unused = _found.unused.Append() iferr_return;
		unused.name = picture.file->name;
		unused.reason = picture.reason;
		const maxon::String numbered = DescribeNumbered(picture.image, picture.tiles);
		if (numbered.IsPopulated())
			unused.reason += " ("_s + numbered + ")"_s;
	}
	return maxon::OK;
}

} // namespace

maxon::Result<void> FindTextureSets(const TextureFolder& folder, const MapWords& words, const TextureSetOptions& options, const NumberedFinder& finder, TextureFolderSets& found)
{
	found.sets.Reset();
	found.unused.Reset();
	return SetFinder(folder, words, options, finder, found).Run();
}

maxon::Bool IsSizeName(const maxon::String& name, maxon::Int32& size)
{
	maxon::BaseArray<NamePiece> pieces;
	maxon::Int32 bits = 0;
	maxon::Bool atEnd = false;
	iferr (SplitName(name, pieces))
		return false;
	const maxon::Bool named = pieces.IsPopulated();
	iferr (TakeSizes(pieces, size, bits, atEnd))
		return false;
	if (pieces.GetCount() == 1 && IsFileType(pieces[0].text))
		return true;
	return named && pieces.IsEmpty();
}

} // namespace cyclesrender
