// SPDX-License-Identifier: Apache-2.0
// Edits of the node graph panel for a script (panel_testhook.h).

#include "c4d.h"

#include "../session/json_writer.h"
#include "material_graph.h"
#include "panel_testhook.h"

namespace cyclesrender
{

static maxon::Int FindTitle(const PanelGraph& graph, const maxon::String& title)
{
	for (maxon::Int i = 0; i < graph.nodes.GetCount(); ++i)
	{
		if (graph.nodes[i].title == title)
			return i;
	}
	return NOTOK;
}

static maxon::Result<maxon::String> RunCommand(const maxon::String& command)
{
	iferr_scope;
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	cinema::BaseMaterial* const material = doc ? doc->GetActiveMaterial() : nullptr;
	if (!HasCyclesGraph(material))
		return maxon::IllegalArgumentError(MAXON_SOURCE_LOCATION, "no material of Cycles nodes is active"_s);
	MaterialGraph source(material);
	PanelGraph graph;
	source.Load(graph) iferr_return;
	maxon::BaseArray<maxon::String> words;
	command.Split(" "_s, true, words) iferr_return;
	const maxon::Int fixed = words.IsPopulated() && words[0] == "value"_s ? 4 : words.IsPopulated() && words[0] == "press"_s ? 2 : 1;
	maxon::String title;
	for (maxon::Int i = fixed; i < words.GetCount(); ++i)
		title += (i > fixed ? " "_s : maxon::String()) + words[i];
	const maxon::Int node = FindTitle(graph, title);
	RowRef row;
	const maxon::TimeValue started = maxon::TimeValue::GetTime();
	if (command == "cancel"_s)
	{
		source.CancelValue() iferr_return;
	}
	else if (words.GetCount() == 5 && words[0] == "wire"_s)
	{
		// wire <node> <output> <node> <input>, the nodes by their ids
		GraphEdit edit;
		PanelWire wire;
		for (maxon::Int end = 0; end < 2; ++end)
		{
			RowRef& ref = end ? wire.to : wire.from;
			for (maxon::Int i = 0; i < graph.nodes.GetCount(); ++i)
			{
				for (maxon::Int k = 0; k < graph.nodes[i].rows.GetCount(); ++k)
				{
					if (graph.nodes[i].key.EndsWith(words[1 + 2 * end]) && graph.nodes[i].rows[k].id == words[2 + 2 * end])
						ref = { i, k };
				}
			}
			if (!ref.IsValid())
				return maxon::IllegalArgumentError(MAXON_SOURCE_LOCATION, FormatString("no \"@\" of \"@\"", words[2 + 2 * end], words[1 + 2 * end]));
		}
		edit.add.Append(wire) iferr_return;
		source.Apply(graph, edit) iferr_return;
	}
	else if (words.IsPopulated() && words[0] == "drop"_s)
	{
		PictureTarget target;
		for (maxon::Int i = 0; i < graph.nodes.GetCount() && target.node == NOTOK; ++i)
			target.node = graph.nodes[i].picture ? i : NOTOK;
		maxon::BaseArray<maxon::Url> files;
		files.Append(cinema::MaxonConvert(cinema::Filename(title), cinema::MAXONCONVERTMODE::NONE)) iferr_return;
		maxon::BaseArray<maxon::Vector2d> places;
		places.Append(maxon::Vector2d()) iferr_return;
		NodeKeys made;
		source.DropFiles(graph, files, target, places, made) iferr_return;
	}
	else if (node == NOTOK)
	{
		return maxon::IllegalArgumentError(MAXON_SOURCE_LOCATION, FormatString("no node \"@\"", title));
	}
	else if (words[0] == "solo"_s)
	{
		source.SetSolo(graph, graph.nodes[node].solo ? NOTOK : node) iferr_return;
	}
	else if (words[0] == "press"_s && words.GetCount() > 2)
	{
		for (maxon::Int i = 0; i < graph.nodes[node].rows.GetCount(); ++i)
		{
			if (graph.nodes[node].rows[i].id == words[1])
			{
				source.PressButton(graph, { node, i }) iferr_return;
			}
		}
	}
	else if (words[0] == "value"_s && words.GetCount() > 4)
	{
		for (maxon::Int i = 0; i < graph.nodes[node].rows.GetCount(); ++i)
		{
			if (graph.nodes[node].rows[i].id == words[2])
				row = { node, i };
		}
		if (!row.IsValid())
			return maxon::IllegalArgumentError(MAXON_SOURCE_LOCATION, FormatString("no value \"@\"", words[2]));
		PanelRow& value = graph.nodes[node].rows[row.row];
		if (value.control == CONTROL::TEXT || value.control == CONTROL::OPTION)
		{
			value.text = words[3];
		}
		else if (value.control == CONTROL::COLOR || value.control == CONTROL::VECTOR)
		{
			maxon::BaseArray<maxon::String> parts;
			words[3].Split(","_s, true, parts) iferr_return;
			for (maxon::Int i = 0; i < 3 && i < parts.GetCount(); ++i)
			{
				value.vector[i] = parts[i].ToFloat() iferr_return;
			}
		}
		else
		{
			value.number = words[3].ToFloat() iferr_return;
		}
		source.SetValue(graph, row, words[1] == "first"_s ? VALUESTEP::FIRST : words[1] == "next"_s ? VALUESTEP::NEXT : VALUESTEP::WHOLE) iferr_return;
	}
	const maxon::Float64 took = (maxon::TimeValue::GetTime() - started).GetMilliseconds();
	source.Load(graph) iferr_return;
	JsonWriter json;
	json.BeginObject();
	json.Float("ms", took);
	if (row.IsValid())
		json.Float("number", graph.GetRow(row).number);
	if (node != NOTOK)
		json.Bool("solo", graph.nodes[node].solo);
	json.EndObject();
	return json.GetText();
}

maxon::String NodePanelAnswer(const maxon::String& command)
{
	iferr (const maxon::String answer = RunCommand(command))
		return FormatString("{\"problem\":@}", JsonQuoted(err.GetMessage()));
	return answer;
}

} // namespace cyclesrender
