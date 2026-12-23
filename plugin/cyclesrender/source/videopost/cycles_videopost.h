// SPDX-License-Identifier: Apache-2.0
// The Cycles Render engine as Cinema 4D sees it: a VideoPostData registered as a renderer.

#ifndef CYCLESRENDER_CYCLES_VIDEOPOST_H__
#define CYCLESRENDER_CYCLES_VIDEOPOST_H__

#include "c4d.h"
#include "c4d_videopostdata.h"

#include "../scene/redshift_view.h"
#include "../scene/scene_writer.h"
#include "../session/bridge_client.h"
#include "render_settings_map.h"

namespace cyclesrender
{

/// Ends the final render's Blender that g_cyclesRenderKeepBlender (a development setting for tests) kept after the
/// last render job, if any. Called when the plugin ends.
void FreeKeptFinalBlender();

//----------------------------------------------------------------------------------------
/// Writes the scene of @p doc at its current time into @p writer as a final frame exports it: with motion blur
/// (ExportSettings::motionBlur) or the Vector pass the document is evaluated at the moments the shutter opens and
/// closes and written at the middle of the open shutter, otherwise it is evaluated once when @p evaluate is set (a
/// copy whose generators were not built: the Interactive Render Region's, a scene saver's clone). Every evaluation is
/// a render's (BUILDFLAGS::EXTERNALRENDERER). For CyclesVideoPost and the scene saver (scene/blend_saver.h).
/// @param[in] vectorPassOn  Whether a Vector pass is rendered: the Picture Viewer's (CYCLES_PASS_VECTOR) or the one of
///                          the file Blender writes (CYCLES_FILE_PASS_VECTOR).
/// @param[in] thread        Tested for a cancel after the evaluations; may be nullptr.
//----------------------------------------------------------------------------------------
maxon::Result<void> WriteFinalScene(cinema::BaseDocument* doc, const ExportSettings& exportSettings, maxon::Bool vectorPassOn, maxon::Bool evaluate,
	cinema::BaseThread* thread, SceneWriter& writer);

//----------------------------------------------------------------------------------------
/// The renderer the user selects in the Render Settings. Cinema 4D creates one instance per
/// render job (it renders a clone of the document) and calls Execute() for every stage of
/// every frame.
///
/// One render job uses one Blender: it is started for the job's first frame and shut down
/// when the frame sequence closes, so an animation does not start Blender per frame. From
/// the second frame on only the scene items that changed are sent (SyncState).
///
/// Render passes: every pass switched on in the settings is asked from Cinema 4D as a named
/// "post effect" buffer (AllocateBuffers). Cinema 4D creates those only when Multi-Pass is on
/// and has a "Post Effects" entry; the passes then show as layers in the Picture Viewer and
/// are saved with the multi-pass file.
//----------------------------------------------------------------------------------------
class CyclesVideoPost : public cinema::VideoPostData
{
	INSTANCEOF(CyclesVideoPost, cinema::VideoPostData)

public:
	static cinema::NodeData* Alloc() { return NewObjClear(CyclesVideoPost); }

	virtual cinema::Bool Init(cinema::GeListNode* node, cinema::Bool isCloneInit) override;
	virtual void Free(cinema::GeListNode* node) override;
	virtual cinema::Bool GetDDescription(const cinema::GeListNode* node, cinema::Description* description, cinema::DESCFLAGS_DESC& flags) const override;
	virtual cinema::Bool SetDParameter(cinema::GeListNode* node, const cinema::DescID& id, const cinema::GeData& data, cinema::DESCFLAGS_SET& flags) override;
	/// The Output tab shows Cinema 4D's own Width, Height and Pixel Aspect (output_settings.h).
	virtual cinema::Bool GetDParameter(const cinema::GeListNode* node, const cinema::DescID& id, cinema::GeData& data, cinema::DESCFLAGS_GET& flags) const override;
	virtual cinema::Bool GetDEnabling(const cinema::GeListNode* node, const cinema::DescID& id, const cinema::GeData& data,
		cinema::DESCFLAGS_ENABLE flags, const cinema::BaseContainer* itemdesc) const override;
	virtual cinema::VIDEOPOSTINFO GetRenderInfo(cinema::BaseVideoPost* node) override;
	virtual void AllocateBuffers(cinema::BaseVideoPost* node, cinema::Render* render, cinema::BaseDocument* doc) override;
	virtual cinema::Bool RenderEngineCheck(const cinema::BaseVideoPost* node, cinema::Int32 id) const override;
	virtual cinema::RENDERRESULT Execute(cinema::BaseVideoPost* node, cinema::VideoPostStruct* vps) override;
	/// Gives Cinema 4D's line effects the picture (_handsLines). Several threads at a time.
	virtual void ExecuteLine(cinema::BaseVideoPost* node, cinema::PixelPost* pp) override;

private:
	/// RenderFrame() with what goes wrong said in the console.
	cinema::RENDERRESULT RenderStage(cinema::BaseVideoPost* node, cinema::VideoPostStruct* vps, cinema::VPBuffer* rgba);

