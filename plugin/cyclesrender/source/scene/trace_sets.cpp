// SPDX-License-Identifier: Apache-2.0
// Trace sets (trace_sets.h).

#include "c4d.h"
#include "customgui_inexclude.h"
#include "tcompositing.h"
#include "tcyclesobject.h"

#include "../ids.h"
#include "parameters.h"
#include "redshift_ids.h"
#include "trace_sets.h"

namespace cyclesrender
{

// The kinds of rays, as bits.
static const maxon::Int32 REFLECTION = 1, REFRACTION = 2, BOUNCED = 4, SHADOW = 8, FAR_SHADOW = 16;
static const maxon::Int32 KIND_COUNT = 5;
static const maxon::Char* const KIND_NAMES[KIND_COUNT] = { "glossy", "transmission", "diffuse", "shadow", "environment_shadow" };

// The switches per object in the tags' lists (InExcludeData::GetFlags). The Cycles Object tag's (tcyclesobject.res, NUM_FLAGS 6). A shadow ray does
// not say which light it goes to, so the switch for the environment's shadows takes the lamps' along, and is sent with theirs: the
// lamps then do as it says also where the environment cannot.
static const maxon::Int32 CYCLES_REFLECTION = 1, CYCLES_REFRACTION = 2, CYCLES_GI = 4, CYCLES_SHADOW = 8, CYCLES_FAR_SHADOW = 16, CYCLES_HIERARCHY = 32;
// The Compositing tag's (Cinema 4D's tcompositing.res: NUM_FLAGS 4, INIT_STATE 14, which leaves Transparency off).
static const maxon::Int32 COMPOSITING_TRANSPARENCY = 1, COMPOSITING_REFRACTION = 2, COMPOSITING_REFLECTION = 4, COMPOSITING_HIERARCHY = 8;

// One object of a list.
struct TraceEntry
{
	const cinema::BaseList2D* object = nullptr;
	maxon::Int32 kinds = 0;
	maxon::Bool hierarchy = false;
	maxon::Bool transparency = false;     // the Compositing tag's switch that has no counterpart
};

// What one tag says.
struct TraceList
{
	maxon::BaseArray<TraceEntry> entries;
	maxon::Bool include = false;
};

// The tag's parameters that hold its list and mode.
static void GetListIds(const cinema::BaseTag* tag, maxon::Int32& listId, maxon::Int32& modeId, maxon::Int32& includeMode)
{
	switch (tag->GetType())
	{
		case ID_OBJECT_TAG:
			listId = CYCLESOBJECT_TRACE_OBJECTS;
			modeId = CYCLESOBJECT_TRACE_MODE;
			includeMode = CYCLESOBJECT_TRACE_MODE_INCLUDE;
			break;
		case Tcompositing:
			listId = COMPOSITINGTAG_EXCLUSION_LIST;
			modeId = COMPOSITINGTAG_EXCLUSION_MODE;
			includeMode = COMPOSITINGTAG_EXCLUSION_MODE_INCLUDE;
			break;
		default:
			listId = REDSHIFT_OBJECT_TRACESETS_LIST;
			modeId = REDSHIFT_OBJECT_TRACESETS_MODE;
			includeMode = REDSHIFT_OBJECT_TRACESETS_MODE_INCLUDE;
			break;
	}
}

static maxon::Result<TraceList> ReadList(const cinema::BaseTag* tag, const cinema::BaseDocument* doc)
{
	iferr_scope;
	TraceList result;
	maxon::Int32 listId = 0;
	maxon::Int32 modeId = 0;
	maxon::Int32 includeMode = 0;
	GetListIds(tag, listId, modeId, includeMode);
	result.include = GetIntParameter(tag, modeId, NOTOK) == includeMode;
	const maxon::Int32 type = tag->GetType();
	const cinema::GeData data = GetParameterData(tag, listId);
	const cinema::InExcludeData* const list = data.GetCustomDataType<cinema::InExcludeData>();
	for (maxon::Int32 i = 0; list && i < list->GetObjectCount(); ++i)
	{
		TraceEntry entry;
		entry.object = list->ObjectFromIndex(doc, i);
		if (!entry.object)
			continue;
		const maxon::Int32 flags = list->GetFlags(i);
		const auto kind = [&entry, flags](maxon::Int32 flag, maxon::Int32 bit)
		{
			if (flags & flag)
				entry.kinds |= bit;
		};
		if (type == ID_OBJECT_TAG)
		{
			kind(CYCLES_REFLECTION, REFLECTION);
			kind(CYCLES_REFRACTION, REFRACTION);
			kind(CYCLES_GI, BOUNCED);
			kind(CYCLES_SHADOW, SHADOW);
			kind(CYCLES_FAR_SHADOW, SHADOW | FAR_SHADOW);
			entry.hierarchy = (flags & CYCLES_HIERARCHY) != 0;
		}
		else if (type == Tcompositing)
		{
			kind(COMPOSITING_REFLECTION, REFLECTION);
			kind(COMPOSITING_REFRACTION, REFRACTION);
			entry.hierarchy = (flags & COMPOSITING_HIERARCHY) != 0;
			entry.transparency = (flags & COMPOSITING_TRANSPARENCY) != 0;
		}
		else
		{
			kind(REDSHIFT_TRACESET_REFLECTION, REFLECTION);
			kind(REDSHIFT_TRACESET_REFRACTION, REFRACTION);
			entry.hierarchy = (flags & REDSHIFT_TRACESET_HIERARCHY) != 0;
		}
		result.entries.Append(entry) iferr_return;
	}
	return result;
}

static maxon::Bool HasEntries(const cinema::BaseTag* tag, const cinema::BaseDocument* doc)
{
	iferr (const TraceList list = ReadList(tag, doc))
		return false;
	return !list.entries.IsEmpty();
}

maxon::Result<void> InheritTraceTags(const cinema::BaseObject* op, const cinema::BaseDocument* doc, maxon::Bool note, TraceTags& tags,
	maxon::BaseArray<maxon::String>& notes)
{
	iferr_scope;
	const cinema::BaseTag* const compositing = op->GetTag(Tcompositing);
	if (compositing)
		tags.seen = HasEntries(compositing, doc) ? compositing : nullptr;
	const cinema::BaseTag* const redshift = op->GetTag(REDSHIFT_OBJECT_TAG);
	const maxon::Bool redshiftSet = redshift && GetBoolParameter(redshift, REDSHIFT_OBJECT_TRACESETS_OVERRIDE, false);
	if (redshiftSet)
		tags.asking = redshift;
	const cinema::BaseTag* own = nullptr;
	for (const cinema::BaseTag* tag = op->GetFirstTag(); tag; tag = tag->GetNext())
	{
		// Of several tags with the tab on the last counts, as with the tag's other tabs.
		if (tag->GetType() == ID_OBJECT_TAG && GetBoolParameter(tag, CYCLESOBJECT_TRACE_ENABLE, false))
			own = tag;
	}
	if (!own)
		return maxon::OK;
	tags.asking = own;
	const maxon::Bool overCompositing = compositing && tags.seen == compositing;
	if (overCompositing)
		tags.seen = nullptr;
	if (note && (overCompositing || (redshiftSet && HasEntries(redshift, doc))))
	{
		notes.Append(FormatString("Object \"@\": the Trace Sets tab of its Cycles Object tag is on; the Exclusion list of its @ is not used.", op->GetName(),
			overCompositing ? "Compositing tag"_s : "Redshift Object tag"_s)) iferr_return;
	}
	return maxon::OK;
}

static maxon::UInt64 MixKey(maxon::UInt64 key, maxon::UInt64 value)
{
	return HashBytes(reinterpret_cast<const maxon::Char*>(&value), SIZEOF(value), key);
}

static maxon::UInt64 ListKey(const cinema::BaseTag* tag, const cinema::BaseDocument* doc)
{
	if (!tag)
		return 0;
	iferr (const TraceList list = ReadList(tag, doc))
		return maxon::UInt64(reinterpret_cast<maxon::UInt>(tag));
	maxon::UInt64 key = MixKey(maxon::UInt64(tag->GetType()), list.include ? 1 : 0);
	for (const TraceEntry& entry : list.entries)
	{
		key = MixKey(key, maxon::UInt64(reinterpret_cast<maxon::UInt>(entry.object)));
		key = MixKey(key, maxon::UInt64(entry.kinds * 4 + (entry.hierarchy ? 2 : 0) + (entry.transparency ? 1 : 0)));
	}
	return key;
}

maxon::UInt64 TraceKey(const cinema::BaseDocument* doc, const TraceTags& tags)
{
	if (!tags.asking && !tags.seen)
		return 0;
	return MixKey(ListKey(tags.asking, doc), ListKey(tags.seen, doc));
}

// The items of one tag's list, or the items one tag counts for.
using ItemList = maxon::BaseArray<maxon::String>;

static maxon::Result<void> AddItem(ItemList& items, const maxon::String& itemId)
{
	iferr_scope;
	if (itemId.IsPopulated() && !items.Contains(itemId))
	{
		items.Append(itemId) iferr_return;
	}
	return maxon::OK;
}

static void WriteItems(JsonWriter& json, const maxon::Char* key, maxon::Bool allBut, const ItemList& items)
{
	json.BeginObject(key);
	json.String("mode", allBut ? "EXCLUDE"_s : "INCLUDE"_s);
	json.BeginArray("objects");
	for (const maxon::String& itemId : items)
		json.String(nullptr, itemId);
	json.EndArray();
	json.EndObject();
}

// The trace sets of the scene while they are put together.
class TraceWriter
{
public:
	TraceWriter(SceneWriter& writer, const cinema::BaseDocument* doc, const maxon::BaseArray<TraceLeaf>& leaves, maxon::Bool eevee)
		: _writer(writer), _doc(doc), _leaves(leaves), _eevee(eevee)
	{
		_json.BeginObject();
		_json.BeginArray("sets");
	}

