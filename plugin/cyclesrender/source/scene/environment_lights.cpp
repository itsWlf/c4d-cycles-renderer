// SPDX-License-Identifier: Apache-2.0
// Which Cycles Environments are linked to objects, and their `environment` items (environment_lights.h). Reading order: the
// lists (the environment's own, the Cycles Object tags'), SceneExporter::FindLinkedEnvironments, which sorts the environments
// of the walk, SceneExporter::WriteLinkedEnvironments, which writes them, then the item written alone for the IPR.

#include "c4d.h"
#include "customgui_inexclude.h"
#include "maxon/hashmap.h"

#include "ocyclesenvironment.h"
#include "tcyclesobject.h"

#include "../ids.h"
#include "../sdk_compat.h"
#include "environment_lights.h"
#include "parameters.h"
#include "scene_exporter.h"

namespace cyclesrender
{

// The objects a list of @p owner names (parameter @p id), without those that are gone.
static maxon::Result<void> ReadList(const cinema::BaseList2D* owner, maxon::Int32 id, const cinema::BaseDocument* doc, maxon::BaseArray<const cinema::BaseList2D*>& listed)
{
	iferr_scope;
	const cinema::GeData data = GetParameterData(owner, id);
	const cinema::InExcludeData* const list = data.GetCustomDataType<cinema::InExcludeData>();
	for (maxon::Int32 i = 0; list && i < list->GetObjectCount(); ++i)
	{
		if (const cinema::BaseList2D* const entry = list->ObjectFromIndex(doc, i))
		{
			listed.Append(entry) iferr_return;
		}
	}
	return maxon::OK;
}

maxon::UInt64 EnvironmentListKey(const cinema::BaseObject* environment, const cinema::BaseDocument* doc)
{
	maxon::BaseArray<const cinema::BaseList2D*> listed;
	iferr (ReadList(environment, CYCLESENV_LINKING_LIST, doc, listed))
		return 0;
	if (listed.IsEmpty())
		return 0;       // an empty list says nothing, whatever its mode
	const maxon::Int32 mode = GetIntParameter(environment, CYCLESENV_LINKING_MODE, CYCLESENV_LINKING_MODE_EXCLUDE);
	maxon::UInt64 key = HashBytes(reinterpret_cast<const maxon::Char*>(&mode), SIZEOF(mode), 1);
	for (const cinema::BaseList2D* const entry : listed)
		key = HashBytes(reinterpret_cast<const maxon::Char*>(&entry), SIZEOF(entry), key);
	return key;
}

// The light list of a Cycles Object tag as far as it is about environments: an exclude list keeps those it names from the object,
// an include list that names one keeps every other. A list that names none says nothing about them, so that a list of lights from
// before environments could be in it means what it meant.
struct TagEnvironments
{
	maxon::Bool include = false;
	maxon::Bool any = false;
	maxon::BaseArray<const cinema::BaseList2D*> listed;

