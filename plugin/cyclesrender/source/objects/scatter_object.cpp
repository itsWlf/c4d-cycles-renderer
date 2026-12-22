// SPDX-License-Identifier: Apache-2.0
// The Cycles Scatter object (scatter_object.h). Reading order: Init (the defaults), what is greyed, when the
// copies are computed again (GetVirtualObjects, Build: computed aside, then published whole), then the viewport
// (Draw, GetDimension); last, the copies as they are now for the exporter (GetCurrentScatterCopies).

#include "c4d.h"
#include "c4d_objectdata.h"
#include "c4d_resource.h"
#include "c4d_symbols.h"
#include "customgui_field.h"
#include "customgui_inexclude.h"
#include "onull.h"

#include "ocyclesscatter.h"

#include "../ids.h"
#include "../nodespace/path_commands.h"
#include "../scene/parameters.h"
#include "../scene/proxy_export.h"
#include "../scene/splat_export.h"
#include "scatter_object.h"

namespace cyclesrender
{

maxon::Bool IsScatterSwitchedOn(const cinema::BaseObject* scatter)
{
	return scatter && scatter->GetDeformMode();
}

maxon::Bool IsNotScattered(const cinema::BaseObject* op)
{
	return op && (op->IsInstanceOf(Olight) || op->GetType() == Orslight || op->GetType() == ID_LIGHT_OBJECT || op->IsInstanceOf(Ocamera) ||
		op->GetType() == Orscamera);
}

// The bounds of the polygon objects in @p op's hierarchy, in the axes @p mg leads to.
static void GrowBounds(const cinema::BaseObject* op, const cinema::Matrix& mg, cinema::Vector& low, cinema::Vector& high, maxon::Bool& any)
{
	for (; op; op = op->GetNext())
	{
		const cinema::Matrix m = mg * op->GetMl();
		if (op->GetType() == Opolygon)
		{
			const cinema::PolygonObject* const mesh = static_cast<const cinema::PolygonObject*>(op);
			const cinema::Vector* const points = mesh->GetPointR();
			for (maxon::Int32 i = 0; points && i < mesh->GetPointCount(); ++i)
			{
				const cinema::Vector p = m * points[i];
				low = any ? cinema::Vector(maxon::Min(low.x, p.x), maxon::Min(low.y, p.y), maxon::Min(low.z, p.z)) : p;
				high = any ? cinema::Vector(maxon::Max(high.x, p.x), maxon::Max(high.y, p.y), maxon::Max(high.z, p.z)) : p;
				any = true;
			}
		}
		GrowBounds(op->GetDown(), m, low, high, any);
	}
}

// Holds @p lock while in scope, taken by trying every millisecond and sleeping in between, not by Lock(), which keeps a
// processor core busy while it waits: a computation of the copies may hold it for seconds. With @p thread, gives up when Cinema 4D asks that thread to stop (IsHeld() is then false).
class ComputeGuard
{
public:
	ComputeGuard(maxon::Spinlock& lock, cinema::BaseThread* thread) : _lock(lock)
	{
		while (!_lock.AttemptLock())
		{
			if (thread && thread->TestBreak())
				return;
			cinema::GeSleep(1);
		}
		_held = true;
	}
	~ComputeGuard()
	{
		if (_held)
			_lock.Unlock();
	}
	maxon::Bool IsHeld() const { return _held; }
	MAXON_DISALLOW_COPY_AND_ASSIGN(ComputeGuard);

private:
	maxon::Spinlock& _lock;
	maxon::Bool _held = false;
};

// What the viewport draws of a result: the display rate's share of its copies. Made anew when the rate changes, over the
// same result. Never changed after it was published.
struct ScatterDrawing
{
	ScatterResultRef result;                          // what is drawn; keeps the copies the indices below point into
	maxon::BaseArray<maxon::Int> copies;              // the copies drawn, as indices into the result's
	maxon::BaseArray<cinema::Vector32> points;        // their places
	maxon::BaseArray<maxon::Float32> colors;          // their colours, 3 floats each

	ScatterDrawing() = default;
	MAXON_DISALLOW_COPY_AND_ASSIGN(ScatterDrawing);
};
using ScatterDrawingRef = maxon::StrongRef<const ScatterDrawing>;

// The parameters only the viewport reads (the Display tab).
static const maxon::Int32 DISPLAY_PARAMETERS[] = { CYCLESSCATTER_DISPLAY, CYCLESSCATTER_DISPLAY_RATE, CYCLESSCATTER_DISPLAY_COLOR_MODE, CYCLESSCATTER_DISPLAY_COLOR };

// The data of @p op in two: what the copies are computed from, and the parameters of the Display tab.
static void SplitSettings(const cinema::BaseObject* op, cinema::BaseContainer& computed, cinema::BaseContainer& display)
{
	computed = op->GetDataInstanceRef();
	display = cinema::BaseContainer();
	for (const maxon::Int32 id : DISPLAY_PARAMETERS)
	{
		display.SetData(id, computed.GetData(id));
		computed.RemoveData(id);
	}
}

class ScatterObject : public cinema::ObjectData
{
	INSTANCEOF(ScatterObject, cinema::ObjectData)

public:
	static cinema::NodeData* Alloc() { return NewObjClear(ScatterObject); }

