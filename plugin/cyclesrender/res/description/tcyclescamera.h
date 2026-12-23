// SPDX-License-Identifier: Apache-2.0
#ifndef TCYCLESCAMERA_H__
#define TCYCLESCAMERA_H__

// Parameter IDs of the Cycles Camera tag. They are stored in scene files: never renumber, and
// never reuse a retired number.
//
// The tag counts for the camera it sits on (not for cameras below it). Each tab starts with a
// switch; the tab's other settings count only while it is on (Depth of Field checked, a lens
// type other than "As the Camera's Projection"; the Color tab has none: at its defaults it changes
// nothing). Depth of field is the tag's alone: unchecked
// means none, as on Blender's camera.
// Values are Blender's own (scene/camera_export.cpp sends them as they are), defaults are
// Blender's.
enum
{
	// Tabs
	CYCLESCAMERA_GROUP_DOF = 2000,
	CYCLESCAMERA_GROUP_LENS = 2001,
	CYCLESCAMERA_GROUP_APERTURE = 2002,        // a group inside the Depth of Field tab
	CYCLESCAMERA_GROUP_PANORAMA = 2003,        // a group inside the Lens tab
	CYCLESCAMERA_GROUP_IMAGER = 2004,
	CYCLESCAMERA_GROUP_IMAGER_BUTTONS = 2005,  // the row of buttons below the list
	CYCLESCAMERA_GROUP_COLOR = 2006,           // (0.3.0) between the Depth of Field and the Imager tab
	CYCLESCAMERA_GROUP_CUSTOM = 2007,          // (0.5.0) a group inside the Lens tab: the custom lens's script
	CYCLESCAMERA_GROUP_OVERRIDE = 2008,        // (0.5.0) a group inside the Lens tab: what the camera supplies unless overridden

	// Depth of field (Blender's camera, Depth of Field panel)
	// Checked: on, with this tab's values, whatever the render settings say. Unchecked (the
	// default, as Blender's): no depth of field for this camera, whatever its own values and the
	// render settings say.
	CYCLESCAMERA_DOF_ENABLE = 1000,
	CYCLESCAMERA_DOF_FOCUS_OBJECT = 1001,      // its distance along the camera's view axis replaces the focus distance
	CYCLESCAMERA_DOF_FOCUS_DISTANCE = 1002,    // document units
	CYCLESCAMERA_DOF_FSTOP = 1003,
	CYCLESCAMERA_DOF_BLADES = 1004,            // 0: round; fewer than 3 is round in Blender
	CYCLESCAMERA_DOF_ROTATION = 1005,          // radians
	CYCLESCAMERA_DOF_RATIO = 1006,             // anamorphic bokeh
	CYCLESCAMERA_DOF_TAKE_FOCUS = 1007,        // button (0.3.0): the camera's own focus distance into 1002
	CYCLESCAMERA_DOF_PICK_FOCUS = 1008,        // button (0.5.0): the next click in a view puts the distance to the surface there into 1002

