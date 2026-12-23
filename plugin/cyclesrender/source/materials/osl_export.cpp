// SPDX-License-Identifier: Apache-2.0
// The script of an OSL Script node (osl_export.h).

#include "c4d.h"
#include "maxon/url.h"

#include "../nodespace/osl_script.h"
#include "material_export.h"
#include "node_graph.h"
#include "osl_export.h"

namespace cyclesrender
{

maxon::Result<void> WriteOslScript(MaterialExporter& exporter, NodeGraph& graph, maxon::Int index, const maxon::GraphNode& node, const maxon::String& materialName)
{
	iferr_scope;
	const OslInterface* const script = GetOslInterfaceOf(node) iferr_return;
	if (!script)
		return maxon::OK;
	const maxon::String name = FormatString("Material \"@\": the node \"@\"", materialName, maxon::String(script->node.label));
	// For the conversions, which name a node they have no counterpart for: the script says more than Blender's node type.
	if (graph.GetNodeLabel(index).IsEmpty())
		graph.SetLabel(index, maxon::String(script->node.label));
	const OslSource source = GetOslSource(node) iferr_return;
	if (source.IsEmpty())
	{
		exporter.Warn(FormatString("@ @.", name, source.fromFile ? "names no file"_s : "holds no script"_s));
		return maxon::OK;
	}
	// Before "Read Script" the node has no sockets, so nothing can be wired to it.
	if (script->shader.IsEmpty())
	{
		exporter.Warn(FormatString("@ has a script whose parameters were never read: press its \"Read Script\" to get its sockets.", name));
		return maxon::OK;
	}
	if (exporter.IsEevee())
	{
		exporter.Warn(FormatString("@ is Cycles only: Eevee has no OSL. What it is wired into takes its own value.", name));
		return maxon::OK;
	}
	maxon::String path;
	if (source.fromFile)
	{
		maxon::String problem;
		path = exporter.ResolveImageUrl(source.file, problem) iferr_return;
		if (problem.IsPopulated())
			exporter.Warn(FormatString("@: @", name, problem));
	}
	graph.SetScript(index, OslScriptJson(source, path, name, script->known));
	return maxon::OK;
}

maxon::Result<maxon::String> OslFileValue(MaterialExporter& exporter, const maxon::Url& url, const maxon::String& materialName, const maxon::Char* parameter)
{
	iferr_scope;
	if (!url.IsPopulated())
		return maxon::String();
	maxon::String problem;
	const maxon::String path = exporter.ResolveImageUrl(url, problem) iferr_return;
	if (problem.IsPopulated())
		exporter.Warn(FormatString("Material \"@\": the parameter \"@\" of an OSL script: @", materialName, maxon::String(parameter), problem));
	return path;
}

} // namespace cyclesrender
