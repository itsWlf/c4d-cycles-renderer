// SPDX-License-Identifier: Apache-2.0
// The OSL Script node (0.5.0): Blender's Script node, whose sockets are the parameters of an OSL shader.
//
// The plugin cannot compile OSL. "Read Script", a button of the node, asks a Blender what the script's parameters are (the
// `osl_info` operation, protocol/protocol.md, "OSL scripts") and keeps the answer, a JSON text called the interface, in a
// hidden port of the node. The node's sockets are made from that text alone (osl_script_node.cpp), so they are there when a
// scene is opened without a Blender, in a copy and after an undo.
//
// OslInterface reads the text as an entry like those of the table of Blender's nodes (cycles_nodes.h). Whoever asks
// FindCyclesNodeOf() for the entry of a node in a graph need not know that this one is not in the table.

#ifndef CYCLESRENDER_OSL_SCRIPT_H__
#define CYCLESRENDER_OSL_SCRIPT_H__

#include "c4d.h"
#include "maxon/graph.h"

#include "cycles_nodes.h"

namespace cyclesrender
{

#define CYCLES_OSL_NODE_ID "com.wolfnimations.cyclesrender.node.script"
/// The node's description database: res/nodes/<this id>.db.json, written by tools/make_osl_node.py.
#define CYCLES_OSL_DATABASE_ID "com.wolfnimations.cyclesrender.osl"
/// The command of the button "Read Script" (maxon::CommandClasses; no plugin id).
#define CYCLES_COMMAND_OSL_READ "com.wolfnimations.cyclesrender.command.osl.read"

/// The ports every OSL Script node has. A script's own are "in.<parameter>" and "out.<parameter>". Stored in scene files.
#define OSL_PORT_MODE "prop.mode"             ///< an Id: "INTERNAL" (the text) or "EXTERNAL" (the file), Blender's names
#define OSL_PORT_FILE "prop.filepath"         ///< a Url: an .osl or .oso file
#define OSL_PORT_CODE "prop.script"           ///< a text: the script
#define OSL_PORT_INTERFACE "prop.interface"   ///< a text: what "Read Script" read, or empty

/// What the interface says of an input beyond its CyclesSocket.
struct OslInputHints
{
	struct Option
	{
		maxon::String name;
		maxon::Int value = 0;
	};

	maxon::Bool computed = false;         ///< the script works the value out itself while nothing is wired in: the socket's own does nothing
	maxon::Bool hasRange = false;         ///< minimum and maximum are both given
	maxon::Float64 minimum = 0.0;
	maxon::Float64 maximum = 0.0;
	maxon::String help;
	maxon::BaseArray<Option> options;     ///< the choices of a whole number, or none
};

//----------------------------------------------------------------------------------------
/// An interface as an entry like the table's, with the texts its pointers point to. Never changed once made.
//----------------------------------------------------------------------------------------
class OslInterface
{
	MAXON_DISALLOW_COPY_AND_ASSIGN(OslInterface);

public:
	OslInterface() = default;

	/// The entry: its sockets are the script's. A parameter whose value names a file (`widget = "filename"`) is of the kind 'p',
	/// which only a script has: a maxon::Url, sent as the path of the file. The settings are "script:mode", "script:filepath"
	/// and "script:code".
	CyclesNode node = {};
	maxon::BaseArray<OslInputHints> hints;  ///< one per input of the entry
	maxon::String shader;                   ///< the shader's name, empty when no script was read
	maxon::String known;                    ///< the parameters and their types as a JSON object, for the bridge (`known`)

	/// The interface of the text @p text of an OSL_PORT_INTERFACE. One that is empty or cannot be read has no sockets. The same
	/// text gives the same object, which lives until the plugin ends. From any thread.
	static maxon::Result<const OslInterface*> Get(const maxon::String& text);

	/// Frees them all, at the plugin's end.
	static void FreeAll();

private:
	maxon::Result<void> Read(const maxon::String& text);
	maxon::Result<const maxon::Char*> Keep(const maxon::String& text);

	maxon::BaseArray<CyclesSocket> _inputs;
	maxon::BaseArray<CyclesSocket> _outputs;
	maxon::BaseArray<maxon::BaseArray<maxon::Char>> _texts;
};

/// The interface of @p node, or nullptr when it is no OSL Script node.
maxon::Result<const OslInterface*> GetOslInterfaceOf(const maxon::GraphNode& node);

/// The entry of @p node: the table's (FindCyclesNode), for an OSL Script node its interface's, nullptr for no Cycles node.
maxon::Result<const CyclesNode*> FindCyclesNodeOf(const maxon::GraphNode& node);

/// What an OSL Script node is set to.
struct OslSource
{
	maxon::Bool fromFile = false;
	maxon::Url file;
	maxon::String code;

	maxon::Bool IsEmpty() const { return fromFile ? !file.IsPopulated() : code.IsEmpty(); }
};
maxon::Result<OslSource> GetOslSource(const maxon::GraphNode& node);

/// A script as the protocol's object `script`: the text, or the file @p path as found on disk.
maxon::String OslScriptJson(const OslSource& source, const maxon::String& path, const maxon::String& name, const maxon::String& known);

//----------------------------------------------------------------------------------------
/// What "Read Script" does: asks a Blender started for the question what the script of @p node says of itself, and gives the
/// node the interface, whose sockets it then has. Sockets the script still has keep their values and wires. Main thread;
/// blocks for as long as Blender takes to start (some seconds). A script that does not compile changes nothing and is an
/// error with the compiler's words.
/// @return  What was read, in a sentence for the status bar.
//----------------------------------------------------------------------------------------
maxon::Result<maxon::String> ReadOslScript(const maxon::GraphModelRef& graph, const maxon::GraphNode& node, const cinema::BaseDocument* doc);

/// Runs the button's command as pressing it does, for the IPR test hook. @return "ok", "skip" or "break".
maxon::Result<maxon::String> InvokeReadOslScript(const maxon::GraphModelRef& graph, const maxon::GraphNode& node);

/// Registers the node, its description database and its command's node description, for the node space (cycles_nodespace.cpp),
/// and takes them back.
maxon::Result<void> RegisterOslScriptNode(const maxon::Url& nodesFolder);
void FreeOslScriptNode();

} // namespace cyclesrender

#endif // CYCLESRENDER_OSL_SCRIPT_H__
