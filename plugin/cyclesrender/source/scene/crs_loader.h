// SPDX-License-Identifier: Apache-2.0
// The two ways a Cycles Render Scene (.crs) becomes a Cinema 4D document (0.4.0, R2), both through crs_builder.h:
// the scene loader "Cycles Render Scene (*.crs)" of Cinema 4D's File > Open and Merge, and a command line for a Cinema 4D
// without its window (Commandline.exe), which another program starts to have a file converted:
//
//   Commandline.exe -cyclesrender-convert <in.crs> <out.c4d>
//
// The command line, its exit codes and the result file it writes beside the output are a contract with the bridge's
// extension (Blender's File > Export > "Cinema 4D (.c4d)"): protocol/protocol.md, "Converting without a window". Change
// nothing of it here without changing it there.

#ifndef CYCLESRENDER_CRS_LOADER_H__
#define CYCLESRENDER_CRS_LOADER_H__

#include "c4d.h"
#include "c4d_filterdata.h"
#include "c4d_plugin.h"

namespace cyclesrender
{

/// The exit codes of a conversion (protocol.md, "Converting without a window"). 0 is "converted".
namespace CRSEXIT
{
	static const maxon::Int32 CONVERTED = 0;
	static const maxon::Int32 USAGE = 30;        ///< the two paths are not both given
	static const maxon::Int32 MISSING = 31;      ///< the .crs is not there or cannot be opened
	static const maxon::Int32 UNREADABLE = 32;   ///< it is not a Cycles Render Scene, is cut short, or its header cannot be read
	static const maxon::Int32 NEWER = 33;        ///< it needs a newer Cycles Render
	static const maxon::Int32 BUILD = 34;        ///< the document could not be built
	static const maxon::Int32 SAVE = 35;         ///< the .c4d could not be saved
}

//----------------------------------------------------------------------------------------
/// The scene loader. A file is recognised by its first bytes (the magic), whatever its name. The document Cinema 4D hands
/// to Load() is filled from the file; what was built and what was left out is said in the console, and in the status bar
/// in a few words. A file that is cut short or needs a newer plugin is refused with a sentence (the loader's error text
/// and the console).
//----------------------------------------------------------------------------------------
class CrsLoader : public cinema::SceneLoaderData
{
	INSTANCEOF(CrsLoader, cinema::SceneLoaderData)

public:
	static cinema::NodeData* Alloc() { return NewObjClear(CrsLoader); }

	virtual cinema::Bool Identify(cinema::BaseSceneLoader* node, const cinema::Filename& name, cinema::UChar* probe, cinema::Int32 size) override;
	virtual cinema::FILEERROR Load(cinema::BaseSceneLoader* node, const cinema::Filename& name, cinema::BaseDocument* doc, cinema::SCENEFILTER filterflags,
		maxon::String* error, cinema::BaseThread* bt) override;
};

/// Registers the loader with Cinema 4D (ID_CRS_LOADER). Called once from PluginStart().
cinema::Bool RegisterCrsLoader();

//----------------------------------------------------------------------------------------
/// For C4DPL_COMMANDLINEARGS: when the command line holds "-cyclesrender-convert <in.crs> <out.c4d>", converts the file,
/// writes the result file "<out.c4d>.result.json", sets Cinema 4D's exit code (CRSEXIT) and takes the three arguments out
/// of the list, so that Cinema 4D does not open them as documents.
/// @return  True when the argument was there (whatever came of it).
//----------------------------------------------------------------------------------------
cinema::Bool HandleConvertCommandLine(cinema::C4DPL_CommandLineArgs* args);

} // namespace cyclesrender

#endif // CYCLESRENDER_CRS_LOADER_H__
