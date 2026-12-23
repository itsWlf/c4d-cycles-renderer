// SPDX-License-Identifier: Apache-2.0
// A Picture Viewer render that shows its picture while Blender renders it (live_picture.h).

#include "c4d.h"
#include "c4d_general.h"
#include "lib_batchrender.h"

#include "../prefs/settings.h"
#include "live_picture.h"

namespace cyclesrender
{

static maxon::Bool HasFlag(const cinema::VideoPostStruct* vps, cinema::RENDERFLAGS flag)
{
	return (vps->renderflags & flag) != cinema::RENDERFLAGS::NONE;
}

maxon::Bool IsPictureViewerRender(const cinema::VideoPostStruct* vps)
{
	// "Render to Picture Viewer" is an external render that opens the viewer (measured: flags 101); a script's
	// RenderDocument does not say so.
	return vps && HasFlag(vps, cinema::RENDERFLAGS::EXTERNAL) && HasFlag(vps, cinema::RENDERFLAGS::OPEN_PICTUREVIEWER);
}

maxon::Bool ShowsLivePicture(const cinema::VideoPostStruct* vps)
{
	if (!vps || !GetLivePictureViewerRender())
		return false;
	// The application itself: not Commandline, c4dpy, a Team Render client or server; and not run without its interface.
	if (cinema::GeGetVersionType() != cinema::VERSIONTYPE::CINEMA4D || cinema::GeGetCinemaInfo(cinema::CINEMAINFO::FORBID_GUI))
		return false;
	// A Team Render job, on whichever side.
	if (vps->net || vps->net_server)
		return false;
	// The Render Queue, Team Render, previews and the interactive region each have a flag of their own.
	if (!IsPictureViewerRender(vps) || HasFlag(vps, cinema::RENDERFLAGS::BATCHRENDER) || HasFlag(vps, cinema::RENDERFLAGS::NET) ||
		HasFlag(vps, cinema::RENDERFLAGS::PREVIEWRENDER) || HasFlag(vps, cinema::RENDERFLAGS::IRR))
		return false;
	// While the queue renders no other render is taken for the user's own, should a version not set its flag.
	cinema::BatchRender* const queue = cinema::GetBatchRender();
	return !queue || !queue->IsRendering();
}

LivePicture::LivePicture(const maxon::String& token) : _token(token)
{
	// Without a block no frame of this Blender was shown yet: Waiting() opens it when there is one.
	iferr (_reader.Open(_token))
		return;
	_frame.frameId = _reader.GetStatus().frameId;
}

void LivePicture::Waiting()
{
	// The block appears with the first picture Blender has to show.
	if (!_reader.IsOpen())
	{
		iferr (_reader.Open(_token))
			return;
	}
	// A picture that changed while it was copied is taken the next time.
	iferr (const maxon::Bool got = _reader.Read(_frame))
		return;
	if (got)
		Show(_frame);
}

} // namespace cyclesrender
