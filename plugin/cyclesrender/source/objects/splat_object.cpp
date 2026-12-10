// SPDX-License-Identifier: Apache-2.0
// The Cycles Splat object (splat_object.h). Reading order: the sample of the file it keeps for the viewport, Init
// (the defaults), the Attribute Manager (the status lines), the buttons and the asset messages, then the points and
// the box in the viewport.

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

	// What the viewport and the Attribute Manager show of the file: read when it is first asked for, kept until the
	// object names another file or the file changes. Copies of the object (undo, a render's document) read their own
	// when they are asked, which a render's never is.
	struct StandIn
	{
		maxon::Bool found = false;                    // a file is chosen and was found
		maxon::Bool chosen = false;                   // a file is chosen
		SplatSample sample;                           // as read (its points are moved into `points`)
		maxon::BaseArray<cinema::Vector32> points;    // the sample in the object's axes and document units
		maxon::BaseArray<maxon::Float32> colors;      // linear values for the viewport, three per point
		cinema::Vector centre;                        // the box, in the object's axes and document units
		cinema::Vector radius;
		maxon::Bool ownBox = false;                   // the box is the sample's (false: the default cube)
	};

	// The stand-in for the object as it is now. Looks at the file's date only when the object changed or the last
	// look is older than SPLAT_CHECK_INTERVAL, and reads the file only when its name, its date or the number of
	// points asked for is another than at the last read. The caller holds no lock: it uses what is returned
	// before it calls again (the viewport and the Attribute Manager call from the main thread).
	const StandIn& GetStandIn(const cinema::BaseObject* op) const
	{
		maxon::ScopedLock guard(_lock);
		const cinema::BaseDocument* const doc = op->GetDocument();
		const maxon::UInt32 dirty = op->GetDirty(cinema::DIRTYFLAGS::DATA);
		const maxon::Int32 now = cinema::GeGetTimer();
		if (_valid && dirty == _dirty && doc == _doc && maxon::UInt32(now - _checked) < maxon::UInt32(SPLAT_CHECK_INTERVAL))
			return _standIn;
		_dirty = dirty;
		_doc = doc;
		_checked = now;
		const cinema::BaseContainer& data = op->GetDataInstanceRef();
		cinema::Filename named;
		cinema::Filename found;
		const maxon::Bool has = FindSplatFile(op, doc, named, found);
		const maxon::Int32 limit = maxon::ClampValue(data.GetInt32(CYCLESSPLAT_DISPLAY_COUNT, SPLAT_DEFAULT_DISPLAY_COUNT), maxon::Int32(100), maxon::Int32(1000000));
		const maxon::String key = has ? FormatString("@|@|@", found.GetString(), ProxyFileStamp(found), limit) : maxon::String();
		const maxon::Int32 conversion = data.GetInt32(CYCLESSPLAT_CONVERSION, CYCLESSPLAT_CONVERSION_NONE);
		const maxon::Float64 unit = GetSplatUnit(doc);
		if (_valid && key == _key && conversion == _conversion && unit == _unit && named.IsPopulated() == _standIn.chosen)
			return _standIn;
		if (!_valid || !(key == _key))
		{
			_standIn.sample = SplatSample();
			if (has)
			{
				iferr (ReadSplatSample(found, limit, _standIn.sample))
					_standIn.sample.problem = "The file could not be read: out of memory."_s;
				++_reads;
			}
		}
		_valid = true;
		_key = key;
		_conversion = conversion;
		_unit = unit;
		_standIn.chosen = named.IsPopulated();
		_standIn.found = has;
		Place(_standIn, GetSplatTurn(conversion), unit);
		return _standIn;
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

	// The two lines of text are made when asked for.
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
		if (parameter == CYCLESSPLAT_NOTE)
		{
			data = cinema::GeData("Rendered by Blender 5.3 and newer; an older Blender shows nothing of it."_s);
			flags |= cinema::DESCFLAGS_GET::PARAM_GET;
			return true;
		}
		return SUPER::GetDParameter(node, id, data, flags);
	}

	virtual cinema::Bool SetDParameter(cinema::GeListNode* node, const cinema::DescID& id, const cinema::GeData& data, cinema::DESCFLAGS_SET& flags) override
	{
		const maxon::Int32 parameter = id.GetDepth() > 0 ? id[0].id : 0;
		if (parameter == CYCLESSPLAT_STATUS || parameter == CYCLESSPLAT_NOTE)
		{
			flags |= cinema::DESCFLAGS_SET::PARAM_SET; // Read-only.
			return true;
		}
		return SUPER::SetDParameter(node, id, data, flags);
	}

	// The points' number and size are greyed while only the box is drawn.
	virtual cinema::Bool GetDEnabling(const cinema::GeListNode* node, const cinema::DescID& id, const cinema::GeData& data,
		cinema::DESCFLAGS_ENABLE flags, const cinema::BaseContainer* itemdesc) const override
	{
		const cinema::BaseObject* const op = static_cast<const cinema::BaseObject*>(node);
		const maxon::Int32 parameter = id.GetDepth() > 0 ? id[0].id : 0;
		if (op && (parameter == CYCLESSPLAT_DISPLAY_COUNT || parameter == CYCLESSPLAT_DISPLAY_POINT_SIZE))
			return op->GetDataInstanceRef().GetInt32(CYCLESSPLAT_DISPLAY, CYCLESSPLAT_DISPLAY_POINTS_AND_BOX) != CYCLESSPLAT_DISPLAY_BOX;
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
		}
		// The file is an asset of the scene: "Save Project with Assets" and Team Render take it along.
		if (type == MSG_GETALLASSETS && data && op)
		{
			const cinema::Filename file = op->GetDataInstanceRef().GetFilename(CYCLESSPLAT_FILE);
			if (file.IsPopulated())
				static_cast<cinema::AssetData*>(data)->Add(file, op, CYCLESSPLAT_FILE);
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
		const StandIn& standIn = GetStandIn(op);
		*mp = standIn.centre;
		*rad = standIn.radius;
	}

	virtual cinema::DRAWRESULT Draw(cinema::BaseObject* op, cinema::DRAWPASS drawpass, cinema::BaseDraw* bd, cinema::BaseDrawHelp* bh) override
	{
		if (drawpass != cinema::DRAWPASS::OBJECT && drawpass != cinema::DRAWPASS::HIGHLIGHTS)
			return SUPER::Draw(op, drawpass, bd, bh);
		const StandIn& standIn = GetStandIn(op);
		const cinema::BaseContainer& data = op->GetDataInstanceRef();
		const maxon::Int32 display = data.GetInt32(CYCLESSPLAT_DISPLAY, CYCLESSPLAT_DISPLAY_POINTS_AND_BOX);
		// The box is drawn where it is asked for, where there are no points to draw, and as the highlight of a selected object.
		const maxon::Bool points = display != CYCLESSPLAT_DISPLAY_BOX && standIn.points.IsPopulated();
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
			bd->DrawPointArray(maxon::Int32(standIn.points.GetCount()), standIn.points.GetFirst(), standIn.colors.GetFirst(), 3);
		}
		if (box)
		{
			const cinema::Vector c = standIn.centre;
			const cinema::Vector h = standIn.radius;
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

	// The Attribute Manager's line: what the file holds, or why nothing of it is shown here.
	static maxon::String StatusText(const StandIn& standIn)
	{
		if (!standIn.chosen)
			return "No file chosen."_s;
		if (!standIn.found)
			return "The file was not found."_s;
		const SplatSample& sample = standIn.sample;
		if (sample.problem.IsPopulated() && sample.count <= 0)
			return sample.problem + " It is drawn as a box."_s;
		const maxon::String holds = FormatString("@ splats, harmonics of degree @", GroupedDigits(sample.count), sample.shDegree);
		if (sample.problem.IsPopulated())
			return holds + ". "_s + sample.problem + " It is drawn as a box."_s;
		return holds + FormatString("; @ shown as points.", GroupedDigits(standIn.points.GetCount()));
	}

	maxon::Int GetReadCount() const { return _reads; }

private:
	// Puts the sample into the object's axes and document units, with the box around it; without a sample, the default cube.
	static void Place(StandIn& standIn, const cinema::Matrix& turn, maxon::Float64 unit)
	{
		const SplatSample& sample = standIn.sample;
		const maxon::Int count = sample.points.GetCount();
		standIn.ownBox = false;
		standIn.centre = cinema::Vector(0.0, 0.5 * SPLAT_DEFAULT_BOX, 0.0) * unit;
		standIn.radius = cinema::Vector(0.5 * SPLAT_DEFAULT_BOX) * unit;
		iferr (standIn.points.Resize(count))
		{
			standIn.points.Reset();
			return;
		}
		iferr (standIn.colors.Resize(count * 3))
		{
			standIn.points.Reset();
			standIn.colors.Reset();
			return;
		}
		if (count == 0)
			return;
		for (maxon::Int i = 0; i < count; ++i)
		{
			const cinema::Vector32& p = sample.points[i];
			const cinema::Vector local = GetSplatLocalPoint(turn, unit, cinema::Vector(p.x, p.y, p.z));
			standIn.points[i] = cinema::Vector32(maxon::Float32(local.x), maxon::Float32(local.y), maxon::Float32(local.z));
			// The file's colours are display values; the viewport draws linear ones.
			for (maxon::Int channel = 0; channel < 3; ++channel)
				standIn.colors[i * 3 + channel] = maxon::Float32(SrgbToLinear(sample.colors[i * 3 + channel]));
		}
		// The box's corners turn with the points: a half turn and a mirror keep it a box along the axes.
		const cinema::Vector a = GetSplatLocalPoint(turn, unit, sample.boxMin);
		const cinema::Vector b = GetSplatLocalPoint(turn, unit, sample.boxMax);
		standIn.centre = (a + b) * 0.5;
		standIn.radius = cinema::Vector(maxon::Abs(b.x - a.x), maxon::Abs(b.y - a.y), maxon::Abs(b.z - a.z)) * 0.5;
		standIn.ownBox = true;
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
			op->SetParameter(CreateDescID(cinema::DescLevel(CYCLESSPLAT_FILE)), changed, cinema::DESCFLAGS_SET::USERINTERACTION);
			if (doc)
				doc->EndUndo();
			cinema::EventAdd();
			return;
		}
		const maxon::String text = FormatString("Cycles Render: the file of \"@\" was not made @: @", op->GetName(), relative ? "relative"_s : "absolute"_s, problem);
		ApplicationOutput("@", text);
		cinema::StatusSetText(text);
	}

	mutable maxon::Spinlock _lock;
	mutable StandIn _standIn;
	mutable maxon::Bool _valid = false;
	mutable maxon::String _key;                     // the file found, its date and the number of points asked for
	mutable maxon::Int32 _conversion = 0;
	mutable maxon::Float64 _unit = 0.0;
	mutable maxon::UInt32 _dirty = 0;               // the object's data counter at the last look
	mutable const cinema::BaseDocument* _doc = nullptr;
	mutable maxon::Int32 _checked = 0;              // GeGetTimer() at the last look
	mutable maxon::Int _reads = 0;
};

