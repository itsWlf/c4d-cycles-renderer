// SPDX-License-Identifier: Apache-2.0
// A material built from the nodes of the "Cycles" node space (nodespace/), written as Blender's node graph node for
// node: the translator MaterialExporter sends such a material to, and the one the previews of the Node Editor use
// (material_preview.h). Also ThroughBorders(), which the Redshift translation shares.

#ifndef CYCLESRENDER_CYCLES_NODE_MATERIAL_H__
#define CYCLESRENDER_CYCLES_NODE_MATERIAL_H__

#include "c4d.h"
#include "maxon/graph.h"

#include "node_graph.h"

namespace cyclesrender
{

class MaterialExporter;

//----------------------------------------------------------------------------------------
/// The output a wire really comes from, in any node graph of Cinema 4D's (the Cycles and the Redshift node spaces).
/// @p port is the output port wired into an input: a node's output, or a Wire Rerouter's output (then what is wired into
/// the rerouter counts), or a group's own input port (for a node inside the group: then what is wired into that port from
/// outside), or a group's own output port (for a node outside: then what is wired into it from inside), through any number
/// of them. Invalid when the chain ends at a port nothing is wired into (a group's input that holds a value: the effective
/// value of the input the wire ends in is then that value, measured in 0.3.0). A chain of more than 1024 borders
/// (a loop in a damaged graph) ends invalid.
//----------------------------------------------------------------------------------------
maxon::Result<maxon::GraphNode> ThroughBorders(maxon::GraphNode port);

/// Blender's settings of the material itself (render method, displacement method, ...), read
/// from the Material Output node: the name of each Blender property and its value as JSON text.
struct CyclesMaterialSettings
{
	maxon::BaseArray<const maxon::Char*> names;    ///< Blender's property names; they point into the node table (static)
	maxon::BaseArray<maxon::String> values;        ///< the value of each, as JSON text; as many as @p names
};

/// What the World Output node of a world material (the Cycles Environment's Material type) has wired in.
struct CyclesWorldOutputs
{
	maxon::Bool found = false;     ///< the graph has a World Output
	NodeOutput surface;            ///< wired into its Surface; invalid if nothing is
	NodeOutput volume;             ///< into its Volume
};

//----------------------------------------------------------------------------------------
/// Writes the material's Cycles node graph as Blender nodes: one node for each node, with its
/// values, the settings on the node and the wires between nodes (nodespace/cycles_nodes.h has
/// the table both sides share). An Image Texture's file becomes an `image` item.
///
/// The Material Output node itself is not written; what is wired into its inputs is returned,
/// and the caller connects it to the output it owns. The same for a World Output (a world material):
/// not written, and what is wired into it handed back through @p world. Of several outputs of a kind
/// the one Blender would use for the engine counts (its Target, then "Active Output", then the first;
/// MaterialExporter::IsEevee). With @p world (a Cycles Environment) the Material Outputs are not read;
/// without it (the material is on an object) the World Outputs are not, and a material that has only a
/// wired World Output, nothing wired into a Material Output, is named in the console, as it shows nothing there.
///
/// With @p volume (the material shades a volume object, MaterialExporter::GetVolumeMaterialId; 0.3.0) what is wired into the
/// Material Output's Volume input is handed back through it, and nothing is said about an empty Surface: the caller says
/// what is missing. With @p inside instead (the material is on a mesh; 0.4.0) the same is handed back as the volume inside
/// the surface, which the caller links into its own output's Volume, as Blender renders it (MaterialExporter::Translate).
/// With neither a wired Volume input is named as not rendered.
///
/// @param[in] exporter       Gives the Blender version and engine, the image items, the named objects and the console.
/// @param[in] graph          The nodes are added here; it may hold other nodes already.
/// @param[in] material       A node material (of type Mmaterial); not nullptr.
/// @param[out] surface       What is wired into the Surface input; invalid if nothing is.
/// @param[out] displacement  The same for Displacement.
/// @param[out] settings      The material settings on the Material Output node, for the item's `props`.
/// @param[out] world         If given: the World Output's inputs.
/// @param[out] volume        If given: what is wired into the Volume input; invalid if nothing is.
/// @param[out] inside        If given (and @p volume is not): the same, for a mesh.
/// @return                   False, with nothing added, when the material has no graph in the Cycles space or the graph
///                           holds no Cycles node.
//----------------------------------------------------------------------------------------
maxon::Result<maxon::Bool> BuildCyclesNodeSurface(MaterialExporter& exporter, NodeGraph& graph, cinema::BaseMaterial* material,
	NodeOutput& surface, NodeOutput& displacement, CyclesMaterialSettings& settings, CyclesWorldOutputs* world = nullptr, NodeOutput* volume = nullptr,
	NodeOutput* inside = nullptr);

/// The same for a graph that is at hand without its material (a preview is asked for a graph).
/// @param[in] materialName  For the warnings.
/// @param[in] material      The material the graph belongs to, which keeps the links of settings that name an
///                          object of the scene (nodespace/object_link.h); without it such a setting is written
///                          as if it named none.
maxon::Result<maxon::Bool> BuildCyclesNodeSurface(MaterialExporter& exporter, NodeGraph& graph, const maxon::GraphModelRef& model,
	const maxon::String& materialName, NodeOutput& surface, NodeOutput& displacement, CyclesMaterialSettings& settings, CyclesWorldOutputs* world = nullptr,
	const cinema::BaseMaterial* material = nullptr, NodeOutput* volume = nullptr, NodeOutput* inside = nullptr);

/// Whether @p material is a world material: a material of Cycles nodes whose graph has a World Output node.
maxon::Bool IsCyclesWorldMaterial(const cinema::BaseMaterial* material);

/// Whether @p material is a material of Cycles nodes (a graph in the Cycles node space).
maxon::Bool IsCyclesNodeMaterial(const cinema::BaseMaterial* material);

/// Writes the whole `material` item (and the `image` items it needs) for a graph of Cycles
/// nodes under the id @p id, through the exporter's writer: for the Node Editor's previews (material_preview.cpp).
/// The console's lines name the material by @p id. A volume wired into the Material Output is not linked here.
maxon::Result<void> WriteCyclesGraphMaterial(MaterialExporter& exporter, const maxon::GraphModelRef& model, const maxon::String& id);

//----------------------------------------------------------------------------------------
/// For MSG_GETALLASSETS: the files of the image sequences in the Cycles materials of @p doc, but for the ones the nodes name, which Cinema 4D
/// finds by itself. Main thread.
//----------------------------------------------------------------------------------------
maxon::Result<void> AddSequenceAssets(cinema::BaseDocument* doc, cinema::AssetData& assets);

} // namespace cyclesrender

#endif // CYCLESRENDER_CYCLES_NODE_MATERIAL_H__