	/// One tag's list, for the leaves it counts for: those whose tag of the kind (@p asking: what they do not see; else who does
	/// not see them) says what @p tag says.
	maxon::Result<void> Add(const cinema::BaseTag* tag, maxon::Bool asking)
	{
		iferr_scope;
		const TraceList list = ReadList(tag, _doc) iferr_return;
		if (list.entries.IsEmpty())
			return maxon::OK;       // nothing listed says nothing, in either mode
		const maxon::UInt64 key = ListKey(tag, _doc);
		ItemList owners;
		maxon::BaseArray<const TraceLeaf*> ownerLeaves;
		for (const TraceLeaf& leaf : _leaves)
		{
			const cinema::BaseTag* const its = asking ? leaf.tags.asking : leaf.tags.seen;
			if (!its || leaf.itemId.IsEmpty() || leaf.light || (its != tag && ListKey(its, _doc) != key))
				continue;
			AddItem(owners, leaf.itemId) iferr_return;
			ownerLeaves.Append(&leaf) iferr_return;
		}
		if (owners.IsEmpty())
			return maxon::OK;

		ItemList listed[KIND_COUNT];
		maxon::BaseArray<const TraceLeaf*> listedLeaves;
		maxon::Int32 kinds = 0;
		for (const TraceEntry& entry : list.entries)
		{
			kinds |= entry.kinds;
			const maxon::Bool found = Match(entry, listed, listedLeaves) iferr_return;
			if (!found && entry.object->GetBit(BIT_CONTROLOBJECT))
			{
				_writer.Warn(FormatString("@: \"@\" in its list is used up by a generator and counts for nothing; put the generator into the list.", Owner(tag), entry.object->GetName()));
			}
			if (entry.transparency)
				_writer.Warn(FormatString("@: \"Transparency\" of the objects in its list is not translated; their other switches are.", Owner(tag)));
		}
		// Of an include list the kinds no object has ticked are left alone: a list for reflections takes no refraction away.
		const maxon::Int32 possible = _eevee ? SHADOW : REFLECTION | REFRACTION | BOUNCED | SHADOW | FAR_SHADOW;
		if (kinds & ~possible)
		{
			_writer.Warn(FormatString("@ hides objects from reflections, refractions, bounced light and the environment's shadows only in Cycles; Eevee shows them.", Owner(tag)));
		}
		NoteItems(tag, asking ? ownerLeaves : listedLeaves, asking ? listedLeaves : ownerLeaves, list.include, asking, kinds & possible);
		maxon::Int32 open = kinds & possible;
		for (maxon::Int32 first = 0; first < KIND_COUNT; ++first)
		{
			if (!(open & (1 << first)) || (listed[first].IsEmpty() && !list.include))
				continue;
			// The kinds with the same objects are one set.
			maxon::Int32 together = 0;
			for (maxon::Int32 kind = first; kind < KIND_COUNT; ++kind)
			{
				if ((open & (1 << kind)) && Same(listed[kind], listed[first]))
					together |= 1 << kind;
			}
			open &= ~together;
			_json.BeginObject();
			WriteItems(_json, "objects", !asking && list.include, asking ? owners : listed[first]);
			WriteItems(_json, "hidden", asking && list.include, asking ? listed[first] : owners);
			_json.BeginArray("rays");
			for (maxon::Int32 kind = 0; kind < KIND_COUNT; ++kind)
			{
				if (together & (1 << kind))
					_json.String(nullptr, maxon::String(KIND_NAMES[kind]));
			}
			_json.EndArray();
			// Measured: a glass ball loses its own far side to an include list that does not name it, in Redshift as in the Standard renderer.
			if (tag->GetType() != ID_OBJECT_TAG)
				_json.Bool("itself", true);
			_json.EndObject();
			++_count;
			_shadows = _shadows || (together & SHADOW);
			_everything = _everything || list.include;
			for (const maxon::BaseArray<const TraceLeaf*>* const named : { &ownerLeaves, &listedLeaves })
			{
				for (const TraceLeaf* const leaf : *named)
				{
					_named.Insert(leaf->itemId, leaf->owner) iferr_return;
				}
			}
		}
		return maxon::OK;
	}