maxon::String DescribeSplat(cinema::BaseObject* op)
{
	JsonWriter json;
	json.BeginObject();
	SplatObject* const splat = op && op->GetType() == ID_SPLAT_OBJECT ? op->GetNodeData<SplatObject>() : nullptr;
	if (splat)
	{
		const SplatObject::StandIn& standIn = splat->GetStandIn(op);
		json.String("status", SplatObject::StatusText(standIn));
		json.Int("count", standIn.sample.count);
		json.Int("sh_degree", standIn.sample.shDegree);
		json.String("problem", standIn.sample.problem);
		json.Int("shown", standIn.points.GetCount());
		json.Int("reads", splat->GetReadCount());
		const maxon::Float64 middle[3] = { standIn.centre.x, standIn.centre.y, standIn.centre.z };
		const maxon::Float64 half[3] = { standIn.radius.x, standIn.radius.y, standIn.radius.z };
		json.BeginObject("box");
		json.Bool("own", standIn.ownBox);
		json.Floats("centre", middle, 3);
		json.Floats("radius", half, 3);
		json.EndObject();
		if (standIn.points.IsPopulated())
		{
			const cinema::Vector32& p = standIn.points[0];
			const maxon::Float64 first[6] = { p.x, p.y, p.z, standIn.sample.colors[0], standIn.sample.colors[1], standIn.sample.colors[2] };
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
