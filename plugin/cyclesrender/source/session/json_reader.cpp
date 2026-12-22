// SPDX-License-Identifier: Apache-2.0
// JSON text read back into a tree of values (json_reader.h). A recursive descent over the text; values refer to each other
// by index, since the array of values grows while they are read.

#include "c4d.h"

#include "json_reader.h"

namespace cyclesrender
{

// How deep lists and objects may be nested. What the plugin and the bridge write nests fewer than ten deep; the reader
// calls itself once per level, so text from a file (a Cycles Render Scene's header) must not decide how deep that goes.
static const maxon::Int MAX_DEPTH = 128;

static maxon::UnexpectedError Malformed(maxon::Int at)
{
	return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, FormatString("no JSON at position @", at));
}

maxon::Result<void> JsonTree::Parse(const maxon::String& text)
{
	iferr_scope;
	_source = text;
	_values.Reset();
	maxon::Int at = 0;
	ParseValue(at, 0) iferr_return;
	SkipSpace(at);
	if (at != _source.GetLength())
		return Malformed(at);
	return maxon::OK;
}

// The number the four hexadecimal digits at @p at write, or NOTOK where there are none.
static maxon::Int HexNumber(const maxon::String& source, maxon::Int at)
{
	if (at + 4 > source.GetLength())
		return NOTOK;
	maxon::Int number = 0;
	for (maxon::Int i = at; i < at + 4; ++i)
	{
		const maxon::Utf32Char c = source[i];
		maxon::Int digit = 0;
		if (c >= '0' && c <= '9')
			digit = maxon::Int(c - '0');
		else if (c >= 'a' && c <= 'f')
			digit = maxon::Int(c - 'a') + 10;
		else if (c >= 'A' && c <= 'F')
			digit = maxon::Int(c - 'A') + 10;
		else
			return NOTOK;
		number = number * 16 + digit;
	}
	return number;
}

void JsonTree::SkipSpace(maxon::Int& at) const
{
	const maxon::Int length = _source.GetLength();
	while (at < length && (_source[at] == ' ' || _source[at] == '\n' || _source[at] == '\r' || _source[at] == '\t'))
		++at;
}

maxon::Result<void> JsonTree::Append(maxon::Int parent, maxon::Int child)
{
	if (_values[parent].last == NOTOK)
		_values[parent].first = child;
	else
		_values[_values[parent].last].next = child;
	_values[parent].last = child;
	++_values[parent].count;
	return maxon::OK;
}

maxon::Result<maxon::String> JsonTree::ParseText(maxon::Int& at)
{
	iferr_scope;
	// at is on the opening quote.
	++at;
	maxon::String text;
	maxon::Int run = at;
	const maxon::Int length = _source.GetLength();
	while (at < length && _source[at] != '"')
	{
		if (_source[at] != '\\')
		{
			++at;
			continue;
		}
		text += _source.GetPart(run, at - run);
		if (at + 1 >= length)
			return Malformed(at);
		const maxon::Utf32Char escaped = _source[at + 1];
		at += 2;
		switch (escaped)
		{
			case 'n': text += "\n"_s; break;
			case 'r': text += "\r"_s; break;
			case 't': text += "\t"_s; break;
			case 'b': text += "\b"_s; break;
			case 'f': text += "\f"_s; break;
			case 'u':
			{
				// The plugin and the bridge write none, other tools do (Python's json for every letter beyond ASCII). A
				// character beyond 16 bits is written as two, a high and a low surrogate.
				maxon::Int number = HexNumber(_source, at);
				if (number == NOTOK)
					return Malformed(at);
				at += 4;
				if (number >= 0xD800 && number <= 0xDBFF && _source.GetPart(at, 2) == "\\u"_s)
				{
					const maxon::Int low = HexNumber(_source, at + 2);
					if (low >= 0xDC00 && low <= 0xDFFF)
					{
						number = 0x10000 + (number - 0xD800) * 0x400 + (low - 0xDC00);
						at += 6;
					}
				}
				// Half of a pair is no character, and a 0 would end the text for whoever reads it: the replacement character.
				if (number == 0 || (number >= 0xD800 && number <= 0xDFFF))
					number = 0xFFFD;
				text.AppendChar(maxon::Utf32Char(number)) iferr_return;
				break;
			}
			default: text += _source.GetPart(at - 1, 1); break;   // \" \\ \/
		}
		run = at;
	}
	if (at >= length)
		return Malformed(at);
	text += _source.GetPart(run, at - run);
	++at;   // the closing quote
	return text;
}

