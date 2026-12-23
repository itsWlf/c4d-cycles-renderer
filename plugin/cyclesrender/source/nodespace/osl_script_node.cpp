// SPDX-License-Identifier: Apache-2.0
// The OSL Script node in Cinema 4D: how it gets its sockets, how they look, and the button "Read Script" (osl_script.h).
//
// The hidden port that holds the interface is a template parameter (maxon::nodes::TemplateParameter): whenever its value
// changes Cinema 4D makes the node anew with the text as argument, and the sockets come from it. Maxon's own example for
// nodes whose ports are not known in advance does the same (SDK, example.nodes, dynamic_node_impl.cpp). What the node always has
// is described by a database (tools/make_osl_node.py), a script's sockets by attributes of the ports.

#include "c4d.h"
#include "maxon/commandbase.h"
#include "maxon/datadescription_nodes.h"
#include "maxon/datadescription_string.h"
#include "maxon/datadescription_ui.h"
#include "maxon/datadescriptiondefinitiondatabase.h"
#include "maxon/derived_nodeattributes.h"
#include "maxon/lazylanguagestringdatadescription.h"
#include "maxon/nodeslib.h"
#include "maxon/nodetemplate.h"
#include "maxon/stringresource.h"

#include "../sdk_compat.h"
#include "node_ports.h"
#include "osl_script.h"
#include "path_commands.h"

namespace cyclesrender
{

// The widest range a number is shown as a slider over.
static const maxon::Float64 SLIDER_SPAN = 100.0;

// How the field of a script's parameter looks, as attributes of its port: tools/make_nodes.py gives Blender's sockets the same
// in the description database.
static maxon::Result<void> DescribeInput(const maxon::nodes::MutablePort& port, const CyclesSocket& socket, const OslInputHints& hints)
{
	iferr_scope;
	maxon::DataDictionary data;
	maxon::DataDictionary ui;
	maxon::DataDictionary names;
	names.Set(maxon::DESCRIPTION::STRING::BASE::TRANSLATEDSTRING, maxon::String(socket.label)) iferr_return;

	const maxon::Bool whole = socket.kind == 'i';
	const maxon::Char* gui = "net.maxon.ui.string";
	if (hints.options.IsPopulated() && whole)
	{
		// A menu of the numbers the script names.
		gui = "net.maxon.ui.enum";
		maxon::BaseArray<maxon::Tuple<maxon::Id, maxon::Data>> options;
		maxon::DataDictionary children;
		for (const OslInputHints::Option& option : hints.options)
		{
			maxon::Id id;
			id.Init(FormatString("v@", option.value)) iferr_return;
			options.Append(maxon::ToTuple(id, maxon::Data(option.value))) iferr_return;
			// (The key is a CString, as in the description Cinema 4D makes of a database's menu; under an Id no label shows.)
			maxon::Id child;
			child.Init(FormatString("enum#v@", option.value)) iferr_return;
			children.Set(child.ToCString(), maxon::Tuple<maxon::String, maxon::String>(option.name, option.name)) iferr_return;
		}
		data.Set(maxon::DESCRIPTION::DATA::BASE::ENUM, std::move(options)) iferr_return;
		names.Set(maxon::DESCRIPTION::STRING::BASE::TRANSLATEDCHILDREN, std::move(children)) iferr_return;
	}
	else if (socket.kind == 'f' || whole)
	{
		gui = "net.maxon.ui.number";
		const maxon::Float64 span = hints.maximum - hints.minimum;
		const maxon::Bool slider = hints.hasRange && span <= SLIDER_SPAN;
		if (whole)
		{
			ui.Set(maxon::DESCRIPTION::UI::BASE::ADDMINMAX::STEPVALUE, maxon::Data(maxon::Int(1))) iferr_return;
		}
		else
		{
			data.Set(maxon::DESCRIPTION::DATA::BASE::DATATYPE, maxon::GetDataType<maxon::AFloat>().GetId()) iferr_return;
			ui.Set(maxon::DESCRIPTION::UI::BASE::ADDMINMAX::STEPVALUE, maxon::Data(maxon::Float(slider && span <= 2.0 ? 0.01 : 0.1))) iferr_return;
		}
		if (slider)
		{
			ui.Set(maxon::DESCRIPTION::UI::NET::MAXON::UI::NUMBER::SLIDER, true) iferr_return;
			ui.Set(maxon::DESCRIPTION::UI::BASE::ADDMINMAX::LIMITVALUE, true) iferr_return;
			ui.Set(maxon::DESCRIPTION::UI::BASE::ADDMINMAX::MINVALUE, whole ? maxon::Data(maxon::Int(hints.minimum)) : maxon::Data(maxon::Float(hints.minimum))) iferr_return;
			ui.Set(maxon::DESCRIPTION::UI::BASE::ADDMINMAX::MAXVALUE, whole ? maxon::Data(maxon::Int(hints.maximum)) : maxon::Data(maxon::Float(hints.maximum))) iferr_return;
		}
	}
	else if (socket.kind != 't')
	{
		gui = socket.kind == 'v' ? "net.maxon.ui.vector" : socket.kind == 'b' ? "net.maxon.ui.bool" : socket.kind == 'p' ? "net.maxon.ui.url" : "net.maxon.ui.color";
	}
	maxon::Id guiId;
	guiId.Init(maxon::String(gui)) iferr_return;
	ui.Set(maxon::DESCRIPTION::UI::BASE::GUITYPEID, guiId) iferr_return;
	// A value that does nothing is not offered: the script works it out itself, or it is a shader. The socket is on the node.
	if (hints.computed || socket.kind == 's')
	{
		ui.Set(maxon::DESCRIPTION::UI::BASE::SHOW, maxon::CString("false")) iferr_return;
	}

	if (data.IsPopulated())
	{
		port.SetValue(maxon::nodes::PortDescriptionData, std::move(data)) iferr_return;
	}
	port.SetValue(maxon::nodes::PortDescriptionUi, std::move(ui)) iferr_return;
	maxon::LazyLanguageDictionary languages;
	languages.Set(maxon::LANGUAGE_ENGLISH_ID, names) iferr_return;
	port.SetValue(maxon::nodes::PortDescriptionStringLazy, std::move(languages)) iferr_return;
	return maxon::OK;
}

//----------------------------------------------------------------------------------------
// The node. Its sockets are made when it is put into a graph, and again whenever its interface changes.
//----------------------------------------------------------------------------------------
class OslScriptTemplate : public maxon::Component<OslScriptTemplate, maxon::nodes::NodeTemplateInterface>
{
	MAXON_COMPONENT(NORMAL, maxon::nodes::NodeTemplateBaseClass);

public:
	MAXON_METHOD maxon::Result<maxon::Bool> SupportsImpl(const maxon::nodes::NodeSystemClass& cls) const
	{
		return IsCyclesNodeSystem(cls);
	}

