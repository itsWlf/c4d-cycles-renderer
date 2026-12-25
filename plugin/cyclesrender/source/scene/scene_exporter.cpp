// SPDX-License-Identifier: Apache-2.0
// The scene walk, and the writing of what it found (scene_exporter.h).
//
// Two passes. Collect() walks the object tree once (Walk) and records every "leaf", a thing
// that renders, together with what it inherited from the objects above it: visibility,
// texture tags, the Cycles Object tag, MoGraph colours. Write() then turns the leaves into
// scene items: it works out the materials per polygon (Resolve), groups equal copies into
// instancers, and writes the lights last, because their include and exclude lists name the
// items the other leaves became.

#include <cstdio>

#include "c4d.h"
#include "c4d_baseeffectordata.h"
#include "ddoc.h"
#include "lib_instanceobject.h"
#include "lib_particlegroupobject.h"
#include "maxon/hashmap.h"
#include "oinstance.h"
#include "oenvironment.h"
#include "olight.h"
#include "orslight.h"
#include "drsfile.h"
#include "customgui_inexclude.h"
#include "ocyclesenvironment.h"
#include "ocyclesfog.h"
#include "ocyclesproxy.h"
#include "ocycleslight.h"
#include "tcycleslight.h"
#include "tcompositing.h"
#include "tcyclesobject.h"
#include "ttexture.h"

#include "../ids.h"
#include "../lights/light_tag.h"
#include "../materials/cycles_node_material.h"
#include "../materials/material_export.h"
#include "../materials/redshift_material.h"
#include "../objects/scatter_object.h"
#include "../tags/object_tag.h"
#include "../sdk_compat.h"
#include "../session/blender_install.h"
#include "camera_export.h"
#include "curves_export.h"
#include "lib_hair.h"
#include "environment_export.h"
#include "redshift_sky.h"
#include "fog_export.h"
#include "imager_export.h"
#include "light_export.h"
#include "lines_export.h"
#include "mesh_export.h"
#include "cycles4d_ids.h"
#include "cycles4d_lights.h"
#include "cycles4d_tags.h"
#include "octane_environment.h"
#include "octane_ids.h"
#include "octane_light.h"
#include "octane_notes.h"
#include "octane_object.h"
#include "octane_scatter.h"
#include "octane_splat.h"
#include "octane_volume.h"
#include "parameters.h"
#include "redshift_ids.h"
#include "scene_exporter.h"
#include "trace_sets.h"
#include "volume_export.h"
#include "xparticles_ids.h"
#include "xparticles_reader.h"

// The renderer's development setting (videopost/cycles_videopost.cpp): with it the time an X-Particles emitter's particles took
// to read is said in the console, with the thread (WriteXParticles), for tests and measurements.
extern maxon::Bool g_cyclesRenderLogCalls;

