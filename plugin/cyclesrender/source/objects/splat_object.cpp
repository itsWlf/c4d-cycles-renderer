// SPDX-License-Identifier: Apache-2.0
// The Cycles Splat object (splat_object.h). Reading order: the samples of its files it keeps for the viewport (one
// file, or the files of a numbered sequence as their frames are shown), Init (the defaults), the Attribute Manager
// (the status lines), the buttons and the asset messages, then the points and the box in the viewport.

#include "c4d.h"
#include "c4d_objectdata.h"
#include "c4d_resource.h"
#include "c4d_symbols.h"

#include "ocyclessplat.h"

#include "../ids.h"
#include "../nodespace/path_commands.h"
#include "../scene/document_colors.h"
#include "../scene/proxy_export.h"
#include "../scene/splat_export.h"
#include "../scene/splat_file.h"
#include "../session/json_writer.h"
#include "splat_object.h"

namespace cyclesrender
{

// The edge of the cube a splat object is drawn as while it has no sample of a file, in metres: it stands on the
// object's origin, as a Cycles Proxy's.
static const maxon::Float64 SPLAT_DEFAULT_BOX = 2.0;
// How long the file's date is trusted before it is looked at again, in milliseconds.
static const maxon::Int32 SPLAT_CHECK_INTERVAL = 2000;
// What an object keeps of the files of a sequence it has shown, so that going back to a frame reads nothing: samples of
// at most this many points together (24 bytes a point: 48 MB; 100 files at the 20 000 points of a new object), in at most
// this many files. The file of the current frame is kept whatever its size; the longest unused goes first.
static const maxon::Int SPLAT_KEPT_POINTS = 2000000;
static const maxon::Int SPLAT_KEPT_FILES = 512;

// A count with a space between each three digits: 2 097 152.
static maxon::String GroupedDigits(maxon::Int64 count)
{
	const maxon::String digits = maxon::String::IntToString(count);
	maxon::String grouped;
	const maxon::Int length = digits.GetLength();
	for (maxon::Int i = 0; i < length; ++i)
	{
		if (i > 0 && (length - i) % 3 == 0)
			grouped += " "_s;
		grouped += digits.GetPart(i, 1);
	}
	return grouped;
}

class SplatObject : public cinema::ObjectData
{
	INSTANCEOF(SplatObject, cinema::ObjectData)

public:
	static cinema::NodeData* Alloc() { return NewObjClear(SplatObject); }

	// A file's sample as the viewport draws it, in the object's axes and document units. Never changed once a stand-in
	// that refers to it is published.
	struct PlacedSample
	{
		maxon::Int64 count = 0;                       // the splats in the frame's file
		maxon::Int32 shDegree = 0;                    // the degree of its harmonics
		maxon::String problem;                        // why there is no sample of it, or empty
		maxon::BaseArray<cinema::Vector32> points;    // the sample in the object's axes and document units
		maxon::BaseArray<maxon::Float32> colors;      // linear values for the viewport, three per point
		maxon::Float32 firstColor[3] = { 0.0f, 0.0f, 0.0f };   // the first point's colour as the file has it (a display value)
		cinema::Vector centre;                        // the box, in the object's axes and document units
		cinema::Vector radius;
		maxon::Bool ownBox = false;                   // the box is the sample's (false: the default cube)

		PlacedSample() = default;
		MAXON_DISALLOW_COPY_AND_ASSIGN(PlacedSample);
	};

	// What the viewport and the Attribute Manager show of the file of the document's frame: read when it is first asked
	// for, kept until the object names another file or the file changes. Copies of the object (undo, a render's
	// document) read their own when they are asked, which a render's never is. Never changed once it is published.
	struct StandIn
	{
		maxon::Bool found = false;                    // a file is chosen and the frame's was found
		maxon::Bool chosen = false;                   // a file is chosen
		SplatFrameFile file;                          // the file of the frame (scene/splat_export.h)
		maxon::Bool sequence = false;                 // the sequence is switched on
		maxon::Int32 first = 0;                       // its range, the lower number first
		maxon::Int32 last = 0;
		maxon::Int listed = 0;                        // the files there are of the sequence
		maxon::Int inRange = 0;                       // those of them within the range
		maxon::Int kept = 0;                          // the samples kept (the files of a sequence shown so far)
		maxon::Int reads = 0;                         // how often this object read a file since it was made
		maxon::StrongRef<const PlacedSample> sample;  // the points and the box; always set in a published stand-in

		StandIn() = default;
		MAXON_DISALLOW_COPY_AND_ASSIGN(StandIn);
	};

	// A stand-in as a reader holds it: whole and alive while held, whatever another thread reads meanwhile.
	using StandInRef = maxon::StrongRef<const StandIn>;