	/// Keeps a picture (RGBA float32, top row first) for ExecuteLine().
	maxon::Result<void> KeepLines(const maxon::Block<const maxon::Char>& pixels, maxon::Int32 width, maxon::Int32 height);
	/// After Cinema 4D's buckets, whose lines carried the picture: their alpha is that of another scene, the picture's comes back.
	maxon::Result<void> RestoreAlpha(cinema::VPBuffer* rgba);

	/// Renders the current frame of vps->doc in Blender and writes it into @p rgba.
	maxon::Result<void> RenderFrame(const cinema::BaseContainer& settings, cinema::VideoPostStruct* vps, cinema::VPBuffer* rgba);

	/// Writes RGBA float pixels, top row first, as the frame's picture into @p rgba: with the colours Cinema 4D expects there.
	/// @param[in] finished  The frame itself, not a picture on the way to it.
	maxon::Result<void> WritePicture(const cinema::BaseContainer& settings, cinema::VideoPostStruct* vps, cinema::VPBuffer* rgba,
		const maxon::Block<const maxon::Char>& pixels, maxon::Bool finished);

	/// Keeps Cinema 4D's own renderer from running its render boxes over the Picture Viewer. Before each frame, for a
	/// render shown there.
	void HoldBuckets(cinema::BaseVideoPost* node, cinema::VideoPostStruct* vps);

	/// Starts Blender for this render job and sends the render settings.
	maxon::Result<void> OpenSession(const cinema::BaseContainer& settings, cinema::VideoPostStruct* vps);

	/// Ends the job's Blender: asks it to quit when @p cleanly, otherwise stops it at once.
	void CloseSession(maxon::Bool cleanly);

	/// Prints each warning once per render job.
	void Report(const maxon::BaseArray<maxon::String>& warnings);

	/// A render pass switched on in the settings and the Cinema 4D buffer asked for it.
	struct PassBuffer
	{
		const RenderPass* pass = nullptr;
		maxon::Int32 bufferId = 0;
	};

	maxon::BaseArray<PassBuffer> _passes;
	/// An effect is on that works on the lines of Cinema 4D's own buckets and not on the finished buffer (Color Correction). The
	/// frame is then rendered before the buckets, and they are handed its lines.
	maxon::Bool _handsLines = false;
	maxon::BaseArray<maxon::Float32> _lines;	///< that frame, RGBA, as rendered
	maxon::Int32 _linesWidth = 0;
	maxon::Int32 _linesHeight = 0;
	maxon::AtomicBool _linesTaken;          ///< the buckets have run over it
	cinema::BaseContainer _region;          ///< the job's render region as the Render Settings have it (HoldBuckets changes Cinema 4D's)
	maxon::Bool _passesMissingReported = false;
	maxon::Bool _writesFile = false;        ///< this job writes Blender's own file (file_output.h)
	BridgeClient* _client = nullptr;
	SyncState _sync;                        ///< what the job's Blender holds
	maxon::Int _framesRendered = 0;
	maxon::BaseArray<maxon::String> _reported;
	RedshiftView _redshiftView;             ///< Redshift's view for a Basic document set up for Redshift (redshift_view.h)
};

/// Registers the renderer with Cinema 4D. Called once from PluginStart().
cinema::Bool RegisterCyclesVideoPost();

} // namespace cyclesrender

#endif // CYCLESRENDER_CYCLES_VIDEOPOST_H__