	ScatterResultRef GetResult() const
	{
		maxon::ScopedLock guard(_publishLock);
		return _published;
	}

	ScatterDrawingRef GetDrawing() const
	{
		maxon::ScopedLock guard(_publishLock);
		return _drawing;
	}

	maxon::Int GetEvaluations() const { return _evaluations.Get(); }

	// Serialises the computations of this object's copies (see RegisterScatterObject).
	maxon::Spinlock& GetComputeLock() { return _computeLock; }

	virtual cinema::Bool Init(cinema::GeListNode* node, cinema::Bool isCloneInit) override
	{
		cinema::BaseList2D* const item = static_cast<cinema::BaseList2D*>(node);
		if (!item)
			return false;
		if (isCloneInit)
			return true;
		cinema::BaseContainer& data = item->GetDataInstanceRef();
		data.SetInt32(CYCLESSCATTER_MODE, CYCLESSCATTER_MODE_SURFACE);
		data.SetInt32(CYCLESSCATTER_COUNT, 1000);
		data.SetInt32(CYCLESSCATTER_SEED, 12345);
		data.SetFloat(CYCLESSCATTER_POISSON_RADIUS, 20.0);
		data.SetInt32(CYCLESSCATTER_POISSON_SAMPLES, 500);
		// Off, also for a scene saved before it existed: a Poisson distribution places until the surface is full.
		data.SetBool(CYCLESSCATTER_POISSON_LIMIT, false);
		data.SetInt32(CYCLESSCATTER_CHILD_ORDER, CYCLESSCATTER_CHILD_ORDER_RANDOM);
		data.SetFloat(CYCLESSCATTER_KEEP_AWAY, 0.0);
		data.SetBool(CYCLESSCATTER_REMOVE_COPIES, false);
		data.SetBool(CYCLESSCATTER_FILE_SEQUENCE, false);
		data.SetInt32(CYCLESSCATTER_FILE_FRAME_OFFSET, 0);
		// Upright, as grass, trees and rocks stand: the copies' Y is the up vector until Normal Align is raised.
		data.SetFloat(CYCLESSCATTER_NORMAL_ALIGN, 0.0);
		data.SetVector(CYCLESSCATTER_UP_VECTOR, cinema::Vector(0.0, 1.0, 0.0));
		data.SetFloat(CYCLESSCATTER_VERTEX_MAP_LIMIT, 0.0);
		data.SetFloat(CYCLESSCATTER_DENSITY_MIN, 0.0);
		data.SetFloat(CYCLESSCATTER_DENSITY_MAX, 1.0);
		data.SetFloat(CYCLESSCATTER_NORMAL_THRESHOLD, maxon::PI);
		// Vary by shader: what came in 0.3.0 starts at 0, or uniform for the scale, so that a scene saved
		// before, which reads these defaults, keeps its copies: along Y from 0 to the distance, the pitch from 0 to
		// the angle, one scale for the three axes.
		data.SetFloat(CYCLESSCATTER_POSITION_Y_MIN, 0.0);
		data.SetFloat(CYCLESSCATTER_POSITION_DISTANCE, 100.0);
		data.SetFloat(CYCLESSCATTER_POSITION_U_MIN, 0.0);
		data.SetFloat(CYCLESSCATTER_POSITION_U_MAX, 0.0);
		data.SetFloat(CYCLESSCATTER_POSITION_V_MIN, 0.0);
		data.SetFloat(CYCLESSCATTER_POSITION_V_MAX, 0.0);
		data.SetBool(CYCLESSCATTER_SCALE_UNIFORM, true);
		data.SetFloat(CYCLESSCATTER_SCALE_MIN, 0.5);
		data.SetFloat(CYCLESSCATTER_SCALE_MAX, 1.5);
		data.SetVector(CYCLESSCATTER_SCALE_MIN_AXES, cinema::Vector(0.5));
		data.SetVector(CYCLESSCATTER_SCALE_MAX_AXES, cinema::Vector(1.5));
		data.SetFloat(CYCLESSCATTER_ROTATION_H_MIN, 0.0);
		data.SetFloat(CYCLESSCATTER_ROTATION_H_MAX, 0.0);
		data.SetFloat(CYCLESSCATTER_ROTATION_P_MIN, 0.0);
		data.SetFloat(CYCLESSCATTER_ROTATION_ANGLE, maxon::PI05);
		data.SetFloat(CYCLESSCATTER_ROTATION_B_MIN, 0.0);
		data.SetFloat(CYCLESSCATTER_ROTATION_B_MAX, 0.0);
		data.SetData(CYCLESSCATTER_EFFECTORS, cinema::GeData(CUSTOMDATATYPE_INEXCLUDE_LIST, cinema::DEFAULTVALUE));
		data.SetData(CYCLESSCATTER_FIELDS, cinema::GeData(CUSTOMDATATYPE_FIELDLIST, cinema::DEFAULTVALUE));
		data.SetInt32(CYCLESSCATTER_FIELDS_AFFECT, CYCLESSCATTER_FIELDS_AFFECT_DENSITY);
		data.SetInt32(CYCLESSCATTER_DISPLAY, CYCLESSCATTER_DISPLAY_POINTS);
		data.SetFloat(CYCLESSCATTER_DISPLAY_RATE, 1.0);
		data.SetInt32(CYCLESSCATTER_DISPLAY_COLOR_MODE, CYCLESSCATTER_DISPLAY_COLOR_COPY);
		data.SetVector(CYCLESSCATTER_DISPLAY_COLOR, cinema::Vector(0.45, 0.8, 0.4));
		return true;
	}