namespace cyclesrender
{

// The switches per object in the list of a Cinema 4D light (LIGHT_EXCLUSION_LIST: four, all on for a new entry, olight.res).
static const maxon::Int32 LIGHT_LIST_SWITCHES = 15;

// A clone is matched to MoGraph's data by its position when the cache does not list the
// clones one by one; positions closer than this (document units) are the same.
static const maxon::Float64 CLONE_MATCH_DISTANCE = 1e-4;

// Item ids must stay the same from one export to the next, or delta sync would send
// everything again. Objects of the document have a persistent GUID; what a generator produces
// is identified by its generator and its place in the generated hierarchy.
static maxon::UInt64 MixKeys(maxon::UInt64 a, maxon::UInt64 b)
{
	maxon::UInt64 hash = (a ^ (b + 0x9E3779B97F4A7C15ull + (a << 6) + (a >> 2))) * 0xFF51AFD7ED558CCDull;
	return hash ^ (hash >> 33);
}

// The key an object of the document is walked under: what names its items from one export to the next.
// Its GUID, which stays while the object does; but a particle group's GUID is another at every frame of
// its simulation (measured, Cinema 4D 2027: docs/reference/c4d-sdk.md, "Instances and MoGraph"), which gave everything
// instanced on its particles new ids, and so new meshes and instancers in Blender, at every frame. Its
// marker stays, so that is hashed instead.
static maxon::UInt64 ObjectKey(const cinema::BaseObject* op)
{
	if (op->GetType() != Ofpgroup)
		return op->GetGUID();
	void* data = nullptr;
	maxon::Int32 size = 0;
	op->GetMarker().GetMemory(data, size);
	if (!data || size <= 0)
		return op->GetGUID();
	return HashBytes(static_cast<const maxon::Char*>(data), size, 0x70617274);
}

// What of @p visibility the item of a leaf says, as one number: equal for two leaves that are seen the same way.
static maxon::UInt64 VisibilityKey(const ObjectVisibility& visibility)
{
	const maxon::Bool switches[] = { visibility.camera, visibility.shadow, visibility.diffuse, visibility.glossy, visibility.transmission,
		visibility.volumeScatter, visibility.holdout, visibility.shadowCatcher };
	maxon::UInt64 key = maxon::UInt64(maxon::UInt32(visibility.passIndex));
	for (const maxon::Bool value : switches)
		key = key * 2 + (value ? 1 : 0);
	return key;
}

// What a light or shadow list of a Cycles Object tag says (its mode @p modeId, its lights @p listId), as one number; 0 without a
// tag. By content and not by the tag's address: every clone of a generator carries a tag of its own.
static maxon::UInt64 LinkingKey(const cinema::BaseDocument* doc, const cinema::BaseTag* tag, maxon::Int32 modeId, maxon::Int32 listId)
{
	if (!tag)
		return 0;
	maxon::UInt64 key = MixKeys(1, maxon::UInt64(GetIntParameter(tag, modeId, CYCLESOBJECT_LINKING_MODE_EXCLUDE)));
	const cinema::GeData data = GetParameterData(tag, listId);
	if (const cinema::InExcludeData* const lights = data.GetCustomDataType<cinema::InExcludeData>())
	{
		for (maxon::Int32 i = 0; i < lights->GetObjectCount(); ++i)
			key = MixKeys(key, maxon::UInt64(reinterpret_cast<maxon::UInt>(lights->ObjectFromIndex(doc, i))));
	}
	return key;
}

static maxon::String KeyId(const maxon::Char* prefix, maxon::UInt64 key)
{
	return maxon::String(prefix) + maxon::String::HexToString(key, false);
}

maxon::String NamedObjectId(const cinema::BaseObject* op)
{
	return KeyId("empty_", ObjectKey(op));
}

// A path of names joined by "/" ("Cloner/Null/Cube 0").
static maxon::String JoinPath(const maxon::String& parent, const maxon::String& name)
{
	if (name.IsEmpty())
		return parent;
	return parent.IsEmpty() ? name : parent + "/"_s + name;
}

// The names from the top of @p op's tree down to @p op.
static maxon::String TreePath(const cinema::BaseObject* op)
{
	maxon::String path;
	for (; op; op = op->GetUp())
		path = path.IsEmpty() ? maxon::String(op->GetName()) : maxon::String(op->GetName()) + "/"_s + path;
	return path;
}

// The name key of Redshift's random nodes: a number in 0..1 (24 bits, exact in a float) from a
// path, by FNV-1a over its UTF-8 bytes, the same in every session and Cinema 4D version. Equal
// paths give equal keys, as Redshift's own (other) hash does.
static maxon::Float64 NameKey(const maxon::String& path)
{
	maxon::UInt32 hash = 2166136261u;
	iferr (const maxon::BaseArray<maxon::Char> bytes = path.GetCString())
		return 0.0;
	for (const maxon::Char c : bytes)
	{
		if (c == 0)
			break;
		hash = (hash ^ maxon::UInt32(maxon::UChar(c))) * 16777619u;
	}
	return maxon::Float64(hash >> 8) / 16777216.0;
}

static maxon::String VectorText(const cinema::Vector& v)
{
	// Rounded to whole units, and -0 avoided, so listings compare as text.
	const maxon::Int64 x = maxon::Int64(maxon::Floor(v.x + 0.5));
	const maxon::Int64 y = maxon::Int64(maxon::Floor(v.y + 0.5));
	const maxon::Int64 z = maxon::Int64(maxon::Floor(v.z + 0.5));
	return FormatString("(@, @, @)", x, y, z);
}

// MoGraph's colour and position of every visible clone of a generator such as the Cloner.
static maxon::Result<maxon::Bool> ReadCloneColors(cinema::BaseObject* op, maxon::BaseArray<cinema::Vector>& colors, maxon::BaseArray<cinema::Vector>& offsets,
	maxon::BaseArray<maxon::Int32>& indices)
{
	iferr_scope;

	cinema::BaseTag* const tag = op->GetTag(ID_MOTAGDATA);
	if (!tag)
		return false;
	cinema::GetMoDataMessage message;
	if (!tag->Message(MSG_GET_MODATA, &message) || !message.modata)
		return false;

	cinema::MoData* const data = message.modata;
	const maxon::Int count = data->GetCount();
	const cinema::MDArray<cinema::Vector> colorArray = data->GetVectorArray(cinema::MODATA_COLOR);
	const cinema::MDArray<cinema::Matrix> matrixArray = data->GetMatrixArray(cinema::MODATA_MATRIX);
	const cinema::MDArray<maxon::Int32> flagArray = data->GetLongArray(cinema::MODATA_FLAGS);
	for (maxon::Int i = 0; i < count; ++i)
	{
		const maxon::Int32 flags = flagArray[i];
		if (!(flags & MOGENFLAG_CLONE_ON) || (flags & MOGENFLAG_DISABLE))
			continue;
		colors.Append(colorArray[i]) iferr_return;
		offsets.Append(matrixArray[i].off) iferr_return;
		indices.Append(maxon::Int32(i)) iferr_return;
	}
	return !colors.IsEmpty();
}

// The frame is rendered by an Eevee that shows no light to the camera (ExportLight).
static maxon::Bool EeveeHidesLights(const ExportSettings& settings)
{
	return settings.eevee && settings.blenderVersion != 0 && settings.blenderVersion < EEVEE_LIGHT_VISIBLE_VERSION;
}

maxon::Result<maxon::Bool> SceneExporter::WriteLightAlone(SceneWriter& writer, cinema::BaseDocument* doc, const ExportSettings& settings,
	const cinema::BaseObject* light, const maxon::String& id, const LightLinking* linking)
{
	if (!doc || !light)
		return maxon::NullptrError(MAXON_SOURCE_LOCATION);

	// Its place as the walk forms it, so that the numbers agree to the last bit.
	const DocumentColors colors(doc);
	return ExportLight(writer, Coords::FromDocument(doc), colors, light, WalkMatrix(light), id, settings.lightMultiplier, linking, EeveeHidesLights(settings),
		settings.eevee, settings.cycles4dLights && IsSetUpForCycles4D(doc));
}

maxon::Result<maxon::Bool> SceneExporter::WriteWorldAlone(SceneWriter& writer, cinema::BaseDocument* doc, const ExportSettings& settings,
	const cinema::BaseObject* const environments[3], const WrittenWorld& written)
{
	iferr_scope;
	if (!doc)
		return maxon::NullptrError(MAXON_SOURCE_LOCATION);
	WorldPart parts[3];
	for (maxon::Int role = 0; role < 3; ++role)
	{
		if (!written.objects[role])
			continue;
		// Gone, or asking for other roles than then (switched off, a box ticked or not): which environment
		// fills which role is the whole export's to say.
		// (So is who it lights, once it has a list or another one.)
		if (!environments[role] || GetEnvironmentRoles(environments[role]) != written.roles[role] || EnvironmentListKey(environments[role], doc) != written.listKeys[role])
			return false;
		parts[role].kind = WORLDPART::ENVIRONMENT;
		parts[role].object = environments[role];
		parts[role].mg = WalkMatrix(environments[role]);
	}
	MaterialExporter materials(writer, doc, settings.bakeResolution);
	materials.SetBlenderVersion(settings.blenderVersion, settings.blenderVersionText);
	materials.SetEevee(settings.eevee);
	maxon::String read;
	ExportWorldItem(materials, parts[0], parts[1], parts[2], maxon::Block<const WorldPart>(), settings.worldColor, settings.worldStrength, &read, settings.lightMultiplier,
		written.backgroundOnly) iferr_return;
	// Another image read (another type, file or colour space): what Blender holds of the old one is to go.
	return read == written.images;
}

cinema::Matrix SceneExporter::WalkMatrix(const cinema::BaseObject* op)
{
	// The same product, in the same order, as Collect() and Walk() form on the way down: Collect() starts
	// each top object with its GetMl(), and Walk() hands every child `mg * child->GetMl()`.
	const cinema::BaseObject* const up = op->GetUp();
	return up ? WalkMatrix(up) * op->GetMl() : op->GetMl();
}

SceneExporter::SceneExporter(cinema::BaseDocument* doc, const ExportSettings& settings)
	: _doc(doc), _colors(doc), _settings(settings), _coords(Coords::FromDocument(doc)), _elements(Coords::FromDocument(doc))
{
}

SceneExporter::~SceneExporter()
{
	if (_ocio)
		DeleteObj(_ocio);
	for (maxon::BaseArray<cinema::Matrix>*& matrices : _ownedMatrices)
		DeleteObj(matrices);
	for (maxon::BaseArray<maxon::Color64>*& colors : _ownedColors)
		DeleteObj(colors);
	for (maxon::BaseArray<maxon::Int32>*& indices : _ownedIndices)
		DeleteObj(indices);
	for (ParticleTable*& table : _tables)
		DeleteObj(table);
}

maxon::Result<void> SceneExporter::Collect()
{
	iferr_scope;

	if (!_doc)
		return maxon::NullptrError(MAXON_SOURCE_LOCATION);

	for (cinema::BaseObject* op = _doc->GetFirstObject(); op; op = op->GetNext())
	{
		Walk(op, op->GetMl(), Inherited(), maxon::String(), false, ObjectKey(op), false) iferr_return;
	}
	_camera = _settings.camera ? _settings.camera : FindRenderCamera(_doc);
	// What of Octane's the camera and the render settings hold and is not translated (0.4.0).
	NoteOctaneScene(_doc, _camera, _notes) iferr_return;
	// What of Cycles 4D the walk met and is not translated, its camera tag on the render camera and its render settings (0.4.0;
	// what "Lights and World" and "Camera and Object Tags" translate is named only with those switches off).
	_cycles4d.Append(_doc, _camera, _settings.cycles4dLights, _settings.cycles4dTags, _notes) iferr_return;
	// A bare X-Particles emitter that a Generator, Sprite, Trail or Planar Mesher object links renders what is made of its
	// particles, not them (0.4.0): known only now that every object is noted.
	for (maxon::Int index = _leaves.GetCount() - 1; index >= 0; --index)
	{
		const Leaf& leaf = _leaves[index];
		if (leaf.kind == LEAF::XPARTICLES && GetEmitterSpheres(leaf.object) == EMITTER_SPHERES::BARE && _xparticles.IsLinked(leaf.object))
		{
			_leaves.Erase(index) iferr_return;
		}
		else if (leaf.kind == LEAF::XPARTICLES)
		{
			NoteVisibility("Emitter"_s, leaf.object, leaf.visibility) iferr_return;
		}
	}
	// What of X-Particles is not translated, once per kind (0.4.0).
	_xparticles.Append(_notes) iferr_return;
	return maxon::OK;
}

maxon::Result<void> SceneExporter::CollectOwners(const maxon::BaseArray<const cinema::BaseObject*>& owners)
{
	iferr_scope;

	if (!_doc || !_settings.materials)
		return maxon::NullptrError(MAXON_SOURCE_LOCATION);
	_partial = true;
	for (const cinema::BaseObject* const owner : owners)
	{
		_only.Insert(owner) iferr_return;
		for (const cinema::BaseObject* up = owner->GetUp(); up; up = up->GetUp())
		{
			_onlyAbove.Insert(up) iferr_return;
		}
	}
	// The same walk from the top, so that every object gets what it inherits, and its matrix as the
	// product a whole export forms; Walk() leaves out what the other objects show.
	for (cinema::BaseObject* op = _doc->GetFirstObject(); op; op = op->GetNext())
	{
		if (!_only.Contains(op) && !_onlyAbove.Contains(op))
			continue;
		Walk(op, op->GetMl(), Inherited(), maxon::String(), false, ObjectKey(op), false) iferr_return;
	}
	return maxon::OK;
}

maxon::Result<void> SceneExporter::GetMotionSample(MotionSample& sample) const
{
	iferr_scope;

	// The points are kept once per polygon object: a thousand render instances of one show the same ones.
	maxon::HashMap<const cinema::BaseObject*, maxon::UInt64> stored;
	for (const Leaf& leaf : _leaves)
	{
		// A fog's box only moves: its matrix is all it needs.
		if (leaf.kind == LEAF::FOG)
		{
			sample.matrices.Insert(leaf.key, leaf.mg) iferr_return;
			continue;
		}
		if (leaf.kind != LEAF::MESH)
			continue;
		sample.matrices.Insert(leaf.key, leaf.mg) iferr_return;
		const cinema::BaseObject* const shown = leaf.object;
		if (const auto* const known = stored.Find(shown))
		{
			sample.pointsKeys.Insert(leaf.key, known->GetValue()) iferr_return;
			continue;
		}
		const cinema::PolygonObject* const mesh = static_cast<const cinema::PolygonObject*>(leaf.object);
		const cinema::Vector* const points = mesh->GetPointR();
		const maxon::Int32 count = mesh->GetPointCount();
		if (!points || count <= 0)
			continue;
		maxon::BaseArray<cinema::Vector32> copy;
		copy.Resize(count) iferr_return;
		for (maxon::Int32 i = 0; i < count; ++i)
			copy[i] = cinema::Vector32(points[i]);
		sample.points.Insert(leaf.key, std::move(copy)) iferr_return;
		sample.pointsKeys.Insert(leaf.key, leaf.key) iferr_return;
		stored.Insert(shown, leaf.key) iferr_return;
	}
	if (_camera)
	{
		sample.hasCamera = true;
		sample.camera = CameraValues::Read(_camera).mg;	// the view's axes, as ExportCamera uses them
	}
	return maxon::OK;
}

maxon::Result<maxon::Int> SceneExporter::ExtendStack(maxon::Int parent, cinema::BaseObject* op)
{
	iferr_scope;

	TextureStack own;
	for (cinema::BaseTag* tag = op->GetFirstTag(); tag; tag = tag->GetNext())
	{
		if (!tag->IsInstanceOf(Ttexture))
			continue;
		cinema::BaseMaterial* const material = static_cast<cinema::TextureTag*>(tag)->GetMaterial();
		if (!material)
			continue;
		TextureEntry entry;
		entry.material = material;
		entry.restriction = GetStringParameter(tag, TEXTURETAG_RESTRICTION);
		entry.tag = tag;
		own.Append(std::move(entry)) iferr_return;
	}
	if (own.IsEmpty())
		return parent;

	TextureStack stack;
	if (parent != NOTOK)
	{
		stack.CopyFrom(_stacks[parent]) iferr_return;
	}
	stack.AppendAll(own) iferr_return;
	_stacks.Append(std::move(stack)) iferr_return;
	return _stacks.GetCount() - 1;
}

cinema::BaseMaterial* SceneExporter::GetStackMaterial(maxon::Int stack) const
{
	if (stack == NOTOK)
		return nullptr;
	// The last tag that is not restricted to a selection covers the whole object.
	const TextureStack& entries = _stacks[stack];
	for (maxon::Int i = entries.GetCount() - 1; i >= 0; --i)
	{
		if (entries[i].restriction.IsEmpty())
			return entries[i].material;
	}
	return nullptr;
}

// Whether a volume object (which the walk renders) is among @p op, the objects after it and below them. (Redshift's
// Volume object has a cache, measured in 2027 without a file; what it holds with one was not looked at.)
static maxon::Bool HoldsVolume(const cinema::BaseObject* op)
{
	for (; op; op = op->GetNext())
	{
		if (op->GetType() == Ovolume || HoldsVolume(op->GetDown()))
			return true;
	}
	return false;
}

maxon::Result<void> SceneExporter::AddWorldSource(WORLDPART kind, cinema::BaseObject* op, const cinema::Matrix& mg, const Inherited& inherited)
{
	iferr_scope;
	WorldSource source;
	source.kind = kind;
	// Cinema 4D's Environment object gives the world's fog only (0.3.0), as a Cycles Environment's World Fog.
	source.roles.camera = kind != WORLDPART::FOG;
	source.roles.lighting = kind == WORLDPART::SKY;
	source.roles.fog = kind == WORLDPART::FOG;
	// A Redshift dome light or Sun & Sky: the roles its ray contributions give it (0.3.0; before, both).
	if (kind == WORLDPART::DOME)
		source.roles = GetDomeRoles(op);
	// A Sky with Octane's Environment tag: a primary environment for both, a visible one for the camera (0.4.0).
	if (kind == WORLDPART::OCTANE)
		source.roles = GetOctaneEnvironmentRoles(op);
	// Cycles 4D's sky and environment (0.4.0): they light the scene, and the camera sees them while their Camera ray visibility is on.
	if (kind == WORLDPART::CYCLES4D)
	{
		source.roles.camera = GetBoolParameter(op, CYCLES4D_SKY_VISIBLE_CAMERA, true);
		source.roles.lighting = true;
	}
	source.object = op;
	source.mg = mg;
	source.material = GetStackMaterial(inherited.stack);
	source.owner = inherited.ownerObject;
	_worlds.Append(std::move(source)) iferr_return;
	NoteFixed(inherited.ownerObject) iferr_return;
	return maxon::OK;
}

maxon::Result<void> SceneExporter::AddEnvironmentSource(cinema::BaseObject* op, const cinema::Matrix& mg, const Inherited& inherited, maxon::UInt64 key, maxon::Bool own)
{
	iferr_scope;
	WorldSource source;
	source.kind = WORLDPART::ENVIRONMENT;
	source.roles = GetEnvironmentRoles(op);
	source.object = op;
	source.mg = mg;
	source.owner = inherited.ownerObject;
	source.own = own;
	source.key = key;
	_worlds.Append(std::move(source)) iferr_return;
	return maxon::OK;
}

// The .vdb file a Redshift Volume object names, as a path that exists; empty without one.
static cinema::Filename RedshiftVolumeFile(const cinema::BaseObject* op, const cinema::BaseDocument* doc)
{
	cinema::GeData data;
	if (!op->GetParameter(CreateDescID(cinema::DescLevel(REDSHIFT_VOLUME_FILE, REDSHIFT_FILE_TYPE, 0), cinema::DescLevel(REDSHIFT_FILE_PATH, cinema::DTYPE_STRING, 0)),
		data, cinema::DESCFLAGS_GET::NONE) || data.GetType() != cinema::DA_STRING || data.GetString().IsEmpty())
	{
		return cinema::Filename();
	}
	maxon::String text = data.GetString();
	if (text.StartsWith("file:///"_s))
		text = text.GetPart(8, text.GetLength() - 8);
	const cinema::Filename file(text);
	if (cinema::GeFExist(file))
		return file;
	// A name relative to the document's folder.
	if (doc)
	{
		const cinema::Filename beside = doc->GetDocumentPath() + file;
		if (cinema::GeFExist(beside))
			return beside;
	}
	return cinema::Filename();
}

void SceneExporter::TakeTags(Leaf& leaf, const Inherited& inherited)
{
	leaf.linkTag = inherited.linkTag;
	leaf.shadowLinkTag = inherited.shadowLinkTag;
	leaf.trace = inherited.trace;
}

maxon::Result<void> SceneExporter::AddVolumeLeaf(cinema::BaseObject* op, const cinema::Matrix& mg, const Inherited& inherited, const maxon::String& path,
	maxon::UInt64 key)
{
	iferr_scope;
	Leaf leaf;
	leaf.kind = LEAF::VOLUME;
	leaf.object = op;
	// A volume object's own matrix is its grid's transform (voxel size and position), which a .vdb file holds as well: what
	// counts is where the object's parent is (volume_export.h). Redshift's Volume object (0.3.0) places the file it
	// loads itself: its own matrix (RedshiftVolumeFile; its material is read in WriteVolumes).
	leaf.mg = op->GetType() == Ovolume ? mg * ~op->GetMl() : mg;
	leaf.path = path;
	leaf.key = key;
	leaf.owner = inherited.owner;
	leaf.ownerObject = inherited.ownerObject;
	leaf.lineTag = inherited.lineTag;
	leaf.lineKey = inherited.lineKey;
	leaf.volumeSet = op->GetType() == Ovolume ? inherited.volumeSet : nullptr;
	leaf.stack = inherited.stack;
	TakeTags(leaf, inherited);
	_leaves.Append(std::move(leaf)) iferr_return;
	// (By the name of the object of the document: a grid in a cache has a name of its own.)
	return NoteVisibility("Volume"_s, inherited.ownerObject ? inherited.ownerObject : op, inherited.visibility);
}

maxon::Result<void> SceneExporter::NoteVisibility(const maxon::String& kind, const cinema::BaseObject* op, const Visibility& visibility)
{
	iferr_scope;
	if (visibility.IsDefault())
		return maxon::OK;
	_notes.Append(FormatString("@ \"@\": what sees it (the \"Seen by\" switches, \"Cast Shadows\" and the Object Buffer of a Compositing tag, the Visibility tab of "
		"a Cycles Object tag) is not translated for this kind of object; the camera and every ray see it, and it casts shadows.", kind, op->GetName())) iferr_return;
	return maxon::OK;
}

maxon::Result<void> SceneExporter::NoteUntranslated(const cinema::BaseObject* op, const Inherited& inherited, maxon::Bool renders)
{
	iferr_scope;
	const maxon::Int32 type = op->GetType();
	// A material on a volume or on what makes it (a Pyro Output), or on Redshift's Volume object, that is neither a Redshift
	// volume material (translated since 0.3.0) nor a material of Cycles nodes (its Volume input, since 0.3.0:
	// MaterialExporter::GetVolumeMaterialId).
	if ((type == Ovolume && renders) || (type == Orsvolume && op->GetDeformMode() && !HoldsVolume(op->GetCache())))
	{
		const cinema::BaseMaterial* const material = GetStackMaterial(inherited.stack);
		if (material && !IsRedshiftVolumeMaterial(material) && !IsCyclesNodeMaterial(material))
		{
			_notes.Append(FormatString("Volume \"@\": its material \"@\" is not translated (only Redshift volume materials and materials of Cycles nodes are); "
				"the volume is shaded with the values of a Cycles Object tag's Volume tab, or with the defaults.",
				inherited.ownerObject ? inherited.ownerObject->GetName() : op->GetName(), material->GetName())) iferr_return;
		}
	}
	if (type == Orslight && IsLightSwitchedOn(op))
	{
		// A material on a Redshift light is its light graph (a Light node that sets its intensity and colour).
		for (const cinema::BaseTag* tag = op->GetFirstTag(); tag; tag = tag->GetNext())
		{
			const cinema::BaseMaterial* const material = tag->IsInstanceOf(Ttexture) ? static_cast<const cinema::TextureTag*>(tag)->GetMaterial() : nullptr;
			if (material)
			{
				_notes.Append(FormatString("Light \"@\": its material \"@\" (a Redshift light graph) is not translated; the light renders with its own settings.",
					op->GetName(), material->GetName())) iferr_return;
				break;
			}
		}
		// A dome light's own list is Redshift's too (measured: it keeps the dome's light off an object, or onto
		// the objects it includes); Blender's world has no light linking.
		if (GetIntParameter(op, REDSHIFT_LIGHT_TYPE, 0) == REDSHIFT_LIGHT_TYPE_DOME)
		{
			const cinema::GeData data = GetParameterData(op, REDSHIFT_LIGHT_EXCLUSION_LIST);
			const cinema::InExcludeData* const list = data.GetCustomDataType<cinema::InExcludeData>();
			const maxon::Bool includes = GetIntParameter(op, REDSHIFT_LIGHT_EXCLUSION_MODE, REDSHIFT_LIGHT_EXCLUSION_MODE_EXCLUDE) == REDSHIFT_LIGHT_EXCLUSION_MODE_INCLUDE;
			if (includes || (list && list->GetObjectCount() > 0))
			{
				_notes.Append(FormatString("Light \"@\": the include or exclude list of a Redshift dome light is not translated; the dome lights every object.", op->GetName())) iferr_return;
			}
		}
	}
	else if (type == Orsvolume && op->GetDeformMode() && !HoldsVolume(op->GetCache()) && !RedshiftVolumeFile(op, _doc).IsPopulated())
	{
		_notes.Append(FormatString("Volume \"@\": the file of Redshift's Volume object is not given or not found; it renders nothing.", op->GetName())) iferr_return;
	}
	else if (type == Oenvironment && GetBoolParameter(op, ENVIRONMENT_FOGENABLE, false) && _settings.eevee)
	{
		_notes.Append(FormatString("Environment \"@\": its fog is not translated in Eevee, whose world volume does not follow a surface's distance "
			"(Cycles renders it).", op->GetName())) iferr_return;
	}
	// A Redshift Object tag's displacement mode, scale and limit are followed since 0.4.0 (Walk, LeafProperties); its
	// tessellation is not: a displacement moves the points the mesh has.
	if (const cinema::BaseTag* const rsObject = op->GetTag(REDSHIFT_OBJECT_TAG))
	{
		if (GetBoolParameter(rsObject, REDSHIFT_OBJECT_GEOMETRY_OVERRIDE, false) && GetBoolParameter(rsObject, REDSHIFT_OBJECT_TESSELLATION, false))
		{
			_notes.Append(FormatString("Object \"@\": the tessellation of its Redshift Object tag is not translated; a displacement moves the points the mesh has "
				"and shades what lies between them as a bump.", op->GetName())) iferr_return;
		}
	}
	// Octane's Object and Rest Position tags, and the objects Octane alone builds (0.4.0).
	NoteOctaneObject(op, _notes) iferr_return;
	// X-Particles' emitters, meshers, fluids, ExplosiaFX, cloth and materials: noted here, named once per kind by Collect() (0.4.0).
	_xparticles.Note(op, _doc) iferr_return;
	// Cycles 4D's objects, tags and materials: noted here, named once per kind by Collect() (0.4.0).
	_cycles4d.Note(op) iferr_return;
	return maxon::OK;
}

maxon::Bool SceneExporter::GetDisplayColor(const cinema::BaseObject* op, const cinema::BaseObject* owner, cinema::Vector& color) const
{
	// Measured with the Standard renderer and Redshift 2027.0.0 alike:
	// an object without a material renders in its display colour in the modes Automatic and Always, in its
	// layer's colour in the mode Layer (its own colour without a layer), and in the grey of the default material with the
	// display colour off; a generator's colour colours what it makes. The mesh first, then up through its cache and the
	// generator that made it, to the object of the document and no further: what is above that does not colour it, also
	// where an Instance object shows it (@p owner is the Instance object then, which is not above the mesh).
	const auto isGenerated = [](const cinema::BaseObject* object) -> maxon::Bool
	{
		while (const cinema::BaseObject* const up = object->GetUp())
			object = up;
		return object->GetCacheParent() != nullptr;
	};
	maxon::Int guard = 0;   // (no tree is that deep; it only ends a loop that a damaged one would make endless)
	for (const cinema::BaseObject* at = op; at && guard++ < 4096; )
	{
		const maxon::Int32 mode = GetIntParameter(at, ID_BASEOBJECT_USECOLOR, ID_BASEOBJECT_USECOLOR_OFF);
		if (mode == ID_BASEOBJECT_USECOLOR_AUTOMATIC || mode == ID_BASEOBJECT_USECOLOR_ALWAYS || mode == ID_BASEOBJECT_USECOLOR_LAYER)
		{
			const cinema::LayerData* const layer = mode == ID_BASEOBJECT_USECOLOR_LAYER ? at->GetLayerData(_doc) : nullptr;
			color = layer ? layer->color : GetVectorParameter(at, ID_BASEOBJECT_COLOR, cinema::Vector(1.0));
			return true;
		}
		if (at == owner || !isGenerated(at))
			break;
		const cinema::BaseObject* const up = at->GetUp();
		at = up ? up : at->GetCacheParent();
	}
	return false;
}

maxon::Result<void> SceneExporter::AddXParticlesLeaf(cinema::BaseObject* op, const cinema::Matrix& mg, const Inherited& inherited, const maxon::String& path,
	maxon::UInt64 key, maxon::Bool inCache)
{
	iferr_scope;
	if (inherited.instanceSet != NOTOK)
	{
		_notes.Append(FormatString("Emitter \"@\": an X-Particles emitter inside a multi-instance is not exported.", op->GetName())) iferr_return;
		return maxon::OK;
	}
	Leaf leaf;
	leaf.kind = LEAF::XPARTICLES;
	leaf.object = op;
	leaf.mg = mg;
	leaf.stack = inherited.stack;
	leaf.path = path;
	leaf.key = key;
	leaf.owner = inherited.owner;
	leaf.generated = inCache;
	leaf.ownerObject = inherited.ownerObject;
	leaf.lineTag = inherited.lineTag;
	leaf.lineKey = inherited.lineKey;
	leaf.visibility = inherited.visibility;
	TakeTags(leaf, inherited);
	_leaves.Append(std::move(leaf)) iferr_return;
	return maxon::OK;
}

maxon::Result<void> SceneExporter::AddMeshLeaf(cinema::BaseObject* object, const cinema::Matrix& mg, const Inherited& inherited, const maxon::String& path,
	maxon::UInt64 key, maxon::Bool generated)
{
	iferr_scope;

	Leaf leaf;
	leaf.kind = LEAF::MESH;
	leaf.object = object;
	leaf.mg = mg;
	leaf.stack = inherited.stack;
	leaf.path = path;
	leaf.key = key;
	leaf.owner = inherited.owner;
	leaf.generated = generated;
	leaf.deformed = inherited.deformed;
	leaf.hasColor = inherited.hasColor;
	leaf.color = inherited.color;
	leaf.instanceSet = inherited.instanceSet;
	leaf.ownerObject = inherited.ownerObject;
	leaf.lineTag = inherited.lineTag;
	leaf.lineKey = inherited.lineKey;
	leaf.tail = inherited.tail;
	leaf.followable = inherited.followable;
	TakeTags(leaf, inherited);
	leaf.octaneTag = inherited.octaneTag;
	leaf.visibility = inherited.visibility;
	leaf.nameKey = NameKey(inherited.keyPath);
	leaf.objectId = inherited.objectId;
	leaf.rsDisplacement = inherited.rsDisplacement;
	leaf.rsDisplacementMax = inherited.rsDisplacementMax;
	leaf.element = inherited.element;
	// The screen of a Cycles 4D light object emits (0.4.0: Resolve).
	leaf.cycles4dLight = inherited.cycles4dLight && IsCycles4DLightScreen(object) ? inherited.cycles4dLight : nullptr;
	_leaves.Append(std::move(leaf)) iferr_return;
	if (_settings.noteFollowed && inherited.deformed && inherited.ownerObject &&
		(_deformedOwners.IsEmpty() || _deformedOwners[_deformedOwners.GetCount() - 1] != inherited.ownerObject))
	{
		_deformedOwners.Append(inherited.ownerObject) iferr_return;
	}
	return maxon::OK;
}

maxon::Result<maxon::Int> SceneExporter::ExtendTail(maxon::Int parent, const cinema::Matrix& ml)
{
	iferr_scope;
	if (!_settings.noteFollowed)
		return maxon::Int(NOTOK);
	TailNode node;
	node.parent = parent;
	node.ml = ml;
	_tails.Append(node) iferr_return;
	return _tails.GetCount() - 1;
}

maxon::Result<void> SceneExporter::NoteUnfollowed(const cinema::BaseObject* owner)
{
	iferr_scope;
	// The leaves of one owner follow each other, so looking at the last entry keeps the list short.
	if (!_settings.noteFollowed || !owner || (!_unfollowedOwners.IsEmpty() && _unfollowedOwners[_unfollowedOwners.GetCount() - 1] == owner))
		return maxon::OK;
	_unfollowedOwners.Append(owner) iferr_return;
	return maxon::OK;
}

maxon::Result<void> SceneExporter::NoteFixed(const cinema::BaseObject* owner)
{
	iferr_scope;
	NoteUnfollowed(owner) iferr_return;
	if (!_settings.noteFollowed || !owner || (!_fixedOwners.IsEmpty() && _fixedOwners[_fixedOwners.GetCount() - 1] == owner))
		return maxon::OK;
	_fixedOwners.Append(owner) iferr_return;
	return maxon::OK;
}

maxon::Result<void> SceneExporter::NoteOwned(const cinema::BaseObject* owner, const maxon::String& id)
{
	iferr_scope;
	if (!_settings.noteFollowed || !owner)
		return maxon::OK;
	OwnedItem item;
	item.owner = owner;
	item.id = id;
	_ownedItems.Append(std::move(item)) iferr_return;
	return maxon::OK;
}

maxon::Result<void> SceneExporter::NoteReference(const cinema::BaseObject* referrer, const cinema::BaseObject* root)
{
	iferr_scope;
	if (!_settings.noteFollowed || !referrer || !root)
		return maxon::OK;
	ObjectReference reference;
	reference.referrer = referrer;
	reference.root = root;
	_references.Append(reference) iferr_return;
	return maxon::OK;
}

// The rotation a unit quaternion stands for, as the axes of a matrix.
static void SetRotation(cinema::Matrix& m, const maxon::Quaternion<maxon::Float32>& rotation)
{
	const maxon::Float64 w = rotation.w;
	const maxon::Float64 x = rotation.v.x;
	const maxon::Float64 y = rotation.v.y;
	const maxon::Float64 z = rotation.v.z;
	m.sqmat.v1 = cinema::Vector(1.0 - 2.0 * (y * y + z * z), 2.0 * (x * y + z * w), 2.0 * (x * z - y * w));
	m.sqmat.v2 = cinema::Vector(2.0 * (x * y - z * w), 1.0 - 2.0 * (x * x + z * z), 2.0 * (y * z + x * w));
	m.sqmat.v3 = cinema::Vector(2.0 * (x * z + y * w), 2.0 * (y * z - x * w), 1.0 - 2.0 * (x * x + y * y));
}

// The Cycles Object tag of @p op itself that instances objects on it (its Instances tab is on), or nullptr.
static const cinema::BaseTag* FindInstancesTag(const cinema::BaseObject* op)
{
	for (const cinema::BaseTag* tag = op->GetFirstTag(); tag; tag = tag->GetNext())
	{
		if (tag->GetType() == ID_OBJECT_TAG && GetBoolParameter(tag, CYCLESOBJECT_INSTANCES_ENABLE, false))
			return tag;
	}
	return nullptr;
}

maxon::Result<maxon::Bool> SceneExporter::IsEndless(const cinema::BaseObject* op, const cinema::BaseObject* root, const Inherited& inherited)
{
	iferr_scope;
	maxon::Bool endless = false;
	for (const ReferenceLink* link = inherited.references; link && !endless; link = link->outer)
		endless = link->object == root;
	// Upwards from the object, and from the top of a generator's cache to the generator.
	const cinema::BaseObject* above = op;
	while (above && !endless)
	{
		endless = above == root;
		const cinema::BaseObject* const up = above->GetUp();
		above = up ? up : above->GetCacheParent();
	}
	if (endless)
	{
		_notes.Append(FormatString("Object \"@\": it shows \"@\", which in turn shows \"@\"; what would repeat without end is left out.", op->GetName(), root->GetName(),
			op->GetName())) iferr_return;
		return true;
	}
	if (inherited.instanceDepth >= INSTANCE_DEPTH_MAXIMUM)
	{
		_notes.Append(FormatString("Object \"@\": instances of instances are followed @ deep; what this one shows (\"@\") lies deeper and is left out.", op->GetName(),
			maxon::Int(INSTANCE_DEPTH_MAXIMUM), root->GetName())) iferr_return;
		return true;
	}
	return false;
}

maxon::Result<maxon::Bool> SceneExporter::WalkTagInstances(cinema::BaseObject* op, const cinema::Matrix& mg, const Inherited& inherited,
	const maxon::String& path, maxon::UInt64 key)
{
	iferr_scope;

	const cinema::BaseTag* const tag = FindInstancesTag(op);
	if (!tag)
		return false;

	maxon::BaseArray<cinema::BaseObject*> objects;
	const cinema::GeData listData = GetParameterData(tag, CYCLESOBJECT_INSTANCES_OBJECTS);
	if (const cinema::InExcludeData* const list = listData.GetCustomDataType<cinema::InExcludeData>())
	{
		for (maxon::Int32 i = 0; i < list->GetObjectCount(); ++i)
		{
			cinema::BaseList2D* const entry = list->ObjectFromIndex(_doc, i);
			if (entry && entry->IsInstanceOf(Obase) && entry != op)
			{
				objects.Append(static_cast<cinema::BaseObject*>(entry)) iferr_return;
			}
		}
	}
	if (objects.IsEmpty())
	{
		_notes.Append(FormatString("Object \"@\": its Cycles Object tag instances objects, but lists none; it renders as without the tag.", op->GetName())) iferr_return;
		return false;
	}

	// Where the copies go: one matrix per particle or per matrix, in the object's own axes.
	const maxon::Float64 scale = GetFloatParameter(tag, CYCLESOBJECT_INSTANCES_SCALE, 1.0);
	maxon::BaseArray<cinema::Matrix> placements;
	maxon::BaseArray<maxon::Int32> placementIndices;   // the particle or MoData entry of each placement
	if (op->GetType() == Ofpgroup)
	{
		const cinema::ParticleGroupObject* const group = static_cast<const cinema::ParticleGroupObject*>(op);
		const maxon::Block<const cinema::Vector> positions = group->GetParticlePositionsR();
		const maxon::Block<const maxon::Quaternion<maxon::Float32>> alignments = group->GetParticleAlignmentsR();
		const maxon::Block<const maxon::Float32> radii = group->GetParticleRadiiR();
		const maxon::Bool useRadius = GetBoolParameter(tag, CYCLESOBJECT_INSTANCES_USE_RADIUS, false) && radii.GetCount() == positions.GetCount();
		placements.EnsureCapacity(positions.GetCount()) iferr_return;
		for (maxon::Int i = 0; i < positions.GetCount(); ++i)
		{
			cinema::Matrix m;
			if (alignments.GetCount() == positions.GetCount())
				SetRotation(m, alignments[i]);
			m.sqmat = m.sqmat * (scale * (useRadius ? maxon::Float64(radii[i]) : 1.0));
			m.off = positions[i];
			placements.Append(m) iferr_return;
			placementIndices.Append(maxon::Int32(i)) iferr_return;
		}
	}
	else
	{
		cinema::BaseTag* const moTag = op->GetTag(ID_MOTAGDATA);
		cinema::GetMoDataMessage message;
		if (moTag && moTag->Message(MSG_GET_MODATA, &message) && message.modata)
		{
			cinema::MoData* const data = message.modata;
			const cinema::MDArray<cinema::Matrix> matrixArray = data->GetMatrixArray(cinema::MODATA_MATRIX);
			const cinema::MDArray<maxon::Int32> flagArray = data->GetLongArray(cinema::MODATA_FLAGS);
			for (maxon::Int i = 0; i < data->GetCount(); ++i)
			{
				const maxon::Int32 flags = flagArray[i];
				if (!(flags & MOGENFLAG_CLONE_ON) || (flags & MOGENFLAG_DISABLE))
					continue;
				cinema::Matrix m = matrixArray[i];
				m.sqmat = m.sqmat * scale;
				placements.Append(m) iferr_return;
				placementIndices.Append(maxon::Int32(i)) iferr_return;
			}
		}
	}
	if (placements.IsEmpty())
		return true;

	// The listed objects take turns, as the children of a Cloner do: copy i shows object i modulo their number.
	for (maxon::Int k = 0; k < objects.GetCount(); ++k)
	{
		const maxon::Bool endless = IsEndless(op, objects[k], inherited) iferr_return;
		if (endless)
			continue;
		maxon::BaseArray<cinema::Matrix>* matrices = NewObj(maxon::BaseArray<cinema::Matrix>) iferr_return;
		iferr (_ownedMatrices.Append(matrices))
		{
			DeleteObj(matrices);
			return err;
		}
		maxon::BaseArray<maxon::Int32>* indices = NewObj(maxon::BaseArray<maxon::Int32>) iferr_return;
		iferr (_ownedIndices.Append(indices))
		{
			DeleteObj(indices);
			return err;
		}
		for (maxon::Int i = k; i < placements.GetCount(); i += objects.GetCount())
		{
			matrices->Append(mg * placements[i]) iferr_return;
			indices->Append(placementIndices[i]) iferr_return;
		}
		if (matrices->IsEmpty())
			continue;

		InstanceSet set;
		set.matrices = matrices;
		set.source = op;
		set.indices = indices;
		_instanceSets.Append(set) iferr_return;
		Inherited forObject = inherited;
		forObject.element = ElementRef();
		forObject.instanceSet = _instanceSets.GetCount() - 1;
		forObject.followable = false;
		NoteReference(inherited.ownerObject, objects[k]) iferr_return;
		forObject.hasColor = false;
		forObject.clones = nullptr;
		forObject.forceVisible = true;   // listed objects are usually hidden themselves
		++forObject.instanceDepth;
		ReferenceLink link;
		link.object = objects[k];
		link.outer = inherited.references;
		forObject.references = &link;
		// The object is walked once, with its axis at each copy's place.
		Walk(objects[k], cinema::Matrix(), forObject, path, true, MixKeys(MixKeys(key, ObjectKey(objects[k])), maxon::UInt64(k + 1)), true) iferr_return;
	}
	return true;
}

maxon::Result<void> SceneExporter::WalkScatter(cinema::BaseObject* op, const cinema::Matrix& mg, const Inherited& inherited, const maxon::String& path,
	maxon::UInt64 key, maxon::Bool inCache)
{
	iferr_scope;

	const maxon::String name = op->GetName();
	// Its copies follow from other objects (the surface, the effectors, the fields) that a step of the IPR does not
	// look at: only a whole export writes them right.
	NoteFixed(inherited.ownerObject) iferr_return;
	if (inherited.instanceSet != NOTOK)
	{
		_notes.Append(FormatString("Scatter \"@\": a Cycles Scatter inside a multi-instance is not exported.", name)) iferr_return;
		return maxon::OK;
	}
	// Held for as long as the exporter lives, not only for this walk: the leaves made below point into the result's
	// clones (their objects, their texture tags), and Write() and what follows it read them. The object may publish
	// its next result meanwhile (Cinema 4D's drawing thread may be evaluating the document), which frees a result
	// nobody holds.
	const ScatterResultRef result = GetScatterResult(op);
	if (result)
	{
		_scatterResults.Append(result) iferr_return;
	}
	if (!result)
	{
		_notes.Append(FormatString(inCache ? "Scatter \"@\": a copy of a Cycles Scatter made by a generator is not exported."_s
			: "Scatter \"@\": its copies were not computed (the document was not evaluated); it renders nothing."_s, name)) iferr_return;
		return maxon::OK;
	}
	// The copies as the scene is now (a surface below the scatter in the Object Manager reaches it one evaluation late).
	ScatterCopies fresh;
	maxon::BaseArray<maxon::String> freshWarnings;
	const ScatterCopies* const current = GetCurrentScatterCopies(op, _doc, *result, fresh, freshWarnings) iferr_return;
	for (const maxon::String& warning : current == &fresh ? freshWarnings : result->warnings)
	{
		_notes.Append(FormatString("Scatter \"@\": @", name, warning)) iferr_return;
	}
	for (const maxon::String& skipped : result->skipped)
	{
		_notes.Append(FormatString("Scatter \"@\": \"@\" below it is a light or a camera; it is not scattered.", name, skipped)) iferr_return;
	}
	if (inherited.instanceDepth >= INSTANCE_DEPTH_MAXIMUM)
	{
		_notes.Append(FormatString("Scatter \"@\": instances of instances are followed @ deep; this one lies deeper and is left out.", name,
			maxon::Int(INSTANCE_DEPTH_MAXIMUM))) iferr_return;
		return maxon::OK;
	}

	// Each source walked once, its axis at each copy that shows it; the copies' MoGraph colours as a multi-instance's.
	const ScatterCopies& copies = current ? *current : result->copies;
	for (maxon::Int k = 0; k < result->sources.GetCount(); ++k)
	{
		const ScatterSource& source = result->sources[k];
		maxon::BaseArray<cinema::Matrix>* matrices = NewObj(maxon::BaseArray<cinema::Matrix>) iferr_return;
		iferr (_ownedMatrices.Append(matrices))
		{
			DeleteObj(matrices);
			return err;
		}
		maxon::BaseArray<maxon::Color64>* colors = NewObj(maxon::BaseArray<maxon::Color64>) iferr_return;
		iferr (_ownedColors.Append(colors))
		{
			DeleteObj(colors);
			return err;
		}
		for (maxon::Int i = 0; i < copies.matrices.GetCount(); ++i)
		{
			if (copies.sources[i] != k)
				continue;
			matrices->Append(mg * copies.matrices[i]) iferr_return;
			const cinema::Vector& c = copies.colors[i];
			colors->Append(maxon::Color64(c.x, c.y, c.z)) iferr_return;
		}
		if (matrices->IsEmpty())
			continue;

		InstanceSet set;
		set.matrices = matrices;
		set.colors = colors;
		_instanceSets.Append(set) iferr_return;
		Inherited forSource = inherited;
		forSource.instanceSet = _instanceSets.GetCount() - 1;
		forSource.followable = false;
		forSource.hasColor = false;
		forSource.element = ElementRef();
		forSource.clones = nullptr;
		forSource.forceVisible = false;
		++forSource.instanceDepth;
		// A change below the child in the document makes the scatter's copies anew as well.
		for (const cinema::BaseObject* child = op->GetDown(); child; child = child->GetNext())
		{
			if (child->GetGUID() == source.guid)
			{
				NoteReference(inherited.ownerObject, child) iferr_return;
				break;
			}
		}
		// The clone is the scatter's, not the document's; it is keyed by the child's GUID, so its items keep
		// their ids when the clone is made anew.
		Walk(const_cast<cinema::BaseObject*>(source.clone), cinema::Matrix(), forSource, path, true, MixKeys(MixKeys(key, source.guid), maxon::UInt64(k + 1)), true)
			iferr_return;
	}
	return maxon::OK;
}

// What the Octane Object tag of @p op hands to it and everything below it (Walk; 0.4.0): its camera and shadow visibility, until
// another one, as a Compositing tag's (measured against Octane: a tag at its defaults below one that hides shows its object again).
// Blender's camera and shadow ray visibility are Octane's: hidden from the camera, the object still casts its shadow and is seen in a
// mirror and through glass; without its shadow it is still seen (docs/reference/c4d-sdk.md, "Octane"). The tag itself is handed on
// too (0.5.0), for its general visibility, instance ID and light pass mask, which follow the same rule (measured: scene/octane_object.h).
static void InheritOctaneObjectTag(const cinema::BaseObject* op, ObjectVisibility& visibility, const cinema::BaseTag*& octaneTag)
{
	const cinema::BaseTag* const tag = FindOctaneObjectTag(op);
	if (!tag)
		return;
	octaneTag = tag;
	visibility.camera = GetBoolParameter(tag, OBJTAG_CAMERA_VISIBILITY, true);
	visibility.shadow = GetBoolParameter(tag, OBJTAG_SHADOW_VISIBILITY, true);
}

// What Cycles 4D's cyObject tag of @p op hands to it and everything below it (Walk; 0.4.0): its ray visibility and shadow
// catcher, until another one, as a Compositing tag's (measured in Cycles 4D: a Null's tag hides the cube below it, the cube's own
// tag at its defaults shows it again).
static void InheritCycles4DObjectTag(const cinema::BaseObject* op, ObjectVisibility& visibility)
{
	Cycles4DVisibility read;
	if (!ReadCycles4DObjectTag(op, read))
		return;
	visibility.camera = read.camera;
	visibility.diffuse = read.diffuse;
	visibility.glossy = read.glossy;
	visibility.transmission = read.transmission;
	visibility.volumeScatter = read.volumeScatter;
	visibility.shadow = read.shadow;
	visibility.shadowCatcher = read.shadowCatcher;
}

// What a Compositing tag on @p op hands to it and everything below it, until another one (Walk): its visibility switches
// and the first enabled Object Buffer as the pass index; what else it says of the picture is named (its antialiasing and GI
// settings are the Standard renderer's own sampling, and are not).
maxon::Result<void> SceneExporter::InheritCompositingTag(const cinema::BaseObject* op, maxon::Bool note, Inherited& inherited)
{
	iferr_scope;
	if (const cinema::BaseTag* const compositing = op->GetTag(Tcompositing))
	{
		const maxon::Bool rays = GetBoolParameter(compositing, COMPOSITINGTAG_SEENBYRAYS, true);
		Visibility& visibility = inherited.visibility;
		visibility.camera = GetBoolParameter(compositing, COMPOSITINGTAG_SEENBYCAMERA, true);
		visibility.shadow = GetBoolParameter(compositing, COMPOSITINGTAG_CASTSHADOW, true);
		visibility.diffuse = GetBoolParameter(compositing, COMPOSITINGTAG_SEENBYGI, true);
		visibility.glossy = rays && GetBoolParameter(compositing, COMPOSITINGTAG_SEENBYREFLECTION, true);
		visibility.transmission = rays && GetBoolParameter(compositing, COMPOSITINGTAG_SEENBYREFRACTION, true) &&
			GetBoolParameter(compositing, COMPOSITINGTAG_SEENBYTRANSPARENCY, true);
		if (note && !GetBoolParameter(compositing, COMPOSITINGTAG_RECEIVESHADOW, true))
		{
			_notes.Append(FormatString("Object \"@\": \"Receive Shadows\" off has no counterpart in Cycles and is ignored.", op->GetName())) iferr_return;
		}
		maxon::String others;
		const auto add = [&others](const maxon::String& name)
		{
			others += (others.IsEmpty() ? maxon::String() : ", "_s) + name;
		};
		if (GetBoolParameter(compositing, COMPOSITINGTAG_MATTEOBJECT, false))
			add("\"Matte Object\""_s);
		if (GetBoolParameter(compositing, COMPOSITINGTAG_BACKGROUND, false))
			add("\"Compositing Background\""_s);
		if (!GetBoolParameter(compositing, COMPOSITINGTAG_SELFSHADOW, true))
			add("\"Self Shadowing\" off"_s);
		if (!GetBoolParameter(compositing, COMPOSITINGTAG_SEENBYAO, true))
			add("\"Seen by AO\" off"_s);
		if (note && others.IsPopulated())
		{
			_notes.Append(FormatString("Object \"@\": settings of its Compositing tag are not translated and are ignored: @.", op->GetName(), others)) iferr_return;
		}
		// The Object Buffers: Blender has one pass index per object, shown by the Object Index pass.
		// The first enabled buffer's id becomes it; further ones are named (one mask per buffer, as
		// the Standard renderer makes, is no pass Blender has).
		static const cinema::Int32 BUFFER_ENABLE[12] = { COMPOSITINGTAG_ENABLECHN0, COMPOSITINGTAG_ENABLECHN1, COMPOSITINGTAG_ENABLECHN2,
			COMPOSITINGTAG_ENABLECHN3, COMPOSITINGTAG_ENABLECHN4, COMPOSITINGTAG_ENABLECHN5, COMPOSITINGTAG_ENABLECHN6, COMPOSITINGTAG_ENABLECHN7,
			COMPOSITINGTAG_ENABLECHN8, COMPOSITINGTAG_ENABLECHN9, COMPOSITINGTAG_ENABLECHN10, COMPOSITINGTAG_ENABLECHN11 };
		static const cinema::Int32 BUFFER_ID[12] = { COMPOSITINGTAG_IDCHN0, COMPOSITINGTAG_IDCHN1, COMPOSITINGTAG_IDCHN2, COMPOSITINGTAG_IDCHN3,
			COMPOSITINGTAG_IDCHN4, COMPOSITINGTAG_IDCHN5, COMPOSITINGTAG_IDCHN6, COMPOSITINGTAG_IDCHN7, COMPOSITINGTAG_IDCHN8, COMPOSITINGTAG_IDCHN9,
			COMPOSITINGTAG_IDCHN10, COMPOSITINGTAG_IDCHN11 };
		maxon::Int enabled = 0;
		inherited.visibility.passIndex = 0;
		for (maxon::Int i = 0; i < 12; ++i)
		{
			if (!GetBoolParameter(compositing, BUFFER_ENABLE[i], false))
				continue;
			if (enabled++ == 0)
				inherited.visibility.passIndex = maxon::Max(maxon::Int32(0), GetIntParameter(compositing, BUFFER_ID[i], 0));
		}
		if (note && enabled > 1)
		{
			_notes.Append(FormatString("Object \"@\": only the first of its @ Object Buffers becomes Blender's pass index (Object Index pass, @).",
				op->GetName(), enabled, inherited.visibility.passIndex)) iferr_return;
		}
	}
	// Its Exclusion list and the other tags' trace sets (0.5.0).
	return InheritTraceTags(op, _doc, note, inherited.trace, _notes);
}

// What the Cycles Object tags of @p op hand to it and everything below it, tab by tab (Walk).
void SceneExporter::InheritObjectTags(const cinema::BaseObject* op, maxon::UInt64 key, maxon::Bool inCache, Inherited& inherited) const
{
	maxon::Int32 objectTags = 0;
	maxon::Bool lineArtHere = false;
	for (const cinema::BaseTag* tag = op->GetFirstTag(); tag; tag = tag->GetNext())
	{
		if (tag->GetType() != ID_OBJECT_TAG)
			continue;
		++objectTags;
		// Line Art (0.3.0): the first tag of the object with the tab on draws the lines of what is below it. A tag
		// of the document is one `lines` item, keyed by its object and its place among the object's tags; the copies of a
		// tag inside a generator's cache are keyed by their values, so that equal copies are one item.
		if (!lineArtHere && IsLineArtOn(tag))
		{
			lineArtHere = true;
			inherited.lineTag = tag;
			inherited.lineKey = inCache ? LineArtValues::Read(tag, _doc).Hash() : MixKeys(key, maxon::UInt64(objectTags));
		}
		if (GetBoolParameter(tag, CYCLESOBJECT_VISIBILITY_ENABLE, false))
		{
			Visibility& visibility = inherited.visibility;
			visibility.camera = GetBoolParameter(tag, CYCLESOBJECT_VISIBILITY_CAMERA, true);
			visibility.shadow = GetBoolParameter(tag, CYCLESOBJECT_VISIBILITY_SHADOW, true);
			visibility.diffuse = GetBoolParameter(tag, CYCLESOBJECT_VISIBILITY_DIFFUSE, true);
			visibility.glossy = GetBoolParameter(tag, CYCLESOBJECT_VISIBILITY_GLOSSY, true);
			visibility.transmission = GetBoolParameter(tag, CYCLESOBJECT_VISIBILITY_TRANSMISSION, true);
			visibility.volumeScatter = GetBoolParameter(tag, CYCLESOBJECT_VISIBILITY_VOLUME_SCATTER, true);
			visibility.holdout = GetBoolParameter(tag, CYCLESOBJECT_VISIBILITY_HOLDOUT, false);
			visibility.shadowCatcher = GetBoolParameter(tag, CYCLESOBJECT_VISIBILITY_SHADOW_CATCHER, false);
		}
		if (GetBoolParameter(tag, CYCLESOBJECT_LINKING_ENABLE, false))
			inherited.linkTag = tag;
		if (GetBoolParameter(tag, CYCLESOBJECT_SHADOW_LINKING_ENABLE, false))
			inherited.shadowLinkTag = tag;
	}
}

// A render instance or multi-instance (@p op; Walk): it has no geometry of its own; what it refers to is walked at its place, or
// once with an instance set of its copies.
maxon::Result<void> SceneExporter::WalkRenderInstance(cinema::BaseObject* op, const cinema::Matrix& mg, const Inherited& inherited, const maxon::String& path,
	maxon::UInt64 key, maxon::Bool layerVisible, maxon::Bool renders)
{
	iferr_scope;
	// Render instances and multi-instances have no geometry of their own.
	const cinema::InstanceObject* const instance = static_cast<const cinema::InstanceObject*>(op);
	cinema::BaseObject* const reference = const_cast<cinema::BaseObject*>(instance->GetReferenceObject(_doc));
	if (!renders || !reference)
		return maxon::OK;
	const maxon::Bool endless = IsEndless(op, reference, inherited) iferr_return;
	if (!endless)
	{
		Inherited forReference = inherited;
		forReference.layerVisible = layerVisible;
		forReference.followable = false;
		++forReference.instanceDepth;
		ReferenceLink link;
		link.object = reference;
		link.outer = inherited.references;
		forReference.references = &link;
		// Redshift varies its random nodes by the object a render instance shows, not by the
		// instance (measured: every render instance of one object, and every clone of a Cloner
		// in render-instance or multi-instance mode, gets one value): the key path is the
		// reference's own. A reference in the same tree as the instance (a Cloner's cache) is
		// found under the same path above that tree as the instance.
		{
			const cinema::BaseObject* rootOfReference = reference;
			while (rootOfReference->GetUp())
				rootOfReference = rootOfReference->GetUp();
			const cinema::BaseObject* rootOfInstance = op;
			while (rootOfInstance->GetUp())
				rootOfInstance = rootOfInstance->GetUp();
			maxon::String parentKey = TreePath(reference->GetUp());
			const maxon::String instanceTree = TreePath(op);
			const maxon::Int above = inherited.keyPath.GetLength() - instanceTree.GetLength();
			if (rootOfReference == rootOfInstance && above > 0 && inherited.keyPath.EndsWith(instanceTree))
				parentKey = JoinPath(inherited.keyPath.GetPart(0, above - 1), parentKey);
			forReference.keyPath = parentKey;
		}
		if (!instance->IsMultiInstance())
		{
			Walk(reference, mg, forReference, path, true, MixKeys(key, ObjectKey(reference)), true) iferr_return;
		}
		else if (inherited.instanceSet != NOTOK)
		{
			_notes.Append(FormatString("Instance \"@\": a multi-instance inside a multi-instance is not exported.", op->GetName())) iferr_return;
		}
		else if (instance->GetInstanceMatrices() && !instance->GetInstanceMatrices()->IsEmpty())
		{
			// The reference is walked once, placed relative to a copy; each mesh found in it
			// becomes an instancer with one matrix per copy.
			InstanceSet set;
			set.matrices = instance->GetInstanceMatrices();
			const maxon::BaseArray<maxon::Color64>* const colors = instance->GetInstanceColors();
			if (colors && colors->GetCount() == set.matrices->GetCount())
				set.colors = colors;
			_instanceSets.Append(set) iferr_return;
			forReference.instanceSet = _instanceSets.GetCount() - 1;
			forReference.hasColor = false;
			forReference.element = ElementRef();   // which clone a copy is, is not known for a multi-instance
			Walk(reference, cinema::Matrix(), forReference, path, true, MixKeys(key, ObjectKey(reference)), true) iferr_return;
		}
	}
	return maxon::OK;
}

maxon::Result<void> SceneExporter::Walk(cinema::BaseObject* op, const cinema::Matrix& mg, Inherited inherited, const maxon::String& parentPath,
	maxon::Bool instanceRoot, maxon::UInt64 key, maxon::Bool inCache)
{
	iferr_scope;

	const maxon::String path = parentPath.IsEmpty() ? maxon::String(op->GetName()) : FormatString("@/@", parentPath, op->GetName());

	// The keys of Redshift's random nodes (Leaf::nameKey): on entry keyPath is the parent's.
	inherited.keyPath = JoinPath(inherited.keyPath, op->GetName());
	if (const cinema::BaseTag* const rsObject = op->GetTag(REDSHIFT_OBJECT_TAG))
	{
		if (GetBoolParameter(rsObject, REDSHIFT_OBJECT_OBJECTID_OVERRIDE, false))
			inherited.objectId = GetIntParameter(rsObject, REDSHIFT_OBJECT_OBJECTID_ID, 0);
		// What the tag says of a displacement counts only with its geometry override (measured, 0.4.0: without it a
		// mode of Off still displaces and a scale of 2 changes nothing).
		if (GetBoolParameter(rsObject, REDSHIFT_OBJECT_GEOMETRY_OVERRIDE, false))
		{
			// The Redshift of Cinema 4D 2024 has neither the mode nor "Auto": there the tag's "Displacement" switch says whether
			// the object is displaced (off as made: a tag with the override leaves it flat, measured), and its maximum always holds.
			const maxon::Int32 mode = GetIntParameter(rsObject, REDSHIFT_OBJECT_DISPLACEMENT_MODE, NOTOK);
			const maxon::Bool off = mode == NOTOK ? !GetBoolParameter(rsObject, REDSHIFT_OBJECT_DISPLACEMENT_ENABLED_OLD, false) : mode == REDSHIFT_OBJECT_DISPLACEMENT_MODE_OFF;
			const maxon::Int32 automatic = GetIntParameter(rsObject, REDSHIFT_OBJECT_DISPLACEMENT_AUTO_MAX, NOTOK);
			inherited.rsDisplacement = off ? 0.0 : GetFloatParameter(rsObject, REDSHIFT_OBJECT_DISPLACEMENT_SCALE, 1.0);
			inherited.rsDisplacementMax = automatic != NOTOK && automatic != 0 ? -1.0 : maxon::Max(0.0, GetFloatParameter(rsObject, REDSHIFT_OBJECT_DISPLACEMENT_MAX, 1.0));
		}
	}

	// Only the object this was set for hands the clone colours to its children.
	const CloneColors* const clones = inherited.clones;
	inherited.clones = nullptr;
	if (!inCache)
	{
		inherited.owner = key;
		inherited.ownerObject = op;
	}

	// CollectOwners(): an object of the document that was not asked for is only passed through, for what
	// the objects below it inherit from it.
	const maxon::Bool passing = _partial && !inCache && !_only.Contains(op);

	const maxon::Int32 mode = op->GetRenderMode();
	if (inherited.forceVisible)
		inherited.visible = true;
	else if (mode == MODE_ON)
		inherited.visible = true;
	else if (mode == MODE_OFF)
		inherited.visible = false;
	inherited.forceVisible = false;
	const cinema::LayerData* const layer = op->GetLayerData(_doc);
	// ExportSettings::only (a proxy's file): outside the objects asked for and what they show counts as on a hidden layer.
	inherited.inOnly = inherited.inOnly || (_settings.only && !inCache && _settings.only->Contains(op));
	const maxon::Bool layerVisible = inherited.layerVisible && (!layer || layer->render) && (!_settings.only || inherited.inOnly);

	inherited.stack = ExtendStack(inherited.stack, op) iferr_return;

	// A Compositing tag counts for its object and everything below, until another one.
	InheritCompositingTag(op, inherited.visible && !passing, inherited) iferr_return;

	// An Octane Object tag (0.4.0) after the Compositing tag; a Cycles Object tag overrides, tab by tab, for its object and below.
	InheritOctaneObjectTag(op, inherited.visibility, inherited.octaneTag);
	if (_settings.cycles4dTags)
		InheritCycles4DObjectTag(op, inherited.visibility);   // Cycles 4D's cyObject tag (0.4.0), the same way
	InheritObjectTags(op, key, inCache, inherited);
	// A Cycles Light tag works only on one of Cinema 4D's lights (lights/light_tag.h).
	if (inherited.visible && layerVisible && !passing && FindLightTag(op) && !IsTaggableLight(op))
	{
		_notes.Append(FormatString(op->GetType() == ID_LIGHT_OBJECT ? "Object \"@\": a Cycles Light tag on a Cycles Light does nothing; the light has these settings itself."_s
			: "Object \"@\": a Cycles Light tag works on Cinema 4D's and Redshift's lights only; here it does nothing."_s, op->GetName())) iferr_return;
	}

	// The object a render instance refers to is drawn where the instance is, whatever hides the
	// original's parents and even when the original is itself the input of a generator. Its own
	// render dot still counts: Cinema 4D renders no instance of an object switched off that way.
	const maxon::Bool consumed = !instanceRoot && !inherited.sphereCache && op->GetBit(BIT_CONTROLOBJECT);
	const maxon::Bool renders = inherited.visible && layerVisible && !consumed;
	const maxon::Int32 type = op->GetType();
	if (inherited.visible && layerVisible && !passing)
	{
		NoteUntranslated(op, inherited, renders) iferr_return;
	}
	// What an Instance object shows, in any of its modes, also follows the objects below the one it
	// refers to (GetReferences).
	if (_settings.noteFollowed && type == Oinstance && !passing)
	{
		NoteReference(inherited.ownerObject, static_cast<const cinema::InstanceObject*>(op)->GetReferenceObject(_doc)) iferr_return;
	}

	// What an object generates lives in its cache; a deformed copy, if any, replaces that.
	cinema::BaseObject* cache = nullptr;
	maxon::Bool cacheIsDeformed = false;

	// A particle group or Matrix object whose Cycles Object tag instances objects on it.
	maxon::Bool instanced = false;
	// (A Matrix object carries the "used by a generator" mark itself, as a Hair object does.)
	if (!passing && (type == Ofpgroup || type == Omgmatrix) && (type == Omgmatrix ? (inherited.visible && layerVisible) : renders) && inherited.instanceSet == NOTOK)
	{
		instanced = WalkTagInstances(op, mg, inherited, path, key) iferr_return;
	}
	// (A particle group is named below, whether it has the tag or not.)
	if (!passing && type == Omgmatrix && inherited.visible && layerVisible && inherited.instanceSet != NOTOK && FindInstancesTag(op))
	{
		_notes.Append(FormatString("Matrix \"@\": the objects its Cycles Object tag instances are not exported inside a multi-instance.", op->GetName())) iferr_return;
	}

	if (passing)
	{
		// Only what the objects below inherit.
		if (type == Ovolumeset)
			inherited.volumeSet = op;
	}
	else if (instanced)
	{
		// Nothing else of it renders: the particles themselves are replaced by the objects.
	}
	else if (type == Olight || type == Orslight || type == ID_LIGHT_OBJECT)
	{
		// A Redshift light carries the "used by a generator" mark itself, like a Hair object. A light
		// whose green check is off renders nothing (a dome light included), and its check does not
		// reach the lights below it (measured with the Standard renderer and Redshift).
		const maxon::Bool shines = (type == Orslight ? (inherited.visible && layerVisible) : renders) && IsLightSwitchedOn(op);
		if (shines && type == Orslight && IsSunOfRedshiftSky(op, _doc))
		{
			// The sun of a Redshift Sun & Sky that renders: the sky renders it (0.3.0; measured, such a
			// sun's own intensity changes nothing), environment_export.cpp writes its light. Turning the sun
			// turns the sky: like the sky itself it is written by a whole export only, and a step of the IPR
			// has to know that (without this a sun moved by a tool matched nothing and nothing followed).
			NoteFixed(inherited.ownerObject) iferr_return;
		}
		else if (shines && type == Orslight && GetIntParameter(op, REDSHIFT_LIGHT_TYPE, 0) == REDSHIFT_LIGHT_TYPE_DOME)
		{
			// A dome light is the environment, not a lamp: a candidate for the world, in the walk's order.
			AddWorldSource(WORLDPART::DOME, op, mg, inherited) iferr_return;
		}
		else if (shines && inherited.instanceSet == NOTOK)
		{
			// Octane's Daylight tag: its sky is a candidate for the world, its sun the light (0.4.0).
			if (FindOctaneDaylight(op))
			{
				AddWorldSource(WORLDPART::OCTANE, op, mg, inherited) iferr_return;
			}
			Leaf leaf;
			leaf.kind = LEAF::LIGHT;
			leaf.object = op;
			leaf.mg = mg;
			leaf.path = path;
			leaf.key = key;
			leaf.ownerObject = inherited.ownerObject;
			leaf.lineTag = inherited.lineTag;
			leaf.lineKey = inherited.lineKey;
			_leaves.Append(std::move(leaf)) iferr_return;
		}
		else if (shines)
		{
			_notes.Append(FormatString("Light \"@\": lights inside a multi-instance are not exported.", op->GetName())) iferr_return;
		}
	}
	else if (type == Orssky)
	{
		// Redshift's Sun & Sky (0.3.0): an environment of Redshift's like a dome light, added to the domes of
		// the roles it asks for (its contributions and its "Background" switch), its sun a light of its own.
		// Like a Redshift light it carries the "used by a generator" mark itself.
		if (inherited.visible && layerVisible && op->GetDeformMode())
		{
			AddWorldSource(WORLDPART::DOME, op, mg, inherited) iferr_return;
		}
	}
	else if (type == ID_ENVIRONMENT_OBJECT)
	{
		// The plugin's environment: a candidate for the world, in the walk's order, when it renders and its green check is on.
		if (renders && IsEnvironmentSwitchedOn(op))
		{
			AddEnvironmentSource(op, mg, inherited, key, !inCache && !instanceRoot && key == ObjectKey(op) && inherited.followable) iferr_return;
		}
	}
	else if (type == Oenvironment && renders && GetBoolParameter(op, ENVIRONMENT_FOGENABLE, false))
	{
		AddWorldSource(WORLDPART::FOG, op, mg, inherited) iferr_return;
	}
	else if (type == ID_FOG_OBJECT)
	{
		// The plugin's fog (objects/fog_object.h): no cache, a box of its own. Its green check counts
		// for it alone, as a light's does; its children are walked below as any.
		if (renders && IsFogSwitchedOn(op) && inherited.instanceSet != NOTOK)
		{
			_notes.Append(FormatString("Fog \"@\": a Cycles Fog inside a multi-instance is not exported.", op->GetName())) iferr_return;
		}
		else if (renders && IsFogSwitchedOn(op))
		{
			Leaf leaf;
			leaf.kind = LEAF::FOG;
			leaf.object = op;
			leaf.mg = mg;
			leaf.path = path;
			leaf.key = key;
			leaf.owner = inherited.owner;
			leaf.generated = inCache;
			leaf.ownerObject = inherited.ownerObject;
			leaf.lineTag = inherited.lineTag;
			leaf.lineKey = inherited.lineKey;
			leaf.tail = inherited.tail;
			leaf.followable = inherited.followable;
			TakeTags(leaf, inherited);
			leaf.octaneTag = inherited.octaneTag;
			leaf.visibility = inherited.visibility;
			_leaves.Append(std::move(leaf)) iferr_return;
		}
		// What the fog does not take from its own tags.
		for (const cinema::BaseTag* tag = op->GetFirstTag(); tag && renders; tag = tag->GetNext())
		{
			if (tag->IsInstanceOf(Ttexture))
			{
				_notes.Append(FormatString("Fog \"@\": its material is not used; a Cycles Fog renders with its own volume values.", op->GetName())) iferr_return;
				break;
			}
		}
		for (const cinema::BaseTag* tag = op->GetFirstTag(); tag && renders; tag = tag->GetNext())
		{
			if (tag->GetType() == ID_OBJECT_TAG && GetBoolParameter(tag, CYCLESOBJECT_VOLUME_ENABLE, false))
			{
				_notes.Append(FormatString("Fog \"@\": the Volume tab of its Cycles Object tag does nothing; the fog has these values itself.", op->GetName())) iferr_return;
				break;
			}
		}
	}
	else if (type == ID_PROXY_OBJECT)
	{
		// The plugin's proxy (objects/proxy_object.h): no cache; Blender shows the file it names at its place.
		// Its green check counts for it alone, as a fog's; its children are walked below as any. Inside a
		// multi-instance (and below a Cycles Scatter) it is shown once per copy.
		if (renders && IsProxySwitchedOn(op))
		{
			Leaf leaf;
			leaf.kind = LEAF::PROXY;
			leaf.object = op;
			leaf.mg = mg;
			leaf.path = path;
			leaf.key = key;
			leaf.owner = inherited.owner;
			leaf.generated = inCache;
			leaf.instanceSet = inherited.instanceSet;
			leaf.ownerObject = inherited.ownerObject;
			leaf.lineTag = inherited.lineTag;
			leaf.lineKey = inherited.lineKey;
			leaf.tail = inherited.tail;
			leaf.followable = inherited.followable;
			TakeTags(leaf, inherited);
			leaf.octaneTag = inherited.octaneTag;
			leaf.visibility = inherited.visibility;
			_leaves.Append(std::move(leaf)) iferr_return;
			// What the proxy does not take from its own tags.
			for (const cinema::BaseTag* tag = op->GetFirstTag(); tag; tag = tag->GetNext())
			{
				if (tag->IsInstanceOf(Ttexture))
				{
					_notes.Append(FormatString("Proxy \"@\": its material is not used; what a Cycles Proxy shows renders with the materials of its Blender file.", op->GetName())) iferr_return;
					break;
				}
			}
		}
	}
	else if (type == ID_SPLAT_OBJECT || type == OCTANE_GAUSSIAN_SPLAT)
	{
		// The plugin's splat object (objects/splat_object.h) and OctaneRender's (0.4.0): no cache; Blender shows the
		// file each names at its place. The green check counts for the object alone; its children are walked below as any.
		if (renders && op->GetDeformMode())
		{
			AddSplatLeaf(op, mg, inherited, path, key, inCache) iferr_return;
		}
	}
	else if (type == OCTANE_SCATTER_OBJECT || type == OCTANE_VOLUME_OBJECT)
	{
		// OctaneRender's Scatter (0.4.0; with the display "Object" it has a cache and so carries the "used by a generator" mark
		// itself) and volume object (no cache, its green check counts for it alone, its children are walked below).
		if (type == OCTANE_SCATTER_OBJECT && inherited.visible && layerVisible)
		{
			WalkOctaneScatter(op, inherited, path, key) iferr_return;
		}
		else if (type == OCTANE_VOLUME_OBJECT && renders && op->GetDeformMode())
		{
			AddOctaneVolumeLeaf(op, mg, inherited, path, key, inCache) iferr_return;
		}
	}
	else if (type == ID_SCATTER_OBJECT && IsScatterSwitchedOn(op))
	{
		// The plugin's scatter (objects/scatter_object.h): its children are its sources, shown at its copies. Like
		// every generator with a cache it carries the "used by a generator" mark itself, so that does not hide it.
		if (inherited.visible && layerVisible)
		{
			WalkScatter(op, mg, inherited, path, key, inCache) iferr_return;
		}
	}
	else if (type == Ovolume || (type == Orsvolume && !HoldsVolume(op->GetCache())))
	{
		// Redshift's Volume object carries the "used by a generator" mark itself, like a Redshift light, so that mark does not
		// hide it; its green check counts.
		const maxon::Bool shown = type == Ovolume ? renders : (inherited.visible && layerVisible && op->GetDeformMode() && RedshiftVolumeFile(op, _doc).IsPopulated());
		if (shown && inherited.instanceSet == NOTOK)
		{
			AddVolumeLeaf(op, mg, inherited, path, key) iferr_return;
		}
		else if (shown)
		{
			_notes.Append(FormatString("Volume \"@\": a volume inside a multi-instance is not exported.", op->GetName())) iferr_return;
		}
	}
	else if (type == Ohair || type == Ofpgroup)
	{
		// Hairs are generated when they are written; what the Hair object holds in its cache
		// (polygons, if it is set to generate any) is left alone.
		// A Hair object carries the "used by a generator" mark itself (it is input to its own
		// hairs), so that mark does not hide it.
		const maxon::Bool shown = type == Ohair ? (inherited.visible && layerVisible) : renders;
		if (shown && inherited.instanceSet == NOTOK)
		{
			Leaf leaf;
			leaf.kind = type == Ohair ? LEAF::HAIR : LEAF::PARTICLES;
			leaf.object = op;
			leaf.mg = mg;
			leaf.stack = inherited.stack;
			leaf.path = path;
			leaf.key = key;
			leaf.ownerObject = inherited.ownerObject;
			leaf.lineTag = inherited.lineTag;
			leaf.lineKey = inherited.lineKey;
			TakeTags(leaf, inherited);
			_leaves.Append(std::move(leaf)) iferr_return;
			NoteVisibility(type == Ohair ? "Hair"_s : "Particle group"_s, op, inherited.visibility) iferr_return;
		}
		else if (shown)
		{
			_notes.Append(FormatString(type == Ohair ? "Hair \"@\": hair inside a multi-instance is not exported."_s
				: "Particle group \"@\": particles inside a multi-instance are not exported."_s, op->GetName())) iferr_return;
		}
	}
	else if (type == XP_TRAIL)
	{
		// An X-Particles trail (0.4.0): the line object in its cache as curves with a width (ExportTrail). Its children are
		// walked below as any. Like a Hair object it carries the "used by a generator" mark itself; what counts is whether the
		// object above it makes something of it (a Sweep).
		const maxon::Bool shown = inherited.visible && layerVisible && !IsTrailInputOfParent(op);
		if (shown && inherited.instanceSet == NOTOK)
		{
			Leaf leaf;
			leaf.kind = LEAF::TRAIL;
			leaf.object = op;
			leaf.mg = mg;
			leaf.stack = inherited.stack;
			leaf.path = path;
			leaf.key = key;
			leaf.owner = inherited.owner;
			leaf.generated = inCache;
			leaf.ownerObject = inherited.ownerObject;
			leaf.lineTag = inherited.lineTag;
			leaf.lineKey = inherited.lineKey;
			leaf.visibility = inherited.visibility;
			TakeTags(leaf, inherited);
			_leaves.Append(std::move(leaf)) iferr_return;
			NoteVisibility("Trail"_s, op, inherited.visibility) iferr_return;
		}
		else if (shown)
		{
			_notes.Append(FormatString("Trail \"@\": an X-Particles trail inside a multi-instance is not exported.", op->GetName())) iferr_return;
		}
	}
	else if (type == XP_EMITTER && renders && EmitterParticlesRender(op))
	{
		// An X-Particles emitter whose particles render as spheres (0.4.0: GetEmitterSpheres; a bare one that something
		// links is dropped in Collect()). Its children are walked below as any.
		AddXParticlesLeaf(op, mg, inherited, path, key, inCache) iferr_return;
	}
	else if ((type == CYCLES4D_SKY || type == CYCLES4D_ENVIRONMENT) && _settings.cycles4dLights)
	{
		// Cycles 4D's sky and environment (0.4.0): their world (cycles4d_lights.h), not the Sky in a cyEnvironment's cache. Like
		// a Redshift light they carry the "used by a generator" mark themselves.
		if (inherited.visible && layerVisible && op->GetDeformMode())
		{
			AddWorldSource(WORLDPART::CYCLES4D, op, mg, inherited) iferr_return;
		}
	}
	else if (type == Osky || type == Obackground)
	{
		// (Cinema 4D's Background object since 0.3.0: what the camera sees, behind every other environment.)
		if (renders)
		{
			// A Sky with Octane's Environment tag is Octane's environment, its own material aside (0.4.0).
			const WORLDPART kind = type == Obackground ? WORLDPART::BACKGROUND : (FindOctaneEnvironmentTag(op) ? WORLDPART::OCTANE : WORLDPART::SKY);
			AddWorldSource(kind, op, mg, inherited) iferr_return;
		}
	}
	else if (type == Oinstance && GetIntParameter(op, INSTANCEOBJECT_RENDERINSTANCE_MODE, INSTANCEOBJECT_RENDERINSTANCE_MODE_NONE) != INSTANCEOBJECT_RENDERINSTANCE_MODE_NONE)
	{
		WalkRenderInstance(op, mg, inherited, path, key, layerVisible, renders) iferr_return;
	}
	else
	{
		if (type == Ovolumeset)
			inherited.volumeSet = op;
		cache = op->GetDeformCache();
		cacheIsDeformed = cache != nullptr;
		if (!cache)
			cache = op->GetCache();

		if (cache)
		{
			Inherited forCache = inherited;
			forCache.layerVisible = layerVisible;
			forCache.deformed = inherited.deformed || cacheIsDeformed;
			// The screen in a Cycles 4D light object's cache emits (0.4.0: AddMeshLeaf).
			forCache.cycles4dLight = _settings.cycles4dLights && IsCycles4DLightObject(op) ? op : inherited.cycles4dLight;
			// A "Render Perfect" sphere in a render document prepared by Cinema 4D before 2026.2
			// (see Inherited::sphereCache; measured with 2024.5).
			forCache.sphereCache = type == Osphere && !consumed;
			// MoGraph's colour per clone travels with the clones.
			CloneColors cloneColors;
			if (type == Omgcloner && !cacheIsDeformed)
			{
				const maxon::Bool found = ReadCloneColors(op, cloneColors.colors, cloneColors.offsets, cloneColors.indices) iferr_return;
				cloneColors.generator = op;
				if (found)
					forCache.clones = &cloneColors;
			}
			// A deformed copy sits exactly where the object is; a generator's cache has its own
			// matrix relative to the generator.
			if (!cacheIsDeformed && inherited.followable)
			{
				forCache.tail = ExtendTail(inherited.tail, cache->GetMl()) iferr_return;
			}
			Walk(cache, cacheIsDeformed ? mg : mg * cache->GetMl(), forCache, path, false, MixKeys(key, cacheIsDeformed ? 1 : 2), true) iferr_return;
		}
		else if (renders && type == Opolygon)
		{
			AddMeshLeaf(op, mg, inherited, path, key, inCache) iferr_return;
		}
	}

	// A Cycles Scatter's children are its sources, shown only at its copies (WalkScatter), in every mode of the
	// walk: also while it is only passed through; an Octane Scatter's (WalkOctaneScatter) switched on or off.
	if ((type == ID_SCATTER_OBJECT && IsScatterSwitchedOn(op)) || type == OCTANE_SCATTER_OBJECT)
		return maxon::OK;

	// Children inherit the visibility and material, but not a layer: a layer hides only the
	// objects assigned to it.
	Inherited forChildren = inherited;
	forChildren.layerVisible = inherited.layerVisible;
	forChildren.sphereCache = false;
	maxon::Int childCount = 0;
	if (clones)
	{
		for (const cinema::BaseObject* child = op->GetDown(); child; child = child->GetNext())
			++childCount;
	}
	maxon::UInt64 childIndex = 16;   // (above the 1 and 2 that stand for the two kinds of cache; item ids depend on it)
	maxon::Int position = 0;
	for (cinema::BaseObject* child = op->GetDown(); child; child = child->GetNext(), ++position)
	{
		// CollectOwners(): among the objects of the document only the way down to the ones asked for.
		if (_partial && !inCache && !_only.Contains(child) && !_onlyAbove.Contains(child))
			continue;
		Inherited forChild = forChildren;
		if (clones)
		{
			// The cache lists the clones in MoGraph's order. In multi-instance mode it holds one
			// real clone per kind in a group of its own instead; those are found by position.
			maxon::Int clone = NOTOK;
			if (childCount == clones->colors.GetCount())
			{
				clone = position;
			}
			else if (child->GetType() != Oinstance)
			{
				const cinema::Vector offset = child->GetMl().off;   // the groups in between sit at the generator's origin
				for (maxon::Int i = 0; i < clones->offsets.GetCount() && clone == NOTOK; ++i)
				{
					if ((clones->offsets[i] - offset).GetSquaredLength() < CLONE_MATCH_DISTANCE * CLONE_MATCH_DISTANCE)
						clone = i;
				}
				if (clone == NOTOK && child->GetType() == Onull)
					forChild.clones = clones;   // the group that holds the real clones
			}
			if (clone != NOTOK)
			{
				forChild.hasColor = true;
				forChild.color = clones->colors[clone];
				forChild.element = ElementRef { clones->generator, clones->indices[clone] };
			}
		}
		// An object of the document is the owner of what it shows; inside a cache the child's matrix
		// joins the tail.
		if (inCache && inherited.followable)
		{
			forChild.tail = ExtendTail(inherited.tail, child->GetMl()) iferr_return;
		}
		// (This product, from the top object's GetMl() down, is the one WalkMatrix() forms again.)
		Walk(child, mg * child->GetMl(), forChild, path, false, inCache ? MixKeys(key, childIndex++) : ObjectKey(child), inCache) iferr_return;
	}
	return maxon::OK;
}

//----------------------------------------------------------------------------------------
// What Write() remembers while it goes through the leaves.
//----------------------------------------------------------------------------------------
class SceneExporter::WriteState
{
public:
	WriteState(SceneWriter& w, cinema::BaseDocument* doc, const ExportSettings& settings) : writer(w), materials(w, doc, settings.bakeResolution)
	{
		materials.SetItemNames(settings.itemNames);    // names for a Cryptomatte manifest (ExportSettings::itemNames)
	}

