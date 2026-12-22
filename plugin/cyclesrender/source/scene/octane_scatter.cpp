// SPDX-License-Identifier: Apache-2.0
// OctaneRender's Scatter object (octane_scatter.h): its copies read from its MoGraph data, and the exporter's walk of them
// (SceneExporter::WalkOctaneScatter), which instances the Scatter's children on the copies as WalkScatter does a Cycles Scatter's.

#include "c4d.h"
#include "c4d_baseeffectordata.h"
#include "lib_instanceobject.h"
#include "maxon/hashmap.h"

#include "octane_ids.h"
#include "octane_scatter.h"
#include "parameters.h"
#include "scene_exporter.h"

namespace cyclesrender
{

// Two keys as one, as the walk mixes them (scene_exporter.cpp, MixKeys).
static maxon::UInt64 MixKey(maxon::UInt64 a, maxon::UInt64 b)
{
	const maxon::UInt64 hash = (a ^ (b + 0x9E3779B97F4A7C15ull + (a << 6) + (a >> 2))) * 0xFF51AFD7ED558CCDull;
	return hash ^ (hash >> 33);
}

// The places of a Scatter's display instances lie in cells of a hundredth of a document unit, which is also how far a copy may lie
// from its instance (measured, the two agree to 1e-6).
static const maxon::Float64 PLACE_CELL = 0.01;

// One render instance of the display "Object": where it stands and which child it shows.
struct ShownInstance
{
	cinema::Vector place;
	maxon::Int child = 0;
	maxon::Int next = NOTOK;        // the instance put into the same cell before it
	maxon::Bool taken = false;      // a copy was matched to it
};

// The key of the cell @p x, @p y, @p z (whole numbers) from the one @p p lies in.
static maxon::UInt64 CellKey(const cinema::Vector& p, maxon::Int64 x, maxon::Int64 y, maxon::Int64 z)
{
	const maxon::Int64 cx = maxon::Int64(maxon::Floor(p.x / PLACE_CELL)) + x;
	const maxon::Int64 cy = maxon::Int64(maxon::Floor(p.y / PLACE_CELL)) + y;
	const maxon::Int64 cz = maxon::Int64(maxon::Floor(p.z / PLACE_CELL)) + z;
	return MixKey(MixKey(maxon::UInt64(cx), maxon::UInt64(cy)), maxon::UInt64(cz));
}

// The instance nearest to @p p within PLACE_CELL, or NOTOK: one no copy was matched to yet, else a taken one. The cells around are
// looked into as well, since two places that agree may lie to either side of a cell's edge; and it is the nearest that counts, since
// copies may lie closer together than a cell is wide (a centimetre in a document in metres).
static maxon::Int NearestInstance(const maxon::HashMap<maxon::UInt64, maxon::Int>& cells, const maxon::BaseArray<ShownInstance>& instances, const cinema::Vector& p)
{
	maxon::Int nearest[2] = { NOTOK, NOTOK };                        // free ones, taken ones
	maxon::Float64 distance[2] = { PLACE_CELL, PLACE_CELL };
	for (maxon::Int64 x = -1; x <= 1; ++x)
	{
		for (maxon::Int64 y = -1; y <= 1; ++y)
		{
			for (maxon::Int64 z = -1; z <= 1; ++z)
			{
				const maxon::Int* const head = cells.FindValue(CellKey(p, x, y, z));
				for (maxon::Int i = head ? *head : maxon::Int(NOTOK); i != NOTOK; i = instances[i].next)
				{
					const maxon::Int kind = instances[i].taken ? 1 : 0;
					const maxon::Float64 away = (instances[i].place - p).GetLength();
					if (away <= distance[kind])
					{
						distance[kind] = away;
						nearest[kind] = i;
					}
				}
			}
		}
	}
	return nearest[0] != NOTOK ? nearest[0] : nearest[1];
}

maxon::Result<void> ReadOctaneScatterCopies(cinema::BaseObject* scatter, const maxon::BaseArray<cinema::BaseObject*>& children, OctaneScatterCopies& copies)
{
	iferr_scope;
	const maxon::Int childCount = children.GetCount();
	for (maxon::Int k = 0; k < childCount; ++k)
	{
		copies.matrices.Append() iferr_return;
		copies.colors.Append() iferr_return;
		copies.indices.Append() iferr_return;
	}
	if (!scatter || childCount == 0)
		return maxon::OK;
	cinema::BaseTag* const tag = scatter->GetTag(ID_MOTAGDATA);
	cinema::GetMoDataMessage message;
	if (!tag || !tag->Message(MSG_GET_MODATA, &message) || !message.modata)
		return maxon::OK;
	cinema::MoData* const data = message.modata;
	const maxon::Int count = data->GetCount();
	const cinema::MDArray<cinema::Matrix> matrixArray = data->GetMatrixArray(cinema::MODATA_MATRIX);
	const cinema::MDArray<maxon::Int32> flagArray = data->GetLongArray(cinema::MODATA_FLAGS);
	const cinema::MDArray<cinema::Vector> colorArray = data->GetVectorArray(cinema::MODATA_COLOR);
	if (count == 0 || !matrixArray)
		return maxon::OK;

	// Which child each copy shows, from the instances of the display "Object" by their places (the Scatter's matrix times the copy's).
	maxon::BaseArray<ShownInstance> shown;
	maxon::HashMap<maxon::UInt64, maxon::Int> cells;   // the instance put into a cell last
	if (childCount > 1)
	{
		const cinema::BaseObject* const cache = scatter->GetCache();
		cinema::BaseDocument* const doc = scatter->GetDocument();
		const cinema::Matrix root = cache ? cache->GetMl() : cinema::Matrix();
		for (const cinema::BaseObject* instance = cache ? cache->GetDown() : nullptr; instance; instance = instance->GetNext())
		{
			if (instance->GetType() != Oinstance)
				continue;
			const cinema::BaseObject* const reference = static_cast<const cinema::InstanceObject*>(instance)->GetReferenceObject(doc);
			for (maxon::Int k = 0; k < childCount; ++k)
			{
				if (children[k] == reference)
				{
					ShownInstance one;
					one.place = (root * instance->GetMl()).off;
					one.child = k;
					const maxon::UInt64 cell = CellKey(one.place, 0, 0, 0);
					if (const maxon::Int* const before = cells.FindValue(cell))
						one.next = *before;
					shown.Append(one) iferr_return;
					cells.Insert(cell, shown.GetCount() - 1) iferr_return;
					break;
				}
			}
		}
	}
	const cinema::Matrix scatterMg = scatter->GetMg();
	maxon::Int unmatched = 0;
	maxon::Int turn = 0;
	for (maxon::Int i = 0; i < count; ++i)
	{
		const maxon::Int32 flags = flagArray ? flagArray[i] : maxon::Int32(MOGENFLAG_CLONE_ON);
		if (!(flags & MOGENFLAG_CLONE_ON) || (flags & MOGENFLAG_DISABLE))
			continue;
		maxon::Int child = 0;
		if (childCount > 1)
		{
			const maxon::Int known = NearestInstance(cells, shown, (scatterMg * matrixArray[i]).off);
			if (known != NOTOK)
			{
				child = shown[known].child;
				shown[known].taken = true;
			}
			else
			{
				child = turn % childCount;
				++unmatched;
			}
			++turn;
		}
		copies.matrices[child].Append(matrixArray[i]) iferr_return;
		const cinema::Vector color = colorArray ? colorArray[i] : cinema::Vector(1.0);
		copies.colors[child].Append(maxon::Color64(color.x, color.y, color.z)) iferr_return;
		copies.indices[child].Append(maxon::Int32(i)) iferr_return;
		++copies.count;
	}
	if (unmatched > 0)
	{
		copies.notes.Append(shown.IsEmpty()
			? FormatString(GetIntParameter(scatter, INSTANCER_DISP_TYPE, NOTOK) == INSTANCER_DISP_TYPE_OBJECT
				? "which of its @ children each copy shows is not in its MoGraph data, only in the instances of its display \"Object\", which it has not built; the children take "
					"turns, where Octane picks one per copy itself."_s
				: "which of its @ children each copy shows is not in its MoGraph data, only in the instances of its display \"Object\" "
					"(which it is not set to); the children take turns, where Octane picks one per copy itself."_s, childCount)
			: FormatString("which child @ of its copies show is not in its display's instances; those copies take turns.", unmatched)) iferr_return;
	}
	return maxon::OK;
}

maxon::Result<void> SceneExporter::WalkOctaneScatter(cinema::BaseObject* op, const Inherited& inherited, const maxon::String& path, maxon::UInt64 key)
{
	iferr_scope;
	const maxon::String name = op->GetName();
	// Its copies follow from other objects (the surface, the effectors) that a step of the IPR does not look at: only a whole export
	// writes them right, as a Cycles Scatter's.
	NoteFixed(inherited.ownerObject) iferr_return;
	if (!op->GetDeformMode())
		return maxon::OK;   // switched off by its green check: nothing of it renders, and nothing is said
	if (inherited.instanceSet != NOTOK)
	{
		_notes.Append(FormatString("Scatter \"@\": an Octane Scatter inside a multi-instance is not exported.", name)) iferr_return;
		return maxon::OK;
	}
	if (inherited.instanceDepth >= INSTANCE_DEPTH_MAXIMUM)
	{
		_notes.Append(FormatString("Scatter \"@\": instances of instances are followed @ deep; this one lies deeper and is left out.", name,
			maxon::Int(INSTANCE_DEPTH_MAXIMUM))) iferr_return;
		return maxon::OK;
	}
	maxon::BaseArray<cinema::BaseObject*> children;
	for (cinema::BaseObject* child = op->GetDown(); child; child = child->GetNext())
	{
		children.Append(child) iferr_return;
	}
	if (children.IsEmpty())
		return maxon::OK;

	OctaneScatterCopies copies;
	ReadOctaneScatterCopies(op, children, copies) iferr_return;
	for (const maxon::String& note : copies.notes)
	{
		_notes.Append(FormatString("Scatter \"@\": @", name, note)) iferr_return;
	}
	if (copies.count == 0)
	{
		const maxon::Int32 distribution = GetIntParameter(op, INSTANCER_DISTR_TYPE, INSTANCER_DISTR_VERTEX);
		_notes.Append(FormatString("Scatter \"@\": its MoGraph data holds no copies (distribution @); it renders nothing.", name, distribution)) iferr_return;
		return maxon::OK;
	}

	// Each child walked once, its axis at each copy that shows it (its own matrix left out, as Octane does: measured with a child
	// moved and scaled); the copies' MoGraph colours and indices as a Cloner's.
	for (maxon::Int k = 0; k < children.GetCount(); ++k)
	{
		if (copies.matrices[k].IsEmpty())
			continue;
		maxon::BaseArray<cinema::Matrix>* matrices = NewObj(maxon::BaseArray<cinema::Matrix>) iferr_return;
		iferr (_ownedMatrices.Append(matrices))
		{
			DeleteObj(matrices);
			return err;
		}
		maxon::BaseArray<maxon::Color64>* colors = NewObj(maxon::BaseArray<maxon::Color64>) iferr_return;
		iferr (_ownedColors.Append(colors))
		{
			DeleteObj(colors);
			return err;
		}
		maxon::BaseArray<maxon::Int32>* indices = NewObj(maxon::BaseArray<maxon::Int32>) iferr_return;
		iferr (_ownedIndices.Append(indices))
		{
			DeleteObj(indices);
			return err;
		}
		*matrices = std::move(copies.matrices[k]);
		*colors = std::move(copies.colors[k]);
		*indices = std::move(copies.indices[k]);

		InstanceSet set;
		set.matrices = matrices;
		set.colors = colors;
		set.source = op;
		set.indices = indices;
		_instanceSets.Append(set) iferr_return;
		Inherited forChild = inherited;
		forChild.instanceSet = _instanceSets.GetCount() - 1;
		forChild.followable = false;
		forChild.hasColor = false;
		forChild.element = ElementRef();
		forChild.clones = nullptr;
		forChild.forceVisible = false;
		++forChild.instanceDepth;
		// A change below the child makes the copies anew in the IPR's next whole export.
		NoteReference(inherited.ownerObject, children[k]) iferr_return;
		// Keyed by the Scatter's key, the child's GUID and its place among the children, so that its items keep their ids from one
		// export to the next.
		Walk(children[k], cinema::Matrix(), forChild, path, true, MixKey(MixKey(key, children[k]->GetGUID()), maxon::UInt64(k + 1)), true) iferr_return;
	}
	return maxon::OK;
}

} // namespace cyclesrender
