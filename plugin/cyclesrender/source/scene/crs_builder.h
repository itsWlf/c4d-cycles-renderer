// SPDX-License-Identifier: Apache-2.0
// A Cinema 4D document built from a Cycles Render Scene (0.4.0): the items Blender's export wrote (protocol/protocol.md,
// "A Cycles Render Scene file") become the plugin's own things, so that the document renders in Cycles Render as the scene
// rendered in Blender. The mirror of the scene export (scene_exporter.h), and of the export of Blender files: there the
// plugin describes Cinema 4D's scene in Blender's terms, here it reads such a description back.
//
// What an item becomes (docs/architecture.md, "A Cycles Render Scene opened"):
//   empty        a Null (a collection too)
//   mesh/object  a Polygon Object: n-gons kept, every UV map a UVW tag, colours Vertex Color tags, floats Vertex Maps, corner
//                normals a Normal tag, a polygon selection and a texture tag per material slot; a second object of the same
//                mesh and materials an Instance of the first
//   instancer    a Null that holds the mesh at the first copy's place and one Instance object in Multi-Instance mode with a
//                matrix for each other copy
//   light        a Cycles Light object (a node tree of one Emission is carried in its colour and power)
//   camera       a Camera with a Cycles Camera tag; the active one is the render view's camera
//   volume       a Volume Loader
//   curves       a Hair object whose guides are the curves (in the world's axes), with a Hair material for their width
//   pointcloud   a Polygon Object of points only (named: nothing in Cinema 4D renders bare points)
//   material     a material of Cycles nodes (materials/cycles_graph_writer.h)
//   world        a Cycles Environment of the type Material with a Cycles World Material
//   settings     Cycles Render as the renderer with the page's settings by Blender's paths, the picture's size, the frame,
//                the document's colour management in the file's working space
// Everything else is named (CrsBuildResult::leftOut), never dropped silently.

#ifndef CYCLESRENDER_CRS_BUILDER_H__
#define CYCLESRENDER_CRS_BUILDER_H__

#include "c4d.h"

#include "../materials/cycles_graph_writer.h"
#include "crs_file.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
/// What a build made, and what it could not.
//----------------------------------------------------------------------------------------
struct CrsBuildResult
{
	/// One kind of thing in the document and how many of it ("polygon objects", 12), in the order first made.
	struct Count
	{
		maxon::String what;
		maxon::Int count = 0;
	};
	maxon::BaseArray<Count> built;
	maxon::BaseArray<maxon::String> leftOut;   ///< sentences: what of the file was not built or built otherwise
	maxon::BaseArray<maxon::String> report;    ///< the file's own `report`: what Blender could not write
	maxon::Bool unreadable = false;            ///< the build failed because the header is not JSON, or not a Cycles Render Scene's

	/// "12 polygon objects, 3 Cycles Lights, ...", or "nothing".
	maxon::String Summary() const;
};

//----------------------------------------------------------------------------------------
/// Builds the scene of @p file into @p doc (an empty document; what it holds stays). Main thread: materials of Cycles nodes
/// are written, and a picture's size may be read from disk.
/// An error only for a header that is not a Cycles Render Scene's (CrsBuildResult::unreadable), a failure of Cinema 4D itself
/// or a cancel; whatever of the file has no place in a document, a material that cannot be written too, is in @p result.
/// @param[in] nodeColors  Every colour of a material's nodes is stored through it (materials/cycles_graph_writer.h, ColorStore);
///                        nullptr: as it is.
/// @param[in] ownDocument False when @p doc is a scene of the user's the file is added to: its colour management, render
///                        settings, frame rate, frame and view are then left as they are, which @p result says.
/// @param[in] cancel      Tested between the items when given: maxon::OperationCancelledError then.
//----------------------------------------------------------------------------------------
maxon::Result<void> BuildCrsDocument(cinema::BaseDocument* doc, const CrsFile& file, CrsBuildResult& result, ColorStore* nodeColors = nullptr,
	maxon::Bool ownDocument = true, cinema::BaseThread* cancel = nullptr);

} // namespace cyclesrender

#endif // CYCLESRENDER_CRS_BUILDER_H__
