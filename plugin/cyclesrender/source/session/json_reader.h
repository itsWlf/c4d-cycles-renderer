// SPDX-License-Identifier: Apache-2.0
// Reads JSON text back into a tree of values: text the plugin wrote itself (JsonWriter; 0.4.0: a NodeGraph's values,
// materials/cycles_graph_writer.cpp) and the header of a Cycles Render Scene file (scene/crs_builder.cpp), which comes from
// outside: text that is not JSON, or that nests deeper than any writer does, is an error. For the bridge's replies the
// plugin uses the SDK's parser (json.h); its values are maxon::Data of types that are awkward to tell apart (an array is
// "data[]C", not a BaseArray<Data>), while this keeps what JSON says: a number, a text, a switch, a list, an object, in
// the order written.

#ifndef CYCLESRENDER_JSON_READER_H__
#define CYCLESRENDER_JSON_READER_H__

#include "c4d.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
/// One JSON text as a tree. Values are referred to by index; the text's value is the root (0).
///
///   JsonTree tree;
///   tree.Parse("{\"a\": [1, 2]}"_s) iferr_return;
///   const maxon::Int list = tree.Member(0, "a"_s);
///   for (maxon::Int item = tree.First(list); item != NOTOK; item = tree.Next(item)) ... tree.Number(item) ...
//----------------------------------------------------------------------------------------
class JsonTree
{
public:
	enum class KIND
	{
		NONE,       ///< null, or no value (NOTOK)
		SWITCH,     ///< true or false
		NUMBER,
		TEXT,
		LIST,
		OBJECT
	} MAXON_ENUM_LIST_CLASS(KIND);

	/// Reads @p text, which holds one value. An error for text that is not JSON, or whose lists and objects are nested
	/// more than 128 deep.
	maxon::Result<void> Parse(const maxon::String& text);

	KIND Kind(maxon::Int value) const { return value >= 0 && value < _values.GetCount() ? _values[value].kind : KIND::NONE; }
	/// A number's value; a switch is 0 or 1; anything else 0.
	maxon::Float64 Number(maxon::Int value) const;
	/// A text's value, or empty.
	const maxon::String& Text(maxon::Int value) const;
	/// The first item of a list or member of an object, or NOTOK; Next() gives the one after.
	maxon::Int First(maxon::Int value) const { return value >= 0 && value < _values.GetCount() ? _values[value].first : NOTOK; }
	maxon::Int Next(maxon::Int value) const { return _values[value].next; }
	/// The number of items or members.
	maxon::Int Count(maxon::Int value) const { return value >= 0 && value < _values.GetCount() ? _values[value].count : 0; }
	/// The @p index-th item of a list, or NOTOK.
	maxon::Int Item(maxon::Int list, maxon::Int index) const;
	/// A member's name (for a value that is a member of an object).
	const maxon::String& Key(maxon::Int value) const { return _values[value].key; }
	/// The member of that name, the last where a name is given twice (as Python's json reads it), or NOTOK.
	maxon::Int Member(maxon::Int object, const maxon::String& key) const;
	/// The value as it is written in the text, for messages.
	maxon::String Source(maxon::Int value) const;

private:
	struct Value
	{
		KIND kind = KIND::NONE;
		maxon::Float64 number = 0.0;
		maxon::String text;
		maxon::String key;
		maxon::Int first = NOTOK;
		maxon::Int last = NOTOK;
		maxon::Int next = NOTOK;
		maxon::Int count = 0;
		maxon::Int begin = 0;    ///< where it is written in _source
		maxon::Int end = 0;
	};

	maxon::Result<maxon::Int> ParseValue(maxon::Int& at, maxon::Int depth);
	maxon::Result<maxon::String> ParseText(maxon::Int& at);
	void SkipSpace(maxon::Int& at) const;
	maxon::Result<void> Append(maxon::Int parent, maxon::Int child);

	maxon::String _source;
	maxon::BaseArray<Value> _values;
};

} // namespace cyclesrender

#endif // CYCLESRENDER_JSON_READER_H__