	// Lens (Blender's camera, Lens panel)
	CYCLESCAMERA_LENS_TYPE = 1100,
		CYCLESCAMERA_LENS_TYPE_CAMERA = 0,       // the camera's own projection
		CYCLESCAMERA_LENS_TYPE_PERSPECTIVE = 1,  // the camera's focal length and sensor, whatever its projection
		CYCLESCAMERA_LENS_TYPE_ORTHOGRAPHIC = 2, // as wide as CYCLESCAMERA_LENS_ORTHO_SCALE
		CYCLESCAMERA_LENS_TYPE_PANORAMIC = 3,    // Cycles only
		CYCLESCAMERA_LENS_TYPE_CUSTOM = 4,       // (0.5.0) Blender's custom camera of an OSL script: Cycles on the CPU or with OptiX only
	CYCLESCAMERA_LENS_ORTHO_SCALE = 1101,      // width of the view, document units
	CYCLESCAMERA_LENS_PANORAMA_TYPE = 1102,
		CYCLESCAMERA_PANORAMA_EQUIRECTANGULAR = 0,
		CYCLESCAMERA_PANORAMA_EQUIANGULAR_CUBEMAP_FACE = 1,
		CYCLESCAMERA_PANORAMA_MIRRORBALL = 2,
		CYCLESCAMERA_PANORAMA_FISHEYE_EQUIDISTANT = 3,
		CYCLESCAMERA_PANORAMA_FISHEYE_EQUISOLID = 4,
		CYCLESCAMERA_PANORAMA_FISHEYE_LENS_POLYNOMIAL = 5,
		CYCLESCAMERA_PANORAMA_CENTRAL_CYLINDRICAL = 6,
	CYCLESCAMERA_LENS_FISHEYE_FOV = 1103,      // radians
	CYCLESCAMERA_LENS_FISHEYE_LENS = 1104,     // millimetres
	CYCLESCAMERA_LENS_LATITUDE_MIN = 1105,     // radians
	CYCLESCAMERA_LENS_LATITUDE_MAX = 1106,
	CYCLESCAMERA_LENS_LONGITUDE_MIN = 1107,
	CYCLESCAMERA_LENS_LONGITUDE_MAX = 1108,
	CYCLESCAMERA_LENS_POLYNOMIAL_K0 = 1109,
	CYCLESCAMERA_LENS_POLYNOMIAL_K1 = 1110,
	CYCLESCAMERA_LENS_POLYNOMIAL_K2 = 1111,
	CYCLESCAMERA_LENS_POLYNOMIAL_K3 = 1112,
	CYCLESCAMERA_LENS_POLYNOMIAL_K4 = 1113,
	CYCLESCAMERA_LENS_CYLINDER_U_MIN = 1114,   // radians
	CYCLESCAMERA_LENS_CYLINDER_U_MAX = 1115,
	CYCLESCAMERA_LENS_CYLINDER_V_MIN = 1116,   // heights on a cylinder of the radius below (Blender's numbers)
	CYCLESCAMERA_LENS_CYLINDER_V_MAX = 1117,
	CYCLESCAMERA_LENS_CYLINDER_RADIUS = 1118,
	// The custom lens (0.5.0; Blender's Lens panel with the type "Custom"): an OSL camera shader from a
	// file or typed into the tag, and values for its parameters, one "name = value" per line (a number,
	// true or false, a "text", or numbers separated by commas for a vector or colour); a parameter not
	// given keeps the script's default (scene/camera_export.cpp sends them, the bridge sets them).
	CYCLESCAMERA_LENS_CUSTOM_SOURCE = 1119,
		CYCLESCAMERA_CUSTOM_SOURCE_FILE = 0,     // Blender's "External"
		CYCLESCAMERA_CUSTOM_SOURCE_TEXT = 1,     // Blender's "Internal": the script typed into CYCLESCAMERA_LENS_CUSTOM_CODE
	CYCLESCAMERA_LENS_CUSTOM_FILE = 1120,      // an .osl file (Blender compiles it and writes the .oso beside it) or an .oso file
	CYCLESCAMERA_LENS_CUSTOM_CODE = 1121,      // text: the script
	CYCLESCAMERA_LENS_CUSTOM_PARAMETERS = 1122, // text: the parameters' values
	// What the Cinema 4D camera supplies to every lens type (0.5.0): with the switch off (the default, and a tag saved before)
	// from the camera, on from the values below, which are Blender's own settings of a camera. A type shows those Blender reads
	// for it, "As the Camera's Projection" those of the projection the camera has; a parallel one takes its width from
	// CYCLESCAMERA_LENS_ORTHO_SCALE then.
	CYCLESCAMERA_LENS_OVERRIDE = 1123,
	CYCLESCAMERA_LENS_TAKE_CAMERA = 1124,      // button: the camera's values into the ones below
	CYCLESCAMERA_LENS_UNIT = 1125,             // which of the two below counts
		CYCLESCAMERA_LENS_UNIT_MILLIMETERS = 0,
		CYCLESCAMERA_LENS_UNIT_FOV = 1,
	CYCLESCAMERA_LENS_FOCAL_LENGTH = 1126,     // millimetres
	CYCLESCAMERA_LENS_FIELD_OF_VIEW = 1127,    // radians, across the side Sensor Fit names
	CYCLESCAMERA_LENS_SENSOR_FIT = 1128,       // the side of the picture the sensor's size, the orthographic scale and a shift of 1 span
		CYCLESCAMERA_SENSOR_FIT_AUTO = 0,        // the longer one, with the sensor's width
		CYCLESCAMERA_SENSOR_FIT_HORIZONTAL = 1,
		CYCLESCAMERA_SENSOR_FIT_VERTICAL = 2,    // with the sensor's height
	CYCLESCAMERA_LENS_SENSOR_WIDTH = 1129,     // millimetres
	CYCLESCAMERA_LENS_SENSOR_HEIGHT = 1130,
	CYCLESCAMERA_LENS_SHIFT_X = 1131,          // positive moves the view right: the picture's contents go left
	CYCLESCAMERA_LENS_SHIFT_Y = 1132,          // positive moves the view up
	CYCLESCAMERA_LENS_CLIP_START = 1133,       // document units; 0 with a parallel lens: nothing is clipped, not even behind the camera
	CYCLESCAMERA_LENS_CLIP_END = 1134,

