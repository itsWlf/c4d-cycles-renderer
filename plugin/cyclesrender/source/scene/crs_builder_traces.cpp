// SPDX-License-Identifier: Apache-2.0
// The trace sets of a Cycles Render Scene (its `trace_sets` item; protocol/protocol.md, "Trace sets") as the Trace Sets tab of
// Cycles Object tags, one on each object that does not see others (crs_builder_impl.h).

#include "c4d.h"
#include "customgui_inexclude.h"
#include "ocycleslight.h"
#include "tcyclesobject.h"

#include "../ids.h"
#include "../sdk_compat.h"
#include "crs_builder_impl.h"
#include "parameters.h"

namespace cyclesrender
{

// What one object does not see, or, of the kinds in `only`, all that it sees.
struct CrsTraceAsker
{
	cinema::BaseObject* op = nullptr;
	maxon::HashMap<cinema::BaseObject*, maxon::Int32> hidden;     // object: kinds
	maxon::HashMap<cinema::BaseObject*, maxon::Int32> seen;
	maxon::Int32 only = 0;
};

// The switches of an object in the tab's list (tcyclesobject.h, CYCLESOBJECT_TRACE_OBJECTS).
static const maxon::Int32 TRACE_HIERARCHY = 32;
static const maxon::Int32 TRACE_KIND_COUNT = 5;
static const maxon::Char* const TRACE_KINDS[TRACE_KIND_COUNT] = { "glossy", "transmission", "diffuse", "shadow", "environment_shadow" };

static maxon::Result<void> AddKinds(maxon::HashMap<cinema::BaseObject*, maxon::Int32>& to, cinema::BaseObject* op, maxon::Int32 kinds)
{
	iferr_scope;
	const maxon::Int32* const known = to.FindValue(op);
	to.Insert(op, (known ? *known : 0) | kinds) iferr_return;
	return maxon::OK;
}

// The tab of the object's tag, switched on, with this list.
static maxon::Bool SetTraceTab(cinema::BaseObject* op, maxon::Bool include, const maxon::HashMap<cinema::BaseObject*, maxon::Int32>* entries)
{
	cinema::BaseTag* tag = op->GetTag(ID_OBJECT_TAG);
	if (!tag)
		tag = op->MakeTag(ID_OBJECT_TAG);
	if (!tag)
		return false;
	cinema::GeData data(CUSTOMDATATYPE_INEXCLUDE_LIST, cinema::DEFAULTVALUE);
	cinema::InExcludeData* const list = data.GetCustomDataTypeWritable<cinema::InExcludeData>();
	if (list && entries)
	{
		for (const auto& entry : *entries)
		{
			// (A null stands for the copies or the group below it; an object of Blender's for itself alone.)
			cinema::BaseObject* const object = entry.GetKey();
			list->InsertObject(object, entry.GetValue() | (object->GetType() == Onull ? TRACE_HIERARCHY : 0));
		}
	}
	tag->SetParameter(ConstDescIDLevel(CYCLESOBJECT_TRACE_ENABLE), true, cinema::DESCFLAGS_SET::NONE);
	tag->SetParameter(ConstDescIDLevel(CYCLESOBJECT_TRACE_MODE), include ? CYCLESOBJECT_TRACE_MODE_INCLUDE : CYCLESOBJECT_TRACE_MODE_EXCLUDE, cinema::DESCFLAGS_SET::NONE);
	tag->SetParameter(ConstDescIDLevel(CYCLESOBJECT_TRACE_OBJECTS), data, cinema::DESCFLAGS_SET::NONE);
	return true;
}

maxon::Result<void> CrsBuilder::TraceSets()
{
	iferr_scope;
	if (_traceSets == NOTOK)
		return maxon::OK;

	// Everything a set can speak of.
	maxon::BaseArray<cinema::BaseObject*> all;
	for (const auto& entry : _objects)
	{
		cinema::BaseObject* const op = entry.GetValue();
		const maxon::Int32 type = op->GetType();
		if (type != Onull && type != Ocamera && type != ID_LIGHT_OBJECT)
		{
			all.Append(op) iferr_return;
		}
	}
	maxon::Int missing = 0;
	const auto read = [this, &missing](maxon::Int spec, maxon::Bool& allBut, maxon::BaseArray<cinema::BaseObject*>& objects) -> maxon::Result<void>
	{
		iferr_scope;
		allBut = Text(spec, "mode") == "EXCLUDE"_s;
		const maxon::Int list = Member(spec, "objects");
		for (maxon::Int entry = _tree.First(list); entry != NOTOK; entry = _tree.Next(entry))
		{
			cinema::BaseObject** const found = _objects.FindValue(_tree.Text(entry));
			if (!found)
			{
				++missing;
				continue;
			}
			objects.Append(*found) iferr_return;
		}
		return maxon::OK;
	};

	maxon::BaseArray<CrsTraceAsker> askers;
	maxon::HashMap<cinema::BaseObject*, maxon::Int> index;
	const maxon::Int sets = Member(_traceSets, "sets");
	for (maxon::Int set = _tree.First(sets); set != NOTOK; set = _tree.Next(set))
	{
		maxon::BaseArray<cinema::BaseObject*> asking;
		maxon::BaseArray<cinema::BaseObject*> hidden;
		maxon::Bool allAsk = false;
		maxon::Bool allHidden = false;
		read(Member(set, "objects"), allAsk, asking) iferr_return;
		read(Member(set, "hidden"), allHidden, hidden) iferr_return;
		maxon::Int32 kinds = 0;
		const maxon::Int rays = Member(set, "rays");
		for (maxon::Int entry = _tree.First(rays); entry != NOTOK; entry = _tree.Next(entry))
		{
			for (maxon::Int32 kind = 0; kind < TRACE_KIND_COUNT; ++kind)
			{
				if (_tree.Text(entry) == maxon::String(TRACE_KINDS[kind]))
					kinds |= 1 << kind;
			}
		}
		if (allAsk)
		{
			// A list says what one object does not see: everybody but the listed gets one.
			maxon::BaseArray<cinema::BaseObject*> others;
			for (cinema::BaseObject* const op : all)
			{
				if (!asking.Contains(op))
				{
					others.Append(op) iferr_return;
				}
			}
			asking = std::move(others);
		}
		for (cinema::BaseObject* const op : asking)
		{
			if (!index.Find(op))
			{
				CrsTraceAsker asker;
				asker.op = op;
				askers.Append(std::move(asker)) iferr_return;
				index.Insert(op, askers.GetCount() - 1) iferr_return;
			}
			CrsTraceAsker& asker = askers[*index.FindValue(op)];
			if (allHidden)
				asker.only |= kinds;
			for (cinema::BaseObject* const other : hidden)
			{
				if (other != op)
				{
					AddKinds(allHidden ? asker.seen : asker.hidden, other, kinds) iferr_return;
				}
			}
		}
	}

	for (CrsTraceAsker& asker : askers)
	{
		maxon::Bool include = asker.only != 0;
		if (include && !asker.hidden.IsEmpty())
		{
			// One list has one mode: what is seen alone, said as what is not seen.
			for (cinema::BaseObject* const op : all)
			{
				const maxon::Int32* const seen = asker.seen.FindValue(op);
				const maxon::Int32 kinds = asker.only & ~(seen ? *seen : 0);
				if (op != asker.op && kinds)
				{
					AddKinds(asker.hidden, op, kinds) iferr_return;
				}
			}
			include = false;
		}
		if (include)
		{
			// (An empty list says nothing. An object always sees itself: a list of it alone hides everything else.)
			AddKinds(asker.seen, asker.op, asker.only) iferr_return;
		}
		if (SetTraceTab(asker.op, include, include ? &asker.seen : &asker.hidden))
		{
			Count("trace sets") iferr_return;
		}
		else
		{
			LeftOut(FormatString("\"@\": the Cycles Object tag could not be made; its trace set is left out.", asker.op->GetName())) iferr_return;
		}
	}
	// A tag counts for everything below its object, a set of the file for the object alone: what is below gets a tab that says nothing.
	for (cinema::BaseObject* const op : all)
	{
		maxon::Bool inherits = false;
		for (cinema::BaseObject* above = op->GetUp(); above && !inherits; above = above->GetUp())
			inherits = above->GetType() != Onull && index.Find(above) != nullptr;
		if (inherits && !index.Find(op))
			SetTraceTab(op, false, nullptr);
	}
	if (missing)
	{
		LeftOut(FormatString("Trace sets: @ of the objects they name were not built; they are not in the lists.", missing)) iferr_return;
	}
	return maxon::OK;
}

} // namespace cyclesrender
