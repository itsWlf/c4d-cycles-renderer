// SPDX-License-Identifier: Apache-2.0
// What a Cycles Splat object shows, and the `splats` item's matrix and fields (splat_export.h).

#include "c4d.h"

#include "ocyclessplat.h"

#include "parameters.h"
#include "splat_export.h"

namespace cyclesrender
{

maxon::Bool IsSplatSwitchedOn(const cinema::BaseObject* splat)
{
	return splat && splat->GetDeformMode();
}

cinema::Matrix GetSplatTurn(maxon::Int32 conversion)
{
	cinema::Matrix turn;
	if (conversion == CYCLESSPLAT_CONVERSION_ROTATE_X_180)
	{
		turn.sqmat.v2 = cinema::Vector(0.0, -1.0, 0.0);
		turn.sqmat.v3 = cinema::Vector(0.0, 0.0, -1.0);
	}
	else if (conversion == CYCLESSPLAT_CONVERSION_ROTATE_Z_180)
	{
		turn.sqmat.v1 = cinema::Vector(-1.0, 0.0, 0.0);
		turn.sqmat.v2 = cinema::Vector(0.0, -1.0, 0.0);
	}
	return turn;
}

maxon::Float64 GetSplatUnit(const cinema::BaseDocument* doc)
{
	return 1.0 / maxon::Max(Coords::FromDocument(doc).GetScale(), 1e-12);
}

maxon::Bool FindSplatFile(const cinema::BaseObject* splat, const cinema::BaseDocument* doc, cinema::Filename& named, cinema::Filename& found)
{
	named = splat->GetDataInstanceRef().GetFilename(CYCLESSPLAT_FILE);
	if (!named.IsPopulated())
		return false;
	const cinema::Filename folder = doc ? doc->GetDocumentPath() : cinema::Filename();
	return cinema::GenerateTexturePath(folder, named, cinema::Filename(), &found) && found.IsPopulated();
}

// --- a numbered file sequence ------------------------------------------------------------------------------

// The longest run of digits taken for a number: nine digits fit an Int32.
static const maxon::Int SPLAT_NUMBER_DIGITS = 9;

static maxon::Bool IsDigit(maxon::Utf32Char c)
{
	return c >= '0' && c <= '9';
}

maxon::Bool SplitSplatSequenceName(const cinema::Filename& name, maxon::String& before, maxon::String& after, maxon::Int& width, maxon::Int32& number)
{
	const maxon::String path = name.GetString();
	const maxon::Int length = path.GetLength();
	maxon::Int nameStart = 0;
	for (maxon::Int i = 0; i < length; ++i)
	{
		if (path[i] == '/' || path[i] == '\\')
			nameStart = i + 1;
	}
	maxon::Int extension = length;
	for (maxon::Int i = length - 1; i >= nameStart; --i)
	{
		if (path[i] == '.')
		{
			extension = i;
			break;
		}
	}
	maxon::Int digitsEnd = extension;
	while (digitsEnd > nameStart && !IsDigit(path[digitsEnd - 1]))
		--digitsEnd;
	maxon::Int digitsStart = digitsEnd;
	while (digitsStart > nameStart && IsDigit(path[digitsStart - 1]))
		--digitsStart;
	width = digitsEnd - digitsStart;
	if (width == 0 || width > SPLAT_NUMBER_DIGITS)
		return false;
	number = 0;
	for (maxon::Int i = digitsStart; i < digitsEnd; ++i)
		number = number * 10 + maxon::Int32(path[i] - '0');
	before = path.GetPart(0, digitsStart);
	after = path.GetPart(digitsEnd, length - digitsEnd);
	return true;
}

// The name of the file of @p number: as wide as the named file's number, or wider when it needs more digits.
static cinema::Filename SequenceFileName(const maxon::String& before, const maxon::String& after, maxon::Int width, maxon::Int32 number)
{
	maxon::String digits = maxon::String::IntToString(maxon::Abs(maxon::Int64(number)));
	while (digits.GetLength() < width)
		digits = "0"_s + digits;
	if (number < 0)
		digits = "-"_s + digits;
	return cinema::Filename(before + digits + after);
}

cinema::Filename GetSplatSequenceFile(const cinema::Filename& named, maxon::Int32 number)
{
	maxon::String before;
	maxon::String after;
	maxon::Int width = 0;
	maxon::Int32 own = 0;
	return SplitSplatSequenceName(named, before, after, width, own) ? SequenceFileName(before, after, width, number) : cinema::Filename();
}

maxon::Bool GetSplatSequenceNumber(const SplatSequence& sequence, maxon::Int32 frame, maxon::Int32& number)
{
	const maxon::Int64 low = maxon::Min(sequence.first, sequence.last);
	const maxon::Int64 high = maxon::Max(sequence.first, sequence.last);
	maxon::Int64 wanted = maxon::Int64(frame) + maxon::Int64(sequence.offset);
	if (wanted < low || wanted > high)
	{
		const maxon::Int64 steps = high - low;
		if (sequence.outside == CYCLESSPLAT_SEQUENCE_OUTSIDE_NOTHING)
			return false;
		if (sequence.outside == CYCLESSPLAT_SEQUENCE_OUTSIDE_LOOP)
		{
			wanted = low + ((wanted - low) % (steps + 1) + (steps + 1)) % (steps + 1);
		}
		else if (sequence.outside == CYCLESSPLAT_SEQUENCE_OUTSIDE_PINGPONG)
		{
			// Forwards, then backwards, each end shown twice (1 2 3 3 2 1 1 2 3), and before the first file mirrored at it
			// (3 2 | 1 2 3): OctaneRender's rule for its Gaussian Splat object, measured (docs/reference/c4d-sdk.md).
			const maxon::Int64 away = maxon::Abs(wanted - low);
			const maxon::Int64 at = away % (steps + 1);
			wanted = (away / (steps + 1)) % 2 == 1 ? high - at : low + at;
		}
		else
		{
			wanted = maxon::ClampValue(wanted, low, high);
		}
	}
	number = maxon::Int32(wanted);
	return true;
}

SplatSequence ReadSplatSequence(const cinema::BaseObject* splat)
{
	SplatSequence sequence;
	if (!splat)
		return sequence;
	const cinema::BaseContainer& data = splat->GetDataInstanceRef();
	sequence.on = data.GetBool(CYCLESSPLAT_SEQUENCE, false);
	sequence.first = data.GetInt32(CYCLESSPLAT_SEQUENCE_FIRST, 0);
	sequence.last = data.GetInt32(CYCLESSPLAT_SEQUENCE_LAST, 0);
	sequence.offset = GetIntParameter(splat, CYCLESSPLAT_SEQUENCE_OFFSET, 0);
	sequence.outside = data.GetInt32(CYCLESSPLAT_SEQUENCE_OUTSIDE, CYCLESSPLAT_SEQUENCE_OUTSIDE_HOLD);
	sequence.holdMissing = sequence.outside != CYCLESSPLAT_SEQUENCE_OUTSIDE_NOTHING;
	return sequence;
}

// A file as a bitmap is found: as named, next to the document, in its "tex" folder, in the search paths.
static maxon::Bool LocateSplatFile(const cinema::Filename& named, const cinema::BaseDocument* doc, cinema::Filename& found)
{
	found = cinema::Filename();
	if (!named.IsPopulated())
		return false;
	const cinema::Filename folder = doc ? doc->GetDocumentPath() : cinema::Filename();
	return cinema::GenerateTexturePath(folder, named, cinema::Filename(), &found) && found.IsPopulated();
}

// Adds the numbers of the files in @p folder whose names are @p before, a number and @p after (both in small letters;
// a number as wide as @p width, or wider without a leading zero), keeping @p numbers in rising order without repeats.
static maxon::Result<void> ListFolderNumbers(const cinema::Filename& folder, const maxon::String& before, const maxon::String& after, maxon::Int width,
	maxon::BaseArray<maxon::Int32>& numbers)
{
	iferr_scope;
	cinema::AutoAlloc<cinema::BrowseFiles> browse;
	if (!browse)
		return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
	browse->Init(folder, 0);
	while (browse->GetNext())
	{
		if (browse->IsDir())
			continue;
		const maxon::String name = browse->GetFilename().GetString().ToLower();
		const maxon::Int digits = name.GetLength() - before.GetLength() - after.GetLength();
		if (digits < width || digits > SPLAT_NUMBER_DIGITS || !name.StartsWith(before) || !name.EndsWith(after))
			continue;
		const maxon::Int start = before.GetLength();
		if (digits > width && name[start] == '0')
			continue;
		maxon::Int32 number = 0;
		maxon::Bool whole = true;
		for (maxon::Int i = start; i < start + digits && whole; ++i)
		{
			whole = IsDigit(name[i]);
			number = number * 10 + maxon::Int32(name[i] - '0');
		}
		if (!whole)
			continue;
		// A folder is mostly listed in the names' order: the place is looked for from the end.
		maxon::Int at = numbers.GetCount();
		while (at > 0 && numbers[at - 1] > number)
			--at;
		if (at > 0 && numbers[at - 1] == number)
			continue;
		numbers.Insert(at, number) iferr_return;
	}
	return maxon::OK;
}

maxon::Result<void> ListSplatSequence(const cinema::Filename& named, const cinema::BaseDocument* doc, maxon::BaseArray<maxon::Int32>& numbers)
{
	iferr_scope;
	numbers.Flush();
	maxon::String before;
	maxon::String after;
	maxon::Int width = 0;
	maxon::Int32 own = 0;
	if (!named.IsPopulated() || !SplitSplatSequenceName(named.GetFile(), before, after, width, own))
		return maxon::OK;
	before = before.ToLower();
	after = after.ToLower();
	cinema::Filename found;
	const cinema::Filename folder = named.GetDirectory();
	if (LocateSplatFile(named, doc, found))
	{
		ListFolderNumbers(found.GetDirectory(), before, after, width, numbers) iferr_return;
	}
	else if (folder.IsPopulated() && cinema::GeFExist(folder, true))
	{
		ListFolderNumbers(folder, before, after, width, numbers) iferr_return;
	}
	else if (doc && doc->GetDocumentPath().IsPopulated())
	{
		ListFolderNumbers(doc->GetDocumentPath() + folder, before, after, width, numbers) iferr_return;
		ListFolderNumbers(doc->GetDocumentPath() + cinema::Filename("tex"_s) + folder, before, after, width, numbers) iferr_return;
	}
	return maxon::OK;
}

maxon::Bool FindSplatFrameFile(const cinema::Filename& named, const SplatSequence& sequence, const cinema::BaseDocument* doc, SplatFrameFile& file,
	const maxon::BaseArray<maxon::Int32>* numbers)
{
	file = SplatFrameFile();
	file.named = named;
	file.frame = doc ? doc->GetTime().GetFrame(doc->GetFps()) : 0;
	if (!named.IsPopulated())
		return false;
	maxon::String before;
	maxon::String after;
	maxon::Int width = 0;
	maxon::Int32 own = 0;
	if (!sequence.on || !SplitSplatSequenceName(named, before, after, width, own))
	{
		file.unnumbered = sequence.on;
		file.missing = !LocateSplatFile(named, doc, file.found);
		return !file.missing;
	}
	file.sequence = true;
	if (!GetSplatSequenceNumber(sequence, file.frame, file.wanted))
	{
		file.outside = true;
		return false;
	}
	file.number = file.wanted;
	file.named = SequenceFileName(before, after, width, file.wanted);
	if (LocateSplatFile(file.named, doc, file.found))
		return true;
	file.missing = true;
	if (!sequence.holdMissing)
		return false;
	// Held: the nearest file before it, within the range, that is there.
	maxon::BaseArray<maxon::Int32> listed;
	if (!numbers)
	{
		iferr (ListSplatSequence(named, doc, listed))
			return false;
		numbers = &listed;
	}
	const maxon::Int32 low = maxon::Min(sequence.first, sequence.last);
	for (maxon::Int i = numbers->GetCount() - 1; i >= 0; --i)
	{
		const maxon::Int32 number = (*numbers)[i];
		if (number >= file.wanted)
			continue;
		if (number < low)
			break;
		if (LocateSplatFile(SequenceFileName(before, after, width, number), doc, file.found))
		{
			file.number = number;
			file.held = true;
			return true;
		}
	}
	return false;
}

void DescribeSplatFrameFile(const maxon::String& label, const maxon::String& kind, const SplatFrameFile& file, maxon::String& problem, maxon::String& note)
{
	problem = maxon::String();
	note = maxon::String();
	if (file.unnumbered)
		note = FormatString("Splat \"@\": the splat file \"@\"@ is to be a sequence, but its name has no frame number; the file itself is shown at every frame.",
			label, file.named.GetString(), kind);
	if (file.found.IsPopulated())
	{
		if (file.held)
			note = FormatString("Splat \"@\": the splat file \"@\"@ of frame @ was not found; \"@\" is held in its place.", label, file.named.GetString(), kind, file.frame,
				file.found.GetFileString());
		return;
	}
	if (file.outside)
		return;
	if (!file.named.IsPopulated())
		problem = kind.IsPopulated() ? FormatString("Splat \"@\": Octane's Gaussian Splat has no file; it shows nothing.", label)
			: FormatString("Splat \"@\": no splat file is chosen; it shows nothing.", label);
	else if (file.sequence)
		problem = FormatString("Splat \"@\": the splat file \"@\"@ of frame @ was not found; it shows nothing.", label, file.named.GetString(), kind, file.frame);
	else
		problem = FormatString("Splat \"@\": the splat file \"@\"@ was not found; it shows nothing.", label, file.named.GetString(), kind);
}

maxon::Bool ReadSplatSource(const cinema::BaseObject* splat, const cinema::BaseDocument* doc, const DocumentColors& colors, SplatSource& source, maxon::String& problem,
	maxon::String& note)
{
	problem = maxon::String();
	note = maxon::String();
	if (!splat)
		return false;
	const cinema::BaseContainer& data = splat->GetDataInstanceRef();
	SplatFrameFile file;
	const maxon::Bool found = FindSplatFrameFile(data.GetFilename(CYCLESSPLAT_FILE), ReadSplatSequence(splat), doc, file);
	DescribeSplatFrameFile(splat->GetName(), maxon::String(), file, problem, note);
	if (!found)
		return false;
	source.path = file.found.GetString();
	source.turn = GetSplatTurn(data.GetInt32(CYCLESSPLAT_CONVERSION, CYCLESSPLAT_CONVERSION_NONE));
	source.unit = GetSplatUnit(doc);
	source.shDegree = maxon::ClampValue(data.GetInt32(CYCLESSPLAT_SH_DEGREE, SPLAT_DEFAULT_SH_DEGREE), maxon::Int32(0), maxon::Int32(3));
	// An animated tint or intensity counts as it is at the document's time (GetParameter), like every animated value.
	const cinema::Vector tint = GetVectorParameter(splat, CYCLESSPLAT_TINT, cinema::Vector(1.0));
	source.tint = colors.Input(tint) * maxon::Max(GetFloatParameter(splat, CYCLESSPLAT_INTENSITY, 1.0), 0.0);
	source.lit = GetBoolParameter(splat, CYCLESSPLAT_LIT, false);
	source.alphaMin = maxon::Clamp01(data.GetFloat(CYCLESSPLAT_ALPHA_MIN, 0.0));
	source.label = splat->GetName();
	return true;
}

cinema::Vector GetSplatLocalPoint(const cinema::Matrix& turn, maxon::Float64 unit, const cinema::Vector& filePoint)
{
	return turn * (cinema::Vector(filePoint.x, filePoint.y, -filePoint.z) * unit);
}

void GetSplatMatrix(const Coords& coords, const cinema::Matrix& mg, const SplatSource& source, maxon::Float64* out)
{
	// Coords::RawMatrix is the rule itself: a point q of the file at m * ((q.x, q.y, -q.z) * unit).
	coords.RawMatrix(mg * source.turn, source.unit, out);
}

void WriteSplatFields(JsonWriter& json, const SplatSource& source)
{
	json.String("path", source.path);
	if (source.shDegree != 3)
		json.Int("sh_degree", source.shDegree);
	if (source.alphaMin > 0.0)
		json.Float("alpha_min", source.alphaMin);
	if (source.materialId.IsPopulated())
	{
		// A material replaces the tint and the switch (protocol): neither is sent.
		json.BeginArray("materials");
		json.String(nullptr, source.materialId);
		json.EndArray();
	}
	else
	{
		if (!(source.tint == cinema::Vector(1.0)))
		{
			const maxon::Float64 tint[3] = { source.tint.x, source.tint.y, source.tint.z };
			json.Floats("tint", tint, 3);
		}
		if (source.lit)
			json.Bool("lit", true);
	}
	json.String("name", source.label);
}

} // namespace cyclesrender