	maxon::Bool Keeps(const cinema::BaseObject* environment) const { return any && include != listed.Contains(environment); }
};

static maxon::Result<const TagEnvironments*> ReadTag(const cinema::BaseTag* tag, const cinema::BaseDocument* doc,
	maxon::HashMap<const cinema::BaseTag*, TagEnvironments>& known)
{
	iferr_scope;
	if (const TagEnvironments* const found = known.FindValue(tag))
		return found;
	TagEnvironments added;
	added.include = GetIntParameter(tag, CYCLESOBJECT_LINKING_MODE, CYCLESOBJECT_LINKING_MODE_EXCLUDE) == CYCLESOBJECT_LINKING_MODE_INCLUDE;
	ReadList(tag, CYCLESOBJECT_LINKING_LIGHTS, doc, added.listed) iferr_return;
	for (const cinema::BaseList2D* const entry : added.listed)
		added.any = added.any || entry->GetType() == ID_ENVIRONMENT_OBJECT;
	known.Insert(tag, std::move(added)) iferr_return;
	return static_cast<const TagEnvironments*>(known.FindValue(tag));
}

maxon::Result<void> SceneExporter::FindLinkedEnvironments(const maxon::BaseArray<maxon::String>& itemIds, maxon::BaseArray<LinkedEnvironment>& linked, maxon::Bool& tagIncludes) const
{
	iferr_scope;
	linked.Reset();
	tagIncludes = false;

	// What the Cycles Object tags say, per item (the tags of a generator's clones are tags of their own).
	maxon::HashMap<const cinema::BaseTag*, TagEnvironments> tags;
	const auto speaks = [&](maxon::Int index) -> maxon::Result<const TagEnvironments*>
	{
		iferr_scope;
		const Leaf& leaf = _leaves[index];
		if (!leaf.linkTag || leaf.kind == LEAF::LIGHT || index >= itemIds.GetCount() || itemIds[index].IsEmpty())
			return static_cast<const TagEnvironments*>(nullptr);
		const TagEnvironments* const tag = ReadTag(leaf.linkTag, _doc, tags) iferr_return;
		return tag->any ? tag : nullptr;
	};

	// The highest environment without a list that no tag names is the scene's, as before there were lists: whatever kind it is, it
	// stays Blender's world unless a tag keeps it from an object.
	maxon::Bool scene = false;
	for (maxon::Int position = 0; position < _worlds.GetCount(); ++position)
	{
		const WorldSource& source = _worlds[position];
		if (!source.roles.lighting)
			continue;
		LinkedEnvironment environment;
		environment.source = position;
		maxon::BaseArray<const cinema::BaseList2D*> listed;
		maxon::BaseArray<maxon::String> kept;
		maxon::HashSet<maxon::String> known;
		if (source.kind == WORLDPART::ENVIRONMENT)
		{
			ReadList(source.object, CYCLESENV_LINKING_LIST, _doc, listed) iferr_return;
			environment.adds = !listed.IsEmpty();
			for (maxon::Int index = 0; index < _leaves.GetCount(); ++index)
			{
				const TagEnvironments* const tag = speaks(index) iferr_return;
				if (!tag)
					continue;
				tagIncludes = tagIncludes || tag->include;
				environment.adds = environment.adds || tag->listed.Contains(source.object);
				if (tag->Keeps(source.object) && !known.Contains(itemIds[index]))
				{
					known.Insert(itemIds[index]) iferr_return;
					kept.Append(itemIds[index]) iferr_return;
				}
			}
		}
		if (!environment.adds)
		{
			if (scene)
				continue;
			scene = true;
			if (kept.IsEmpty())
				continue;
		}
		environment.include = !listed.IsEmpty() && GetIntParameter(source.object, CYCLESENV_LINKING_MODE, CYCLESENV_LINKING_MODE_EXCLUDE) == CYCLESENV_LINKING_MODE_INCLUDE;
		// A listed object counts with everything below it, as in a light's list.
		maxon::BaseArray<maxon::String> listedItems;
		known.Reset();
		for (maxon::Int index = 0; index < _leaves.GetCount() && !listed.IsEmpty(); ++index)
		{
			if (_leaves[index].kind == LEAF::LIGHT || index >= itemIds.GetCount() || itemIds[index].IsEmpty() || known.Contains(itemIds[index]))
				continue;
			for (const cinema::BaseObject* op = _leaves[index].ownerObject; op; op = op->GetUp())
			{
				if (!listed.Contains(op))
					continue;
				known.Insert(itemIds[index]) iferr_return;
				listedItems.Append(itemIds[index]) iferr_return;
				break;
			}
		}
		CombineLinking(environment.include, listedItems, kept, environment.linking.include, environment.linking.itemIds) iferr_return;
		environment.linking.lightLinked = environment.include || !environment.linking.itemIds.IsEmpty();
		linked.Append(std::move(environment)) iferr_return;
	}

	// Without another environment for the whole scene, the highest that is kept from nothing can be Blender's world as well: the same
	// light, with less noise and time than as lights (measured: docs/reference/blender.md, "Linked environments").
	for (maxon::Int i = 0; i < linked.GetCount() && !scene; ++i)
	{
		if (linked[i].linking.lightLinked)
			continue;
		linked.Erase(i) iferr_return;
		scene = true;
	}
	return maxon::OK;
}

maxon::Bool SceneExporter::TakeLinkedRoles(SceneWriter& writer, const maxon::BaseArray<LinkedEnvironment>& linked, maxon::BaseArray<EnvironmentRoles>& roles) const
{
	maxon::Bool ordinary = true;
	for (const LinkedEnvironment& environment : linked)
	{
		const maxon::String name = _worlds[environment.source].object->GetName();
		EnvironmentRoles& role = roles[environment.source];
		if (!_settings.LinksEnvironments() && _settings.eeveeEnvironments == EEVEEENVIRONMENTS::OFF)
		{
			writer.Warn(FormatString("Environment \"@\": it lights only some objects (its Light Linking list, or a Cycles Object tag's), for which Eevee needs a render of its own; "
				"\"One Render per Linked Environment\" is off in the Render Settings, so every object is lit by the scene's environment alone.", name));
		}
		else if (!_settings.LinksEnvironments())
		{
			writer.Warn(FormatString("Environment \"@\": it lights only some objects (its Light Linking list, or a Cycles Object tag's), which Eevee cannot do; every object is lit by the "
				"scene's environment alone.", name));
		}
		else
		{
			role.lighting = false;
			// (The scene's own environment became lights: the ones below it stay unused, as they were.)
			ordinary = ordinary && environment.adds;
		}
		if (!environment.include)
			continue;
		if (role.fog)
			writer.Warn(FormatString("Environment \"@\": its World Fog is not used: the fog fills the whole world, and the environment is for the objects of its list only.", name));
		role = EnvironmentRoles();
	}
	return ordinary;
}

maxon::Result<void> SceneExporter::WriteLinkedEnvironments(MaterialExporter& materials, const maxon::BaseArray<LinkedEnvironment>& linked)
{
	iferr_scope;
	SceneWriter& writer = materials.GetWriter();
	_writtenEnvironments.Reset();
	maxon::String names;
	maxon::Int count = 0;
	for (const LinkedEnvironment& environment : linked)
	{
		const WorldSource& source = _worlds[environment.source];
		// Which objects it lights changes when items come or go (IprController::SyncAlone).
		_lightLinking = true;
		const maxon::Bool lights = !environment.linking.include || !environment.linking.itemIds.IsEmpty();
		WrittenEnvironment written;
		written.object = source.object;
		written.id = maxon::String("environment_") + maxon::String::HexToString(source.key, false);
		if (lights)
		{
			ExportEnvironmentItem(materials, source.object, source.mg, written.id, environment.linking, _settings.worldColor, _settings.worldStrength, written.images) iferr_return;
			writer.NameItem(source.object->GetName());
			names += FormatString(names.IsEmpty() ? "\"@\""_s : ", \"@\""_s, source.object->GetName());
			++count;
		}
		else
		{
			writer.Warn(FormatString("Environment \"@\": its Light Linking list includes no object that renders and takes its light; it lights nothing.", source.object->GetName()));
		}
		if (lights && source.own && GetIntParameter(source.object, CYCLESENV_TYPE, CYCLESENV_TYPE_SKY) != CYCLESENV_TYPE_MATERIAL)
		{
			written.roles = source.roles;
			written.listKey = EnvironmentListKey(source.object, _doc);
			written.linking.lightLinked = environment.linking.lightLinked;
			written.linking.include = environment.linking.include;
			written.linking.itemIds.CopyFrom(environment.linking.itemIds) iferr_return;
			_writtenEnvironments.Append(std::move(written)) iferr_return;
		}
		else
		{
			NoteFixed(source.owner) iferr_return;
		}
	}
	if (_settings.eevee && count > 0)
	{
		writer.Warn(FormatString("Eevee: the environments that light only some objects (@) are rendered one after the other and added, @ renders for each frame (\"One Render per Linked "
			"Environment\" in the Render Settings). Objects of different lists see each other black in reflections.", names, count + 1));
	}
	return maxon::OK;
}

maxon::Result<maxon::Bool> SceneExporter::WriteEnvironmentAlone(SceneWriter& writer, cinema::BaseDocument* doc, const ExportSettings& settings,
	const cinema::BaseObject* environment, const WrittenEnvironment& written)
{
	iferr_scope;
	if (!doc)
		return maxon::NullptrError(MAXON_SOURCE_LOCATION);
	if (!environment || GetEnvironmentRoles(environment) != written.roles || EnvironmentListKey(environment, doc) != written.listKey ||
		GetIntParameter(environment, CYCLESENV_TYPE, CYCLESENV_TYPE_SKY) == CYCLESENV_TYPE_MATERIAL)
		return false;
	MaterialExporter materials(writer, doc, settings.bakeResolution);
	materials.SetBlenderVersion(settings.blenderVersion, settings.blenderVersionText);
	materials.SetEevee(settings.eevee);
	maxon::String images;
	ExportEnvironmentItem(materials, environment, WalkMatrix(environment), written.id, written.linking, settings.worldColor, settings.worldStrength, images) iferr_return;
	// Another image read: what Blender holds of the old one is to go.
	return images == written.images;
}

} // namespace cyclesrender
