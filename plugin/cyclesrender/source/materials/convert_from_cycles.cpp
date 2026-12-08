// SPDX-License-Identifier: Apache-2.0
// A material of Cycles nodes converted to another renderer's material (convert_from_cycles.h). Reading order: the targets,
// the refusals, then ConvertFromCyclesMaterial (the render's translation, the view, what every target leaves out alike, the
// writer).

#include "c4d.h"
#include "c4d_basematerial.h"
#include "maxon/derived_nodeattributes.h"
#include "maxon/graph.h"
#include "maxon/graph_basics.h"
#include "maxon/nodesgraph.h"

#include "../nodespace/cycles_nodes.h"
#include "../scene/octane_ids.h"
#include "../scene/redshift_ids.h"
#include "../scene/scene_writer.h"
#include "../sdk_compat.h"
#include "convert_from_cycles.h"
#include "cycles_node_material.h"
#include "material_export.h"
#include "octane_writer.h"
#include "redshift_writer.h"
#include "standard_node_writer.h"

namespace cyclesrender
{

maxon::Bool IsConvertTargetAvailable(CONVERT_TARGET target)
{
	switch (target)
	{
		case CONVERT_TARGET::REDSHIFT:
			return cinema::FindPlugin(REDSHIFT_RENDERER, cinema::PLUGINTYPE::VIDEOPOST) != nullptr;
		case CONVERT_TARGET::OCTANE:
			// Octane's material plugin found (a material of Octane's saved without it keeps its type, but no plugin is found).
			return cinema::FindPlugin(OCTANE_MATERIAL, cinema::PLUGINTYPE::MATERIAL) != nullptr;
		case CONVERT_TARGET::STANDARD_NODES:
			return true;   // Cinema 4D's own node space: there in every version supported, with no plugin
	}
	return false;
}

maxon::String GetConvertTargetName(CONVERT_TARGET target)
{
	switch (target)
	{
		case CONVERT_TARGET::REDSHIFT: return "Redshift"_s;
		case CONVERT_TARGET::OCTANE: return "Octane"_s;
		case CONVERT_TARGET::STANDARD_NODES: return "Standard Node"_s;
	}
	return maxon::String();
}

maxon::String WithArticle(const maxon::String& word)
{
	const maxon::Bool vowel = word.StartsWith("A"_s) || word.StartsWith("E"_s) || word.StartsWith("I"_s) || word.StartsWith("O"_s) || word.StartsWith("U"_s);
	return (vowel ? "an "_s : "a "_s) + word;
}

CONVERT_FROM_REFUSAL GetConvertFromRefusal(const cinema::BaseMaterial* material)
{
	if (!IsCyclesNodeMaterial(material))
		return CONVERT_FROM_REFUSAL::NOT_CYCLES;
	if (IsCyclesWorldMaterial(material))
		return CONVERT_FROM_REFUSAL::WORLD;
	return CONVERT_FROM_REFUSAL::NONE;
}

maxon::Result<void> ConvertNotes::Say(const maxon::String& text)
{
	iferr_scope;
	const maxon::String line = FormatString("Material \"@\": @", _material, text);
	if (!_report.lines.Contains(line))
	{
		_report.lines.Append(line) iferr_return;
	}
	return maxon::OK;
}

// True when the Cycles graph of @p material holds a node of @p asset: the reader puts a Transparent BSDF on the surface of a
// material with nothing wired into its Material Output (as Blender shows it), which a conversion must not take for the user's.
static maxon::Result<maxon::Bool> HasCyclesNode(const cinema::BaseMaterial* material, const maxon::Id& asset)
{
	iferr_scope;
	const cinema::NodeMaterial* const nodes = static_cast<const cinema::NodeMaterial*>(material);
	const maxon::nodes::NodesGraphModelRef model = nodes->GetGraph(maxon::Id(CYCLES_NODESPACE_ID)) iferr_return;
	if (!model)
		return false;
	maxon::Bool found = false;
	model.GetViewRoot().GetInnerNodes(maxon::NODE_KIND::NODE, false, [&found, &asset](const maxon::GraphNode& node) -> maxon::Result<maxon::Bool>
		{
			iferr_scope;
			const maxon::IdAndVersion id = OptOrDefault(node.GetValue<decltype(maxon::nodes::AssetId)>()) iferr_return;
			found = id.Get<0>() == asset;
			return !found;
		}) iferr_return;
	return found;
}

// The material's own settings that differ from Blender's defaults (backface culling, a blended render method, ...): no target
// has them; named in one line.
static maxon::Result<void> NameSettings(const CyclesGraphView& view, const maxon::String& target, ConvertNotes& notes)
{
	iferr_scope;
	const CyclesNode* const output = view.output != NOTOK ? view.GetDefinition(view.output) : nullptr;
	if (!output)
		return maxon::OK;
	const CyclesMaterialSettings& settings = view.GetSettings();
	maxon::String differing;
	for (maxon::Int i = 0; i < settings.names.GetCount(); ++i)
	{
		const maxon::String name = "material:"_s + maxon::String(settings.names[i]);
		for (maxon::Int p = 0; p < output->propertyCount; ++p)
		{
			const CyclesProperty& property = output->properties[p];
			if (name != maxon::String(property.identifier))
				continue;
			maxon::String standard;
			if (property.kind == 'e' || property.kind == 't')
				standard = "\""_s + maxon::String(property.text) + "\""_s;
			else if (property.kind == 'b')
				standard = property.number != 0.0 ? "true"_s : "false"_s;
			JsonTree value;
			value.Parse(settings.values[i]) iferr_return;
			maxon::Bool same = settings.values[i] == standard;
			if (property.kind == 'f' || property.kind == 'i')
				same = maxon::Abs(value.Number(0) - property.number) < 1e-6;
			if (!same)
				differing += (differing.IsPopulated() ? ", "_s : maxon::String()) + maxon::String(property.label);
		}
	}
	if (differing.IsPopulated())
	{
		notes.Say(FormatString("its settings @ have no counterpart in @ material; they are left out.", differing, WithArticle(target))) iferr_return;
	}
	return maxon::OK;
}

maxon::Result<void> ConvertFromCyclesMaterial(cinema::BaseDocument* doc, cinema::BaseMaterial* material, CONVERT_TARGET target,
	const ConvertFromCyclesOptions& options, maxon::BaseArray<cinema::BaseMaterial*>& made, ConvertReport& report)
{
	iferr_scope;
	if (!material)
		return maxon::OK;
	ConvertNotes notes(material->GetName(), report);
	const maxon::String targetName = GetConvertTargetName(target);
	const CONVERT_FROM_REFUSAL refusal = GetConvertFromRefusal(material);
	if (refusal != CONVERT_FROM_REFUSAL::NONE)
	{
		report.empty = true;
		notes.Say(refusal == CONVERT_FROM_REFUSAL::WORLD ? "it is a world material; it is not converted."_s
			: "it is not a material of Cycles nodes; it is not converted."_s) iferr_return;
		return maxon::OK;
	}
	if (!IsConvertTargetAvailable(target))
	{
		report.empty = true;
		notes.Say(FormatString("@ is not loaded, so no @ material can be made.", targetName, targetName)) iferr_return;
		return maxon::OK;
	}

	// The render's translation, on the plain UVW mapping, for the engine of the options; no Blender version, so that nothing is
	// left out. Its lines are the render's own, and come first.
	SceneWriter writer(true);
	MaterialExporter exporter(writer, doc);
	exporter.SetEevee(options.eevee);
	maxon::BaseArray<MaterialLayer> layers;
	MaterialLayer layer;
	layer.material = material;
	layers.Append(layer) iferr_return;
	TranslatedMaterial translated;
	exporter.Translate(layers, translated) iferr_return;
	for (const maxon::String& line : writer.GetWarnings())
	{
		if (!report.lines.Contains(line))
		{
			report.lines.Append(line) iferr_return;
		}
	}
	CyclesGraphView view;
	view.Init(exporter, translated) iferr_return;

	// Refused when nothing reaches the surface: nothing wired (the reader's stand-in Transparent BSDF), or only a volume.
	maxon::Bool empty = !view.surface.IsValid();
	if (!empty && view.Is(view.surface.node, "ShaderNodeBsdfTransparent") && view.GetLabel(view.surface.node).IsEmpty())
	{
		const maxon::Bool ownTransparent = HasCyclesNode(material, maxon::Id("com.wolfnimations.cyclesrender.node.bsdftransparent")) iferr_return;
		empty = !ownTransparent;
	}
	if (empty)
	{
		report.empty = true;
		notes.Say(FormatString("nothing that can be converted to @ material is wired into the Material Output's Surface; no material was made.", WithArticle(targetName))) iferr_return;
		return maxon::OK;
	}
	// What no target holds in this version (the design's D6 and G7).
	if (view.volume.IsValid())
	{
		notes.Say(FormatString("the Volume input of the Material Output is not converted to @; the material has no volume.", targetName)) iferr_return;
	}
	NameSettings(view, targetName, notes) iferr_return;

	switch (target)
	{
		case CONVERT_TARGET::REDSHIFT:
			return WriteRedshiftMaterial(exporter, view, options, made, report);
		case CONVERT_TARGET::OCTANE:
			return WriteOctaneMaterial(exporter, view, options, made, report);
		case CONVERT_TARGET::STANDARD_NODES:
			return WriteStandardNodeMaterial(exporter, view, options, made, report);
	}
	return maxon::OK;
}

} // namespace cyclesrender
