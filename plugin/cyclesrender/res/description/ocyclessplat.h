// SPDX-License-Identifier: Apache-2.0
#ifndef OCYCLESSPLAT_H__
#define OCYCLESSPLAT_H__

// Parameter IDs of the Cycles Splat object. They are stored in scene files: never renumber, and
// never reuse a retired number.
//
// Blocks: 1000 the file and how it renders, 1100 how it is drawn in the viewport, 2000 tabs and groups.
enum
{
	// Tabs and groups
	CYCLESSPLAT_GROUP_SPLAT = 2000,
	CYCLESSPLAT_GROUP_VIEWPORT = 2001,

	// The file and how it renders (the `splats` item, protocol/protocol.md)
	CYCLESSPLAT_FILE = 1000,                     // the Gaussian splat file (.ply, .spz, .splat), absolute or relative to the document
	CYCLESSPLAT_MAKE_RELATIVE = 1001,            // buttons, as the Cycles Proxy's (nodespace/path_commands.h)
	CYCLESSPLAT_MAKE_ABSOLUTE = 1002,
	CYCLESSPLAT_STATUS = 1003,                   // a line of text: what the file holds; not stored
	CYCLESSPLAT_CONVERSION = 1004,               // how the file's axes are turned before they are placed (scene/splat_export.h)
		CYCLESSPLAT_CONVERSION_NONE = 0,           // a point (x, y, z) of the file at the object's (x, y, -z) m
		CYCLESSPLAT_CONVERSION_ROTATE_X_180 = 1,   // the file turned half round its X axis first
		CYCLESSPLAT_CONVERSION_ROTATE_Z_180 = 2,   // the file turned half round its Z axis first
	CYCLESSPLAT_SH_DEGREE = 1005,                // the highest degree of the spherical harmonics used, 0 to 3
	CYCLESSPLAT_TINT = 1006,                     // the colour the splats' colours are multiplied by
	CYCLESSPLAT_INTENSITY = 1007,                // a factor on them
	CYCLESSPLAT_LIT = 1008,                      // the scene's lights light the splats (off: they emit their colour as captured)
	CYCLESSPLAT_ALPHA_MIN = 1009,                // splats of a lower opacity are left out
	CYCLESSPLAT_NOTE = 1010,                     // a line of text: which Blender renders splats; not stored

	// The viewport
	CYCLESSPLAT_DISPLAY = 1100,                  // what stands in for the file in the viewport
		CYCLESSPLAT_DISPLAY_POINTS_AND_BOX = 0,
		CYCLESSPLAT_DISPLAY_POINTS = 1,
		CYCLESSPLAT_DISPLAY_BOX = 2,
	CYCLESSPLAT_DISPLAY_COUNT = 1101,            // at most this many of the file's splats are read and drawn as points
	CYCLESSPLAT_DISPLAY_POINT_SIZE = 1102        // the points' size in pixels
};

#endif // OCYCLESSPLAT_H__
