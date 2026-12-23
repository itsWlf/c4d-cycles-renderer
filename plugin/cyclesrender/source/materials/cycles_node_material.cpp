// SPDX-License-Identifier: Apache-2.0
// Writes a material of Cycles nodes as Blender's node graph, node for node
// (cycles_node_material.h).

#include "c4d.h"
#include "c4d_basematerial.h"
#include "maxon/datadescription_nodes.h"
#include "maxon/derived_nodeattributes.h"
#include "maxon/graph.h"
#include "maxon/graph_basics.h"
#include "maxon/graph_helper.h"
#include "maxon/hashmap.h"
#include "maxon/nodesgraph.h"
#include "maxon/url.h"
#include "maxon/uuid.h"

#include "../nodespace/cycles_nodes.h"
#include "../nodespace/osl_script.h"
#include "../nodespace/picture_sequence.h"
#include "../scene/splat_export.h"
#include "../session/blender_install.h"
#include "../session/json_writer.h"
#include "../sdk_compat.h"
#include "cycles_curves.h"
#include "cycles_node_material.h"
#include "material_export.h"
#include "osl_export.h"

namespace cyclesrender
{

// A node of the Cinema 4D graph and where it went.
struct PlacedNode
{
	maxon::GraphNode node;
	const CyclesNode* definition = nullptr;
	maxon::Int index = NOTOK;     ///< in the Blender graph; NOTOK for the Material Output, a World Output and a node left out
	maxon::Bool leftOut = false;  ///< the Blender in use does not have this node (CyclesNode::since)
	maxon::Bool worldOutput = false;  ///< a World Output (a world material's end)
	maxon::Bool materialOutput = false;  ///< a Material Output
};

// Whether the Blender in use has what came with version @p since (the table's "since",
// tools/make_nodes.py). An exporter without a version (0) has everything.
static maxon::Bool Lacks(const MaterialExporter& exporter, maxon::Int32 since)
{
	return exporter.GetBlenderVersion() != 0 && since > exporter.GetBlenderVersion();
}

// "needs Blender 5.3 or newer; Blender 5.2.3 LTS renders the material without it"
static maxon::String NeedsNewer(const MaterialExporter& exporter, maxon::Int32 since)
{
	const maxon::String inUse = exporter.GetBlenderVersionText().IsPopulated() ? exporter.GetBlenderVersionText() : BlenderVersionName(exporter.GetBlenderVersion());
	return FormatString("needs Blender @ or newer; Blender @ renders the material without it", BlenderVersionName(since), inUse);
}

// The version from which the chosen option of a dropdown exists: a third part of its entry in the
// table's items ("LIGHT|Light|503"), else the setting's own.
static maxon::Int32 OptionSince(const CyclesProperty& property, const maxon::String& option)
{
	maxon::Int32 since = property.since;
	maxon::String(property.items).Split(";"_s, true, [&](const maxon::String& item) -> maxon::Result<maxon::Bool>
		{
			iferr_scope;
			maxon::Int part = 0;
			maxon::Bool chosen = false;
			item.Split("|"_s, true, [&](const maxon::String& text) -> maxon::Result<maxon::Bool>
				{
					iferr_scope;
					if (part == 0)
					{
						chosen = text == option;
					}
					else if (part == 2 && chosen)
					{
						since = text.ToInt32() iferr_return;
					}
					++part;
					return true;
				}) iferr_return;
			return !chosen;
		}) iferr_ignore("A malformed entry counts as old as its setting.");
	return since;
}

// The table's entry for @p node (nodespace/cycles_nodes.h), or the one its script gives an OSL Script node
// (nodespace/osl_script.h); nullptr for a node that is not a Cycles node.
static maxon::Result<const CyclesNode*> DefinitionOf(const maxon::GraphNode& node)
{
	return FindCyclesNodeOf(node);
}

// A port's id from the table's text.
static maxon::Result<maxon::Id> PortId(const maxon::Char* text)
{
	iferr_scope;
	maxon::Id id;
	id.Init(maxon::String(text)) iferr_return;
	return id;
}

// The output port wired into an input port; invalid when nothing is.
static maxon::Result<maxon::GraphNode> WiredOutput(const maxon::GraphNode& port)
{
	iferr_scope;
	maxon::GraphNode output;
	port.GetConnections(maxon::PORT_DIR::INPUT, [&output](const maxon::GraphConnection& connection) -> maxon::Result<maxon::Bool>
		{
			output = connection.first;
			return false;
		}) iferr_return;
	return output;
}

// Cinema 4D's own Wire Rerouter: a node of no kind that hands its one input ("in") on to its output ("out").
// It can stand in a Cycles graph (docs/reference/c4d-sdk.md, "Node space"); a wire is followed through it.
static maxon::Result<maxon::Bool> IsReroute(const maxon::GraphNode& node)
{
	iferr_scope;
	if (!node.IsValid())
		return false;
	const maxon::IdAndVersion asset = OptOrDefault(node.GetValue<decltype(maxon::nodes::AssetId)>()) iferr_return;
	return asset.Get<0>() == maxon::Id("net.maxon.node.reroute");
}

// A group of the Node Editor: a node that holds other nodes (measured: it has no asset id, its inner nodes
// keep their ids, and GetInnerNodes of the graph's root yields them too, with paths like "group/node";
// docs/reference/c4d-sdk.md, "Node space"). Nothing of Blender's graph stands for it: its inner nodes are
// written as if they stood in the graph, and the wires across its border are followed (ThroughBorders).
// A group may hold no node at all and only pass its inputs to its outputs (measured in a production scene of Redshift
// materials: five of its seven groups): a node without an asset id counts as a group too.
static maxon::Result<maxon::Bool> IsGroup(const maxon::GraphNode& node)
{
	iferr_scope;
	if (!node.IsValid())
		return false;
	const maxon::IdAndVersion asset = OptOrDefault(node.GetValue<decltype(maxon::nodes::AssetId)>()) iferr_return;
	if (asset.Get<0>().IsEmpty() && node.GetKind() == maxon::NODE_KIND::NODE)
		return true;
	maxon::Bool holds = false;
	node.GetChildren([&holds](const maxon::GraphNode&) -> maxon::Result<maxon::Bool>
		{
			holds = true;
			return false;
		}, maxon::NODE_KIND::NODE) iferr_return;
	return holds;
}

// The output a wire really comes from. @p port is what is wired into an input: the output of a node, or
// - a Wire Rerouter's output: then what is wired into the rerouter counts;
// - a group's own input port (for a node inside the group): then what is wired into that port from outside;
// - a group's own output port (for a node outside): then what is wired into that port from inside;
// through any number of them. Invalid when the chain ends at a port nothing is wired into (a group's input
// that holds a value: the inner input's effective value is then that value, measured).
maxon::Result<maxon::GraphNode> ThroughBorders(maxon::GraphNode port)
{
	iferr_scope;
	// (The guard ends a chain that never arrives: wires in a loop, which a damaged graph could hold.)
	for (maxon::Int guard = 0; port.IsValid() && guard < 1024; ++guard)
	{
		const maxon::GraphNode owner = port.GetAncestor(maxon::NODE_KIND::NODE) iferr_return;
		const maxon::Bool reroute = IsReroute(owner) iferr_return;
		if (reroute)
		{
			const maxon::GraphNode inputs = owner.GetInputs() iferr_return;
			const maxon::GraphNode in = inputs.FindChild(maxon::Id("in")) iferr_return;
			if (!in.IsValid())
				return maxon::GraphNode();
			port = WiredOutput(in) iferr_return;
			continue;
		}
		const maxon::Bool group = IsGroup(owner) iferr_return;
		if (!group)
			return port;
		port = WiredOutput(port) iferr_return;
	}
	return maxon::GraphNode();
}

// Whether a wire leads into or out of @p node.
static maxon::Result<maxon::Bool> IsWired(const maxon::GraphNode& node)
{
	iferr_scope;
	maxon::Bool wired = false;
	auto found = [&wired](const maxon::GraphNode&) -> maxon::Result<maxon::Bool>
	{
		wired = true;
		return false;
	};
	maxon::GraphModelHelper::GetDirectPredecessors(node, maxon::NODE_KIND::NODE, found) iferr_return;
	if (!wired)
	{
		maxon::GraphModelHelper::GetDirectSuccessors(node, maxon::NODE_KIND::NODE, found) iferr_return;
	}
	return wired;
}

// The value of a setting on a node, as JSON text, by the setting's kind in the table (nodespace/cycles_nodes.h: 'e' an
// option, 'b', 'i', 'f', 'c' a colour, 'v' a vector, else text). An option's identifier and a number are written as they
// are: only text is quoted for JSON.
static maxon::Result<maxon::String> PropertyJson(const maxon::GraphNode& port, const CyclesProperty& property)
{
	iferr_scope;
	switch (property.kind)
	{
		case 'e':
		{
			maxon::Id fallback;
			fallback.Init(maxon::String(property.text)) iferr_return;
			const maxon::Id value = port.GetEffectivePortValue<maxon::Id>().GetValueOr(fallback) iferr_return;
			return "\""_s + value.ToString() + "\""_s;
		}
		case 'b':
		{
			const maxon::Bool value = port.GetEffectivePortValue<maxon::Bool>().GetValueOr(property.number != 0.0) iferr_return;
			return value ? "true"_s : "false"_s;
		}
		case 'i':
		{
			const maxon::Int value = port.GetEffectivePortValue<maxon::Int>().GetValueOr(maxon::Int(property.number)) iferr_return;
			return maxon::String::IntToString(value);
		}
		case 'f':
		{
			const maxon::Float value = port.GetEffectivePortValue<maxon::Float>().GetValueOr(maxon::Float(property.number)) iferr_return;
			return JsonNumber(value);
		}
		case 'c':
		{
			const maxon::Vector fallback = GetCyclesPropertyVector(property);
			const maxon::Color value = port.GetEffectivePortValue<maxon::Color>().GetValueOr(maxon::Color(fallback.x, fallback.y, fallback.z)) iferr_return;
			return FormatString("[@, @, @]", JsonNumber(value.r), JsonNumber(value.g),
				JsonNumber(value.b));
		}
		case 'v':
		{
			const maxon::Vector value = port.GetEffectivePortValue<maxon::Vector>().GetValueOr(GetCyclesPropertyVector(property)) iferr_return;
			return FormatString("[@, @, @]", JsonNumber(value.x), JsonNumber(value.y),
				JsonNumber(value.z));
		}
		default:
		{
			// Text the user typed (an attribute or UV map name): it may hold quotes and backslashes.
			const maxon::String value = port.GetEffectivePortValue<maxon::String>().GetValueOr(maxon::String(property.text)) iferr_return;
			return JsonQuoted(value);
		}
	}
}

// The default of a setting, as PropertyJson() writes a value.
static maxon::String DefaultPropertyJson(const CyclesProperty& property)
{
	switch (property.kind)
	{
		case 'e': return "\""_s + maxon::String(property.text) + "\""_s;
		case 'b': return property.number != 0.0 ? "true"_s : "false"_s;
		case 'i': return maxon::String::IntToString(maxon::Int(property.number));
		case 'f': return JsonNumber(maxon::Float(property.number));
		case 'c':
		case 'v':
		{
			const maxon::Vector value = GetCyclesPropertyVector(property);
			return FormatString("[@, @, @]", JsonNumber(value.x), JsonNumber(value.y),
				JsonNumber(value.z));
		}
		default: return "\""_s + maxon::String(property.text) + "\""_s;
	}
}

// Whether an input holds its default (what the table says Blender's is).
static maxon::Result<maxon::Bool> SocketAtDefault(const maxon::GraphNode& port, const CyclesSocket& socket)
{
	iferr_scope;
	switch (socket.kind)
	{
		case 'f':
		{
			const maxon::Float value = port.GetEffectivePortValue<maxon::Float>().GetValueOr(maxon::Float(socket.value[0])) iferr_return;
			return maxon::Abs(value - socket.value[0]) < 1.0e-6;
		}
		case 'i':
		{
			const maxon::Int value = port.GetEffectivePortValue<maxon::Int>().GetValueOr(maxon::Int(socket.value[0])) iferr_return;
			return value == maxon::Int(socket.value[0]);
		}
		case 'b':
		{
			const maxon::Bool value = port.GetEffectivePortValue<maxon::Bool>().GetValueOr(socket.value[0] != 0.0) iferr_return;
			return value == (socket.value[0] != 0.0);
		}
		case 'c':
		{
			const maxon::Color value = port.GetEffectivePortValue<maxon::Color>().GetValueOr(maxon::Color(socket.value[0], socket.value[1], socket.value[2])) iferr_return;
			return maxon::Abs(value.r - socket.value[0]) < 1.0e-6 && maxon::Abs(value.g - socket.value[1]) < 1.0e-6 && maxon::Abs(value.b - socket.value[2]) < 1.0e-6;
		}
		case 'v':
		{
			const maxon::Vector value = port.GetEffectivePortValue<maxon::Vector>().GetValueOr(maxon::Vector(socket.value[0], socket.value[1], socket.value[2])) iferr_return;
			return maxon::Abs(value.x - socket.value[0]) < 1.0e-6 && maxon::Abs(value.y - socket.value[1]) < 1.0e-6 && maxon::Abs(value.z - socket.value[2]) < 1.0e-6;
		}
		case 't':
		{
			const maxon::String value = port.GetEffectivePortValue<maxon::String>().GetValueOr(maxon::String(socket.text)) iferr_return;
			return value == maxon::String(socket.text);
		}
		default: return true;   // a shader input has no value of its own
	}
}

// Gives the input @p socket of the node @p node of @p graph the value of its port, with nothing wired in.
static maxon::Result<void> WriteInputValue(MaterialExporter& exporter, NodeGraph& graph, maxon::Int node, const maxon::GraphNode& port, const CyclesSocket& socket,
	const maxon::String& materialName)
{
	iferr_scope;
	switch (socket.kind)
	{
		case 'f':
		{
			const maxon::Float value = port.GetEffectivePortValue<maxon::Float>().GetValueOr(maxon::Float(socket.value[0])) iferr_return;
			graph.SetInput(node, socket.identifier, maxon::Float64(value));
			break;
		}
		case 'i':
		{
			const maxon::Int value = port.GetEffectivePortValue<maxon::Int>().GetValueOr(maxon::Int(socket.value[0])) iferr_return;
			graph.SetInput(node, socket.identifier, maxon::Float64(value));
			break;
		}
		case 'b':
		{
			const maxon::Bool value = port.GetEffectivePortValue<maxon::Bool>().GetValueOr(socket.value[0] != 0.0) iferr_return;
			graph.SetInputJson(node, socket.identifier, value ? "true"_s : "false"_s);
			break;
		}
		case 'c':
		{
			const maxon::Color value = port.GetEffectivePortValue<maxon::Color>().GetValueOr(maxon::Color(socket.value[0], socket.value[1], socket.value[2])) iferr_return;
			graph.SetInput(node, socket.identifier, cinema::Vector(value.r, value.g, value.b));
			break;
		}
		case 'v':
		{
			const maxon::Vector value = port.GetEffectivePortValue<maxon::Vector>().GetValueOr(maxon::Vector(socket.value[0], socket.value[1], socket.value[2])) iferr_return;
			graph.SetInput(node, socket.identifier, cinema::Vector(value.x, value.y, value.z));
			break;
		}
		case 't':
		{
			const maxon::String value = port.GetEffectivePortValue<maxon::String>().GetValueOr(maxon::String(socket.text)) iferr_return;
			graph.SetInputJson(node, socket.identifier, JsonQuoted(value));
			break;
		}
		case 'p':
		{
			// A file an OSL script reads by its name.
			const maxon::Url url = port.GetEffectivePortValue<maxon::Url>().GetValueOr(maxon::Url()) iferr_return;
			const maxon::String path = OslFileValue(exporter, url, materialName, socket.identifier) iferr_return;
			graph.SetInputJson(node, socket.identifier, JsonQuoted(path));
			break;
		}
		default: break;   // a shader input with nothing wired in
	}
	return maxon::OK;
}

// The stops of a Color Ramp node as the node's `color_ramp` (protocol.md, "Node graphs").
// Cinema 4D's node descriptions have no gradient control, so the stops are plain settings of
// the node: "ramp:stops" says how many count ("s2" to "s32"), and each has "ramp:position_<n>",
// "ramp:color_<n>" and "ramp:alpha_<n>" (n from 1; up to 8 before 0.4.0, 32 since, Blender's own
// limit: tools/make_nodes.py, RAMP_MAX_STOPS). Blender wants them in rising order of position.
static maxon::Result<maxon::String> ColorRampJson(const maxon::GraphNode& inputs, const CyclesNode& definition)
{
	iferr_scope;

	struct Stop
	{
		maxon::Float position = 0.0;
		maxon::Color color;
		maxon::Float alpha = 1.0;
	};
	static const maxon::Int MAX_STOPS = 32;
	Stop stops[MAX_STOPS];
	maxon::Int count = 2;
	maxon::String interpolation = "LINEAR"_s;

	for (maxon::Int i = 0; i < definition.propertyCount; ++i)
	{
		const CyclesProperty& property = definition.properties[i];
		const maxon::String name(property.identifier);
		if (!name.StartsWith("ramp:"_s))
			continue;
		const maxon::Id id = PortId(property.port) iferr_return;
		const maxon::GraphNode port = inputs.FindChild(id) iferr_return;
		if (!port.IsValid())
			continue;
		if (property.kind == 'e')
		{
			maxon::Id fallback;
			fallback.Init(maxon::String(property.text)) iferr_return;
			const maxon::Id chosenId = port.GetEffectivePortValue<maxon::Id>().GetValueOr(fallback) iferr_return;
			const maxon::String chosen = chosenId.ToString();
			if (name == "ramp:interpolation"_s)
				interpolation = chosen;
			else if (chosen.StartsWith("s"_s))   // "ramp:stops": "s2" to "s32"
				count = maxon::ClampValue(maxon::Int(ResultOr(chosen.GetPart(1, chosen.GetLength() - 1).ToInt(), maxon::Int64(2))), maxon::Int(1), MAX_STOPS);
			continue;
		}
		// "ramp:position_12": the stop's number after the last "_".
		const maxon::Int bar = name.FindLastIndex('_');
		const maxon::Int index = bar < 0 ? NOTOK : maxon::Int(ResultOr(name.GetPart(bar + 1, name.GetLength() - bar - 1).ToInt(), maxon::Int64(0))) - 1;
		if (index < 0 || index >= MAX_STOPS)
			continue;
		if (property.kind == 'c')
		{
			const maxon::Vector fallback = GetCyclesPropertyVector(property);
			stops[index].color = port.GetEffectivePortValue<maxon::Color>().GetValueOr(maxon::Color(fallback.x, fallback.y, fallback.z)) iferr_return;
		}
		else
		{
			const maxon::Float value = port.GetEffectivePortValue<maxon::Float>().GetValueOr(maxon::Float(property.number)) iferr_return;
			if (name.StartsWith("ramp:position_"_s))
				stops[index].position = maxon::ClampValue(value, 0.0, 1.0);
			else
				stops[index].alpha = value;
		}
	}

	// In rising order of position; stops at one position keep their order.
	for (maxon::Int i = 1; i < count; ++i)
	{
		for (maxon::Int k = i; k > 0 && stops[k].position < stops[k - 1].position; --k)
			std::swap(stops[k], stops[k - 1]);
	}

	maxon::String json = "{\"interpolation\": \""_s + interpolation + "\", \"elements\": ["_s;
	for (maxon::Int i = 0; i < count; ++i)
	{
		const Stop& stop = stops[i];
		json += FormatString("@[@, @, @, @, @]", i > 0 ? ", "_s : ""_s, JsonNumber(stop.position),
			JsonNumber(stop.color.r), JsonNumber(stop.color.g),
			JsonNumber(stop.color.b), JsonNumber(stop.alpha));
	}
	return json + "]}"_s;
}

// The image of an Image or Environment Texture node: an `image` item for its file, in the colour space chosen by name (@p space) or by kind.
static maxon::Result<void> WriteImage(MaterialExporter& exporter, NodeGraph& graph, const PlacedNode& entry, const maxon::String& materialName, const maxon::Url& imageUrl,
	maxon::Bool imageIsColor, const maxon::String& imageSpace, maxon::Int frameStart, maxon::Int frameEnd)
{
	iferr_scope;
	ImageSequence sequence = GetImageSequence(entry.node) iferr_return;
	if (!sequence.on && frameEnd > frameStart)
	{
		// (Dropped on Cinema 4D's Node Editor, which stores the two numbers only, or in a scene from before 0.5.0.)
		exporter.Warn(FormatString("Material \"@\": the file of an @ node is one of a sequence (frames @ to @), but its Source is \"Single Image\", so it is used as one image. "
			"For the sequence set Source to \"Image Sequence\" and press \"Detect Frames\".", materialName, maxon::String(entry.definition->label), frameStart, frameEnd));
	}
	if (!imageUrl.IsPopulated())
	{
		exporter.Warn(FormatString("Material \"@\": an @ node names no file.", materialName, maxon::String(entry.definition->label)));
	}
	else
	{
		// A path relative to the document's folder, a file of the Asset Browser, or a plain one,
		// found the way Cinema 4D finds a bitmap's (MaterialExporter::ResolveImageUrl).
		maxon::String problem;
		const maxon::String imagePath = exporter.ResolveImageUrl(imageUrl, problem) iferr_return;
		if (problem.IsPopulated())
			exporter.Warn(FormatString("Material \"@\": @ node: @", materialName, maxon::String(entry.definition->label), problem));
		if (imagePath.IsPopulated())
		{
			if (sequence.on)
			{
				const maxon::Int32 number = sequence.GetNumber(exporter.GetFrame());
				const cinema::Filename shown = GetSplatSequenceFile(cinema::Filename(imagePath), number);
				if (!shown.IsPopulated())
				{
					sequence.on = false;
					exporter.Warn(FormatString("Material \"@\": the Source of an @ node is \"Image Sequence\", but the name of its file has no number: @. It is used as one image.",
						materialName, maxon::String(entry.definition->label), imagePath));
				}
				else if (number < 0 || !cinema::GeFExist(shown))
				{
					exporter.Warn(FormatString("Material \"@\": the image sequence of an @ node has no file for frame @: @ was not found. Blender shows pink there.",
						materialName, maxon::String(entry.definition->label), exporter.GetFrame(), shown.GetString()));
				}
			}
			const ImageSequence* const played = sequence.on ? &sequence : nullptr;
			maxon::String image;
			if (imageSpace.IsPopulated())
			{
				image = exporter.GetFileImageIdAs(imagePath, imageSpace, played) iferr_return;
			}
			else
			{
				image = exporter.GetFileImageId(imagePath, imageIsColor, NOTOK, played) iferr_return;
			}
			graph.SetProperty(entry.index, "image", image);
		}
	}
	return maxon::OK;
}

// ---- Solo (0.5.0) ----------------------------------------------------------------------------------------------------
// A node soloed in the graph, by the node graph panel or by Cinema 4D's Node Editor, is what the material shows. Only what is
// sent changes; the graph stays as it is.

// The output of the soloed node, or the output soloed itself; invalid when nothing is, when the node is gone, and for a node without an output in sight
// (the Material Output: the whole graph).
static maxon::Result<maxon::GraphNode> FindSoloPort(const maxon::GraphModelRef& model, const cinema::BaseMaterial* material)
{
	iferr_scope;
	maxon::NodePath path;
	static_cast<const cinema::NodeMaterial*>(material)->GetSoloNodePath(maxon::Id(CYCLES_NODESPACE_ID), path) iferr_return;
	const maxon::GraphNode found = path.IsEmpty() ? maxon::GraphNode() : model.GetNode(path);
	if (!found.IsValid() || found.GetKind() == maxon::NODE_KIND::OUTPORT)
		return found;
	if (found.GetKind() != maxon::NODE_KIND::NODE)
		return maxon::GraphNode();
	const CyclesNode* const definition = DefinitionOf(found) iferr_return;
	const maxon::GraphNode outputs = found.GetOutputs() iferr_return;
	for (maxon::Int i = 0; definition && i < definition->outputCount; ++i)
	{
		const maxon::Bool shown = IsCyclesSocketShown(found, *definition, definition->outputs[i]) iferr_return;
		if (!shown)
			continue;
		const maxon::Id id = PortId(definition->outputs[i].port) iferr_return;
		return outputs.FindChild(id);
	}
	// A folder or a rerouter: the first output it has.
	maxon::GraphNode first;
	if (!definition)
	{
		outputs.GetChildren([&first](const maxon::GraphNode& port) -> maxon::Result<maxon::Bool>
			{
				first = port;
				return false;
			}, maxon::NODE_KIND::PORT_MASK) iferr_return;
	}
	return first;
}

// What shows @p output, which the soloed @p port gives, as a surface (or with @p world as a world): a shader as it is, a colour,
// number or vector as light of that value.
static maxon::Result<NodeOutput> ShowSolo(MaterialExporter& exporter, NodeGraph& graph, const maxon::GraphNode& port, const NodeOutput& output, const maxon::String& materialName,
	maxon::Bool world)
{
	iferr_scope;
	const maxon::GraphNode owner = port.GetAncestor(maxon::NODE_KIND::NODE) iferr_return;
	const maxon::String name = OptOrDefault(owner.GetValue<decltype(maxon::EffectiveName)>()) iferr_return;
	exporter.Warn(FormatString("Material \"@\": its node \"@\" is soloed; the material shows this node alone until its Solo is switched off.", materialName, name));
	const CyclesNode* const definition = FindCyclesNodeByType(graph.GetNodeType(output.node));
	for (maxon::Int i = 0; definition && i < definition->outputCount; ++i)
	{
		if (output.socket == maxon::String(definition->outputs[i].identifier) && definition->outputs[i].kind == 's')
			return output;
	}
	const maxon::Int light = graph.Add(world ? "ShaderNodeBackground" : "ShaderNodeEmission") iferr_return;
	graph.Link(output, light, "Color") iferr_return;
	graph.SetInput(light, "Strength", 1.0);
	return NodeOutput { light, world ? "Background"_s : "Emission"_s };
}

// The output of a kind (Material Outputs, or World Outputs) that counts for the engine, as Blender chooses it
// (ntreeShaderOutputNode, measured on Blender 5.0 to 5.3: docs/reference/blender.md, "Several output nodes"):
// only outputs whose Target is All or the engine's; one of the engine's beats one for All; of the outputs of
// that Target the first marked "Active Output", else the first. "First" is the order of the walk
// (GetInnerNodes). Blender keeps one output of a kind marked; the Node Editor cannot, so of several marked the
// first counts. Nothing marked (every material saved before 0.3.0) and every Target All: the first, as before.
// NOTOK when no output of the kind fits the engine (@p others then says whether there are outputs of it).
static maxon::Result<maxon::Int> ChooseOutput(const maxon::BaseArray<PlacedNode>& placed, maxon::Bool world, maxon::Bool eevee, maxon::Bool& others)
{
	iferr_scope;
	others = false;
	const maxon::String engineTarget = eevee ? "\"EEVEE\""_s : "\"CYCLES\""_s;
	maxon::Int chosen = NOTOK;
	maxon::Bool chosenExact = false;
	maxon::Bool chosenMarked = false;
	for (maxon::Int i = 0; i < placed.GetCount(); ++i)
	{
		const PlacedNode& entry = placed[i];
		if (entry.leftOut || (world ? !entry.worldOutput : !entry.materialOutput))
			continue;
		others = true;
		const maxon::GraphNode inputs = entry.node.GetInputs() iferr_return;
		maxon::String target = "\"ALL\""_s;
		maxon::Bool marked = false;
		for (maxon::Int p = 0; p < entry.definition->propertyCount; ++p)
		{
			const CyclesProperty& property = entry.definition->properties[p];
			const maxon::CString identifier(property.identifier);
			if (identifier != "target"_cs && identifier != "is_active_output"_cs)
				continue;
			const maxon::Id id = PortId(property.port) iferr_return;
			const maxon::GraphNode port = inputs.FindChild(id) iferr_return;
			if (!port.IsValid())
				continue;
			if (identifier == "target"_cs)
			{
				target = PropertyJson(port, property) iferr_return;
			}
			else
			{
				marked = port.GetEffectivePortValue<maxon::Bool>().GetValueOr(false) iferr_return;
			}
		}
		const maxon::Bool exact = target == engineTarget;
		if (!exact && target != "\"ALL\""_s)
			continue;
		if (chosen == NOTOK || (exact && !chosenExact) || (exact == chosenExact && marked && !chosenMarked))
		{
			chosen = i;
			chosenExact = exact;
			chosenMarked = marked;
		}
	}
	return chosen;
}

maxon::Bool IsCyclesNodeMaterial(const cinema::BaseMaterial* material)
{
	return material && material->GetType() == Mmaterial && static_cast<const cinema::NodeMaterial*>(material)->HasSpace(maxon::Id(CYCLES_NODESPACE_ID));
}

maxon::Bool IsCyclesWorldMaterial(const cinema::BaseMaterial* material)
{
	if (!IsCyclesNodeMaterial(material))
		return false;
	iferr (const maxon::nodes::NodesGraphModelRef model = static_cast<const cinema::NodeMaterial*>(material)->GetGraph(maxon::Id(CYCLES_NODESPACE_ID)))
		return false;
	if (!model)
		return false;
	maxon::Bool found = false;
	iferr (model.GetViewRoot().GetInnerNodes(maxon::NODE_KIND::NODE, false, [&found](const maxon::GraphNode& node) -> maxon::Result<maxon::Bool>
		{
			iferr_scope;
			const CyclesNode* const definition = DefinitionOf(node) iferr_return;
			found = found || (definition && maxon::CString(definition->type) == "ShaderNodeOutputWorld"_cs);
			return !found;
		}))
		return false;
	return found;
}

maxon::Result<maxon::Bool> BuildCyclesNodeSurface(MaterialExporter& exporter, NodeGraph& graph, cinema::BaseMaterial* material,
	NodeOutput& surface, NodeOutput& displacement, CyclesMaterialSettings& settings, CyclesWorldOutputs* world, NodeOutput* volume, NodeOutput* inside)
{
	iferr_scope;

	const maxon::Id space(CYCLES_NODESPACE_ID);
	const cinema::NodeMaterial* const nodeMaterial = static_cast<const cinema::NodeMaterial*>(material);
	if (!nodeMaterial->HasSpace(space))
		return false;
	const maxon::nodes::NodesGraphModelRef model = nodeMaterial->GetGraph(space) iferr_return;
	if (!model)
		return false;
	return BuildCyclesNodeSurface(exporter, graph, model, material->GetName(), surface, displacement, settings, world, material, volume, inside);
}

maxon::Result<void> WriteCyclesGraphMaterial(MaterialExporter& exporter, const maxon::GraphModelRef& model, const maxon::String& id)
{
	iferr_scope;

	NodeGraph graph;
	const maxon::Int output = graph.Add("ShaderNodeOutputMaterial") iferr_return;
	NodeOutput surface;
	NodeOutput displacement;
	CyclesMaterialSettings settings;
	BuildCyclesNodeSurface(exporter, graph, model, id, surface, displacement, settings) iferr_return;
	if (!surface.IsValid())
	{
		// Only a displacement is wired in, or the graph is empty: the surface shows nothing.
		const maxon::Int transparent = graph.Add("ShaderNodeBsdfTransparent") iferr_return;
		surface = NodeOutput { transparent, "BSDF"_s };
	}
	graph.Link(surface, output, "Surface") iferr_return;
	if (displacement.IsValid())
	{
		graph.Link(displacement, output, "Displacement") iferr_return;
	}

	JsonWriter& json = exporter.GetWriter().BeginItem("material", id);
	graph.Write(json);
	if (!settings.names.IsEmpty())
	{
		json.BeginObject("props");
		for (maxon::Int i = 0; i < settings.names.GetCount(); ++i)
			json.Raw(settings.names[i], settings.values[i]);
		json.EndObject();
	}
	exporter.GetWriter().EndItem();
	return maxon::OK;
}

maxon::Result<maxon::Bool> BuildCyclesNodeSurface(MaterialExporter& exporter, NodeGraph& graph, const maxon::GraphModelRef& model,
	const maxon::String& materialName, NodeOutput& surface, NodeOutput& displacement, CyclesMaterialSettings& settings, CyclesWorldOutputs* world,
	const cinema::BaseMaterial* material, NodeOutput* volume, NodeOutput* inside)
{
	iferr_scope;

	// Every node first, so that wires can refer to nodes that come later.
	maxon::BaseArray<PlacedNode> placed;
	maxon::HashMap<maxon::String, maxon::Int> byName;
	const maxon::GraphNode root = model.GetViewRoot();
	root.GetInnerNodes(maxon::NODE_KIND::NODE, false, [&](const maxon::GraphNode& node) -> maxon::Result<maxon::Bool>
		{
			iferr_scope;
			PlacedNode entry;
			entry.node = node;
			entry.definition = DefinitionOf(node) iferr_return;
			if (!entry.definition)
			{
				// A Wire Rerouter and a group are no nodes of Blender's graph: the wires through a rerouter and
				// across a group's border are followed (source()), and a group's inner nodes come by themselves.
				const maxon::Bool reroute = IsReroute(node) iferr_return;
				const maxon::Bool group = IsGroup(node) iferr_return;
				if (reroute || group)
					return true;
				// Not a node of the table (one of Cinema 4D's own): left out with
				// its wires. One without wires changes nothing (a scaffold has none) and is not named.
				const maxon::Bool wired = IsWired(node) iferr_return;
				if (wired)
				{
					const maxon::String name = OptOrDefault(node.GetValue<decltype(maxon::EffectiveName)>()) iferr_return;
					exporter.Warn(FormatString("Material \"@\": the \"@\" node is not a Cycles node and is not translated; what it is wired into takes its own value.",
						materialName, name));
				}
				return true;
			}
			entry.worldOutput = maxon::CString(entry.definition->type) == "ShaderNodeOutputWorld"_cs;
			entry.materialOutput = maxon::CString(entry.definition->asset) == maxon::CString(CYCLES_OUTPUT_NODE_ID);
			if (!entry.materialOutput && !entry.worldOutput)
			{
				if (Lacks(exporter, entry.definition->since))
				{
					// Left out with its wires: what it is wired into takes its own value.
					entry.leftOut = true;
					exporter.Warn(FormatString("Material \"@\": the @ node @; what it is wired into takes its own value.", materialName,
						maxon::String(entry.definition->label), NeedsNewer(exporter, entry.definition->since)));
				}
				else
				{
					entry.index = graph.Add(entry.definition->type) iferr_return;
					// The node's own name, where it has one other than its kind's, as its label (never sent): a material converted
					// from Cycles nodes names its nodes after it (0.4.0; materials/convert_from_cycles.h). A node a script or
					// a drop made can carry its kind's name ("Image Texture"), which says nothing.
					const maxon::String own = OptOrDefault(node.GetValue<decltype(maxon::NODE::BASE::NAME)>()) iferr_return;
					if (own.IsPopulated() && own != maxon::String(entry.definition->label))
						graph.SetLabel(entry.index, own);
				}
			}
			// (By its path: the ids of nodes in two groups can be the same, measured.)
			byName.Insert(node.GetPath().ToString(), placed.GetCount()) iferr_return;
			placed.Append(std::move(entry)) iferr_return;
			return true;
		}) iferr_return;
	if (placed.IsEmpty())
		return false;

	// The source of what is wired into an input, as an output of the Blender graph. A wire from a
	// node or an output the Blender in use lacks is left out (`versionDropped` says so).
	maxon::Bool versionDropped = false;
	auto outputOf = [&](const maxon::GraphNode& wired) -> maxon::Result<NodeOutput>
	{
		iferr_scope;
		versionDropped = false;
		const maxon::GraphNode output = ThroughBorders(wired) iferr_return;
		if (!output.IsValid())
			return NodeOutput();
		const maxon::GraphNode owner = output.GetAncestor(maxon::NODE_KIND::NODE) iferr_return;
		const auto* const known = owner.IsValid() ? byName.Find(owner.GetPath().ToString()) : nullptr;
		if (!known)
			return NodeOutput();
		const PlacedNode& from = placed[known->GetValue()];
		versionDropped = from.leftOut;
		if (from.index == NOTOK)
			return NodeOutput();
		const maxon::CString portName = output.GetId().ToCString();
		for (maxon::Int i = 0; i < from.definition->outputCount; ++i)
		{
			const CyclesSocket& socket = from.definition->outputs[i];
			if (portName != maxon::CString(socket.port))
				continue;
			if (Lacks(exporter, socket.since))
			{
				versionDropped = true;
				exporter.Warn(FormatString("Material \"@\": the @ output of the @ node @; what it is wired into takes its own value.", materialName,
					maxon::String(socket.label), maxon::String(from.definition->label), NeedsNewer(exporter, socket.since)));
				return NodeOutput();
			}
			return NodeOutput { from.index, maxon::String(socket.identifier) };
		}
		return NodeOutput();
	};
	auto source = [&](const maxon::GraphNode& port) -> maxon::Result<NodeOutput>
	{
		iferr_scope;
		const maxon::GraphNode wired = WiredOutput(port) iferr_return;
		return outputOf(wired);
	};
	maxon::Bool surfaceDropped = false;
	maxon::Bool worldOutputWired = false;   // on an object: a World Output with something wired in

	// Which output counts, for the engine that renders (ChooseOutput): on an object the Material Output, for a
	// Cycles Environment the World Output. The other kind is not used there, and is passed over without a word.
	maxon::Bool hasMaterialOutputs = false;
	maxon::Bool hasWorldOutputs = false;
	const maxon::Int chosenMaterial = ChooseOutput(placed, false, exporter.IsEevee(), hasMaterialOutputs) iferr_return;
	const maxon::Int chosenWorld = ChooseOutput(placed, true, exporter.IsEevee(), hasWorldOutputs) iferr_return;
	const maxon::String engineName = exporter.IsEevee() ? "Eevee"_s : "Cycles"_s;
	if (world && hasWorldOutputs && chosenWorld == NOTOK)
	{
		exporter.Warn(FormatString("Material \"@\": no World Output is for @ (each one's Target is another engine); the world is black.", materialName, engineName));
	}
	if (!world && hasMaterialOutputs && chosenMaterial == NOTOK)
	{
		exporter.Warn(FormatString("Material \"@\": no Material Output is for @ (each one's Target is another engine); it shows nothing.", materialName, engineName));
		surfaceDropped = true;   // said: not also "nothing is wired"
	}

	for (maxon::Int placedIndex = 0; placedIndex < placed.GetCount(); ++placedIndex)
	{
		const PlacedNode& entry = placed[placedIndex];
		if (entry.leftOut)
			continue;
		const maxon::GraphNode inputs = entry.node.GetInputs() iferr_return;
		const CyclesNode& definition = *entry.definition;

		if (entry.worldOutput)
		{
			// A World Output: what is wired into the chosen one is the world; on an object it is nothing.
			if (world ? placedIndex != chosenWorld : worldOutputWired)
				continue;
			NodeOutput worldSurface;
			NodeOutput worldVolume;
			const maxon::GraphNode surfacePort = inputs.FindChild(maxon::Id("in.surface")) iferr_return;
			if (surfacePort.IsValid())
			{
				worldSurface = source(surfacePort) iferr_return;
			}
			const maxon::GraphNode volumePort = inputs.FindChild(maxon::Id("in.volume")) iferr_return;
			if (volumePort.IsValid())
			{
				worldVolume = source(volumePort) iferr_return;
			}
			if (world)
			{
				world->found = true;
				world->surface = worldSurface;
				world->volume = worldVolume;
			}
			else
			{
				worldOutputWired = worldSurface.IsValid() || worldVolume.IsValid();   // named below if nothing else shows
			}
			continue;
		}
		if (entry.materialOutput)
		{
			// The Material Output that counts (ChooseOutput): hand back what is wired into it. For the world
			// (a Cycles Environment) it is not used.
			if (world || placedIndex != chosenMaterial)
				continue;
			const maxon::GraphNode surfacePort = inputs.FindChild(maxon::Id("in.surface")) iferr_return;
			if (surfacePort.IsValid())
			{
				surface = source(surfacePort) iferr_return;
				surfaceDropped = versionDropped;
				if (!surface.IsValid() && !surfaceDropped)
				{
					// Something is wired in that is no Cycles node: named where the nodes were collected, so not also
					// "nothing is wired".
					const maxon::GraphNode wired = WiredOutput(surfacePort) iferr_return;
					const maxon::GraphNode from = ThroughBorders(wired) iferr_return;
					surfaceDropped = from.IsValid();
				}
			}
			const maxon::GraphNode displacementPort = inputs.FindChild(maxon::Id("in.displacement")) iferr_return;
			if (displacementPort.IsValid())
			{
				displacement = source(displacementPort) iferr_return;
			}
			// The Thickness input, which Eevee alone reads: the bridge is sent no such link.
			if (exporter.IsEevee())
			{
				for (maxon::Int i = 0; i < definition.inputCount; ++i)
				{
					if (maxon::CString(definition.inputs[i].port) != "in.thickness"_cs)
						continue;
					const maxon::GraphNode thicknessPort = inputs.FindChild(maxon::Id("in.thickness")) iferr_return;
					if (!thicknessPort.IsValid())
						continue;
					const maxon::GraphNode wired = WiredOutput(thicknessPort) iferr_return;
					const maxon::Bool atDefault = SocketAtDefault(thicknessPort, definition.inputs[i]) iferr_return;
					if (wired.IsValid() || !atDefault)
					{
						exporter.Warn(FormatString("Material \"@\": the Thickness input of the Material Output is not translated; Eevee renders the material with "
							"the thickness it works out itself.", materialName));
					}
				}
			}
			// Blender's settings of the material itself are settings of this node here.
			for (maxon::Int i = 0; i < definition.propertyCount; ++i)
			{
				const CyclesProperty& property = definition.properties[i];
				const maxon::String name(property.identifier);
				if (!name.StartsWith("material:"_s))
					continue;
				const maxon::Id id = PortId(property.port) iferr_return;
				const maxon::GraphNode port = inputs.FindChild(id) iferr_return;
				if (!port.IsValid())
					continue;
				const maxon::String value = PropertyJson(port, property) iferr_return;
				settings.names.Append(property.identifier + 9) iferr_return;   // without "material:"
				settings.values.Append(value) iferr_return;
			}
			// The Volume input: what a volume object renders (0.3.0); on a mesh the volume inside it (0.4.0), for the caller
			// that links it (@p inside, MaterialExporter::Translate); a caller that does not is told.
			const maxon::GraphNode volumePort = inputs.FindChild(maxon::Id("in.volume")) iferr_return;
			if (volumePort.IsValid())
			{
				const NodeOutput wiredVolume = source(volumePort) iferr_return;
				if (volume)
					*volume = wiredVolume;
				else if (inside)
					*inside = wiredVolume;
				else if (wiredVolume.IsValid())
					exporter.Warn(FormatString("Material \"@\": what is wired into the Volume input of the Material Output is not rendered on a surface yet.", materialName));
			}
			continue;
		}

		for (maxon::Int i = 0; i < definition.inputCount; ++i)
		{
			const CyclesSocket& socket = definition.inputs[i];
			const maxon::Id id = PortId(socket.port) iferr_return;
			const maxon::GraphNode port = inputs.FindChild(id) iferr_return;
			if (!port.IsValid())
				continue;
			if (Lacks(exporter, socket.since))
			{
				// Left out. Unwired and at its default it changes nothing: that is what the older
				// Blender does. Otherwise the user is told.
				const maxon::GraphNode wired = WiredOutput(port) iferr_return;
				const maxon::Bool atDefault = SocketAtDefault(port, socket) iferr_return;
				if (wired.IsValid() || !atDefault)
				{
					exporter.Warn(FormatString("Material \"@\": the @ input of the @ node @.", materialName, maxon::String(socket.label),
						maxon::String(definition.label), NeedsNewer(exporter, socket.since)));
				}
				continue;
			}
			const NodeOutput from = source(port) iferr_return;
			if (from.IsValid())
			{
				graph.Link(from, entry.index, socket.identifier) iferr_return;
				continue;
			}
			WriteInputValue(exporter, graph, entry.index, port, socket, materialName) iferr_return;
		}

		// The settings on the node.
		maxon::Url imageUrl;
		maxon::Bool imageIsColor = true;
		maxon::String imageSpace;   // a colour space chosen by name, or empty
		maxon::Bool hasImage = false;
		maxon::Bool hasRamp = false;
		maxon::Bool hasCurves = false;
		maxon::Bool hasScript = false;
		maxon::Int frameStart = 0;
		maxon::Int frameEnd = 0;
		for (maxon::Int i = 0; i < definition.propertyCount; ++i)
		{
			const CyclesProperty& property = definition.properties[i];
			const maxon::String name(property.identifier);
			if (name.StartsWith("ramp:"_s))
			{
				hasRamp = true;   // all of them together, below
				continue;
			}
			if (name.StartsWith("image:"_s))
			{
				// An image sequence (GetImageSequence, read in WriteImage), and the numbers of one dropped on Cinema 4D's Node Editor.
				if (name != "image:frame_start"_s && name != "image:frame_end"_s)
					continue;
				const maxon::Id frameId = PortId(property.port) iferr_return;
				const maxon::GraphNode framePort = inputs.FindChild(frameId) iferr_return;
				maxon::Int frame = 0;
				if (framePort.IsValid())
				{
					frame = framePort.GetEffectivePortValue<maxon::Int>().GetValueOr(0) iferr_return;
				}
				(name == "image:frame_start"_s ? frameStart : frameEnd) = frame;
				continue;
			}
			if (name.StartsWith("curve:"_s))
			{
				hasCurves = true;   // all of them together, below
				continue;
			}
			if (name.StartsWith("script:"_s))
			{
				hasScript = true;   // all of them together, below
				continue;
			}
			const maxon::Id id = PortId(property.port) iferr_return;
			const maxon::GraphNode port = inputs.FindChild(id) iferr_return;
			if (!port.IsValid())
				continue;
			if (property.kind == 'u')
			{
				hasImage = true;
				ifnoerr (const maxon::Opt<const maxon::Url&> url = port.GetEffectivePortValue<maxon::Url>())
				{
					if (url)
						imageUrl = *url;
				}
				continue;
			}
			if (property.kind == 'o')
			{
				// An object of the scene (nodespace/object_link.h): the node names the `empty` the scene export
				// writes at its place (MaterialExporter::UseObject). An empty field sends nothing, as before 0.3.0.
				const maxon::Uuid link = port.GetEffectivePortValue<maxon::Uuid>().GetValueOr(maxon::Uuid()) iferr_return;
				if (link.IsEmpty())
					continue;
				const maxon::String emptyId = exporter.UseObject(material, link) iferr_return;
				if (emptyId.IsEmpty())
				{
					exporter.Warn(FormatString("Material \"@\": the @ node names an object that is not in the document; it is rendered as if it named none.",
						materialName, maxon::String(definition.label)));
					continue;
				}
				graph.SetProperty(entry.index, property.identifier, emptyId);
				continue;
			}
			const maxon::String value = PropertyJson(port, property) iferr_return;
			if (Lacks(exporter, property.since))
			{
				// As for an input: at its default it is what the older Blender does.
				if (value != DefaultPropertyJson(property))
				{
					exporter.Warn(FormatString("Material \"@\": the setting @ of the @ node @.", materialName, maxon::String(property.label),
						maxon::String(definition.label), NeedsNewer(exporter, property.since)));
				}
				continue;
			}
			if (property.kind == 'e')
			{
				const maxon::String option = value.GetPart(1, value.GetLength() - 2);   // without the quotes
				const maxon::Int32 optionSince = OptionSince(property, option);
				if (Lacks(exporter, optionSince))
				{
					exporter.Warn(FormatString("Material \"@\": \"@\" for @ of the @ node @; Blender's default is used.", materialName, option,
						maxon::String(property.label), maxon::String(definition.label), NeedsNewer(exporter, optionSince)));
					continue;
				}
			}
			// What an Attribute node names is sent with what wears the material, where there is such data
			// (per particle, per clone, user data of that name: MaterialExporter::UseAttribute).
			if (maxon::CString(definition.type) == "ShaderNodeAttribute"_cs && maxon::CString(property.identifier) == "attribute_name"_cs)
			{
				const maxon::GraphNode namePort = inputs.FindChild(id) iferr_return;
				const maxon::String attributeName = namePort.GetEffectivePortValue<maxon::String>().GetValueOr(maxon::String(property.text)) iferr_return;
				// "cr_has_<name>" is whether what wears the material has <name> (scene/element_data.h, PresenceAttribute): it is sent where
				// the read of <name> is announced (0.4.0: a Redshift user data node converted to Cycles nodes reads it so).
				const maxon::String presence = "cr_has_"_s;
				const maxon::Bool isPresence = attributeName.StartsWith(presence) && attributeName.GetLength() > presence.GetLength();
				exporter.UseAttribute(isPresence ? attributeName.GetPart(presence.GetLength(), attributeName.GetLength() - presence.GetLength()) : attributeName, isPresence);
			}
			if (maxon::CString(property.identifier) == "image.colorspace"_cs)
			{
				// "Color" and "Non-Color", or since 0.4.0 one of Blender's colour spaces by name: the option's label is the name
				// (tools/make_nodes.py, IMAGE_COLORSPACES).
				const maxon::String option = value.GetPart(1, value.GetLength() - 2);
				imageIsColor = option != "DATA"_s;
				if (option != "DATA"_s && option != "COLOR"_s)
					imageSpace = GetCyclesOptionLabel(property, option);
			}
			else if (name.StartsWith("output:"_s))
			{
				graph.SetOutputJson(entry.index, property.identifier + 7, value);   // without "output:"
			}
			else
			{
				graph.SetPropertyJson(entry.index, property.identifier, value);
			}
		}
		if (hasRamp)
		{
			const maxon::String ramp = ColorRampJson(inputs, definition) iferr_return;
			graph.SetPropertyJson(entry.index, "color_ramp", ramp);
		}
		if (hasCurves)
		{
			// The curves of RGB Curves, Vector Curves and Float Curve, sampled from Cinema 4D's
			// splines (cycles_curves.h). Their values are no colours: they go as they are, whatever
			// the document's colour management.
			maxon::BaseArray<maxon::String> problems;
			const maxon::String mapping = CurveMappingJson(inputs, definition, problems) iferr_return;
			graph.SetPropertyJson(entry.index, "mapping", mapping);
			for (const maxon::String& problem : problems)
				exporter.Warn(FormatString("Material \"@\": @ node, @.", materialName, maxon::String(definition.label), problem));
		}
		if (hasScript)
		{
			WriteOslScript(exporter, graph, entry.index, entry.node, materialName) iferr_return;
		}
		if (hasImage)
		{
			WriteImage(exporter, graph, entry, materialName, imageUrl, imageIsColor, imageSpace, frameStart, frameEnd) iferr_return;
		}
	}
	if (material && exporter.ShowsSolo() && !volume)
	{
		const maxon::GraphNode alone = FindSoloPort(model, material) iferr_return;
		const NodeOutput output = (alone.IsValid() ? outputOf(alone) : maxon::Result<NodeOutput>(NodeOutput())) iferr_return;
		if (output.IsValid())
		{
			const NodeOutput shown = ShowSolo(exporter, graph, alone, output, materialName, world != nullptr) iferr_return;
			(world ? world->surface : surface) = shown;
			displacement = NodeOutput();
			if (inside)
				*inside = NodeOutput();
			return true;
		}
	}

	// For the world the Material Output is not read. For a volume only its Volume input counts, and the caller says when
	// nothing is wired there.
	if (world || volume)
		return true;
	// On an object: a material whose only use is a World Output shows nothing of it there, which is said. With
	// something wired into its Material Output too it is a material for both places, and nothing is said.
	if (!surface.IsValid() && !displacement.IsValid() && hasWorldOutputs)
	{
		if (worldOutputWired)
		{
			exporter.Warn(FormatString("Material \"@\" is a world material (it has a World Output); on an object it shows nothing of it. "
				"Put it on a Cycles Environment of the type Material.", materialName));
		}
		return true;
	}
	if (!surface.IsValid() && !displacement.IsValid())
	{
		// (A surface wired from a node this Blender lacks was named above. Only a volume inside: nothing to say.)
		if (!surfaceDropped && !(inside && inside->IsValid()))
			exporter.Warn(FormatString("Material \"@\": nothing is wired into its Material Output.", materialName));
		// A material that shows nothing, as in Blender.
		const maxon::Int transparent = graph.Add("ShaderNodeBsdfTransparent") iferr_return;
		surface = NodeOutput { transparent, "BSDF"_s };
	}
	return true;
}

maxon::Result<void> AddSequenceAssets(cinema::BaseDocument* doc, cinema::AssetData& assets)
{
	iferr_scope;
	for (cinema::BaseMaterial* material = doc->GetFirstMaterial(); material; material = material->GetNext())
	{
		if (!IsCyclesNodeMaterial(material))
			continue;
		const maxon::nodes::NodesGraphModelRef model = static_cast<cinema::NodeMaterial*>(material)->GetGraph(maxon::Id(CYCLES_NODESPACE_ID)) iferr_return;
		model.GetViewRoot().GetInnerNodes(maxon::NODE_KIND::NODE, false, [&](const maxon::GraphNode& node) -> maxon::Result<maxon::Bool>
			{
				iferr_scope;
				const ImageSequence sequence = GetImageSequence(node) iferr_return;
				if (!sequence.on)
					return true;
				iferr (const maxon::Url url = FindImageFile(node, doc))
					return true;
				const cinema::Filename file = cinema::MaxonConvert(url);
				maxon::BaseArray<maxon::Int32> numbers;
				ListSplatSequence(file, doc, numbers) iferr_return;
				for (const maxon::Int32 number : numbers)
				{
					const cinema::Filename other = GetSplatSequenceFile(file, number);
					if (number > sequence.offset && number <= maxon::Int64(sequence.offset) + sequence.frames && other.IsPopulated() && !(other == file))
						assets.Add(other, material, NOTOK);
				}
				return true;
			}) iferr_return;
	}
	return maxon::OK;
}

} // namespace cyclesrender