	// The Color tab (0.3.0; the four after Exposure as in the Imager of
	// OctaneRender's camera tag): the camera's base colour correction, applied to the scene-linear
	// picture before the Imager's layers and before the view transform, whatever the Imager's switch
	// says, in the order of these ids (docs/architecture.md, decision 48). 1300 to 1399 are kept for
	// it; a correction that comes later goes below the others in the order it is applied.
	// Blender's compositor applies it (scene/imager_export.cpp: the tree's first nodes; the four after
	// Exposure scene/imager_built.cpp, BuildCameraColor); a Redshift camera's own exposure multiplies
	// with the tab's. At their defaults the controls change nothing and add no node.
	CYCLESCAMERA_COLOR_EXPOSURE = 1300,        // stops: 1 doubles the picture; 0 (the default) changes nothing
	CYCLESCAMERA_COLOR_HIGHLIGHT_COMPRESSION = 1301, // 0 to 1: c, the colour times (1 - c) + c / (1 + L), L its luminance; 0 (the default) changes nothing
	CYCLESCAMERA_COLOR_GAMMA = 1302,           // 0.1 to 32: every channel above 0 to the power 1 / gamma (2.2 brightens); 1 (the default) changes nothing
	CYCLESCAMERA_COLOR_SATURATION = 1303,      // 0 to 4: L + s (c - L) per channel, at least 0; 0 grey, 1 (the default) changes nothing
	CYCLESCAMERA_COLOR_SATURATE_TO_WHITE = 1304, // 0 to 1: w, a colour whose largest channel m passes 1 moves towards (m, m, m) by w (1 - 1 / m); 0 (the default) changes nothing

	// The Imager tab: effects on the rendered picture, made by Blender's compositor, as a list of
	// layers like Cinema 4D's field lists: each layer is one effect with a name, a switch and an
	// opacity; the top layer is applied last; the selected layer's settings show below the list.
	CYCLESCAMERA_IMAGER_ENABLE = 1200,         // the tab's switch: off, the picture is the render
	// The list itself: a container that holds the layers' numbers under 0, 1, 2, ..., the top layer
	// first. A layer's number is given once and never again in the same tag (CYCLESCAMERA_IMAGER_NEXT).
	CYCLESCAMERA_IMAGER_LAYERS = 1201,
	CYCLESCAMERA_IMAGER_LIST = 1202,           // what the Attribute Manager shows of it (a view; kept in line with the layers)
	CYCLESCAMERA_IMAGER_SELECTED = 1203,       // the number of the layer whose settings show below the list
	CYCLESCAMERA_IMAGER_ADD = 1204,            // a menu: choosing an effect adds a layer of it; holds nothing. Its values (0.5.0): 1 Color Grading, 2 Bloom, 3 Glare, 4 Line Art, 5 Chromatic Aberration, 6 Vignette, 7 Grain / Noise, 8 Distortion, 9 Custom
	CYCLESCAMERA_IMAGER_REMOVE = 1205,         // buttons: they act on the selected layer
	CYCLESCAMERA_IMAGER_UP = 1206,
	CYCLESCAMERA_IMAGER_DOWN = 1207,
	CYCLESCAMERA_IMAGER_NEXT = 1208,           // the number the next new layer gets
	// Text, never stored: what the plugin's own list of layers (a custom widget) reads and writes. Reading it gives a
	// description of the layers, setting it runs a command ("select 3", "opacity 3 0.4", "move 3 0"); both formats are in
	// source/tags/imager_commands.h. It answers scripts in every version, whichever list is shown.
	CYCLESCAMERA_IMAGER_WIDGET = 1209,

