// SPDX-License-Identifier: Apache-2.0
// Where the Node Editor draws a node (node_place.h: the attribute is not in the SDK).

#include "c4d.h"
#include "maxon/datadictionary.h"
#include "maxon/tuple.h"
#include "maxon/vector2d.h"

#include "../session/json_writer.h"
#include "../sdk_compat.h"
#include "node_place.h"

namespace cyclesrender
{

// The value the editor keeps: ((x, y), width).
using NodePlaceValue = maxon::Tuple<maxon::Vector2d32, maxon::Float32>;

// The ids the two dictionaries' entries have in Cinema 4D 2024.5.1 (measured 2026-12-22: read from a graph its Node Editor had just
// arranged). A place under the empty Id alone, as written until then, that editor passes over: it arranged the graph anew and
// wrote its own places. The entry under the empty Id is written beside it for the versions that were measured with it.
static const maxon::Char* const PLACE_OUTER = "net.maxon.mvp.serializationV2_1.blackbox.node";
static const maxon::Char* const PLACE_INNER = "net.maxon.mvp.serializationV2_1.data.node";

static maxon::Result<maxon::InternedId> PlaceAttribute()
{
	iferr_scope;
	maxon::InternedId id;
	id.Init("widgetDataBlackBox"_s) iferr_return;
	return id;
}

static maxon::Result<maxon::Bool> FindPlace(const maxon::GraphNode& node, NodePlaceValue& found)
{
	iferr_scope;
	const maxon::InternedId attribute = PlaceAttribute() iferr_return;
	const maxon::Opt<const maxon::DataDictionary&> outer = node.GetValue<maxon::DataDictionary>(attribute) iferr_return;
	if (!outer)
		return false;
	// The named entry first: it is the one the editor changes.
	for (const maxon::Bool named : { true, false })
	{
		const maxon::DataDictionary inner = ResultOr<maxon::DataDictionary>(outer->Get<maxon::DataDictionary>(named ? maxon::Id(PLACE_OUTER) : maxon::Id()), maxon::DataDictionary());
		const maxon::Result<NodePlaceValue> place = inner.Get<NodePlaceValue>(named ? maxon::Id(PLACE_INNER) : maxon::Id());
		if (place == maxon::FAILED)
			continue;
		found = place.GetValue();
		return true;
	}
	return false;
}

static maxon::Result<void> WritePlace(const maxon::GraphNode& node, maxon::Float x, maxon::Float y, maxon::Float width)
{
	iferr_scope;
	const maxon::InternedId attribute = PlaceAttribute() iferr_return;
	const maxon::Vector2d32 at = maxon::Vector2d32(maxon::Float32(x), maxon::Float32(y));
	NodePlaceValue place;
	place.first = at;
	NodePlaceValue stored;
	if (width > 0.0)
		place.second = maxon::Float32(width);
	else
		place.second = ResultOr<maxon::Bool>(FindPlace(node, stored), false) && stored.second > 0.0f ? stored.second : maxon::Float32(NODE_PLACE_WIDTH);
	maxon::DataDictionary inner;
	inner.Set(maxon::Id(), place) iferr_return;
	maxon::DataDictionary outer;
	outer.Set(maxon::Id(), inner) iferr_return;
	maxon::DataDictionary named;
	named.Set(maxon::Id(PLACE_INNER), place) iferr_return;
	outer.Set(maxon::Id(PLACE_OUTER), named) iferr_return;
	node.SetValue(attribute, maxon::MoveDataPtr(std::move(outer))) iferr_return;
	return maxon::OK;
}

maxon::Bool SetNodePlace(const maxon::GraphNode& node, maxon::Float x, maxon::Float y, maxon::Float width)
{
	if (!node.IsValid())
		return false;
	iferr (WritePlace(node, x, y, width))
		return false;
	return true;
}

maxon::Result<void> PlaceNodesInColumns(const maxon::BaseArray<ColumnNode>& nodes, const maxon::BaseArray<ColumnWire>& wires, maxon::Int output)
{
	iferr_scope;
	const maxon::Int count = nodes.GetCount();
	maxon::BaseArray<maxon::Int> depth;
	depth.Resize(count) iferr_return;
	for (maxon::Int& d : depth)
		d = NOTOK;
	if (output != NOTOK)
		depth[output] = 0;
	// The longest way: a node feeding several takes the leftmost column it needs. A converted graph has no cycle; the rounds
	// are bounded all the same.
	for (maxon::Int round = 0; round < count; ++round)
	{
		maxon::Bool moved = false;
		for (const ColumnWire& wire : wires)
		{
			if (depth[wire.to] != NOTOK && depth[wire.from] < depth[wire.to] + 1)
			{
				depth[wire.from] = depth[wire.to] + 1;
				moved = true;
			}
		}
		if (!moved)
			break;
	}
	maxon::Int deepest = 0;
	for (const maxon::Int d : depth)
		deepest = maxon::Max(deepest, d);

	static const maxon::Float GAP = 24.0;
	maxon::BaseArray<maxon::Float> top;      // where each node was put
	top.Resize(count) iferr_return;
	for (maxon::Float& t : top)
		t = 0.0;
	maxon::Float bottom = 0.0;
	for (maxon::Int column = 0; column <= deepest; ++column)
	{
		// The nodes of this column, each with where it would like to be: beside the input it feeds.
		struct Wish
		{
			maxon::Int node = NOTOK;
			maxon::Float y = 0.0;
		};
		maxon::BaseArray<Wish> wishes;
		for (maxon::Int i = 0; i < count; ++i)
		{
			if (depth[i] != column || !nodes[i].node.IsValid())
				continue;
			Wish wish;
			wish.node = i;
			maxon::Bool any = false;
			for (const ColumnWire& wire : wires)
			{
				if (wire.from != i || depth[wire.to] == NOTOK || depth[wire.to] >= column)
					continue;
				const maxon::Float y = top[wire.to] + NODE_PLACE_HEADER + NODE_PLACE_PORT * maxon::Float(maxon::Max(maxon::Int(0), wire.toRow));
				wish.y = any ? maxon::Min(wish.y, y) : y;
				any = true;
			}
			wishes.Append(wish) iferr_return;
		}
		for (maxon::Int i = 1; i < wishes.GetCount(); ++i)
		{
			for (maxon::Int k = i; k > 0 && wishes[k].y < wishes[k - 1].y; --k)
				std::swap(wishes[k], wishes[k - 1]);
		}
		maxon::Float next = -1e30;
		for (const Wish& wish : wishes)
		{
			const maxon::Float y = maxon::Max(wish.y, next);
			top[wish.node] = y;
			next = y + nodes[wish.node].height + GAP;
			bottom = maxon::Max(bottom, next);
			SetNodePlace(nodes[wish.node].node, -maxon::Float(column) * (NODE_PLACE_WIDTH + 2.0 * (NODE_PLACE_COLUMN - NODE_PLACE_WIDTH)), y);
		}
	}
	// What feeds nothing (an Attribute node that only asks the scene): a row below.
	maxon::Float x = 0.0;
	for (maxon::Int i = 0; i < count; ++i)
	{
		if (depth[i] != NOTOK || !nodes[i].node.IsValid())
			continue;
		SetNodePlace(nodes[i].node, x, bottom + GAP);
		x -= NODE_PLACE_COLUMN;
	}
	return maxon::OK;
}

maxon::Bool GetNodePlace(const maxon::GraphNode& node, maxon::Float& x, maxon::Float& y, maxon::Float* width)
{
	NodePlaceValue place;
	if (!node.IsValid() || !ResultOr<maxon::Bool>(FindPlace(node, place), false))
		return false;
	x = maxon::Float(place.first.x);
	y = maxon::Float(place.first.y);
	if (width && place.second > 0.0f)
		*width = maxon::Float(place.second);
	return true;
}

static maxon::Result<maxon::String> ReadPlace(const maxon::GraphNode& node)
{
	iferr_scope;
	const maxon::InternedId attribute = PlaceAttribute() iferr_return;
	JsonWriter json;
	json.BeginObject();
	const maxon::Opt<const maxon::DataDictionary&> outer = node.GetValue<maxon::DataDictionary>(attribute) iferr_return;
	maxon::Bool found = false;
	if (outer)
	{
		// Each dictionary holds one entry, under the empty Id.
		maxon::DataDictionary inner;
		for (maxon::DataDictionary::ConstIterator it = outer->Begin(); it; ++it)
		{
			inner = ResultOr<maxon::DataDictionary>(it.Get().Get<maxon::DataDictionary>(), maxon::DataDictionary());
		}
		maxon::Data value;
		for (maxon::DataDictionary::ConstIterator it = inner.Begin(); it; ++it)
		{
			value.CopyFrom(it.Get()) iferr_return;
		}
		found = true;
		json.String("type", value.GetType() ? value.GetType().ToString() : maxon::String());
		const maxon::Bool matches = value.GetType() == maxon::GetDataType<NodePlaceValue>();
		json.Bool("matches", matches);
		if (matches)
		{
			const NodePlaceValue place = value.Get<NodePlaceValue>() iferr_return;
			json.Float("x", place.first.x);
			json.Float("y", place.first.y);
			json.Float("width", place.second);
		}
	}
	json.Bool("found", found);
	json.EndObject();
	return json.GetText();
}

maxon::String DescribeNodePlace(const maxon::GraphNode& node)
{
	iferr (const maxon::String text = ReadPlace(node))
		return FormatString("{\"found\":false,\"problem\":@}", JsonQuoted(err.GetMessage()));
	return text;
}

} // namespace cyclesrender