	SceneWriter& writer;
	MaterialExporter materials;
	/// Meshes written so far, by what they were made from (object or content, and the materials' layout).
	maxon::HashMap<maxon::UInt64, maxon::String> meshIds;
	/// The object of the document whose leaf was the first with each of those (it names the mesh).
	maxon::HashMap<maxon::UInt64, const cinema::BaseObject*> meshOwners;
	/// Number of mesh leaves each generator of the document produced.
	maxon::HashMap<maxon::UInt64, maxon::Int> ownerCounts;
};

maxon::Result<void> SceneExporter::Resolve(const Leaf& leaf, WriteState& state, Resolved& resolved)
{
	iferr_scope;

	const cinema::PolygonObject* const mesh = static_cast<const cinema::PolygonObject*>(leaf.object);
	const maxon::Int32 polygonCount = mesh->GetPolygonCount();

	// Which materials each polygon shows: the texture tags in order. A later one covers an
	// earlier one, on the polygons of its selection or everywhere when it has none. If it has
	// an alpha channel, what was there stays below it. Such a pile of tags, bottom first, is a
	// "combination"; each one in use becomes a material slot of the mesh.
	maxon::BaseArray<maxon::BaseArray<maxon::Int32>> combinations;
	combinations.Append() iferr_return;   // 0: no tag at all, the default material
	maxon::BaseArray<maxon::Int32> polygonSlots;
	polygonSlots.Resize(polygonCount) iferr_return;
	for (maxon::Int32& slot : polygonSlots)
		slot = 0;
	const cinema::BaseTag* coveringTag = nullptr;
	const maxon::Int entryCount = leaf.stack != NOTOK ? _stacks[leaf.stack].GetCount() : 0;
	for (maxon::Int32 e = 0; e < entryCount; ++e)
	{
		const TextureEntry& entry = _stacks[leaf.stack][e];
		const cinema::BaseSelect* selection = nullptr;
		if (entry.restriction.IsPopulated())
		{
			for (const cinema::BaseTag* tag = mesh->GetFirstTag(); tag && !selection; tag = tag->GetNext())
			{
				if (tag->GetType() == Tpolygonselection && tag->GetName() == entry.restriction)
					selection = static_cast<const cinema::SelectionTag*>(tag)->GetBaseSelect();
			}
			if (!selection)
				continue;   // a tag naming a selection the object does not have shows nowhere
		}
		else
		{
			coveringTag = entry.tag;
		}

		// What each combination becomes with this tag on top; worked out when first needed.
		const maxon::Bool keepsBelow = MaterialExporter::HasAlpha(entry.material);
		maxon::BaseArray<maxon::Int32> becomes;
		becomes.Resize(combinations.GetCount()) iferr_return;
		for (maxon::Int32& index : becomes)
			index = NOTOK;
		const maxon::Int32 segmentCount = selection ? selection->GetSegments() : 1;
		for (maxon::Int32 segment = 0; segment < segmentCount; ++segment)
		{
			maxon::Int32 from = 0;
			maxon::Int32 to = polygonCount - 1;
			if (selection && !selection->GetRange(segment, polygonCount, &from, &to))
				continue;
			for (maxon::Int32 i = from; i <= to && i < polygonCount; ++i)
			{
				const maxon::Int32 old = polygonSlots[i];
				if (becomes[old] == NOTOK)
				{
					maxon::BaseArray<maxon::Int32> pile;
					if (keepsBelow)
					{
						pile.CopyFrom(combinations[old]) iferr_return;
					}
					pile.Append(e) iferr_return;
					for (maxon::Int32 c = 0; c < combinations.GetCount() && becomes[old] == NOTOK; ++c)
					{
						if (combinations[c].IsEqual(pile))
							becomes[old] = c;
					}
					if (becomes[old] == NOTOK)
					{
						becomes[old] = maxon::Int32(combinations.GetCount());
						combinations.Append(std::move(pile)) iferr_return;
					}
				}
				polygonSlots[i] = becomes[old];
			}
		}
	}

	// Keep only the combinations some polygon uses; they are the slots.
	maxon::BaseArray<maxon::Int32> slotCombinations;
	{
		maxon::BaseArray<maxon::Int32> newIndex;
		newIndex.Resize(combinations.GetCount()) iferr_return;
		for (maxon::Int32& index : newIndex)
			index = NOTOK;
		for (maxon::Int32& slot : polygonSlots)
		{
			if (newIndex[slot] == NOTOK)
			{
				newIndex[slot] = maxon::Int32(slotCombinations.GetCount());
				slotCombinations.Append(slot) iferr_return;
			}
			slot = newIndex[slot];
		}
		if (slotCombinations.IsEmpty())
		{
			slotCombinations.Append(0) iferr_return;
		}
		if (slotCombinations.GetCount() <= 1)
			polygonSlots.Reset();
	}

	MeshMaterials meshMaterials;
	meshMaterials.slotCount = maxon::Int32(slotCombinations.GetCount());
	meshMaterials.polygonSlots = polygonSlots.IsEmpty() ? nullptr : polygonSlots.GetFirst();
	// A texture tag uses the UVW tag that follows it on the object, when there are several.
	if (coveringTag && coveringTag->GetObject() == leaf.object)
	{
		for (const cinema::BaseTag* tag = coveringTag->GetNext(); tag && !meshMaterials.renderUv; tag = tag->GetNext())
		{
			if (tag->IsInstanceOf(Tuvw))
				meshMaterials.renderUv = static_cast<const cinema::UVWTag*>(tag);
		}
	}

	// One polygon object reached several times (render instances), and equal copies inside a
	// generator that makes many, are one mesh. Comparing content costs a pass over the mesh, so
	// it is only done where copies are likely.
	const auto* const ownerCount = state.ownerCounts.Find(leaf.owner);
	const maxon::Bool compareContent = leaf.generated && (leaf.hasColor || leaf.instanceSet != NOTOK || (ownerCount && ownerCount->GetValue() >= BATCH_MINIMUM));
	// (The seed spells "obj", so that an address never meets a hash of content.)
	maxon::UInt64 meshKey = compareContent ? HashMeshContent(mesh, MESHHASH::BYTES) : MixKeys(maxon::UInt64(reinterpret_cast<maxon::UInt>(leaf.object)), 0x6F626A);
	if (meshMaterials.polygonSlots)
		meshKey = HashBytes(reinterpret_cast<const maxon::Char*>(meshMaterials.polygonSlots), maxon::Int(polygonCount) * SIZEOF(maxon::Int32), meshKey);
	if (meshMaterials.renderUv)
	{
		maxon::Int uvIndex = 0;
		for (const cinema::BaseTag* tag = mesh->GetFirstTag(); tag && tag != meshMaterials.renderUv; tag = tag->GetNext())
			uvIndex += tag->IsInstanceOf(Tuvw) ? 1 : 0;
		meshKey = MixKeys(meshKey, maxon::UInt64(uvIndex) + 1);
	}

	if (const auto* const known = state.meshIds.Find(meshKey))
	{
		resolved.meshId = known->GetValue();
		// A mesh shared because two objects of the document made the same content: which of them names it
		// follows from the whole walk, so neither can be written again by itself.
		const auto* const first = state.meshOwners.Find(meshKey);
		if (compareContent && first && first->GetValue() != leaf.ownerObject)
		{
			NoteFixed(first->GetValue()) iferr_return;
			NoteFixed(leaf.ownerObject) iferr_return;
		}
	}
	else
	{
		const maxon::Float64 started = cinema::GeGetMilliSeconds();
		resolved.meshId = KeyId("mesh_", leaf.key);
		MeshMotion meshMotion;
		if (_motionOpen && _motionClose)
		{
			const maxon::BaseArray<cinema::Vector32>* const open = _motionOpen->FindPoints(leaf.key);
			const maxon::BaseArray<cinema::Vector32>* const close = _motionClose->FindPoints(leaf.key);
			if (open && close && open->GetCount() == close->GetCount())
			{
				meshMotion.open = open->GetFirst();
				meshMotion.close = close->GetFirst();
				meshMotion.count = maxon::Int32(open->GetCount());
			}
		}
		// The IPR: a mesh made from what Blender's copy was made from is left as Blender holds it.
		const maxon::Bool reusable = (_settings.reuse || _settings.noteSources) && !meshMotion.open;
		const maxon::UInt64 signature = reusable ? MeshSignature(leaf, resolved.meshId, meshMaterials, true) : 0;
		maxon::Bool hasGeometry = reusable && _settings.reuse && state.writer.KeepMesh(*_settings.reuse, resolved.meshId, signature);
		if (hasGeometry)
		{
			++_stats.meshesKept;
		}
		else
		{
			hasGeometry = ExportMesh(state.writer, _coords, mesh, resolved.meshId, meshMaterials, meshMotion) iferr_return;
			// Read again: the export asked for the mesh's data, after which Cinema 4D 2027 gives some
			// tags of a generated mesh another data hash (SceneWriter::NoteMeshSource).
			if (hasGeometry && reusable)
				state.writer.NoteMeshSource(resolved.meshId, signature, MeshSignature(leaf, resolved.meshId, meshMaterials, false));
			++_stats.meshesExported;
		}
		if (!hasGeometry)
			resolved.meshId = maxon::String();
		state.meshIds.Insert(meshKey, resolved.meshId) iferr_return;
		state.meshOwners.Insert(meshKey, leaf.ownerObject) iferr_return;
		if (hasGeometry)
		{
			NoteOwned(leaf.ownerObject, resolved.meshId) iferr_return;
			NoteOwned(leaf.ownerObject, resolved.meshId + ".points"_s) iferr_return;
		}
		_stats.meshMilliseconds += cinema::GeGetMilliSeconds() - started;
	}
	if (resolved.meshId.IsEmpty())
		return maxon::OK;

	// The material items must be written before the object that refers to them.
	for (maxon::Int32 combination : slotCombinations)
	{
		maxon::BaseArray<MaterialLayer> layers;
		for (maxon::Int32 e : combinations[combination])
		{
			const TextureEntry& entry = _stacks[leaf.stack][e];
			MaterialLayer layer;
			layer.material = entry.material;
			layer.mapping = TextureMapping::Read(entry.tag);
			layers.Append(layer) iferr_return;
		}
		// Polygons without a material show the object's display colour where it has one (0.3.0).
		cinema::Vector displayColor;
		const maxon::Bool displayed = layers.IsEmpty() && GetDisplayColor(leaf.object, leaf.ownerObject, displayColor);
		// The Octane Object tag's general visibility dissolves what the object wears (0.5.0: scene/octane_object.h).
		const maxon::Float64 dissolve = GetOctaneGeneralVisibility(leaf.octaneTag);
		maxon::String materialId;
		if (leaf.cycles4dLight)
		{
			// The screen of a Cycles 4D light object: its radiance, whatever it wears (0.4.0: scene/cycles4d_lights.h).
			materialId = state.materials.GetEmissionMaterialId(Cycles4DLightRadiance(leaf.cycles4dLight, _colors, _settings.lightMultiplier)) iferr_return;
		}
		else if (displayed)
		{
			materialId = state.materials.GetDisplayColorMaterialId(displayColor, dissolve) iferr_return;
		}
		else
		{
			materialId = state.materials.GetMaterialId(layers, dissolve) iferr_return;
		}
		resolved.materialIds.Append(materialId) iferr_return;
		if (const maxon::BaseArray<maxon::String>* const reads = state.materials.GetReads(materialId))
		{
			for (const maxon::String& name : *reads)
			{
				if (!resolved.reads.Contains(name))
				{
					resolved.reads.Append(name) iferr_return;
				}
				if (state.materials.IsAnnounced(name) && !resolved.announce.Contains(name))
				{
					resolved.announce.Append(name) iferr_return;
				}
			}
		}
	}
	resolved.objectKeys = resolved.reads.Contains(maxon::String(OBJECT_NAME_KEY)) || resolved.reads.Contains(maxon::String(OBJECT_ID_KEY));
	return maxon::OK;
}

// A number as JSON text, as JsonWriter writes one.
static maxon::String NumberText(maxon::Float64 value)
{
	return JsonNumber(value);
}

maxon::Result<void> SceneExporter::NoteUnserved(SceneWriter& writer, const maxon::String& name, const cinema::BaseObject* object)
{
	iferr_scope;
	if (_unserved.Contains(name))
		return maxon::OK;
	_unserved.Append(name) iferr_return;
	writer.Warn(FormatString("Object \"@\": its material reads the attribute \"@\", which the object does not have (no particle or clone data, "
		"user data, vertex map or vertex colour of that name); the node's default is used there, as in Redshift. "
		"Other objects without it are not named.", object ? object->GetName() : maxon::String(), name));
	return maxon::OK;
}

maxon::Result<void> SceneExporter::NoteParticleReads(SceneWriter& writer, const maxon::BaseArray<maxon::String>* reads, const MaterialExporter& materials,
	const cinema::BaseObject* group)
{
	iferr_scope;
	for (maxon::Int n = 0; reads && n < reads->GetCount(); ++n)
	{
		const maxon::String& name = (*reads)[n];
		const ELEMENT which = FindElementAttribute(name);
		if ((which == ELEMENT::COUNT || !ELEMENT_ATTRIBUTES[maxon::Int(which)].particle) && materials.IsAnnounced(name))
		{
			NoteUnserved(writer, name, group) iferr_return;
		}
	}
	return maxon::OK;
}

maxon::Result<void> SceneExporter::JoinReads(SceneWriter& writer, const maxon::BaseArray<Resolved>& parts, const InstanceSet& set, const Leaf& first,
	Resolved& joined, maxon::BaseArray<ElementRef>& elements, CopyData& copies)
{
	iferr_scope;
	for (const Resolved& part : parts)
	{
		for (const maxon::String& name : part.reads)
		{
			if (!joined.reads.Contains(name))
			{
				joined.reads.Append(name) iferr_return;
			}
		}
		for (const maxon::String& name : part.announce)
		{
			if (!joined.announce.Contains(name))
			{
				joined.announce.Append(name) iferr_return;
			}
		}
	}
	if (joined.reads.IsEmpty())
		return maxon::OK;
	const maxon::Int copyCount = set.matrices->GetCount();
	elements.EnsureCapacity(copyCount) iferr_return;
	for (maxon::Int i = 0; i < copyCount; ++i)
	{
		elements.Append(set.source ? ElementRef { set.source, set.indices ? (*set.indices)[i] : maxon::Int32(i) } : first.element) iferr_return;
	}
	copies.reads = &joined.reads;
	copies.announce = &joined.announce;
	copies.elements = &elements;
	copies.object = first.object;
	copies.properties = LeafProperties(writer, first, joined, true, &elements) iferr_return;
	return maxon::OK;
}

// The area of a polygon object's own polygons in square metres: its points as they are, its matrix (and so its scale) left out,
// as an Octane emission without "Surface brightness" spreads its power (OBJECT_SURFACE_AREA). A quadrangle counts as two triangles.
static maxon::Float64 SurfaceArea(const cinema::BaseObject* object, maxon::Float64 metresPerUnit)
{
	if (!object || !object->IsInstanceOf(Opolygon))
		return 0.0;
	const cinema::PolygonObject* const mesh = static_cast<const cinema::PolygonObject*>(object);
	const cinema::Vector* const points = mesh->GetPointR();
	const cinema::CPolygon* const polygons = mesh->GetPolygonR();
	const maxon::Int32 pointCount = mesh->GetPointCount();
	if (!points || !polygons)
		return 0.0;
	maxon::Float64 area = 0.0;
	for (maxon::Int32 i = 0; i < mesh->GetPolygonCount(); ++i)
	{
		const cinema::CPolygon& polygon = polygons[i];
		if (polygon.a >= pointCount || polygon.b >= pointCount || polygon.c >= pointCount || polygon.d >= pointCount)
			continue;
		const cinema::Vector& a = points[polygon.a];
		area += 0.5 * Cross(points[polygon.b] - a, points[polygon.c] - a).GetLength();
		if (polygon.c != polygon.d)
			area += 0.5 * Cross(points[polygon.c] - a, points[polygon.d] - a).GetLength();
	}
	return area * metresPerUnit * metresPerUnit;
}

maxon::Result<maxon::String> SceneExporter::LeafProperties(SceneWriter& writer, const Leaf& leaf, const Resolved& resolved, maxon::Bool perCopy,
	const maxon::BaseArray<ElementRef>* copyElements)
{
	iferr_scope;
	maxon::String text;
	const auto add = [&text](const maxon::String& name, const maxon::String& value)
	{
		text += (text.IsEmpty() ? "{"_s : ","_s) + JsonQuoted(name) + ":"_s + value;
	};
	// Where a Redshift user data node reads the name, that it is there (PresenceAttribute): the node's default where not.
	const auto present = [&add, &resolved](const maxon::String& name)
	{
		if (resolved.announce.Contains(name))
			add(PresenceAttribute(name), "1"_s);
	};
	for (const maxon::String& name : resolved.reads)
	{
		// The keys of Redshift's random nodes (per copy in an instancer: its `floats`); every object and copy has them.
		if (name == maxon::String(OBJECT_NAME_KEY))
		{
			if (!perCopy)
				add(name, NumberText(leaf.nameKey));
			present(name);
			continue;
		}
		if (name == maxon::String(OBJECT_ID_KEY))
		{
			if (!perCopy)
				add(name, FormatString("@", leaf.objectId));
			present(name);
			continue;
		}
		// The area an Octane emission spreads its power over: the object's (in an instancer, of what the copies show).
		if (name == maxon::String(OBJECT_SURFACE_AREA))
		{
			const maxon::Float64 area = SurfaceArea(leaf.object, _coords.GetScale());
			if (area <= 0.0)
			{
				_notes.Append(FormatString("Object \"@\": it has no polygons with an area, so an Octane emission without \"Surface brightness\" emits nothing from it.",
					leaf.object ? leaf.object->GetName() : maxon::String())) iferr_return;
			}
			add(name, NumberText(area));
			continue;
		}
		// What a Redshift material's displacement asks of the object (0.4.0): the factor its Redshift Object tag gives
		// (0 where Redshift's render settings switch displacement off), and the tag's limit, or a number no scene reaches.
		if (name == maxon::String(OBJECT_RS_DISPLACEMENT))
		{
			const cinema::BaseVideoPost* const redshift = FindRedshiftRenderer(_doc);
			// (The Redshift of Cinema 4D 2024 has one switch for tessellation and displacement instead.)
			const maxon::Int32 enabled = redshift ? GetIntParameter(redshift, REDSHIFT_RENDERER_DISPLACEMENT_ENABLE, NOTOK) : 1;
			const maxon::Bool on = enabled != NOTOK ? enabled != 0 : GetBoolParameter(redshift, REDSHIFT_RENDERER_DISPLACEMENT_ENABLE_OLD, true);
			add(name, NumberText(on ? leaf.rsDisplacement : 0.0));
			continue;
		}
		if (name == maxon::String(OBJECT_RS_DISPLACEMENT_MAX))
		{
			add(name, NumberText(leaf.rsDisplacementMax >= 0.0 ? leaf.rsDisplacementMax : 1e9));
			continue;
		}
		// The Octane Object tag's instance ID, which Octane's Instance Range and Instance Highlight read (0.5.0).
		if (name == maxon::String(OBJECT_OCTANE_INSTANCE_ID))
		{
			add(name, FormatString("@", GetOctaneInstanceId(leaf.octaneTag)));
			// Octane gives copies IDs of its own (measured: a Cloner's copies render an Instance Range of 1, inverted or not).
			if (perCopy && leaf.ownerObject)
			{
				writer.Warn(FormatString("Object \"@\": Octane's instance IDs of its copies are not translated; an Instance Range or Instance Highlight reads the "
					"Octane Object tag's ID of what they show.", leaf.ownerObject->GetName()));
			}
			continue;
		}
		// An object setting, not a property (WithMaterialSettings).
		if (name == maxon::String(OBJECT_SHADOW_CATCHER))
			continue;
		// What is known per particle and per clone (per copy in an instancer: its `attributes`).
		const ELEMENT which = FindElementAttribute(name);
		if (which != ELEMENT::COUNT)
		{
			maxon::Float32 numbers[4];
			if (perCopy)
			{
				// (The copies of one instancer are of one kind: they all have it or none, WriteInstancer.)
				for (maxon::Int i = 0; copyElements && i < copyElements->GetCount(); ++i)
				{
					if (_elements.Read((*copyElements)[i], which, numbers))
					{
						present(name);
						break;
					}
				}
				continue;
			}
			if (_elements.Read(leaf.element, which, numbers))
			{
				const maxon::Int size = ELEMENT_ATTRIBUTES[maxon::Int(which)].size;
				maxon::String value = size > 1 ? "["_s : maxon::String();
				for (maxon::Int i = 0; i < size; ++i)
					value += (i ? ","_s : maxon::String()) + NumberText(maxon::Float64(numbers[i]));
				add(name, size > 1 ? value + "]"_s : value);
				present(name);
			}
			else if (resolved.announce.Contains(name))
			{
				NoteUnserved(writer, name, leaf.object) iferr_return;
			}
			continue;
		}
		// (MoGraph's colour is the instancer's `colors`, sent whenever the copies have one.)
		if (name == "mograph_color"_s)
			continue;
		// The user's own: user data of that name on the object or above it. (A vertex map or vertex
		// colour of that name is the mesh's; the material reads it from there.)
		maxon::Float64 values[4];
		maxon::Int count = 0;
		maxon::Bool whole = false;
		if (FindUserData(leaf.object, name, _colors.IsOcio() ? DEFAULT_GREY_OCIO : 0.604, values, count, whole))
		{
			if (count == 1)
				add(name, whole ? FormatString("@", maxon::Int64(values[0])) : NumberText(values[0]));
			else
				add(name, "["_s + NumberText(values[0]) + ","_s + NumberText(values[1]) + ","_s + NumberText(values[2]) + "]"_s);
			present(name);
		}
		else if (resolved.announce.Contains(name) && !HasVertexData(leaf.object, name))
		{
			NoteUnserved(writer, name, leaf.object) iferr_return;
		}
	}
	if (text.IsPopulated())
		text += "}"_s;
	return text;
}

// The mesh items of a leaf follow from its polygon object (all that ExportMesh reads), the material
// slot of each polygon, the UVW set textures use, the document's unit and the mesh id. For an object
// of the document itself its identity stands for its content: its address, GUID and the dirty counts
// of the object and its tags changed with every edit measured, also without MSG_UPDATE and through
// undo and redo (docs/reference/c4d-sdk.md, "Skipping unchanged meshes in the IPR"). What a generator,
// a deformer or an instance makes can be made anew at the same address with the same counts
// (measured: an instance's copy after a redo), so its content is hashed in full.
//
// An object of the document that is animated, or carries a tag other than plain data, could change
// its points while it is evaluated without anything Cinema 4D records (Point Level Animation, an
// expression such as a Python or XPresso tag, a Pose Morph: none of them tried): it is hashed too.
static maxon::Bool IsIdentityEnough(const cinema::BaseObject* op)
{
	if (op->GetFirstCTrack())
		return false;
	for (const cinema::BaseTag* tag = op->GetFirstTag(); tag; tag = tag->GetNext())
	{
		switch (tag->GetType())
		{
			case Tpoint: case Tpolygon: case Tuvw: case Tnormal: case Tphong: case Tvertexmap: case Tvertexcolor: case Ttangent:
			case Tpolygonselection: case Tpointselection: case Tedgeselection: case Ttexture: case Tcompositing: case Tdisplay:
			case Tprotection: case Tannotation: case ID_OBJECT_TAG:
				break;
			default:
				return false;
		}
		if (tag->GetFirstCTrack())
			return false;
	}
	return true;
}

// What a generator or deformer made is hashed through Cinema 4D's own hashes of its arrays
// (MESHHASH::DATA_HASH): they changed with every change of the content measured (more than 55 kinds of
// change, 2024 and 2027), cost nothing per polygon, and do not ask for the data, which in Cinema 4D 2027
// costs a generated mesh's tag its data and the view a redraw of the mesh. An object of the document that is hashed "when in doubt" is hashed byte by byte as before:
// whatever writes its points while it is evaluated might do so without Cinema 4D's hash noticing.
maxon::UInt64 SceneExporter::MeshSignature(const Leaf& leaf, const maxon::String& meshId, const MeshMaterials& materials, maxon::Bool count)
{
	const cinema::PolygonObject* const mesh = static_cast<const cinema::PolygonObject*>(leaf.object);
	const maxon::Bool own = !leaf.generated && !leaf.deformed && IsIdentityEnough(mesh);
	const maxon::Bool made = (leaf.generated || leaf.deformed) && !_settings.hashBytes;
	if (own && count)
		++_stats.meshesByIdentity;
	if (made && count)
		++_stats.meshesByDataHash;
	maxon::UInt64 hash = own ? MixKeys(HashMeshIdentity(mesh), 1) : made ? MixKeys(HashMeshContent(mesh, MESHHASH::DATA_HASH), 3) : MixKeys(HashMeshContent(mesh, MESHHASH::BYTES), 2);
	hash = MixKeys(hash, maxon::UInt64(meshId.GetHashCode()));
	hash = MixKeys(hash, maxon::UInt64(materials.slotCount));
	if (materials.polygonSlots)
		hash = HashBytes(reinterpret_cast<const maxon::Char*>(materials.polygonSlots), maxon::Int(mesh->GetPolygonCount()) * SIZEOF(maxon::Int32), hash);
	maxon::Int uvIndex = -1;
	if (materials.renderUv)
	{
		uvIndex = 0;
		for (const cinema::BaseTag* tag = mesh->GetFirstTag(); tag && tag != materials.renderUv; tag = tag->GetNext())
			uvIndex += tag->IsInstanceOf(Tuvw) ? 1 : 0;
	}
	hash = MixKeys(hash, maxon::UInt64(uvIndex + 2));
	const maxon::Float64 scale = _coords.GetScale();
	maxon::UInt64 scaleBits = 0;
	maxon::MemCopyType(reinterpret_cast<maxon::Char*>(&scaleBits), reinterpret_cast<const maxon::Char*>(&scale), 8);
	return MixKeys(hash, scaleBits);
}

// Whether a Cycles Object tag keeps @p light away: in its list (@p listId) of the mode @p modeId, an
// exclude list that names the light or an include list that does not. The two lists' modes have the
// same values.
static_assert(CYCLESOBJECT_SHADOW_LINKING_MODE_EXCLUDE == CYCLESOBJECT_LINKING_MODE_EXCLUDE
	&& CYCLESOBJECT_SHADOW_LINKING_MODE_INCLUDE == CYCLESOBJECT_LINKING_MODE_INCLUDE, "The shadow list's modes are the light list's.");
static maxon::Bool TagKeepsLight(const cinema::BaseDocument* doc, const cinema::BaseTag* tag, maxon::Int32 modeId, maxon::Int32 listId,
	const cinema::BaseObject* light)
{
	maxon::Bool names = false;
	const cinema::GeData tagData = GetParameterData(tag, listId);
	if (const cinema::InExcludeData* const lights = tagData.GetCustomDataType<cinema::InExcludeData>())
	{
		for (maxon::Int32 i = 0; i < lights->GetObjectCount() && !names; ++i)
			names = lights->ObjectFromIndex(doc, i) == light;
	}
	const maxon::Bool include = GetIntParameter(tag, modeId, CYCLESOBJECT_LINKING_MODE_EXCLUDE) == CYCLESOBJECT_LINKING_MODE_INCLUDE;
	return include != names;
}

// A Cinema 4D light's list has four switches per object (light, shadow and what is below it are among them; which is which was
// not measured): where an entry's are not all on, as they are made, the console says that they do not count. Not for a light whose
// list is not read (GetLightLinking: a Cycles Light tag's list replaces it, or Octane's render settings leave it out).
static void NoteListSwitches(SceneWriter& writer, const cinema::BaseDocument* doc, const cinema::BaseObject* light)
{
	if (light->GetType() != Olight || (IsOctaneLight(light) && !OctaneFollowsLightLists(doc)))
		return;
	const cinema::BaseTag* const tag = FindLightTag(light);
	if (tag && GetBoolParameter(tag, CYCLESLIGHTTAG_LINKING_ENABLE, false))
		return;
	const cinema::GeData data = GetParameterData(light, LIGHT_EXCLUSION_LIST);
	const cinema::InExcludeData* const list = data.GetCustomDataType<cinema::InExcludeData>();
	for (maxon::Int32 i = 0; list && i < list->GetObjectCount(); ++i)
	{
		if (!list->ObjectFromIndex(doc, i) || (list->GetFlags(i) & LIGHT_LIST_SWITCHES) == LIGHT_LIST_SWITCHES)
			continue;
		writer.Warn(FormatString("Light \"@\": the switches per object in the list of its Project tab are not translated; every object listed counts for the light, "
			"for its shadow and with everything below it.", light->GetName()));
		return;
	}
}

maxon::Result<void> SceneExporter::CombineLinking(maxon::Bool include, const maxon::BaseArray<maxon::String>& listed,
	const maxon::BaseArray<maxon::String>& kept, maxon::Bool& resultInclude, maxon::BaseArray<maxon::String>& result)
{
	iferr_scope;
	resultInclude = include;
	result.Reset();
	if (include)
	{
		// The light reaches what it lists, less what the tags keep away.
		for (const maxon::String& itemId : listed)
		{
			if (!kept.Contains(itemId))
			{
				result.Append(itemId) iferr_return;
			}
		}
	}
	else
	{
		result.CopyFrom(listed) iferr_return;
		for (const maxon::String& itemId : kept)
		{
			if (!result.Contains(itemId))
			{
				result.Append(itemId) iferr_return;
			}
		}
	}
	return maxon::OK;
}

// Whether two lists name the same items (in any order).
static maxon::Bool SameItems(const maxon::BaseArray<maxon::String>& a, const maxon::BaseArray<maxon::String>& b)
{
	if (a.GetCount() != b.GetCount())
		return false;
	for (const maxon::String& itemId : a)
	{
		if (!b.Contains(itemId))
			return false;
	}
	return true;
}

maxon::Result<maxon::Bool> SceneExporter::GetLightLinking(const Leaf& light, const maxon::BaseArray<maxon::String>& itemIds, LightLinking& linking) const
{
	iferr_scope;

	// The light's own list (the Cycles Light keeps it under ids of its own, with the modes the other way round). Of
	// Cinema 4D's lights and the Cycles Light a listed object counts for the light and its shadows alike, and for
	// everything below it (a Cinema 4D light's switches per object are named, NoteListSwitches); an include list
	// without an object lights everything. A Redshift
	// light's list (0.3.0) has three switches per object, measured with Redshift 2027.0.0
	// (docs/reference/c4d-sdk.md, "Light linking and shadow linking"): whether the light lights it, whether it casts
	// the light's shadow, and whether the objects below it count too; an include list lights, and lets cast shadows,
	// only what it names with those switches, nothing when it names nothing.
	const maxon::Int32 lightType = light.object->GetType();
	// A Cycles Light tag whose Light Linking tab is on (0.5.0) replaces the light's own list with its own, which has the Cycles Light
	// object's ids and meaning, whatever the light is (as the tag's other tabs win over the light's own values).
	const cinema::BaseTag* const lightTag = lightType == ID_LIGHT_OBJECT ? nullptr : FindLightTag(light.object);
	const maxon::Bool tagList = lightTag && GetBoolParameter(lightTag, CYCLESLIGHTTAG_LINKING_ENABLE, false);
	static_assert(maxon::Int32(CYCLESLIGHTTAG_LINKING_MODE) == maxon::Int32(CYCLESLIGHT_LINKING_MODE) &&
		maxon::Int32(CYCLESLIGHTTAG_LINKING_LIST) == maxon::Int32(CYCLESLIGHT_LINKING_LIST) &&
		maxon::Int32(CYCLESLIGHTTAG_LINKING_MODE_INCLUDE) == maxon::Int32(CYCLESLIGHT_LINKING_MODE_INCLUDE), "The light tag's list is the Cycles Light object's.");
	const cinema::BaseList2D* const listOwner = tagList ? static_cast<const cinema::BaseList2D*>(lightTag) : light.object;
	// An Octane light follows its Project tab only while the render settings' "C4D Light Linking" is on (0.4.0: measured); the Octane
	// Object tags' light pass masks count whatever it says (0.5.0: measured, scene/octane_object.h).
	const maxon::Bool ownList = tagList || !IsOctaneLight(light.object) || OctaneFollowsLightLists(_doc);
	const maxon::Int32 pass = GetOctaneLightPass(light.object);
	const maxon::Bool own = lightType == ID_LIGHT_OBJECT || tagList;
	const maxon::Bool redshift = lightType == Orslight && !tagList;
	const cinema::GeData data = ownList ? GetParameterData(listOwner, own ? CYCLESLIGHT_LINKING_LIST : redshift ? maxon::Int32(REDSHIFT_LIGHT_EXCLUSION_LIST) :
		maxon::Int32(LIGHT_EXCLUSION_LIST)) : cinema::GeData();
	const cinema::InExcludeData* const list = data.GetCustomDataType<cinema::InExcludeData>();
	const maxon::Int32 count = list ? list->GetObjectCount() : 0;
	struct Listed
	{
		const cinema::BaseList2D* object;
		maxon::Int32 flags;
	};
	static const maxon::Int32 ALL_FLAGS = REDSHIFT_LIST_ILLUMINATION | REDSHIFT_LIST_SHADOWS | REDSHIFT_LIST_HIERARCHY;
	maxon::BaseArray<Listed> listed;
	for (maxon::Int32 i = 0; i < count; ++i)
	{
		if (const cinema::BaseList2D* const entry = list->ObjectFromIndex(_doc, i))
		{
			listed.Append(Listed { entry, redshift ? list->GetFlags(i) : ALL_FLAGS }) iferr_return;
		}
	}
	// (Without its own list the light lights everything but what the masks keep from it.)
	maxon::Bool includes = false;
	if (ownList && own)
		includes = GetIntParameter(listOwner, CYCLESLIGHT_LINKING_MODE, CYCLESLIGHT_LINKING_MODE_EXCLUDE) == CYCLESLIGHT_LINKING_MODE_INCLUDE;
	else if (ownList && redshift)
		includes = GetIntParameter(light.object, REDSHIFT_LIGHT_EXCLUSION_MODE, REDSHIFT_LIGHT_EXCLUSION_MODE_EXCLUDE) == REDSHIFT_LIGHT_EXCLUSION_MODE_INCLUDE;
	else if (ownList)
		includes = GetIntParameter(light.object, LIGHT_EXCLUSION_MODE, LIGHT_EXCLUSION_MODE_EXCLUDE) == LIGHT_EXCLUSION_MODE_INCLUDE;
	const maxon::Bool include = includes && (redshift || !listed.IsEmpty());
	// A listed object stands for itself, and with the switch for the objects below it (always outside Redshift) for those.
	maxon::BaseArray<maxon::String> listedItems;
	maxon::BaseArray<maxon::String> listedShadowItems;
	for (maxon::Int index = 0; index < _leaves.GetCount() && !listed.IsEmpty(); ++index)
	{
		if (index >= itemIds.GetCount() || itemIds[index].IsEmpty())
			continue;
		const cinema::BaseObject* const first = _leaves[index].ownerObject;
		maxon::Bool lit = false;
		maxon::Bool shadowing = false;
		for (const cinema::BaseObject* op = first; op; op = op->GetUp())
		{
			for (const Listed& entry : listed)
			{
				if (entry.object != op || (op != first && !(entry.flags & REDSHIFT_LIST_HIERARCHY)))
					continue;
				lit = lit || (entry.flags & REDSHIFT_LIST_ILLUMINATION) != 0;
				shadowing = shadowing || (entry.flags & REDSHIFT_LIST_SHADOWS) != 0;
			}
		}
		if (lit && !listedItems.Contains(itemIds[index]))
		{
			listedItems.Append(itemIds[index]) iferr_return;
		}
		if (shadowing && !listedShadowItems.Contains(itemIds[index]))
		{
			listedShadowItems.Append(itemIds[index]) iferr_return;
		}
	}
	// Blender lights everything with an include list that holds nothing (its depsgraph_light_linking.cc: no included
	// set means all of them); a list holding the light itself, which shades nothing, lights nothing.
	const maxon::String self = KeyId("light_", light.key);

	// The objects whose Cycles Object tag keeps this light away, and those whose tag keeps its
	// shadow away: the shadow list where a tag has one switched on ("Override Shadow Linking"), else
	// the light list, so that an object's shadows follow its light linking as they did before the
	// shadow list existed (docs/reference/c4d-sdk.md, "Light linking and shadow linking").
	maxon::BaseArray<maxon::String> kept;
	maxon::BaseArray<maxon::String> keptShadows;
	maxon::Bool shadowTags = false;
	for (maxon::Int index = 0; index < _leaves.GetCount(); ++index)
	{
		const Leaf& leaf = _leaves[index];
		if (index >= itemIds.GetCount() || itemIds[index].IsEmpty())
			continue;
		const maxon::String& itemId = itemIds[index];
		const maxon::Bool lightKept = leaf.linkTag && TagKeepsLight(_doc, leaf.linkTag, CYCLESOBJECT_LINKING_MODE, CYCLESOBJECT_LINKING_LIGHTS, light.object);
		// An Octane Object tag's light pass mask keeps the light from the object and leaves its shadow (0.5.0: measured).
		const maxon::Bool masked = OctaneMaskKeepsLight(leaf.octaneTag, pass);
		if ((lightKept || masked) && !kept.Contains(itemId))
		{
			kept.Append(itemId) iferr_return;
		}
		shadowTags = shadowTags || leaf.shadowLinkTag || masked;
		const maxon::Bool shadowKept = leaf.shadowLinkTag
			? TagKeepsLight(_doc, leaf.shadowLinkTag, CYCLESOBJECT_SHADOW_LINKING_MODE, CYCLESOBJECT_SHADOW_LINKING_LIGHTS, light.object) : lightKept;
		if (shadowKept && !keptShadows.Contains(itemId))
		{
			keptShadows.Append(itemId) iferr_return;
		}
	}
	linking.lightLinked = !listed.IsEmpty() || !kept.IsEmpty() || include;
	CombineLinking(include, listedItems, kept, linking.include, linking.itemIds) iferr_return;
	if (linking.include && linking.itemIds.IsEmpty())
	{
		linking.itemIds.Append(self) iferr_return;
	}
	// A Redshift list whose shadow switches differ from its lighting ones has shadow lists of its own.
	const maxon::Bool shadowListApart = redshift && !SameItems(listedItems, listedShadowItems);
	if (shadowTags || shadowListApart)
	{
		CombineLinking(include, listedShadowItems, shadowTags ? keptShadows : kept, linking.shadowInclude, linking.shadowItemIds) iferr_return;
		if (linking.shadowInclude && linking.shadowItemIds.IsEmpty())
		{
			linking.shadowItemIds.Append(self) iferr_return;
		}
		// Sent only when the shadows go another way than the light: a scene whose shadow lists change
		// nothing sends what it sent before they existed. Without a list of lighting the light lights
		// everything; its shadows then need a list of their own only when something is kept from them.
		const maxon::Bool shadowsLinked = !listed.IsEmpty() || !keptShadows.IsEmpty() || include;
		const maxon::Bool same = linking.lightLinked ? (linking.shadowInclude == linking.include && SameItems(linking.shadowItemIds, linking.itemIds))
			: !shadowsLinked;
		linking.shadowsApart = !same;
	}
	return linking.lightLinked || linking.shadowsApart;
}

// What a material asks of the objects that wear it, through the names it reads (MaterialExporter::UseAttribute): Octane's Shadow
// Catcher material makes them Blender's shadow catcher (OBJECT_SHADOW_CATCHER; 0.4.0).
static ObjectVisibility WithMaterialSettings(const ObjectVisibility& visibility, const maxon::BaseArray<maxon::String>& reads)
{
	ObjectVisibility result = visibility;
	if (reads.Contains(maxon::String(OBJECT_SHADOW_CATCHER)))
		result.shadowCatcher = true;
	return result;
}

static void WriteVisibility(JsonWriter& json, const ObjectVisibility& visibility)
{
	if (visibility.IsDefault())
		return;
	json.BeginObject("visibility");
	json.Bool("camera", visibility.camera);
	json.Bool("shadow", visibility.shadow);
	json.Bool("diffuse", visibility.diffuse);
	json.Bool("glossy", visibility.glossy);
	json.Bool("transmission", visibility.transmission);
	json.Bool("volume_scatter", visibility.volumeScatter);
	json.Bool("holdout", visibility.holdout);
	json.Bool("shadow_catcher", visibility.shadowCatcher);
	if (visibility.passIndex != 0)
		json.Int("pass_index", visibility.passIndex);
	json.EndObject();
}

static void WriteMaterialIds(JsonWriter& json, const maxon::BaseArray<maxon::String>& materialIds)
{
	json.BeginArray("materials");
	for (const maxon::String& materialId : materialIds)
		json.String(nullptr, materialId);
	json.EndArray();
}

// One `object` item. Write() and WriteObjectAlone() both come here, so that the two agree byte for byte.
// @param[in] motion  The matrices at shutter open and close (32 numbers), or nullptr.
// @param[in] name    The item's `name` (ExportSettings::itemNames), or empty.
static void WriteObjectItem(SceneWriter& writer, const Coords& coords, const cinema::Matrix& mg, const maxon::String& id, const maxon::String& meshId,
	const maxon::BaseArray<maxon::String>& materialIds, const ObjectVisibility& visibility, const maxon::String& properties, const maxon::Float64* motion,
	const maxon::String& name = maxon::String())
{
	maxon::Float64 matrix[16];
	coords.ObjectMatrix(mg, matrix);
	JsonWriter& json = writer.BeginItem("object", id);
	if (name.IsPopulated())
		json.String("name", name);
	json.String("mesh", meshId);
	json.Floats("matrix", matrix, 16);
	if (motion)
		json.Floats("motion", motion, 32);
	WriteMaterialIds(json, materialIds);
	WriteVisibility(json, visibility);
	if (properties.IsPopulated())
		json.Raw("properties", properties);
	writer.EndItem();
}

maxon::String SceneExporter::InstancerName(const Leaf& leaf)
{
	const cinema::BaseObject* const named = leaf.ownerObject ? leaf.ownerObject : leaf.object;
	return named ? named->GetName() : maxon::String();
}

maxon::Result<void> SceneExporter::WriteObject(SceneWriter& writer, const Leaf& leaf, const Resolved& resolved)
{
	iferr_scope;
	const maxon::String id = KeyId("object_", leaf.key);
	maxon::Float64 motion[32];
	maxon::Bool moves = false;
	if (_motionOpen && _motionClose)
	{
		const auto* const open = _motionOpen->matrices.Find(leaf.key);
		const auto* const close = _motionClose->matrices.Find(leaf.key);
		if (open && close && (open->GetValue() != leaf.mg || close->GetValue() != leaf.mg))
		{
			_coords.ObjectMatrix(open->GetValue(), motion);
			_coords.ObjectMatrix(close->GetValue(), motion + 16);
			moves = true;
		}
	}
	// What the object's materials read of it: the keys, its clone's numbers, its user data (LeafProperties).
	const maxon::String properties = LeafProperties(writer, leaf, resolved, false) iferr_return;
	// For Cryptomatte's manifest: the name of the object the mesh is, as the walk met it (a generator's
	// cache object carries the generator's name).
	const maxon::String name = _settings.itemNames && leaf.object ? leaf.object->GetName() : maxon::String();
	const ObjectVisibility visibility = WithMaterialSettings(leaf.visibility, resolved.reads);
	WriteObjectItem(writer, _coords, leaf.mg, id, resolved.meshId, resolved.materialIds, visibility, properties, moves ? motion : nullptr, name);
	// The same name for a Blender file saved from the scene (save_blend), which the item does not carry.
	if (leaf.object)
		writer.NameItem(leaf.object->GetName());

	if (!_settings.noteFollowed)
		return maxon::OK;
	NoteOwned(leaf.ownerObject, id) iferr_return;
	if (!leaf.followable || !leaf.ownerObject || moves)
		return NoteUnfollowed(leaf.ownerObject);
	WrittenObject written;
	written.owner = leaf.ownerObject;
	written.id = id;
	written.meshId = resolved.meshId;
	written.materialIds.CopyFrom(resolved.materialIds) iferr_return;
	written.visibility = visibility;
	written.properties = properties;
	for (maxon::Int node = leaf.tail; node != NOTOK; node = _tails[node].parent)
	{
		written.tail.Append(_tails[node].ml) iferr_return;
	}
	// Collected from the leaf upwards; the walk multiplied from the owner downwards.
	for (maxon::Int i = 0, j = written.tail.GetCount() - 1; i < j; ++i, --j)
		std::swap(written.tail[i], written.tail[j]);
	_writtenObjects.Append(std::move(written)) iferr_return;
	return maxon::OK;
}

// The fields of a `proxy` item but its place (protocol/protocol.md). Write() and WriteObjectAlone() both come
// here, so that the two agree byte for byte.
static void WriteProxyFields(JsonWriter& json, const ProxySource& source, const ObjectVisibility& visibility)
{
	json.String("path", source.path);
	json.String("stamp", source.stamp);
	if (source.kind == CYCLESPROXY_TAKE_KIND_COLLECTION)
		json.String("collection", source.name);
	else if (source.kind == CYCLESPROXY_TAKE_KIND_SCENE)
		json.String("scene", source.name);
	json.Bool("lights", source.lights);
	json.Int("frame", source.frame);
	json.String("name", source.label);
	WriteVisibility(json, visibility);
}

// One `proxy` item with one place. A point of the file (Blender's axes, metres) lies at the object's
// (x, z, y) in metres, so the object's matrix as a mesh's object has it is the proxy's (coords.h).
static void WriteProxyItem(SceneWriter& writer, const Coords& coords, const cinema::Matrix& mg, const maxon::String& id, const ProxySource& source,
	const ObjectVisibility& visibility)
{
	maxon::Float64 matrix[16];
	coords.ObjectMatrix(mg, matrix);
	JsonWriter& json = writer.BeginItem("proxy", id);
	json.Floats("matrix", matrix, 16);
	WriteProxyFields(json, source, visibility);
	writer.EndItem();
}

maxon::Result<maxon::String> SceneExporter::WriteProxy(SceneWriter& writer, const Leaf& leaf)
{
	iferr_scope;
	ProxySource source;
	maxon::String problem;
	if (!ReadProxySource(leaf.object, _doc, source, problem))
	{
		writer.Warn(problem);
		return maxon::String();
	}
	const maxon::String id = KeyId("proxy_", leaf.key);
	NoteOwned(leaf.ownerObject, id) iferr_return;
	if (leaf.instanceSet != NOTOK)
	{
		// Inside a multi-instance: the file once per copy, as one item. The leaf's matrix is relative to a copy.
		const InstanceSet& set = _instanceSets[leaf.instanceSet];
		const maxon::Int count = set.matrices->GetCount();
		maxon::Int matricesBlob = 0;
		maxon::Float32* const matrices = writer.AllocFloats(count * 16, matricesBlob) iferr_return;
		for (maxon::Int i = 0; i < count; ++i)
		{
			maxon::Float64 matrix[16];
			_coords.ObjectMatrix((*set.matrices)[i] * leaf.mg, matrix);
			for (maxon::Int k = 0; k < 16; ++k)
				matrices[i * 16 + k] = maxon::Float32(matrix[k]);
		}
		JsonWriter& json = writer.BeginItem("proxy", id);
		json.Int("matrices", matricesBlob);
		WriteProxyFields(json, source, leaf.visibility);
		writer.EndItem();
		writer.NameItem(leaf.object->GetName());
		NoteUnfollowed(leaf.ownerObject) iferr_return;
		return id;
	}
	WriteProxyItem(writer, _coords, leaf.mg, id, source, leaf.visibility);
	writer.NameItem(leaf.object->GetName());
	if (!_settings.noteFollowed)
		return id;
	if (!leaf.followable || !leaf.ownerObject)
	{
		NoteUnfollowed(leaf.ownerObject) iferr_return;
		return id;
	}
	WrittenObject written;
	written.owner = leaf.ownerObject;
	written.id = id;
	written.visibility = leaf.visibility;
	written.proxy = true;
	written.source = std::move(source);
	for (maxon::Int node = leaf.tail; node != NOTOK; node = _tails[node].parent)
	{
		written.tail.Append(_tails[node].ml) iferr_return;
	}
	// Collected from the leaf upwards; the walk multiplied from the owner downwards.
	for (maxon::Int i = 0, j = written.tail.GetCount() - 1; i < j; ++i, --j)
		std::swap(written.tail[i], written.tail[j]);
	_writtenObjects.Append(std::move(written)) iferr_return;
	return id;
}

maxon::Result<void> SceneExporter::AddSplatLeaf(cinema::BaseObject* op, const cinema::Matrix& mg, const Inherited& inherited, const maxon::String& path,
	maxon::UInt64 key, maxon::Bool inCache)
{
	iferr_scope;
	if (inherited.instanceSet != NOTOK)
	{
		_notes.Append(FormatString("Splat \"@\": a Gaussian splat object inside a multi-instance is not exported.", op->GetName())) iferr_return;
		return maxon::OK;
	}
	Leaf leaf;
	leaf.kind = LEAF::SPLATS;
	leaf.object = op;
	leaf.mg = mg;
	leaf.stack = inherited.stack;
	leaf.path = path;
	leaf.key = key;
	leaf.owner = inherited.owner;
	leaf.generated = inCache;
	leaf.ownerObject = inherited.ownerObject;
	leaf.lineTag = inherited.lineTag;
	leaf.lineKey = inherited.lineKey;
	leaf.tail = inherited.tail;
	leaf.followable = inherited.followable;
	TakeTags(leaf, inherited);
	leaf.octaneTag = inherited.octaneTag;
	leaf.visibility = inherited.visibility;
	_leaves.Append(std::move(leaf)) iferr_return;
	return maxon::OK;
}

// One `splats` item. Write() and WriteObjectAlone() both come here, so that the two agree byte for byte.
static void WriteSplatsItem(SceneWriter& writer, const Coords& coords, const cinema::Matrix& mg, const maxon::String& id, const SplatSource& source,
	const ObjectVisibility& visibility)
{
	maxon::Float64 matrix[16];
	GetSplatMatrix(coords, mg, source, matrix);
	JsonWriter& json = writer.BeginItem("splats", id);
	json.Floats("matrix", matrix, 16);
	WriteSplatFields(json, source);
	WriteVisibility(json, visibility);
	writer.EndItem();
}

maxon::Result<maxon::String> SceneExporter::WriteSplats(SceneWriter& writer, WriteState& state, const Leaf& leaf)
{
	iferr_scope;
	const maxon::String name = leaf.object->GetName();
	// Blender renders Gaussian splats from 5.3 on (docs/reference/blender.md, "Gaussian splats"): an older one is not sent
	// the item, and the object is named. (A version that is not known is sent it; the bridge then says what it built.)
	if (_settings.blenderVersion != 0 && _settings.blenderVersion < SPLAT_BLENDER_VERSION)
	{
		writer.Warn(FormatString("Splat \"@\": Gaussian splats need Blender 5.3 or newer; Blender @ renders none, so it shows nothing.", name,
			_settings.blenderVersionText.IsPopulated() ? _settings.blenderVersionText : BlenderVersionName(_settings.blenderVersion)));
		return maxon::String();
	}
	SplatSource source;
	maxon::String problem;
	maxon::Bool found = false;
	if (IsOctaneSplat(leaf.object))
	{
		maxon::BaseArray<maxon::String> notes;
		found = ReadOctaneSplatSource(leaf.object, _doc, _colors, source, notes, problem) iferr_return;
		for (const maxon::String& note : notes)
			writer.Warn(note);
	}
	else
	{
		maxon::String note;
		found = ReadSplatSource(leaf.object, _doc, _colors, source, problem, note);
		if (note.IsPopulated())
			writer.Warn(note);
	}
	if (!found)
	{
		// (No line for a frame outside a sequence's range that is to show nothing: that is what the object asks for.)
		if (problem.IsPopulated())
			writer.Warn(problem);
		return maxon::String();
	}
	// The material: one of Cycles nodes replaces the tint and "lit" (the protocol's `materials`); any other has no way to
	// read a splat's colour and would paint every splat alike, so it is named and left. Octane's object takes none (that Octane
	// ignores a material tag on it is assumed, not measured).
	if (cinema::BaseMaterial* const material = GetStackMaterial(leaf.stack))
	{
		if (!IsOctaneSplat(leaf.object) && IsCyclesNodeMaterial(material))
		{
			source.materialId = state.materials.GetMaterialId(material) iferr_return;
			if (state.materials.HasUnknown())
			{
				// CollectOwners(): a material the last whole export did not write.
				_refused = true;
				return maxon::String();
			}
		}
		else
		{
			writer.Warn(FormatString("Splat \"@\": its material \"@\" is not used; Gaussian splats render in their own colours, which only a material of "
				"Cycles nodes can read (an Attribute node named \"radiance\").", name, material->GetName()));
		}
	}
	const maxon::String id = KeyId("splats_", leaf.key);
	NoteOwned(leaf.ownerObject, id) iferr_return;
	WriteSplatsItem(writer, _coords, leaf.mg, id, source, leaf.visibility);
	writer.NameItem(name);
	if (!_settings.noteFollowed)
		return id;
	if (!leaf.followable || !leaf.ownerObject)
	{
		NoteUnfollowed(leaf.ownerObject) iferr_return;
		return id;
	}
	WrittenObject written;
	written.owner = leaf.ownerObject;
	written.id = id;
	written.visibility = leaf.visibility;
	written.splats = true;
	written.splatSource = std::move(source);
	for (maxon::Int node = leaf.tail; node != NOTOK; node = _tails[node].parent)
	{
		written.tail.Append(_tails[node].ml) iferr_return;
	}
	// Collected from the leaf upwards; the walk multiplied from the owner downwards.
	for (maxon::Int i = 0, j = written.tail.GetCount() - 1; i < j; ++i, --j)
		std::swap(written.tail[i], written.tail[j]);
	_writtenObjects.Append(std::move(written)) iferr_return;
	return id;
}

void SceneExporter::WriteObjectAlone(SceneWriter& writer, const Coords& coords, const WrittenObject& object, const cinema::Matrix& ownerMg)
{
	// The product in the walk's order: the owner's matrix times each matrix below it, one after the other.
	cinema::Matrix mg = ownerMg;
	for (const cinema::Matrix& ml : object.tail)
		mg = mg * ml;
	if (object.proxy)
	{
		WriteProxyItem(writer, coords, mg, object.id, object.source, object.visibility);
		return;
	}
	if (object.splats)
	{
		WriteSplatsItem(writer, coords, mg, object.id, object.splatSource, object.visibility);
		return;
	}
	WriteObjectItem(writer, coords, mg, object.id, object.meshId, object.materialIds, object.visibility, object.properties, nullptr);
}

// One `empty` item: the place of an object a node names (protocol/protocol.md). Write() and WriteEmptyAlone()
// both come here.
static void WriteEmptyItem(SceneWriter& writer, const Coords& coords, const maxon::String& id, const cinema::Matrix& mg)
{
	maxon::Float64 matrix[16];
	coords.ObjectMatrix(mg, matrix);
	JsonWriter& json = writer.BeginItem("empty", id);
	json.Floats("matrix", matrix, 16);
	writer.EndItem();
}

void SceneExporter::WriteEmptyAlone(SceneWriter& writer, const Coords& coords, const maxon::String& id, const cinema::BaseObject* op)
{
	WriteEmptyItem(writer, coords, id, WalkMatrix(op));
}

maxon::Result<void> SceneExporter::WriteInstancer(SceneWriter& writer, const maxon::String& id, const Resolved& resolved,
	const maxon::BaseArray<cinema::Matrix>& matrices, const maxon::BaseArray<cinema::Vector>* colors, const maxon::BaseArray<maxon::Vector2d>* keys,
	const Visibility& visibility, const CopyData& copies, const maxon::BaseArray<InstancerPart>* parts)
{
	iferr_scope;

	const maxon::Int count = matrices.GetCount();
	maxon::Int matricesBlob = 0;
	maxon::Float32* const outMatrices = writer.AllocFloats(count * 16, matricesBlob) iferr_return;
	for (maxon::Int i = 0; i < count; ++i)
	{
		maxon::Float64 matrix[16];
		_coords.ObjectMatrix(matrices[i], matrix);
		for (maxon::Int k = 0; k < 16; ++k)
			outMatrices[i * 16 + k] = maxon::Float32(matrix[k]);
	}
	maxon::Int colorsBlob = NOTOK;
	if (colors && colors->GetCount() == count)
	{
		// MoGraph's colours are display colours: Cinema 4D's Color shader limits them to 0..1 and
		// reads them as sRGB (its default colour space), converting to the render space. Measured
		// against the Standard renderer; docs/reference/c4d-sdk.md, "MoGraph".
		maxon::BaseArray<cinema::Vector32> converted;
		converted.Resize(count) iferr_return;
		for (maxon::Int i = 0; i < count; ++i)
		{
			const cinema::Vector& color = (*colors)[i];
			converted[i] = cinema::Vector32(maxon::Float32(maxon::Clamp01(color.x)), maxon::Float32(maxon::Clamp01(color.y)), maxon::Float32(maxon::Clamp01(color.z)));
		}
		if (!_ocioTried)
		{
			_ocioTried = true;
			if (_colors.IsOcio())
			{
				iferr (_ocio = InitOcioConverter(_doc, nullptr))
					_ocio = nullptr;
			}
		}
		if (_ocio)
		{
			_ocio->TransformColors(converted.GetFirst(), count, cinema::COLORSPACETRANSFORMATION::OCIO_SRGB_TO_RENDERING);
		}
		else if (_colors.IsOcio())
		{
			// No converter could be made: at least the transfer curve is undone.
			for (cinema::Vector32& color : converted)
				color = cinema::Vector32(maxon::Float32(SrgbToLinear(color.x)), maxon::Float32(SrgbToLinear(color.y)), maxon::Float32(SrgbToLinear(color.z)));
		}
		else
		{
			// "Basic" colour management: a colour parameter like any other. With Linear Workflow
			// the sRGB curve is undone, without it the colour is used as it is (DocumentColors::Input;
			// assumed from the other colour parameters, not measured with clones).
			for (cinema::Vector32& color : converted)
				color = cinema::Vector32(_colors.Input(cinema::Vector(color)));
		}

		maxon::Float32* const outColors = writer.AllocFloats(count * 4, colorsBlob) iferr_return;
		for (maxon::Int i = 0; i < count; ++i)
		{
			outColors[i * 4 + 0] = converted[i].x;
			outColors[i * 4 + 1] = converted[i].y;
			outColors[i * 4 + 2] = converted[i].z;
			outColors[i * 4 + 3] = 1.0f;
		}
	}

	// The object keys of Redshift's random nodes, per copy (Leaf::nameKey).
	maxon::Int nameKeysBlob = NOTOK;
	maxon::Int objectIdsBlob = NOTOK;
	if (keys && keys->GetCount() == count)
	{
		maxon::Float32* const names = writer.AllocFloats(count, nameKeysBlob) iferr_return;
		maxon::Float32* const ids = writer.AllocFloats(count, objectIdsBlob) iferr_return;
		for (maxon::Int i = 0; i < count; ++i)
		{
			names[i] = maxon::Float32((*keys)[i].x);
			ids[i] = maxon::Float32((*keys)[i].y);
		}
	}

	// What the materials read per copy: the numbers of the particle or clone each copy is (element_data.h).
	struct Sent
	{
		ELEMENT which = ELEMENT::COUNT;
		maxon::Int blob = NOTOK;
	};
	maxon::BaseArray<Sent> sent;
	for (maxon::Int n = 0; copies.reads && n < copies.reads->GetCount(); ++n)
	{
		const maxon::String& name = (*copies.reads)[n];
		const ELEMENT which = FindElementAttribute(name);
		if (which == ELEMENT::COUNT)
			continue;
		const maxon::Int size = ELEMENT_ATTRIBUTES[maxon::Int(which)].size;
		// Sent only when a copy has such data (the copies of one instancer are of one kind: the first tells).
		maxon::Float32 first[4];
		maxon::Bool any = false;
		if (copies.elements && copies.elements->GetCount() == count)
		{
			for (maxon::Int i = 0; i < count && !any; ++i)
				any = _elements.Read((*copies.elements)[i], which, first);
		}
		if (!any)
		{
			if (copies.announce && copies.announce->Contains(name))
			{
				NoteUnserved(writer, name, copies.object) iferr_return;
			}
			continue;
		}
		Sent entry;
		entry.which = which;
		maxon::Float32* const values = writer.AllocFloats(count * size, entry.blob) iferr_return;
		for (maxon::Int i = 0; i < count; ++i)
			_elements.Read((*copies.elements)[i], which, values + i * size);
		sent.Append(entry) iferr_return;
	}

	JsonWriter& json = writer.BeginItem("instancer", id);
	if (copies.name.IsPopulated())
		json.String("name", copies.name);
	if (parts)
	{
		// The meshes of one copy, each with its place in the copy (the conversion of a matrix is a change
		// of basis, so a copy's matrix times a part's is the matrix the part alone would be sent with).
		json.BeginArray("parts");
		for (const InstancerPart& part : *parts)
		{
			maxon::Float64 matrix[16];
			_coords.ObjectMatrix(part.ml, matrix);
			json.BeginObject();
			json.String("mesh", part.resolved->meshId);
			WriteMaterialIds(json, part.resolved->materialIds);
			json.Floats("matrix", matrix, 16);
			json.EndObject();
		}
		json.EndArray();
	}
	else
	{
		json.String("mesh", resolved.meshId);
		WriteMaterialIds(json, resolved.materialIds);
	}
	json.Int("matrices", matricesBlob);
	if (colorsBlob != NOTOK)
		json.Int("colors", colorsBlob);
	if (nameKeysBlob != NOTOK)
	{
		json.BeginArray("floats");
		json.BeginObject();
		json.String("name", maxon::String(OBJECT_NAME_KEY));
		json.Int("data", nameKeysBlob);
		json.EndObject();
		json.BeginObject();
		json.String("name", maxon::String(OBJECT_ID_KEY));
		json.Int("data", objectIdsBlob);
		json.EndObject();
		json.EndArray();
	}
	if (!sent.IsEmpty())
	{
		json.BeginArray("attributes");
		for (const Sent& entry : sent)
		{
			const ElementAttribute& attribute = ELEMENT_ATTRIBUTES[maxon::Int(entry.which)];
			json.BeginObject();
			json.String("name", maxon::String(attribute.name));
			json.String("type", maxon::String(attribute.type));
			json.Int("data", entry.blob);
			json.EndObject();
		}
		json.EndArray();
	}
	if (copies.properties.IsPopulated())
		json.Raw("properties", copies.properties);
	WriteVisibility(json, WithMaterialSettings(visibility, resolved.reads));
	writer.EndItem();
	return maxon::OK;
}

// An X-Particles trail (0.4.0): its material, else its display colour, else the default material, as a mesh without one;
// the curves of its cache's line object (ExportTrail).
maxon::Result<maxon::String> SceneExporter::WriteTrail(SceneWriter& writer, WriteState& state, const Leaf& leaf)
{
	iferr_scope;
	maxon::String materialId;
	cinema::Vector displayColor;
	if (cinema::BaseMaterial* const material = GetStackMaterial(leaf.stack))
	{
		materialId = state.materials.GetMaterialId(material) iferr_return;
	}
	else if (GetDisplayColor(leaf.object, leaf.ownerObject, displayColor))
	{
		materialId = state.materials.GetDisplayColorMaterialId(displayColor) iferr_return;
	}
	else
	{
		materialId = state.materials.GetMaterialId(static_cast<cinema::BaseMaterial*>(nullptr)) iferr_return;
	}
	const maxon::String id = KeyId("trail_", leaf.key);
	const maxon::Bool written = ExportTrail(writer, _coords, _doc, leaf.object, leaf.mg, id, materialId) iferr_return;
	if (written)
		writer.NameItem(leaf.object->GetName());   // the curves item is the last one written
	NoteFixed(leaf.ownerObject) iferr_return;
	return written ? id : maxon::String();
}

// An X-Particles emitter (0.4.0): its particles through Python, with what its material reads, as a point cloud.
maxon::Result<maxon::String> SceneExporter::WriteXParticles(SceneWriter& writer, WriteState& state, const Leaf& leaf)
{
	iferr_scope;
	maxon::String materialId;
	if (cinema::BaseMaterial* const material = GetStackMaterial(leaf.stack))
	{
		materialId = state.materials.GetMaterialId(material) iferr_return;
	}
	const maxon::BaseArray<maxon::String>* const reads = materialId.IsPopulated() ? state.materials.GetReads(materialId) : nullptr;
	maxon::BaseArray<ELEMENT> wanted;
	for (maxon::Int i = 0; reads && i < reads->GetCount(); ++i)
	{
		const ELEMENT which = FindElementAttribute((*reads)[i]);
		if (which != ELEMENT::COUNT && ELEMENT_ATTRIBUTES[maxon::Int(which)].particle)
		{
			wanted.Append(which) iferr_return;
		}
	}
	const maxon::String name = leaf.object->GetName();
	// (Where the Cycles Object tag decides, the other renderers' tags are not read: 0.4.0.)
	const maxon::Int32 mode = GetEmitterSpheres(leaf.object) == EMITTER_SPHERES::REDSHIFT ? GetEmitterParticleMode(leaf.object) : REDSHIFT_OBJECT_PARTICLE_MODE_NONE;
	if (mode == REDSHIFT_OBJECT_PARTICLE_MODE_POINTS || mode == REDSHIFT_OBJECT_PARTICLE_MODE_QUADS || mode == REDSHIFT_OBJECT_PARTICLE_MODE_CUSTOM)
	{
		writer.Warn(FormatString("Emitter \"@\": its Redshift Object tag renders the particles as @; they render as spheres of their radius.", name,
			mode == REDSHIFT_OBJECT_PARTICLE_MODE_POINTS ? "points"_s : mode == REDSHIFT_OBJECT_PARTICLE_MODE_QUADS ? "quads"_s : "custom objects"_s));
	}
	// Cycles 4D's Instance tag's Size Variation (0.4.0): a look-alike drawn per particle id, so the ids are read too.
	maxon::Int32 seed = 0;
	const maxon::Float64 variation = _settings.cycles4dTags ? GetCycles4DSizeVariation(leaf.object, seed) : 0.0;
	if (variation > 0.0 && !wanted.Contains(ELEMENT::PARTICLE_ID))
	{
		wanted.Append(ELEMENT::PARTICLE_ID) iferr_return;
	}
	NoteCycles4DInstance(writer, leaf.object, _settings.cycles4dTags);

	ParticleTable* table = NewObj(ParticleTable) iferr_return;
	iferr (_tables.Append(table))
	{
		DeleteObj(table);
		return err;
	}
	maxon::Float64 seconds = 0.0;
	const XPREAD read = ReadXParticles(leaf.object, wanted, *table, &seconds) iferr_return;
	_stats.xparticlesSeconds += seconds;
	if (g_cyclesRenderLogCalls)
	{
		ApplicationOutput("Cycles Render: X-Particles emitter \"@\": @ particles read through Python in @ ms on @ thread (@)", name, table->count,
			maxon::Int(seconds * 1000.0 + 0.5), cinema::GeIsMainThread() ? "the main"_s : "another"_s, maxon::Int(read));
	}
	if (read != XPREAD::OK)
	{
		writer.Warn(FormatString("Emitter \"@\": its particles are not rendered: @.", name,
			read == XPREAD::NO_MODULE ? "X-Particles' Python module \"xparticles\" is not there (X-Particles not installed, or a version without it)"_s
			: read == XPREAD::NO_PYTHON ? "Cinema 4D's Python could not be run"_s
			: read == XPREAD::NOT_EMITTER ? "X-Particles' Python module does not take it as an emitter"_s
			: "reading them through X-Particles' Python module failed"_s));
		NoteFixed(leaf.ownerObject) iferr_return;
		return maxon::String();
	}
	if (variation > 0.0 && table->columns[maxon::Int(ELEMENT::PARTICLE_RADIUS)] != NOTOK)
	{
		VaryCycles4DSizes(table->values.GetFirst() + table->columns[maxon::Int(ELEMENT::PARTICLE_RADIUS)], table->Column(ELEMENT::PARTICLE_ID), table->count,
			variation, seed);
	}
	_elements.AddTable(leaf.object, table) iferr_return;
	NoteParticleReads(writer, reads, state.materials, leaf.object) iferr_return;
	const maxon::Float64 scale = GetEmitterParticleScale(leaf.object);
	const maxon::String id = KeyId("xparticles_", leaf.key);
	const maxon::Bool written = ExportParticleTable(writer, _coords, leaf.object, *table, scale, id, materialId, reads, _elements) iferr_return;
	if (written)
	{
		writer.NameItem(name);   // the point cloud item is the last one written
		_stats.xparticles += table->count;
	}
	NoteFixed(leaf.ownerObject) iferr_return;
	return written ? id : maxon::String();
}

// A particle group of Cinema 4D's: its particles as a point cloud, with what its material reads.
maxon::Result<maxon::String> SceneExporter::WriteParticles(SceneWriter& writer, WriteState& state, const Leaf& leaf)
{
	iferr_scope;
	// The Cycles Object tag on the group (0.4.0): its switch and its multiplier, as on an X-Particles emitter. Without a
	// tag, or with its defaults, the group renders as before the setting existed.
	const cinema::BaseTag* const tag = FindParticlesTag(leaf.object);
	if (!ParticlesAsSpheres(tag))
	{
		writer.Warn(FormatString("Particle group \"@\": its particles are not rendered: \"Render Particles as Spheres\" is off on its Cycles Object tag.",
			leaf.object->GetName()));
		NoteFixed(leaf.ownerObject) iferr_return;
		return maxon::String();
	}
	maxon::String materialId;
	if (cinema::BaseMaterial* const material = GetStackMaterial(leaf.stack))
	{
		materialId = state.materials.GetMaterialId(material) iferr_return;
	}
	// What the material reads per particle goes with the points; a name particles do not have is said.
	const maxon::BaseArray<maxon::String>* const reads = materialId.IsPopulated() ? state.materials.GetReads(materialId) : nullptr;
	NoteParticleReads(writer, reads, state.materials, leaf.object) iferr_return;
	const maxon::String id = KeyId("particles_", leaf.key);
	const maxon::Bool written = ExportParticles(writer, _coords, leaf.object, leaf.mg, ParticleSizeMultiplier(tag), id, materialId, reads, _elements) iferr_return;
	if (written)
		writer.NameItem(leaf.object->GetName());   // the point cloud item is the last one written
	NoteFixed(leaf.ownerObject) iferr_return;
	return written ? id : maxon::String();
}

maxon::Result<void> SceneExporter::Write(SceneWriter& writer)
{
	iferr_scope;

	for (const maxon::String& note : _notes)
		writer.Warn(note);

	WriteState state(writer, _doc, _settings);
	state.materials.SetBlenderVersion(_settings.blenderVersion, _settings.blenderVersionText);
	state.materials.SetEevee(_settings.eevee);
	state.materials.SetRedshiftScene(IsSetUpForRedshift(_doc));
	if (_partial)
	{
		// Only meshes and the items that show them, with the materials the last whole export wrote, fog
		// boxes, whose material is their own, proxies, which have none, and splat objects (one of the known materials, or none).
		// A light that is an object of the document is the caller's
		// (WriteLightAlone); anything else is refused.
		state.materials.SetKnownIds(_settings.materials);
		_refused = !_worlds.IsEmpty();
		for (const Leaf& leaf : _leaves)
		{
			const maxon::Bool alone = leaf.kind == LEAF::MESH || leaf.kind == LEAF::FOG || leaf.kind == LEAF::PROXY || leaf.kind == LEAF::SPLATS ||
				(leaf.kind == LEAF::LIGHT && leaf.key == leaf.object->GetGUID());
			_refused = _refused || !alone;
		}
		if (_refused)
			return maxon::OK;
	}
	for (const Leaf& leaf : _leaves)
	{
		if (leaf.kind != LEAF::MESH || !leaf.generated)
			continue;
		const auto* const known = state.ownerCounts.Find(leaf.owner);
		state.ownerCounts.Insert(leaf.owner, (known ? known->GetValue() : 0) + 1) iferr_return;
	}

	// Copies of one mesh with the same materials inside one generator. A multi-instance is such
	// a group by itself, and joins the real copies its generator made next to it.
	struct Group
	{
		Resolved resolved;
		maxon::BaseArray<maxon::Int> leaves;
		maxon::Int count = 0;              ///< copies, with every copy of a multi-instance counted
		maxon::Bool hasColor = false;
		maxon::Bool hasInstances = false;
	};
	maxon::BaseArray<Group> groups;
	maxon::HashMap<maxon::UInt64, maxon::Int> groupIndex;
	// Whether the materials (what they read: @p reads) ask two leaves for the same values of the object: an instancer is sent with
	// one set of them, its first leaf's (LeafProperties).
	const auto sameValues = [](const Leaf& a, const Leaf& b, const maxon::BaseArray<maxon::String>& reads) -> maxon::Bool
	{
		if (reads.Contains(maxon::String(OBJECT_SURFACE_AREA)) && a.object != b.object)
			return false;
		if (reads.Contains(maxon::String(OBJECT_RS_DISPLACEMENT)) && a.rsDisplacement != b.rsDisplacement)
			return false;
		if (reads.Contains(maxon::String(OBJECT_RS_DISPLACEMENT_MAX)) && a.rsDisplacementMax != b.rsDisplacementMax)
			return false;
		return !reads.Contains(maxon::String(OBJECT_OCTANE_INSTANCE_ID)) || GetOctaneInstanceId(a.octaneTag) == GetOctaneInstanceId(b.octaneTag);
	};
	const auto addToGroup = [&](maxon::Int index, Resolved&& resolved) -> maxon::Result<void>
	{
		iferr_scope;
		const Leaf& leaf = _leaves[index];
		const InstanceSet* const set = leaf.instanceSet != NOTOK ? &_instanceSets[leaf.instanceSet] : nullptr;
		maxon::UInt64 groupKey = MixKeys(leaf.owner, maxon::UInt64(resolved.meshId.GetHashCode()));
		for (const maxon::String& materialId : resolved.materialIds)
			groupKey = MixKeys(groupKey, maxon::UInt64(materialId.GetHashCode()));
		// One instancer is seen one way and is in or out of a light's list as a whole: copies that differ in that are groups of
		// their own (two equal children of a Cloner, one with "Seen by Camera" off), as those are whose materials read another
		// displacement or Octane instance ID of them.
		groupKey = MixKeys(groupKey, VisibilityKey(leaf.visibility));
		groupKey = MixKeys(groupKey, LinkingKey(_doc, leaf.linkTag, CYCLESOBJECT_LINKING_MODE, CYCLESOBJECT_LINKING_LIGHTS));
		groupKey = MixKeys(MixKeys(groupKey, LinkingKey(_doc, leaf.shadowLinkTag, CYCLESOBJECT_SHADOW_LINKING_MODE, CYCLESOBJECT_SHADOW_LINKING_LIGHTS)), TraceKey(_doc, leaf.trace));
		if (resolved.reads.Contains(maxon::String(OBJECT_RS_DISPLACEMENT)) || resolved.reads.Contains(maxon::String(OBJECT_RS_DISPLACEMENT_MAX)))
		{
			const maxon::Float64 numbers[2] = { leaf.rsDisplacement, leaf.rsDisplacementMax };
			groupKey = HashBytes(reinterpret_cast<const maxon::Char*>(numbers), SIZEOF(numbers), groupKey);
		}
		if (resolved.reads.Contains(maxon::String(OBJECT_OCTANE_INSTANCE_ID)))
			groupKey = MixKeys(groupKey, maxon::UInt64(GetOctaneInstanceId(leaf.octaneTag)));
		maxon::Int groupPosition = NOTOK;
		if (const auto* const known = groupIndex.Find(groupKey))
		{
			groupPosition = known->GetValue();
		}
		else
		{
			Group group;
			group.resolved = std::move(resolved);
			groups.Append(std::move(group)) iferr_return;
			groupPosition = groups.GetCount() - 1;
			groupIndex.Insert(groupKey, groupPosition) iferr_return;
		}
		Group& group = groups[groupPosition];
		group.leaves.Append(index) iferr_return;
		group.count += set ? set->matrices->GetCount() : 1;
		group.hasColor = group.hasColor || leaf.hasColor || (set && set->colors);
		group.hasInstances = group.hasInstances || set;
		return maxon::OK;
	};

	// The meshes of one instance set (the copies of an object listed in a Cycles Object tag, of a Cycles
	// Scatter's source, of a multi-instance): an object made of several meshes is one instancer whose copies
	// each show all of them, where that can be (below).
	struct SetGroup
	{
		maxon::Int set = NOTOK;
		maxon::BaseArray<maxon::Int> leaves;
		maxon::BaseArray<Resolved> resolved;
	};
	maxon::BaseArray<SetGroup> setGroups;
	maxon::HashMap<maxon::Int, maxon::Int> setGroupIndex;
	maxon::BaseArray<maxon::Int> setLeafCounts;
	setLeafCounts.Resize(_instanceSets.GetCount()) iferr_return;
	for (maxon::Int& value : setLeafCounts)
		value = 0;
	for (const Leaf& leaf : _leaves)
	{
		if (leaf.instanceSet != NOTOK)
			++setLeafCounts[leaf.instanceSet];
	}

	// The item each leaf ends up in, for the lights' include and exclude lists. Lights are
	// written last, when all of these are known.
	maxon::BaseArray<maxon::String> itemIds;
	itemIds.Resize(_leaves.GetCount()) iferr_return;

	// The grids of one object of the document are one volume.
	maxon::BaseArray<VolumeSource> volumes;
	maxon::BaseArray<maxon::UInt64> volumeOwners;
	maxon::BaseArray<maxon::Int> leafVolumes;      // which of them each leaf is part of
	leafVolumes.Resize(_leaves.GetCount()) iferr_return;
	for (maxon::Int& value : leafVolumes)
		value = NOTOK;

	for (maxon::Int index = 0; index < _leaves.GetCount(); ++index)
	{
		const Leaf& leaf = _leaves[index];
		if (leaf.kind == LEAF::LIGHT)
			continue;
		if (leaf.kind == LEAF::HAIR)
		{
			// A texture tag on the Hair object itself: its material colours the hairs, and the hair material
			// keeps giving their shape (the last such tag counts, as on any object).
			maxon::String materialId;
			for (cinema::BaseTag* tag = leaf.object->GetFirstTag(); tag; tag = tag->GetNext())
			{
				if (tag->GetType() != Ttexture)
					continue;
				if (cinema::BaseMaterial* const material = static_cast<cinema::TextureTag*>(tag)->GetMaterial())
				{
					materialId = state.materials.GetMaterialId(material) iferr_return;
				}
			}
			maxon::Bool kept = false;
			const maxon::String hairId = KeyId("hair_", leaf.key);
			const maxon::Bool written = ExportHair(writer, _coords, _doc, leaf.object, hairId, materialId, _settings.reuse,
				_settings.reuse != nullptr || _settings.noteSources, &kept) iferr_return;
			_stats.hairsKept += kept ? 1 : 0;
			_stats.hairsGenerated += written && !kept ? 1 : 0;
			if (written)
			{
				writer.NameItem(leaf.object->GetName());   // the curves item is the last one written, also when kept
				itemIds[index] = hairId;
			}
			else
			{
				writer.Warn(FormatString("Hair \"@\": Cinema 4D generated no hairs for it; it renders nothing.", leaf.object->GetName()));
			}
			NoteFixed(leaf.ownerObject) iferr_return;
			continue;
		}
		if (leaf.kind == LEAF::PARTICLES)
		{
			itemIds[index] = WriteParticles(writer, state, leaf) iferr_return;
			continue;
		}
		if (leaf.kind == LEAF::TRAIL)
		{
			itemIds[index] = WriteTrail(writer, state, leaf) iferr_return;
			continue;
		}
		if (leaf.kind == LEAF::XPARTICLES)
		{
			itemIds[index] = WriteXParticles(writer, state, leaf) iferr_return;
			continue;
		}
		if (leaf.kind == LEAF::FOG)
		{
			// With a noise or a texture: their grid as a `volume`, which only a whole export writes (as other volumes).
			if (HasFogGrid(leaf.object, _doc))
			{
				if (_partial)
				{
					_refused = true;
					return maxon::OK;
				}
				const maxon::String volumeId = KeyId("fog_", leaf.key);
				const maxon::Bool written = ExportFogGrid(writer, _coords, _colors, _doc, leaf.object, leaf.mg, volumeId, volumeId + ".material"_s) iferr_return;
				if (written)
				{
					writer.NameItem(leaf.object->GetName());   // the volume item is the last one written (fog_export.cpp)
					itemIds[index] = volumeId;
					NoteOwned(leaf.ownerObject, volumeId) iferr_return;
					NoteOwned(leaf.ownerObject, volumeId + ".material"_s) iferr_return;
				}
				NoteFixed(leaf.ownerObject) iferr_return;
				continue;
			}
			// Its box, its material and the object that shows them; it moves like a mesh's object.
			Resolved resolved;
			resolved.meshId = KeyId("fog_", leaf.key);
			const maxon::String materialId = resolved.meshId + ".material"_s;
			const maxon::Bool written = ExportFog(writer, _coords, _colors, leaf.object, resolved.meshId, materialId) iferr_return;
			if (!written)
				continue;
			resolved.materialIds.Append(materialId) iferr_return;
			NoteOwned(leaf.ownerObject, resolved.meshId) iferr_return;
			NoteOwned(leaf.ownerObject, resolved.meshId + ".points"_s) iferr_return;
			NoteOwned(leaf.ownerObject, materialId) iferr_return;
			WriteObject(writer, leaf, resolved) iferr_return;
			itemIds[index] = KeyId("object_", leaf.key);
			continue;
		}
		if (leaf.kind == LEAF::PROXY)
		{
			itemIds[index] = WriteProxy(writer, leaf) iferr_return;
			continue;
		}
		if (leaf.kind == LEAF::SPLATS)
		{
			itemIds[index] = WriteSplats(writer, state, leaf) iferr_return;
			if (_refused)
				return maxon::OK;
			continue;
		}
		if (leaf.kind == LEAF::OCTANE_VOLUME)
		{
			// Octane's volume object (0.4.0): written by a whole export only (a partial one was refused above), as other volumes; a
			// box it writes is shown here.
			const OctaneVolumeWritten written = ExportOctaneVolume(writer, state.materials, _coords, _doc, leaf.object, leaf.mg, KeyId("octanevolume_", leaf.key)) iferr_return;
			NoteFixed(leaf.ownerObject) iferr_return;
			if (written.meshId.IsPopulated())
			{
				Resolved resolved;
				resolved.meshId = written.meshId;
				resolved.materialIds.Append(written.materialId) iferr_return;
				WriteObject(writer, leaf, resolved) iferr_return;
				itemIds[index] = KeyId("object_", leaf.key);
			}
			else if (written.written)
			{
				itemIds[index] = KeyId("octanevolume_", leaf.key);
			}
			continue;
		}
		if (leaf.kind == LEAF::VOLUME)
		{
			maxon::Int position = NOTOK;
			for (maxon::Int i = 0; i < volumeOwners.GetCount() && position == NOTOK; ++i)
			{
				if (volumeOwners[i] == leaf.owner && volumes[i].set == leaf.volumeSet)
					position = i;
			}
			if (position == NOTOK)
			{
				VolumeSource source;
				source.owner = leaf.ownerObject;
				source.set = leaf.volumeSet;
				source.mg = leaf.mg;
				source.material = GetStackMaterial(leaf.stack);
				if (leaf.object->GetType() == Orsvolume)
					source.file = RedshiftVolumeFile(leaf.object, _doc);
				volumes.Append(std::move(source)) iferr_return;
				volumeOwners.Append(leaf.owner) iferr_return;
				position = volumes.GetCount() - 1;
			}
			leafVolumes[index] = position;
			if (leaf.object->GetType() == Ovolume)
			{
				volumes[position].grids.Append(static_cast<const cinema::VolumeObject*>(leaf.object)) iferr_return;
			}
			NoteFixed(leaf.ownerObject) iferr_return;
			continue;
		}

		Resolved resolved;
		Resolve(leaf, state, resolved) iferr_return;
		if (state.materials.HasUnknown())
		{
			// CollectOwners(): a material the last whole export did not write.
			_refused = true;
			return maxon::OK;
		}
		if (resolved.meshId.IsEmpty())
			continue;

		const InstanceSet* const set = leaf.instanceSet != NOTOK ? &_instanceSets[leaf.instanceSet] : nullptr;
		const auto* const ownerCount = state.ownerCounts.Find(leaf.owner);
		const maxon::Bool mayBatch = leaf.generated && (leaf.hasColor || set || (ownerCount && ownerCount->GetValue() >= BATCH_MINIMUM));
		if (!mayBatch)
		{
			WriteObject(writer, leaf, resolved) iferr_return;
			itemIds[index] = KeyId("object_", leaf.key);
			continue;
		}

		if (set && setLeafCounts[leaf.instanceSet] >= 2)
		{
			maxon::Int position = NOTOK;
			if (const auto* const known = setGroupIndex.Find(leaf.instanceSet))
			{
				position = known->GetValue();
			}
			else
			{
				SetGroup group;
				group.set = leaf.instanceSet;
				setGroups.Append(std::move(group)) iferr_return;
				position = setGroups.GetCount() - 1;
				setGroupIndex.Insert(leaf.instanceSet, position) iferr_return;
			}
			setGroups[position].leaves.Append(index) iferr_return;
			setGroups[position].resolved.Append(std::move(resolved)) iferr_return;
			continue;
		}
		addToGroup(index, std::move(resolved)) iferr_return;
	}

	for (SetGroup& group : setGroups)
	{
		// Together when every mesh is shown the same way and none of the materials reads a number per
		// object that differs among the meshes (those numbers are the copies' own in Blender, one set per
		// instancer); and not for more meshes than INSTANCER_PARTS_MAXIMUM, each of which is a node in
		// Blender. Else as before: one instancer per mesh and set of materials.
		const Leaf& first = _leaves[group.leaves[0]];
		maxon::Bool together = group.leaves.GetCount() >= 2 && group.leaves.GetCount() <= INSTANCER_PARTS_MAXIMUM;
		for (maxon::Int i = 0; i < group.leaves.GetCount() && together; ++i)
		{
			// (What its material asks of the object counts too: a shadow catcher is one for all parts, WithMaterialSettings.)
			const Leaf& leaf = _leaves[group.leaves[i]];
			const Resolved& part = group.resolved[i];
			together = !part.objectKeys && sameValues(leaf, first, part.reads) && TraceKey(_doc, leaf.trace) == TraceKey(_doc, first.trace) &&
				VisibilityKey(WithMaterialSettings(leaf.visibility, part.reads)) == VisibilityKey(WithMaterialSettings(first.visibility, group.resolved[0].reads));
		}
		if (!together)
		{
			for (maxon::Int i = 0; i < group.leaves.GetCount(); ++i)
			{
				addToGroup(group.leaves[i], std::move(group.resolved[i])) iferr_return;
			}
			continue;
		}
		const InstanceSet& set = _instanceSets[group.set];
		maxon::BaseArray<InstancerPart> parts;
		parts.EnsureCapacity(group.leaves.GetCount()) iferr_return;
		for (maxon::Int i = 0; i < group.leaves.GetCount(); ++i)
		{
			InstancerPart part;
			part.resolved = &group.resolved[i];
			part.ml = _leaves[group.leaves[i]].mg;     // (a leaf's matrix is relative to a copy)
			parts.Append(part) iferr_return;
		}
		maxon::BaseArray<cinema::Vector> colors;
		if (set.colors)
		{
			colors.EnsureCapacity(set.colors->GetCount()) iferr_return;
			for (const maxon::Color64& color : *set.colors)
			{
				colors.Append(cinema::Vector(color.r, color.g, color.b)) iferr_return;
			}
		}
		// What any of the parts' materials reads per copy: every copy carries it, whatever part shows it.
		Resolved joined;
		maxon::BaseArray<ElementRef> elements;
		CopyData copies;
		JoinReads(writer, group.resolved, set, first, joined, elements, copies) iferr_return;
		// (A copy made of several meshes is named after the first of them.)
		if (_settings.itemNames && first.object)
			copies.name = first.object->GetName();
		const maxon::String instancerId = KeyId("instancer_", first.key);
		WriteInstancer(writer, instancerId, group.resolved[0], *set.matrices, set.colors ? &colors : nullptr, nullptr, first.visibility, copies, &parts) iferr_return;
		writer.NameItem(InstancerName(first));
		NoteOwned(first.ownerObject, instancerId) iferr_return;
		for (maxon::Int index : group.leaves)
		{
			itemIds[index] = instancerId;
			NoteUnfollowed(_leaves[index].ownerObject) iferr_return;
		}
	}

	for (const Group& group : groups)
	{
		// Few copies without a colour of their own stay plain objects.
		if (!group.hasColor && !group.hasInstances && group.count < BATCH_MINIMUM)
		{
			for (maxon::Int index : group.leaves)
			{
				WriteObject(writer, _leaves[index], group.resolved) iferr_return;
				itemIds[index] = KeyId("object_", _leaves[index].key);
			}
			continue;
		}
		maxon::BaseArray<cinema::Matrix> matrices;
		maxon::BaseArray<cinema::Vector> colors;
		maxon::BaseArray<maxon::Vector2d> keys;
		// The particle or clone each copy is, when a material reads something per copy.
		maxon::BaseArray<ElementRef> elements;
		const maxon::Bool reading = !group.resolved.reads.IsEmpty();
		matrices.EnsureCapacity(group.count) iferr_return;
		colors.EnsureCapacity(group.count) iferr_return;
		for (maxon::Int index : group.leaves)
		{
			const Leaf& leaf = _leaves[index];
			// The copies of a multi-instance share the keys of the one leaf they come from (Redshift
			// gives them one value, measured).
			const maxon::Vector2d key(leaf.nameKey, maxon::Float64(leaf.objectId));
			if (leaf.instanceSet == NOTOK)
			{
				matrices.Append(leaf.mg) iferr_return;
				colors.Append(leaf.hasColor ? leaf.color : cinema::Vector(0.5)) iferr_return;
				if (group.resolved.objectKeys)
				{
					keys.Append(key) iferr_return;
				}
				if (reading)
				{
					elements.Append(leaf.element) iferr_return;
				}
				continue;
			}
			// A multi-instance: the mesh once per copy. The leaf's matrix is relative to a copy.
			const InstanceSet& set = _instanceSets[leaf.instanceSet];
			for (maxon::Int i = 0; i < set.matrices->GetCount(); ++i)
			{
				matrices.Append((*set.matrices)[i] * leaf.mg) iferr_return;
				colors.Append(set.colors ? cinema::Vector((*set.colors)[i].r, (*set.colors)[i].g, (*set.colors)[i].b) : cinema::Vector(0.5)) iferr_return;
				if (group.resolved.objectKeys)
				{
					keys.Append(key) iferr_return;
				}
				if (reading)
				{
					elements.Append(set.source ? ElementRef { set.source, set.indices ? (*set.indices)[i] : maxon::Int32(i) } : leaf.element) iferr_return;
				}
			}
		}
		CopyData copies;
		if (reading)
		{
			copies.reads = &group.resolved.reads;
			copies.announce = &group.resolved.announce;
			copies.elements = &elements;
			copies.object = _leaves[group.leaves[0]].object;
			// (User data is read from the first copy's object and what is above it: one value for the instancer.)
			copies.properties = LeafProperties(writer, _leaves[group.leaves[0]], group.resolved, true, &elements) iferr_return;
		}
		if (_settings.itemNames && _leaves[group.leaves[0]].object)
			copies.name = _leaves[group.leaves[0]].object->GetName();
		const maxon::String instancerId = KeyId("instancer_", _leaves[group.leaves[0]].key);
		WriteInstancer(writer, instancerId, group.resolved, matrices, group.hasColor ? &colors : nullptr, group.resolved.objectKeys ? &keys : nullptr,
			_leaves[group.leaves[0]].visibility, copies) iferr_return;
		writer.NameItem(InstancerName(_leaves[group.leaves[0]]));
		NoteOwned(_leaves[group.leaves[0]].ownerObject, instancerId) iferr_return;
		for (maxon::Int index : group.leaves)
		{
			itemIds[index] = instancerId;
			NoteUnfollowed(_leaves[index].ownerObject) iferr_return;
		}
	}
	if (_partial)
		return maxon::OK;

	// The volumes before the lights, whose lists name them as well.
	maxon::BaseArray<maxon::String> volumeIds;
	WriteVolumes(writer, state, volumes, volumeOwners, volumeIds) iferr_return;
	for (maxon::Int index = 0; index < _leaves.GetCount(); ++index)
	{
		if (leafVolumes[index] != NOTOK)
			itemIds[index] = volumeIds[leafVolumes[index]];
	}

	_writtenLights.Reset();
	for (const Leaf& leaf : _leaves)
	{
		if (leaf.kind != LEAF::LIGHT)
			continue;
		LightLinking linking;
		NoteListSwitches(writer, _doc, leaf.object);
		const maxon::Bool linked = GetLightLinking(leaf, itemIds, linking) iferr_return;
		_lightLinking = _lightLinking || linked;
		const maxon::String id = KeyId("light_", leaf.key);
		ExportLight(writer, _coords, _colors, leaf.object, leaf.mg, id, _settings.lightMultiplier, linked ? &linking : nullptr,
			EeveeHidesLights(_settings), _settings.eevee, _settings.cycles4dLights && IsSetUpForCycles4D(_doc)) iferr_return;
		// An object of the document is walked under its own GUID (Collect, Walk), with its matrix
		// formed from the local ones of its parents: such a light can be written again by itself.
		if (leaf.key == ObjectKey(leaf.object))
		{
			WrittenLight written;
			written.object = leaf.object;
			written.id = id;
			written.linked = linked;
			written.linking = std::move(linking);
			_writtenLights.Append(std::move(written)) iferr_return;
		}
		else
		{
			// A light a generator made (a Cloner's): written with the whole scene only.
			NoteFixed(leaf.ownerObject) iferr_return;
		}
	}

	WriteLines(writer, itemIds) iferr_return;

	if (_camera && _settings.writeCamera)
	{
		CameraValues camera = CameraValues::Read(_camera, _settings.cycles4dTags);
		// Octane's auto focus (0.4.0), among the meshes of this export.
		FocusAutomatically(camera);
		cinema::Matrix cameraMotion[2];
		const maxon::Bool moves = _motionOpen && _motionClose && _motionOpen->hasCamera && _motionClose->hasCamera &&
			(_motionOpen->camera != camera.mg || _motionClose->camera != camera.mg);
		if (moves)
		{
			cameraMotion[0] = _motionOpen->camera;
			cameraMotion[1] = _motionClose->camera;
		}
		// (A Blender whose version is not known is taken for one that can, as everywhere: ExportSettings::blenderVersion.)
		const maxon::Bool noPanorama = _settings.eevee && _settings.blenderVersion != 0 && _settings.blenderVersion < EEVEE_PANORAMA_VERSION;
		ExportCamera(writer, _coords, camera, _settings.depthOfField, noPanorama, CameraFraming::Full(_settings.width, _settings.height, _settings.pixelAspect),
			moves ? cameraMotion : nullptr, _settings.eevee, _settings.lensPasses) iferr_return;
		// The camera's effects (the Imager tab of its Cycles Camera tag). Without any there is no item,
		// and Blender's compositor stays off.
		const ImagerChain imager = ImagerChain::Read(_camera, _settings.redshiftEffects, _settings.octaneImager, _settings.octanePost,
			_settings.cycles4dTags) iferr_return;
		ImagerTarget target;
		target.blenderVersion = _settings.blenderVersion;
		target.eevee = _settings.eevee;
		target.frame = _doc->GetTime().GetFrame(_doc->GetFps());
		ExportImager(writer, imager, _colors, target) iferr_return;
	}
	WriteWorld(writer, state, itemIds) iferr_return;
	return FinishWrite(writer, state);
}

// The `trace_sets` item (0.5.0; scene/trace_sets.h) of the leaves and the items they became.
maxon::Result<void> SceneExporter::WriteTraces(SceneWriter& writer, const maxon::BaseArray<maxon::String>& itemIds)
{
	iferr_scope;
	maxon::Bool any = false;
	for (const Leaf& leaf : _leaves)
		any = any || leaf.trace.asking || leaf.trace.seen;
	if (!any)
		return maxon::OK;
	maxon::BaseArray<TraceLeaf> leaves;
	leaves.EnsureCapacity(_leaves.GetCount()) iferr_return;
	for (maxon::Int index = 0; index < _leaves.GetCount(); ++index)
	{
		const Leaf& leaf = _leaves[index];
		TraceLeaf traced;
		traced.owner = leaf.ownerObject;
		traced.tags = leaf.trace;
		traced.light = leaf.kind == LEAF::LIGHT;
		traced.itemId = traced.light ? KeyId("light_", leaf.key) : itemIds[index];
		if (leaf.kind == LEAF::HAIR || leaf.kind == LEAF::TRAIL)
			traced.kind = TRACEITEM::HAIR;
		else if (leaf.kind != LEAF::MESH && leaf.kind != LEAF::PARTICLES && leaf.kind != LEAF::XPARTICLES)
			traced.kind = TRACEITEM::OTHER;
		leaves.Append(std::move(traced)) iferr_return;
	}
	const maxon::Bool written = WriteTraceSets(writer, _doc, leaves, _settings.eevee) iferr_return;
	_lightLinking = _lightLinking || written;
	return maxon::OK;
}

// The `lines` items (0.3.0): one per Line Art tab that counts for something, naming the items its objects became; then what else
// names them, the trace sets.
maxon::Result<void> SceneExporter::WriteLines(SceneWriter& writer, const maxon::BaseArray<maxon::String>& itemIds)
{
	iferr_scope;
	struct Lines
	{
		maxon::UInt64 key = 0;
		const cinema::BaseTag* tag = nullptr;
		maxon::BaseArray<maxon::String> objects;
		maxon::Bool hair = false;
		maxon::Bool particles = false;
		maxon::Bool trails = false;
		maxon::Bool volumes = false;
		maxon::Bool fog = false;
		maxon::Bool splats = false;
	};
	maxon::BaseArray<Lines> all;
	// What Line Art leaves out of every computation: a Cycles Fog's box (a volume, no surface), and what the camera does
	// not see (it neither has lines nor hides any in the picture).
	maxon::BaseArray<maxon::String> ignore;
	for (maxon::Int index = 0; index < _leaves.GetCount(); ++index)
	{
		const Leaf& leaf = _leaves[index];
		const maxon::String itemId = index < itemIds.GetCount() ? itemIds[index] : maxon::String();
		// (Hair, particles, trails and volumes are no part of Line Art, whatever sees them.)
		const maxon::Bool surface = leaf.kind == LEAF::MESH || leaf.kind == LEAF::PROXY;
		const maxon::Bool left = leaf.kind == LEAF::FOG || leaf.kind == LEAF::OCTANE_VOLUME || leaf.kind == LEAF::SPLATS || (surface && !leaf.visibility.camera);
		if (itemId.IsPopulated() && left && !ignore.Contains(itemId))
		{
			ignore.Append(itemId) iferr_return;
		}
		if (!leaf.lineTag || leaf.kind == LEAF::LIGHT)
			continue;
		Lines* lines = nullptr;
		for (Lines& candidate : all)
		{
			if (candidate.key == leaf.lineKey)
				lines = &candidate;
		}
		if (!lines)
		{
			Lines& added = all.Append() iferr_return;
			added.key = leaf.lineKey;
			added.tag = leaf.lineTag;
			lines = &added;
		}
		lines->hair = lines->hair || leaf.kind == LEAF::HAIR;
		lines->particles = lines->particles || leaf.kind == LEAF::PARTICLES || leaf.kind == LEAF::XPARTICLES;
		lines->trails = lines->trails || leaf.kind == LEAF::TRAIL;
		lines->volumes = lines->volumes || leaf.kind == LEAF::VOLUME || leaf.kind == LEAF::OCTANE_VOLUME;
		lines->splats = lines->splats || leaf.kind == LEAF::SPLATS;
		lines->fog = lines->fog || leaf.kind == LEAF::FOG;
		if (itemId.IsPopulated() && surface && leaf.visibility.camera && !lines->objects.Contains(itemId))
		{
			lines->objects.Append(itemId) iferr_return;
		}
	}
	const CameraFraming framing = _settings.framing.width > 0 ? _settings.framing : CameraFraming::Full(_settings.width, _settings.height, _settings.pixelAspect);
	for (const Lines& lines : all)
	{
		const cinema::BaseObject* const owner = lines.tag->GetObject();
		const maxon::String name = owner ? owner->GetName() : maxon::String();
		const LineArtValues values = LineArtValues::Read(lines.tag, _doc);
		maxon::String without;
		const auto add = [&without](maxon::Bool there, const maxon::Char* what)
		{
			if (there)
				without += (without.IsEmpty() ? maxon::String() : ", "_s) + maxon::String(what);
		};
		add(lines.hair, "hair");
		add(lines.particles, "particles");
		add(lines.trails, "X-Particles trails");
		add(lines.volumes, "volumes");
		add(lines.fog, "Cycles Fog objects");
		add(lines.splats, "Gaussian splats");
		if (without.IsPopulated())
			writer.Warn(FormatString("Line Art of \"@\": what is below the tag and has no surface draws no lines (@).", name, without));
		if (lines.objects.IsEmpty())
		{
			writer.Warn(FormatString("Line Art of \"@\": nothing below the tag has a surface the camera sees; no lines are drawn.", name));
			continue;
		}
		if (values.custom && !values.camera)
			writer.Warn(FormatString("Line Art of \"@\": \"Custom\" is chosen but no camera is linked; the lines follow the active camera.", name));
		const cinema::BaseObject* const seen = values.camera ? values.camera : _camera;
		const CAMERAKIND seenKind = seen ? CameraValues::Read(seen).kind : CAMERAKIND::PERSPECTIVE;
		if (seenKind == CAMERAKIND::PANORAMIC)
			writer.Warn(FormatString("Line Art of \"@\": Blender's Line Art has no panoramic camera; the lines are computed as through a perspective camera of the same lens.", name));
		if (seenKind == CAMERAKIND::LENS_SIMULATION)
			writer.Warn(FormatString("Line Art of \"@\": Blender's Line Art knows no lens simulation; the lines are computed as through a perspective camera of the same lens, without its distortion.", name));
		if (_settings.motionBlur)
			writer.Warn(FormatString("Line Art of \"@\": the lines get no motion blur; they are drawn at the frame's moment.", name));
		ExportLines(writer, _coords, _colors, KeyId("lines_", lines.key), values, lines.objects, ignore, framing) iferr_return;
	}
	return WriteTraces(writer, itemIds);
}

// The `volume` items: one per object of the document that shows volume grids or names a Redshift Volume object's file.
maxon::Result<void> SceneExporter::WriteVolumes(SceneWriter& writer, WriteState& state, const maxon::BaseArray<VolumeSource>& volumes,
	const maxon::BaseArray<maxon::UInt64>& owners, maxon::BaseArray<maxon::String>& ids)
{
	iferr_scope;
	ids.Reset();
	for (maxon::Int i = 0; i < volumes.GetCount(); ++i)
	{
		// A Redshift volume material (0.3.0) or a material of Cycles nodes (its Volume input, 0.3.0) on the owner
		// shades the volume, unless a Cycles Object tag's Volume tab is switched on: the tab is a setting of the volume itself,
		// on the object, asked for explicitly, and the one rule holds for every material (docs/architecture.md, decision 46).
		maxon::String materialId;
		cinema::BaseMaterial* const material = volumes[i].material;
		if (material && !FindObjectTag(volumes[i].owner, CYCLESOBJECT_VOLUME_ENABLE))
		{
			materialId = state.materials.GetVolumeMaterialId(material) iferr_return;
		}
		else if (material && (IsRedshiftVolumeMaterial(material) || IsCyclesNodeMaterial(material)))
		{
			writer.Warn(FormatString("Volume \"@\": its material \"@\" is not used; the Volume tab of its Cycles Object tag, which is switched on, shades it.",
				volumes[i].owner ? volumes[i].owner->GetName() : maxon::String(), material->GetName()));
		}
		const maxon::String id = KeyId("volume_", owners[i]);
		const maxon::Bool written = ExportVolume(writer, _coords, _doc, id, volumes[i], materialId) iferr_return;
		ids.Append(written ? id : maxon::String()) iferr_return;
	}
	return maxon::OK;
}

// The `environment` items and the `world` item, and what the IPR needs to know of them (_writtenEnvironments, _writtenWorld).
maxon::Result<void> SceneExporter::WriteWorld(SceneWriter& writer, WriteState& state, const maxon::BaseArray<maxon::String>& itemIds)
{
	iferr_scope;
	// The world, per role (the top environment wins, per role):
	// what the camera sees, what lights the scene and the world's fog each come from the highest Sky object,
	// Redshift dome light or Cycles Environment in the Object Manager that renders and asks for that role.
	// Without one for the camera and none for the light, the plain world of the render settings.
	_writtenWorld = WrittenWorld();
	const WorldSource* used[3] = { nullptr, nullptr, nullptr };
	// The environments that are linked to objects light by items of their own (0.5.0, scene/environment_lights.h); what they are no
	// candidates for is taken from the roles here. A scene without a list has none, and every role is what its environment asks for.
	maxon::BaseArray<LinkedEnvironment> linked;
	maxon::Bool tagIncludes = false;
	FindLinkedEnvironments(itemIds, linked, tagIncludes) iferr_return;
	maxon::BaseArray<EnvironmentRoles> roles;
	for (const WorldSource& source : _worlds)
	{
		roles.Append(source.roles) iferr_return;
	}
	const maxon::Bool ordinaryLights = TakeLinkedRoles(writer, linked, roles);
	const auto findLinked = [&](const WorldSource& source) -> const LinkedEnvironment*
	{
		for (const LinkedEnvironment& environment : linked)
		{
			if (&_worlds[environment.source] == &source)
				return &environment;
		}
		return nullptr;
	};
	// Octane's visible environment is what the camera sees, in front of any other wherever it is in the Object Manager, as Octane
	// shows it (0.4.0: measured, a visible environment below a primary one is seen); of several, the highest.
	for (const WorldSource& source : _worlds)
	{
		if (source.kind == WORLDPART::OCTANE && IsOctaneBackplate(source.object))
		{
			used[0] = &source;
			break;
		}
	}
	for (maxon::Int position = 0; position < _worlds.GetCount(); ++position)
	{
		const WorldSource& source = _worlds[position];
		if (source.kind == WORLDPART::BACKGROUND)
			continue;
		const maxon::Bool wants[3] = { roles[position].camera, roles[position].lighting && ordinaryLights, roles[position].fog };
		for (maxon::Int role = 0; role < 3; ++role)
		{
			if (!used[role] && wants[role])
				used[role] = &source;
		}
	}
	// A Background object is seen where no other environment is seen by the camera, wherever it is in the Object
	// Manager (measured with the Standard renderer: a Sky above or below it covers it); of several, the highest.
	const WorldSource* firstBackground = nullptr;
	for (const WorldSource& source : _worlds)
	{
		if (source.kind == WORLDPART::BACKGROUND && !firstBackground)
			firstBackground = &source;
	}
	if (!used[0])
		used[0] = firstBackground;
	// Last an environment made for the objects of its list, where the camera sees no other.
	for (const LinkedEnvironment& environment : linked)
	{
		if (!used[0] && environment.include && _worlds[environment.source].roles.camera)
			used[0] = &_worlds[environment.source];
	}
	// A role a dome light fills is filled by every dome light that asks for it, added, as Redshift renders several
	// (0.3.0: measured, the light and what the camera sees of two domes is their sum, in either order).
	maxon::BaseArray<WorldPart> domes;
	for (const WorldSource& source : _worlds)
	{
		if (source.kind != WORLDPART::DOME)
			continue;
		WorldPart part;
		part.kind = WORLDPART::DOME;
		part.object = source.object;
		part.mg = source.mg;
		domes.Append(part) iferr_return;
	}
	const auto addedDome = [&used](const WorldSource& source) -> maxon::Bool
	{
		return source.kind == WORLDPART::DOME && ((source.roles.camera && used[0] && used[0]->kind == WORLDPART::DOME) ||
			(source.roles.lighting && used[1] && used[1]->kind == WORLDPART::DOME));
	};
	static const maxon::Char* const KIND_NAMES[] = { "", "Sky object", "Redshift dome light", "Cycles Environment", "Background object", "Environment object",
		"Octane environment", "Cycles 4D sky" };
	maxon::Bool alone = used[0] || used[1];
	for (const WorldSource& source : _worlds)
	{
		const maxon::Bool isUsed = &source == used[0] || &source == used[1] || &source == used[2] || addedDome(source);
		// One that asks for a role and fills none is named; one that asks for none is passed over silently.
		if (!isUsed && source.kind == WORLDPART::BACKGROUND)
		{
			writer.Warn(&source != firstBackground
				? FormatString("Environment: the Background object \"@\" is not used: the Background object \"@\" above it in the Object Manager is.",
					source.object->GetName(), firstBackground->object->GetName())
				: FormatString("Environment: the Background object \"@\" is not seen: the @ \"@\" is what the camera sees, and covers it as a Sky object does in Cinema 4D.",
					source.object->GetName(), maxon::String(KIND_NAMES[maxon::Int(used[0]->kind)]), used[0]->object->GetName()));
		}
		else if (!isUsed && (source.roles.camera || source.roles.lighting || source.roles.fog) && !findLinked(source))
		{
			writer.Warn(FormatString("Environment: the @ \"@\" is not used: environments above it in the Object Manager fill each of its roles.",
				source.object->GetType() == Orssky ? "Redshift Sun & Sky"_s : maxon::String(KIND_NAMES[maxon::Int(source.kind)]), source.object->GetName()));
		}
		// (A Material type's world is its node graph's: its images and its values only a whole export follows.)
		if (isUsed && (source.kind != WORLDPART::ENVIRONMENT || !source.own || GetIntParameter(source.object, CYCLESENV_TYPE, CYCLESENV_TYPE_SKY) == CYCLESENV_TYPE_MATERIAL))
			alone = false;
	}
	// The world can be written again by itself (WriteWorldAlone) when every role is a Cycles Environment of the
	// document or nothing; then those are followed and every other environment is the whole export's.
	for (const WorldSource& source : _worlds)
	{
		const maxon::Bool isUsed = &source == used[0] || &source == used[1] || &source == used[2];
		// (A linked one that is no part of the world is followed by itself: WriteLinkedEnvironments.)
		if (source.kind == WORLDPART::ENVIRONMENT && !(isUsed && alone) && (isUsed || !_settings.LinksEnvironments() || !findLinked(source)))
		{
			NoteFixed(source.owner) iferr_return;
		}
	}
	WorldPart parts[3];
	for (maxon::Int role = 0; role < 3; ++role)
	{
		if (!used[role])
			continue;
		parts[role].kind = used[role]->kind;
		parts[role].object = used[role]->object;
		parts[role].mg = used[role]->mg;
		parts[role].material = used[role]->material;
		_writtenWorld.objects[role] = used[role]->object;
		_writtenWorld.roles[role] = used[role]->roles;
		if (used[role]->kind == WORLDPART::ENVIRONMENT)
			_writtenWorld.listKeys[role] = EnvironmentListKey(used[role]->object, _doc);
	}
	if (_settings.LinksEnvironments() && !linked.IsEmpty())
	{
		WriteLinkedEnvironments(state.materials, linked) iferr_return;
		_writtenWorld.backgroundOnly = !used[1];
		if (tagIncludes && used[1] && used[1]->kind != WORLDPART::ENVIRONMENT)
		{
			writer.Warn(FormatString("Environment: the @ \"@\" lights every object, also those whose Cycles Object tag includes other environments only: just a Cycles Environment can be kept from an object.",
				maxon::String(KIND_NAMES[maxon::Int(used[1]->kind)]), used[1]->object->GetName()));
		}
	}
	// A scene set up for Cycles 4D without an environment for either role: black, as Cycles 4D renders it (0.4.0; measured: a
	// card 0 without a sky), unless the Render Settings' world is set.
	cinema::Vector worldColor = _settings.worldColor;
	maxon::Float64 worldStrength = _settings.worldStrength;
	if (!used[0] && !used[1] && !_writtenWorld.backgroundOnly && domes.IsEmpty() && _settings.cycles4dLights && worldColor == RENDER_SETTINGS_WORLD_COLOR && worldStrength == 1.0 &&
		IsSetUpForCycles4D(_doc))
	{
		writer.Warn("Cycles 4D: the scene is set up for Cycles 4D (its render settings are in the render data) and has no sky: its world is black, as "
			"Cycles 4D renders it (a world colour set in the Render Settings is used instead)."_s);
		worldColor = cinema::Vector(0.0);
		worldStrength = 0.0;
	}
	ExportWorldItem(state.materials, parts[0], parts[1], parts[2], maxon::Block<const WorldPart>(domes.GetFirst(), domes.GetCount()), worldColor, worldStrength, &_writtenWorld.images,
		_settings.lightMultiplier, _writtenWorld.backgroundOnly) iferr_return;
	_writtenWorld.alone = alone;
	return maxon::OK;
}

maxon::Result<void> SceneExporter::FinishWrite(SceneWriter& writer, WriteState& state)
{
	iferr_scope;
	// The objects nodes of the materials and the world named (0.3.0): an `empty` at each one's place, once however
	// many nodes name it, whatever the object is (it may render nothing itself: a null, a camera, a hidden object). The
	// bridge resolves the nodes' references after the whole request, so the items may come after the materials.
	_namedObjects.Reset();
	for (const NamedObject& named : state.materials.GetNamedObjects())
	{
		WriteEmptyAlone(writer, _coords, named.id, named.object);
		writer.NameItem(named.object->GetName());   // for a Blender file saved from the scene (save_blend)
		_namedObjects.Append(named) iferr_return;
	}
	if (_settings.noteFollowed)
	{
		state.materials.TakeIds(_materialIds) iferr_return;
	}
	return maxon::OK;
}

maxon::Result<maxon::String> SceneExporter::GetListing() const
{
	iferr_scope;

	maxon::String text;
	for (const Leaf& leaf : _leaves)
	{
		if (leaf.kind == LEAF::LIGHT)
		{
			if (leaf.object->GetType() == ID_LIGHT_OBJECT)
				text += FormatString("cycles light \"@\" type=@ pos=@\n", leaf.path, GetIntParameter(leaf.object, CYCLESLIGHT_TYPE, 0), VectorText(leaf.mg.off));
			else
				text += FormatString("light \"@\" type=@ pos=@\n", leaf.path, GetIntParameter(leaf.object, LIGHT_TYPE, 0), VectorText(leaf.mg.off));
			continue;
		}
		if (leaf.kind == LEAF::HAIR || leaf.kind == LEAF::PARTICLES)
		{
			text += FormatString("@ \"@\" pos=@\n", leaf.kind == LEAF::HAIR ? "hair"_s : "particles"_s, leaf.path, VectorText(leaf.mg.off));
			continue;
		}
		if (leaf.kind == LEAF::VOLUME)
		{
			text += FormatString("volume \"@\" pos=@\n", leaf.path, VectorText(leaf.mg.off));
			continue;
		}
		if (leaf.kind == LEAF::TRAIL)
		{
			text += FormatString("trail \"@\" pos=@\n", leaf.path, VectorText(leaf.mg.off));
			continue;
		}
		if (leaf.kind == LEAF::XPARTICLES)
		{
			// (Its particles are read when it is written: their number is not known here.)
			text += FormatString("xparticles \"@\" pos=@ mode=@ spheres=@ scale=@\n", leaf.path, VectorText(leaf.mg.off), GetEmitterParticleMode(leaf.object),
				maxon::Int(GetEmitterSpheres(leaf.object)), NumberText(GetEmitterParticleScale(leaf.object)));
			continue;
		}
		if (leaf.kind == LEAF::OCTANE_VOLUME)
		{
			text += FormatString("octane volume \"@\" pos=@ type=@\n", leaf.path, VectorText(leaf.mg.off), GetIntParameter(leaf.object, VOLOBJ_TYPE, VOLOBJ_TYPE_GENERATOR));
			continue;
		}
		if (leaf.kind == LEAF::SPLATS)
		{
			text += FormatString("splats \"@\" pos=@\n", leaf.path, VectorText(leaf.mg.off));
			continue;
		}
		if (leaf.kind == LEAF::PROXY)
		{
			maxon::String extra;
			if (leaf.instanceSet != NOTOK)
				extra = FormatString(" instances=@", _instanceSets[leaf.instanceSet].matrices->GetCount());
			text += FormatString("proxy \"@\" pos=@ file=\"@\"@\n", leaf.path, VectorText(leaf.mg.off),
				leaf.object->GetDataInstanceRef().GetFilename(CYCLESPROXY_FILE).GetFileString(), extra);
			continue;
		}
		if (leaf.kind == LEAF::FOG)
		{
			text += FormatString("fog \"@\" pos=@ size=@\n", leaf.path, VectorText(leaf.mg.off),
				VectorText(GetVectorParameter(leaf.object, CYCLESFOG_SIZE, cinema::Vector(FOG_DEFAULT_SIZE))));
			continue;
		}
		const cinema::PolygonObject* const mesh = static_cast<const cinema::PolygonObject*>(leaf.object);
		const cinema::BaseMaterial* const material = GetStackMaterial(leaf.stack);
		maxon::String extra;
		if (leaf.instanceSet != NOTOK)
			extra = FormatString(" instances=@", _instanceSets[leaf.instanceSet].matrices->GetCount());
		if (leaf.cycles4dLight)
			extra += " emits"_s;    // the screen of a Cycles 4D light object (0.4.0)
		text += FormatString("mesh \"@\" points=@ polygons=@ pos=@ size=@ material=\"@\"@\n", leaf.path, mesh->GetPointCount(), mesh->GetPolygonCount(),
			VectorText(leaf.mg.off), VectorText(mesh->GetRad() * 2.0), material ? material->GetName() : maxon::String(), extra);
	}
	// Every candidate for the world, the one used first (Write()).
	for (const WorldSource& source : _worlds)
	{
		if (source.kind == WORLDPART::SKY)
			text += FormatString("sky \"@\" material=\"@\"\n", source.object->GetName(), source.material ? source.material->GetName() : maxon::String());
		else if (source.kind == WORLDPART::OCTANE)
			text += FormatString("octane environment \"@\"\n", source.object->GetName());
		else if (source.kind == WORLDPART::CYCLES4D)
			text += FormatString("cycles4d sky \"@\" material=\"@\"\n", source.object->GetName(), source.material ? source.material->GetName() : maxon::String());
		else if (source.kind == WORLDPART::DOME)
			text += FormatString("@ \"@\"\n", source.object->GetType() == Orssky ? "redshift sky"_s : "dome"_s, source.object->GetName());
		else if (source.kind == WORLDPART::BACKGROUND)
			text += FormatString("background \"@\" material=\"@\"\n", source.object->GetName(), source.material ? source.material->GetName() : maxon::String());
		else
			text += FormatString("environment \"@\" type=@\n", source.object->GetName(), GetIntParameter(source.object, CYCLESENV_TYPE, 0));
	}
	if (_camera)
		text += FormatString("camera \"@\" pos=@\n", _camera->GetName(), VectorText(_camera->GetMg().off));
	for (const maxon::String& note : _notes)
		text += FormatString("note @\n", note);
	return text;
}

maxon::Result<maxon::String> SceneExporter::GetSourceListing() const
{
	iferr_scope;

	JsonWriter json;
	json.BeginObject();
	json.BeginArray("leaves");
	for (const Leaf& leaf : _leaves)
	{
		if (leaf.kind != LEAF::MESH)
			continue;
		const cinema::PolygonObject* const mesh = static_cast<const cinema::PolygonObject*>(leaf.object);
		json.BeginObject();
		json.String("path", leaf.path);
		json.Bool("generated", leaf.generated);
		json.Bool("deformed", leaf.deformed);
		json.String("key", maxon::String::HexToString(leaf.key, false));
		json.String("object", maxon::String::HexToString(maxon::UInt64(reinterpret_cast<maxon::UInt>(mesh)), false));
		json.String("identity", maxon::String::HexToString(HashMeshIdentity(mesh), false));
		// The data hash first: reading the data themselves changes it in Cinema 4D 2027 (mesh_export.h).
		json.String("data_hash", maxon::String::HexToString(HashMeshContent(mesh, MESHHASH::DATA_HASH), false));
		json.String("content", maxon::String::HexToString(HashMeshContent(mesh, MESHHASH::BYTES), false));
		json.String("data_hash_after", maxon::String::HexToString(HashMeshContent(mesh, MESHHASH::DATA_HASH), false));
		json.String("owner", maxon::String::HexToString(maxon::UInt64(reinterpret_cast<maxon::UInt>(leaf.ownerObject)), false));
		if (leaf.ownerObject)
		{
			const maxon::Float64 dirty[4] = { maxon::Float64(leaf.ownerObject->GetDirty(cinema::DIRTYFLAGS::DATA)),
				maxon::Float64(leaf.ownerObject->GetDirty(cinema::DIRTYFLAGS::MATRIX)), maxon::Float64(leaf.ownerObject->GetDirty(cinema::DIRTYFLAGS::CACHE)),
				maxon::Float64(leaf.ownerObject->GetDirty(cinema::DIRTYFLAGS::CHILDREN)) };
			json.Floats("owner_dirty", dirty, 4);
		}
		json.EndObject();
	}
	json.EndArray();
	json.EndObject();
	return json.GetText();
}

// --- the point under the mouse (the IPR's navigation) ----------------------------------------

// The nearest hit closer than `best` of the ray o + d t (t in document units along the world ray; o
// and d already in the mesh's own axes) with the mesh: its bounding box first, then every triangle
// (a quad as two, as Cinema 4D splits it), both sides (Moeller and Trumbore). Updates `best`.
static maxon::Bool HitMesh(const cinema::PolygonObject* mesh, const cinema::Vector& o, const cinema::Vector& d, maxon::Float64& best)
{
	const cinema::Vector centre = mesh->GetMp();
	const cinema::Vector half = mesh->GetRad();
	maxon::Float64 enter = 0.0;
	maxon::Float64 leave = best;
	for (maxon::Int axis = 0; axis < 3; ++axis)
	{
		const maxon::Float64 low = centre[axis] - half[axis] - 1e-6;
		const maxon::Float64 high = centre[axis] + half[axis] + 1e-6;
		if (maxon::Abs(d[axis]) < 1e-300)
		{
			if (o[axis] < low || o[axis] > high)
				return false;
			continue;
		}
		maxon::Float64 t0 = (low - o[axis]) / d[axis];
		maxon::Float64 t1 = (high - o[axis]) / d[axis];
		if (t0 > t1)
			std::swap(t0, t1);
		enter = maxon::Max(enter, t0);
		leave = maxon::Min(leave, t1);
		if (enter > leave)
			return false;
	}

	const cinema::Vector* const points = mesh->GetPointR();
	const cinema::CPolygon* const polygons = mesh->GetPolygonR();
	const maxon::Int32 pointCount = mesh->GetPointCount();
	if (!points || !polygons)
		return false;
	maxon::Bool hit = false;
	const auto triangle = [&](maxon::Int32 a, maxon::Int32 b, maxon::Int32 c)
	{
		if (a < 0 || b < 0 || c < 0 || a >= pointCount || b >= pointCount || c >= pointCount)
			return;
		const cinema::Vector e1 = points[b] - points[a];
		const cinema::Vector e2 = points[c] - points[a];
		const cinema::Vector p = Cross(d, e2);
		const maxon::Float64 det = Dot(e1, p);
		if (maxon::Abs(det) < 1e-300)
			return;
		const maxon::Float64 inverse = 1.0 / det;
		const cinema::Vector s = o - points[a];
		const maxon::Float64 u = Dot(s, p) * inverse;
		if (u < 0.0 || u > 1.0)
			return;
		const cinema::Vector q = Cross(s, e1);
		const maxon::Float64 v = Dot(d, q) * inverse;
		if (v < 0.0 || u + v > 1.0)
			return;
		const maxon::Float64 t = Dot(e2, q) * inverse;
		if (t > 1e-9 && t < best)
		{
			best = t;
			hit = true;
		}
	};
	const maxon::Int32 polygonCount = mesh->GetPolygonCount();
	for (maxon::Int32 i = 0; i < polygonCount; ++i)
	{
		const cinema::CPolygon& polygon = polygons[i];
		triangle(polygon.a, polygon.b, polygon.c);
		if (polygon.c != polygon.d)
			triangle(polygon.a, polygon.c, polygon.d);
	}
	return hit;
}

maxon::Bool SceneExporter::FindNearestHit(const cinema::Vector& origin, const cinema::Vector& direction, maxon::Float64 length,
	const maxon::Delegate<maxon::Bool(const cinema::BaseObject*)>& accept, maxon::Float64& distance) const
{
	maxon::Float64 best = length;
	maxon::Bool found = false;
	const auto test = [&](const cinema::PolygonObject* mesh, const cinema::Matrix& mg)
	{
		// A copy scaled to nothing has no inverse (the SDK then gives the identity: the mesh would be hit unscaled at the origin).
		if (Dot(Cross(mg.sqmat.v1, mg.sqmat.v2), mg.sqmat.v3) == 0.0)
			return;
		// The ray in the mesh's own axes; its parameter stays the distance along the world ray.
		const cinema::Matrix inverse = ~mg;
		if (HitMesh(mesh, inverse * origin, inverse.sqmat * direction, best))
			found = true;
	};
	for (const Leaf& leaf : _leaves)
	{
		if (leaf.kind != LEAF::MESH || !leaf.visibility.camera)
			continue;
		if (accept && !accept(leaf.ownerObject))
			continue;
		const cinema::PolygonObject* const mesh = static_cast<const cinema::PolygonObject*>(leaf.object);
		if (leaf.instanceSet == NOTOK)
		{
			test(mesh, leaf.mg);
			continue;
		}
		// A multi-instance: the mesh once per copy (the leaf's matrix is relative to a copy).
		for (const cinema::Matrix& copy : *_instanceSets[leaf.instanceSet].matrices)
			test(mesh, copy * leaf.mg);
	}
	distance = best;
	return found;
}

maxon::Bool SceneExporter::FocusAutomatically(CameraValues& camera) const
{
	if (!camera.autoFocus || camera.dof != CAMERADOF::ON)
		return false;
	// The ray through the middle of the camera's picture (its film offset counted), as the IPR's navigation casts one.
	cinema::Vector origin;
	cinema::Vector direction;
	if (!CameraRay(camera, CameraFraming::Full(2, 2), 1.0, 1.0, origin, direction))
		return false;
	static const maxon::Float64 FARTHEST = 1.0e12;
	maxon::Float64 distance = 0.0;
	if (!FindNearestHit(origin, direction, FARTHEST, maxon::Delegate<maxon::Bool(const cinema::BaseObject*)>(), distance))
		return false;
	// Blender's focus distance is measured along the view axis.
	camera.focusDistance = distance * maxon::Abs(Dot(direction, camera.mg.sqmat.v3.GetNormalized()));
	return true;
}

} // namespace cyclesrender