	// What a distribution does not read is greyed: the Count but for Surface and Volume (and Poisson with its
	// limit on), the Poisson's settings but for it, the file but for the CSV mode (where the surface and
	// everything placed on it are greyed), what needs a surface's faces for Volume, a shader's range while it has
	// none, the display's settings while it draws nothing.
	virtual cinema::Bool GetDEnabling(const cinema::GeListNode* node, const cinema::DescID& id, const cinema::GeData& t_data,
		cinema::DESCFLAGS_ENABLE flags, const cinema::BaseContainer* itemdesc) const override
	{
		const cinema::BaseList2D* const item = static_cast<const cinema::BaseList2D*>(node);
		const maxon::Int32 parameter = id.GetDepth() > 0 ? id[0].id : 0;
		if (!item)
			return SUPER::GetDEnabling(node, id, t_data, flags, itemdesc);
		const cinema::BaseContainer& data = item->GetDataInstanceRef();
		const cinema::BaseDocument* const doc = item->GetDocument();
		const maxon::Int32 mode = data.GetInt32(CYCLESSCATTER_MODE);
		const maxon::Bool file = mode == CYCLESSCATTER_MODE_FILE;
		const maxon::Bool volume = mode == CYCLESSCATTER_MODE_VOLUME;
		const maxon::Bool poisson = mode == CYCLESSCATTER_MODE_POISSON;
		const auto linked = [&data, doc](maxon::Int32 link) { return data.GetLink(link, doc) != nullptr; };
		// (The spacing radius counts for every distribution over the surface: greyed only for a file, below.)
		switch (parameter)
		{
			case CYCLESSCATTER_COUNT: return mode == CYCLESSCATTER_MODE_SURFACE || volume || (poisson && data.GetBool(CYCLESSCATTER_POISSON_LIMIT));
			case CYCLESSCATTER_POISSON_RADIUS:
			case CYCLESSCATTER_POISSON_SAMPLES:
			case CYCLESSCATTER_POISSON_LIMIT: return poisson;
			case CYCLESSCATTER_FILE:
			case CYCLESSCATTER_FILE_SEQUENCE: return file;
			case CYCLESSCATTER_FILE_FRAME_OFFSET: return file && data.GetBool(CYCLESSCATTER_FILE_SEQUENCE);
			case CYCLESSCATTER_REMOVE_COPIES: return mode == CYCLESSCATTER_MODE_SURFACE || volume;
			// No faces under a copy inside a volume: no normal to align to or to judge a slope by, no vertex map.
			case CYCLESSCATTER_NORMAL_ALIGN:
			case CYCLESSCATTER_VERTEX_MAP:
			case CYCLESSCATTER_NORMAL_THRESHOLD: return !file && !volume;
			case CYCLESSCATTER_SURFACE:
			case CYCLESSCATTER_KEEP_AWAY:
			case CYCLESSCATTER_UP_VECTOR:
			case CYCLESSCATTER_DENSITY_SHADER:
			case CYCLESSCATTER_POSITION_SHADER:
			case CYCLESSCATTER_SCALE_SHADER:
			case CYCLESSCATTER_ROTATION_SHADER: return !file;
			case CYCLESSCATTER_VERTEX_MAP_LIMIT: return !file && !volume && linked(CYCLESSCATTER_VERTEX_MAP);
			case CYCLESSCATTER_DENSITY_MIN:
			case CYCLESSCATTER_DENSITY_MAX: return !file && linked(CYCLESSCATTER_DENSITY_SHADER);
			case CYCLESSCATTER_POSITION_DISTANCE:
			case CYCLESSCATTER_POSITION_Y_MIN:
			case CYCLESSCATTER_POSITION_U_MIN:
			case CYCLESSCATTER_POSITION_U_MAX:
			case CYCLESSCATTER_POSITION_V_MIN:
			case CYCLESSCATTER_POSITION_V_MAX: return !file && linked(CYCLESSCATTER_POSITION_SHADER);
			case CYCLESSCATTER_SCALE_UNIFORM: return !file && linked(CYCLESSCATTER_SCALE_SHADER);
			case CYCLESSCATTER_SCALE_MIN:
			case CYCLESSCATTER_SCALE_MAX: return !file && linked(CYCLESSCATTER_SCALE_SHADER) && data.GetBool(CYCLESSCATTER_SCALE_UNIFORM, true);
			case CYCLESSCATTER_SCALE_MIN_AXES:
			case CYCLESSCATTER_SCALE_MAX_AXES: return !file && linked(CYCLESSCATTER_SCALE_SHADER) && !data.GetBool(CYCLESSCATTER_SCALE_UNIFORM, true);
			case CYCLESSCATTER_ROTATION_ANGLE:
			case CYCLESSCATTER_ROTATION_H_MIN:
			case CYCLESSCATTER_ROTATION_H_MAX:
			case CYCLESSCATTER_ROTATION_P_MIN:
			case CYCLESSCATTER_ROTATION_B_MIN:
			case CYCLESSCATTER_ROTATION_B_MAX: return !file && linked(CYCLESSCATTER_ROTATION_SHADER);
			case CYCLESSCATTER_DISPLAY_RATE:
			case CYCLESSCATTER_DISPLAY_COLOR_MODE: return data.GetInt32(CYCLESSCATTER_DISPLAY) != CYCLESSCATTER_DISPLAY_NONE;
			case CYCLESSCATTER_DISPLAY_COLOR:
				return data.GetInt32(CYCLESSCATTER_DISPLAY) != CYCLESSCATTER_DISPLAY_NONE && data.GetInt32(CYCLESSCATTER_DISPLAY_COLOR_MODE) == CYCLESSCATTER_DISPLAY_COLOR_CUSTOM;
			default: break;
		}
		return SUPER::GetDEnabling(node, id, t_data, flags, itemdesc);
	}

