// SPDX-License-Identifier: Apache-2.0
// A material of Cycles nodes as the writers that convert it to another renderer's material read it (0.4.0):
// the graph the export translates it into (MaterialExporter::Translate, the NodeGraph the
// bridge would be sent), with every value typed, the table's defaults where the graph sets none, the wires by input, the
// images with where their files came from, a Color Ramp's stops, and what the Material Output has wired in. Built once per
// material and shared by the writers (materials/convert_from_cycles.h): Redshift's (redshift_writer.h), Octane's
// (octane_writer.h), and the Standard node space's when it comes.
//
// Also here, because every writer needs it: where an image is looked up, read from the chain in front of its Vector input
// (Texture Coordinate, UV Map, Mapping, constant Vector Math) as one affine map of the UV coordinates (UvPlacement).

#ifndef CYCLESRENDER_CYCLES_GRAPH_VIEW_H__
#define CYCLESRENDER_CYCLES_GRAPH_VIEW_H__

#include "c4d.h"

#include "../nodespace/cycles_nodes.h"
#include "../session/json_reader.h"
#include "material_export.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
/// A read-only view of a translated material of Cycles nodes. Nodes are the NodeGraph's indices; inputs, outputs and
/// settings are named by Blender's identifiers ("Base Color", "Value_001", "blend_type"), as the table has them.
//----------------------------------------------------------------------------------------
class CyclesGraphView
{
public:
	/// Reads @p translated, which @p exporter made (its image table). Both must outlive the view.
	maxon::Result<void> Init(MaterialExporter& exporter, const TranslatedMaterial& translated);

	maxon::Int GetNodeCount() const { return _nodes.GetCount(); }
	/// The table's row of the node, or nullptr (a node group of the compositor, a node the node space leaves out).
	const CyclesNode* GetDefinition(maxon::Int node) const { return _nodes[node].definition; }
	/// Blender's node type ("ShaderNodeBsdfPrincipled").
	const maxon::String& GetType(maxon::Int node) const { return _translated->graph.GetNodeType(node); }
	/// True when the node is of that type.
	maxon::Bool Is(maxon::Int node, const maxon::Char* type) const { return node >= 0 && node < _nodes.GetCount() && GetType(node) == maxon::String(type); }
	/// The node's name in the Cycles graph (the reader's label: the name a person or a conversion gave it), or empty.
	const maxon::String& GetLabel(maxon::Int node) const { return _translated->graph.GetNodeLabel(node); }
	/// The node as the console names it: its label, else the table's name of its kind ("Principled BSDF").
	maxon::String NodeName(maxon::Int node) const;
	/// The node in a console line's words: its kind, and its name where it has one ('the Noise Texture node "Dirt"').
	maxon::String Words(maxon::Int node) const;

	/// What is wired into the input (by identifier, or by the name the node shows where only one input has it); invalid when
	/// nothing is. The input's position counts where the translation wired by position (a Mix Shader's two shaders).
	NodeOutput GetWire(maxon::Int node, const maxon::Char* input) const;
	/// The same for the input at @p index of the table's inputs.
	NodeOutput GetWireAt(maxon::Int node, maxon::Int index) const;
	/// An input's value as the graph sets it, else the table's default: a number (a list gives its first element), a colour or
	/// vector (render-space numbers, as the Cycles node holds them). A value Blender fills in from a picture (a texel's size)
	/// counts as the default.
	maxon::Float64 GetFloat(maxon::Int node, const maxon::Char* input) const;
	cinema::Vector GetVector(maxon::Int node, const maxon::Char* input) const;
	/// A setting of the node itself (not a socket): an option ("MULTIPLY"), a text, or a number or switch as its text
	/// ("0.5", "true"); the table's default where the graph sets none.
	maxon::String GetOption(maxon::Int node, const maxon::Char* property) const;
	maxon::Bool GetSwitch(maxon::Int node, const maxon::Char* property) const;
	maxon::Float64 GetNumber(maxon::Int node, const maxon::Char* property) const;
	/// The value an RGB, Value or Normal node keeps on its output (a colour or vector; a number in x, y and z).
	cinema::Vector GetOutputValue(maxon::Int node, const maxon::Char* output) const;
	/// The image of an Image or Environment Texture node (its file, colour space and origin), or nullptr.
	const ImageInfo* GetImage(maxon::Int node) const;