	// What a layer stores lies in the tag's own container, each field under
	//     IMAGERLAYER_BASE + layer * IMAGERLAYER_STRIDE + field
	// which is also the field's parameter id (for scripts, animation tracks and takes). Layers are
	// numbered from 1 to IMAGERLAYER_MAXIMUM. This formula and the fields below are stored in scene
	// files: never change them, and never give a retired field's number to another.
	IMAGERLAYER_BASE = 0x01000000,
	IMAGERLAYER_STRIDE = 0x00010000,
	IMAGERLAYER_MAXIMUM = 32000,
		IMAGERLAYER_GROUP = 0,                   // nothing stored: the group of the layer's settings in the Attribute Manager
		IMAGERLAYER_EFFECT = 1,                  // text: Blender's own name of the effect ("Vignette"); the layer is what this names. Empty (0.5.0): a Custom layer nothing is chosen for yet
		IMAGERLAYER_SOURCE = 2,                  // where the effect comes from
			IMAGERLAYER_SOURCE_BLENDER = 0,        // a compositor node group of Blender's bundled asset library
			IMAGERLAYER_SOURCE_FILE = 1,           // (0.5.0) a compositor node group of the .blend file IMAGERLAYER_FILE, IMAGERLAYER_EFFECT its name in the file (empty until one is chosen)
			IMAGERLAYER_SOURCE_NODE = 2,           // a plain compositor node, IMAGERLAYER_EFFECT its Blender type (0.3.0: "CompositorNodeExposure")
			IMAGERLAYER_SOURCE_BUILT = 3,          // (0.3.0) an effect the plugin builds of several of Blender's nodes, IMAGERLAYER_EFFECT its name in the table ("Edges")
		IMAGERLAYER_NAME = 3,                    // text: the layer's name in the list
		IMAGERLAYER_ENABLED = 4,                 // the layer's switch
		IMAGERLAYER_OPACITY = 5,                 // 0 to 1: how much of the effect is mixed over what is below it
		IMAGERLAYER_FILE = 6,                    // (0.5.0) the .blend file of IMAGERLAYER_SOURCE_FILE
		IMAGERLAYER_INFO = 7,                    // (0.5.0) container: what a Blender said the file's groups take (its keys: source/tags/imager_file.cpp)
		IMAGERLAYER_ENGINE = 8,                  // (0.3.0) which of Blender's engines the layer applies in; a layer without it (saved before) applies in both
			IMAGERLAYER_ENGINE_BOTH = 0,
			IMAGERLAYER_ENGINE_CYCLES = 1,
			IMAGERLAYER_ENGINE_EEVEE = 2,
		// (0.5.0) The fields of a Custom layer's page that are no values of their own; 6 and 7 are stored.
		IMAGERLAYER_CHOICE = 9,                  // a menu, nothing stored: the layer's effect, as a number made from its name (1: from a .blend file); choosing another one makes a new layer in this one's place
		IMAGERLAYER_READ = 10,                   // button: asks a Blender what the .blend file holds, into IMAGERLAYER_INFO
		IMAGERLAYER_STATUS = 11,                 // text, nothing stored: how IMAGERLAYER_INFO stands to the file
		IMAGERLAYER_GROUP_CHOICE = 12,           // a menu, nothing stored: the node group of the file, as a number made from its name
		IMAGERLAYER_PANELS = 100,                // nothing stored: 100 to 199 are the groups of an effect's panels in the Attribute Manager
		// From here on the effect's settings, each under the number the table gives it
		// (tags/imager_effects_table.h, generated: 1000 + n for Blender's socket "Socket_<n>", 10000 and
		// up for a socket of another name). A menu's value is a number made from the option's name
		// (tags/imager_effects.cpp, GetImagerOptionValue), so that an option Blender adds moves nothing.
		IMAGERLAYER_SETTINGS = 1000
};

#endif // TCYCLESCAMERA_H__
