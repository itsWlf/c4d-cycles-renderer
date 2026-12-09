// SPDX-License-Identifier: Apache-2.0
// A translated material written as a material of Cycles nodes (0.4.0, C1): the Blender node graph a material translator made
// (materials/material_export.h, MaterialExporter::Translate) becomes a new Cinema 4D material whose graph in the "Cycles"
// node space holds the same nodes, values and wires. The mirror of cycles_node_material.h, which reads such a material back
// into a NodeGraph: a material translated, written and read again sends Blender the same graph (tests/c4d/convert_roundtrip.py,
// docs/architecture.md, "Converting a material").
//
// The writer knows nothing of Standard, Redshift or Octane materials: it gets a NodeGraph. What the commands that convert do
// around it (which material, its name, the document, undo, where kept files go) is theirs.

#ifndef CYCLESRENDER_CYCLES_GRAPH_WRITER_H__
#define CYCLESRENDER_CYCLES_GRAPH_WRITER_H__

#include "c4d.h"

#include "material_export.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
/// Where a file of the session goes to last. A baked shader and pixels a translation computed are files of this session's
/// folder (materials/baked_files.h), deleted when the document closes; a material that names one must name a copy that lasts.
/// The commands that convert give the writer a keeper (into the document's "tex" folder, or one the user chose); without one
/// the material names the session's file and the report says that it will not last.
//----------------------------------------------------------------------------------------
class TextureKeeper
{
public:
	virtual ~TextureKeeper() { }
	/// Copies the file of @p image (ImageInfo::path, a file of the session) to where it lasts.
	/// @param[in] suggestedName  A file name made from the material and the image ("Gold_3f9a01c2.exr"): the same image of the
	///                           same material gets the same name, so a second conversion can use the file again.
	/// @return                   The path that lasts, or an empty string to leave the session's file named (the report says so).
	virtual maxon::Result<maxon::String> Keep(const ImageInfo& image, const maxon::String& suggestedName) = 0;
};

//----------------------------------------------------------------------------------------
/// Changes a colour on its way into a node's port (0.4.0, R2). The scene loader of a Cycles Render Scene needs it: Cinema 4D
/// converts the colours of a document a loader hands it, node colours too, and the loader stores each colour so that the
/// conversion gives the colour meant (scene/crs_loader.cpp).
//----------------------------------------------------------------------------------------
class ColorStore
{
public:
	virtual ~ColorStore() { }
	/// The colour to store for @p color.
	virtual cinema::Vector Store(const cinema::Vector& color) = 0;
};

/// How WriteCyclesMaterial() writes.
struct CyclesGraphOptions
{
	TextureKeeper* keeper = nullptr;   ///< for the files of the session; nullptr: they are named as they are, and reported
	maxon::Bool places = true;         ///< place the nodes in columns (node_place.h); false: the Node Editor arranges them when it first shows them
	maxon::Bool names = true;          ///< name the nodes after what they were made for (NodeGraph::GetNodeLabel)
	/// The graph is a world's (0.4.0, R2: a Cycles Render Scene's `world` item): its output is a ShaderNodeOutputWorld, and the
	/// material is a Cycles World Material, for a Cycles Environment of the type Material (the Material Output every material of the
	/// node space has is added beside it, unwired, as CreateCyclesWorldMaterial does).
	maxon::Bool world = false;
	ColorStore* colors = nullptr;      ///< every colour written into a port goes through it; nullptr: colours are written as they are
};

/// A number a conversion computed from a picture and wrote as a plain value: the size of one texel, which Blender computes
/// when it loads the image (protocol.md, "Node graphs"; G5 of the design). It no longer follows the picture.
struct FrozenTexel
{
	maxon::String image;            ///< the image item's id
	maxon::String path;             ///< its file
	maxon::Int32 width = 0;         ///< the size used; 0 when the picture could not be read (the socket kept its default)
	maxon::Int32 height = 0;
};

/// A file of the session the keeper copied (TextureKeeper::Keep).
struct KeptFile
{
	maxon::String image;            ///< the image item's id
	maxon::String path;             ///< where the copy is
};

/// What a conversion did, and what it could not.
struct ConvertReport
{
	maxon::Int nodes = 0;                   ///< nodes written
	maxon::Int wires = 0;                   ///< wires written
	maxon::Int files = 0;                   ///< files of the session the keeper copied
	maxon::BaseArray<maxon::String> lines;  ///< for the console, each worded as SceneWriter::Warn words a render's: Material "...": ...
	maxon::Bool empty = false;              ///< nothing would be wired into the Material Output (the World Output of a world): no material was made
	maxon::BaseArray<FrozenTexel> texels;   ///< texel sizes written as numbers
	maxon::BaseArray<KeptFile> kept;        ///< the files the keeper copied
};

/// The file of an image as a node of a converted material names it: relative to @p doc's folder where it lies under it (the
/// readers join the two, MaterialExporter::ResolveImageUrl), else as it is. Shared by every writer (0.4.0, C1 and C4).
maxon::Result<maxon::Url> MakeImageUrl(const cinema::BaseDocument* doc, const maxon::String& path);

/// The name a keeper is asked to copy a file of the session under (TextureKeeper::Keep): the material's name in plain
/// characters, the last 8 characters of the image id, the file's suffix ("Gold_3f9a01c2.exr").
maxon::String KeptFileName(const maxon::String& material, const maxon::String& imageId, const maxon::String& path);

//----------------------------------------------------------------------------------------
/// A new material (Mmaterial) with a graph of Cycles nodes that holds @p translated: one node per node of its graph (the
/// table nodespace/cycles_nodes.h has Blender's types, sockets and settings), each setting and value in the type the reader
/// reads it in, the wires, the material's own settings on the Material Output, an image's file and colour space, a Color
/// Ramp's stops, the curves of a curve node; an Attribute node for every name the translation asked of the scene without one,
/// so that what the material asks of the scene stays the same (TranslatedMaterial::reads). Everything is resolved before
/// anything is made: what has no place in the node space is left out and named in @p report, and a material whose output
/// would get nothing is not made (ConvertReport::empty, nullptr returned).
///
/// The material is not inserted into any document; the caller owns it. Main thread (a file's size may be read from disk).
/// @param[in] exporter    The exporter that translated it: its image table (FindImage) and its document's folder and colours.
/// @return                The material, or nullptr when it would be empty.
//----------------------------------------------------------------------------------------
maxon::Result<cinema::BaseMaterial*> WriteCyclesMaterial(MaterialExporter& exporter, const TranslatedMaterial& translated,
	const CyclesGraphOptions& options, ConvertReport& report);

} // namespace cyclesrender

#endif // CYCLESRENDER_CYCLES_GRAPH_WRITER_H__
