// SPDX-License-Identifier: Apache-2.0
// The Cycles nodes' entries in the description database (node_descriptions.h).

#include "c4d.h"
#include "maxon/datadescription_data.h"
#include "maxon/datadescription_ui.h"
#include "maxon/datadescriptiondatabase.h"
#include "maxon/datadescriptiondefinitiondatabase.h"
#include "maxon/stringresource.h"

#include "../sdk_compat.h"
#include "node_descriptions.h"

namespace cyclesrender
{

// ---- The database ----------------------------------------------------------------------------------------------------

const PortDescription* NodeDescription::FindPort(const maxon::String& id) const
{
	for (const PortDescription& port : ports)
	{
		if (port.id == id)
			return &port;
	}
	return nullptr;
}

// A number of an entry, stored as a whole or a floating point one.
static maxon::Float ReadNumber(const maxon::DataDictionary& entry, const maxon::InternedId& key, maxon::Float fallback)
{
	iferr (const maxon::Data value = entry.GetData(maxon::ConstDataPtr(key)))
		return fallback;
	if (value.GetType() == maxon::GetDataType<maxon::Int>())
		return maxon::Float(ResultOr<maxon::Int>(value.Get<maxon::Int>(), maxon::Int(fallback)));
	return ResultOr<maxon::Float>(value.Get<maxon::Float>(), fallback);
}

static maxon::Result<void> ReadDescription(const maxon::Char* asset, NodeDescription& description)
{
	iferr_scope;
	maxon::Id id;
	id.Init(maxon::String(asset)) iferr_return;
	const maxon::DataDescriptionDefinition definition = maxon::DataDescriptionDefinitionDatabaseInterface::LoadDescription(maxon::LOADDESCRIPTIONMODE::COMPLETE,
		maxon::DATADESCRIPTION_CATEGORY_UI, maxon::LanguageRef(), maxon::IdAndVersion(id, maxon::Id())) iferr_return;
	const maxon::BaseArray<maxon::DataDictionary> entries = definition.GetEntries() iferr_return;
	for (const maxon::DataDictionary& entry : entries)
	{
		const maxon::String command = entry.Get(maxon::DESCRIPTION::BASE::COMMAND, maxon::Id()).ToString();
		const maxon::String name = entry.Get(maxon::DESCRIPTION::BASE::IDENTIFIER, maxon::InternedId()).ToString();
		if (command == "group"_s && name.StartsWith("group."_s))
		{
			GroupDescription group;
			group.id = name;
			group.open = entry.Get(maxon::DESCRIPTION::UI::BASE::GROUPDEFAULTOPEN, false);
			description.groups.Append(std::move(group)) iferr_return;
		}
		else if (command == "attribute"_s)
		{
			PortDescription port;
			port.id = name;
			port.group = entry.Get(maxon::DESCRIPTION::UI::BASE::GROUPID, maxon::InternedId()).ToString();
			port.show = maxon::String(entry.Get(maxon::DESCRIPTION::UI::BASE::SHOW, maxon::CString()));
			port.slider = entry.Get(maxon::DESCRIPTION::UI::NET::MAXON::UI::NUMBER::SLIDER, false);
			port.low = ReadNumber(entry, maxon::DESCRIPTION::UI::BASE::ADDMINMAX::MINVALUE.Get(), 0.0);
			port.high = ReadNumber(entry, maxon::DESCRIPTION::UI::BASE::ADDMINMAX::MAXVALUE.Get(), 1.0);
			port.step = ReadNumber(entry, maxon::DESCRIPTION::UI::BASE::ADDMINMAX::STEPVALUE.Get(), 0.0);
			description.ports.Append(std::move(port)) iferr_return;
		}
	}
	return maxon::OK;
}

const NodeDescription& GetNodeDescription(const maxon::Char* asset)
{
	// (Kept until the module goes; pointers, so that an entry stays where it is when others come.)
	static maxon::HashMap<maxon::CString, maxon::UniqueRef<NodeDescription>> known;
	static const NodeDescription none;
	const maxon::CString key(asset);
	const maxon::UniqueRef<NodeDescription>* const found = known.FindValue(key);
	if (found)
		return **found;
	iferr (maxon::UniqueRef<NodeDescription> made = NewObj(NodeDescription))
		return none;
	iferr (ReadDescription(asset, *made))
		ApplicationOutput("Cycles Render: node graph: the description of @ could not be read, so its sections and sliders are missing. @", maxon::String(asset), err);
	const NodeDescription* const description = made;
	iferr (known.Insert(key, std::move(made)))
		return none;
	return *description;
}

// ---- Conditions ------------------------------------------------------------------------------------------------------

namespace
{

/// Reads a condition from left to right: "||" of "&&" of terms; a term is a setting ("prop.a", for a switch), a comparison
/// ("prop.a=="X""), a negation or a condition in brackets.
class ConditionReader
{
public:
	ConditionReader(const maxon::String& text, const maxon::HashMap<maxon::String, maxon::String>& values) : _text(text), _values(values) { }

