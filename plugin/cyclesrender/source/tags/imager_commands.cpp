// SPDX-License-Identifier: Apache-2.0
// The texts between the Imager's list and the Cycles Camera tag (imager_commands.h has both formats).

#include "c4d.h"

#include "tcyclescamera.h"

#include "../session/json_writer.h"
#include "imager_commands.h"

namespace cyclesrender
{

// The first word of a description. No command starts with it.
static const maxon::Char* const LIST_WORD = "layers";

// The commands' words, in the order of IMAGERCOMMAND.
static const maxon::Char* const COMMAND_WORDS[] = { "select", "switch", "opacity", "move", "rename", "remove" };
static const maxon::Int32 COMMAND_COUNT = 6;

// The word behind an opacity that is a step of a drag.
static const maxon::Char* const DRAG_WORD = "drag";

// The word of @p text from @p position up to the next space or the end; @p position then stands behind the
// space, or behind the text's end when no space followed.
static maxon::String NextWord(const maxon::String& text, maxon::Int& position)
{
	const maxon::Int length = text.GetLength();
	if (position >= length)
		return maxon::String();
	maxon::Int space = length;
	if (!text.Find(" "_s, &space, position))
		space = length;
	const maxon::String word = text.GetPart(position, space - position);
	position = space + 1;
	return word;
}

// What is left of @p text from @p position on.
static maxon::String Remainder(const maxon::String& text, maxon::Int position)
{
	const maxon::Int length = text.GetLength();
	return position < length ? maxon::String(text.GetPart(position, length - position)) : maxon::String();
}

// A name as it stands in a description's line.
static maxon::String EscapeName(const maxon::String& name)
{
	maxon::String text;
	const maxon::Int length = name.GetLength();
	for (maxon::Int i = 0; i < length; ++i)
	{
		const maxon::String character = name.GetPart(i, 1);
		if (character == "\\"_s)
			text += "\\\\"_s;
		else if (character == "\n"_s)
			text += "\\n"_s;
		else if (character == "\r"_s)
			text += "\\r"_s;
		else
			text += character;
	}
	return text;
}

// The name EscapeName() made @p text of.
static maxon::String UnescapeName(const maxon::String& text)
{
	maxon::String name;
	const maxon::Int length = text.GetLength();
	for (maxon::Int i = 0; i < length; ++i)
	{
		const maxon::String character = text.GetPart(i, 1);
		if (character != "\\"_s || i + 1 >= length)
		{
			name += character;
			continue;
		}
		++i;
		const maxon::String escaped = text.GetPart(i, 1);
		if (escaped == "n"_s)
			name += "\n"_s;
		else if (escaped == "r"_s)
			name += "\r"_s;
		else
			name += escaped;
	}
	return name;
}

maxon::String WriteImagerList(const ImagerListValue& list)
{
	maxon::String text = maxon::String(LIST_WORD) + " "_s + maxon::String::IntToString(list.selected);
	for (const ImagerListRow& row : list.rows)
	{
		text += "\n"_s + maxon::String::IntToString(row.layer) + (row.enabled ? " 1 "_s : " 0 "_s) + JsonNumber(row.opacity) + " "_s +
			maxon::String::IntToString(row.engine) + " "_s + EscapeName(row.name);
	}
	return text;
}

maxon::Bool IsImagerListText(const maxon::String& text)
{
	return text.StartsWith(maxon::String(LIST_WORD) + " "_s);
}

maxon::Result<void> ReadImagerList(const maxon::String& text, ImagerListValue& list)
{
	iferr_scope;
	if (!IsImagerListText(text))
		return maxon::IllegalArgumentError(MAXON_SOURCE_LOCATION, "not a description of the Imager's layers"_s);
	maxon::BaseArray<maxon::String> lines;
	text.Split("\n"_s, false, lines) iferr_return;
	list.selected = 0;
	list.rows.Flush();
	maxon::Bool first = true;
	for (const maxon::String& line : lines)
	{
		maxon::Int position = 0;
		if (first)
		{
			first = false;
			NextWord(line, position);
			list.selected = NextWord(line, position).ToInt32() iferr_return;
			continue;
		}
		if (line.IsEmpty())
			continue;
		ImagerListRow row;
		row.layer = NextWord(line, position).ToInt32() iferr_return;
		row.enabled = NextWord(line, position) == "1"_s;
		row.opacity = NextWord(line, position).ToFloat() iferr_return;
		row.engine = NextWord(line, position).ToInt32() iferr_return;
		row.name = UnescapeName(Remainder(line, position));
		list.rows.Append(std::move(row)) iferr_return;
	}
	return maxon::OK;
}

maxon::String WriteImagerCommand(const ImagerCommand& command)
{
	maxon::String text = maxon::String(COMMAND_WORDS[maxon::Int32(command.kind)]) + " "_s + maxon::String::IntToString(command.layer);
	switch (command.kind)
	{
		case IMAGERCOMMAND::SWITCH:
			return text + (command.number != 0.0 ? " 1"_s : " 0"_s);
		case IMAGERCOMMAND::OPACITY:
			return text + " "_s + JsonNumber(command.number) + (command.dragging ? " "_s + maxon::String(DRAG_WORD) : maxon::String());
		case IMAGERCOMMAND::MOVE:
			return text + " "_s + maxon::String::IntToString(maxon::Int32(command.number));
		case IMAGERCOMMAND::RENAME:
			return text + " "_s + command.name;
		default:
			return text;
	}
}

maxon::Result<ImagerCommand> ReadImagerCommand(const maxon::String& text)
{
	iferr_scope;
	ImagerCommand command;
	maxon::Int position = 0;
	const maxon::String word = NextWord(text, position);
	maxon::Int32 kind = 0;
	while (kind < COMMAND_COUNT && !(word == maxon::String(COMMAND_WORDS[kind])))
		++kind;
	if (kind == COMMAND_COUNT)
		return maxon::IllegalArgumentError(MAXON_SOURCE_LOCATION, "the known words are select, switch, opacity, move, rename and remove"_s);
	command.kind = IMAGERCOMMAND(kind);
	iferr (command.layer = NextWord(text, position).ToInt32())
		return maxon::IllegalArgumentError(MAXON_SOURCE_LOCATION, "the second word has to be a layer's number"_s);
	switch (command.kind)
	{
		case IMAGERCOMMAND::RENAME:
		{
			command.name = Remainder(text, position);
			break;
		}
		case IMAGERCOMMAND::SWITCH:
		case IMAGERCOMMAND::OPACITY:
		case IMAGERCOMMAND::MOVE:
		{
			iferr (command.number = NextWord(text, position).ToFloat())
				return maxon::IllegalArgumentError(MAXON_SOURCE_LOCATION, "the third word has to be a number"_s);
			command.dragging = command.kind == IMAGERCOMMAND::OPACITY && Remainder(text, position) == maxon::String(DRAG_WORD);
			break;
		}
		default:
			break;
	}
	return command;
}

maxon::String ImagerEngineNote(maxon::Int32 engine)
{
	if (engine == IMAGERLAYER_ENGINE_CYCLES)
		return " (Cycles)"_s;
	if (engine == IMAGERLAYER_ENGINE_EEVEE)
		return " (Eevee)"_s;
	return maxon::String();
}

} // namespace cyclesrender
