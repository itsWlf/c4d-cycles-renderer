// SPDX-License-Identifier: Apache-2.0
// Blender's shader nodes as a table: what the "Cycles" node space of Cinema 4D is built from
// and what a graph of its nodes is written back with.

#ifndef CYCLESRENDER_CYCLES_NODES_H__
#define CYCLESRENDER_CYCLES_NODES_H__

#include "c4d.h"
#include "maxon/graph.h"
#include "maxon/splinemapper.h"

namespace cyclesrender
{

/// An input or output socket of a Blender node.
struct CyclesSocket
{
	const maxon::Char* identifier;  ///< Blender's identifier of the socket, unique within the node ("Base Color", "Value_001")
	const maxon::Char* port;        ///< id of the port in Cinema 4D ("in.base_color")
	const maxon::Char* label;       ///< name shown on the node
	maxon::Char kind;               ///< 'f' number, 'c' colour, 'v' vector, 's' shader (closure), 't' text, 'b' switch, 'i' whole number
	maxon::Float64 value[4];        ///< default of an input
	const maxon::Char* text;        ///< default of a text input
	/// For which settings of the node Blender shows the socket: "" always, "!" never, or
	/// "prop.data_type=RGBA|ROTATION&prop.clamp=1" (each named setting has one of the listed values). Alternatives
	/// are joined by "/": "prop.sky_type=PREETHAM|HOSEK_WILKIE/prop.sun_disc=0" shows it when either holds.
	const maxon::Char* show;
	maxon::Int32 since;             ///< the first Blender that has it, as a BlenderVersionCode() (503 for 5.3)
};

/// A setting on the node itself (not a socket): a dropdown, switch, number, colour, vector or text.
///
/// Most are properties of the Blender node. Four kinds are told by a prefix of the identifier:
/// "material:<property>" is a setting of the Blender material (on the Material Output only),
/// "output:<socket>" is the value a Value, RGB or Normal node keeps on its output socket,
/// "ramp:<part>" is a part of a Color Ramp's stops, and "curve:<index>" is a curve of an RGB
/// Curves, Vector Curves or Float Curve node by its index in Blender's mapping.curves, with
/// "curve:extend" for the mapping's extension (tools/make_nodes.py says why).
struct CyclesProperty
{
	const maxon::Char* identifier;  ///< Blender's name of the property ("distribution"), or prefixed as above
	const maxon::Char* port;        ///< id of the port in Cinema 4D ("prop.distribution")
	const maxon::Char* label;       ///< name shown in the node's attributes
	/// 'e' one of several options, 'b' switch, 'i' whole number, 'f' number, 'c' colour, 'v' vector, 't' text, 'u' file,
	/// 'k' curve (a maxon::SplineMapper, shown with Cinema 4D's spline control), 'o' an object of the scene (a
	/// maxon::Uuid shown as a link field: nodespace/object_link.h; since 0.3.0)
	maxon::Char kind;
	/// options as "IDENTIFIER|Label;IDENTIFIER|Label"; an option that came after the setting has its
	/// version as a third part ("LIGHT|Light|503"; read by OptionSince, materials/cycles_node_material.cpp)
	const maxon::Char* items;
	/// default option or text; of a colour or vector, its default as "0.5 0.5 0.5"; of a curve, the
	/// area of Blender's curve it stands for as "min_x min_y max_x max_y" (GetCyclesCurveArea)
	const maxon::Char* text;
	maxon::Float64 number;          ///< default number or switch
	maxon::Int32 since;             ///< the first Blender that has it, as a BlenderVersionCode()
};

// One Blender shader node: a row of the table.
struct CyclesNode
{
	const maxon::Char* type;        ///< Blender's node type ("ShaderNodeBsdfPrincipled")
	const maxon::Char* asset;       ///< id of the node in Cinema 4D
	const maxon::Char* label;       ///< name shown on the node and in the Asset Browser (Blender's)
	const maxon::Char* tag;         ///< Blender's colour tag: SHADER, TEXTURE, INPUT, OUTPUT, COLOR, VECTOR, CONVERTER
	const CyclesSocket* inputs;
	maxon::Int inputCount;
	const CyclesSocket* outputs;
	maxon::Int outputCount;
	const CyclesProperty* properties;
	maxon::Int propertyCount;
	maxon::Int32 since;             ///< the first Blender that has the node, as a BlenderVersionCode()
};

/// A folder of the nodes in the Asset Browser, after Blender's Add menu.
struct CyclesNodeFolder
{
	const maxon::Char* id;          ///< id of the category asset
	const maxon::Char* label;
	const maxon::Char* parent;      ///< id of the folder it is in; for the top one ("Cycles Nodes") Cinema 4D's "Nodes"
};

/// The id of the node space; also the key of a material's graph in scene files.
#define CYCLES_NODESPACE_ID "com.wolfnimations.cyclesrender.nodespace"
/// The description database of the nodes: res/nodes/<this id>.db.json, written by tools/make_nodes.py.
#define CYCLES_NODES_DATABASE_ID "com.wolfnimations.cyclesrender.nodes"
/// The node every material ends in.
#define CYCLES_OUTPUT_NODE_ID "com.wolfnimations.cyclesrender.node.outputmaterial"
/// The nodes of a world material (materials/cycles_material.h, CreateCyclesWorldMaterial).
#define CYCLES_WORLD_OUTPUT_NODE_ID "com.wolfnimations.cyclesrender.node.outputworld"
#define CYCLES_BACKGROUND_NODE_ID "com.wolfnimations.cyclesrender.node.background"
#define CYCLES_SKY_TEXTURE_NODE_ID "com.wolfnimations.cyclesrender.node.texsky"
#define CYCLES_PRINCIPLED_NODE_ID "com.wolfnimations.cyclesrender.node.bsdfprincipled"
/// The Image Texture node, which Cinema 4D makes for an image dropped on the Node Editor
/// (NODESPACE::IMAGENODEASSETID), with the ports it fills (cycles_nodespace.cpp).
#define CYCLES_IMAGE_NODE_ID "com.wolfnimations.cyclesrender.node.teximage"

/// All nodes, generated from Blender by tools/make_nodes.py.
maxon::Block<const CyclesNode> GetCyclesNodes();

/// The folders the nodes are sorted into, parents before their children.
maxon::Block<const CyclesNodeFolder> GetCyclesNodeFolders();

/// Whether Blender shows this socket for the settings the node has now.
maxon::Result<maxon::Bool> IsCyclesSocketShown(const maxon::GraphNode& node, const CyclesNode& definition, const CyclesSocket& socket);

/// Sets "Active Output" of a Material Output or World Output, inside a transaction of its graph. Off on a node as it is made, so that a material
/// saved before 0.3.0 reads as it was; the first output of a graph gets it when it is made.
maxon::Result<void> SetCyclesActiveOutput(const maxon::GraphNode& output, maxon::Bool active);

/// The label of the option @p option of a dropdown setting (kind 'e'), or empty for one it does not have. For the Image and
/// Environment Texture's colour space the labels of the named spaces are Blender's names (tools/make_nodes.py, IMAGE_COLORSPACES).
maxon::String GetCyclesOptionLabel(const CyclesProperty& property, const maxon::String& option);

/// The default of a colour or vector setting (kind 'c' or 'v').
maxon::Vector GetCyclesPropertyVector(const CyclesProperty& property);

/// The area of Blender's curve that a curve setting (kind 'k') stands for: its lower left and
/// upper right corner, 0..1, or -1..1 for Vector Curves. Cinema 4D's spline control shows only the
/// square 0..1 (tools/make_nodes.py, CURVES): that square stands for this area.
void GetCyclesCurveArea(const CyclesProperty& property, maxon::Vector2d& min, maxon::Vector2d& max);

/// The curve a new node starts with (kind 'k'): a straight line across the square 0..1, which
/// stands for Blender's starting curve across its area. Two Bezier knots whose tangents lie on
/// the line, so that moving a knot or a tangent bends it smoothly.
maxon::Result<maxon::SplineMapper> CreateCyclesCurve();

/// The node with this Cinema 4D id, or nullptr.
const CyclesNode* FindCyclesNode(const maxon::Id& asset);

/// The node of this Blender node type ("ShaderNodeTexImage"), or nullptr (a node the node space leaves out:
/// tools/make_nodes.py, SKIP_NODES).
const CyclesNode* FindCyclesNodeByType(const maxon::String& blenderType);

} // namespace cyclesrender

#endif // CYCLESRENDER_CYCLES_NODES_H__
