// SPDX-License-Identifier: Apache-2.0
// Several Cycles Environments in one scene, each lighting only the objects its list admits (docs/architecture.md, decision
// 78). An environment is linked by its own "Light Linking" tab or by the light list of a Cycles Object tag; it is then sent as
// an `environment` item, which the bridge makes of lights, beside the one `world`. Which environments that are is
// SceneExporter::FindLinkedEnvironments'; the item is written by ExportEnvironmentItem (environment_export.h).

#ifndef CYCLESRENDER_ENVIRONMENT_LIGHTS_H__
#define CYCLESRENDER_ENVIRONMENT_LIGHTS_H__

#include "c4d.h"

#include "environment_export.h"
#include "light_export.h"

namespace cyclesrender
{

/// The most pieces an HDRI is cut into unless the environment says otherwise, and the limits of the setting. More than 64 gained
/// little for much time (measured: 32 pieces 2.1 times the time of a world, 64 3.3 times, for nearly the same noise).
static const maxon::Int32 ENVIRONMENT_DEFAULT_PIECES = 32;
static const maxon::Int32 ENVIRONMENT_MINIMUM_PIECES = 4;
static const maxon::Int32 ENVIRONMENT_MAXIMUM_PIECES = 64;

//----------------------------------------------------------------------------------------
/// An environment of the walk that Blender's world cannot be, because it lights some objects only or lights beside another one.
//----------------------------------------------------------------------------------------
struct LinkedEnvironment
{
	maxon::Int source = 0;          ///< its place among the environments of the walk (SceneExporter::_worlds)
	maxon::Bool adds = false;       ///< it has a list or a tag names it: it lights beside the scene's environment. False for the scene's own, from which a tag keeps an object
	maxon::Bool include = false;    ///< its own list includes: it is made for these objects and not for the scene
	LightLinking linking;           ///< the items it lights (no shadow lists: every object casts its shadow in every environment)
};

/// An `environment` item Write() made that can be written again by itself (SceneExporter::WriteEnvironmentAlone).
struct WrittenEnvironment
{
	const cinema::BaseObject* object = nullptr;
	maxon::String id;
	EnvironmentRoles roles;         ///< what it asked for
	maxon::UInt64 listKey = 0;      ///< EnvironmentListKey()
	LightLinking linking;           ///< in the item ids of that export
	maxon::String images;           ///< the `image` items it read, joined
};

/// The Light Linking list of @p environment as one number: another list or mode, another number; 0 for an empty list.
maxon::UInt64 EnvironmentListKey(const cinema::BaseObject* environment, const cinema::BaseDocument* doc);

} // namespace cyclesrender

#endif // CYCLESRENDER_ENVIRONMENT_LIGHTS_H__