	// The CSV file is an asset of the scene while the distribution reads it: "Save Project with Assets" and Team Render take
	// it along, of a sequence every file there is, numbered as a splat's (scene/splat_export.h). After the save only its
	// name is kept, which is then found next to the document or in its "tex" folder.
	virtual cinema::Bool Message(cinema::GeListNode* node, cinema::Int32 type, void* data) override
	{
		if (node && (type == MSG_GETALLASSETS || type == MSG_MULTI_CLEARSUGGESTEDFOLDER))
		{
			cinema::BaseObject* const op = static_cast<cinema::BaseObject*>(node);
			cinema::BaseContainer& values = op->GetDataInstanceRef();
			const cinema::Filename file = values.GetFilename(CYCLESSCATTER_FILE);
			if (values.GetInt32(CYCLESSCATTER_MODE, CYCLESSCATTER_MODE_SURFACE) == CYCLESSCATTER_MODE_FILE && file.IsPopulated() && !HasUrlScheme(file))
			{
				if (type == MSG_MULTI_CLEARSUGGESTEDFOLDER)
					values.SetFilename(CYCLESSCATTER_FILE, file.GetFile());
				else if (data)
					AddFileAssets(op, file, values.GetBool(CYCLESSCATTER_FILE_SEQUENCE), *static_cast<cinema::AssetData*>(data));
			}
		}
		return SUPER::Message(node, type, data);
	}

	virtual cinema::BaseObject* GetVirtualObjects(cinema::BaseObject* op, const cinema::HierarchyHelp* hh) override
	{
		// The children as polygon objects, cloned only when one of them changed (which also marks them as the
		// generator's input, so that Cinema 4D shows them no more): one entry per child.
		cinema::BaseObject* const first = op->GetDown();
		cinema::Bool childrenDirty = false;
		maxon::BaseArray<cinema::BaseObject*> clones;
		cinema::BaseObject* const hierarchy = first ? op->GetAndCheckHierarchyClone(hh, first, cinema::HIERARCHYCLONEFLAGS::ASPOLY, &childrenDirty, nullptr,
			maxon::LIMIT<maxon::Int>::MAX, &clones, false) : nullptr;
		_evaluations.SwapIncrement();
		// What the copies follow from outside the object (the surface, the effectors, ...). Looked at here: Cinema 4D
		// calls GetVirtualObjects at every evaluation, but never called CheckDirty for this object (measured: 0 calls
		// in 7 evaluations, 2027). The object does not implement GetAccessedObjects: with it, Cinema 4D called
		// GetVirtualObjects only when what it declared changed, and a surface below the scatter in the Object Manager,
		// evaluated after it, then never reached it (docs/reference/c4d-sdk.md, "The Cycles Scatter object").
		const maxon::UInt64 dependencies = ScatterDependencies(op, hh->GetDocument());
		// A change of the Display tab alone moves no copy: only what is drawn of them is made again. (Anything else
		// that marks the data as changed computes them again, also when every value is as it was: a file read anew.)
		maxon::Bool dataDirty = op->IsDirty(cinema::DIRTYFLAGS::DATA);
		if (dataDirty && _built)
		{
			cinema::BaseContainer computed;
			cinema::BaseContainer display;
			SplitSettings(op, computed, display);
			if (computed == _builtSettings && !(display == _builtDisplay))
			{
				dataDirty = false;
				_builtDisplay = display;
				iferr (Publish(op, GetResult()))
					dataDirty = true;
			}
		}
		// (The last child removed: nothing else may say so.)
		const maxon::Bool dirty = childrenDirty || (first == nullptr) != _cloneOfChild.IsEmpty() || op->CheckCache(hh) || dataDirty ||
			dependencies != _builtDependencies || !_built;
		if (!dirty)
			return hierarchy ? hierarchy : op->GetCache();
		_builtDependencies = dependencies;
		SplitSettings(op, _builtSettings, _builtDisplay);

		maxon::Bool cancelled = false;
		maxon::String problem;
		iferr (const maxon::Bool built = Build(op, hh, first, childrenDirty ? hierarchy : nullptr, clones))
			problem = FormatString("its copies could not be computed: @", err.GetMessage());
		else
			cancelled = !built;
		if (problem.IsPopulated())
		{
			ApplicationOutput("Cycles Render: Scatter \"@\": @", op->GetName(), problem);
			// The copies before are not those of the scene as it is now: none are shown, and the next change tries again.
			iferr (PublishFailure(op, problem))
				_built = false;
		}
		if (cancelled)
		{
			// Cinema 4D stopped the evaluation (a new value is coming): the copies before stay, and the next
			// evaluation computes them again.
			_built = false;
			cinema::BaseObject* const cache = op->GetCache();
			if (cache)
				return cache;
		}
		// The cache: an empty Null that draws nothing. The copies are no geometry in Cinema 4D (the viewport draws
		// them in Draw), and a new cache each time they are computed again moves the object's cache counter, which
		// is how the IPR sees that they changed.
		cinema::BaseObject* const null = cinema::BaseObject::Alloc(Onull);
		if (null)
			null->GetDataInstanceRef().SetInt32(NULLOBJECT_DISPLAY, NULLOBJECT_DISPLAY_NONE);
		return null;
	}