	/// Writes the item, if a list came to anything.
	maxon::Result<maxon::Bool> Finish()
	{
		iferr_scope;
		_json.EndArray();
		_json.EndObject();
		if (_count == 0)
			return false;
		JsonWriter& item = _writer.BeginItem("trace_sets", "trace_sets"_s);
		const maxon::String text = _json.GetText();       // {"sets":[...]}
		item.Raw("sets", text.GetPart(8, text.GetLength() - 9));
		// What the user calls the items the bridge may have to speak of, in the order of the walk.
		item.BeginObject("names");
		maxon::HashSet<maxon::String> written;
		for (const TraceLeaf& leaf : _leaves)
		{
			if (leaf.itemId.IsEmpty() || !leaf.owner || !(leaf.light ? _shadows : (_everything || _named.Contains(leaf.itemId))) || written.Contains(leaf.itemId))
				continue;
			written.Insert(leaf.itemId) iferr_return;
			WriteName(item, leaf);
		}
		item.EndObject();
		_writer.EndItem();
		return true;
	}

private:
	static void WriteName(JsonWriter& item, const TraceLeaf& leaf)
	{
		// (An item id is plain letters and digits.)
		iferr (const maxon::BaseArray<maxon::Char> key = leaf.itemId.GetCString())
			return;
		item.String(key.GetFirst(), leaf.owner->GetName());
	}

