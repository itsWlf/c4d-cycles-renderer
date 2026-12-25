// SPDX-License-Identifier: Apache-2.0
// Trace sets (0.5.0): chosen objects are not seen in the reflections and refractions of chosen others, throw no light and no
// shadow on them. Three tags say so: the Trace Sets tab of the Cycles Object tag and the Exclusion list of Redshift's Object tag,
// both on the object that does not see, and the Exclusion list of Cinema 4D's Compositing tag, on the object that is not seen.
// All three become one `trace_sets` item (protocol/protocol.md, "Trace sets"), which a scene without any does not have.
// The tags are read here; which leaves they count for is the exporter's walk's to say, which hands them down.

#ifndef CYCLESRENDER_TRACE_SETS_H__
#define CYCLESRENDER_TRACE_SETS_H__

#include "c4d.h"

#include "scene_writer.h"

namespace cyclesrender
{

/// The tags whose trace sets count for an object: its own, or the nearest above it.
struct TraceTags
{
	const cinema::BaseTag* asking = nullptr;   ///< a Cycles Object or Redshift Object tag: what the object does not see
	const cinema::BaseTag* seen = nullptr;     ///< a Compositing tag with objects in its list: who does not see the object
};

/// What an item can do in a trace set.
enum class TRACEITEM
{
	SURFACE,     ///< a mesh, copies of one, particles: everything
	HAIR,        ///< hair and trails: can be hidden, but a ray that starts on it is not recognised (measured)
	OTHER        ///< volumes, fog, proxies, splats: only the shadows of lamps
} MAXON_ENUM_LIST(TRACEITEM);

/// One leaf of the walk, as far as trace sets go.
struct TraceLeaf
{
	const cinema::BaseObject* owner = nullptr;   ///< the object of the document it belongs to, which a list names
	maxon::String itemId;                        ///< the item that shows it; empty: none
	TraceTags tags;
	TRACEITEM kind = TRACEITEM::SURFACE;
	maxon::Bool light = false;                   ///< a lamp: only its name is used
};

//----------------------------------------------------------------------------------------
/// What the tags of @p op hand to it and everything below it, until another tag of the kind with a trace set. On one object the
/// Cycles Object tag's tab wins over the lists of the other two tags.
/// @p note: add to @p notes which list is not used for that reason.
//----------------------------------------------------------------------------------------
maxon::Result<void> InheritTraceTags(const cinema::BaseObject* op, const cinema::BaseDocument* doc, maxon::Bool note, TraceTags& tags,
	maxon::BaseArray<maxon::String>& notes);

/// What the trace sets of @p tags say, as one number; 0 without any. By content: every clone of a generator has tags of its own.
/// Copies are one instancer only where this is equal.
maxon::UInt64 TraceKey(const cinema::BaseDocument* doc, const TraceTags& tags);

//----------------------------------------------------------------------------------------
/// Writes the `trace_sets` item, when a tag's list names something that renders, and what of the lists cannot be translated to
/// the console. @p eevee: Eevee renders the frame, which can only keep shadows of lamps away.
/// @return true when the item was written.
//----------------------------------------------------------------------------------------
maxon::Result<maxon::Bool> WriteTraceSets(SceneWriter& writer, const cinema::BaseDocument* doc, const maxon::BaseArray<TraceLeaf>& leaves, maxon::Bool eevee);

} // namespace cyclesrender

#endif // CYCLESRENDER_TRACE_SETS_H__