	MAXON_METHOD maxon::Result<maxon::nodes::NodeSystem> InstantiateImpl(const maxon::nodes::InstantiationTrace& parent, const maxon::nodes::TemplateArguments& args) const
	{
		iferr_scope;
		maxon::nodes::MutableRoot root = parent.CreateNodeSystem() iferr_return;

		// The interface first: the argument is asked for by its port.
		maxon::Id interfaceId;
		interfaceId.Init(maxon::String(OSL_PORT_INTERFACE)) iferr_return;
		maxon::nodes::MutablePort interfacePort = root.GetInputs().AddPort(interfaceId) iferr_return;
		interfacePort.SetType<maxon::String>() iferr_return;
		interfacePort.SetValue(maxon::nodes::TemplateParameter, true) iferr_return;
		interfacePort.SetValue(maxon::nodes::ConstantParameter, true) iferr_return;
		const maxon::String text = OptOrDefault(args.GetValueArgument<maxon::String>(interfacePort));
		const OslInterface* const script = OslInterface::Get(text) iferr_return;
		const CyclesNode& node = script->node;

		root.SetValue(maxon::NODE::BASE::NAME, maxon::String(node.label)) iferr_return;
		root.SetValue(maxon::NODE::BASE::COLOR, GetCyclesTagColor(node.tag)) iferr_return;
		root.SetValue(maxon::NODE::BASE::DISPLAYPREVIEW, false) iferr_return;

		maxon::Int order = 0;
		AddCyclesSettings(root, node, order) iferr_return;
		interfacePort.SetValue(maxon::nodes::ReqOrderIndex, ++order) iferr_return;
		maxon::BaseArray<maxon::nodes::MutablePort> outputs;
		AddCyclesOutputs(root, node, outputs) iferr_return;
		// In the script's order (the database says it of the table's nodes).
		for (const maxon::nodes::MutablePort& output : outputs)
		{
			output.SetValue(maxon::nodes::ReqOrderIndex, ++order) iferr_return;
		}
		maxon::BaseArray<maxon::nodes::MutablePort> inputs;
		AddCyclesInputs(root, node, outputs, order, &inputs) iferr_return;
		for (maxon::Int i = 0; i < inputs.GetCount(); ++i)
		{
			DescribeInput(inputs[i], node.inputs[i], script->hints[i]) iferr_return;
		}

		root.SetTemplate(self, args) iferr_return;
		return root.EndModification();
	}
};

MAXON_COMPONENT_CLASS_REGISTER(OslScriptTemplate, "com.wolfnimations.cyclesrender.class.oslscripttemplate");

//----------------------------------------------------------------------------------------
// The button "Read Script".
//----------------------------------------------------------------------------------------
class ReadOslScriptCommand : public maxon::Component<ReadOslScriptCommand, maxon::CommandClassInterface>
{
	MAXON_COMPONENT();

public:
	// Always to be pressed: what cannot be read is said when it is.
	MAXON_METHOD maxon::Result<maxon::COMMANDSTATE> GetState(maxon::CommandDataRef& data) const { return maxon::COMMANDSTATE::ENABLED; }