	static maxon::Bool Same(const ItemList& a, const ItemList& b)
	{
		if (a.GetCount() != b.GetCount())
			return false;
		for (const maxon::String& itemId : a)
		{
			if (!b.Contains(itemId))
				return false;
		}
		return true;
	}

	// Whose list a sentence is about.
	static maxon::String Owner(const cinema::BaseTag* tag)
	{
		const cinema::BaseObject* const object = const_cast<cinema::BaseTag*>(tag)->GetObject();
		const maxon::String name = object ? maxon::String(object->GetName()) : maxon::String();
		return FormatString(tag->GetType() == Tcompositing ? "Object \"@\": the Exclusion list of its Compositing tag"_s
			: tag->GetType() == ID_OBJECT_TAG ? "Object \"@\": its trace set"_s : "Object \"@\": the Exclusion list of its Redshift Object tag"_s, name);
	}

	// Adds the items an entry stands for to @p listed, by the kinds it has ticked.
	maxon::Result<maxon::Bool> Match(const TraceEntry& entry, ItemList (&listed)[KIND_COUNT], maxon::BaseArray<const TraceLeaf*>& leaves) const
	{
		iferr_scope;
		maxon::Bool found = false;
		for (const TraceLeaf& leaf : _leaves)
		{
			if (leaf.itemId.IsEmpty() || leaf.light)
				continue;
			maxon::Bool named = leaf.owner == entry.object;
			for (const cinema::BaseObject* up = leaf.owner ? leaf.owner->GetUp() : nullptr; up && !named && entry.hierarchy; up = up->GetUp())
				named = up == entry.object;
			if (!named)
				continue;
			found = true;
			if (entry.kinds)
			{
				leaves.Append(&leaf) iferr_return;
			}
			for (maxon::Int32 kind = 0; kind < KIND_COUNT; ++kind)
			{
				if (entry.kinds & (1 << kind))
				{
					AddItem(listed[kind], leaf.itemId) iferr_return;
				}
			}
		}
		return found;
	}

