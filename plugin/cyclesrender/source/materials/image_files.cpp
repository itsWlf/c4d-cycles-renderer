// SPDX-License-Identifier: Apache-2.0
// The files behind a picture that plays (image_files.h).

#include "c4d.h"
#include "c4d_file.h"
#include "drsfile.h"

#include "../scene/parameters.h"
#include "../scene/splat_export.h"
#include "image_files.h"

namespace cyclesrender
{

maxon::String CheckImageFiles(const maxon::String& path, maxon::Int32 frame, ImageSequence& sequence)
{
	const maxon::String name = cinema::Filename(path).GetFileString();
	if (sequence.IsSingle())
	{
		if (IsMovieFile(path))
			return FormatString("\"@\" is a movie, but its Source is \"Single Image\", so its first picture is used in every frame.", name);
		return maxon::String();
	}
	if (sequence.source == IMAGESOURCE::MOVIE)
	{
		if (IsMovieFile(path))
			return maxon::String();
		sequence.source = IMAGESOURCE::FILE;
		return FormatString("its Source is \"Movie\", but \"@\" is none. It is used as one image.", name);
	}
	if (sequence.source == IMAGESOURCE::TILED)
	{
		iferr (const ImageTiles tiles = FindImageTiles(cinema::Filename(path)))
			return err.GetMessage();
		if (!tiles.named)
		{
			sequence.source = IMAGESOURCE::FILE;
			return FormatString("its Source is \"UDIM Tiles\", but the name \"@\" has no tile number (as \"wood.1001.png\" or \"wood_u1_v1.png\"). It is used as one image.", name);
		}
		if (tiles.outside.IsPopulated())
			return FormatString("Blender takes no other tiles than 1001 from its folder, because the number of \"@\" there is not from 1001 to 2000.", tiles.outside);
		return maxon::String();
	}
	const maxon::Int32 number = sequence.GetNumber(frame);
	const cinema::Filename shown = GetSplatSequenceFile(cinema::Filename(path), number);
	if (!shown.IsPopulated())
	{
		sequence.source = IMAGESOURCE::FILE;
		return FormatString("its Source is \"Image Sequence\", but the name of its file has no number: @. It is used as one image.", path);
	}
	if (number < 0 || !cinema::GeFExist(shown))
		return FormatString("its image sequence has no file for frame @: @ was not found. Blender shows pink there.", frame, shown.GetString());
	return maxon::String();
}

ImageSequence GetBitmapSequence(const cinema::BaseShader* shader, const cinema::BaseDocument* doc)
{
	ImageSequence sequence;
	const maxon::Int32 from = GetIntParameter(shader, BITMAPSHADER_TIMING_FROM, 0);
	const maxon::Int32 to = GetIntParameter(shader, BITMAPSHADER_TIMING_TO, 0);
	if (!doc || to <= from)
		return sequence;
	const maxon::Bool movie = IsMovieFile(GetFilenameParameter(shader, BITMAPSHADER_FILENAME).GetString());
	sequence.source = movie ? IMAGESOURCE::MOVIE : IMAGESOURCE::SEQUENCE;
	sequence.refresh = true;
	const maxon::Int32 count = to - from + 1;
	// The number of a file, or the place of a picture in a movie, whose first is 1 in Blender and 0 here.
	const maxon::Int32 first = movie ? from + 1 : from;

	const maxon::Int32 timing = GetIntParameter(shader, BITMAPSHADER_TIMING_TIMING, BITMAPSHADER_TIMING_TIMING_SECOND);
	const maxon::Int32 mode = GetIntParameter(shader, BITMAPSHADER_TIMING_MODE, BITMAPSHADER_TIMING_MODE_SIMPLE);
	const maxon::Float64 rate = GetFloatParameter(shader, BITMAPSHADER_TIMING_FPS, 30.0);
	const cinema::RenderData* const render = const_cast<cinema::BaseDocument*>(doc)->GetActiveRenderData();
	// "Exact Frame" counts the frames of the Render Settings' rate, "Exact Second" those of the shader's own.
	const maxon::Float64 counted = timing == BITMAPSHADER_TIMING_TIMING_FRAME && render ? GetFloatParameter(render, RDATA_FRAMERATE, doc->GetFps()) : rate;
	const maxon::Int32 frame = doc->GetTime().GetFrame(doc->GetFps());
	if (timing != BITMAPSHADER_TIMING_TIMING_AREA && mode != BITMAPSHADER_TIMING_MODE_PINGPONG && maxon::Abs(counted - doc->GetFps()) < 1e-6 && doc->GetMinTime().Get() >= 0.0)
	{
		sequence.frames = count;
		sequence.start = 0;
		sequence.offset = first - 1;
		sequence.cyclic = mode == BITMAPSHADER_TIMING_MODE_LOOP;
		return sequence;
	}

	// How far it has played, counted in pictures from the first.
	static const maxon::Float64 SLACK = 1e-4;
	const maxon::Float64 time = doc->GetTime().Get();
	maxon::Int64 played = maxon::Int64(maxon::Floor(time * counted + SLACK));
	maxon::Bool over = false;
	maxon::String range;
	if (timing == BITMAPSHADER_TIMING_TIMING_AREA)
	{
		// The whole range shows the pictures once more than there are loops, from the first to the last.
		const maxon::Float64 begin = GetParameterData(shader, BITMAPSHADER_TIMING_RANGEFROM).GetTime().Get();
		const maxon::Float64 end = GetParameterData(shader, BITMAPSHADER_TIMING_RANGETO).GetTime().Get();
		const maxon::Int32 loops = mode == BITMAPSHADER_TIMING_MODE_SIMPLE ? 0 : maxon::Max(GetIntParameter(shader, BITMAPSHADER_TIMING_LOOPS, 0), maxon::Int32(0));
		over = time >= end - 1e-9;
		played = over || end <= begin ? 0 : maxon::Int64(maxon::Floor(maxon::Max((time - begin) / (end - begin), 0.0) * maxon::Float64(count - 1) * maxon::Float64(loops + 1) + SLACK));
		if (over)
			played = maxon::Int64(count - 1) * (loops + 1);
		range = FormatString(" @ @ @", begin, end, loops);
	}
	maxon::Int64 at = maxon::ClampValue(played, maxon::Int64(0), maxon::Int64(count - 1));
	if (mode == BITMAPSHADER_TIMING_MODE_LOOP && !over)
	{
		at = maxon::Max(played, maxon::Int64(0)) % count;
	}
	else if (mode == BITMAPSHADER_TIMING_MODE_PINGPONG)
	{
		// There and back, each end once.
		const maxon::Int64 way = 2 * maxon::Int64(count - 1);
		at = maxon::Max(played, maxon::Int64(0)) % way;
		at = at < count ? at : way - at;
	}
	sequence.frames = 1;
	sequence.start = frame;
	sequence.offset = maxon::Int32(first + at - 1);
	sequence.timing = FormatString("@ @ @ @ @", from, to, timing, mode, counted) + range;
	return sequence;
}

// CheckImageFiles() at the time of @p doc.
static void CheckMissing(const maxon::String& path, const cinema::BaseDocument* doc, ImageSequence& sequence, maxon::String& problem)
{
	problem = CheckImageFiles(path, doc->GetTime().GetFrame(doc->GetFps()), sequence);
}

ImageSequence GetRedshiftSequence(const maxon::String& path, const RedshiftTiming& timing, const cinema::BaseDocument* doc, maxon::String& problem)
{
	ImageSequence sequence;
	problem = maxon::String();
	// (From 0 to 0, a new node's: Redshift shows the file named.)
	if (!doc || timing.mode == REDSHIFT_FILE_ANIMATION_MODE_OFF || (timing.from == 0 && timing.to == 0))
		return sequence;
	const maxon::Bool movie = IsMovieFile(path);
	if (movie || !GetSplatSequenceFile(cinema::Filename(path), timing.from).IsPopulated())
	{
		problem = FormatString("Redshift shows no picture for \"@\", @. It is used as one image.", cinema::Filename(path).GetFileString(),
			movie ? "which is a movie"_s : "whose name has no number"_s);
		return sequence;
	}
	sequence.source = IMAGESOURCE::SEQUENCE;
	sequence.refresh = true;
	const maxon::Int64 count = maxon::Int64(timing.to) - timing.from + 1;
	const maxon::Bool loop = timing.mode == REDSHIFT_FILE_ANIMATION_MODE_LOOP;
	const maxon::Bool pingPong = timing.mode == REDSHIFT_FILE_ANIMATION_MODE_PINGPONG;
	const maxon::Bool range = timing.timing == REDSHIFT_FILE_ANIMATION_TIMING_MODE_RANGE;

	// Time goes on in whole frames of the Render Settings' rate, whatever the document's.
	static const maxon::Float64 SLACK = 1e-4;
	const cinema::RenderData* const render = const_cast<cinema::BaseDocument*>(doc)->GetActiveRenderData();
	const maxon::Float64 rendered = render ? maxon::Max(GetFloatParameter(render, RDATA_FRAMERATE, doc->GetFps()), 1.0) : maxon::Float64(doc->GetFps());
	const maxon::Float64 passed = maxon::Floor(doc->GetTime().Get() * rendered + SLACK);
	const maxon::Float64 time = passed / rendered;
	const maxon::Float64 counted = timing.timing == REDSHIFT_FILE_ANIMATION_TIMING_MODE_FRAME ? rendered : maxon::Float64(timing.rate);
	const maxon::Float64 own = doc->GetFps();
	if (count > 1 && !range && !pingPong && timing.shift >= 0 && maxon::Abs(rendered - own) < 1e-6 && maxon::Abs(counted - own) < 1e-6 && doc->GetMinTime().Get() >= 0.0)
	{
		sequence.frames = maxon::Int32(count);
		sequence.start = -timing.shift;
		sequence.offset = timing.from - 1;
		sequence.cyclic = loop;
		CheckMissing(path, doc, sequence, problem);
		return sequence;
	}

	// Which of the files, from 0 on. Outside of them Redshift shows no picture.
	maxon::Int64 at = 0;
	const maxon::Int64 shift = timing.shift;
	const auto play = [&](maxon::Int64 played)
	{
		at = played + shift;
		if (at < 0)
			return;
		if (loop)
		{
			at %= count;
		}
		else if (pingPong)
		{
			// There and back, each end once.
			const maxon::Int64 way = 2 * (count - 1);
			at %= way;
			at = at < count ? at : way - at;
		}
		else
		{
			at = maxon::Min(at, count - 1);
		}
	};
	if (count > 1 && !range)
	{
		play(maxon::Int64(maxon::Floor(time * counted + SLACK)));
	}
	else if (count > 1)
	{
		// The whole range shows the files once more than there are loops. Until it begins the first shows; when it is over the last, but of an
		// odd number of loops the first.
		const maxon::Int32 loops = loop || pingPong ? maxon::Max(timing.loops, maxon::Int32(0)) : 0;
		if (time <= timing.begin + 1e-9 || timing.end <= timing.begin)
			at = shift;
		else if (time >= timing.end - 1e-9)
			at = loop && loops % 2 ? shift : count - 1;
		else
			play(maxon::Int64(maxon::Floor((time - timing.begin) / (timing.end - timing.begin) * maxon::Float64(count - 1) * maxon::Float64(loops + 1) + SLACK)));
	}
	const maxon::Int32 frame = doc->GetTime().GetFrame(doc->GetFps());
	const maxon::Bool outside = count > 1 && (at < 0 || at >= count);
	at = maxon::ClampValue(at, maxon::Int64(0), maxon::Max(count - 1, maxon::Int64(0)));
	sequence.frames = 1;
	sequence.start = frame;
	sequence.offset = maxon::Int32(timing.from + at - 1);
	sequence.timing = FormatString("redshift @ @ @ @ @ @ @", timing.from, timing.to, timing.mode, timing.timing, counted, timing.loops, timing.shift);
	if (range)
		sequence.timing += FormatString(" @ @", timing.begin, timing.end);
	CheckMissing(path, doc, sequence, problem);
	if (outside)
		problem = FormatString("Start Offset @ is outside of the files at frame @, where Redshift shows no picture; Blender shows the nearest.", timing.shift, frame);
	return sequence;
}

maxon::Result<void> ListOtherImageFiles(const cinema::Filename& file, const cinema::BaseDocument* doc, const ImageSequence& sequence, maxon::BaseArray<cinema::Filename>& others)
{
	iferr_scope;
	others.Flush();
	if (sequence.source == IMAGESOURCE::TILED)
	{
		const ImageTiles tiles = FindImageTiles(file) iferr_return;
		for (const cinema::Filename& other : tiles.files)
		{
			if (!(other == file))
			{
				others.Append(other) iferr_return;
			}
		}
	}
	if (sequence.source != IMAGESOURCE::SEQUENCE)
		return maxon::OK;
	maxon::BaseArray<maxon::Int32> numbers;
	ListSplatSequence(file, doc, numbers) iferr_return;
	for (const maxon::Int32 number : numbers)
	{
		const cinema::Filename other = GetSplatSequenceFile(file, number);
		if (number > sequence.offset && number <= maxon::Int64(sequence.offset) + sequence.frames && other.IsPopulated() && !(other == file))
		{
			others.Append(other) iferr_return;
		}
	}
	return maxon::OK;
}

} // namespace cyclesrender
