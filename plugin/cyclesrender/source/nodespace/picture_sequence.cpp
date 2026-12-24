// SPDX-License-Identifier: Apache-2.0
// Image sequences of the image nodes (picture_sequence.h). Reading order: the files, the settings, the button.

#include "c4d.h"
#include "c4d_file.h"
#include "maxon/commandbase.h"
#include "maxon/datadescription_nodes.h"
#include "maxon/nodesgraph.h"
#include "maxon/spinlock.h"

#include "../scene/proxy_export.h"
#include "../sdk_compat.h"
#include "../session/bridge_client.h"
#include "../session/json.h"
#include "../session/json_writer.h"
#include "path_commands.h"
#include "picture_sequence.h"

namespace cyclesrender
{

// More digits than this are a date or a serial number, not a frame (and nine always fit an Int32).
static const maxon::Int FRAME_DIGITS = 8;
// Gaps named in full; the rest is only counted.
static const maxon::Int NAMED_GAPS = 8;

static maxon::Bool IsDigit(maxon::Utf32Char letter)
{
	return letter >= '0' && letter <= '9';
}

static maxon::Bool IsLetter(maxon::Utf32Char letter)
{
	return letter >= 'a' && letter <= 'z';
}

// The parts of a name in small letters: what is before its number, and the number's digits.
struct NameParts
{
	maxon::String before;
	maxon::Int digits = 0;
	maxon::Int32 number = 0;
	maxon::Bool padded = false;				// begins with a zero that is not all of it
};

static maxon::Bool SplitName(const maxon::String& name, const maxon::String& ending, NameParts& parts)
{
	if (!name.EndsWith(ending))
		return false;
	const maxon::Int end = name.GetLength() - ending.GetLength();
	maxon::Int start = end;
	while (start > 0 && IsDigit(name[start - 1]))
		--start;
	parts.digits = end - start;
	if (parts.digits < 1 || parts.digits > FRAME_DIGITS)
		return false;
	parts.before = name.GetLeftPart(start);
	parts.number = 0;
	for (maxon::Int i = start; i < end; ++i)
		parts.number = parts.number * 10 + maxon::Int32(name[i] - '0');
	parts.padded = parts.digits > 1 && name[start] == '0';
	return true;
}

// "wood_v2", "v002": the number of a version. ("curv2" is not one: a letter before the v.)
static maxon::Bool IsVersion(const maxon::String& before)
{
	const maxon::Int length = before.GetLength();
	return length > 0 && before[length - 1] == 'v' && (length == 1 || !IsLetter(before[length - 2]));
}

maxon::Result<PictureSequence> FindPictureSequence(const maxon::Url& file)
{
	iferr_scope;
	PictureSequence sequence;
	const cinema::Filename path = cinema::MaxonConvert(file);
	const cinema::Filename folder = path.GetDirectory();
	const maxon::String name = path.GetFile().GetString().ToLower();
	maxon::Int dot = name.GetLength() - 1;
	while (dot > 0 && name[dot] != '.')
		--dot;
	if (dot <= 0 || !folder.IsPopulated())
		return sequence;
	const maxon::String ending = name.GetPart(dot, name.GetLength() - dot);
	NameParts own;
	if (!SplitName(name, ending, own) || IsVersion(own.before))
		return sequence;

	// The files that differ in the number alone, whatever its width.
	maxon::BaseArray<NameParts> others;
	cinema::AutoAlloc<cinema::BrowseFiles> browse;
	if (!browse)
		return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
	browse->Init(folder, 0);
	// The width numbers are padded to: the file's own when it shows, else that of the padded files beside it, else none.
	maxon::Int width = own.padded ? own.digits : 1;
	while (browse->GetNext())
	{
		if (browse->IsDir())
			continue;
		NameParts other;
		if (!SplitName(browse->GetFilename().GetString().ToLower(), ending, other) || other.before != own.before)
			continue;
		if (!own.padded && other.padded && other.digits <= own.digits)
			width = maxon::Max(width, other.digits);
		others.Append(std::move(other)) iferr_return;
	}
	maxon::BaseArray<maxon::Int32> numbers;
	for (const NameParts& other : others)
	{
		if (other.digits != width && (other.digits < width || other.padded))
			continue;
		// A folder is mostly listed in the names' order: the place is looked for from the end.
		maxon::Int at = numbers.GetCount();
		while (at > 0 && numbers[at - 1] > other.number)
			--at;
		numbers.Insert(at, other.number) iferr_return;
	}
	const maxon::Int count = numbers.GetCount();
	if (count < (width == 1 && own.digits == 1 ? 3 : 2))
		return sequence;
	const maxon::Int32 first = numbers[0];
	const maxon::Int32 last = numbers[count - 1];
	if (count * 2 < maxon::Int(last) - first + 1)
		return sequence;

	sequence.found = true;
	sequence.first = first;
	sequence.last = last;
	sequence.files = count;
	sequence.key = FormatString("@/@ @ @", folder.GetString().ToLower(), own.before, width, ending);
	maxon::Int gaps = 0;
	for (maxon::Int i = 1; i < count; ++i)
	{
		const maxon::Int32 from = numbers[i - 1] + 1;
		const maxon::Int32 to = numbers[i] - 1;
		if (from > to || ++gaps > NAMED_GAPS)
			continue;
		if (sequence.missing.IsPopulated())
			sequence.missing += ", "_s;
		sequence.missing += from == to ? FormatString("@", from) : FormatString("@-@", from, to);
	}
	if (gaps > NAMED_GAPS)
		sequence.missing += FormatString(" and @ gaps more", gaps - NAMED_GAPS);
	return sequence;
}

maxon::String DescribeSequence(const PictureSequence& found)
{
	const maxon::String range = FormatString("@ files, frames @ to @", found.files, found.first, found.last);
	return found.missing.IsPopulated() ? range + ", without "_s + found.missing : range;
}

// ---- UDIM tiles ------------------------------------------------------------------------------------------------------

static const maxon::Int32 FIRST_TILE = 1001;
static const maxon::Int32 LAST_TILE = 2000;
static const maxon::Char* const UDIM_TOKEN = "<UDIM>";
static const maxon::Char* const UVTILE_TOKEN = "<UVTILE>";

static maxon::Bool IsTileSign(maxon::Utf32Char letter)
{
	return letter == '.' || letter == '_' || letter == '-';
}

// The number that begins at @p at: its digits are counted into @p length, at most @p most of them. NOTOK: none.
static maxon::Int32 NumberAt(const maxon::String& name, maxon::Int at, maxon::Int most, maxon::Int& length)
{
	length = 0;
	maxon::Int32 number = 0;
	while (at + length < name.GetLength() && length < most && IsDigit(name[at + length]))
	{
		number = number * 10 + maxon::Int32(name[at + length] - '0');
		++length;
	}
	return length ? number : NOTOK;
}

// The tile of a pair "u<n>_v<n>" that begins at @p at.
static maxon::Int32 PairAt(const maxon::String& name, maxon::Int at, maxon::Int& length)
{
	maxon::Int digits = 0;
	if (at >= name.GetLength() || name[at] != 'u')
		return NOTOK;
	const maxon::Int32 u = NumberAt(name, at + 1, 4, digits);
	const maxon::Int second = at + 1 + digits;
	if (u == NOTOK || second + 1 >= name.GetLength() || name[second] != '_' || name[second + 1] != 'v')
		return NOTOK;
	const maxon::Int32 v = NumberAt(name, second + 2, 4, digits);
	length = second + 2 + digits - at;
	return v == NOTOK ? NOTOK : FIRST_TILE + (u - 1) + (v - 1) * 10;
}

// Where the tile's number is in @p name, by Blender's two patterns.
static maxon::Bool FindTileNumber(const maxon::String& name, maxon::Int& at, maxon::Int& length, maxon::Bool& pair)
{
	pair = false;
	for (at = name.GetLength() - 5; at > 0; --at)
	{
		if (IsTileSign(name[at - 1]) && (name[at] == '1' || name[at] == '2') && NumberAt(name, at, 4, length) != NOTOK && length == 4 && IsTileSign(name[at + 4]))
			return true;
	}
	pair = true;
	for (at = name.GetLength() - 1; at >= 0; --at)
	{
		maxon::Int digits = 0;
		if (PairAt(name, at, length) != NOTOK && at + length < name.GetLength() && NumberAt(name, at + 1, 4, digits) != NOTOK && digits <= 2)
			return true;
	}
	return false;
}

maxon::Result<ImageTiles> FindImageTiles(const cinema::Filename& file)
{
	iferr_scope;
	ImageTiles tiles;
	const maxon::String name = file.GetFile().GetString();
	const cinema::Filename folder = file.GetDirectory();
	maxon::Int at = 0;
	maxon::Int length = 0;
	maxon::Bool pair = false;
	if (!folder.IsPopulated() || !FindTileNumber(name, at, length, pair))
		return tiles;
	tiles.named = true;
	const maxon::String before = name.GetLeftPart(at);
	const maxon::String after = name.GetPart(at + length, name.GetLength() - at - length);
	tiles.key = FormatString("@/@<tile>@", folder.GetString(), before, after);
	cinema::AutoAlloc<cinema::BrowseFiles> browse;
	if (!browse)
		return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
	browse->Init(folder, 0);
	maxon::BaseArray<maxon::Int32> numbers;
	while (browse->GetNext())
	{
		const maxon::String other = browse->GetFilename().GetString();
		if (browse->IsDir() || !other.StartsWith(before))
			continue;
		maxon::Int digits = 0;
		const maxon::Int32 number = pair ? PairAt(other, at, digits) : NumberAt(other, at, FRAME_DIGITS, digits);
		if (number == NOTOK)
			continue;
		if (number < FIRST_TILE || number > LAST_TILE)
		{
			tiles.outside = other;
			continue;
		}
		if (other.GetPart(at + digits, other.GetLength() - at - digits) != after)
			continue;
		maxon::Int place = numbers.GetCount();
		while (place > 0 && numbers[place - 1] > number)
			--place;
		numbers.Insert(place, number) iferr_return;
		tiles.files.Insert(place, folder + browse->GetFilename()) iferr_return;
	}
	return tiles;
}

maxon::String FillTileToken(const maxon::String& name, const cinema::BaseDocument* doc)
{
	const maxon::Bool pair = name.Find(maxon::String(UVTILE_TOKEN), nullptr);
	if (!pair && !name.Find(maxon::String(UDIM_TOKEN), nullptr))
		return name;
	// The first ten rows of tiles.
	for (maxon::Int32 tile = 0; tile < 100; ++tile)
	{
		maxon::String filled = name;
		iferr (filled.Replace(maxon::String(pair ? UVTILE_TOKEN : UDIM_TOKEN), pair ? FormatString("u@_v@", tile % 10 + 1, tile / 10 + 1) : FormatString("@", FIRST_TILE + tile)))
			return name;
		cinema::Filename found;
		if (cinema::GenerateTexturePath(doc ? doc->GetDocumentPath() : cinema::Filename(), cinema::Filename(filled), cinema::Filename(), &found) && found.IsPopulated())
			return found.GetString();
	}
	return name;
}

// ---- Movies ----------------------------------------------------------------------------------------------------------

maxon::Bool IsMovieFile(const maxon::String& name)
{
	// Blender's own list (bpy.path.extensions_movie, 5.3.1).
	static const maxon::Char* const ENDINGS[] = { ".avi", ".avs", ".divx", ".dv", ".flc", ".flv", ".gif", ".m2t", ".m2ts", ".m2v", ".m4v", ".mkv", ".mov", ".movie", ".mp4", ".mpeg", ".mpg", ".mpg2", ".mts", ".mv", ".mxf", ".ogg", ".ogv", ".r3d", ".ts", ".vob", ".webm", ".wmv", ".xvid" };
	const maxon::String small = name.ToLower();
	for (const maxon::Char* const ending : ENDINGS)
	{
		if (small.EndsWith(maxon::String(ending)))
			return true;
	}
	return false;
}

// How long a movie's length is waited for once Blender runs: it reads through some files to count.
static const maxon::Int32 MOVIE_PATIENCE = 60000;

maxon::Result<maxon::Int32> GetMovieLength(const cinema::Filename& path)
{
	iferr_scope;
	// (By name and date. Main thread only.)
	static maxon::HashMap<maxon::String, maxon::Int32> known;
	const maxon::String key = FormatString("@|@", path.GetString(), ProxyFileStamp(path));
	if (const maxon::Int32* const length = known.FindValue(key))
		return *length;

	// A Blender of its own for the question, as for an OSL script.
	cinema::StatusSetText("Cycles Render: Blender counts the frames of the movie..."_s);
	BridgeClient client;
	client.Open(BRIDGEMODE::FINAL) iferr_return;
	JsonWriter request;
	request.BeginObject();
	request.String("op", "movie_info"_s);
	request.String("path", path.GetString());
	const maxon::Result<BridgeMessage> answer = client.Request(request, BlobViews(), nullptr, false, MOVIE_PATIENCE);
	client.Shutdown() iferr_ignore("Blender is ended with the client either way.");
	if (answer == maxon::FAILED)
		return answer.GetError();
	const maxon::Int32 length = maxon::Int32(GetJsonInt(answer.GetValue().header, "frames"_s, 0));
	if (length < 1)
		return maxon::IllegalArgumentError(MAXON_SOURCE_LOCATION, FormatString("Blender finds no pictures in the movie \"@\".", path.GetFileString()));
	known.Insert(key, length) iferr_return;
	return length;
}

// ---- What a file is --------------------------------------------------------------------------------------------------

maxon::Result<DetectedImage> DetectFrames(const cinema::Filename& file, IMAGESOURCE source)
{
	iferr_scope;
	DetectedImage found;
	found.source = source;
	if (source == IMAGESOURCE::MOVIE)
	{
		if (!IsMovieFile(file.GetString()))
			return maxon::IllegalArgumentError(MAXON_SOURCE_LOCATION, FormatString("\"@\" is no movie.", file.GetFileString()));
		found.frames = GetMovieLength(file) iferr_return;
		found.text = FormatString("a movie of @ frames", found.frames);
		return found;
	}
	found.sequence = FindPictureSequence(cinema::MaxonConvert(file, cinema::MAXONCONVERTMODE::NONE)) iferr_return;
	if (!found.sequence.found)
		return maxon::IllegalArgumentError(MAXON_SOURCE_LOCATION, FormatString("\"@\" is not one of a numbered sequence, by the files beside it.", file.GetFileString()));
	found.key = found.sequence.key;
	found.text = "one of a sequence: "_s + DescribeSequence(found.sequence);
	return found;
}

maxon::Result<DetectedImage> DetectImage(const maxon::Url& url)
{
	iferr_scope;
	const cinema::Filename file = cinema::MaxonConvert(url);
	DetectedImage found;
	if (IsMovieFile(file.GetString()))
	{
		// Its length would cost the start of a Blender: that is the button's.
		found.source = IMAGESOURCE::MOVIE;
		found.text = "a movie and plays to its end; for its length, which only Cyclic needs, press \"Detect Frames\""_s;
		return found;
	}
	const ImageTiles tiles = FindImageTiles(file) iferr_return;
	if (tiles.IsSet())
	{
		found.source = IMAGESOURCE::TILED;
		found.key = tiles.key;
		found.text = tiles.files.GetCount() > 1 ? FormatString("one of @ UDIM tiles", tiles.files.GetCount()) : "a UDIM tile"_s;
		return found;
	}
	found.sequence = FindPictureSequence(url) iferr_return;
	if (found.sequence.found)
	{
		found.source = IMAGESOURCE::SEQUENCE;
		found.key = found.sequence.key;
		found.text = "one of a sequence: "_s + DescribeSequence(found.sequence);
	}
	return found;
}

// ---- The settings ----------------------------------------------------------------------------------------------------

static const maxon::Char* const FILE_PORT = "prop.image_file";
static const maxon::Char* const SOURCE_PORT = "prop.image_source";
static const maxon::Char* const FRAMES_PORT = "prop.image_sequence_frames";
static const maxon::Char* const START_PORT = "prop.image_sequence_start";
static const maxon::Char* const OFFSET_PORT = "prop.image_sequence_offset";
static const maxon::Char* const CYCLIC_PORT = "prop.image_sequence_cyclic";
static const maxon::Char* const REFRESH_PORT = "prop.image_sequence_refresh";
// The first and the last number of a sequence as Cinema 4D's Node Editor stores them when a file is dropped on it.
static const maxon::Char* const DROPPED_PORTS[] = { "prop.image_frame_start", "prop.image_frame_end" };

maxon::Int32 ImageSequence::GetNumber(maxon::Int32 frame) const
{
	// Blender's BKE_image_user_frame_get, measured in both engines of 5.3.1 (docs/reference/blender.md, "Image sequences").
	const maxon::Int64 count = maxon::Max(frames, maxon::Int32(1));
	maxon::Int64 at = maxon::Int64(frame) - start + 1;
	if (cyclic)
	{
		at = ((at - 1) % count + count) % count + 1;
	}
	return maxon::Int32(maxon::ClampValue(at, maxon::Int64(0), count) + offset);
}

template <typename T> static maxon::Result<T> ReadSetting(const maxon::GraphNode& inputs, const maxon::Char* name, const T& fallback)
{
	iferr_scope;
	const maxon::GraphNode port = inputs.FindChild(maxon::Id(name)) iferr_return;
	if (!port.IsValid())
		return fallback;
	return port.GetEffectivePortValue<T>().GetValueOr(fallback);
}

// (Only what changes is written: a value written is a value the node keeps.)
template <typename T> static maxon::Result<void> WriteSetting(const maxon::GraphNode& inputs, const maxon::Char* name, const T& value, const T& standard)
{
	iferr_scope;
	const maxon::GraphNode port = inputs.FindChild(maxon::Id(name)) iferr_return;
	if (!port.IsValid())
		return maxon::OK;
	const T now = port.GetEffectivePortValue<T>().GetValueOr(standard) iferr_return;
	if (now != value)
	{
		port.SetPortValue(value) iferr_return;
	}
	return maxon::OK;
}

maxon::Result<ImageSequence> GetImageSequence(const maxon::GraphNode& node)
{
	iferr_scope;
	ImageSequence sequence;
	const maxon::GraphNode inputs = node.GetInputs() iferr_return;
	const maxon::Id source = ReadSetting(inputs, SOURCE_PORT, maxon::Id("FILE")) iferr_return;
	sequence.source = source == maxon::Id("SEQUENCE") ? IMAGESOURCE::SEQUENCE : source == maxon::Id("MOVIE") ? IMAGESOURCE::MOVIE : source == maxon::Id("TILED") ? IMAGESOURCE::TILED : IMAGESOURCE::FILE;
	const maxon::Int frames = ReadSetting(inputs, FRAMES_PORT, maxon::Int(sequence.frames)) iferr_return;
	const maxon::Int start = ReadSetting(inputs, START_PORT, maxon::Int(sequence.start)) iferr_return;
	const maxon::Int offset = ReadSetting(inputs, OFFSET_PORT, maxon::Int(sequence.offset)) iferr_return;
	// Blender's limits.
	static const maxon::Int LAST_FRAME = 1048574;
	sequence.frames = maxon::Int32(maxon::ClampValue(frames, maxon::Int(1), LAST_FRAME));
	sequence.start = maxon::Int32(maxon::ClampValue(start, -LAST_FRAME, LAST_FRAME));
	sequence.offset = maxon::Int32(maxon::ClampValue(offset, maxon::Int(-1000000000), maxon::Int(1000000000)));
	sequence.cyclic = ReadSetting(inputs, CYCLIC_PORT, false) iferr_return;
	sequence.refresh = ReadSetting(inputs, REFRESH_PORT, false) iferr_return;
	return sequence;
}

ImageSequence MakeImageSequence(const DetectedImage& found, const cinema::BaseDocument* doc)
{
	ImageSequence wanted;
	wanted.source = found.source;
	if (wanted.Plays())
	{
		wanted.start = doc ? doc->GetMinTime().GetFrame(doc->GetFps()) : 0;
		wanted.refresh = true;
	}
	if (found.source == IMAGESOURCE::SEQUENCE)
	{
		wanted.frames = found.sequence.last - found.sequence.first + 1;
		wanted.offset = found.sequence.first - 1;
	}
	else if (found.source == IMAGESOURCE::MOVIE)
	{
		wanted.frames = found.frames > 0 ? found.frames : WHOLE_MOVIE_FRAMES;
	}
	return wanted;
}

maxon::Bool ImageSequence::IsUntouched() const
{
	const ImageSequence standard;
	return frames == standard.frames && start == standard.start && offset == standard.offset && refresh == standard.refresh;
}

maxon::Bool FollowMovie(const maxon::String& file, maxon::Bool newFile, const cinema::BaseDocument* doc, ImageSequence& sequence)
{
	const ImageSequence standard;
	const maxon::Bool movie = IsMovieFile(file);
	if (movie && ((newFile && sequence.source != IMAGESOURCE::MOVIE) || (!newFile && sequence.source == IMAGESOURCE::MOVIE && sequence.IsUntouched())))
	{
		DetectedImage found;
		found.source = IMAGESOURCE::MOVIE;
		const maxon::Bool cyclic = sequence.cyclic;
		sequence = MakeImageSequence(found, doc);
		sequence.cyclic = cyclic;
		return true;
	}
	if (!newFile || sequence.source != IMAGESOURCE::MOVIE)
		return false;
	if (movie)
		sequence.frames = WHOLE_MOVIE_FRAMES;
	else
		sequence = standard;
	return true;
}

maxon::Result<void> SetImageSequence(const maxon::GraphNode& node, const ImageSequence& wanted)
{
	iferr_scope;
	const ImageSequence standard;
	static const maxon::Char* const SOURCES[] = { "FILE", "SEQUENCE", "MOVIE", "TILED" };
	const maxon::GraphNode inputs = node.GetInputs() iferr_return;
	WriteSetting(inputs, SOURCE_PORT, maxon::Id(SOURCES[maxon::Int(wanted.source)]), maxon::Id("FILE")) iferr_return;
	WriteSetting(inputs, FRAMES_PORT, maxon::Int(wanted.frames), maxon::Int(standard.frames)) iferr_return;
	WriteSetting(inputs, START_PORT, maxon::Int(wanted.start), maxon::Int(standard.start)) iferr_return;
	WriteSetting(inputs, OFFSET_PORT, maxon::Int(wanted.offset), maxon::Int(standard.offset)) iferr_return;
	WriteSetting(inputs, REFRESH_PORT, wanted.refresh, standard.refresh) iferr_return;
	if (!wanted.Plays())
	{
		WriteSetting(inputs, CYCLIC_PORT, wanted.cyclic, standard.cyclic) iferr_return;
	}
	for (const maxon::Char* const dropped : DROPPED_PORTS)
	{
		WriteSetting(inputs, dropped, maxon::Int(0), maxon::Int(0)) iferr_return;
	}
	return maxon::OK;
}

// ---- The button ------------------------------------------------------------------------------------------------------

maxon::Result<maxon::Url> FindImageFile(const maxon::GraphNode& node, const cinema::BaseDocument* doc)
{
	iferr_scope;
	const maxon::GraphNode inputs = node.GetInputs() iferr_return;
	const maxon::Url named = ReadSetting(inputs, FILE_PORT, maxon::Url()) iferr_return;
	if (!named.IsPopulated())
		return maxon::IllegalArgumentError(MAXON_SOURCE_LOCATION, "the node names no file."_s);
	// A name with Blender's token for the tile's number stands for the tiles there are.
	const maxon::String name = named.GetScheme() == maxon::URLSCHEME_RELATIVE ? named.GetPath() : cinema::MaxonConvert(named).GetString();
	const maxon::String filled = FillTileToken(name, doc);
	if (filled != name)
		return cinema::MaxonConvert(cinema::Filename(filled), cinema::MAXONCONVERTMODE::NONE);
	maxon::Url file = named;
	if (named.GetScheme() == maxon::URLSCHEME_RELATIVE)
	{
		const cinema::Filename folder = doc ? doc->GetDocumentPath() : cinema::Filename();
		if (!folder.IsPopulated())
			return maxon::IllegalArgumentError(MAXON_SOURCE_LOCATION, "the path is relative, but the document has never been saved."_s);
		file = MakeUrlAbsolute(named, cinema::MaxonConvert(folder, cinema::MAXONCONVERTMODE::NONE)) iferr_return;
	}
	else if (named.GetScheme() == maxon::URLSCHEME_FILESYSTEM)
	{
		// (As a bitmap is found: a file that moved with its document.)
		cinema::Filename found;
		if (doc && cinema::GenerateTexturePath(doc->GetDocumentPath(), cinema::MaxonConvert(named), cinema::Filename(), &found) && found.IsPopulated())
			file = cinema::MaxonConvert(found, cinema::MAXONCONVERTMODE::NONE);
	}
	return file;
}

maxon::Result<maxon::String> DetectImageFrames(const maxon::GraphModelRef& graph, const maxon::GraphNode& node, const cinema::BaseDocument* doc)
{
	iferr_scope;
	const maxon::Url file = FindImageFile(node, doc) iferr_return;
	const ImageSequence now = GetImageSequence(node) iferr_return;
	const DetectedImage found = DetectFrames(cinema::MaxonConvert(file), now.source == IMAGESOURCE::MOVIE ? IMAGESOURCE::MOVIE : IMAGESOURCE::SEQUENCE) iferr_return;
	maxon::GraphTransaction transaction = graph.BeginTransaction() iferr_return;
	SetImageSequence(node, MakeImageSequence(found, doc)) iferr_return;
	transaction.Commit() iferr_return;
	return FormatString("\"@\" is @.", file.GetName(), found.text);
}

class DetectFramesCommand : public maxon::Component<DetectFramesCommand, maxon::CommandClassInterface>
{
	MAXON_COMPONENT();

public:
	// Always to be pressed: what cannot be done is said when it is.
	MAXON_METHOD maxon::Result<maxon::COMMANDSTATE> GetState(maxon::CommandDataRef& data) const { return maxon::COMMANDSTATE::ENABLED; }