maxon::Result<maxon::Int> JsonTree::ParseValue(maxon::Int& at, maxon::Int depth)
{
	iferr_scope;
	SkipSpace(at);
	const maxon::Int length = _source.GetLength();
	if (at >= length || depth > MAX_DEPTH)
		return Malformed(at);
	const maxon::Int index = _values.GetCount();
	_values.Append() iferr_return;
	_values[index].begin = at;
	const maxon::Utf32Char c = _source[at];
	if (c == '{' || c == '[')
	{
		const maxon::Bool object = c == '{';
		_values[index].kind = object ? KIND::OBJECT : KIND::LIST;
		++at;
		SkipSpace(at);
		if (at < length && _source[at] == maxon::Utf32Char(object ? '}' : ']'))
		{
			++at;
		}
		else
		{
			while (true)
			{
				maxon::String key;
				if (object)
				{
					SkipSpace(at);
					if (at >= length || _source[at] != '"')
						return Malformed(at);
					key = ParseText(at) iferr_return;
					SkipSpace(at);
					if (at >= length || _source[at] != ':')
						return Malformed(at);
					++at;
				}
				const maxon::Int child = ParseValue(at, depth + 1) iferr_return;
				_values[child].key = key;
				Append(index, child) iferr_return;
				SkipSpace(at);
				if (at < length && _source[at] == ',')
				{
					++at;
					continue;
				}
				if (at < length && _source[at] == maxon::Utf32Char(object ? '}' : ']'))
				{
					++at;
					break;
				}
				return Malformed(at);
			}
		}
	}
	else if (c == '"')
	{
		_values[index].kind = KIND::TEXT;
		const maxon::String text = ParseText(at) iferr_return;
		_values[index].text = text;
	}
	else if (_source.GetPart(at, 4) == "true"_s || _source.GetPart(at, 5) == "false"_s)
	{
		_values[index].kind = KIND::SWITCH;
		_values[index].number = c == 't' ? 1.0 : 0.0;
		at += c == 't' ? 4 : 5;
	}
	else if (_source.GetPart(at, 4) == "null"_s)
	{
		_values[index].kind = KIND::NONE;
		at += 4;
	}
	else
	{
		const maxon::Int start = at;
		while (at < length && ((_source[at] >= '0' && _source[at] <= '9') || _source[at] == '-' || _source[at] == '+' || _source[at] == '.' || _source[at] == 'e' ||
			_source[at] == 'E'))
			++at;
		if (at == start)
			return Malformed(at);
		_values[index].kind = KIND::NUMBER;
		const maxon::Float64 number = _source.GetPart(start, at - start).ToFloat() iferr_return;
		_values[index].number = number;
	}
	_values[index].end = at;
	return index;
}

maxon::Float64 JsonTree::Number(maxon::Int value) const
{
	const KIND kind = Kind(value);
	return kind == KIND::NUMBER || kind == KIND::SWITCH ? _values[value].number : 0.0;
}

const maxon::String& JsonTree::Text(maxon::Int value) const
{
	static const maxon::String none;
	return Kind(value) == KIND::TEXT ? _values[value].text : none;
}

maxon::Int JsonTree::Item(maxon::Int list, maxon::Int index) const
{
	maxon::Int item = First(list);
	for (maxon::Int i = 0; i < index && item != NOTOK; ++i)
		item = Next(item);
	return item;
}

maxon::Int JsonTree::Member(maxon::Int object, const maxon::String& key) const
{
	if (Kind(object) != KIND::OBJECT)
		return NOTOK;
	maxon::Int found = NOTOK;
	for (maxon::Int member = First(object); member != NOTOK; member = Next(member))
	{
		if (_values[member].key == key)
			found = member;
	}
	return found;
}

maxon::String JsonTree::Source(maxon::Int value) const
{
	if (value < 0 || value >= _values.GetCount())
		return "null"_s;
	return _source.GetPart(_values[value].begin, _values[value].end - _values[value].begin);
}

} // namespace cyclesrender