	virtual void GetDimension(const cinema::BaseObject* op, cinema::Vector* mp, cinema::Vector* rad) const override
	{
		// Switched off, it draws nothing and has no size of its own.
		const ScatterResultRef result = IsScatterSwitchedOn(op) ? GetResult() : ScatterResultRef();
		*mp = result ? (result->boundsLow + result->boundsHigh) * 0.5 : cinema::Vector(0.0);
		*rad = result ? (result->boundsHigh - result->boundsLow) * 0.5 : cinema::Vector(0.0);
	}

	virtual cinema::DRAWRESULT Draw(cinema::BaseObject* op, cinema::DRAWPASS drawpass, cinema::BaseDraw* bd, cinema::BaseDrawHelp* bh) override
	{
		if (drawpass != cinema::DRAWPASS::OBJECT)
			return SUPER::Draw(op, drawpass, bd, bh);
		const maxon::Int32 display = GetIntParameter(op, CYCLESSCATTER_DISPLAY, CYCLESSCATTER_DISPLAY_POINTS);
		// What is drawn is held for the whole call: the next one may be published meanwhile.
		const ScatterDrawingRef drawing = GetDrawing();
		if (display == CYCLESSCATTER_DISPLAY_NONE || !drawing || drawing->copies.IsEmpty() || !IsScatterSwitchedOn(op))
			return cinema::DRAWRESULT::SKIP;
		const ScatterResult& result = *drawing->result;
		const maxon::Bool custom = GetIntParameter(op, CYCLESSCATTER_DISPLAY_COLOR_MODE, CYCLESSCATTER_DISPLAY_COLOR_COPY) == CYCLESSCATTER_DISPLAY_COLOR_CUSTOM;
		const cinema::Vector customColor = GetVectorParameter(op, CYCLESSCATTER_DISPLAY_COLOR, cinema::Vector(0.45, 0.8, 0.4));
		bd->SetMatrix_Matrix(op, bh->GetMg());
		if (display == CYCLESSCATTER_DISPLAY_POINTS)
		{
			bd->SetPen(customColor, SET_PEN_USE_PROFILE_COLOR);
			bd->SetPointSize(3.0);
			// (At most SCATTER_MAX_COPIES points: the count fits an Int32.)
			bd->DrawPointArray(maxon::Int32(drawing->points.GetCount()), drawing->points.GetFirst(), custom ? nullptr : drawing->colors.GetFirst(), custom ? 0 : 3, nullptr);
			return cinema::DRAWRESULT::OK;
		}
		// Boxes: the bounds of the copy's source, turned and scaled as the copy; twelve lines each.
		for (const maxon::Int index : drawing->copies)
		{
			const cinema::Matrix& m = result.copies.matrices[index];
			const maxon::Int32 source = result.copies.sources[index];
			if (source < 0 || source >= result.sources.GetCount())
				continue;
			const ScatterSource& box = result.sources[source];
			bd->SetPen(custom ? customColor : ClampColor(result.copies.colors[index]), SET_PEN_USE_PROFILE_COLOR);
			cinema::Vector corner[8];
			for (maxon::Int c = 0; c < 8; ++c)
			{
				const cinema::Vector sign((c & 1) ? 1.0 : -1.0, (c & 2) ? 1.0 : -1.0, (c & 4) ? 1.0 : -1.0);
				corner[c] = m * (box.boxCenter + cinema::Vector(sign.x * box.boxRadius.x, sign.y * box.boxRadius.y, sign.z * box.boxRadius.z));
			}
			for (maxon::Int c = 0; c < 8; ++c)
			{
				for (maxon::Int bit = 1; bit < 8; bit <<= 1)
				{
					if ((c & bit) == 0)
						bd->DrawLine(corner[c], corner[c | bit], 0);
				}
			}
		}
		return cinema::DRAWRESULT::OK;
	}

private:
	static void AddFileAssets(cinema::BaseObject* op, const cinema::Filename& file, maxon::Bool sequence, cinema::AssetData& assets)
	{
		assets.Add(file, op, CYCLESSCATTER_FILE);
		if (!sequence)
			return;
		maxon::BaseArray<maxon::Int32> numbers;
		iferr (ListSplatSequence(file, op->GetDocument(), numbers))
			return;
		for (const maxon::Int32 number : numbers)
		{
			const cinema::Filename other = GetSplatSequenceFile(file, number);
			if (other.IsPopulated() && !(other == file))
				assets.Add(other, op, NOTOK);
		}
	}

