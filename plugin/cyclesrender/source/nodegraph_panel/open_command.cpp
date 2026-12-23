// SPDX-License-Identifier: Apache-2.0
// The button "Open Node Graph" on a Cycles material: a command of the maxon command system, which the descriptions of the Material
// Output and the World Output name (tools/make_nodes.py, PANEL_COMMAND). Cinema 4D shows the output's description as the page of the
// material itself, which is why the button is there: no public way to add to the description of Cinema 4D's own material type was found. As the
// buttons of the image nodes (nodespace/path_commands.h) it needs no plugin id.

#include "c4d.h"
#include "c4d_basematerial.h"
#include "maxon/commandbase.h"
#include "maxon/datadescription_nodes.h"
#include "maxon/nodesgraph.h"

#include "material_graph.h"
#include "node_graph_dialog.h"

namespace cyclesrender
{

// The panel shows the active material: the one the button belongs to becomes it.
static void OpenOnMaterial(const maxon::nodes::NodesGraphModelRef& graph)
{
	cinema::BaseMaterial* const material = graph ? cinema::NodeMaterial::GetMaterial(graph) : nullptr;
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	if (doc && HasCyclesGraph(material) && material->GetDocument() == doc && doc->GetActiveMaterial() != material)
	{
		doc->SetActiveMaterial(material);
		cinema::EventAdd();
	}
	OpenNodeGraphDialog();
}

class OpenNodeGraphPanelCommand : public maxon::Component<OpenNodeGraphPanelCommand, maxon::CommandClassInterface>
{
	MAXON_COMPONENT();

public:
	MAXON_METHOD maxon::Result<maxon::COMMANDSTATE> GetState(maxon::CommandDataRef& data) const { return maxon::COMMANDSTATE::ENABLED; }

	MAXON_METHOD maxon::Result<maxon::COMMANDRESULT> Execute(maxon::CommandDataRef& data) const
	{
		const maxon::GraphModelRef graph = data.Get(maxon::ARGUMENTS::NODECORE::GRAPHMODEL, maxon::GraphModelRef());
		OpenOnMaterial(maxon::Cast<maxon::nodes::NodesGraphModelRef>(graph));
		return maxon::COMMANDRESULT::OK;
	}
};

MAXON_COMPONENT_OBJECT_REGISTER(OpenNodeGraphPanelCommand, maxon::CommandClasses, CYCLES_COMMAND_OPEN_PANEL);

maxon::Result<maxon::Bool> PressOpenButton(const maxon::nodes::NodesGraphModelRef& graph)
{
	iferr_scope;
	maxon::CommandDataRef data = maxon::CommandDataClasses::BASE().Create() iferr_return;
	data.Set(maxon::ARGUMENTS::NODECORE::GRAPHMODEL, maxon::GraphModelRef(graph)) iferr_return;
	const maxon::COMMANDRESULT result = data.Invoke(maxon::Id(CYCLES_COMMAND_OPEN_PANEL), false) iferr_return;
	return result == maxon::COMMANDRESULT::OK;
}

} // namespace cyclesrender