	/// One stop of a Color Ramp, in rising order of position.
	struct Stop
	{
		maxon::Float64 position = 0.0;
		cinema::Vector color;
		maxon::Float64 alpha = 1.0;
	};
	/// A Color Ramp's stops and its interpolation ("LINEAR", "EASE", "CONSTANT", "B_SPLINE", "CARDINAL").
	maxon::Result<void> GetRamp(maxon::Int node, maxon::BaseArray<Stop>& stops, maxon::String& interpolation) const;

	/// What the Material Output has wired into its Surface, Volume and Displacement inputs (invalid: nothing).
	NodeOutput surface;
	NodeOutput volume;
	NodeOutput displacement;
	/// The Material Output's node, or NOTOK.
	maxon::Int output = NOTOK;

	/// The material's own settings (Blender's, on the Material Output), as the item's `props` would send them.
	const CyclesMaterialSettings& GetSettings() const { return _translated->settings; }
	/// The material's name.
	const maxon::String& GetName() const { return _translated->name; }
	/// What the material asks of the scene (Attribute nodes and the like).
	const maxon::BaseArray<maxon::String>& GetReads() const { return _translated->reads; }
	/// How many inputs @p from is wired into.
	maxon::Int CountConsumers(const NodeOutput& from) const;

private:
	struct NodeData
	{
		const CyclesNode* definition = nullptr;
		JsonTree properties;
		JsonTree inputs;
		JsonTree outputs;
		maxon::BaseArray<NodeOutput> wires;   ///< per input of the table (invalid: nothing wired)
	};

	/// The index of an input in the table's row: by identifier, else by the name the node shows where exactly one input has
	/// it; NOTOK when there is none.
	maxon::Int InputIndex(maxon::Int node, const maxon::String& name) const;
	/// The member of the object @p tree keyed by @p identifier, else by @p label (may be nullptr); NOTOK when there is none.
	maxon::Int Member(const JsonTree& tree, const maxon::String& identifier, const maxon::Char* label) const;

	MaterialExporter* _exporter = nullptr;
	const TranslatedMaterial* _translated = nullptr;
	maxon::BaseArray<NodeData> _nodes;
};

/// The two patterns of the forward translations every writer reads as such:
/// - a Mix Shader whose factor is max(Is Shadow Ray, Is Diffuse Ray) of a Light Path node, with a Transparent BSDF as its second
///   shader: the forward translations' glass shadow (redshift_material.cpp), which the target renderer does by itself: its first
///   shader alone counts;
/// - a Transparent BSDF of white with nothing wired into it: Blender's Mix of it and a BSDF by f is that BSDF with alpha f.
maxon::Bool IsGlassShadowMix(const CyclesGraphView& view, maxon::Int mix);
maxon::Bool IsClearTransparent(const CyclesGraphView& view, const NodeOutput& shader);

//----------------------------------------------------------------------------------------
/// Where an image is looked up: at M uv + t of the UV coordinates, read from what is wired into its Vector input (nothing: the
/// UV map; a Texture Coordinate's UV, a UV Map node; Mapping nodes of the types Point and Texture turning about Z; Vector Math
/// nodes that add, subtract, multiply, divide, scale or multiply-add by constants). The chains a translation to Cycles emits for
/// placement (a Mapping and a Vector Math multiply for Redshift's Texture node, the subtract and add of 0.5 for Octane's
/// Transform) are read so, which keeps a there-and-back's placement in the target's own node.
//----------------------------------------------------------------------------------------
struct UvPlacement
{
	maxon::Float64 m[2][2] = { { 1.0, 0.0 }, { 0.0, 1.0 } };
	maxon::Float64 t[2] = { 0.0, 0.0 };
	/// False: the coordinates are not the UV map in this way (another Texture Coordinate output, a node that is no placement,
	/// a rotation about X or Y); @p problem says what, in words for the console. The writer then looks the image up on the
	/// UV map and says so.
	maxon::Bool known = true;
	maxon::String problem;
	/// A UV map named by a UV Map node (the target looks the image up on the object's UV map and says so), or empty.
	maxon::String uvMap;
	/// The nodes the chain is made of, which a writer does not write as nodes of their own.
	maxon::BaseArray<maxon::Int> nodes;

	/// True for the plain UV map (no placement).
	maxon::Bool IsIdentity() const;
};

/// The placement of what is wired into @p vector (an Image Texture's Vector input; invalid: the plain UV map).
maxon::Result<UvPlacement> ReadUvPlacement(const CyclesGraphView& view, const NodeOutput& vector);

} // namespace cyclesrender

#endif // CYCLESRENDER_CYCLES_GRAPH_VIEW_H__
