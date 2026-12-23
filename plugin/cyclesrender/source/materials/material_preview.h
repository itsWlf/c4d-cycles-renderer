// SPDX-License-Identifier: Apache-2.0
// The picture of a material of Cycles nodes, or of a Cycles Preset Material, that Cinema 4D shows as its thumbnail: a ball
// wearing the material, rendered by Blender.
//
// Cinema 4D cannot compute Cycles nodes, so it asks the node space for the picture
// (nodespace/cycles_nodespace.cpp, the preview provider). The pictures come from a Blender of
// their own: a background Blender that is started with the first preview and stays until the
// plugin is unloaded, apart from the Blenders that render frames and the IPR. It is sent the
// material as a render is, and asked for `material_preview` (protocol.md).

#ifndef CYCLESRENDER_MATERIAL_PREVIEW_H__
#define CYCLESRENDER_MATERIAL_PREVIEW_H__

#include "c4d.h"
#include "maxon/graph.h"
#include "maxon/job.h"

#include "../scene/scene_writer.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
/// One preview. Prepare() reads the graph and must be called while the graph may be read;
/// Render() may then run on any thread, later, and blocks until Blender has answered.
//----------------------------------------------------------------------------------------
class MaterialPreview
{
	MAXON_DISALLOW_COPY_AND_ASSIGN(MaterialPreview);

public:
	/// The writer does not make Blender drop everything first: each preview's material replaces the last under one id, and
	/// images only an earlier preview used are removed (Render()).
	MaterialPreview() : _writer(false) { }

	/// Writes the material of @p graph (a graph of the Cycles node space) for Blender.
	maxon::Result<void> Prepare(const maxon::GraphModelRef& graph);
	/// The same for a material without a graph of its own (a Cycles Preset Material): as a Cycles render of it would be written.
	/// Its warnings are not said: a render says them.
	maxon::Result<void> Prepare(cinema::BaseMaterial* material);

	//----------------------------------------------------------------------------------------
	/// Renders the ball. Call once, after Prepare().
	/// @param[in] size     Side of the square picture in pixels.
	/// @param[out] pixels  RGBA, top row first, linear values; size * size * 4 numbers.
	/// @param[in] job      The job that wants the picture, or nullptr: when it is cancelled while other previews are
	///                     rendered first, this one is not rendered (maxon::OperationCancelledError).
	/// @param[in] cancelled  The same for a caller without such a job: true once nobody wants the picture any more. Or nullptr.
	//----------------------------------------------------------------------------------------
	maxon::Result<void> Render(maxon::Int size, maxon::BaseArray<maxon::Float32>& pixels, const maxon::JobRef* job = nullptr,
		const maxon::AtomicBool* cancelled = nullptr);

private:
	SceneWriter _writer;             ///< holds the material's items from Prepare() until Render() sends them
	maxon::Bool _prepared = false;   ///< Prepare() succeeded and Render() has not sent yet
};

/// Ends the Blender that renders previews, also while a preview waits for it. Call when the plugin is unloaded: no
/// preview is rendered afterwards.
void FreeMaterialPreviews();
/// True once FreeMaterialPreviews() was called: a thread that waits for a preview must give up. Any thread.
maxon::Bool AreMaterialPreviewsOver();

} // namespace cyclesrender

#endif // CYCLESRENDER_MATERIAL_PREVIEW_H__
