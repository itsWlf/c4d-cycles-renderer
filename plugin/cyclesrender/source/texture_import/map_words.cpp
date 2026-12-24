// SPDX-License-Identifier: Apache-2.0
// The words of texture maps, and names taken apart (map_words.h). Reading order: the words, looking one up, the pieces of a name.

#include "c4d.h"

#include "../prefs/settings.h"
#include "map_words.h"

namespace cyclesrender
{

// ---- The words -------------------------------------------------------------------------------------------------------

// Where the list comes from: the names the texture sources publish for their own files, read on their pages and in their file lists on
// 2026-12-23 (Poly Haven's texture standard and file API, ambientCG's downloads, Poliigon's texture specifications and its older names,
// Megascans' map types, TurboSquid's StemCell, Substance 3D Painter's documentation), and common spellings of the same words, marked "own".
// It is not taken from another program's list.
struct WordEntry
{
	const maxon::Char* word;
	TEXTUREMAP map;
};

static const WordEntry WORDS[] =
{
	{ "basecolor", TEXTUREMAP::COLOR },
	{ "color", TEXTUREMAP::COLOR },
	{ "colour", TEXTUREMAP::COLOR },							// own
	{ "basecolour", TEXTUREMAP::COLOR },					// own
	{ "col", TEXTUREMAP::COLOR },
	{ "bcolor", TEXTUREMAP::COLOR },
	{ "albedo", TEXTUREMAP::COLOR },
	{ "diffuse", TEXTUREMAP::COLOR },
	{ "diff", TEXTUREMAP::COLOR },
	{ "basecoloropacity", TEXTUREMAP::COLOR },		// (the opacity in alpha: FindBuiltInWord)
	{ "roughness", TEXTUREMAP::ROUGHNESS },
	{ "rough", TEXTUREMAP::ROUGHNESS },
	{ "rgh", TEXTUREMAP::ROUGHNESS },							// own
	{ "gloss", TEXTUREMAP::GLOSS },
	{ "glossiness", TEXTUREMAP::GLOSS },
	{ "smoothness", TEXTUREMAP::GLOSS },					// own
	{ "metalness", TEXTUREMAP::METALNESS },
	{ "metallic", TEXTUREMAP::METALNESS },
	{ "metal", TEXTUREMAP::METALNESS },
	{ "specularlevel", TEXTUREMAP::SPECULAR },
	{ "specular", TEXTUREMAP::SPECULAR },
	{ "spec", TEXTUREMAP::SPECULAR },
	{ "refl", TEXTUREMAP::SPECULAR },
	{ "normal", TEXTUREMAP::NORMAL },
	{ "normals", TEXTUREMAP::NORMAL },						// own
	{ "nrm", TEXTUREMAP::NORMAL },
	{ "nor", TEXTUREMAP::NORMAL },
	{ "norm", TEXTUREMAP::NORMAL },
	{ "bump", TEXTUREMAP::BUMP },
	{ "displacement", TEXTUREMAP::HEIGHT },
	{ "disp", TEXTUREMAP::HEIGHT },
	{ "height", TEXTUREMAP::HEIGHT },
	{ "ambientocclusion", TEXTUREMAP::OCCLUSION },
	{ "mixedao", TEXTUREMAP::OCCLUSION },
	{ "occlusion", TEXTUREMAP::OCCLUSION },
	{ "ao", TEXTUREMAP::OCCLUSION },
	{ "opacity", TEXTUREMAP::OPACITY },
	{ "opac", TEXTUREMAP::OPACITY },
	{ "alpha", TEXTUREMAP::OPACITY },
	{ "transparency", TEXTUREMAP::OPACITY },			// own
	{ "emission", TEXTUREMAP::EMISSION },
	{ "emissive", TEXTUREMAP::EMISSION },
	{ "emis", TEXTUREMAP::EMISSION },
	{ "transmission", TEXTUREMAP::TRANSMISSION },
	{ "trans", TEXTUREMAP::TRANSMISSION },				// (StemCell's; others mean transparency by it)
	{ "scatteringcolor", TEXTUREMAP::SUBSURFACE },
	{ "translucencycolor", TEXTUREMAP::SUBSURFACE },
	{ "translucency", TEXTUREMAP::SUBSURFACE },
	{ "sss", TEXTUREMAP::SUBSURFACE },
	{ "sheencolor", TEXTUREMAP::SHEEN },
	{ "sheen", TEXTUREMAP::SHEEN },
	{ "coat", TEXTUREMAP::COAT },
	{ "clearcoat", TEXTUREMAP::COAT },						// own
	{ "coatroughness", TEXTUREMAP::COAT_ROUGHNESS },
	{ "coatrough", TEXTUREMAP::COAT_ROUGHNESS },	// own
	{ "coatnormal", TEXTUREMAP::COAT_NORMAL },
};

// The packed pictures. ORM is the user's word for "packed" too, so it stays the first row.
static const PackedLayout PACKED_LAYOUTS[PACKED_LAYOUT_COUNT] =
{
	// Published by Poliigon ("ORM") and in glTF's order; Poly Haven's "arm" and Painter's long name have the same (arm compared with the single maps of
	// 6 sets, 2026-12-23: red and green equal).
	{ "packed", "Occlusion, Roughness, Metalness", { "orm", "arm", "occlusionroughnessmetallic" }, { TEXTUREMAP::OCCLUSION, TEXTUREMAP::ROUGHNESS, TEXTUREMAP::METALNESS }, { 1.0, 1.0, 1.0 } },
	// Megascans: named by its first letters; that blue is the displacement is said by its users, not by a page of the source, and was not measured.
	{ "packed_ordp", "Occlusion, Roughness, Displacement", { "ordp", nullptr, nullptr }, { TEXTUREMAP::OCCLUSION, TEXTUREMAP::ROUGHNESS, TEXTUREMAP::HEIGHT }, { 1.0, 1.0, 1.0 } },
	// Poly Haven's older "rough_ao", which its texture standard does not describe. Measured on 12 of its sets against their single maps (2026-12-23,
	// docs/reference/blender.md, "Poly Haven's rough_ao"): red and blue are the roughness to the power 2/3, green is the occlusion.
	{ "packed_rough_ao", "Roughness, Occlusion", { "roughao", nullptr, nullptr }, { TEXTUREMAP::ROUGHNESS, TEXTUREMAP::OCCLUSION, TEXTUREMAP::ROUGHNESS }, { 1.5, 1.0, 1.5 } },
};

// Pictures the sources have and no material here takes.
struct UnusedWordEntry
{
	const maxon::Char* word;
	const maxon::Char* reason;
};

static const UnusedWordEntry UNUSED_WORDS[] =
{
	{ "cavity", "a cavity map has no input to go to" },
	{ "id", "an ID map only tells parts of the picture apart" },
	{ "mask", "the name \"mask\" does not say what for" },
	{ "thin", "a map of thin parts has no input to go to" },
};

static const WordEntry LETTERS[] =
{
	{ "d", TEXTUREMAP::COLOR },
	{ "r", TEXTUREMAP::ROUGHNESS },
	{ "m", TEXTUREMAP::METALNESS },
	{ "s", TEXTUREMAP::SPECULAR },
	{ "n", TEXTUREMAP::NORMAL },
	{ "h", TEXTUREMAP::HEIGHT },
};

static const maxon::Char* const PREVIEW_WORDS[] = { "preview", "previews", "thumb", "thumbs", "thumbnail", "thumbnails", "sphere", "cube", "flat", "render" };

// What may stand behind a map's word without changing it.
static const maxon::Char* const FILLERS[] = { "map", "maps", "texture", "tex" };

// The marks of a normal map, the longer ones first: "opengl" ends in "gl".
struct NormalMarkEntry
{
	const maxon::Char* mark;
	NORMALKIND kind;
};

static const NormalMarkEntry NORMAL_MARKS[] =
{
	{ "opengl", NORMALKIND::OPENGL },
	{ "ogl", NORMALKIND::OPENGL },			// own
	{ "gl", NORMALKIND::OPENGL },
	{ "directx", NORMALKIND::DIRECTX },
	{ "dx", NORMALKIND::DIRECTX },
};

static const maxon::Char* const MAP_NAMES[TEXTUREMAP_COUNT] =
{
	"Base Color", "Roughness", "Gloss", "Metalness", "Specular", "Normal", "Bump", "Height", "Ambient Occlusion", "Opacity", "Emission", "Transmission",
	"Subsurface", "Sheen", "Coat", "Coat Roughness", "Coat Normal", "Packed"
};

const PackedLayout& GetPackedLayout(maxon::Int index)
{
	return PACKED_LAYOUTS[maxon::ClampValue(index, maxon::Int(0), PACKED_LAYOUT_COUNT - 1)];
}

maxon::String GetChannelName(maxon::Int channel)
{
	return channel == 0 ? "red"_s : channel == 1 ? "green"_s : "blue"_s;
}

maxon::String GetTextureMapName(TEXTUREMAP map)
{
	const maxon::Int index = maxon::Int(map);
	return index >= 0 && index < TEXTUREMAP_COUNT ? maxon::String(MAP_NAMES[index]) : maxon::String();
}

maxon::Bool IsColorMap(TEXTUREMAP map)
{
	return map == TEXTUREMAP::COLOR || map == TEXTUREMAP::EMISSION || map == TEXTUREMAP::SUBSURFACE || map == TEXTUREMAP::SHEEN;
}

// ---- Looking one up --------------------------------------------------------------------------------------------------

maxon::Result<void> MapWords::AddUserWords(TEXTUREMAP map, const maxon::String& text)
{
	iferr_scope;
	maxon::String plain = text;
	plain.Replace(","_s, " "_s) iferr_return;
	plain.Replace(";"_s, " "_s) iferr_return;
	maxon::BaseArray<maxon::String> words;
	plain.Split(" "_s, true, words) iferr_return;
	for (const maxon::String& word : words)
	{
		// "Base-Farbe" as the pieces of a name are joined.
		maxon::BaseArray<NamePiece> pieces;
		SplitName(word, pieces) iferr_return;
		if (pieces.IsEmpty())
			continue;
		// (A word given for two maps counts for the first.)
		const maxon::String joined = JoinPieces(pieces, 0, pieces.GetCount());
		if (!_user.Find(joined))
		{
			_user.Insert(joined, map) iferr_return;
		}
	}
	return maxon::OK;
}

maxon::Result<void> MapWords::AddPreferences()
{
	iferr_scope;
	for (maxon::Int i = 0; i < TEXTUREMAP_COUNT; ++i)
	{
		AddUserWords(TEXTUREMAP(i), GetTextureWords(maxon::Int32(i))) iferr_return;
	}
	return maxon::OK;
}

maxon::Bool MapWords::FindUserWord(const maxon::String& text, MapWord& word) const
{
	const auto* const found = _user.Find(text);
	if (!found)
		return false;
	word = MapWord();
	word.map = found->GetValue();
	return true;
}

static maxon::Bool FindPlainWord(const maxon::String& text, MapWord& word)
{
	for (const UnusedWordEntry& entry : UNUSED_WORDS)
	{
		if (text == maxon::String(entry.word))
		{
			word = MapWord();
			word.map = TEXTUREMAP::UNUSED;
			word.reason = entry.reason;
			return true;
		}
	}
	for (maxon::Int i = 0; i < PACKED_LAYOUT_COUNT; ++i)
	{
		for (const maxon::Char* const packed : PACKED_LAYOUTS[i].words)
		{
			if (packed && text == maxon::String(packed))
			{
				word = MapWord();
				word.map = TEXTUREMAP::PACKED;
				word.layout = i;
				return true;
			}
		}
	}
	for (const WordEntry& entry : WORDS)
	{
		if (text == maxon::String(entry.word))
		{
			word = MapWord();
			word.map = entry.map;
			word.opacityInAlpha = text == "basecoloropacity"_s;
			return true;
		}
	}
	return false;
}

maxon::Bool MapWords::FindBuiltInWord(const maxon::String& text, MapWord& word)
{
	if (FindPlainWord(text, word))
		return true;
	const maxon::Int length = text.GetLength();
	for (const maxon::Char* const filler : FILLERS)
	{
		const maxon::String end(filler);
		if (length > end.GetLength() && text.EndsWith(end) && FindBuiltInWord(text.GetLeftPart(length - end.GetLength()), word))
			return true;
	}
	for (const NormalMarkEntry& entry : NORMAL_MARKS)
	{
		const maxon::String mark(entry.mark);
		const maxon::Int rest = length - mark.GetLength();
		if (rest <= 0)
			continue;
		const maxon::Bool behind = text.EndsWith(mark) && FindBuiltInWord(text.GetLeftPart(rest), word);
		if (behind || (text.StartsWith(mark) && FindBuiltInWord(text.GetPart(mark.GetLength(), rest), word)))
		{
			if ((word.map != TEXTUREMAP::NORMAL && word.map != TEXTUREMAP::COAT_NORMAL) || word.normal != NORMALKIND::UNMARKED)
				return false;
			word.normal = entry.kind;
			return true;
		}
	}
	return false;
}

maxon::Bool MapWords::FindLetter(const maxon::String& text, MapWord& word)
{
	for (const WordEntry& entry : LETTERS)
	{
		if (text == maxon::String(entry.word))
		{
			word = MapWord();
			word.map = entry.map;
			return true;
		}
	}
	return false;
}

maxon::Bool MapWords::IsPreviewWord(const maxon::String& text)
{
	for (const maxon::Char* const word : PREVIEW_WORDS)
	{
		if (text == maxon::String(word))
			return true;
	}
	return false;
}

// ---- The pieces of a name --------------------------------------------------------------------------------------------

enum class LETTER
{
	SEPARATOR,
	DIGIT,
	SMALL,
	CAPITAL,
	OTHER
} MAXON_ENUM_LIST(LETTER);

static maxon::Bool IsBetween(maxon::Utf32Char letter, maxon::UInt32 first, maxon::UInt32 last)
{
	return maxon::UInt32(letter) >= first && maxon::UInt32(letter) <= last;
}

static LETTER ClassOf(maxon::Utf32Char letter)
{
	if (IsBetween(letter, '0', '9'))
		return LETTER::DIGIT;
	if (IsBetween(letter, 'a', 'z'))
		return LETTER::SMALL;
	if (IsBetween(letter, 'A', 'Z') || (IsBetween(letter, 0xC0, 0xDE) && maxon::UInt32(letter) != 0xD7))
		return LETTER::CAPITAL;
	// The rest of the Latin letters with accents (whose case is not told apart above U+00FF), and accents that stand behind their letter.
	if ((IsBetween(letter, 0xDF, 0x24F) && maxon::UInt32(letter) != 0xF7) || IsBetween(letter, 0x300, 0x36F))
		return LETTER::SMALL;
	// Punctuation: ASCII's and Latin-1's, the general one, the Chinese and Japanese one, and its wide forms.
	if (maxon::UInt32(letter) < 0x300 || IsBetween(letter, 0x2000, 0x206F) || IsBetween(letter, 0x3000, 0x303F) || IsBetween(letter, 0xFE30, 0xFE4F) ||
		IsBetween(letter, 0xFF01, 0xFF0F) || IsBetween(letter, 0xFF1A, 0xFF20) || IsBetween(letter, 0xFF3B, 0xFF40) || IsBetween(letter, 0xFF5B, 0xFF65))
		return LETTER::SEPARATOR;
	return LETTER::OTHER;
}

static PIECE KindOf(LETTER letter)
{
	return letter == LETTER::DIGIT ? PIECE::DIGITS : letter == LETTER::OTHER ? PIECE::OTHER : PIECE::LATIN;
}

maxon::Result<void> SplitName(const maxon::String& name, maxon::BaseArray<NamePiece>& pieces)
{
	iferr_scope;
	pieces.Reset();
	const maxon::Int length = name.GetLength();
	maxon::Int start = 0;
	maxon::Int separators = 0;		// where the separators before the next piece begin
	while (start < length)
	{
		const LETTER first = ClassOf(name[start]);
		if (first == LETTER::SEPARATOR)
		{
			++start;
			continue;
		}
		maxon::Int end = start + 1;
		LETTER last = first;
		for (; end < length; ++end)
		{
			const LETTER letter = ClassOf(name[end]);
			if (letter == LETTER::SEPARATOR || KindOf(letter) != KindOf(first) || (last == LETTER::SMALL && letter == LETTER::CAPITAL))
				break;
			// "AORoughness": the last capital belongs to the word that begins.
			if (last == LETTER::CAPITAL && letter == LETTER::SMALL && end - start > 1)
			{
				--end;
				break;
			}
			last = letter;
		}
		NamePiece piece;
		piece.shown = name.GetPart(start, end - start);
		piece.text = piece.shown.ToLower();
		piece.before = name.GetPart(separators, start - separators);
		piece.kind = KindOf(first);
		pieces.Append(std::move(piece)) iferr_return;
		start = end;
		separators = end;
	}
	return maxon::OK;
}

maxon::String JoinPieces(const maxon::BaseArray<NamePiece>& pieces, maxon::Int first, maxon::Int count)
{
	maxon::String joined;
	for (maxon::Int i = first; i < first + count; ++i)
		joined += pieces[i].text;
	return joined;
}

// Brackets that lost their other half with a piece that was taken out: a closing one goes, an opening one is closed.
static maxon::Result<maxon::String> BalanceBrackets(const maxon::String& name)
{
	iferr_scope;
	static const maxon::UInt32 BRACKETS[][2] = { { '(', ')' }, { '[', ']' }, { '{', '}' }, { 0x3010, 0x3011 }, { 0xFF08, 0xFF09 } };
	maxon::String balanced = name;
	for (const auto& pair : BRACKETS)
	{
		maxon::Int open = 0;
		for (maxon::Int i = 0; i < balanced.GetLength(); ++i)
		{
			if (maxon::UInt32(balanced[i]) == pair[0])
			{
				++open;
			}
			else if (maxon::UInt32(balanced[i]) == pair[1] && --open < 0)
			{
				balanced.Erase(i, 1) iferr_return;
				--i;
				open = 0;
			}
		}
		for (; open > 0; --open)
		{
			balanced.AppendChar(maxon::Utf32Char(pair[1])) iferr_return;
		}
	}
	return balanced;
}

maxon::String ShowPieces(const maxon::BaseArray<NamePiece>& pieces)
{
	maxon::String name;
	for (maxon::Int i = 0; i < pieces.GetCount(); ++i)
		name += (i > 0 ? pieces[i].before : maxon::String()) + pieces[i].shown;
	iferr (const maxon::String balanced = BalanceBrackets(name))
		return name;
	return balanced;
}

} // namespace cyclesrender