	static cinema::Vector ClampColor(const cinema::Vector& c)
	{
		return cinema::Vector(maxon::Clamp01(c.x), maxon::Clamp01(c.y), maxon::Clamp01(c.z));
	}

	// Computes everything again into a new result and publishes it. @p hierarchy: a new clone of the children (a
	// Null holding one clone per child, @p clones), which the object keeps; null: the children did not change, and
	// the clones made before serve, unless there are none yet (a copy of the object, as in a render document), when
	// they are made here. Only the thread that evaluates the document calls it.
	// @return  False when Cinema 4D asked the evaluating thread to stop before the copies were computed: nothing
	//          was published.
	maxon::Result<maxon::Bool> Build(cinema::BaseObject* op, const cinema::HierarchyHelp* hh, cinema::BaseObject* first, cinema::BaseObject* hierarchy,
		const maxon::BaseArray<cinema::BaseObject*>& clones)
	{
		iferr_scope;
		maxon::Int childCount = 0;
		for (const cinema::BaseObject* child = first; child; child = child->GetNext())
			++childCount;

		// The clones: a new root, or none. A result published before keeps the old root alive while it is read.
		if (hierarchy)
		{
			_cloneRoot = NewObj(ScatterCloneRoot) iferr_return;
			_cloneRoot->root = hierarchy;
			_cloneOfChild.Reset();
			for (cinema::BaseObject* const clone : clones)
			{
				_cloneOfChild.Append(clone) iferr_return;
			}
		}
		else if (!first)
		{
			_cloneRoot = nullptr;
			_cloneOfChild.Reset();
		}
		else if (!_cloneRoot || _cloneOfChild.GetCount() != childCount)
		{
			_cloneRoot = nullptr;
			_cloneOfChild.Reset();
			maxon::StrongRef<ScatterCloneRoot> root = NewObj(ScatterCloneRoot) iferr_return;
			root->root = cinema::BaseObject::Alloc(Onull);
			if (!root->root)
				return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
			for (cinema::BaseObject* child = first; child; child = child->GetNext())
			{
				cinema::BaseObject* const clone = op->GetHierarchyClone(hh, child, cinema::HIERARCHYCLONEFLAGS::ASPOLY, nullptr, nullptr);
				if (clone)
					clone->InsertUnderLast(root->root);
				_cloneOfChild.Append(clone) iferr_return;
			}
			_cloneRoot = std::move(root);
		}

		// The sources: the children but lights and cameras, each with its clone.
		maxon::StrongRef<ScatterResult> result = NewObj(ScatterResult) iferr_return;
		result->cloneRoot = _cloneRoot;
		maxon::Int position = 0;
		for (const cinema::BaseObject* child = first; child; child = child->GetNext(), ++position)
		{
			if (IsNotScattered(child))
			{
				result->skipped.Append(maxon::String(child->GetName())) iferr_return;
				continue;
			}
			const cinema::BaseObject* clone = position < _cloneOfChild.GetCount() ? _cloneOfChild[position] : nullptr;
			if (!clone && child->GetType() == ID_PROXY_OBJECT)
			{
				// A Cycles Proxy has no polygons to clone (measured: no clone comes back for it): a plain copy of
				// the object stands for it, from which the exporter reads its file and what it shows.
				cinema::BaseObject* copy = static_cast<cinema::BaseObject*>(child->GetClone(cinema::COPYFLAGS::NO_HIERARCHY, nullptr));
				if (copy)
				{
					iferr (result->proxyCopies.Append(copy))
					{
						cinema::BaseObject::Free(copy);
						return err;
					}
				}
				clone = copy;
			}
			if (!clone)
				continue;
			ScatterSource source;
			source.clone = clone;
			source.guid = child->GetGUID();
			source.name = child->GetName();
			cinema::Vector low(0.0);
			cinema::Vector high(0.0);
			maxon::Bool any = false;
			// The clone's own matrix is the child's place below the scatter, which a copy replaces.
			if (clone->GetType() == ID_PROXY_OBJECT)
			{
				// The box a proxy is drawn as (scene/proxy_export.h).
				cinema::Vector centre;
				cinema::Vector radius;
				GetProxyBox(clone, hh->GetDocument(), centre, radius);
				low = centre - radius;
				high = centre + radius;
				any = true;
			}
			else if (clone->GetType() == Opolygon)
			{
				cinema::Vector cloneLow(0.0);
				cinema::Vector cloneHigh(0.0);
				const cinema::PolygonObject* const mesh = static_cast<const cinema::PolygonObject*>(clone);
				const cinema::Vector* const points = mesh->GetPointR();
				for (maxon::Int32 i = 0; points && i < mesh->GetPointCount(); ++i)
				{
					cloneLow = any ? cinema::Vector(maxon::Min(cloneLow.x, points[i].x), maxon::Min(cloneLow.y, points[i].y), maxon::Min(cloneLow.z, points[i].z)) : points[i];
					cloneHigh = any ? cinema::Vector(maxon::Max(cloneHigh.x, points[i].x), maxon::Max(cloneHigh.y, points[i].y), maxon::Max(cloneHigh.z, points[i].z)) : points[i];
					any = true;
				}
				low = cloneLow;
				high = cloneHigh;
			}
			GrowBounds(clone->GetDown(), cinema::Matrix(), low, high, any);
			source.boxCenter = (low + high) * 0.5;
			source.boxRadius = (high - low) * 0.5;
			result->sources.Append(std::move(source)) iferr_return;
		}

		{
			// One computation of this object's copies at a time (the exporter may compute them on the main thread).
			const ComputeGuard guard(_computeLock, hh->GetThread());
			if (!guard.IsHeld())
				return false;
			ComputeScatter(op, hh->GetDocument(), result->sources.GetCount(), hh->GetThread(), result->copies, result->stats, result->warnings) iferr_return;
		}
		if (result->stats.cancelled)
			return false;
		result->dependencies = _builtDependencies;
		result->builds = ++_builds;
		MeasureBounds(*result);
		ScatterResultRef computed;
		computed = std::move(result);
		Publish(op, computed) iferr_return;
		_built = true;
		return true;
	}

