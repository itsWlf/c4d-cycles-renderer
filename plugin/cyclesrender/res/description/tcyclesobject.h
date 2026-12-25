// SPDX-License-Identifier: Apache-2.0
#ifndef TCYCLESOBJECT_H__
#define TCYCLESOBJECT_H__

// Parameter IDs of the Cycles Object tag. They are stored in scene files: never renumber, and
// never reuse a retired number.
//
// Each tab has an "enable" checkbox; a tab that is not enabled changes nothing. An enabled tab
// counts for the tag's object and everything below it, until another Cycles Object tag with
// that tab enabled. Two tabs count for the tag's object alone: Instances, and Particles, which has
// no checkbox.
enum
{
	// Tabs
	CYCLESOBJECT_GROUP_VOLUME = 2000,
	CYCLESOBJECT_GROUP_VISIBILITY = 2001,
	CYCLESOBJECT_GROUP_LINKING = 2002,
	CYCLESOBJECT_GROUP_INSTANCES = 2003,
	CYCLESOBJECT_GROUP_LINEART = 2004,             // 0.3.0
	CYCLESOBJECT_GROUP_LINEART_EDGES = 2005,
	CYCLESOBJECT_GROUP_PARTICLES = 2006,           // 0.4.0
	CYCLESOBJECT_GROUP_TRACE = 2007,               // 0.5.0

	// Volume shading (objects that produce volume grids)
	CYCLESOBJECT_VOLUME_DENSITY = 1000,
	CYCLESOBJECT_VOLUME_COLOR = 1001,
	CYCLESOBJECT_VOLUME_ANISOTROPY = 1002,
	CYCLESOBJECT_VOLUME_EMISSION_STRENGTH = 1003,
	CYCLESOBJECT_VOLUME_EMISSION_COLOR = 1004,
	CYCLESOBJECT_VOLUME_BLACKBODY = 1005,
	// 1006 was a constant temperature; retired before release
	CYCLESOBJECT_VOLUME_DENSITY_GRID = 1007,
	CYCLESOBJECT_VOLUME_TEMPERATURE_GRID = 1008,
	CYCLESOBJECT_VOLUME_COLOR_GRID = 1009,
	CYCLESOBJECT_VOLUME_ENABLE = 1010,
	CYCLESOBJECT_VOLUME_TEMPERATURE = 1011,         // kelvin for a value of 1 in the fire grid
	CYCLESOBJECT_VOLUME_FIRE_MODE = 1012,           // what the fire ("temperature") grid holds
		CYCLESOBJECT_VOLUME_FIRE_MODE_AUTO = 0,       // a grid called "temperature" is one, any other is a brightness
		CYCLESOBJECT_VOLUME_FIRE_MODE_TEMPERATURE = 1,
		CYCLESOBJECT_VOLUME_FIRE_MODE_BRIGHTNESS = 2,

	// Visibility: which rays see the object (Blender's Object > Visibility panel)
	CYCLESOBJECT_VISIBILITY_ENABLE = 1100,
	CYCLESOBJECT_VISIBILITY_CAMERA = 1101,          // off = Blender's "indirect only"
	CYCLESOBJECT_VISIBILITY_DIFFUSE = 1102,
	CYCLESOBJECT_VISIBILITY_GLOSSY = 1103,
	CYCLESOBJECT_VISIBILITY_TRANSMISSION = 1104,
	CYCLESOBJECT_VISIBILITY_VOLUME_SCATTER = 1105,
	CYCLESOBJECT_VISIBILITY_SHADOW = 1106,
	CYCLESOBJECT_VISIBILITY_HOLDOUT = 1107,
	CYCLESOBJECT_VISIBILITY_SHADOW_CATCHER = 1108,

	// Light linking, from the object's side
	CYCLESOBJECT_LINKING_ENABLE = 1200,
	CYCLESOBJECT_LINKING_MODE = 1201,
		CYCLESOBJECT_LINKING_MODE_EXCLUDE = 0,        // the listed lights do not light the object
		CYCLESOBJECT_LINKING_MODE_INCLUDE = 1,        // only the listed lights do
	CYCLESOBJECT_LINKING_LIGHTS = 1202,
	// Shadow linking (0.3.0), in the same tab: which lights' shadows the object casts. While it is
	// off the object's shadows follow its light linking, as before it existed.
	CYCLESOBJECT_SHADOW_LINKING_ENABLE = 1203,
	CYCLESOBJECT_SHADOW_LINKING_MODE = 1204,        // the same values as CYCLESOBJECT_LINKING_MODE
		CYCLESOBJECT_SHADOW_LINKING_MODE_EXCLUDE = 0, // the object casts no shadow of the listed lights
		CYCLESOBJECT_SHADOW_LINKING_MODE_INCLUDE = 1, // it casts shadows of the listed lights only
	CYCLESOBJECT_SHADOW_LINKING_LIGHTS = 1205,

