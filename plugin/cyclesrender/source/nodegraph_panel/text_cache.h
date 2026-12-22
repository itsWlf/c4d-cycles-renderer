// SPDX-License-Identifier: Apache-2.0
// Texts of any size for a user area. A user area writes only in Cinema 4D's few font sizes before 2026.3, so a text of
// another size is written once into a picture with an alpha channel and drawn as that from then on.

#ifndef CYCLESRENDER_TEXT_CACHE_H__
#define CYCLESRENDER_TEXT_CACHE_H__

#include "c4d.h"
#include "lib_clipmap.h"
#include "maxon/hashmap.h"

namespace cyclesrender
{

/// The colours a text can have on the canvas.
enum class TEXTCOLOR
{
	NORMAL = 0,		///< a row's name and value
	TITLE,				///< a node's title
	DIM,					///< a value over a slider, a hint
	COUNT
} MAXON_ENUM_LIST(TEXTCOLOR);

/// A user area counts in pixels before Windows' display scaling, and Cinema 4D enlarges what it draws (measured at 150 %: lines
/// and its own texts sharp, a picture blurred). So a text's picture is made larger than it is drawn.
static const cinema::Int32 TEXT_OVERSIZE = 2;

/// A text as a picture.
struct CachedText
{
	cinema::BaseBitmap* bitmap = nullptr;	///< nullptr: nothing to draw (an empty text)
	cinema::Int32 width = 0;							///< as drawn; the picture is TEXT_OVERSIZE times as large
	cinema::Int32 height = 0;
};

//----------------------------------------------------------------------------------------
/// The pictures made so far. Main thread.
//----------------------------------------------------------------------------------------
class TextCache
{
	MAXON_DISALLOW_COPY_AND_ASSIGN(TextCache);

public:
	TextCache() { }
	~TextCache() { Flush(); }

	/// The picture of @p text at a font size of @p size pixels; valid until the next call.
	CachedText Get(const maxon::String& text, cinema::Int32 size, TEXTCOLOR color);

	/// Frees every picture.
	void Flush();

	/// How many pictures there are.
	maxon::Int GetCount() const { return _texts.GetCount(); }

private:
	static CachedText Make(const maxon::String& text, cinema::Int32 size, TEXTCOLOR color);

	maxon::HashMap<maxon::Tuple<maxon::String, maxon::Int32>, CachedText> _texts;
};

} // namespace cyclesrender

#endif // CYCLESRENDER_TEXT_CACHE_H__