	MAXON_METHOD maxon::Result<maxon::COMMANDRESULT> Execute(maxon::CommandDataRef& data) const
	{
		iferr_scope;
		const maxon::GraphModelRef graph = data.Get(maxon::ARGUMENTS::NODECORE::GRAPHMODEL, maxon::GraphModelRef());
		maxon::BaseArray<maxon::GraphNode> nodes;
		GetCommandNodes(data, nodes) iferr_return;
		maxon::COMMANDRESULT result = maxon::COMMANDRESULT::SKIP;
		for (const maxon::GraphNode& node : nodes)
		{
			maxon::String said;
			iferr (const maxon::String found = DetectImageFrames(graph, node, cinema::GetActiveDocument()))
			{
				said = "Cycles Render: Detect Frames: "_s + err.GetMessage();
			}
			else
			{
				said = "Cycles Render: Detect Frames: "_s + found;
				result = maxon::COMMANDRESULT::OK;
			}
			ApplicationOutput("@", said);
			cinema::StatusSetText(said);
		}
		if (nodes.IsEmpty())
			ApplicationOutput("Cycles Render: \"Detect Frames\" changed nothing: Cinema 4D did not say which node the button belongs to.");
		if (result == maxon::COMMANDRESULT::OK)
			cinema::EventAdd();
		return result;
	}
};

MAXON_COMPONENT_OBJECT_REGISTER(DetectFramesCommand, maxon::CommandClasses, CYCLES_COMMAND_DETECT_FRAMES);

} // namespace cyclesrender
