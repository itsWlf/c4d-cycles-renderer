// SPDX-License-Identifier: Apache-2.0
// The command "Create Cycles Proxy" (0.4.0, E3; ID_CREATE_PROXY_COMMAND): the objects selected in the Object Manager, each
// with what is below it and the materials they use, written into a .blend file by a Blender of its own (the export of
// File > Export > "Blender (*.blend)", limited to those objects and without a camera: scene/blend_saver.h), and a Cycles Proxy
// (objects/proxy_object.h) linked to that file put where the first of them is, so that it renders where they did; the
// originals switched off for the editor and the render ("Hide Originals", the command's option, on by default), all in one
// undo step. The file stays on disk when the step is undone. Listed in the menus "Cycles" (plugin_menu.h) and the IPR
// window's File menu (ipr/ipr_dialog.cpp). docs/architecture.md, decision 64.

#ifndef CYCLESRENDER_PROXY_COMMAND_H__
#define CYCLESRENDER_PROXY_COMMAND_H__

#include "c4d.h"

namespace cyclesrender
{

/// Registers the command. Called once from PluginStart().
cinema::Bool RegisterCreateProxyCommand();

/// The option "Hide Originals", as the command's options dialog (the cog beside its menu entry) last left it: kept in Cinema
/// 4D's preferences (GetWorldPluginData of ID_CREATE_PROXY_COMMAND, key CREATE_PROXY_OPTION_HIDE_ORIGINALS), on until chosen.
static const cinema::Int32 CREATE_PROXY_OPTION_HIDE_ORIGINALS = 1000;
maxon::Bool GetCreateProxyHideOriginals();

//----------------------------------------------------------------------------------------
/// What one run of the command did: for its status line, its console lines and the tests (the test hook's "proxylast").
//----------------------------------------------------------------------------------------
struct CreateProxyRun
{
	maxon::Bool done = false;                      ///< a proxy was made
	maxon::Bool cancelled = false;                 ///< the file dialog was cancelled: nothing happened
	maxon::BaseArray<maxon::String> taken;         ///< the names of the selected objects that went into the file, in the document's order
	maxon::BaseArray<maxon::String> passed;        ///< "<name>: <why>" of the selected objects passed over
	maxon::String path;                            ///< the file written (or that was to be written)
	maxon::String proxy;                           ///< the name of the proxy made
	maxon::String parent;                          ///< the name of the object the proxy was put below; empty: the top of the document
	maxon::Int hidden = 0;                         ///< objects switched off (the originals, and objects below them that were switched on)
	maxon::Bool hide = false;                      ///< "Hide Originals" was on
	maxon::Int questions = 0;                      ///< times a file was asked for (the dialog, or the test hook's answer)
	maxon::Int64 bytes = 0;                        ///< the file's size
	maxon::Float64 seconds = 0.0;                  ///< from the start to the proxy, the file dialog left out
	maxon::String read;                            ///< what the Blender read of the file for the proxy (its box, its menu), or why not
	maxon::String error;                           ///< why no proxy was made, or empty
	maxon::String status;                          ///< the status line
	maxon::BaseArray<maxon::String> console;       ///< the console's lines, without the "Cycles Render: " in front
};

/// The last run of the command in this Cinema 4D; for tests.
const CreateProxyRun& GetLastCreateProxyRun();

/// What the file question of a run answers. ASK opens Cinema 4D's file dialog; the others are for tests, which must never open a
/// dialog (the test hook's "proxyfile").
enum class CREATEPROXYFILE
{
	ASK,
	FILE,     ///< the file given
	REFUSE    ///< as if the dialog was cancelled
} MAXON_ENUM_LIST(CREATEPROXYFILE);
void SetCreateProxyFileAnswer(CREATEPROXYFILE answer, const maxon::String& file);

/// For the test hook: "proxyfile ask|refuse|<file>" sets the answer and answers {"answer"}; "proxylast" answers the last run as
/// JSON: {"done", "cancelled", "taken", "passed", "path", "proxy", "parent", "hidden", "hide", "hide_option" (the option now),
/// "questions", "bytes", "seconds", "read", "error", "status", "console"}.
maxon::String CreateProxyFileAnswer(const maxon::String& argument);
maxon::String CreateProxyLastAnswer();

} // namespace cyclesrender

#endif // CYCLESRENDER_PROXY_COMMAND_H__
