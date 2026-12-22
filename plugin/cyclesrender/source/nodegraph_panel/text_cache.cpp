// SPDX-License-Identifier: Apache-2.0
// Texts as pictures (text_cache.h).

#include "c4d.h"

#include "text_cache.h"

namespace cyclesrender
{

// Beyond this many pictures all are thrown away and made again as needed: a graph shows a few hundred at one zoom.
static const maxon::Int MAXIMUM = 6000;

static const maxon::UChar COLORS[maxon::Int(TEXTCOLOR::COUNT)][3] = { { 208, 208, 208 }, { 255, 255, 255 }, { 160, 160, 160 } };

CachedText TextCache::Make(const maxon::String& text, cinema::Int32 size, TEXTCOLOR color)
{
	CachedText made;
	cinema::AutoAlloc<cinema::GeClipMap> map;
	if (!map || map->Init(1, 1, 32) != cinema::IMAGERESULT::OK)
		return made;
	cinema::BaseContainer font;
	cinema::GeClipMap::GetDefaultFont(cinema::GE_FONT_DEFAULT_SYSTEM, &font);
	map->BeginDraw();
	map->SetFont(&font, maxon::Float(size * TEXT_OVERSIZE));
	// (Whole pixels as drawn, so that the picture is scaled by exactly TEXT_OVERSIZE.)
	const cinema::Int32 width = (map->GetTextWidth(text) + TEXT_OVERSIZE - 1) / TEXT_OVERSIZE * TEXT_OVERSIZE;
	const cinema::Int32 height = (map->GetTextHeight() + TEXT_OVERSIZE - 1) / TEXT_OVERSIZE * TEXT_OVERSIZE;
	map->EndDraw();
	if (width <= 0 || height <= 0 || map->Init(width, height, 32) != cinema::IMAGERESULT::OK)
		return made;

	// White on black: how bright a pixel is says how much of the letter covers it, which becomes the alpha.
	map->BeginDraw();
	map->SetColor(0, 0, 0);
	map->FillRect(0, 0, width - 1, height - 1);
	map->SetFont(&font, maxon::Float(size * TEXT_OVERSIZE));
	map->SetColor(255, 255, 255);
	map->TextAt(0, 0, text);
	// The pixels can only be read before EndDraw() (measured: afterwards every call is a "CRITICAL: Stop" and gives no colour).
	finally { map->EndDraw(); };

	cinema::BaseBitmap* bitmap = cinema::BaseBitmap::Alloc();
	if (!bitmap || bitmap->Init(width, height, 24) != cinema::IMAGERESULT::OK)
	{
		cinema::BaseBitmap::Free(bitmap);
		return made;
	}
	cinema::BaseBitmap* const alpha = bitmap->AddChannel(true, true);
	const maxon::UChar* const rgb = COLORS[maxon::Int(color)];
	for (cinema::Int32 y = 0; y < height; ++y)
	{
		for (cinema::Int32 x = 0; x < width; ++x)
		{
			cinema::Int32 r = 0;
			cinema::Int32 g = 0;
			cinema::Int32 b = 0;
			cinema::Int32 a = 0;
			map->GetPixelRGBA(x, y, &r, &g, &b, &a);
			bitmap->SetPixel(x, y, rgb[0], rgb[1], rgb[2]);
			if (alpha)
				bitmap->SetAlphaPixel(alpha, x, y, (r + g + b) / 3);
		}
	}
	made.bitmap = bitmap;
	made.width = width / TEXT_OVERSIZE;
	made.height = height / TEXT_OVERSIZE;
	return made;
}

CachedText TextCache::Get(const maxon::String& text, cinema::Int32 size, TEXTCOLOR color)
{
	if (text.IsEmpty())
		return CachedText();
	const maxon::Tuple<maxon::String, maxon::Int32> key(text, size * maxon::Int32(TEXTCOLOR::COUNT) + maxon::Int32(color));
	const CachedText* const found = _texts.FindValue(key);
	if (found)
		return *found;
	if (_texts.GetCount() >= MAXIMUM)
		Flush();
	CachedText made = Make(text, size, color);
	iferr (_texts.Insert(key, made))
		cinema::BaseBitmap::Free(made.bitmap);
	return made;
}

void TextCache::Flush()
{
	for (auto& entry : _texts)
		cinema::BaseBitmap::Free(entry.GetValue().bitmap);
	_texts.Reset();
}

} // namespace cyclesrender
