// SPDX-License-Identifier: Apache-2.0
#ifndef FCYCLESBLENDEXPORT_H__
#define FCYCLESBLENDEXPORT_H__

// Parameter IDs of the options of the scene saver "Blender (*.blend)" (scene/blend_saver.h), shown in Cinema 4D's
// export settings (Preferences > Import/Export, and the dialog before an export). Cinema 4D keeps the saver's
// options in the user's preferences: never renumber, and never reuse a retired number.
//
// Taken: 1000 (CYCLESBLENDEXPORT_PACK, 0.4.0).
enum
{
	CYCLESBLENDEXPORT_PACK = 1000,     // "Pack External Files": the user's own pictures into the file and the user's volumes
	                                   // beside it (what the session made is always packed); off by default

	CYCLESBLENDEXPORT_END_
};

#endif // FCYCLESBLENDEXPORT_H__
