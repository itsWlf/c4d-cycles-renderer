// SPDX-License-Identifier: Apache-2.0
// A Blender node graph under construction: the plugin's material translators (and the Imager tab's
// compositor, scene/imager_export.cpp) describe nodes and links here, in Blender's own names, and
// the bridge builds them as they are.
//
// Format of the result: protocol/protocol.md, "Node graphs".

#ifndef CYCLESRENDER_NODE_GRAPH_H__
#define CYCLESRENDER_NODE_GRAPH_H__

#include "c4d.h"

#include "../session/json_writer.h"

namespace cyclesrender
{

/// One output socket of a node in the graph. Invalid when default-constructed.
struct NodeOutput
{
	maxon::Int node = NOTOK;
	maxon::String socket;

	maxon::Bool IsValid() const { return node != NOTOK; }
};

//----------------------------------------------------------------------------------------
/// Nodes are referred to by the index Add() returns.
///
///   NodeGraph graph;
///   const maxon::Int bsdf = graph.Add("ShaderNodeBsdfPrincipled") iferr_return;
///   const maxon::Int out = graph.Add("ShaderNodeOutputMaterial") iferr_return;
///   graph.SetInput(bsdf, "Roughness", 0.4);
///   graph.Link({ bsdf, "BSDF"_s }, out, "Surface") iferr_return;
///   graph.Write(json);    // adds the members "nodes" and "links" to the open object
//----------------------------------------------------------------------------------------
class NodeGraph
{
public:
	/// Adds a node of a Blender node type such as "ShaderNodeTexImage".
	maxon::Result<maxon::Int> Add(const maxon::Char* type);

	/// For a group node of the compositor: the node group of Blender's bundled assets it shows, by
	/// Blender's name (protocol.md, "The compositor").
	void SetGroup(maxon::Int node, const maxon::String& name);

	/// For a group node of the compositor (0.5.0): the node group @p name of the .blend file @p path, whose date is @p stamp
	/// (protocol.md, "Node groups of a .blend file"). The node is then sent without its type.
	void SetFileGroup(maxon::Int node, const maxon::String& path, const maxon::String& stamp, const maxon::String& name);

	/// The picture file a node of the compositor reads (0.5.0; protocol.md, "The compositor", `image`), in Blender's colour
	/// space @p colorspace.
	void SetImage(maxon::Int node, const maxon::String& path, const maxon::String& stamp, const maxon::Char* colorspace);

	/// The OSL script of a Script node, as the JSON object the protocol describes (0.5.0; protocol.md, "OSL scripts").
	void SetScript(maxon::Int node, const maxon::String& json);

	/// Sets a property of the node itself (not a socket), e.g. "interpolation".
	void SetProperty(maxon::Int node, const maxon::Char* name, const maxon::String& value);
	void SetProperty(maxon::Int node, const maxon::Char* name, maxon::Bool value);
	/// The same with the value given as JSON text, for structured properties (protocol.md,
	/// "Node graphs": a Color Ramp's stops).
	void SetPropertyJson(maxon::Int node, const maxon::Char* name, const maxon::String& json);

	/// Sets the value an input socket has while nothing is linked to it.
	void SetInput(maxon::Int node, const maxon::Char* socket, maxon::Float64 value);
	void SetInput(maxon::Int node, const maxon::Char* socket, const cinema::Vector& value);
	/// The same with the value given as JSON text, for values the bridge fills in (protocol.md,
	/// "Node graphs": numbers that depend on an image).
	void SetInputJson(maxon::Int node, const maxon::Char* socket, const maxon::String& json);

	/// Sets the value an output socket holds, given as JSON text: the Value, RGB and Normal nodes
	/// keep their value there (protocol.md, "Node graphs").
	void SetOutputJson(maxon::Int node, const maxon::Char* socket, const maxon::String& json);

	/// Connects an output to an input socket of @p toNode.
	maxon::Result<void> Link(const NodeOutput& from, maxon::Int toNode, const maxon::Char* toSocket);
	/// The same with the input given by its position, for nodes with several inputs of one name (Mix Shader).
	maxon::Result<void> Link(const NodeOutput& from, maxon::Int toNode, maxon::Int toSocketIndex);