	// The sample of one file, as kept.
	struct KeptSample
	{
		maxon::String path;                           // the file, as found on disk
		maxon::String stamp;                          // its date when it was read
		SplatSample sample;
		maxon::Int64 used = 0;                        // when it was last shown (a counter)
	};

	// The stand-in for the object as it is now, at its document's frame. Any thread may ask: Cinema 4D draws on a
	// drawing thread while the main thread asks for the status lines (docs/reference/c4d-sdk.md). One thread at a time
	// looks at the disk; another that asks meanwhile does not wait for it (a large file takes seconds) and gets the last
	// stand-in published, which is an empty reference when there was none yet.
	StandInRef GetStandIn(const cinema::BaseObject* op) const
	{
		if (_updateLock.AttemptLock())
		{
			finally { _updateLock.Unlock(); };
			iferr (Update(op))
				_valid = false; // Out of memory: the stand-in before stays, and the next call looks again.
		}
		maxon::ScopedLock guard(_publishLock);
		return _published;
	}

	virtual cinema::Bool Init(cinema::GeListNode* node, cinema::Bool isCloneInit) override
	{
		cinema::BaseList2D* const item = static_cast<cinema::BaseList2D*>(node);
		if (!item)
			return false;
		if (isCloneInit)
			return true;
		// No file; turned as OctaneRender's object turns a file by default, every harmonic, as captured.
		cinema::BaseContainer& data = item->GetDataInstanceRef();
		data.SetFilename(CYCLESSPLAT_FILE, cinema::Filename());
		data.SetBool(CYCLESSPLAT_SEQUENCE, false);
		data.SetInt32(CYCLESSPLAT_SEQUENCE_FIRST, 0);
		data.SetInt32(CYCLESSPLAT_SEQUENCE_LAST, 0);
		data.SetInt32(CYCLESSPLAT_SEQUENCE_OFFSET, 0);
		data.SetInt32(CYCLESSPLAT_SEQUENCE_OUTSIDE, CYCLESSPLAT_SEQUENCE_OUTSIDE_HOLD);
		data.SetInt32(CYCLESSPLAT_CONVERSION, CYCLESSPLAT_CONVERSION_ROTATE_Z_180);
		data.SetInt32(CYCLESSPLAT_SH_DEGREE, SPLAT_DEFAULT_SH_DEGREE);
		data.SetFloat(CYCLESSPLAT_ALPHA_MIN, 0.0);
		data.SetVector(CYCLESSPLAT_TINT, cinema::Vector(1.0));
		data.SetFloat(CYCLESSPLAT_INTENSITY, 1.0);
		data.SetBool(CYCLESSPLAT_LIT, false);
		data.SetInt32(CYCLESSPLAT_DISPLAY, CYCLESSPLAT_DISPLAY_POINTS_AND_BOX);
		data.SetInt32(CYCLESSPLAT_DISPLAY_COUNT, SPLAT_DEFAULT_DISPLAY_COUNT);
		data.SetFloat(CYCLESSPLAT_DISPLAY_POINT_SIZE, 2.0);
		return true;
	}

	// The three lines of text are made when asked for.
	virtual cinema::Bool GetDParameter(const cinema::GeListNode* node, const cinema::DescID& id, cinema::GeData& data, cinema::DESCFLAGS_GET& flags) const override
	{
		const cinema::BaseObject* const op = static_cast<const cinema::BaseObject*>(node);
		const maxon::Int32 parameter = id.GetDepth() > 0 ? id[0].id : 0;
		if (op && parameter == CYCLESSPLAT_STATUS)
		{
			data = cinema::GeData(StatusText(GetStandIn(op)));
			flags |= cinema::DESCFLAGS_GET::PARAM_GET;
			return true;
		}
		if (op && parameter == CYCLESSPLAT_SEQUENCE_STATUS)
		{
			data = cinema::GeData(SequenceText(GetStandIn(op)));
			flags |= cinema::DESCFLAGS_GET::PARAM_GET;
			return true;
		}
		if (parameter == CYCLESSPLAT_NOTE)
		{
			data = cinema::GeData("Blender 5.3 and newer render the splats; an older Blender does not show them."_s);
			flags |= cinema::DESCFLAGS_GET::PARAM_GET;
			return true;
		}
		return SUPER::GetDParameter(node, id, data, flags);
	}

	virtual cinema::Bool SetDParameter(cinema::GeListNode* node, const cinema::DescID& id, const cinema::GeData& data, cinema::DESCFLAGS_SET& flags) override
	{
		const maxon::Int32 parameter = id.GetDepth() > 0 ? id[0].id : 0;
		if (parameter == CYCLESSPLAT_STATUS || parameter == CYCLESSPLAT_NOTE || parameter == CYCLESSPLAT_SEQUENCE_STATUS)
		{
			flags |= cinema::DESCFLAGS_SET::PARAM_SET; // Read-only.
			return true;
		}
		return SUPER::SetDParameter(node, id, data, flags);
	}

