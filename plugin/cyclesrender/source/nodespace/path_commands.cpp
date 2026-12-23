// SPDX-License-Identifier: Apache-2.0
// The buttons "Make Relative" and "Make Absolute" of the image nodes (path_commands.h). Reading
// order: ChangePathKind (the path arithmetic), then the command both buttons run.

#include "c4d.h"
#include "maxon/commandbase.h"
#include "maxon/configuration.h"
#include "maxon/datadescription_nodes.h"
#include "maxon/nodesgraph.h"

#include "../sdk_compat.h"
#include "path_commands.h"

// For finding out what a press of the button hands over (docs/reference/c4d-sdk.md).
MAXON_CONFIGURATION_BOOL(g_cyclesRenderLogPathCommands, false, maxon::CONFIGURATION_CATEGORY::DEVELOPMENT,
	"Cycles Render: write to the console what the image nodes' path buttons receive.");

namespace cyclesrender
{

// The port of the file on both image nodes (tools/make_nodes.py).
static const maxon::Char* const FILE_PORT = "prop.image_file";

// Windows file names do not tell capitals from small letters.
static maxon::Bool SameName(const maxon::String& a, const maxon::String& b)
{
	return a.ToLower() == b.ToLower();
}

maxon::Result<maxon::Url> MakeUrlAbsolute(const maxon::Url& url, const maxon::Url& folder)
{
	iferr_scope;
	maxon::Url joined = (folder + url) iferr_return;
	joined = joined.Normalize() iferr_return;
	if (joined.IoDetect() == maxon::IODETECT::FILE)
		return joined;
	maxon::String name = url.GetPath();
	if (name.StartsWith("./"_s))
		name = name.GetPart(2, name.GetLength() - 2);
	name.Replace("/"_s, "\\"_s) iferr_return;
	cinema::Filename found;
	if (cinema::GenerateTexturePath(cinema::MaxonConvert(folder), cinema::Filename(name), cinema::Filename(), &found) && found.IsPopulated())
	{
		const maxon::Url foundUrl = cinema::MaxonConvert(found, cinema::MAXONCONVERTMODE::NONE);
		if (foundUrl.GetScheme() == maxon::URLSCHEME_FILESYSTEM && foundUrl.IoDetect() == maxon::IODETECT::FILE)
			return foundUrl;
	}
	ApplicationOutput("Cycles Render: \"@\" was not found next to the document, in its \"tex\" folder or in the search paths; its path now names a file that does not exist: @", name,
		cinema::MaxonConvert(joined).GetString());
	return joined;
}

maxon::Result<maxon::Url> ChangePathKind(const maxon::Url& url, const maxon::Url& folder, maxon::Bool relative, maxon::String& problem)
{
	iferr_scope;
	problem = maxon::String();
	if (!url.IsPopulated())
	{
		problem = "the node names no file."_s;
		return url;
	}
	const maxon::Bool isRelative = url.GetScheme() == maxon::URLSCHEME_RELATIVE;
	if (!isRelative && url.GetScheme() != maxon::URLSCHEME_FILESYSTEM)
	{
		problem = FormatString("\"@\" is not a file on a disk (it may come from the Asset Browser), so its path cannot be changed.", url.ToString(nullptr));
		return url;
	}
	if (isRelative == relative)
	{
		problem = relative ? "the path is relative already."_s : "the path is absolute already."_s;
		return url;
	}
	if (!folder.IsPopulated())
	{
		problem = "the document has never been saved, so it has no folder a path could be relative to. Save it first."_s;
		return url;
	}

	if (!relative)
		return MakeUrlAbsolute(url, folder);

	// Both as their parts: a drive ("C:") and folders, or a server and its shares.
	if (url.GetAuthority() != folder.GetAuthority())
	{
		problem = "the file is on another server than the document; its path stays absolute."_s;
		return url;
	}
	maxon::BaseArray<maxon::String> fileParts;
	url.GetComponents(fileParts) iferr_return;
	maxon::BaseArray<maxon::String> folderParts;
	folder.GetComponents(folderParts) iferr_return;
	if (fileParts.IsEmpty() || folderParts.IsEmpty() || !SameName(fileParts[0], folderParts[0]))
	{
		problem = "the file is on another drive than the document; its path stays absolute."_s;
		return url;
	}
	maxon::Int common = 0;
	while (common < folderParts.GetCount() && common < fileParts.GetCount() - 1 && SameName(fileParts[common], folderParts[common]))
		++common;
	maxon::String path;
	for (maxon::Int i = common; i < folderParts.GetCount(); ++i)
		path += "../"_s;
	for (maxon::Int i = common; i < fileParts.GetCount(); ++i)
		path += fileParts[i] + (i + 1 < fileParts.GetCount() ? "/"_s : maxon::String());
	// Without a drive letter a Url is relative (URLSCHEME_RELATIVE).
	maxon::Url result(path);
	if (result.GetScheme() != maxon::URLSCHEME_RELATIVE)
	{
		result.SetScheme(maxon::URLSCHEME_RELATIVE) iferr_return;
	}
	return result;
}

maxon::Bool HasUrlScheme(const cinema::Filename& file)
{
	maxon::Int mark = 0;
	return file.GetString().Find("://"_s, &mark);
}

maxon::Result<cinema::Filename> ChangeFilenameKind(const cinema::Filename& file, const cinema::BaseDocument* doc, maxon::Bool relative, maxon::String& problem)
{
	iferr_scope;
	problem = maxon::String();
	const maxon::String text = file.GetString();
	if (text.IsEmpty())
	{
		problem = "no file is chosen."_s;
		return file;
	}
	// A drive ("C:"), a leading backslash (a server) or a leading slash is absolute; anything else is relative to the document's folder.
	const maxon::Bool absolute = (text.GetLength() > 1 && text[1] == ':') || text.StartsWith("\\"_s) || text.StartsWith("/"_s);
	maxon::Url url;
	if (absolute)
	{
		url = cinema::MaxonConvert(file, cinema::MAXONCONVERTMODE::NONE);
	}
	else
	{
		maxon::String path = text;
		path.Replace("\\"_s, "/"_s) iferr_return;
		url = maxon::Url(path);
		// A name that brings a scheme of its own ("asset:///..." of the Asset Browser) is no file below the document's
		// folder: it keeps its scheme, and ChangePathKind says that it is no file on a disk.
		maxon::Int schemeEnd = 0;
		if (url.GetScheme() != maxon::URLSCHEME_RELATIVE && !path.Find("://"_s, &schemeEnd))
		{
			url.SetScheme(maxon::URLSCHEME_RELATIVE) iferr_return;
		}
	}
	const cinema::Filename folderName = doc ? doc->GetDocumentPath() : cinema::Filename();
	const maxon::Url folder = folderName.IsPopulated() ? cinema::MaxonConvert(folderName, cinema::MAXONCONVERTMODE::NONE) : maxon::Url();
	const maxon::Url changed = ChangePathKind(url, folder, relative, problem) iferr_return;
	if (problem.IsPopulated())
		return file;
	if (changed.GetScheme() == maxon::URLSCHEME_RELATIVE)
	{
		// Written as Cinema 4D writes a relative bitmap path on Windows: "tex\\wood.png", without a leading "./".
		maxon::String path = changed.GetPath();
		if (path.StartsWith("./"_s))
			path = path.GetPart(2, path.GetLength() - 2);
		path.Replace("/"_s, "\\"_s) iferr_return;
		return cinema::Filename(path);
	}
	return cinema::MaxonConvert(changed);
}

maxon::Result<void> GetCommandNodes(maxon::CommandDataRef& data, maxon::BaseArray<maxon::GraphNode>& nodes)
{
	iferr_scope;
	const maxon::GraphModelRef graph = data.Get(maxon::ARGUMENTS::NODECORE::GRAPHMODEL, maxon::GraphModelRef());
	maxon::BaseArray<maxon::NodePath> paths;
	// Each is a NodePath, or in the 2024 SDK a path with a port id (sdk_compat.h).
	const cyclesrender::CommandNodePath path = data.Get(maxon::ARGUMENTS::NODECORE::NODEPATH, cyclesrender::CommandNodePath());
	if (!cyclesrender::NodePathOf(path).IsEmpty())
	{
		paths.Append(cyclesrender::NodePathOf(path)) iferr_return;
	}
	for (const cyclesrender::CommandNodePath& listed : data.Get(maxon::ARGUMENTS::NODECORE::NODEPATHLIST, maxon::BaseArray<cyclesrender::CommandNodePath>()))
	{
		paths.Append(cyclesrender::NodePathOf(listed)) iferr_return;
	}
	// The SDK calls this one "mandatory for all button messages" (datadescription_nodes.h): the
	// port a button belongs to; its node is the one to change.
	if (paths.IsEmpty())
	{
		const maxon::NodePath port = data.Get(maxon::ARGUMENTS::NODECORE::INNERPORTPATH, maxon::NodePath());
		if (!port.IsEmpty())
		{
			paths.Append(port) iferr_return;
		}
	}
	if (g_cyclesRenderLogPathCommands)
		ApplicationOutput("Cycles Render: a node's button was pressed: graph @, node paths: @.", graph ? "given"_s : "missing"_s, paths.GetCount());
	for (const maxon::NodePath& nodePath : paths)
	{
		maxon::GraphNode node = graph ? graph.GetNode(nodePath) : maxon::GraphNode();
		if (!node.IsValid())
			continue;
		if (node.GetKind() != maxon::NODE_KIND::NODE)
		{
			node = node.GetAncestor(maxon::NODE_KIND::NODE) iferr_return;
		}
		nodes.Append(node) iferr_return;
	}
	return maxon::OK;
}

// What both buttons do: every image node the command's data names gets its file's path changed.
static maxon::Result<maxon::COMMANDRESULT> ExecutePathCommand(maxon::CommandDataRef& data, maxon::Bool relative)
{
	iferr_scope;
	const maxon::Char* const name = relative ? "Make Relative" : "Make Absolute";
	const maxon::GraphModelRef graph = data.Get(maxon::ARGUMENTS::NODECORE::GRAPHMODEL, maxon::GraphModelRef());
	maxon::BaseArray<maxon::GraphNode> nodes;
	GetCommandNodes(data, nodes) iferr_return;
	if (nodes.IsEmpty())
	{
		// Nothing can be done, and the console says so.
		ApplicationOutput("Cycles Render: \"@\" changed nothing: Cinema 4D did not say which node the button belongs to.", maxon::String(name));
		return maxon::COMMANDRESULT::SKIP;
	}

	// The folder of the document the Node Editor shows the material of.
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	const cinema::Filename folderName = doc ? doc->GetDocumentPath() : cinema::Filename();
	const maxon::Url folder = folderName.IsPopulated() ? cinema::MaxonConvert(folderName, cinema::MAXONCONVERTMODE::NONE) : maxon::Url();

	maxon::Id portId;
	portId.Init(maxon::String(FILE_PORT)) iferr_return;
	maxon::COMMANDRESULT result = maxon::COMMANDRESULT::SKIP;
	for (const maxon::GraphNode& node : nodes)
	{
		const maxon::GraphNode inputs = node.GetInputs() iferr_return;
		const maxon::GraphNode port = inputs.FindChild(portId) iferr_return;
		if (!port.IsValid())
			continue;
		const maxon::Url url = port.GetEffectivePortValue<maxon::Url>().GetValueOr(maxon::Url()) iferr_return;
		maxon::String problem;
		const maxon::Url changed = ChangePathKind(url, folder, relative, problem) iferr_return;
		if (problem.IsPopulated())
		{
			const maxon::String message = FormatString("Cycles Render: @: @", maxon::String(name), problem);
			ApplicationOutput("@", message);
			cinema::StatusSetText(message);
			continue;
		}
		maxon::GraphTransaction transaction = graph.BeginTransaction() iferr_return;
		port.SetPortValue(changed) iferr_return;
		transaction.Commit() iferr_return;
		const maxon::String done = FormatString("Cycles Render: @: @", maxon::String(name),
			changed.GetScheme() == maxon::URLSCHEME_RELATIVE ? changed.GetPath() : cyclesrender::ResultOr(changed.GetSystemPath(), changed.GetPath()));
		ApplicationOutput("@", done);
		cinema::StatusSetText(done);
		result = maxon::COMMANDRESULT::OK;
	}
	if (result == maxon::COMMANDRESULT::OK)
		cinema::EventAdd();
	return result;
}

// Both buttons can always be pressed; what cannot be done is said when pressed.
static maxon::COMMANDSTATE PathCommandState(maxon::CommandDataRef& data)
{
	if (g_cyclesRenderLogPathCommands)
		ApplicationOutput("Cycles Render: a path button was asked for its state (graph @).", data.Get(maxon::ARGUMENTS::NODECORE::GRAPHMODEL, maxon::GraphModelRef()) ? "given"_s : "missing"_s);
	return maxon::COMMANDSTATE::ENABLED;
}

class MakeRelativeCommand : public maxon::Component<MakeRelativeCommand, maxon::CommandClassInterface>
{
	MAXON_COMPONENT();

public:
	MAXON_METHOD maxon::Result<maxon::COMMANDSTATE> GetState(maxon::CommandDataRef& data) const { return PathCommandState(data); }
	MAXON_METHOD maxon::Result<maxon::COMMANDRESULT> Execute(maxon::CommandDataRef& data) const { return ExecutePathCommand(data, true); }
};

class MakeAbsoluteCommand : public maxon::Component<MakeAbsoluteCommand, maxon::CommandClassInterface>
{
	MAXON_COMPONENT();

public:
	MAXON_METHOD maxon::Result<maxon::COMMANDSTATE> GetState(maxon::CommandDataRef& data) const { return PathCommandState(data); }
	MAXON_METHOD maxon::Result<maxon::COMMANDRESULT> Execute(maxon::CommandDataRef& data) const { return ExecutePathCommand(data, false); }
};

MAXON_COMPONENT_OBJECT_REGISTER(MakeRelativeCommand, maxon::CommandClasses, CYCLES_COMMAND_PATH_RELATIVE);
MAXON_COMPONENT_OBJECT_REGISTER(MakeAbsoluteCommand, maxon::CommandClasses, CYCLES_COMMAND_PATH_ABSOLUTE);

maxon::Result<maxon::String> InvokeNodeCommand(const maxon::Char* command, const maxon::GraphModelRef& graph, const maxon::GraphNode& node)
{
	iferr_scope;
	maxon::CommandDataRef data = maxon::CommandDataClasses::BASE().Create() iferr_return;
	data.Set(maxon::ARGUMENTS::NODECORE::GRAPHMODEL, graph) iferr_return;
	data.Set(maxon::ARGUMENTS::NODECORE::NODEPATH, ToCommandNodePath(node.GetPath())) iferr_return;
	maxon::Id id;
	id.Init(maxon::String(command)) iferr_return;
	const maxon::COMMANDRESULT result = data.Invoke(id, false) iferr_return;
	return result == maxon::COMMANDRESULT::OK ? "ok"_s : result == maxon::COMMANDRESULT::SKIP ? "skip"_s : "break"_s;
}

maxon::Result<maxon::String> InvokePathCommand(maxon::Bool relative, const maxon::GraphModelRef& graph, const maxon::GraphNode& node)
{
	return InvokeNodeCommand(relative ? CYCLES_COMMAND_PATH_RELATIVE : CYCLES_COMMAND_PATH_ABSOLUTE, graph, node);
}

} // namespace cyclesrender