	/// Writes the members "nodes" and "links" into the object that is open in @p json.
	void Write(JsonWriter& json) const;

	/// Where the graph stands, for Rollback().
	struct Mark
	{
		maxon::Int nodes = 0;
		maxon::Int links = 0;
	};
	Mark GetMark() const { return Mark { _nodes.GetCount(), _links.GetCount() }; }
	/// Takes away every node and link added since @p mark: a translation that gave up half way leaves nothing behind
	/// (0.4.0: ShaderTranslator::Any tries nodes first and a baked picture after). Values set since on nodes that
	/// were there before stay.
	void Rollback(const Mark& mark);

	// ---- Reading the graph back (0.4.0: materials/cycles_graph_writer.h writes it as a material of Cycles nodes).
	// What is read is what Write() sends, one representation; nothing here changes what is sent.

	/// The parts of a node that hold values, each as the JSON object Write() sends.
	enum class PART
	{
		PROPERTIES,
		INPUTS,
		OUTPUTS
	} MAXON_ENUM_LIST_CLASS(PART);

	/// One link as Link() was given it: from an output, into an input by its name or, when @p toSocketIndex is not
	/// NOTOK, by its position.
	struct Connection
	{
		NodeOutput from;
		maxon::Int toNode = NOTOK;
		maxon::String toSocket;
		maxon::Int toSocketIndex = NOTOK;   ///< used instead of the name when set
	};

	/// How many nodes Add() made; a node's index is below it.
	maxon::Int GetNodeCount() const { return _nodes.GetCount(); }
	/// Blender's node type ("ShaderNodeTexImage").
	const maxon::String& GetNodeType(maxon::Int node) const { return _nodes[node].type; }
	/// SetGroup()'s name, or empty.
	const maxon::String& GetNodeGroup(maxon::Int node) const { return _nodes[node].group; }
	/// The closed JSON object of @p part, as sent (a name set twice appears twice; the last counts, as for the bridge).
	maxon::String GetNodeJson(maxon::Int node, PART part) const;
	/// The links in the order Link() made them.
	maxon::Int GetLinkCount() const { return _links.GetCount(); }
	const Connection& GetLink(maxon::Int index) const { return _links[index]; }

	// ---- Labels: what a node was made for, in the words of the material it came from ("Color / Fusion"). Never
	// sent; a conversion names the nodes of the material it writes with them (cycles_graph_writer.h).

	/// Sets the label of @p node.
	void SetLabel(maxon::Int node, const maxon::String& label) { _nodes[node].label = label; }
	/// The label of @p node, or empty.
	const maxon::String& GetNodeLabel(maxon::Int node) const { return _nodes[node].label; }

	//----------------------------------------------------------------------------------------
	/// While it lives, every node Add() makes is labelled with @p label, after the labels of the scopes around it
	/// ("Color / Fusion / Noise"). Scopes nest; an empty label adds nothing.
	///
	///   NodeGraph::LabelScope scope(graph, "Color"_s);
	//----------------------------------------------------------------------------------------
	class LabelScope
	{
	public:
		LabelScope(NodeGraph& graph, const maxon::String& label);
		~LabelScope();

	private:
		NodeGraph& _graph;
		maxon::String _before;
	};

private:
	struct Node
	{
		maxon::String type;
		maxon::String group;
		maxon::String file;     ///< SetFileGroup()'s JSON object, or empty
		maxon::String image;    ///< SetImage()'s, or empty
		maxon::String script;   ///< SetScript()'s, or empty
		maxon::String label;    ///< not sent (SetLabel, LabelScope)
		JsonWriter properties;
		JsonWriter inputs;
		JsonWriter outputs;
	};

	/// The name a node is sent under, which the links refer to ("n3").
	static maxon::String NodeName(maxon::Int index) { return FormatString("n@", index); }

	maxon::BaseArray<Node> _nodes;
	maxon::BaseArray<Connection> _links;
	maxon::String _label;   ///< the scopes' label for nodes added now (LabelScope)
};

} // namespace cyclesrender

#endif // CYCLESRENDER_NODE_GRAPH_H__