	// The points' number and size are greyed while only the box is drawn, the sequence's settings while it is off.
	virtual cinema::Bool GetDEnabling(const cinema::GeListNode* node, const cinema::DescID& id, const cinema::GeData& data,
		cinema::DESCFLAGS_ENABLE flags, const cinema::BaseContainer* itemdesc) const override
	{
		const cinema::BaseObject* const op = static_cast<const cinema::BaseObject*>(node);
		const maxon::Int32 parameter = id.GetDepth() > 0 ? id[0].id : 0;
		if (op && (parameter == CYCLESSPLAT_DISPLAY_COUNT || parameter == CYCLESSPLAT_DISPLAY_POINT_SIZE))
			return op->GetDataInstanceRef().GetInt32(CYCLESSPLAT_DISPLAY, CYCLESSPLAT_DISPLAY_POINTS_AND_BOX) != CYCLESSPLAT_DISPLAY_BOX;
		if (op && (parameter == CYCLESSPLAT_SEQUENCE_FIRST || parameter == CYCLESSPLAT_SEQUENCE_LAST || parameter == CYCLESSPLAT_SEQUENCE_OFFSET
			|| parameter == CYCLESSPLAT_SEQUENCE_OUTSIDE || parameter == CYCLESSPLAT_SEQUENCE_DETECT))
			return op->GetDataInstanceRef().GetBool(CYCLESSPLAT_SEQUENCE, false);
		return SUPER::GetDEnabling(node, id, data, flags, itemdesc);
	}

	virtual cinema::Bool Message(cinema::GeListNode* node, cinema::Int32 type, void* data) override
	{
		cinema::BaseObject* const op = static_cast<cinema::BaseObject*>(node);
		if (type == MSG_DESCRIPTION_COMMAND && data && op)
		{
			const cinema::DescriptionCommand* const command = static_cast<const cinema::DescriptionCommand*>(data);
			const maxon::Int32 id = command->_descId[0].id;
			if (id == CYCLESSPLAT_MAKE_RELATIVE || id == CYCLESSPLAT_MAKE_ABSOLUTE)
			{
				ChangeFilePath(op, id == CYCLESSPLAT_MAKE_RELATIVE);
				return true;
			}
			if (id == CYCLESSPLAT_SEQUENCE_DETECT)
			{
				DetectRange(op, true);
				return true;
			}
		}
		// The sequence switched on, or another file chosen while it is on: the range is set to the files there are, as the
		// button does (in the Attribute Manager inside its own undo step; a script's `op[id] = value` sends the message
		// too, measured in Python). Nothing changes when there are no numbered files.
		if (type == MSG_DESCRIPTION_POSTSETPARAMETER && data && op)
		{
			const cinema::DescriptionPostSetValue* const set = static_cast<const cinema::DescriptionPostSetValue*>(data);
			const maxon::Int32 id = set->descid && set->descid->GetDepth() > 0 ? (*set->descid)[0].id : 0;
			if ((id == CYCLESSPLAT_SEQUENCE || id == CYCLESSPLAT_FILE) && op->GetDataInstanceRef().GetBool(CYCLESSPLAT_SEQUENCE, false))
				DetectRange(op, false);
		}
		// The file is an asset of the scene: "Save Project with Assets" and Team Render take it along; of a sequence
		// every file of the range that is there.
		if (type == MSG_GETALLASSETS && data && op)
		{
			const cinema::BaseContainer& values = op->GetDataInstanceRef();
			const cinema::Filename file = values.GetFilename(CYCLESSPLAT_FILE);
			if (file.IsPopulated())
				static_cast<cinema::AssetData*>(data)->Add(file, op, CYCLESSPLAT_FILE);
			if (file.IsPopulated() && values.GetBool(CYCLESSPLAT_SEQUENCE, false))
			{
				const SplatSequence sequence = ReadSplatSequence(op);
				maxon::BaseArray<maxon::Int32> numbers;
				iferr (ListSplatSequence(file, op->GetDocument(), numbers))
					numbers.Flush();
				for (const maxon::Int32 number : numbers)
				{
					const cinema::Filename other = GetSplatSequenceFile(file, number);
					if (number >= maxon::Min(sequence.first, sequence.last) && number <= maxon::Max(sequence.first, sequence.last) && other.IsPopulated()
						&& !(other == file))
						static_cast<cinema::AssetData*>(data)->Add(other, op, NOTOK);
				}
			}
		}
		// After "Save Project with Assets" the file lies with the project: only its name is kept, which is
		// then found next to the document or in its "tex" folder.
		if (type == MSG_MULTI_CLEARSUGGESTEDFOLDER && op)
		{
			const cinema::Filename file = op->GetDataInstanceRef().GetFilename(CYCLESSPLAT_FILE);
			if (file.IsPopulated())
				op->GetDataInstanceRef().SetFilename(CYCLESSPLAT_FILE, file.GetFile());
		}
		return SUPER::Message(node, type, data);
	}

