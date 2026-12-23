// SPDX-License-Identifier: Apache-2.0
// Image sequences of the image nodes (picture_sequence.h). Reading order: the files, the settings, the button.

#include "c4d.h"
#include "c4d_file.h"
#include "maxon/commandbase.h"
#include "maxon/datadescription_nodes.h"
#include "maxon/nodesgraph.h"

#include "../sdk_compat.h"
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
	sequence.on = source == maxon::Id("SEQUENCE");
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

maxon::Result<void> SetImageSequence(const maxon::GraphNode& node, const PictureSequence& found, const cinema::BaseDocument* doc)
{
	iferr_scope;
	const ImageSequence standard;
	ImageSequence wanted;
	wanted.on = found.found;
	if (found.found)
	{
		wanted.frames = found.last - found.first + 1;
		wanted.start = doc ? doc->GetMinTime().GetFrame(doc->GetFps()) : 0;
		wanted.offset = found.first - 1;
		wanted.refresh = true;
	}
	const maxon::GraphNode inputs = node.GetInputs() iferr_return;
	WriteSetting(inputs, SOURCE_PORT, maxon::Id(wanted.on ? "SEQUENCE" : "FILE"), maxon::Id("FILE")) iferr_return;
	WriteSetting(inputs, FRAMES_PORT, maxon::Int(wanted.frames), maxon::Int(standard.frames)) iferr_return;
	WriteSetting(inputs, START_PORT, maxon::Int(wanted.start), maxon::Int(standard.start)) iferr_return;
	WriteSetting(inputs, OFFSET_PORT, maxon::Int(wanted.offset), maxon::Int(standard.offset)) iferr_return;
	WriteSetting(inputs, REFRESH_PORT, wanted.refresh, standard.refresh) iferr_return;
	if (!found.found)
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
	const PictureSequence sequence = FindPictureSequence(file) iferr_return;
	if (!sequence.found)
		return maxon::IllegalArgumentError(MAXON_SOURCE_LOCATION, FormatString("\"@\" is not one of a numbered sequence, by the files beside it.", file.GetName()));
	maxon::GraphTransaction transaction = graph.BeginTransaction() iferr_return;
	SetImageSequence(node, sequence, doc) iferr_return;
	transaction.Commit() iferr_return;
	return FormatString("\"@\": @.", file.GetName(), DescribeSequence(sequence));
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