	// What cannot take part in more than the shadows of lamps, each object once.
	void NoteItems(const cinema::BaseTag* tag, const maxon::BaseArray<const TraceLeaf*>& asking, const maxon::BaseArray<const TraceLeaf*>& hidden, maxon::Bool include,
		maxon::Bool askingOwns, maxon::Int32 kinds)
	{
		if (!(kinds & ~(SHADOW | FAR_SHADOW)))
			return;
		if (askingOwns || !include)
		{
			for (const TraceLeaf* const leaf : asking)
			{
				if (leaf->kind == TRACEITEM::HAIR)
					_writer.Warn(FormatString("\"@\" is hair and cannot have a trace set of its own: it sees every object; only the shadows of lamps are kept from it.", leaf->owner->GetName()));
				else if (leaf->kind == TRACEITEM::OTHER)
					_writer.Warn(FormatString("\"@\" has no surface of its own here and cannot have a trace set: it sees every object; only the shadows of lamps are kept from it.", leaf->owner->GetName()));
			}
		}
		if (askingOwns && include)
		{
			// All but the listed: what cannot be hidden is named together.
			maxon::String names;
			maxon::BaseArray<const cinema::BaseObject*> known;
			for (const TraceLeaf& leaf : _leaves)
			{
				if (leaf.kind != TRACEITEM::OTHER || leaf.light || leaf.itemId.IsEmpty() || hidden.Contains(&leaf) || known.Contains(leaf.owner))
					continue;
				known.Append(leaf.owner) iferr_ignore("It is then named twice.");
				names += (names.IsEmpty() ? ""_s : ", "_s) + FormatString("\"@\"", leaf.owner->GetName());
			}
			if (names.IsPopulated())
				_writer.Warn(FormatString("@ cannot hide volumes, fog, Cycles Proxies and splats, only their shadows of lamps: @.", Owner(tag), names));
			return;
		}
		for (const TraceLeaf* const leaf : hidden)
		{
			if (leaf->kind == TRACEITEM::OTHER)
				_writer.Warn(FormatString("\"@\" is hidden by a trace set, but it is still seen: volumes, fog, Cycles Proxies and splats only lose their shadows of lamps.", leaf->owner->GetName()));
		}
	}

	SceneWriter& _writer;
	const cinema::BaseDocument* _doc;
	const maxon::BaseArray<TraceLeaf>& _leaves;
	maxon::Bool _eevee;
	JsonWriter _json;
	maxon::Int _count = 0;
	maxon::Bool _shadows = false;
	maxon::Bool _everything = false;       // a set speaks of all but some
	maxon::HashMap<maxon::String, const cinema::BaseObject*> _named;
};

maxon::Result<maxon::Bool> WriteTraceSets(SceneWriter& writer, const cinema::BaseDocument* doc, const maxon::BaseArray<TraceLeaf>& leaves, maxon::Bool eevee)
{
	iferr_scope;
	TraceWriter sets(writer, doc, leaves, eevee);
	for (const maxon::Bool asking : { true, false })
	{
		// Every list once: the clones of a generator each have a tag of their own that says the same.
		maxon::HashSet<maxon::UInt64> done;
		for (const TraceLeaf& leaf : leaves)
		{
			const cinema::BaseTag* const tag = asking ? leaf.tags.asking : leaf.tags.seen;
			if (!tag || leaf.light)
				continue;
			const maxon::UInt64 key = ListKey(tag, doc);
			if (done.Contains(key))
				continue;
			done.Insert(key) iferr_return;
			sets.Add(tag, asking) iferr_return;
		}
	}
	return sets.Finish();
}

} // namespace cyclesrender