	// The box: what framing, selection and the view's clipping go by.
	virtual void GetDimension(const cinema::BaseObject* op, cinema::Vector* mp, cinema::Vector* rad) const override
	{
		const StandInRef standIn = GetStandIn(op);
		*mp = standIn ? standIn->sample->centre : cinema::Vector(0.0);
		*rad = standIn ? standIn->sample->radius : cinema::Vector(0.0);
	}

	virtual cinema::DRAWRESULT Draw(cinema::BaseObject* op, cinema::DRAWPASS drawpass, cinema::BaseDraw* bd, cinema::BaseDrawHelp* bh) override
	{
		if (drawpass != cinema::DRAWPASS::OBJECT && drawpass != cinema::DRAWPASS::HIGHLIGHTS)
			return SUPER::Draw(op, drawpass, bd, bh);
		// Held for the whole call: another thread may publish the next one meanwhile.
		const StandInRef standIn = GetStandIn(op);
		if (!standIn)
			return cinema::DRAWRESULT::SKIP;
		const PlacedSample& sample = *standIn->sample;
		const cinema::BaseContainer& data = op->GetDataInstanceRef();
		const maxon::Int32 display = data.GetInt32(CYCLESSPLAT_DISPLAY, CYCLESSPLAT_DISPLAY_POINTS_AND_BOX);
		// The box is drawn where it is asked for, where there are no points to draw, and as the highlight of a selected object.
		const maxon::Bool points = display != CYCLESSPLAT_DISPLAY_BOX && sample.points.IsPopulated();
		const maxon::Bool box = display != CYCLESSPLAT_DISPLAY_POINTS || !points || drawpass == cinema::DRAWPASS::HIGHLIGHTS;
		if (drawpass == cinema::DRAWPASS::HIGHLIGHTS)
		{
			cinema::Vector color(0.0);
			if (!bd->GetHighlightPassColor(*bh, true, color))
				return cinema::DRAWRESULT::SKIP;
			bd->SetPen(color, SET_PEN_USE_PROFILE_COLOR);
		}
		else
		{
			bd->SetPen(bd->GetObjectColor(bh, op), SET_PEN_USE_PROFILE_COLOR);
		}
		bd->SetMatrix_Matrix(op, bh->GetMg());

		if (points && drawpass == cinema::DRAWPASS::OBJECT)
		{
			bd->SetPointSize(maxon::ClampValue(data.GetFloat(CYCLESSPLAT_DISPLAY_POINT_SIZE, 2.0), 1.0, 16.0));
			bd->DrawPointArray(maxon::Int32(sample.points.GetCount()), sample.points.GetFirst(), sample.colors.GetFirst(), 3);
		}
		if (box)
		{
			const cinema::Vector c = sample.centre;
			const cinema::Vector h = sample.radius;
			// The twelve edges: from each corner on the -X side along X, and the two squares at -X and +X.
			for (maxon::Int side = 0; side < 2; ++side)
			{
				const maxon::Float64 x = side == 0 ? c.x - h.x : c.x + h.x;
				const cinema::Vector square[4] = { cinema::Vector(x, c.y - h.y, c.z - h.z), cinema::Vector(x, c.y + h.y, c.z - h.z),
					cinema::Vector(x, c.y + h.y, c.z + h.z), cinema::Vector(x, c.y - h.y, c.z + h.z) };
				for (maxon::Int i = 0; i < 4; ++i)
				{
					bd->DrawLine(square[i], square[(i + 1) % 4], 0);
					if (side == 0)
						bd->DrawLine(square[i], cinema::Vector(c.x + h.x, square[i].y, square[i].z), 0);
				}
			}
			// A cross at the file's origin, a fifth of the box's longest half edge to each side.
			const maxon::Float64 arm = 0.2 * maxon::Max(h.x, maxon::Max(h.y, h.z));
			bd->DrawLine(cinema::Vector(-arm, 0.0, 0.0), cinema::Vector(arm, 0.0, 0.0), 0);
			bd->DrawLine(cinema::Vector(0.0, 0.0, -arm), cinema::Vector(0.0, 0.0, arm), 0);
		}
		return cinema::DRAWRESULT::OK;
	}