	MAXON_METHOD maxon::Result<maxon::COMMANDRESULT> Execute(maxon::CommandDataRef& data) const
	{
		iferr_scope;
		const maxon::GraphModelRef graph = data.Get(maxon::ARGUMENTS::NODECORE::GRAPHMODEL, maxon::GraphModelRef());
		maxon::BaseArray<maxon::GraphNode> nodes;
		GetCommandNodes(data, nodes) iferr_return;
		maxon::COMMANDRESULT result = maxon::COMMANDRESULT::SKIP;
		for (const maxon::GraphNode& node : nodes)
		{
			const OslInterface* const script = GetOslInterfaceOf(node) iferr_return;
			if (!script)
				continue;
			cinema::StatusSetText("Cycles Render: Blender reads the OSL script..."_s);
			maxon::String said;
			iferr (const maxon::String read = ReadOslScript(graph, node, cinema::GetActiveDocument()))
			{
				said = FormatString("Cycles Render: an OSL script was not read: @", err.GetMessage());
			}
			else
			{
				said = "Cycles Render: the OSL script "_s + read;
				result = maxon::COMMANDRESULT::OK;
			}
			ApplicationOutput("@", said);
			cinema::StatusSetText(said);
		}
		if (nodes.IsEmpty())
			ApplicationOutput("Cycles Render: \"Read Script\" read nothing: Cinema 4D did not say which node the button belongs to.");
		if (result == maxon::COMMANDRESULT::OK)
			cinema::EventAdd();
		return result;
	}
};

MAXON_COMPONENT_OBJECT_REGISTER(ReadOslScriptCommand, maxon::CommandClasses, CYCLES_COMMAND_OSL_READ);

maxon::Result<maxon::String> InvokeReadOslScript(const maxon::GraphModelRef& graph, const maxon::GraphNode& node)
{
	return InvokeNodeCommand(CYCLES_COMMAND_OSL_READ, graph, node);
}

static maxon::GenericData g_registeredNode;
static maxon::Bool g_registeredDatabase = false;

maxon::Result<void> RegisterOslScriptNode(const maxon::Url& nodesFolder)
{
	iferr_scope;
	maxon::DataDescriptionDefinitionDatabaseInterface::RegisterDatabaseWithUrl(maxon::Id(CYCLES_OSL_DATABASE_ID), nodesFolder) iferr_return;
	g_registeredDatabase = true;
	const maxon::Id id(CYCLES_OSL_NODE_ID);
	maxon::nodes::NodeTemplate nodeTemplate = OslScriptTemplate::GetClass().Create() iferr_return;
	nodeTemplate = nodeTemplate.SetId({ id, maxon::Id() }, 0, maxon::AssetInterface::GetBuiltinRepository()) iferr_return;
	g_registeredNode = maxon::nodes::BuiltinNodes::Register(id, nodeTemplate) iferr_return;
	return maxon::OK;
}

void FreeOslScriptNode()
{
	g_registeredNode = maxon::GenericData();
	if (g_registeredDatabase)
	{
		iferr (maxon::DataDescriptionDefinitionDatabaseInterface::UnregisterDatabase(maxon::Id(CYCLES_OSL_DATABASE_ID)))
			err.DiagOutput();
		g_registeredDatabase = false;
	}
	OslInterface::FreeAll();
}

} // namespace cyclesrender
