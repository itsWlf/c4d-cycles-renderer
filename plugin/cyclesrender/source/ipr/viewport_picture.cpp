// SPDX-License-Identifier: Apache-2.0
// The IPR's picture in one of Cinema 4D's views: its bitmaps, filled on the frame thread and drawn by the scene hook
// (viewport_picture.h).

#include "c4d.h"
#include "c4d_basebitmap.h"
#include "c4d_basedraw.h"
#include "maxon/parallelfor.h"
#include "maxon/spinlock.h"

#include "../prefs/settings.h"
#include "../scene/document_colors.h"
#include "../scene/redshift_view.h"
#include "../videopost/render_settings_map.h"
#include "ipr_image_area.h"
#include "viewport_picture.h"

namespace cyclesrender
{

namespace
{

// Three bitmaps take turns (viewport_picture.h): the one shown, one a redraw may still be drawing, one to fill.
constexpr maxon::Int VIEWPORT_SLOTS = 3;

// One of the bitmaps, and what is known of it.
struct PictureSlot
{
	cinema::BaseBitmap* bitmap = nullptr;
	maxon::Int64 drawnIn = -1;				///< the redraw (PictureState::serial) it was last drawn in; -1: never
	maxon::Bool floats = false;				///< RGB floats (96 bits); else 8-bit display values
	maxon::Bool drawnSinceFill = false;
	maxon::Float64 filledAt = 0.0;		///< GeGetMilliSeconds() when it was filled
	maxon::UInt64 frameId = 0;
	maxon::UInt64 hash = 0;						///< Frame::contentHash of what it holds
};

// A bitmap no longer in a slot, freed once no redraw can be drawing it.
struct RetiredPicture
{
	cinema::BaseBitmap* bitmap = nullptr;
	maxon::Int64 drawnIn = -1;
};

struct PictureState
{
	const void* target = nullptr;			///< the view drawn into; compared, never dereferenced
	const void* counted = nullptr;		///< the view whose redraws are counted: the target, or the last one
	maxon::Int64 serial = 0;					///< redraws of `counted` begun
	PictureSlot slots[VIEWPORT_SLOTS];
	maxon::Int shown = -1;
	maxon::Int filling = -1;					///< the slot being filled, outside the lock
	maxon::BaseArray<RetiredPicture> retired;
	maxon::Bool floats = true;				///< how the next fill draws the colours (UpdateViewportPictureColours)
	maxon::Bool hasRegion = false;
	maxon::Float64 region[4] = { 0.0, 0.0, 1.0, 1.0 };
	maxon::String status;
	maxon::Bool freed = false;				///< C4DPL_ENDACTIVITY has come
	ViewportPictureStats stats;
};

PictureState& State()
{
	static PictureState state;
	return state;
}

// Guards PictureState; held only for assignments, never while a bitmap is filled or drawn.
maxon::Spinlock g_pictureLock;
// The 8-bit way's colours (DisplayTransform): built on the main thread, applied on the frame thread.
maxon::Spinlock g_transformLock;
DisplayTransform* g_transform = nullptr;
// The frame thread's (or, for a refill, the main thread's) scratch for the 8-bit way; used by one filler at a time.
maxon::BaseArray<maxon::UChar> g_bytes;

maxon::Bool IsFreeable(const RetiredPicture& picture, maxon::Int64 serial)
{
	// Never drawn, or drawn before the redraw before the last one began: no redraw can be drawing it.
	return picture.drawnIn < 0 || picture.drawnIn + 1 < serial;
}

// Writes @p frame into @p bitmap: RGB floats as they are (the view applies its transform), or 8-bit through the
// IPR window's DisplayTransform.
maxon::Bool WriteRows(cinema::BaseBitmap* bitmap, const Frame& frame, maxon::Bool floats)
{
	const maxon::Int32 width = frame.width;
	const maxon::Int32 height = frame.height;
	const maxon::Float32* const source = frame.pixels.GetFirst();
	if (floats)
	{
		// RGBA floats in, 16 bytes a pixel: SetPixelCnt takes the first three of each.
		for (maxon::Int32 y = 0; y < height; ++y)
		{
			maxon::UChar* const row = reinterpret_cast<maxon::UChar*>(const_cast<maxon::Float32*>(source + maxon::Int(y) * width * 4));
			bitmap->SetPixelCnt(0, y, width, row, 16, cinema::COLORMODE::RGBf, cinema::PIXELCNT::NONE);
		}
		return true;
	}
	iferr (g_bytes.Resize(maxon::Int(width) * height * 3, maxon::COLLECTION_RESIZE_FLAGS::POD_UNINITIALIZED))
		return false;
	{
		maxon::ScopedLock guard(g_transformLock);
		if (!g_transform)
			return false;
		const DisplayTransform& transform = *g_transform;
		maxon::UChar* const target = g_bytes.GetFirst();
		maxon::ParallelFor::Dynamic(0, maxon::Int(height), [source, target, width, &transform](maxon::Int y)
		{
			const maxon::Float32* in = source + y * width * 4;
			maxon::UChar* out = target + y * width * 3;
			for (maxon::Int x = 0; x < width; ++x, in += 4, out += 3)
				transform.Apply(in, out);
		});
	}
	for (maxon::Int32 y = 0; y < height; ++y)
		bitmap->SetPixelCnt(0, y, width, g_bytes.GetFirst() + maxon::Int(y) * width * 3, 3, cinema::COLORMODE::RGB, cinema::PIXELCNT::NONE);
	return true;
}

// FillViewportPicture(), and the main thread's refill of the frame it holds when the colours' way changed. @p wait: wait
// for another filler (the frame thread); otherwise leave it to the other.
void Fill(const Frame& frame, maxon::Bool wait)
{
	if (frame.width < 1 || frame.height < 1 || frame.pixels.GetCount() < maxon::Int(frame.width) * frame.height * 4)
		return;
	PictureState& s = State();
	maxon::Int slot = -1;
	maxon::Bool floats = true;
	while (true)
	{
		{
			maxon::ScopedLock guard(g_pictureLock);
			if (!s.target || s.freed)
				return;
			if (s.filling < 0)
			{
				const PictureSlot* const shown = s.shown >= 0 ? &s.slots[s.shown] : nullptr;
				if (shown && shown->bitmap && frame.contentHash != 0 && shown->hash == frame.contentHash && shown->floats == s.floats
					&& shown->bitmap->GetBw() == frame.width && shown->bitmap->GetBh() == frame.height)
				{
					++s.stats.sameSkipped;
					return;
				}
				// One that is not shown and that no redraw under way draws (drawn, if at all, before the last redraw began).
				for (maxon::Int i = 0; i < VIEWPORT_SLOTS && slot < 0; ++i)
				{
					if (i != s.shown && s.slots[i].drawnIn < s.serial)
						slot = i;
				}
				if (slot < 0)
					return;	// (three slots always leave one: the shown one and one drawn in the last redraw at most)
				s.filling = slot;
				floats = s.floats;
				break;
			}
			if (!wait)
				return;
		}
		cinema::GeSleep(1);
	}

	const maxon::Float64 started = cinema::GeGetMilliSeconds();
	// The slot is this filler's until `filling` is given back: nobody else touches it.
	PictureSlot& target = s.slots[slot];
	RetiredPicture old;
	maxon::Bool made = false;
	if (!target.bitmap || target.floats != floats || target.bitmap->GetBw() != frame.width || target.bitmap->GetBh() != frame.height)
	{
		old.bitmap = target.bitmap;
		old.drawnIn = target.drawnIn;
		target.bitmap = cinema::BaseBitmap::Alloc();
		if (target.bitmap && target.bitmap->Init(frame.width, frame.height, floats ? 96 : 24) != cinema::IMAGERESULT::OK)
			cinema::BaseBitmap::Free(target.bitmap);
		target.drawnIn = -1;
		made = target.bitmap != nullptr;
	}
	maxon::Bool written = false;
	if (target.bitmap)
	{
		written = WriteRows(target.bitmap, frame, floats);
		// Uploaded again by the next DrawTexture (measured in V1: without it the old picture stays).
		target.bitmap->SetDirty();
	}
	const maxon::Float64 ended = cinema::GeGetMilliSeconds();

	maxon::ScopedLock guard(g_pictureLock);
	if (old.bitmap)
	{
		iferr (s.retired.Append(old))
		{
			// Kept in no list, it would never be freed: the slot keeps it instead, and the new one goes.
			cinema::BaseBitmap::Free(target.bitmap);
			target.bitmap = old.bitmap;
			target.drawnIn = old.drawnIn;
			made = false;
			written = false;
		}
	}
	if (made)
		++s.stats.alive;
	s.filling = -1;
	if (!written)
		return;
	target.floats = floats;
	target.frameId = frame.frameId;
	target.hash = frame.contentHash;
	target.filledAt = ended;
	target.drawnSinceFill = false;
	if (s.target && !s.freed)
		s.shown = slot;
	++s.stats.fills;
	s.stats.fillMs += ended - started;
	s.stats.fillMaxMs = maxon::Max(s.stats.fillMaxMs, ended - started);
}

} // namespace

void SetViewportPictureTarget(const cinema::BaseDraw* view)
{
	PictureState& s = State();
	maxon::ScopedLock guard(g_pictureLock);
	if (view == s.target || s.freed)
		return;
	if (!view)
	{
		// The picture goes: every bitmap but the one being filled (it was never drawn and stays in its slot) waits until no
		// redraw can be drawing it.
		for (maxon::Int i = 0; i < VIEWPORT_SLOTS; ++i)
		{
			PictureSlot& slot = s.slots[i];
			if (i == s.filling || !slot.bitmap)
				continue;
			RetiredPicture old;
			old.bitmap = slot.bitmap;
			old.drawnIn = slot.drawnIn;
			iferr (s.retired.Append(old))
				continue;	// (it stays in its slot, freed at the end)
			slot = PictureSlot();
		}
		s.shown = -1;
		s.target = nullptr;
		return;
	}
	if (s.counted && s.counted != view)
	{
		// The redraws counted from now on are another view's: what was drawn into the last one waits two of them.
		for (PictureSlot& slot : s.slots)
		{
			if (slot.drawnIn >= 0)
				slot.drawnIn = s.serial;
		}
		for (RetiredPicture& old : s.retired)
		{
			if (old.drawnIn >= 0)
				old.drawnIn = s.serial;
		}
	}
	s.target = view;
	s.counted = view;
}

maxon::Bool UpdateViewportPictureColours(cinema::BaseDocument* doc)
{
	// The view applies its transform to floats on the GPU as the window does on the CPU with OCIO, and with Basic and
	// Linear Workflow (the sRGB curve) [measured, V1]. Not Basic without Linear Workflow (untested: drawn as the window's
	// 8-bit picture) and not Redshift's view in a Basic document, which the view does not know.
	const DocumentColors colors(doc);
	const maxon::Bool floats = !doc || colors.IsOcio() || (colors.CurveOnScreen() && !GetRedshiftView(doc, GetDocumentRenderSettings(doc)).acts);
	if (!floats)
	{
		maxon::ScopedLock guard(g_transformLock);
		if (!g_transform)
		{
			iferr (g_transform = NewObj(DisplayTransform))
				g_transform = nullptr;
		}
		if (g_transform)
		{
			iferr (g_transform->Update(doc))
			{
				// The 8-bit way then draws nothing new; the floats would be wrong too.
			}
		}
	}
	maxon::ScopedLock guard(g_pictureLock);
	State().floats = floats;
	State().stats.floats = floats;
	return floats;
}

void SetViewportPictureRegion(maxon::Bool has, const maxon::Float64* region)
{
	PictureState& s = State();
	maxon::ScopedLock guard(g_pictureLock);
	s.hasRegion = has && region;
	for (maxon::Int i = 0; i < 4; ++i)
		s.region[i] = s.hasRegion ? maxon::Clamp01(region[i]) : (i < 2 ? 0.0 : 1.0);
}

void SetViewportPictureStatus(const maxon::String& line)
{
	PictureState& s = State();
	maxon::ScopedLock guard(g_pictureLock);
	s.status = line;
}

void FillViewportPicture(const Frame& frame)
{
	Fill(frame, true);
}

void DrawViewportPicture(cinema::BaseDraw* bd, cinema::SCENEHOOKDRAW flags)
{
	// The Preferences' switch first of all: off, nothing is drawn, whatever else is set.
	if (!IsIprViewportAllowed() || !bd)
		return;
	PictureState& s = State();
	cinema::BaseBitmap* bitmap = nullptr;
	maxon::Bool floats = false;
	maxon::Bool fresh = false;
	maxon::Float64 filledAt = 0.0;
	maxon::Float64 region[4] = { 0.0, 0.0, 1.0, 1.0 };
	maxon::String status;
	{
		maxon::ScopedLock guard(g_pictureLock);
		if (s.freed)
			return;
		if (bd == s.counted && (flags & cinema::SCENEHOOKDRAW::DRAW_PASS_AFTER_CLEAR) != cinema::SCENEHOOKDRAW::NONE)
		{
			// A redraw of the view begins: the one before it has completed.
			++s.serial;
			++s.stats.redraws;
		}
		if (bd != s.target || (flags & cinema::SCENEHOOKDRAW::DRAW_PASS) == cinema::SCENEHOOKDRAW::NONE)
			return;
		if (s.shown >= 0 && s.slots[s.shown].bitmap)
		{
			PictureSlot& slot = s.slots[s.shown];
			bitmap = slot.bitmap;
			floats = slot.floats;
			fresh = !slot.drawnSinceFill;
			filledAt = slot.filledAt;
			slot.drawnSinceFill = true;
			slot.drawnIn = s.serial;
			s.stats.drawnFrame = slot.frameId;
		}
		for (maxon::Int i = 0; i < 4; ++i)
			region[i] = s.region[i];
		status = s.status;
	}

	maxon::Int32 l = 0;
	maxon::Int32 t = 0;
	maxon::Int32 r = 0;
	maxon::Int32 b = 0;
	bd->GetFrame(&l, &t, &r, &b);
	if (bitmap)
	{
		// The whole frame (inclusive right and bottom), or the render region's part of it; the bitmap's first row on top.
		const maxon::Float64 width = maxon::Float64(r - l + 1);
		const maxon::Float64 height = maxon::Float64(b - t + 1);
		const maxon::Float64 x0 = l + region[0] * width;
		const maxon::Float64 y0 = t + region[1] * height;
		const maxon::Float64 x1 = l + region[2] * width;
		const maxon::Float64 y1 = t + region[3] * height;
		const cinema::Vector points[4] = { cinema::Vector(x0, y0, 0.0), cinema::Vector(x1, y0, 0.0), cinema::Vector(x1, y1, 0.0), cinema::Vector(x0, y1, 0.0) };
		const cinema::Vector colors[4] = { cinema::Vector(1.0), cinema::Vector(1.0), cinema::Vector(1.0), cinema::Vector(1.0) };
		const cinema::Vector normals[4] = { cinema::Vector(0.0, 0.0, -1.0), cinema::Vector(0.0, 0.0, -1.0), cinema::Vector(0.0, 0.0, -1.0), cinema::Vector(0.0, 0.0, -1.0) };
		const cinema::Vector uvs[4] = { cinema::Vector(region[0], region[1], 0.0), cinema::Vector(region[2], region[1], 0.0), cinema::Vector(region[2], region[3], 0.0),
			cinema::Vector(region[0], region[3], 0.0) };
		const cinema::DRAW_TEXTUREFLAGS textureFlags = cinema::DRAW_TEXTUREFLAGS::INTERPOLATION_LINEAR |
			(floats ? cinema::DRAW_TEXTUREFLAGS::ALLOW_FLOATINGPOINT | cinema::DRAW_TEXTUREFLAGS::USE_PROFILE_COLOR : cinema::DRAW_TEXTUREFLAGS::NONE);
		bd->SetMatrix_Screen();
		bd->SetLightList(BDRAW_SETLIGHTLIST_NOLIGHTS);
		bd->SetTransparency(0);
		const maxon::Float64 started = cinema::GeGetMilliSeconds();
		bd->DrawTexture(bitmap, points, colors, normals, uvs, 4, cinema::DRAW_ALPHA::NONE, textureFlags);
		const maxon::Float64 ended = cinema::GeGetMilliSeconds();
		maxon::ScopedLock guard(g_pictureLock);
		++s.stats.draws;
		if (fresh)
		{
			++s.stats.newDraws;
			s.stats.drawMs += ended - started;
			s.stats.drawMaxMs = maxon::Max(s.stats.drawMaxMs, ended - started);
			s.stats.delayMs += ended - filledAt;
			s.stats.delayMaxMs = maxon::Max(s.stats.delayMaxMs, ended - filledAt);
		}
	}
	if (status.IsPopulated())
	{
		bd->SetMatrix_Screen();
		bd->DrawHUDText(l + 10, maxon::Max(t, b - 52), status);
	}
}

void ReleaseViewportPictures()
{
	PictureState& s = State();
	maxon::BaseArray<cinema::BaseBitmap*> gone;
	{
		maxon::ScopedLock guard(g_pictureLock);
		for (maxon::Int i = s.retired.GetCount() - 1; i >= 0; --i)
		{
			if (!IsFreeable(s.retired[i], s.serial))
				continue;
			iferr (gone.Append(s.retired[i].bitmap))
				continue;
			s.retired.Erase(i) iferr_ignore("Erasing does not allocate.");
		}
		s.stats.alive -= gone.GetCount();
		s.stats.freed += gone.GetCount();
	}
	for (cinema::BaseBitmap*& bitmap : gone)
		cinema::BaseBitmap::Free(bitmap);
}

void FreeViewportPictures()
{
	PictureState& s = State();
	// Nothing is filled or drawn from now on; a fill under way ends first (a few milliseconds).
	for (maxon::Int waited = 0; waited < 2000; ++waited)
	{
		{
			maxon::ScopedLock guard(g_pictureLock);
			s.freed = true;
			s.target = nullptr;
			if (s.filling < 0)
				break;
		}
		cinema::GeSleep(1);
	}
	maxon::BaseArray<cinema::BaseBitmap*> gone;
	{
		maxon::ScopedLock guard(g_pictureLock);
		for (PictureSlot& slot : s.slots)
		{
			if (slot.bitmap)
				gone.Append(slot.bitmap) iferr_ignore("Out of memory at the end: the bitmap is left.");
			slot = PictureSlot();
		}
		for (RetiredPicture& old : s.retired)
			gone.Append(old.bitmap) iferr_ignore("Out of memory at the end: the bitmap is left.");
		s.retired.Reset();
		s.shown = -1;
		s.stats.alive -= gone.GetCount();
		s.stats.freed += gone.GetCount();
	}
	for (cinema::BaseBitmap*& bitmap : gone)
		cinema::BaseBitmap::Free(bitmap);
	maxon::ScopedLock guard(g_transformLock);
	DeleteObj(g_transform);
	g_bytes.Reset();
}

ViewportPictureStats GetViewportPictureStats()
{
	PictureState& s = State();
	maxon::ScopedLock guard(g_pictureLock);
	ViewportPictureStats stats = s.stats;
	const PictureSlot* const shown = s.shown >= 0 ? &s.slots[s.shown] : nullptr;
	stats.width = shown && shown->bitmap ? shown->bitmap->GetBw() : 0;
	stats.height = shown && shown->bitmap ? shown->bitmap->GetBh() : 0;
	stats.shownFrame = shown ? shown->frameId : 0;
	stats.target = s.target != nullptr;
	stats.allowed = IsIprViewportAllowed();
	return stats;
}

maxon::Bool RefillViewportPicture(const Frame& frame)
{
	const maxon::Int64 before = GetViewportPictureStats().fills;
	Fill(frame, false);
	return GetViewportPictureStats().fills != before;
}

} // namespace cyclesrender