	// The Attribute Manager's line: what the file of the frame holds, or why nothing of it is shown here.
	static maxon::String StatusText(const StandInRef& standIn)
	{
		if (!standIn)
			return "The file is being read."_s;
		const PlacedSample& sample = *standIn->sample;
		if (!standIn->chosen)
			return "No file chosen."_s;
		if (standIn->file.outside)
			return "No file at this frame."_s;
		if (!standIn->found)
			return standIn->file.sequence ? "The frame's file was not found."_s : "The file was not found."_s;
		if (sample.problem.IsPopulated() && sample.count <= 0)
			return sample.problem + " It is drawn as a box."_s;
		const maxon::String holds = FormatString("@ splats, harmonics of degree @", GroupedDigits(sample.count), sample.shDegree);
		if (sample.problem.IsPopulated())
			return holds + ". "_s + sample.problem + " It is drawn as a box."_s;
		return holds + FormatString("; @ shown as points.", GroupedDigits(sample.points.GetCount()));
	}

	// The sequence's line: how many of its files are there, and which the document's frame shows.
	static maxon::String SequenceText(const StandInRef& standIn)
	{
		if (!standIn || !standIn->sequence || !standIn->chosen)
			return maxon::String();
		const SplatFrameFile& file = standIn->file;
		if (file.unnumbered)
			return "The file's name has no frame number: it is shown at every frame."_s;
		maxon::String text = FormatString("@ of @ files found, @ to @", standIn->inRange, maxon::Int64(standIn->last) - standIn->first + 1, standIn->first, standIn->last);
		if (standIn->listed > standIn->inRange)
			text += FormatString(" (@ more outside the range)", standIn->listed - standIn->inRange);
		if (file.outside)
			return text + FormatString(". Frame @ is outside the range: nothing is shown.", file.frame);
		if (!standIn->found)
			return text + FormatString(". Frame @: @ was not found, nothing is shown.", file.frame, file.named.GetFileString());
		if (file.held)
			return text + FormatString(". Frame @: @ was not found, @ is held.", file.frame, file.named.GetFileString(), file.found.GetFileString());
		return text + FormatString(". Frame @ shows @.", file.frame, file.found.GetFileString());
	}

private:
	// Brings the published stand-in up to date. Called with _updateLock held. Three costs, each paid as seldom as it can be:
	// - Nothing at all (a redraw): the object's data counter, its document and the frame are as at the last call, and
	//   the last look at the disk is younger than SPLAT_CHECK_INTERVAL.
	// - Another frame of a sequence, nothing else changed: the frame's file is looked for (its name is the named file's
	//   with another number) and its sample is taken from those kept; only a file not shown before is read. Playing or
	//   scrubbing through a sequence so reads each file once, and not again on the way back.
	// - The object changed, or the interval is over: the folder is listed again for a sequence, the date of the frame's
	//   file is looked at, and the file is read when its name, its date or the number of points asked for is another
	//   than at its last read.
	maxon::Result<void> Update(const cinema::BaseObject* op) const
	{
		iferr_scope;
		const cinema::BaseDocument* const doc = op->GetDocument();
		const maxon::UInt32 dirty = op->GetDirty(cinema::DIRTYFLAGS::DATA);
		const maxon::Int32 now = cinema::GeGetTimer();
		const maxon::Int32 frame = doc ? doc->GetTime().GetFrame(doc->GetFps()) : 0;
		// `looked`: nothing but the frame can have changed since the disk was last looked at.
		const maxon::Bool looked = _valid && dirty == _dirty && doc == _doc && maxon::UInt32(now - _checked) < maxon::UInt32(SPLAT_CHECK_INTERVAL);
		if (looked && frame == _frame)
			return maxon::OK;
		_frame = frame;
		if (!looked)
		{
			_dirty = dirty;
			_doc = doc;
			_checked = now;
		}
		const cinema::BaseContainer& data = op->GetDataInstanceRef();
		const cinema::Filename named = data.GetFilename(CYCLESSPLAT_FILE);
		const SplatSequence sequence = ReadSplatSequence(op);
		const maxon::Int32 limit = maxon::ClampValue(data.GetInt32(CYCLESSPLAT_DISPLAY_COUNT, SPLAT_DEFAULT_DISPLAY_COUNT), maxon::Int32(100), maxon::Int32(1000000));
		// The samples kept are those of this file name, this document folder and this number of points.
		const maxon::String keptFor = FormatString("@|@|@", named.GetString(), doc ? doc->GetDocumentPath().GetString() : maxon::String(), limit);
		maxon::Bool list = !looked;
		if (!_valid || !(keptFor == _keptFor))
		{
			_kept.Reset();
			_keptFor = keptFor;
			list = true;
		}
		if (list)
		{
			_numbers.Flush();
			if (sequence.on)
			{
				iferr (ListSplatSequence(named, doc, _numbers))
					_numbers.Flush();
			}
		}

		maxon::StrongRef<StandIn> next = NewObj(StandIn) iferr_return;
		const maxon::Bool has = FindSplatFrameFile(named, sequence, doc, next->file, sequence.on ? &_numbers : nullptr);
		next->chosen = named.IsPopulated();
		next->found = has;
		next->sequence = sequence.on;
		next->first = maxon::Min(sequence.first, sequence.last);
		next->last = maxon::Max(sequence.first, sequence.last);
		next->listed = _numbers.GetCount();
		for (const maxon::Int32 number : _numbers)
			next->inRange += number >= next->first && number <= next->last ? 1 : 0;

		// The frame's sample: one kept, or read now.
		const SplatSample* sample = &_none;
		maxon::String placed;
		if (has)
		{
			const maxon::String path = next->file.found.GetString();
			maxon::Int at = NOTOK;
			for (maxon::Int i = 0; i < _kept.GetCount() && at == NOTOK; ++i)
				at = _kept[i].path == path ? i : NOTOK;
			// A kept file's date is looked at only with the object's other looks at the disk, never for a frame alone.
			const maxon::String stamp = at != NOTOK && looked ? _kept[at].stamp : ProxyFileStamp(next->file.found);
			if (at != NOTOK && !(_kept[at].stamp == stamp))
			{
				_kept.Erase(at) iferr_ignore("Erasing an element of the array cannot fail.");
				at = NOTOK;
			}
			if (at == NOTOK)
			{
				KeptSample read;
				read.path = path;
				read.stamp = stamp;
				iferr (ReadSplatSample(next->file.found, limit, read.sample))
					read.sample.problem = "The file could not be read: out of memory."_s;
				++_reads;
				maxon::Bool appended = true;
				iferr (_kept.Append(std::move(read)))
					appended = false;
				if (appended)
					at = _kept.GetCount() - 1;
				else
					_kept.Reset();
			}
			if (at != NOTOK)
			{
				_kept[at].used = ++_clock;
				// Over the limit: the longest unused goes, never the one shown.
				maxon::Int points = 0;
				for (const KeptSample& kept : _kept)
					points += kept.sample.points.GetCount();
				while (_kept.GetCount() > 1 && (points > SPLAT_KEPT_POINTS || _kept.GetCount() > SPLAT_KEPT_FILES))
				{
					maxon::Int oldest = at == 0 ? 1 : 0;
					for (maxon::Int i = 0; i < _kept.GetCount(); ++i)
						oldest = i != at && _kept[i].used < _kept[oldest].used ? i : oldest;
					points -= _kept[oldest].sample.points.GetCount();
					_kept.Erase(oldest) iferr_ignore("Erasing an element of the array cannot fail.");
					at -= oldest < at ? 1 : 0;
				}
				sample = &_kept[at].sample;
				placed = FormatString("@|@", path, stamp);
			}
		}
		next->kept = _kept.GetCount();
		next->reads = _reads;
		// Put into the object's axes only when the sample, the conversion or the unit is another; else the points placed
		// before serve the new stand-in too.
		const maxon::Int32 conversion = data.GetInt32(CYCLESSPLAT_CONVERSION, CYCLESSPLAT_CONVERSION_NONE);
		const maxon::Float64 unit = GetSplatUnit(doc);
		placed = FormatString("@|@|@|@", placed, limit, conversion, unit);
		if (!_sample || !(placed == _placed))
		{
			maxon::StrongRef<PlacedSample> made = NewObj(PlacedSample) iferr_return;
			made->count = sample->count;
			made->shDegree = sample->shDegree;
			made->problem = sample->problem;
			Place(*made, *sample, GetSplatTurn(conversion), unit);
			_sample = std::move(made);
			_placed = placed;
		}
		next->sample = _sample;
		_valid = true;
		maxon::ScopedLock guard(_publishLock);
		_published = std::move(next);
		return maxon::OK;
	}

