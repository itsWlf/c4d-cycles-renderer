// SPDX-License-Identifier: Apache-2.0
// An OSL Script node's interface as an entry of the node table, and "Read Script" (osl_script.h).

#include "c4d.h"
#include "maxon/derived_nodeattributes.h"
#include "maxon/hashmap.h"
#include "maxon/nodesgraph.h"
#include "maxon/spinlock.h"

#include "../sdk_compat.h"
#include "../session/bridge_client.h"
#include "../session/json.h"
#include "../session/json_reader.h"
#include "../session/json_writer.h"
#include "osl_script.h"
#include "path_commands.h"

namespace cyclesrender
{

// How long a Blender may take to answer, in seconds: Cinema 4D's main thread waits.
static const maxon::Float64 READ_PATIENCE = 120.0;

// The settings of the node, for whoever goes through an entry's settings: ports of tools/make_osl_node.py.
static const CyclesProperty SETTINGS[] =
{
	{ "script:mode", OSL_PORT_MODE, "Source", 'e', "INTERNAL|Text;EXTERNAL|File", "INTERNAL", 0.0, 0 },
	{ "script:filepath", OSL_PORT_FILE, "File (.osl)", 'u', "", "", 0.0, 0 },
	{ "script:code", OSL_PORT_CODE, "Code", 't', "", "", 0.0, 0 },
};

// --- the interface --------------------------------------------------------------------------------

maxon::Result<const maxon::Char*> OslInterface::Keep(const maxon::String& text)
{
	iferr_scope;
	maxon::BaseArray<maxon::Char> bytes = text.GetCString() iferr_return;
	bytes.Append(maxon::Char(0)) iferr_return;
	// (The array of arrays may move its entries; the bytes an entry holds stay where they are.)
	_texts.Append(std::move(bytes)) iferr_return;
	return static_cast<const maxon::Char*>(_texts[_texts.GetCount() - 1].GetFirst());
}

// Whether @p name can name a parameter, and so be a part of a port's id: a letter or "_", then letters, digits and "_".
static maxon::Bool IsOslName(const maxon::String& name)
{
	for (maxon::Int i = 0; i < name.GetLength(); ++i)
	{
		const maxon::Utf32Char c = name[i];
		const maxon::Bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
		if (!letter && (i == 0 || c < '0' || c > '9'))
			return false;
	}
	return name.IsPopulated();
}

// The kind of a socket (CyclesSocket::kind) for a type of the interface, or 0 for one this plugin does not know.
static maxon::Char KindOf(const maxon::String& type, const maxon::String& widget)
{
	if (type == "float"_s)
		return 'f';
	if (type == "int"_s)
		return 'i';
	if (type == "bool"_s)
		return 'b';
	if (type == "color"_s)
		return 'c';
	if (type == "vector"_s || type == "point"_s || type == "normal"_s)
		return 'v';
	if (type == "string"_s)
		return widget == "filename"_s ? 'p' : 't';
	return type == "closure"_s ? 's' : maxon::Char(0);
}

maxon::Result<void> OslInterface::Read(const maxon::String& text)
{
	iferr_scope;
	JsonTree tree;
	tree.Parse(text) iferr_return;
	const maxon::Int version = tree.Member(0, "version"_s);
	if (maxon::Int(tree.Number(version)) != 1)
		return maxon::IllegalArgumentError(MAXON_SOURCE_LOCATION, "the interface is of a later version"_s);
	shader = tree.Text(tree.Member(0, "name"_s));

	JsonWriter names;
	names.BeginObject();
	const maxon::Int parameters = tree.Member(0, "parameters"_s);
	for (maxon::Int item = tree.First(parameters); item != NOTOK; item = tree.Next(item))
	{
		const maxon::String name = tree.Text(tree.Member(item, "name"_s));
		const maxon::String type = tree.Text(tree.Member(item, "type"_s));
		const maxon::Char kind = KindOf(type, tree.Text(tree.Member(item, "widget"_s)));
		if (!kind || !IsOslName(name))
			continue;
		const maxon::Bool output = tree.Number(tree.Member(item, "output"_s)) != 0.0;
		CyclesSocket socket = {};
		socket.identifier = Keep(name) iferr_return;
		socket.port = Keep((output ? "out."_s : "in."_s) + name) iferr_return;
		const maxon::String label = tree.Text(tree.Member(item, "label"_s));
		socket.label = Keep(label.IsPopulated() ? label : name) iferr_return;
		socket.kind = kind;
		socket.show = "";
		names.String(socket.identifier, type);
		const maxon::Int value = tree.Member(item, "default"_s);
		socket.text = Keep(tree.Text(value)) iferr_return;
		if (tree.Kind(value) == JsonTree::KIND::LIST)
		{
			for (maxon::Int i = 0; i < 3; ++i)
				socket.value[i] = tree.Number(tree.Item(value, i));
			socket.value[3] = 1.0;
		}
		else
		{
			socket.value[0] = tree.Number(value);
		}
		if (output)
		{
			_outputs.Append(socket) iferr_return;
			continue;
		}

		OslInputHints hint;
		hint.computed = tree.Number(tree.Member(item, "computed"_s)) != 0.0;
		hint.help = tree.Text(tree.Member(item, "description"_s));
		// The range to slide over, where the script gives one apart from the values it allows, else those.
		const auto limit = [&tree, item](const maxon::String& soft, const maxon::String& hard) { return tree.Member(item, soft) != NOTOK ? tree.Member(item, soft) : tree.Member(item, hard); };
		const maxon::Int low = limit("soft_min"_s, "min"_s);
		const maxon::Int high = limit("soft_max"_s, "max"_s);
		hint.minimum = tree.Number(low);
		hint.maximum = tree.Number(high);
		hint.hasRange = low != NOTOK && high != NOTOK && hint.maximum > hint.minimum;
		const maxon::Int options = tree.Member(item, "options"_s);
		for (maxon::Int option = tree.First(options); option != NOTOK; option = tree.Next(option))
		{
			hint.options.Append(OslInputHints::Option { tree.Text(tree.Item(option, 0)), maxon::Int(tree.Number(tree.Item(option, 1))) }) iferr_return;
		}
		_inputs.Append(socket) iferr_return;
		hints.Append(std::move(hint)) iferr_return;
	}
	names.EndObject();
	known = names.GetText();
	return maxon::OK;
}

static maxon::HashMap<maxon::String, maxon::StrongRef<OslInterface>> g_interfaces;
static maxon::Spinlock g_interfacesLock;

maxon::Result<const OslInterface*> OslInterface::Get(const maxon::String& text)
{
	iferr_scope;
	{
		maxon::ScopedLock guard(g_interfacesLock);
		if (const auto* const found = g_interfaces.Find(text))
			return static_cast<const OslInterface*>(found->GetValue().GetPointer());
	}
	maxon::StrongRef<OslInterface> made = NewObj(OslInterface) iferr_return;
	OslInterface& self = *made;
	if (text.IsPopulated())
	{
		iferr (self.Read(text))
		{
			ApplicationOutput("Cycles Render: what an OSL Script node keeps of its script cannot be read (@). Press its \"Read Script\" again.", err.GetMessage());
			self._inputs.Reset();
			self._outputs.Reset();
			self.hints.Reset();
			self.shader = maxon::String();
			self.known = maxon::String();
		}
	}
	self.node.type = "ShaderNodeScript";
	self.node.asset = CYCLES_OSL_NODE_ID;
	self.node.label = "OSL Script";
	if (self.shader.IsPopulated())
	{
		self.node.label = self.Keep(self.shader + " (OSL)"_s) iferr_return;
	}
	self.node.tag = "SCRIPT";
	self.node.inputs = self._inputs.GetFirst();
	self.node.inputCount = self._inputs.GetCount();
	self.node.outputs = self._outputs.GetFirst();
	self.node.outputCount = self._outputs.GetCount();
	self.node.properties = SETTINGS;
	self.node.propertyCount = SIZEOF(SETTINGS) / SIZEOF(SETTINGS[0]);
	self.node.since = 0;

	maxon::ScopedLock guard(g_interfacesLock);
	// Another thread may have read the same text meanwhile: the first one stays, whoever has it points into it.
	if (const auto* const found = g_interfaces.Find(text))
		return static_cast<const OslInterface*>(found->GetValue().GetPointer());
	const OslInterface* const result = made.GetPointer();
	g_interfaces.Insert(text, std::move(made)) iferr_return;
	return result;
}

void OslInterface::FreeAll()
{
	maxon::ScopedLock guard(g_interfacesLock);
	g_interfaces.Reset();
}

// --- a node in a graph ----------------------------------------------------------------------------

// The value of a setting of the node, or T's default.
template <typename T> static maxon::Result<T> SettingOf(const maxon::GraphNode& node, const maxon::Char* name)
{
	iferr_scope;
	maxon::Id id;
	id.Init(maxon::String(name)) iferr_return;
	const maxon::GraphNode inputs = node.GetInputs() iferr_return;
	const maxon::GraphNode port = inputs.FindChild(id) iferr_return;
	if (!port.IsValid())
		return T();
	return port.GetEffectivePortValue<T>().GetValueOr(T());
}

maxon::Result<const OslInterface*> GetOslInterfaceOf(const maxon::GraphNode& node)
{
	iferr_scope;
	const maxon::IdAndVersion asset = OptOrDefault(node.GetValue<decltype(maxon::nodes::AssetId)>()) iferr_return;
	if (asset.Get<0>().ToCString() != maxon::CString(CYCLES_OSL_NODE_ID))
		return static_cast<const OslInterface*>(nullptr);
	const maxon::String text = SettingOf<maxon::String>(node, OSL_PORT_INTERFACE) iferr_return;
	return OslInterface::Get(text);
}

maxon::Result<const CyclesNode*> FindCyclesNodeOf(const maxon::GraphNode& node)
{
	iferr_scope;
	const OslInterface* const script = GetOslInterfaceOf(node) iferr_return;
	if (script)
		return &script->node;
	const maxon::IdAndVersion asset = OptOrDefault(node.GetValue<decltype(maxon::nodes::AssetId)>()) iferr_return;
	return FindCyclesNode(asset.Get<0>());
}

maxon::Result<OslSource> GetOslSource(const maxon::GraphNode& node)
{
	iferr_scope;
	OslSource source;
	const maxon::Id mode = SettingOf<maxon::Id>(node, OSL_PORT_MODE) iferr_return;
	source.fromFile = mode.ToString() == "EXTERNAL"_s;
	source.file = SettingOf<maxon::Url>(node, OSL_PORT_FILE) iferr_return;
	source.code = SettingOf<maxon::String>(node, OSL_PORT_CODE) iferr_return;
	return source;
}

maxon::String OslScriptJson(const OslSource& source, const maxon::String& path, const maxon::String& name, const maxon::String& known)
{
	JsonWriter json;
	json.BeginObject();
	json.String("source", source.fromFile ? "FILE"_s : "TEXT"_s);
	if (source.fromFile)
		json.String("filepath", path);
	else
		json.String("code", source.code);
	json.String("name", name);
	if (known.IsPopulated())
		json.Raw("known", known);
	json.EndObject();
	return json.GetText();
}

// The file @p url of a script on disk: a relative one next to the document, a plain name where Cinema 4D finds a picture's.
static maxon::Result<maxon::String> FindScriptFile(const maxon::Url& url, const cinema::BaseDocument* doc)
{
	iferr_scope;
	const cinema::Filename folder = doc ? doc->GetDocumentPath() : cinema::Filename();
	maxon::Url file = url;
	if (url.GetScheme() == maxon::URLSCHEME_RELATIVE && folder.IsPopulated())
	{
		maxon::String problem;
		file = ChangePathKind(url, cinema::MaxonConvert(folder, cinema::MAXONCONVERTMODE::NONE), false, problem) iferr_return;
	}
	const maxon::String path = file.GetSystemPath() iferr_return;
	cinema::Filename found;
	if (cinema::GenerateTexturePath(folder, cinema::Filename(path), cinema::Filename(), &found) && found.IsPopulated())
		return found.GetString();
	return path;
}

maxon::Result<maxon::String> ReadOslScript(const maxon::GraphModelRef& graph, const maxon::GraphNode& node, const cinema::BaseDocument* doc)
{
	iferr_scope;
	const OslSource source = GetOslSource(node) iferr_return;
	if (source.IsEmpty())
		return maxon::IllegalArgumentError(MAXON_SOURCE_LOCATION, source.fromFile ? "no file is chosen."_s : "there is no code to read."_s);
	maxon::String path;
	if (source.fromFile)
	{
		path = FindScriptFile(source.file, doc) iferr_return;
	}

	// A Blender of its own for the question, as for a file of the Imager (tags/imager_file.cpp).
	BridgeClient client;
	client.Open(BRIDGEMODE::FINAL) iferr_return;
	JsonWriter request;
	request.BeginObject();
	request.String("op", "osl_info"_s);
	request.Raw("script", OslScriptJson(source, path, maxon::String(), maxon::String()));
	const maxon::Result<BridgeMessage> answer = client.Request(request, BlobViews(), nullptr, true, READ_PATIENCE);
	client.Shutdown() iferr_ignore("Blender is ended with the client either way.");
	if (answer == maxon::FAILED)
		return answer.GetError();
	const maxon::DataDictionary& reply = answer.GetValue().header;
	if (!GetJsonBool(reply, "ok"_s, false))
	{
		// The bridge's message goes on from the script: "does not compile: line 3: ..."
		const maxon::DataDictionary error = reply.Get<maxon::DataDictionary>("error"_s) iferr_return;
		return maxon::IllegalArgumentError(MAXON_SOURCE_LOCATION, FormatString("the script @", GetJsonString(error, "message"_s)));
	}
	const maxon::String text = GetJsonString(reply, "interface"_s);

	maxon::Id portId;
	portId.Init(maxon::String(OSL_PORT_INTERFACE)) iferr_return;
	maxon::GraphTransaction transaction = graph.BeginTransaction() iferr_return;
	const maxon::GraphNode inputs = node.GetInputs() iferr_return;
	const maxon::GraphNode port = inputs.FindChild(portId) iferr_return;
	port.SetPortValue(text) iferr_return;
	transaction.Commit() iferr_return;

	maxon::String said = FormatString("\"@\" was read: @ parameters, @ outputs.", GetJsonString(reply, "name"_s), GetJsonInt(reply, "inputs"_s, 0),
		GetJsonInt(reply, "outputs"_s, 0));
	maxon::String missing;
	for (const maxon::String& name : GetJsonStrings(reply, "left_out"_s))
		missing += (missing.IsEmpty() ? ""_s : ", "_s) + name;
	if (missing.IsPopulated())
		said += FormatString(" No node can show @ (an array, a matrix or a structure): the script's own values are used.", missing);
	for (const maxon::String& warning : GetJsonStrings(reply, "warnings"_s))
		said += " "_s + warning;
	return said;
}

} // namespace cyclesrender
