// SPDX-License-Identifier: Apache-2.0
// A Picture Viewer render shows its picture while Blender renders it (Preferences, "Live Picture Viewer Render").

#ifndef CYCLESRENDER_LIVE_PICTURE_H__
#define CYCLESRENDER_LIVE_PICTURE_H__

#include "c4d.h"
#include "c4d_videopostdata.h"

#include "../session/frame_reader.h"
#include "../session/protocol.h"

namespace cyclesrender
{

/// Whether the frame of @p vps goes into a Picture Viewer, whoever started the render.
maxon::Bool IsPictureViewerRender(const cinema::VideoPostStruct* vps);

//----------------------------------------------------------------------------------------
/// Whether the render job of @p vps may show its picture while it forms: a render to the Picture Viewer that a user of
/// the interactive Cinema 4D started, with the preference on. Everything else, and whatever cannot be told apart from
/// it with certainty, renders without: Cinema 4D's command line, c4dpy, a Team Render client, server or job, the Render
/// Queue (with or without its window), RenderDocument from a script, material previews, the render region of a view.
//----------------------------------------------------------------------------------------
maxon::Bool ShowsLivePicture(const cinema::VideoPostStruct* vps);

//----------------------------------------------------------------------------------------
/// While the plugin waits for a frame: hands on each unfinished picture that Blender publishes in shared memory
/// (protocol/protocol.md, "Frame block"). Nothing it does can fail the render.
//----------------------------------------------------------------------------------------
class LivePicture : public ExchangeWatcher
{
	MAXON_DISALLOW_COPY_AND_ASSIGN(LivePicture);

public:
	/// Make it before the frame is asked for: what Blender published by then is the picture of an earlier frame.
	/// @param[in] token  Of the Blender that renders (BridgeClient::GetToken()).
	explicit LivePicture(const maxon::String& token);

	virtual void Waiting() override;

protected:
	/// A new picture, on the thread that waits: RGBA float32, top row first.
	virtual void Show(const Frame& frame) = 0;

private:
	maxon::String _token;
	FrameReader _reader;
	Frame _frame;
};

} // namespace cyclesrender

#endif // CYCLESRENDER_LIVE_PICTURE_H__