	// Puts the sample into the object's axes and document units, with the box around it; without a sample, the default cube.
	static void Place(PlacedSample& out, const SplatSample& sample, const cinema::Matrix& turn, maxon::Float64 unit)
	{
		const maxon::Int count = sample.points.GetCount();
		for (maxon::Int channel = 0; channel < 3; ++channel)
			out.firstColor[channel] = count > 0 ? sample.colors[channel] : 0.0f;
		out.centre = cinema::Vector(0.0, 0.5 * SPLAT_DEFAULT_BOX, 0.0) * unit;
		out.radius = cinema::Vector(0.5 * SPLAT_DEFAULT_BOX) * unit;
		iferr (out.points.Resize(count))
		{
			out.points.Reset();
			return;
		}
		iferr (out.colors.Resize(count * 3))
		{
			out.points.Reset();
			out.colors.Reset();
			return;
		}
		if (count == 0)
			return;
		for (maxon::Int i = 0; i < count; ++i)
		{
			const cinema::Vector32& p = sample.points[i];
			const cinema::Vector local = GetSplatLocalPoint(turn, unit, cinema::Vector(p.x, p.y, p.z));
			out.points[i] = cinema::Vector32(maxon::Float32(local.x), maxon::Float32(local.y), maxon::Float32(local.z));
			// The file's colours are display values; the viewport draws linear ones.
			for (maxon::Int channel = 0; channel < 3; ++channel)
				out.colors[i * 3 + channel] = maxon::Float32(SrgbToLinear(sample.colors[i * 3 + channel]));
		}
		// The box's corners turn with the points: a half turn and a mirror keep it a box along the axes.
		const cinema::Vector a = GetSplatLocalPoint(turn, unit, sample.boxMin);
		const cinema::Vector b = GetSplatLocalPoint(turn, unit, sample.boxMax);
		out.centre = (a + b) * 0.5;
		out.radius = cinema::Vector(maxon::Abs(b.x - a.x), maxon::Abs(b.y - a.y), maxon::Abs(b.z - a.z)) * 0.5;
		out.ownBox = true;
	}