	// Publishes a result without copies that says @p problem, as the answer to what was to be computed. Kept until
	// something the copies follow from changes.
	maxon::Result<void> PublishFailure(const cinema::BaseObject* op, const maxon::String& problem)
	{
		iferr_scope;
		maxon::StrongRef<ScatterResult> result = NewObj(ScatterResult) iferr_return;
		result->warnings.Append(problem) iferr_return;
		result->dependencies = _builtDependencies;
		result->builds = ++_builds;
		ScatterResultRef failed;
		failed = std::move(result);
		Publish(op, failed) iferr_return;
		_built = true;
		return maxon::OK;
	}

	// The bounds of the copies: each a cube of the largest source's half diagonal, scaled as the copy, around its place.
	static void MeasureBounds(ScatterResult& result)
	{
		const ScatterCopies& copies = result.copies;
		maxon::Float64 radius = 0.0;
		for (const ScatterSource& source : result.sources)
			radius = maxon::Max(radius, source.boxRadius.GetLength());
		for (maxon::Int i = 0; i < copies.matrices.GetCount(); ++i)
		{
			const cinema::Vector p = copies.matrices[i].off;
			const maxon::Float64 size = radius * maxon::Max(copies.matrices[i].sqmat.v1.GetLength(), maxon::Max(copies.matrices[i].sqmat.v2.GetLength(), copies.matrices[i].sqmat.v3.GetLength()));
			const cinema::Vector low = p - cinema::Vector(size);
			const cinema::Vector high = p + cinema::Vector(size);
			result.boundsLow = i == 0 ? low : cinema::Vector(maxon::Min(result.boundsLow.x, low.x), maxon::Min(result.boundsLow.y, low.y), maxon::Min(result.boundsLow.z, low.z));
			result.boundsHigh = i == 0 ? high : cinema::Vector(maxon::Max(result.boundsHigh.x, high.x), maxon::Max(result.boundsHigh.y, high.y), maxon::Max(result.boundsHigh.z, high.z));
		}
	}

