// SPDX-License-Identifier: Apache-2.0
// One material converted to a material of Cycles nodes (convert_material.h). Reading order: GetConvertibleKind (which kinds),
// ConvertOptions::FromDocument (the render settings' engine and bake resolution), ConvertToCyclesMaterial (the render's own
// translation, then the writer).

#include "c4d.h"
#include "c4d_basematerial.h"

#include "../nodespace/cycles_nodes.h"
#include "../scene/environment_export.h"
#include "../scene/octane_ids.h"
#include "../scene/redshift_ids.h"
#include "../scene/scene_writer.h"
#include "../videopost/render_settings_map.h"
#include "convert_material.h"
#include "cycles_node_material.h"
#include "material_export.h"
#include "octane_material.h"
#include "preset_material.h"
#include "redshift_material.h"

namespace cyclesrender
{

static const maxon::Char* const STANDARD_NODESPACE_ID = "net.maxon.nodespace.standard";
static const maxon::Char* const REDSHIFT_NODESPACE_ID = "com.redshift3d.redshift4c4d.class.nodespace";

CONVERTIBLE GetConvertibleKind(const cinema::BaseMaterial* material)
{
	if (!material)
		return CONVERTIBLE::OTHER;
	// Octane's materials are plugins of their own; without Octane their type stays in the document (measured: a material of
	// type 1029501 saved with Octane and opened without it keeps that type, and FindPlugin finds none).
	if (IsOctaneMaterial(material))
		return cinema::FindPlugin(OCTANE_MATERIAL, cinema::PLUGINTYPE::MATERIAL) ? CONVERTIBLE::OCTANE : CONVERTIBLE::OCTANE_NOT_LOADED;
	if (IsPresetMaterial(material))
		return CONVERTIBLE::PRESET;
	const maxon::Bool redshiftLoaded = cinema::FindPlugin(REDSHIFT_RENDERER, cinema::PLUGINTYPE::VIDEOPOST) != nullptr;
	if (material->GetType() == REDSHIFT_SHADER_GRAPH_MATERIAL)
		return redshiftLoaded ? CONVERTIBLE::REDSHIFT : CONVERTIBLE::REDSHIFT_NOT_LOADED;
	if (material->GetType() != Mmaterial)
		return CONVERTIBLE::OTHER;
	// A node material has the type of a Standard material; its graph's node space tells them apart (as the render does,
	// material_export.cpp, IsNodeMaterial). A material of Cycles nodes comes first: it may carry another space as well.
	const cinema::NodeMaterial* const nodes = static_cast<const cinema::NodeMaterial*>(material);
	if (nodes->HasSpace(maxon::Id(CYCLES_NODESPACE_ID)))
		return CONVERTIBLE::IS_CYCLES;
	if (nodes->HasSpace(maxon::Id(REDSHIFT_NODESPACE_ID)))
		return redshiftLoaded ? CONVERTIBLE::REDSHIFT : CONVERTIBLE::REDSHIFT_NOT_LOADED;
	if (nodes->HasSpace(maxon::Id(STANDARD_NODESPACE_ID)))
		return CONVERTIBLE::STANDARD_NODES;
	return CONVERTIBLE::STANDARD;
}

maxon::String DescribeConvertibleKind(CONVERTIBLE kind)
{
	switch (kind)
	{
		case CONVERTIBLE::STANDARD: return "a Standard material"_s;
		case CONVERTIBLE::REDSHIFT: return "a Redshift material"_s;
		case CONVERTIBLE::STANDARD_NODES: return "a Standard node material"_s;
		case CONVERTIBLE::OCTANE: return "an Octane material"_s;
		case CONVERTIBLE::PRESET: return "a Cycles preset material"_s;
		case CONVERTIBLE::IS_CYCLES: return "already a material of Cycles nodes"_s;
		case CONVERTIBLE::REDSHIFT_NOT_LOADED: return "a Redshift material, and Redshift is not loaded"_s;
		case CONVERTIBLE::OCTANE_NOT_LOADED: return "an Octane material, and Octane is not loaded"_s;
		case CONVERTIBLE::OTHER: break;
	}
	return "of a kind that cannot be converted"_s;
}

ConvertOptions ConvertOptions::FromDocument(cinema::BaseDocument* doc)
{
	ConvertOptions options;
	if (!doc)
		return options;
	// The settings a render of the document would take: Cycles Render's of its active render settings, or a new renderer's.
	const ExportSettings settings = GetExportSettings(GetDocumentRenderSettings(doc), 0, 0);
	options.eevee = settings.eevee;
	options.bakeResolution = settings.bakeResolution;
	return options;
}

// The material item a translation gives, as text, with what it asks of the scene: for telling two translations apart.
static maxon::Result<maxon::String> TranslatedText(cinema::BaseDocument* doc, cinema::BaseMaterial* material, const ConvertOptions& options, maxon::Bool eevee)
{
	iferr_scope;
	SceneWriter writer(true);
	MaterialExporter exporter(writer, doc, options.bakeResolution);
	exporter.SetEevee(eevee);
	exporter.SetRedshiftScene(IsSetUpForRedshift(doc));
	maxon::BaseArray<MaterialLayer> layers;
	MaterialLayer layer;
	layer.material = material;
	layers.Append(layer) iferr_return;
	TranslatedMaterial translated;
	exporter.Translate(layers, translated) iferr_return;
	exporter.WriteTranslated(translated, "m"_s);
	maxon::String text = writer.GetItemsJson("material");
	for (const maxon::String& name : translated.reads)
		text += "|"_s + name;
	return text;
}

// A Redshift volume material (something at its Output's Volume): the volume goes into the Material Output's Volume as well, so
// that a volume object that wears the converted material renders as it did (the render reads the volume apart,
// MaterialExporter::GetVolumeMaterialId). False when it is no such material.
static maxon::Result<maxon::Bool> AddRedshiftVolume(MaterialExporter& exporter, cinema::BaseMaterial* material, TranslatedMaterial& translated)
{
	iferr_scope;
	if (!IsRedshiftVolumeMaterial(material))
		return false;
	maxon::Int output = NOTOK;
	for (maxon::Int i = 0; i < translated.graph.GetNodeCount() && output == NOTOK; ++i)
	{
		if (translated.graph.GetNodeType(i) == "ShaderNodeOutputMaterial"_s)
			output = i;
	}
	NodeOutput volume;
	const maxon::Bool built = BuildRedshiftVolume(exporter, translated.graph, material, volume) iferr_return;
	if (!built || output == NOTOK || !volume.IsValid())
		return false;
	translated.graph.Link(volume, output, "Volume") iferr_return;
	return true;
}

maxon::Result<cinema::BaseMaterial*> ConvertToCyclesMaterial(cinema::BaseDocument* doc, cinema::BaseMaterial* material, const ConvertOptions& options,
	ConvertReport& report)
{
	iferr_scope;
	if (!material)
		return nullptr;

	// The render's translation (scene/scene_exporter.cpp sets up its exporter the same way), on the plain UVW mapping: a texture
	// tag's placement is the tag's, not the material's. No Blender version, so that nothing is left out: the
	// converted material is read for whatever Blender renders it, as any material of Cycles nodes.
	SceneWriter writer(true);
	MaterialExporter exporter(writer, doc, options.bakeResolution);
	exporter.SetEevee(options.eevee);
	exporter.SetRedshiftScene(IsSetUpForRedshift(doc));
	maxon::BaseArray<MaterialLayer> layers;
	MaterialLayer layer;
	layer.material = material;
	layers.Append(layer) iferr_return;
	TranslatedMaterial translated;
	exporter.Translate(layers, translated) iferr_return;
	const maxon::Bool volume = AddRedshiftVolume(exporter, material, translated) iferr_return;

	CyclesGraphOptions writing;
	writing.keeper = options.keeper;
	writing.places = options.places;
	writing.names = options.names;
	ConvertReport written;
	cinema::BaseMaterial* converted = WriteCyclesMaterial(exporter, translated, writing, written) iferr_return;
	finally
	{
		cinema::BaseMaterial::Free(converted);
	};

	// The console's lines: the translators' first, word for word as a render writes them, then the writer's.
	report.nodes = written.nodes;
	report.wires = written.wires;
	report.files = written.files;
	report.empty = written.empty;
	report.texels = std::move(written.texels);
	report.kept = std::move(written.kept);
	for (const maxon::String& line : writer.GetWarnings())
	{
		if (!report.lines.Contains(line))
		{
			report.lines.Append(line) iferr_return;
		}
	}
	for (const maxon::String& line : written.lines)
	{
		report.lines.Append(line) iferr_return;
	}
	if (converted && exporter.HasReadShadingLights())
	{
		// The lights a Cel or Lumas shader reads become numbers of the graph.
		report.lines.Append(FormatString("Material \"@\": it reads the document's lights (a Cel or Lumas shader); the converted material holds them as they stood "
			"at conversion, and a light moved, added or changed later changes nothing in it.", material->GetName())) iferr_return;
	}
	if (volume)
	{
		report.lines.Append(FormatString("Material \"@\": its volume (the Standard Volume at its Output's Volume) is in the Material Output's Volume: a volume object "
			"that wears the converted material renders as before; on a mesh Cycles Render now fills the mesh with it, as Blender does.", material->GetName())) iferr_return;
	}

	// The engine: converted for the engine of the render settings; said when the other engine translates otherwise
	// (the Cel and Lumas shaders, Octane's Dirt and Curvature and a few more differ by engine).
	if (converted && options.compareEngines)
	{
		// Only for the line below: when one of the two fails, the conversion that is made stands, and they are not compared.
		maxon::Result<maxon::String> chosen = TranslatedText(doc, material, options, options.eevee);
		maxon::Result<maxon::String> other = TranslatedText(doc, material, options, !options.eevee);
		const maxon::String engine = options.eevee ? "Eevee"_s : "Cycles"_s;
		const maxon::String otherEngine = options.eevee ? "Cycles"_s : "Eevee"_s;
		if (chosen == maxon::FAILED || other == maxon::FAILED)
		{
			report.lines.Append(FormatString("Material \"@\": converted for @, the engine of the Render Settings; whether its translation for @ differs could not be checked.",
				material->GetName(), engine, otherEngine)) iferr_return;
		}
		else if (chosen.GetValue() != other.GetValue())
		{
			report.lines.Append(FormatString("Material \"@\": converted for @, the engine of the Render Settings; its translation for @ differs, so rendered with @ the "
				"converted material does not look as the original does there.", material->GetName(), engine, otherEngine, otherEngine)) iferr_return;
		}
	}

	cinema::BaseMaterial* const made = converted;
	converted = nullptr;
	return made;
}

} // namespace cyclesrender