	// "Make Relative" and "Make Absolute": as the Cycles Proxy's buttons, in one undo step.
	static void ChangeFilePath(cinema::BaseObject* op, maxon::Bool relative)
	{
		cinema::BaseDocument* const doc = op->GetDocument();
		const cinema::Filename file = op->GetDataInstanceRef().GetFilename(CYCLESSPLAT_FILE);
		maxon::String problem;
		cinema::Filename changed;
		iferr (changed = ChangeFilenameKind(file, doc, relative, problem))
			problem = err.GetMessage();
		if (problem.IsEmpty())
		{
			if (doc)
			{
				doc->StartUndo();
				doc->AddUndo(cinema::UNDOTYPE::CHANGE_SMALL, op);
			}
			// Another file sets the sequence's range (MSG_DESCRIPTION_POSTSETPARAMETER above). This is the same file under
			// another path: a range set by hand stays.
			cinema::BaseContainer& data = op->GetDataInstanceRef();
			const maxon::Int32 first = data.GetInt32(CYCLESSPLAT_SEQUENCE_FIRST, 0);
			const maxon::Int32 last = data.GetInt32(CYCLESSPLAT_SEQUENCE_LAST, 0);
			op->SetParameter(CreateDescID(cinema::DescLevel(CYCLESSPLAT_FILE)), changed, cinema::DESCFLAGS_SET::USERINTERACTION);
			data.SetInt32(CYCLESSPLAT_SEQUENCE_FIRST, first);
			data.SetInt32(CYCLESSPLAT_SEQUENCE_LAST, last);
			if (doc)
				doc->EndUndo();
			cinema::EventAdd();
			return;
		}
		const maxon::String text = FormatString("Cycles Render: the file of \"@\" was not made @: @", op->GetName(), relative ? "relative"_s : "absolute"_s, problem);
		ApplicationOutput("@", text);
		cinema::StatusSetText(text);
	}

	// "Detect Range", and what switching the sequence on does: First and Last become the lowest and the highest number
	// among the files there are beside the one named. Without such files nothing changes; the button then says so.
	static void DetectRange(cinema::BaseObject* op, maxon::Bool button)
	{
		cinema::BaseDocument* const doc = op->GetDocument();
		cinema::BaseContainer& data = op->GetDataInstanceRef();
		const cinema::Filename file = data.GetFilename(CYCLESSPLAT_FILE);
		maxon::BaseArray<maxon::Int32> numbers;
		iferr (ListSplatSequence(file, doc, numbers))
			numbers.Flush();
		if (numbers.IsEmpty())
		{
			if (!button)
				return;
			const maxon::String text = !file.IsPopulated() ? FormatString("Cycles Render: \"@\" has no file to detect a sequence's range from.", op->GetName())
				: FormatString("Cycles Render: no numbered files were found for \"@\" of \"@\" (the last digits in a file's name are its frame number).",
					file.GetFileString(), op->GetName());
			ApplicationOutput("@", text);
			cinema::StatusSetText(text);
			return;
		}
		const maxon::Int32 first = numbers[0];
		const maxon::Int32 last = numbers[numbers.GetCount() - 1];
		if (button)
		{
			if (doc)
			{
				doc->StartUndo();
				doc->AddUndo(cinema::UNDOTYPE::CHANGE_SMALL, op);
			}
			op->SetParameter(CreateDescID(cinema::DescLevel(CYCLESSPLAT_SEQUENCE_FIRST)), cinema::GeData(first), cinema::DESCFLAGS_SET::USERINTERACTION);
			op->SetParameter(CreateDescID(cinema::DescLevel(CYCLESSPLAT_SEQUENCE_LAST)), cinema::GeData(last), cinema::DESCFLAGS_SET::USERINTERACTION);
			if (doc)
				doc->EndUndo();
			cinema::EventAdd();
			return;
		}
		data.SetInt32(CYCLESSPLAT_SEQUENCE_FIRST, first);
		data.SetInt32(CYCLESSPLAT_SEQUENCE_LAST, last);
		op->SetDirty(cinema::DIRTYFLAGS::DATA);
	}