	// Publishes @p result with what Draw needs of it: the copies drawn (the display rate's share, spread evenly over all
	// of them: copy i is drawn when the fraction of i times the golden ratio is below the rate), their places and colours.
	maxon::Result<void> Publish(const cinema::BaseObject* op, const ScatterResultRef& result)
	{
		iferr_scope;
		maxon::StrongRef<ScatterDrawing> drawing = NewObj(ScatterDrawing) iferr_return;
		drawing->result = result;
		const maxon::Float64 rate = maxon::Clamp01(GetFloatParameter(op, CYCLESSCATTER_DISPLAY_RATE, 1.0));
		const ScatterCopies& copies = result->copies;
		for (maxon::Int i = 0; i < copies.matrices.GetCount(); ++i)
		{
			const maxon::Float64 spread = maxon::Float64(i) * 0.6180339887498949;
			if (rate < 1.0 && spread - maxon::Floor(spread) >= rate)
				continue;
			drawing->copies.Append(i) iferr_return;
			drawing->points.Append(cinema::Vector32(copies.matrices[i].off)) iferr_return;
			const cinema::Vector c = ClampColor(copies.colors[i]);
			drawing->colors.Append(maxon::Float32(c.x)) iferr_return;
			drawing->colors.Append(maxon::Float32(c.y)) iferr_return;
			drawing->colors.Append(maxon::Float32(c.z)) iferr_return;
		}
		maxon::ScopedLock guard(_publishLock);
		_published = result;
		_drawing = std::move(drawing);
		return maxon::OK;
	}

	// Written and read by the evaluating thread only.
	maxon::StrongRef<ScatterCloneRoot> _cloneRoot;              ///< the clones of the children (shared with the results made from them)
	maxon::BaseArray<cinema::BaseObject*> _cloneOfChild;        ///< per child, its clone in _cloneRoot (null: none)
	maxon::UInt64 _builtDependencies = 0;     ///< what the copies were computed from
	cinema::BaseContainer _builtSettings;     ///< the object's data they were computed from (SplitSettings)
	cinema::BaseContainer _builtDisplay;      ///< the Display tab's values at the last look
	maxon::Bool _built = false;
	maxon::Int _builds = 0;
	// Shared between threads.
	mutable maxon::Spinlock _publishLock;     ///< guards _published and _drawing (held only to copy the references)
	ScatterResultRef _published;              ///< the last result computed in full
	ScatterDrawingRef _drawing;               ///< what the viewport draws of it
	maxon::Spinlock _computeLock;             ///< held while the copies are computed (ComputeScatter)
	maxon::AtomicInt _evaluations;
};

static ScatterObject* GetScatterData(const cinema::BaseObject* scatter)
{
	if (!scatter || scatter->GetType() != ID_SCATTER_OBJECT)
		return nullptr;
	return const_cast<ScatterObject*>(scatter->GetNodeData<ScatterObject>());
}

ScatterResultRef GetScatterResult(const cinema::BaseObject* scatter)
{
	const ScatterObject* const data = GetScatterData(scatter);
	return data ? data->GetResult() : ScatterResultRef();
}

maxon::Int GetScatterEvaluations(const cinema::BaseObject* scatter)
{
	const ScatterObject* const data = GetScatterData(scatter);
	return data ? data->GetEvaluations() : 0;
}

maxon::Result<const ScatterCopies*> GetCurrentScatterCopies(cinema::BaseObject* scatter, const cinema::BaseDocument* doc, const ScatterResult& result,
	ScatterCopies& fresh, maxon::BaseArray<maxon::String>& warnings)
{
	iferr_scope;
	ScatterObject* const data = GetScatterData(scatter);
	if (!data || ScatterDependencies(scatter, doc) == result.dependencies)
		return &result.copies;
	// Never waits: while another thread computes this object's copies (Cinema 4D's drawing thread evaluating the
	// document) the last whole result serves. That computation ends with a new cache, which the IPR sees as a
	// change of the object and exports again. (Waiting could hold the main thread for seconds, and for good if the
	// computation needed something the main thread holds, such as Python's lock for a Python effector.)
	maxon::Spinlock& lock = data->GetComputeLock();
	if (!lock.AttemptLock())
		return &result.copies;
	finally { lock.Unlock(); };
	ScatterStats stats;
	ComputeScatter(scatter, doc, result.sources.GetCount(), nullptr, fresh, stats, warnings) iferr_return;
	return &fresh;
}

cinema::Bool RegisterScatterObject()
{
	// An icon of its own (tools/make_icons.py, scatter_object): the plugin's hexagon with strewn stones.
	cinema::BaseBitmap* icon = cinema::BaseBitmap::Alloc();
	if (icon && icon->Init(cinema::GeGetPluginResourcePath() + cinema::Filename("icons"_s) + cinema::Filename("scatter_object.png"_s)) != cinema::IMAGERESULT::OK)
		cinema::BaseBitmap::Free(icon);
	// A generator whose children are its input, as MoGraph's Cloner: they are hidden and it has the green check.
	const cinema::Bool registered = cinema::RegisterObjectPlugin(ID_SCATTER_OBJECT, cinema::GeLoadString(IDS_SCATTER_OBJECT_NAME), OBJECT_GENERATOR | OBJECT_INPUT | PLUGINFLAG_HIDEPLUGINMENU,
		ScatterObject::Alloc, "Ocyclesscatter"_s, icon, 0, cinema::OBJECTCATEGORY::GENERATOR);
	cinema::BaseBitmap::Free(icon);
	return registered;
}

} // namespace cyclesrender
