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

maxon::Bool IsOctaneScatter(const cinema::BaseObject* op)
{
	return op && op->GetType() == OCTANE_SCATTER_OBJECT;
}

// Two keys as one, as the walk mixes them (scene_exporter.cpp, MixKeys).
static maxon::UInt64 MixKey(maxon::UInt64 a, maxon::UInt64 b)
{
	const maxon::UInt64 hash = (a ^ (b + 0x9E3779B97F4A7C15ull + (a << 6) + (a >> 2))) * 0xFF51AFD7ED558CCDull;
	return hash ^ (hash >> 33);
}

// A place as a key, to a hundredth of a document unit (the copies of one Scatter lie farther apart than that; measured, the cache's
// instances and the data agree to 1e-6).
static maxon::UInt64 PlaceKey(const cinema::Vector& p)
{
	const maxon::Int64 x = maxon::Int64(maxon::Floor(p.x * 100.0 + 0.5));
	const maxon::Int64 y = maxon::Int64(maxon::Floor(p.y * 100.0 + 0.5));
	const maxon::Int64 z = maxon::Int64(maxon::Floor(p.z * 100.0 + 0.5));
	return MixKey(MixKey(maxon::UInt64(x), maxon::UInt64(y)), maxon::UInt64(z));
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
	maxon::HashMap<maxon::UInt64, maxon::Int> shown;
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
					shown.Insert(PlaceKey((root * instance->GetMl()).off), k) iferr_return;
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
			const auto* const known = shown.Find(PlaceKey((scatterMg * matrixArray[i]).off));
			if (known)
			{
				child = known->GetValue();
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
			? FormatString("which of its @ children each copy shows is not in its MoGraph data, only in the instances of its display \"Object\" "
				"(which it is not set to); the children take turns, where Octane picks one per copy itself.", childCount)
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
	if (inherited.instanceSet != NOTOK)
	{
		_notes.Append(FormatString("Scatter \"@\": an Octane Scatter inside a multi-instance is not exported.", name)) iferr_return;
		return maxon::OK;
	}
	if (inherited.instanceDepth >= INSTANCE_DEPTH_MAXIMUM || !op->GetDeformMode())
		return maxon::OK;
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