	maxon::Bool Read()
	{
		const maxon::Bool holds = Or();
		Skip();
		return _failed || _at < _text.GetLength() ? true : holds;
	}

private:
	void Skip()
	{
		while (_at < _text.GetLength() && _text[_at] == ' ')
			++_at;
	}

	maxon::Bool Take(const maxon::Char* sign)
	{
		Skip();
		const maxon::String wanted(sign);
		if (_at + wanted.GetLength() > _text.GetLength() || _text.GetPart(_at, wanted.GetLength()) != wanted)
			return false;
		_at += wanted.GetLength();
		return true;
	}

	maxon::Bool Or()
	{
		maxon::Bool holds = And();
		while (Take("||"))
		{
			const maxon::Bool next = And();
			holds = holds || next;
		}
		return holds;
	}

	maxon::Bool And()
	{
		maxon::Bool holds = Term();
		while (Take("&&"))
		{
			const maxon::Bool next = Term();
			holds = holds && next;
		}
		return holds;
	}

	maxon::Bool Term()
	{
		if (Take("("))
		{
			const maxon::Bool holds = Or();
			_failed = _failed || !Take(")");
			return holds;
		}
		if (Take("!"))
			return !Term();
		Skip();
		const maxon::Int start = _at;
		while (_at < _text.GetLength() && IsNameSign(_text[_at]))
			++_at;
		const maxon::String name = _text.GetPart(start, _at - start);
		if (name.IsEmpty())
		{
			_failed = true;
			return true;
		}
		if (name == "true"_s || name == "false"_s)
			return name == "true"_s;
		const maxon::String* const value = _values.FindValue(name);
		if (!Take("=="))
			return value && *value == "1"_s;
		if (!Take("\""))
		{
			_failed = true;
			return true;
		}
		const maxon::Int first = _at;
		while (_at < _text.GetLength() && _text[_at] != '"')
			++_at;
		const maxon::String wanted = _text.GetPart(first, _at - first);
		_failed = _failed || !Take("\"");
		return value && *value == wanted;
	}

	static maxon::Bool IsNameSign(maxon::Utf32Char sign)
	{
		return (sign >= 'a' && sign <= 'z') || (sign >= 'A' && sign <= 'Z') || (sign >= '0' && sign <= '9') || sign == '_' || sign == '.';
	}

	const maxon::String& _text;
	const maxon::HashMap<maxon::String, maxon::String>& _values;
	maxon::Int _at = 0;
	maxon::Bool _failed = false;
};

} // namespace

maxon::Bool IsConditionMet(const maxon::String& show, const maxon::HashMap<maxon::String, maxon::String>& values)
{
	return show.IsEmpty() || ConditionReader(show, values).Read();
}

} // namespace cyclesrender
