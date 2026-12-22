// SPDX-License-Identifier: Apache-2.0
// A material of Cycles nodes converted to another renderer's material (0.4.0). The
// material is translated as a render translates it (MaterialExporter::Translate: the graph the bridge would be sent), read
// once into a CyclesGraphView (cycles_graph_view.h), and handed to the writer of the target: Redshift's (redshift_writer.h),
// Octane's (octane_writer.h), the Standard node space's (standard_node_writer.h; a look-alike). The writers make new materials that are not in
// any document; the command (convert_command.h) names and inserts them. What a writer leaves out it names in the render's
// wording (ConvertReport::lines); a material whose surface would be empty is refused with the reason.

#ifndef CYCLESRENDER_CONVERT_FROM_CYCLES_H__
#define CYCLESRENDER_CONVERT_FROM_CYCLES_H__

#include "c4d.h"

#include "cycles_graph_view.h"
#include "cycles_graph_writer.h"

namespace cyclesrender
{

/// The renderers a material of Cycles nodes can be converted to.
enum class CONVERT_TARGET
{
	REDSHIFT,         ///< a Redshift node material (redshift_writer.h)
	OCTANE,           ///< Octane materials (octane_writer.h): OpenPBR, Mix and Null
	STANDARD_NODES    ///< a node material of Cinema 4D's Standard node space (standard_node_writer.h): a look-alike of layers
} MAXON_ENUM_LIST(CONVERT_TARGET);

/// True when the target's renderer is loaded, so that its materials can be made (Redshift: its renderer is registered, as
/// GetConvertibleKind tells a Redshift material whose plugin is missing; Octane: its material plugin is found; the Standard node space:
/// always, it is Cinema 4D's own).
maxon::Bool IsConvertTargetAvailable(CONVERT_TARGET target);

/// The target in words: "Redshift", "Octane", "Standard Node" (for "<name> (Redshift)" and the status line).
maxon::String GetConvertTargetName(CONVERT_TARGET target);
/// A renderer's word with its article: "a Redshift", "an Octane" (for "a Redshift material", "an Octane material").
maxon::String WithArticle(const maxon::String& word);

/// How ConvertFromCyclesMaterial() converts.
struct ConvertFromCyclesOptions
{
	TextureKeeper* keeper = nullptr;   ///< for pictures of this session the material names (a conversion to Cycles without a keeper); nullptr: named as they are, and said
	maxon::Bool eevee = false;         ///< read for Eevee (the Material Output whose Target is Eevee counts); false: for Cycles
	maxon::Bool places = true;         ///< place the nodes in columns (nodespace/node_place.h); false: the Node Editor arranges them
	maxon::Bool names = true;          ///< name the nodes after the Cycles nodes' names, where they have one
};

/// Why a material is not converted from Cycles nodes, for the command's counts; NONE when it can be.
enum class CONVERT_FROM_REFUSAL
{
	NONE,
	NOT_CYCLES,       ///< not a material of Cycles nodes
	WORLD             ///< a world material (a World Output): no surface to convert
} MAXON_ENUM_LIST(CONVERT_FROM_REFUSAL);
CONVERT_FROM_REFUSAL GetConvertFromRefusal(const cinema::BaseMaterial* material);

//----------------------------------------------------------------------------------------
/// New materials of @p target that look as @p material does in Cycles Render, as far as the target can hold it: the main one
/// first, then any part it needs of its own (an Octane Mix's materials). Not inserted; the caller owns them and names them.
/// @p report gets the nodes and wires made, and in its lines what the translation said (the render's own lines) and every
/// node, input and setting the writer left out or wrote as a look-alike, each worded as a render's (Material "Gold": ...).
/// Nothing is made (and ConvertReport::empty is set, with the reason in the lines) when nothing the target can hold would
/// reach the material's surface.
///
/// Main thread (files may be read; an Asset Browser file is copied out, as a render does).
//----------------------------------------------------------------------------------------
maxon::Result<void> ConvertFromCyclesMaterial(cinema::BaseDocument* doc, cinema::BaseMaterial* material, CONVERT_TARGET target,
	const ConvertFromCyclesOptions& options, maxon::BaseArray<cinema::BaseMaterial*>& made, ConvertReport& report);

//----------------------------------------------------------------------------------------
/// The lines of one conversion from Cycles nodes, for the writers: each said once, in the render's wording.
//----------------------------------------------------------------------------------------
class ConvertNotes
{
public:
	ConvertNotes(const maxon::String& material, ConvertReport& report) : _material(material), _report(report) { }
	/// Adds 'Material "<name>": <text>' unless it is there already.
	maxon::Result<void> Say(const maxon::String& text);
	ConvertReport& GetReport() { return _report; }

private:
	maxon::String _material;
	ConvertReport& _report;
};

/// True when Blender leaves the surface where it is and shows a displacement as a bump alone: the material's setting
/// "Displacement" at "Bump Only", Blender's default.
maxon::Bool IsBumpOnlyDisplacement(const CyclesGraphView& view);

/// For a writer that made a displacement of the target's: says so when Blender only bumps by it (IsBumpOnlyDisplacement), as the
/// converted material then moves the surface where the original does not. @p target in words, for "a Redshift material".
maxon::Result<void> SayDisplacementMethod(const CyclesGraphView& view, const maxon::String& target, ConvertNotes& notes);

} // namespace cyclesrender

#endif // CYCLESRENDER_CONVERT_FROM_CYCLES_H__
