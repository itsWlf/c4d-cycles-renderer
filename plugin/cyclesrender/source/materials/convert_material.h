// SPDX-License-Identifier: Apache-2.0
// One material converted to a material of Cycles nodes (0.4.0): which kinds can be, and the conversion itself. A
// conversion is the render's own translation (MaterialExporter::Translate, the same translators a render uses) written as a
// new material by materials/cycles_graph_writer.h, so the converted material renders in Cycles Render as its original does.
// The command that converts the selected materials (materials/convert_command.h) is built on this.

#ifndef CYCLESRENDER_CONVERT_MATERIAL_H__
#define CYCLESRENDER_CONVERT_MATERIAL_H__

#include "c4d.h"

#include "cycles_graph_writer.h"

namespace cyclesrender
{

/// What a material is, for a conversion to a material of Cycles nodes.
enum class CONVERTIBLE
{
	STANDARD,                 ///< Cinema 4D's Standard (classic) material: its channels (ClassicMaterialGraph)
	REDSHIFT,                 ///< a Redshift node material, or the legacy "RS Shader Graph" material (redshift_material.h, redshift_legacy.h)
	STANDARD_NODES,           ///< a node material of Cinema 4D's Standard/Physical node space: its exchange description (exchange_material.h)
	OCTANE,                   ///< one of OctaneRender's material plugins (octane_material.h)
	PRESET,                   ///< a Cycles Preset Material (preset_material.h)
	IS_CYCLES,                ///< a material of Cycles nodes already: passed over
	REDSHIFT_NOT_LOADED,      ///< a Redshift material while Redshift is not loaded: passed over
	OCTANE_NOT_LOADED,        ///< an Octane material while Octane is not loaded: passed over
	OTHER                     ///< any other kind (another plugin's): passed over
} MAXON_ENUM_LIST(CONVERTIBLE);

//----------------------------------------------------------------------------------------
/// The kind of @p material for a conversion. A material of a plugin that is not loaded keeps its plugin's type in the
/// document (measured for Octane, docs/reference/c4d-sdk.md, "Converting materials"), which is how REDSHIFT_NOT_LOADED and
/// OCTANE_NOT_LOADED are told.
//----------------------------------------------------------------------------------------
CONVERTIBLE GetConvertibleKind(const cinema::BaseMaterial* material);

/// The kind in words for the console and the status line ("a Standard material", "a Redshift material", ...).
maxon::String DescribeConvertibleKind(CONVERTIBLE kind);

/// True for the kinds a conversion takes (STANDARD, REDSHIFT, STANDARD_NODES, OCTANE, PRESET).
inline maxon::Bool CanConvert(CONVERTIBLE kind)
{
	return kind == CONVERTIBLE::STANDARD || kind == CONVERTIBLE::REDSHIFT || kind == CONVERTIBLE::STANDARD_NODES || kind == CONVERTIBLE::OCTANE ||
		kind == CONVERTIBLE::PRESET;
}

/// How ConvertToCyclesMaterial() converts.
struct ConvertOptions
{
	TextureKeeper* keeper = nullptr;        ///< where files of the session go to last (cycles_graph_writer.h); nullptr: they are named
	maxon::Int32 bakeResolution = 1024;     ///< the side of a picture a shader is baked into (the Render Settings')
	maxon::Bool eevee = false;              ///< translated for Eevee; false: for Cycles
	maxon::Bool compareEngines = true;      ///< translate for the other engine too and say when it would differ
	maxon::Bool places = true;              ///< CyclesGraphOptions::places
	maxon::Bool names = true;               ///< CyclesGraphOptions::names

	/// The options of @p doc's active render settings: the engine and the bake resolution of Cycles Render's settings (or the
	/// defaults a new Cycles Render would have, videopost/render_settings_map.h, GetDocumentRenderSettings).
	static ConvertOptions FromDocument(cinema::BaseDocument* doc);
};

//----------------------------------------------------------------------------------------
/// A new material of Cycles nodes that renders in Cycles Render as @p material does there: @p material translated as a render
/// translates it (MaterialExporter::Translate on the plain UVW mapping, for the engine of @p options, the Blender version left
/// open so that nothing is left out), and the translation written (WriteCyclesMaterial). Named after @p material; the caller
/// renames and inserts it. @p report gets the writer's lines and, before them, every line the translators wrote, in the
/// render's own words; with ConvertOptions::compareEngines a line when the other engine's translation would differ.
///
/// Main thread: shaders may be baked (as in a render's export) and files read.
/// @return  The material, owned by the caller; nullptr when it would be empty (ConvertReport::empty).
//----------------------------------------------------------------------------------------
maxon::Result<cinema::BaseMaterial*> ConvertToCyclesMaterial(cinema::BaseDocument* doc, cinema::BaseMaterial* material, const ConvertOptions& options,
	ConvertReport& report);

} // namespace cyclesrender

#endif // CYCLESRENDER_CONVERT_MATERIAL_H__