	mutable maxon::Spinlock _publishLock;           // guards _published (held only to copy the reference)
	mutable StandInRef _published;                  // the last stand-in made in full
	mutable maxon::Spinlock _updateLock;            // held while the stand-in is looked after (Update); only ever tried, never waited for
	// Read and written with _updateLock held.
	mutable maxon::Bool _valid = false;
	mutable maxon::BaseArray<KeptSample> _kept;     // the samples of the files shown so far (one file; a sequence: one per frame's file)
	mutable maxon::String _keptFor;                 // the file named, the document's folder and the number of points they were read for
	mutable maxon::BaseArray<maxon::Int32> _numbers; // a sequence's files there are, as last listed
	mutable SplatSample _none;                      // the sample of no file
	mutable maxon::StrongRef<const PlacedSample> _sample; // the points of the last stand-in
	mutable maxon::String _placed;                  // what _sample was made of: the file, its date, the number of points, the conversion, the unit
	mutable maxon::Int64 _clock = 0;                // counts the samples shown, for KeptSample::used
	mutable maxon::UInt32 _dirty = 0;               // the object's data counter at the last look
	mutable const cinema::BaseDocument* _doc = nullptr;
	mutable maxon::Int32 _checked = 0;              // GeGetTimer() at the last look
	mutable maxon::Int32 _frame = 0;                // the document's frame at the last call
	mutable maxon::Int _reads = 0;
};

maxon::String DescribeSplat(cinema::BaseObject* op)
{
	JsonWriter json;
	json.BeginObject();
	SplatObject* const splat = op && op->GetType() == ID_SPLAT_OBJECT ? op->GetNodeData<SplatObject>() : nullptr;
	const SplatObject::StandInRef standIn = splat ? splat->GetStandIn(op) : SplatObject::StandInRef();
	if (standIn)
	{
		const SplatObject::PlacedSample& sample = *standIn->sample;
		json.String("status", SplatObject::StatusText(standIn));
		json.Int("count", sample.count);
		json.Int("sh_degree", sample.shDegree);
		json.String("problem", sample.problem);
		json.Int("shown", sample.points.GetCount());
		json.Int("reads", standIn->reads);
		json.Int("kept", standIn->kept);
		json.String("file", standIn->file.found.GetFileString());
		json.BeginObject("sequence");
		json.Bool("on", standIn->sequence);
		json.String("status", SplatObject::SequenceText(standIn));
		json.Int("listed", standIn->listed);
		json.Int("in_range", standIn->inRange);
		json.Int("frame", standIn->file.frame);
		json.Int("wanted", standIn->file.wanted);
		json.Int("number", standIn->file.number);
		json.Bool("held", standIn->file.held);
		json.Bool("missing", standIn->file.missing);
		json.Bool("outside", standIn->file.outside);
		json.EndObject();
		const maxon::Float64 middle[3] = { sample.centre.x, sample.centre.y, sample.centre.z };
		const maxon::Float64 half[3] = { sample.radius.x, sample.radius.y, sample.radius.z };
		json.BeginObject("box");
		json.Bool("own", sample.ownBox);
		json.Floats("centre", middle, 3);
		json.Floats("radius", half, 3);
		json.EndObject();
		if (sample.points.IsPopulated())
		{
			const cinema::Vector32& p = sample.points[0];
			const maxon::Float64 first[6] = { p.x, p.y, p.z, sample.firstColor[0], sample.firstColor[1], sample.firstColor[2] };
			json.Floats("first", first, 6);
		}
	}
	json.EndObject();
	return json.GetText();
}

cinema::Bool RegisterSplatObject()
{
	// An icon of its own (tools/make_icons.py, splat_object).
	cinema::BaseBitmap* icon = cinema::BaseBitmap::Alloc();
	if (icon && icon->Init(cinema::GeGetPluginResourcePath() + cinema::Filename("icons"_s) + cinema::Filename("splat_object.png"_s)) != cinema::IMAGERESULT::OK)
		cinema::BaseBitmap::Free(icon);
	// OBJECT_HASDEFORMMODE: the green "enabled" check, as the Cycles Proxy has, without making it a generator.
	const cinema::Bool registered = cinema::RegisterObjectPlugin(ID_SPLAT_OBJECT, cinema::GeLoadString(IDS_SPLAT_OBJECT_NAME), OBJECT_HASDEFORMMODE | PLUGINFLAG_HIDEPLUGINMENU, SplatObject::Alloc,
		"Ocyclessplat"_s, icon, 0, cinema::OBJECTCATEGORY::SCENE);
	cinema::BaseBitmap::Free(icon);
	return registered;
}

} // namespace cyclesrender