	// Instances on the particles of a particle group or the matrices of a Matrix object
	CYCLESOBJECT_INSTANCES_ENABLE = 1300,
	CYCLESOBJECT_INSTANCES_OBJECTS = 1301,
	CYCLESOBJECT_INSTANCES_SCALE = 1302,
	CYCLESOBJECT_INSTANCES_USE_RADIUS = 1303,       // particles: scale each copy by its particle's radius

	// Line Art (0.3.0): lines of the object and of everything below it, drawn by Blender's Grease
	// Pencil Line Art (scene/lines_export.h). The width is in document units, or in pixels of the picture
	// at the objects' distance from the camera the render looks through.
	CYCLESOBJECT_LINEART_ENABLE = 1400,
	CYCLESOBJECT_LINEART_COLOR = 1401,
	CYCLESOBJECT_LINEART_OPACITY = 1402,            // 0 to 1, shown in percent
	CYCLESOBJECT_LINEART_WIDTH = 1403,              // document units, the whole width of a line
	CYCLESOBJECT_LINEART_USE_PIXELS = 1404,
	CYCLESOBJECT_LINEART_PIXELS = 1405,             // pixels of the picture
	CYCLESOBJECT_LINEART_CONTOUR = 1410,            // Blender's "Contour": outline and folds
	CYCLESOBJECT_LINEART_CREASE = 1411,
	CYCLESOBJECT_LINEART_CREASE_ANGLE = 1412,       // radians: faces meeting at this angle or sharper make a crease
	CYCLESOBJECT_LINEART_INTERSECTION = 1413,       // where surfaces cut through each other
	CYCLESOBJECT_LINEART_MATERIAL = 1414,           // where one material meets another
	CYCLESOBJECT_LINEART_HIDDEN = 1415,             // also lines hidden behind up to this many surfaces (0: visible only)
	CYCLESOBJECT_LINEART_CAMERA_MODE = 1420,
		CYCLESOBJECT_LINEART_CAMERA_ACTIVE = 0,       // the camera the render looks through, the IPR's view included
		CYCLESOBJECT_LINEART_CAMERA_CUSTOM = 1,       // the camera linked below, whatever the render looks through
	CYCLESOBJECT_LINEART_CAMERA = 1421,

	// Particles (0.4.0): how the particles of the object the tag is on render, an X-Particles emitter's or a particle
	// group's (scene/xparticles_export.h). Unlike the other tabs it has no "enable" checkbox and is not inherited: only the
	// tag on the emitter or the group itself counts, and on an X-Particles emitter it decides before a Redshift Object tag or
	// Cycles 4D's Instance tag.
	CYCLESOBJECT_PARTICLES_SPHERES = 1500,          // on: each particle a sphere of its radius times the multiplier; off: none
	CYCLESOBJECT_PARTICLES_SIZE = 1501,             // multiplies every particle's radius

	// Trace Sets (0.5.0): what the object does not see (scene/trace_sets.h).
	CYCLESOBJECT_TRACE_ENABLE = 1600,
	CYCLESOBJECT_TRACE_MODE = 1601,
		CYCLESOBJECT_TRACE_MODE_EXCLUDE = 0,          // the listed objects do not affect the object
		CYCLESOBJECT_TRACE_MODE_INCLUDE = 1,          // only the listed objects do
	CYCLESOBJECT_TRACE_OBJECTS = 1602,              // six switches per object: reflection 1, refraction 2, GI 4, shadow (of lamps) 8, environment shadow 16, hierarchy 32
	CYCLESOBJECT_TRACE_SWITCHES = 1603,             // a line of text: the switches' names
	CYCLESOBJECT_TRACE_OSL = 1604                   // a line of text: what the mark "OSL" on a switch means
};

#endif // TCYCLESOBJECT_H__
