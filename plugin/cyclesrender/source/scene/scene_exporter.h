// SPDX-License-Identifier: Apache-2.0
// Finds what a Cinema 4D document renders and writes it as scene items for the bridge.

#ifndef CYCLESRENDER_SCENE_EXPORTER_H__
#define CYCLESRENDER_SCENE_EXPORTER_H__

#include "c4d.h"
#include "maxon/delegate.h"
#include "maxon/hashmap.h"

#include "../materials/material_export.h"
#include "../objects/scatter_object.h"
#include "camera_export.h"
#include "coords.h"
#include "cycles4d_notes.h"
#include "document_colors.h"
#include "element_data.h"
#include "environment_export.h"
#include "environment_lights.h"
#include "light_export.h"
#include "proxy_export.h"
#include "redshift_camera.h"
#include "scene_writer.h"
#include "splat_export.h"
#include "trace_sets.h"
#include "volume_export.h"
#include "xparticles_export.h"

namespace cyclesrender
{

/// What a render by Eevee does with Cycles Environments that light only some objects, which its one world cannot (0.5.0).
enum class EEVEEENVIRONMENTS
{
	NOT_HERE,                ///< the IPR, a Blender file: the scene's environment lights every object
	OFF,                     ///< a final frame with "One Render per Linked Environment" off: the same
	APART                    ///< a final frame: one render more for each, added by the bridge (protocol.md, "Linked environments")
} MAXON_ENUM_LIST(EEVEEENVIRONMENTS);

/// The render settings that change what is exported.
struct ExportSettings
{
	maxon::Int32 width = 1280;                         ///< image size in pixels
	maxon::Int32 height = 720;
	maxon::Float64 pixelAspect = 1.0;                  ///< width of a pixel over its height (Cinema 4D's Pixel Aspect)
	maxon::Bool depthOfField = false;                 ///< send the camera's focus and f-stop
	maxon::Bool eevee = false;                         ///< the engine is Eevee (no panoramic camera there before Blender 5.3)
	EEVEEENVIRONMENTS eeveeEnvironments = EEVEEENVIRONMENTS::NOT_HERE;
	/// Whether environments that light only some objects are sent as items of their own.
	maxon::Bool LinksEnvironments() const { return !eevee || eeveeEnvironments == EEVEEENVIRONMENTS::APART; }
	/// The Blender that renders, as BlenderVersionCode() (503 for 5.3; session/blender_install.h), and
	/// as Blender writes it. What it lacks is left out with a warning: nodes, sockets, settings and
	/// options of the Cycles node space (cycles_node_material.cpp). 0: not known, nothing is left out.
	maxon::Int32 blenderVersion = 0;
	maxon::String blenderVersionText;
	maxon::Float64 lightMultiplier = 1.0;              ///< applied to every light
	cinema::Vector worldColor = RENDER_SETTINGS_WORLD_COLOR;  ///< environment when the scene has no Sky object
	maxon::Float64 worldStrength = 1.0;
	maxon::Int32 bakeResolution = 1024;                ///< side of the texture a shader is baked into
	maxon::Bool motionBlur = false;                    ///< final frames only; the caller samples the shutter (MotionSample)
	maxon::Float64 shutter = 0.5;                      ///< time the shutter is open, in frames
	maxon::Float64 shutterCentre = 0.0;                ///< middle of that time relative to the frame, in frames (motion blur "Position")
	cinema::BaseObject* camera = nullptr;              ///< render through this camera; nullptr: the render view's
	RedshiftTranslation redshiftEffects;               ///< which of a Redshift camera's and RS Post-Effects' effects are translated (Render Settings, Scene Translation)
	maxon::Bool octaneImager = true;                   ///< the Octane Camera tag's Imager is translated (Render Settings, Scene Translation, Octane; 0.4.0)
	maxon::Bool octanePost = true;                     ///< the Octane Camera tag's post processing is translated (the same section; 0.4.0)
	/// Cycles 4D's lights and world are translated (Render Settings, Scene Translation, Cycles 4D, "Lights and World"; 0.4.0):
	/// its soft boxes and ring lights emit, a cySky's world, and in a scene set up for Cycles 4D the black world and Cinema 4D's
	/// lights at Cycles 4D's brightness (scene/cycles4d_lights.h).
	maxon::Bool cycles4dLights = true;
	/// Cycles 4D's camera and object tags are translated (the same section, "Camera and Object Tags"; 0.4.0): the cyCamera
	/// tag's exposure and depth of field, the cyObject tag's visibility (scene/cycles4d_tags.h).
	maxon::Bool cycles4dTags = true;
	maxon::Bool writeCamera = true;                    ///< false: leave the camera item out (the IPR sends it separately)
	/// Only what these objects of the document and the objects below them show is written (a Cycles Proxy's file, 0.4.0:
	/// objects/proxy_command.h); everything else is walked as always, for what it hands down and for what the objects
	/// shown refer to (an Instance object's reference renders where the instance is), and treated as switched off for the
	/// render. nullptr: the whole document.
	const maxon::HashSet<const cinema::BaseObject*>* only = nullptr;
	/// The IPR's record of what Blender holds: a mesh made from what Blender's copy was made from is
	/// not exported again (SceneWriter::KeepMesh; the preference "Skip Unchanged Meshes"). nullptr:
	/// every mesh is exported, as for final frames.
	const SyncState* reuse = nullptr;
	/// Note what each mesh is made from even without reuse (a scene sent from scratch), so that the
	/// next export can skip what did not change. Implied by reuse.
	maxon::Bool noteSources = false;
	/// Note what can be written again by itself when only its place changes (TakeWrittenObjects and what
	/// goes with it): for the IPR's updates of a change in progress.
	maxon::Bool noteFollowed = false;
	/// For SceneExporter::CollectOwners(): the material ids of the last whole export (TakeMaterialIds).
	const MaterialIdTable* materials = nullptr;
	/// Judge every mesh that is not judged by its identity by a pass over its data, as before Cinema 4D's
	/// data hashes were used (MESHHASH::BYTES): for comparisons (prefs/settings.h, IsIprUnoptimized).
	maxon::Bool hashBytes = false;
	/// Send `object`, `instancer` and `material` items with the Cinema 4D object's or material's name,
	/// which Blender then gives the datablock: for a file whose Cryptomatte manifest lists those names
	/// (final frames only, videopost/file_output.h). Off, the items are the same as before 0.3.0.
	maxon::Bool itemNames = false;
	/// Where the camera's picture lies in the image, for a custom camera of Line Art (the IPR's window may be of another
	/// shape: its framing). Without a width: the camera's picture fills the image of width x height.
	CameraFraming framing;
	/// The Depth and Vector passes and the transparent film of the render settings (0.5.0): a lens simulation's camera answers
	/// them otherwise than Blender's own, which the camera's export names (scene/lens_simulation.h).
	LensPasses lensPasses;
};

/// What one Write() did with the meshes, for tests and measurements.
struct ExportStats
{
	maxon::Int meshesExported = 0;     ///< exported in full
	maxon::Int meshesKept = 0;         ///< left as Blender holds them (ExportSettings::reuse)
	maxon::Int meshesByIdentity = 0;   ///< judged by what the object is (the rest by a hash of their data)
	maxon::Int meshesByDataHash = 0;   ///< of the rest: judged by Cinema 4D's own hashes of their arrays, without a pass over them (MESHHASH::DATA_HASH)
	maxon::Float64 meshMilliseconds = 0.0;   ///< spent deciding about and exporting meshes
	maxon::Int hairsGenerated = 0;     ///< Hair objects whose hairs were generated and written
	maxon::Int hairsKept = 0;          ///< Hair objects left as Blender holds them (ExportHair, reuse)
	maxon::Int xparticles = 0;         ///< particles of X-Particles emitters written (0.4.0)
	maxon::Float64 xparticlesSeconds = 0.0;   ///< spent reading them through Python (ReadXParticles)
};

/// Which rays see an object: the switches of its Compositing tag, or of the nearest one above it.
struct ObjectVisibility
{
	maxon::Bool camera = true;
	maxon::Bool shadow = true;         ///< casts shadows
	maxon::Bool diffuse = true;        ///< seen by bounced (GI) light
	maxon::Bool glossy = true;         ///< seen in reflections
	maxon::Bool transmission = true;   ///< seen through refracting and transparent surfaces
	maxon::Bool volumeScatter = true;  ///< seen by light scattered in volumes (Cycles Object tag only)
	maxon::Bool holdout = false;       ///< renders as a hole in the picture (Cycles Object tag only)
	maxon::Bool shadowCatcher = false; ///< shows only the shadows it receives (Cycles Object tag only)
	maxon::Int32 passIndex = 0;        ///< Blender's pass index (the Object Index pass): the Compositing tag's first enabled Object Buffer
	maxon::Bool IsDefault() const { return camera && shadow && diffuse && glossy && transmission && volumeScatter && !holdout && !shadowCatcher && passIndex == 0; }
};

//----------------------------------------------------------------------------------------
/// An `object` item Write() made that can be written again by itself when only its place changed
/// (SceneExporter::WriteObjectAlone): everything of the item but its matrix, and how the
/// matrix follows from the object of the document it belongs to. The `proxy` item of a Cycles Proxy
/// with one place is noted the same way (@p proxy), with what it says of its file instead of a mesh, and the `splats` item of a
/// Gaussian splat object (@p splats, with @p splatSource). The walk forms a matrix as a product
/// from the top of the document down; @p tail is the part below @p owner (the generator's cache and
/// the objects inside it), so that the product can be formed again in the same order and the item
/// agrees with a full export's to the last bit.
//----------------------------------------------------------------------------------------
struct WrittenObject
{
	const cinema::BaseObject* owner = nullptr;      ///< the object of the document itself, or the generator that made the mesh
	maxon::String id;                               ///< its `object` item
	maxon::String meshId;
	maxon::BaseArray<maxon::String> materialIds;
	ObjectVisibility visibility;
	maxon::String properties;                       ///< the item's `properties` as JSON text ("{...}"), or empty: what its materials read of the object
	maxon::BaseArray<cinema::Matrix> tail;          ///< local matrices below the owner, outermost first
	maxon::Bool proxy = false;                      ///< the item is a `proxy`, not an `object`: the mesh, the materials and the keys do not count
	ProxySource source;                             ///< a proxy's file and what is taken from it, as the whole export read them
	maxon::Bool splats = false;                     ///< the item is a `splats`: the same holds
	SplatSource splatSource;                        ///< a splat object's file and look, as the whole export read them (its material's id included)
};

/// An item Write() made for what an object of the document shows (a mesh and its points, an `object`,
/// an `instancer`), with ExportSettings::noteFollowed: what goes when that object shows it no longer.
struct OwnedItem
{
	const cinema::BaseObject* owner = nullptr;
	maxon::String id;
};

/// An object of the document (@p referrer) that shows another one (@p root) and everything below it at
/// a place of its own: an Instance object in any mode, a Cycles Object tag that instances objects.
struct ObjectReference
{
	const cinema::BaseObject* referrer = nullptr;
	const cinema::BaseObject* root = nullptr;
};

/// A light Write() went through that is an object of the document itself (not made by a generator
/// or an instance), with what it needs to be written again on its own (SceneExporter::WriteLightAlone).
struct WrittenLight
{
	cinema::BaseObject* object = nullptr;
	maxon::String id;              ///< its `light` item
	maxon::Bool linked = false;    ///< it has an include or exclude list, as `linking`
	LightLinking linking;          ///< in the item ids of that export
};

//----------------------------------------------------------------------------------------
/// Where everything is at one moment, for motion blur. Taken from an exporter that has
/// collected the document at that moment (SceneExporter::GetMotionSample) and given to the
/// exporter of the frame itself (SceneExporter::SetMotion).
//----------------------------------------------------------------------------------------
struct MotionSample
{
	maxon::HashMap<maxon::UInt64, cinema::Matrix> matrices;                     ///< global matrix of every mesh, by the key of its leaf
	maxon::HashMap<maxon::UInt64, maxon::BaseArray<cinema::Vector32>> points;   ///< the points of every polygon object, in its own axes, by the key of the first leaf that shows it
	maxon::HashMap<maxon::UInt64, maxon::UInt64> pointsKeys;                    ///< for every leaf, the key its polygon object's points are under
	maxon::Bool hasCamera = false;
	cinema::Matrix camera;

	/// The points of the polygon object the leaf @p key shows (render instances of one object share them), or nullptr.
	const maxon::BaseArray<cinema::Vector32>* FindPoints(maxon::UInt64 key) const
	{
		const auto* const shared = pointsKeys.Find(key);
		const auto* const found = shared ? points.Find(shared->GetValue()) : nullptr;
		return found ? &found->GetValue() : nullptr;
	}
};

//----------------------------------------------------------------------------------------
/// One export of one document at its current time.
///
/// The document must be evaluated (its caches built) before Collect() is called: a render
/// document is, and for any other document call ExecutePasses() first. Nothing in the
/// document is modified.
///
/// The walk follows the SDK's recipe (doc comment of BaseObject::GetCache): an object's
/// deform cache or cache stands in for it, objects consumed by a generator are skipped, and
/// polygon objects at the leaves are what renders. Render visibility is inherited from
/// parents, and a layer with rendering off hides its objects and what they generate.
///
/// How a leaf is written:
/// - Normally as a `mesh` (with its `points`) and an `object` showing it.
/// - Texture tags restricted to polygon selections give the mesh several material slots.
/// - A multi-instance becomes one `instancer` per mesh of the object it refers to.
/// - A Cycles Scatter object becomes one `instancer` per mesh of each child it scatters, with a matrix and
///   a MoGraph colour per copy (objects/scatter_object.h); it is the whole export's in the IPR.
/// - The volume grids one object produces (Volume Loader, Volume Builder, Pyro Output) become
///   one `volume` (volume_export.h).
/// - A Hair object becomes `curves`, a particle group a `pointcloud` (curves_export.h).
/// - The world is the highest of the Sky objects, Redshift dome lights and Cycles Environment objects
///   that render, in the order of the Object Manager; each other one is named in the console.
/// - A Cycles Fog object becomes a box `mesh` of its size with a material of its own that has only
///   a volume, and an `object` at its place, which moves alone in the IPR like a mesh's (fog_export.h);
///   with a noise, its sampled grid as a `volume`, written by a whole export only.
/// - A Cycles Proxy object becomes a `proxy` item: its Blender file's path and date, what to take from
///   it, and its place (proxy_export.h); it moves alone in the IPR like a mesh's object. Inside a
///   multi-instance or below a Cycles Scatter it is one `proxy` item with a matrix per copy.
/// - A Cycles Splat object, and OctaneRender's Gaussian Splat object, becomes a `splats` item: its file's path, the matrix
///   that places the file, and its look (splat_export.h, octane_splat.h); it moves alone in the IPR like a mesh's object.
///   With a numbered file sequence the path is that of the file of the document's frame.
///   Blender 5.3 and newer render it: for an older Blender nothing is written and the console says so.
/// - OctaneRender's Scatter becomes one `instancer` per mesh of each child, the copies read from its MoGraph data
///   (octane_scatter.h); its volume object a box `mesh` and `object` in its Volume Medium, or a sampled grid or its .vdb
///   file as a `volume` (octane_volume.h). Both are the whole export's in the IPR.
/// - A Compositing tag's "seen by" and "cast shadows" switches travel with the objects below
///   it; a light's include or exclude list becomes light linking.
/// - What a generator produces is compared: copies of one mesh with the same materials are
///   sent as one `instancer` when there are at least BATCH_MINIMUM of them. The clones of a
///   Cloner always are, because an instancer is what carries MoGraph's colour per clone.
//----------------------------------------------------------------------------------------
class SceneExporter
{
	MAXON_DISALLOW_COPY_AND_ASSIGN(SceneExporter);

public:
	/// @p settings is copied. The exporter keeps pointers into @p doc (its objects, tags and materials, an Instance
	/// object's arrays): the document must outlive it and must not be changed or evaluated again while it is used.
	SceneExporter(cinema::BaseDocument* doc, const ExportSettings& settings);
	~SceneExporter();

	/// Walks the document and remembers what renders. Call once (or CollectOwners() instead), before anything below.
	maxon::Result<void> Collect();

	//----------------------------------------------------------------------------------------
	/// Instead of Collect(): remembers only what the objects of the document in @p owners show
	/// themselves (not what the objects below them show, unless those are listed too), each with what it
	/// inherits from the objects above it, exactly as Collect() finds it. Write() then writes only their
	/// meshes, `object` and `instancer` items, the same, byte for byte, as a whole export gives for them
	/// as long as the conditions below hold, and no material, light, camera or world: the IPR's update of
	/// single objects whose generated or deformed meshes changed. ExportSettings::materials
	/// must name the ids of the last whole export.
	///
	/// What the caller has to make sure of, because items depend on more than their own object:
	/// - Objects that can show one polygon object are listed together (an object and every Instance
	///   object or Cycles Object tag that shows it or an object above it: GetReferences()): the first of
	///   them in the document names the mesh. They are given in the document's order.
	/// - None of them was noted by GetFixedOwners() in the last whole export.
	/// Cycles Fog boxes, Cycles Proxies and Gaussian splat objects are written too (their items are their own).
	/// After Write(), IsRefused() says that something turned up that only a whole export writes right (a
	/// light, a volume, hair or particles of a generator, the sky, a material the last whole export did
	/// not write): what was written is then to be thrown away.
	//----------------------------------------------------------------------------------------
	maxon::Result<void> CollectOwners(const maxon::BaseArray<const cinema::BaseObject*>& owners);
	maxon::Bool IsRefused() const { return _refused; }

	/// Fills @p sample with where the collected things are now.
	maxon::Result<void> GetMotionSample(MotionSample& sample) const;

	/// Motion blur: where things are when the shutter opens and when it closes. Objects and the
	/// camera then carry those two matrices, and a mesh whose points move carries the way each
	/// point goes. Call before Write(); the samples must outlive it. Not done for instancers
	/// (the copies of a multi-instance or Cloner) and lights.
	void SetMotion(const MotionSample* open, const MotionSample* close) { _motionOpen = open; _motionClose = close; }

	/// Writes everything collected: meshes, objects, lights, materials, camera and world.
	maxon::Result<void> Write(SceneWriter& writer);
	const ExportStats& GetStats() const { return _stats; }

	/// After Write(): the lights of the document it went through, also those that emitted nothing
	/// and were left out. Hands them over; a second call returns nothing.
	maxon::BaseArray<WrittenLight> TakeWrittenLights() { return std::move(_writtenLights); }

	//----------------------------------------------------------------------------------------
	/// After Write() with ExportSettings::noteFollowed: what the IPR needs to send a change of place by
	/// itself, and to know when it must not.
	/// - TakeWrittenObjects(): the `object` items that follow their owner's place and nothing else. Hands
	///   them over.
	/// - GetUnfollowedOwners(): objects of the document that own something whose place cannot be written
	///   alone: an instancer (a Cloner's clones, a multi-instance, copies batched into one), a volume, hair,
	///   particles, a light made by a generator, the sky or a dome light (the world), and everything shown
	///   through a render instance or a Cycles Object tag's instances. When one of them, or an object above
	///   it, moves, the scene is exported whole.
	/// - GetReferences(): the objects that an Instance object (in any mode) or a Cycles Object tag shows,
	///   each with the object that shows it. What lies below such an object shows at the instance's place
	///   as well (measured: an Instance object's copy follows without any counter of the Instance object
	///   changing), so when it changes, what shows it is written again with it.
	/// - GetDeformedOwners(): objects of the document with a deformed mesh among what they show. Their
	///   own cache counter does not say when that mesh is deformed anew (measured in Cinema 4D 2024: only
	///   the counter of the object inside that carries the deformed copy moves), so the IPR looks into
	///   their caches.
	/// - GetFixedOwners(): objects of the document whose items only a whole export writes right (they are
	///   among the unfollowed ones): those that show a volume, hair, particles, a light made by a
	///   generator, the sky or a dome light, and those whose mesh is shared with another object's because
	///   the two have the same content (the copies of generators that make many).
	/// - TakeOwnedItems(): the mesh, points, `object` and `instancer` items by the object of the document
	///   they were written for. Hands them over.
	/// - TakeMaterialIds(): the id each material got (MaterialIdTable). Hands them over.
	//----------------------------------------------------------------------------------------
	maxon::BaseArray<WrittenObject> TakeWrittenObjects() { return std::move(_writtenObjects); }
	const maxon::BaseArray<const cinema::BaseObject*>& GetUnfollowedOwners() const { return _unfollowedOwners; }
	const maxon::BaseArray<const cinema::BaseObject*>& GetDeformedOwners() const { return _deformedOwners; }
	const maxon::BaseArray<const cinema::BaseObject*>& GetFixedOwners() const { return _fixedOwners; }
	const maxon::BaseArray<ObjectReference>& GetReferences() const { return _references; }
	const maxon::BaseArray<OwnedItem>& GetOwnedItems() const { return _ownedItems; }
	maxon::BaseArray<OwnedItem> TakeOwnedItems() { return std::move(_ownedItems); }
	MaterialIdTable TakeMaterialIds() { return std::move(_materialIds); }
	/// After a whole Write(): a light was written with an include or exclude list (of lighting or of
	/// shadows), or trace sets were (0.5.0): both name items.
	maxon::Bool HasLightLinking() const { return _lightLinking; }

	//----------------------------------------------------------------------------------------
	/// After a whole Write(): the objects of the document that nodes of its materials name (the Texture
	/// Coordinate node's "Object", MaterialExporter::UseObject), each once, with the id of the `empty` item
	/// Write() wrote at its place. Empty when no node names one (and then nothing was written for them).
	//----------------------------------------------------------------------------------------
	const maxon::BaseArray<NamedObject>& GetNamedObjects() const { return _namedObjects; }
	//----------------------------------------------------------------------------------------
	/// Writes the `empty` item @p id at the place of @p op, an object of the document, as Write() does: the
	/// IPR's update of an object a node names. Its matrix is formed as the walk forms it (WalkMatrix), so
	/// that the item equals a whole export's to the last bit.
	//----------------------------------------------------------------------------------------
	static void WriteEmptyAlone(SceneWriter& writer, const Coords& coords, const maxon::String& id, const cinema::BaseObject* op);

	/// The world of a whole Write(), as far as a step can write it again by itself (WriteWorldAlone).
	struct WrittenWorld
	{
		/// Every role is filled by a Cycles Environment that is an object of the document, or by nothing (and
		/// the camera's or the light's by one): the world can be written alone. Any other environment, a Sky or
		/// a dome light is then noted as fixed (GetFixedOwners), so that a change of it is a whole export.
		maxon::Bool alone = false;
		const cinema::BaseObject* objects[3] = { nullptr, nullptr, nullptr };   ///< what the camera sees, what lights the scene, the fog; nullptr: none
		EnvironmentRoles roles[3];      ///< the roles each of them asked for
		maxon::String images;           ///< the `image` items the world read, joined
		maxon::UInt64 listKeys[3] = { 0, 0, 0 };   ///< their Light Linking lists (EnvironmentListKey)
		maxon::Bool backgroundOnly = false;        ///< ExportWorldItem's
	};
	const WrittenWorld& GetWrittenWorld() const { return _writtenWorld; }

	/// After a whole Write(): the environments linked to objects that a step can write by itself (WriteEnvironmentAlone). Any
	/// other linked one is noted as fixed (GetFixedOwners). Hands them over.
	maxon::BaseArray<WrittenEnvironment> TakeWrittenEnvironments() { return std::move(_writtenEnvironments); }
	//----------------------------------------------------------------------------------------
	/// Writes one of them again, @p environment being its object found again (nullptr: gone), at its place formed as the walk
	/// forms it: the IPR's update of its values and its turn.
	/// @return  False when only a whole export can write it right: gone, switched off, another list, a role changed, another image.
	//----------------------------------------------------------------------------------------
	static maxon::Result<maxon::Bool> WriteEnvironmentAlone(SceneWriter& writer, cinema::BaseDocument* doc, const ExportSettings& settings,
		const cinema::BaseObject* environment, const WrittenEnvironment& written);

	//----------------------------------------------------------------------------------------
	/// Writes the world of the last whole Write() again by itself from @p environments, the objects of
	/// @p written found again (nullptr: gone), each at its place formed as the walk forms it: the IPR's
	/// update of an environment whose values or place change, and of the sun of a light linked to one.
	/// @return  False when only a whole export can write it right: an environment gone, switched off or
	///          asking for other roles than then, or the world reading other images than then (the old one
	///          is to be removed).
	//----------------------------------------------------------------------------------------
	static maxon::Result<maxon::Bool> WriteWorldAlone(SceneWriter& writer, cinema::BaseDocument* doc, const ExportSettings& settings,
		const cinema::BaseObject* const environments[3], const WrittenWorld& written);

	//----------------------------------------------------------------------------------------
	/// The global matrix of an object of the document as the walk forms it (Collect, CollectOwners): the
	/// top object's local matrix times each child's, from the top down, in that order. Not GetMg(), which
	/// may round differently in the last bit: an item written alone (WriteObjectAlone, WriteLightAlone)
	/// has to equal a whole export's to the last bit, so everything that places one uses this function,
	/// or continues its product one object further down (`WalkMatrix(parent) * child->GetMl()`).
	//----------------------------------------------------------------------------------------
	static cinema::Matrix WalkMatrix(const cinema::BaseObject* op);

	//----------------------------------------------------------------------------------------
	/// Writes one `object` item of the last Write() again for a new place of its owner, without walking
	/// the document: the IPR's update of an object that is being moved. The item is the
	/// same, byte for byte, as Write() gives once the owner stands at @p ownerMg, as long as nothing but
	/// places changed, so that the full export afterwards finds it unchanged.
	/// @param[in] ownerMg  The owner's global matrix, formed as the walk forms it (WalkMatrix).
	//----------------------------------------------------------------------------------------
	static void WriteObjectAlone(SceneWriter& writer, const Coords& coords, const WrittenObject& object, const cinema::Matrix& ownerMg);

	//----------------------------------------------------------------------------------------
	/// Writes one light of @p doc as Write() would, without walking the document: the IPR's light-only
	/// update, for a change of a light's values while Cinema 4D is in a modal loop. The item
	/// is the same, byte for byte, as Write() gives with the same @p settings and the light's
	/// @p linking (its global matrix is formed from the local ones as the walk forms it), so that the
	/// full export afterwards finds it unchanged.
	/// @param[in] light    A light that Write() found as an object of the document (WrittenLight).
	/// @return             False when the light emits nothing and was not written.
	//----------------------------------------------------------------------------------------
	static maxon::Result<maxon::Bool> WriteLightAlone(SceneWriter& writer, cinema::BaseDocument* doc, const ExportSettings& settings,
		const cinema::BaseObject* light, const maxon::String& id, const LightLinking* linking);

	/// One text line per collected item, for tests and debugging:
	///   mesh "Null/Cube" points=8 polygons=6 pos=(0, 100, 0) size=(200, 200, 200) material="Red"
	///   light "Key" type=0 pos=(200, 300, -200)
	///   sky "Sky" material="Panorama"
	///   camera "Camera" pos=(0, 0, -600)
	/// Positions are global, sizes are the bounding box of the mesh in its own axes, both in
	/// document units rounded to whole numbers. A path names the object and its ancestors;
	/// what a generator produces appears below the generator ("Cube/Cube").
	maxon::Result<maxon::String> GetListing() const;

	//----------------------------------------------------------------------------------------
	/// After Collect(): where a ray first meets a mesh that renders and that the camera sees (its
	/// Compositing or Cycles Object tag lets the camera see it), every copy of a multi-instance
	/// included; hair, volumes and particles are not looked at. For the IPR's navigation:
	/// the point under the mouse. Both sides of a polygon count.
	/// @param[in] origin     Where the ray starts, in document coordinates.
	/// @param[in] direction  Its direction, normalised.
	/// @param[in] length     How far it reaches.
	/// @param[in] accept     Whether the meshes of an object of the document (or made by it) count;
	///                       an empty delegate: all.
	/// @param[out] distance  From @p origin to the hit, when there is one.
	/// @return               False when the ray meets nothing within @p length.
	//----------------------------------------------------------------------------------------
	maxon::Bool FindNearestHit(const cinema::Vector& origin, const cinema::Vector& direction, maxon::Float64 length,
		const maxon::Delegate<maxon::Bool(const cinema::BaseObject*)>& accept, maxon::Float64& distance) const;

	//----------------------------------------------------------------------------------------
	/// After Collect(): Octane's auto focus for @p camera (CameraValues::autoFocus, 0.4.0): the focus distance becomes the
	/// distance along the view axis to the first mesh the camera sees through the picture's middle (FindNearestHit), as Octane
	/// focuses (measured: on a plane 300 cm ahead whatever the tag's focal depth). Where none is hit, or auto focus is off, the
	/// camera is left as it is (Octane then focuses at the tag's focal depth, measured).
	/// @return  True when a surface was found and @p camera's focus distance set.
	//----------------------------------------------------------------------------------------
	maxon::Bool FocusAutomatically(CameraValues& camera) const;

	/// For tests and measurements of the IPR's reuse of unchanged meshes: a JSON object whose "leaves" is an
	/// array with one object per mesh leaf: "path", "generated", "deformed", "key", "object" (address),
	/// "identity" (HashMeshIdentity), "content", "data_hash" and "data_hash_after" (HashMeshContent of either
	/// kind, the last after the data were read), and of the object of the document it belongs to "owner"
	/// (address) and "owner_dirty" (data, matrix, cache and children dirty counts).
	maxon::Result<maxon::String> GetSourceListing() const;

private:
	enum class LEAF
	{
		MESH,
		LIGHT,
		VOLUME,
		HAIR,
		PARTICLES,
		FOG,              ///< a Cycles Fog object: a box mesh of its own, its volume material, an `object` (fog_export.h)
		PROXY,            ///< a Cycles Proxy object: a `proxy` item naming its Blender file (proxy_export.h)
		OCTANE_VOLUME,    ///< OctaneRender's volume object: a box in its medium, or a `volume` (octane_volume.h)
		SPLATS,           ///< a Cycles Splat object or OctaneRender's Gaussian Splat object: a `splats` item naming its file (splat_export.h)
		TRAIL,            ///< an X-Particles trail: `object` is the trail, its cache's line a `curves` item (xparticles_export.h)
		XPARTICLES        ///< an X-Particles emitter that renders its particles: `object` is the emitter, its particles a `pointcloud` item (0.4.0)
	} MAXON_ENUM_LIST_CLASS(LEAF);

	using Visibility = ObjectVisibility;

	/// A local matrix the walk multiplied on below an object of the document, and the one before it
	/// (WrittenObject::tail): kept only with ExportSettings::noteFollowed.
	struct TailNode
	{
		maxon::Int parent = NOTOK;         ///< index into _tails, or NOTOK for the first below the owner
		cinema::Matrix ml;
	};

	/// One texture tag as far as the exporter reads it.
	struct TextureEntry
	{
		cinema::BaseMaterial* material = nullptr;
		maxon::String restriction;           ///< name of a polygon selection, or empty
		const cinema::BaseTag* tag = nullptr;
	};

	/// The texture tags that apply to an object, in the order Cinema 4D applies them: those of
	/// its ancestors first, its own last. A later entry covers an earlier one.
	using TextureStack = maxon::BaseArray<TextureEntry>;

	/// The copies of a multi-instance: arrays owned by the instance object.
	struct InstanceSet
	{
		const maxon::BaseArray<cinema::Matrix>* matrices = nullptr;       ///< global
		const maxon::BaseArray<maxon::Color64>* colors = nullptr;
		/// The particle group or MoGraph generator the copies stand on, and which of its particles or
		/// clones each copy is (WalkTagInstances): what a material reads per copy (element_data.h).
		/// nullptr: nothing is known per copy (a multi-instance, a Cycles Scatter).
		const cinema::BaseObject* source = nullptr;
		const maxon::BaseArray<maxon::Int32>* indices = nullptr;
	};

	/// MoGraph's colour per clone, and where each clone sits relative to its generator.
	struct CloneColors
	{
		maxon::BaseArray<cinema::Vector> colors;
		maxon::BaseArray<cinema::Vector> offsets;
		maxon::BaseArray<maxon::Int32> indices;          ///< the clone's index in the generator's MoData
		const cinema::BaseObject* generator = nullptr;
	};

	/// One thing the walk found that renders, with what it inherited from the objects above it (Collect); Write() turns
	/// the leaves into scene items.
	struct Leaf
	{
		LEAF kind = LEAF::MESH;
		cinema::BaseObject* object = nullptr;
		cinema::Matrix mg;                   ///< global; inside a multi-instance: relative to each copy
		maxon::Int stack = NOTOK;            ///< index into _stacks, or NOTOK without texture tags
		maxon::String path;
		maxon::UInt64 key = 0;               ///< identifies the leaf from one export to the next
		maxon::UInt64 owner = 0;             ///< key of the object of the document it belongs to or was generated by
		maxon::Bool generated = false;       ///< part of a generator's cache
		maxon::Bool deformed = false;        ///< a deform cache, or inside one
		maxon::Bool hasColor = false;        ///< carries a MoGraph colour
		cinema::Vector color;
		maxon::Int instanceSet = NOTOK;      ///< index into _instanceSets
		const cinema::BaseObject* ownerObject = nullptr;   ///< the object behind `owner`
		maxon::Int tail = NOTOK;             ///< index into _tails: the matrices between the owner's and `mg`
		maxon::Bool followable = true;       ///< `mg` follows from the owner's place and the tail alone (not shown through an instance)
		const cinema::BaseObject* volumeSet = nullptr;     ///< volumes: the Volume Set (a loaded file) around it
		const cinema::BaseTag* linkTag = nullptr;          ///< the Cycles Object tag whose light list counts for it
		const cinema::BaseTag* shadowLinkTag = nullptr;    ///< the Cycles Object tag whose shadow list counts for it (none: its shadows follow linkTag)
		const cinema::BaseTag* lineTag = nullptr;          ///< the Cycles Object tag whose Line Art draws its lines (0.3.0)
		maxon::UInt64 lineKey = 0;                         ///< which `lines` item that is (Walk)
		/// The Octane Object tag that counts for it (its own or the nearest above; 0.5.0): its general visibility, instance ID and
		/// light pass mask (scene/octane_object.h); nullptr without one.
		const cinema::BaseTag* octaneTag = nullptr;
		TraceTags trace;                     ///< the tags whose trace sets count for it (0.5.0; scene/trace_sets.h)
		/// The Cycles 4D light object whose screen this mesh is (0.4.0: IsCycles4DLightScreen): it emits that light's radiance
		/// whatever it wears (Resolve); nullptr for any other mesh.
		const cinema::BaseObject* cycles4dLight = nullptr;
		Visibility visibility;
		/// The keys Redshift's random nodes (Jitter, Random Color Switch) vary by, as the object
		/// properties OBJECT_NAME_KEY and OBJECT_ID_KEY (material_export.h): a number in 0..1 from
		/// the names on the way to the leaf (ObjectKeyPath), and the Object ID of the nearest Redshift
		/// Object tag that overrides it (0 without one).
		maxon::Float64 nameKey = 0.0;
		maxon::Int32 objectId = 0;
		/// What the nearest Redshift Object tag with its geometry override says of a displacement (0.4.0; the object
		/// properties OBJECT_RS_DISPLACEMENT and OBJECT_RS_DISPLACEMENT_MAX, material_export.h): the factor on the distance
		/// (the tag's scale; 0 for its mode Off; 1 without such a tag) and the most the surface moves, in document units
		/// (negative: no limit).
		maxon::Float64 rsDisplacement = 1.0;
		maxon::Float64 rsDisplacementMax = -1.0;
		ElementRef element;                  ///< the MoGraph clone the leaf is (a Cloner's), for what a material reads per clone
	};

	/// An object that is being shown somewhere else than at its own place (by a render instance or a Cycles Object tag), and the
	/// one it is shown in the course of: what tells objects that show each other (IsEndless).
	struct ReferenceLink
	{
		const cinema::BaseObject* object = nullptr;
		const ReferenceLink* outer = nullptr;
	};

	/// What an object hands down to its children and to the objects it generates.
	struct Inherited
	{
		maxon::Bool visible = true;          ///< render visibility dot, resolved through the parents
		maxon::Bool layerVisible = true;     ///< false inside the cache of an object on a hidden layer
		maxon::Bool inOnly = false;          ///< at or below one of ExportSettings::only (or what such an object shows)
		maxon::Int stack = NOTOK;
		maxon::Int instanceDepth = 0;        ///< how many instances of instances deep the walk is (INSTANCE_DEPTH_MAXIMUM)
		const ReferenceLink* references = nullptr;   ///< the objects being shown elsewhere right now, the innermost first
		maxon::UInt64 owner = 0;
		maxon::Bool hasColor = false;
		cinema::Vector color;
		ElementRef element;                  ///< Leaf::element of what is being walked
		maxon::Int instanceSet = NOTOK;
		const CloneColors* clones = nullptr; ///< set for the root of a Cloner's cache only
		const cinema::BaseObject* ownerObject = nullptr;
		maxon::Int tail = NOTOK;             ///< Leaf::tail of what is being walked
		maxon::Bool followable = true;       ///< Leaf::followable
		const cinema::BaseObject* volumeSet = nullptr;
		const cinema::BaseTag* linkTag = nullptr;
		const cinema::BaseTag* shadowLinkTag = nullptr;
		const cinema::BaseTag* lineTag = nullptr;
		maxon::UInt64 lineKey = 0;
		const cinema::BaseTag* octaneTag = nullptr;   ///< Leaf::octaneTag
		TraceTags trace;                     ///< Leaf::trace
		maxon::Bool forceVisible = false;   ///< the next object is shown whatever its render dot says (instanced by a Cycles Object tag)
		maxon::Bool deformed = false;        ///< inside a deform cache
		/// Inside the cache of a Cycles 4D light object that is switched on (0.4.0), with "Lights and World" on: that object.
		const cinema::BaseObject* cycles4dLight = nullptr;
		/// The next object is the cache of a Sphere that is not itself the input of a generator. A
		/// render document that Cinema 4D prepared for its own renderer (before 2026.2, sdk_compat.h,
		/// RENDERER_INFO) marks that cache as consumed when "Render Perfect" is on, as its renderer
		/// draws a perfect sphere instead; here the mark is ignored and the polygons render.
		maxon::Bool sphereCache = false;
		Visibility visibility;
		/// The names from the top down to the object being walked, joined by "/", which Redshift's
		/// random nodes vary by in their "Name ID" mode (measured: equal paths, equal values; see
		/// Walk). Equal to the walk's path except below a render instance, which takes the path of
		/// the object it shows. Walk sets it for the object it is at; children start from it.
		maxon::String keyPath;
		maxon::Int32 objectId = 0;           ///< Redshift Object tag's Object ID, when one above overrides it
		maxon::Float64 rsDisplacement = 1.0;       ///< Leaf::rsDisplacement of what is being walked
		maxon::Float64 rsDisplacementMax = -1.0;   ///< Leaf::rsDisplacementMax
	};

	/// What a Blender file saved from the scene calls the `instancer` of the copies @p leaf is one of
	/// (SceneWriter::NameItem): the object of the document they belong to (a Cloner, an Instance object), else
	/// the object the copies show.
	static maxon::String InstancerName(const Leaf& leaf);

	/// What a mesh leaf needs in Blender: the mesh item and one material per slot.
	struct Resolved
	{
		maxon::String meshId;                ///< empty: nothing to show
		maxon::BaseArray<maxon::String> materialIds;
		maxon::Bool objectKeys = false;      ///< one of the materials reads the object keys (Leaf::nameKey)
		/// The attributes its materials read (MaterialExporter::GetReads), each once: what the item that
		/// shows the mesh is sent with, where the leaf has such data.
		maxon::BaseArray<maxon::String> reads;
		maxon::BaseArray<maxon::String> announce;    ///< those of them whose absence on the object is named (MaterialExporter::IsAnnounced)
	};

	/// What a material reads of each copy of an instancer (WriteInstancer).
	struct CopyData
	{
		const maxon::BaseArray<maxon::String>* reads = nullptr;       ///< the attributes read, or nullptr
		const maxon::BaseArray<ElementRef>* elements = nullptr;      ///< the particle or clone each copy is, or nullptr
		maxon::String properties;                                    ///< the item's `properties` as JSON text, or empty
		const maxon::BaseArray<maxon::String>* announce = nullptr;   ///< Resolved::announce
		const cinema::BaseObject* object = nullptr;                  ///< what the copies show, for a note
		maxon::String name;                                          ///< the item's `name` (ExportSettings::itemNames), or empty
	};

	/// One mesh of an instancer whose copies each show several meshes (WriteInstancer).
	struct InstancerPart
	{
		const Resolved* resolved = nullptr;  ///< its mesh and materials
		cinema::Matrix ml;                   ///< where it sits in a copy
	};

	/// @param[in] key      Identity of @p op that survives from one export to the next.
	/// @param[in] inCache  @p op is generated, not an object of the document.
	maxon::Result<void> Walk(cinema::BaseObject* op, const cinema::Matrix& mg, Inherited inherited, const maxon::String& parentPath,
		maxon::Bool instanceRoot, maxon::UInt64 key, maxon::Bool inCache);
	/// What the Cycles Object tags of @p op (walked under @p key; @p inCache: inside a generator's cache) hand down: the
	/// visibility, the light and shadow lists, Line Art.
	void InheritObjectTags(const cinema::BaseObject* op, maxon::UInt64 key, maxon::Bool inCache, Inherited& inherited) const;
	/// What a Compositing tag on @p op hands to it and everything below it: visibility and the pass index (Walk). With @p note
	/// (@p op is not hidden) its settings that have no counterpart are noted.
	maxon::Result<void> InheritCompositingTag(const cinema::BaseObject* op, maxon::Bool note, Inherited& inherited);
	/// Whether what @p op is to show, @p root, may not be walked at its place: it holds @p op itself, or is being shown already
	/// around it (objects that show each other: the walk would not end, and with two of them would double at every level), or the
	/// walk is INSTANCE_DEPTH_MAXIMUM instances deep. Noted then.
	maxon::Result<maxon::Bool> IsEndless(const cinema::BaseObject* op, const cinema::BaseObject* root, const Inherited& inherited);
	/// Notes that the ray visibility @p op inherited (@p visibility) is not translated, when it is not the default: for hair,
	/// particles, trails and volumes, whose items have none (protocol/protocol.md). @p kind: what the console calls it ("Hair").
	maxon::Result<void> NoteVisibility(const maxon::String& kind, const cinema::BaseObject* op, const Visibility& visibility);
	/// Instances the objects listed in a Cycles Object tag on the particles of a particle group
	/// or the matrices of a Matrix object. Returns false when @p op has no such tag.
	maxon::Result<maxon::Bool> WalkTagInstances(cinema::BaseObject* op, const cinema::Matrix& mg, const Inherited& inherited, const maxon::String& path, maxon::UInt64 key);
	/// Instances the sources of a Cycles Scatter object (@p op, its green check on) on its copies, as
	/// WalkTagInstances does for a tag: each source walked once, with one instance set of the copies that show it
	/// (matrices and MoGraph colours). Its children are not walked as objects of their own.
	maxon::Result<void> WalkScatter(cinema::BaseObject* op, const cinema::Matrix& mg, const Inherited& inherited, const maxon::String& path, maxon::UInt64 key,
		maxon::Bool inCache);
	/// Instances the children of OctaneRender's Scatter (@p op, an object that renders) on its copies, read from its MoGraph data
	/// (ReadOctaneScatterCopies, octane_scatter.h; defined in octane_scatter.cpp), as WalkScatter does a Cycles Scatter's: each child
	/// walked once, its own matrix left out, with one instance set of the copies that show it (global matrices, MoGraph colours, the
	/// copies' indices for what a material reads). Its children are not walked as objects of their own, nor its cache. Noted fixed.
	maxon::Result<void> WalkOctaneScatter(cinema::BaseObject* op, const Inherited& inherited, const maxon::String& path, maxon::UInt64 key);
	/// A render instance or multi-instance @p op that renders (@p renders, @p layerVisible as Walk found them): what it refers to is
	/// walked at its place, or once with an instance set of its copies (a multi-instance).
	maxon::Result<void> WalkRenderInstance(cinema::BaseObject* op, const cinema::Matrix& mg, const Inherited& inherited, const maxon::String& path,
		maxon::UInt64 key, maxon::Bool layerVisible, maxon::Bool renders);
	/// The leaf of OctaneRender's volume object (@p op, an object that renders and is switched on), written by ExportOctaneVolume
	/// (octane_volume.h; defined in octane_volume.cpp); a material tag on it is named as unused.
	maxon::Result<void> AddOctaneVolumeLeaf(cinema::BaseObject* op, const cinema::Matrix& mg, const Inherited& inherited, const maxon::String& path,
		maxon::UInt64 key, maxon::Bool inCache);
	/// The leaf of a Gaussian splat object (@p op: a Cycles Splat, or OctaneRender's Gaussian Splat; an object that renders and is
	/// switched on), written by WriteSplats. Inside a multi-instance it is named as not exported instead (the item has one place).
	maxon::Result<void> AddSplatLeaf(cinema::BaseObject* op, const cinema::Matrix& mg, const Inherited& inherited, const maxon::String& path,
		maxon::UInt64 key, maxon::Bool inCache);
	/// The leaf of a volume object (`Ovolume`, its grids) or of Redshift's Volume object (its file), with its owner and material.
	maxon::Result<void> AddVolumeLeaf(cinema::BaseObject* op, const cinema::Matrix& mg, const Inherited& inherited, const maxon::String& path, maxon::UInt64 key);
	/// The leaf of an X-Particles emitter whose particles render (LEAF::XPARTICLES, 0.4.0; GetEmitterSpheres), written
	/// by WriteXParticles; inside a multi-instance it is named as not exported instead.
	maxon::Result<void> AddXParticlesLeaf(cinema::BaseObject* op, const cinema::Matrix& mg, const Inherited& inherited, const maxon::String& path,
		maxon::UInt64 key, maxon::Bool inCache);
	/// The leaf of a polygon object that renders (LEAF::MESH). With ExportSettings::noteFollowed the owner of a deformed
	/// one is noted (GetDeformedOwners).
	maxon::Result<void> AddMeshLeaf(cinema::BaseObject* object, const cinema::Matrix& mg, const Inherited& inherited, const maxon::String& path,
		maxon::UInt64 key, maxon::Bool generated);
	/// The stack for @p op: @p parent extended by the object's own texture tags.
	maxon::Result<maxon::Int> ExtendStack(maxon::Int parent, cinema::BaseObject* op);
	/// The material that covers a whole object with this stack, or nullptr.
	cinema::BaseMaterial* GetStackMaterial(maxon::Int stack) const;
	/// Notes (as warnings) what @p op, an object that is seen (its render dot and layer; a generator carries the "used by
	/// a generator" mark itself, so what it makes is what @p renders), holds that Cinema 4D's or Redshift's renderers would
	/// render and the export does not translate (0.3.0): a Redshift light's material (a light graph) and a dome
	/// light's list, the tessellation of a Redshift Object tag, a Redshift Volume object without a file, the fog of Cinema 4D's
	/// Environment object (in Eevee), a material on a volume that renders (@p inherited: its texture tags); and what of
	/// X-Particles is not translated (0.4.0: _xparticles, named once per kind at the end of Collect()).
	maxon::Result<void> NoteUntranslated(const cinema::BaseObject* op, const Inherited& inherited, maxon::Bool renders);
	/// A Sky object (camera and light), a Background object (camera only), an Environment object with fog (the fog
	/// only, since 0.3.0), or a Redshift dome light or Sun & Sky (kind DOME: the roles of GetDomeRoles, since 0.3.0) as a
	/// candidate for the world (Write()), noted fixed.
	maxon::Result<void> AddWorldSource(WORLDPART kind, cinema::BaseObject* op, const cinema::Matrix& mg, const Inherited& inherited);
	/// The same for a Cycles Environment, walked under @p key; whether it is noted fixed is decided in WriteWorld(), when the ones used
	/// are known. @p own: it is an object of the document itself.
	maxon::Result<void> AddEnvironmentSource(cinema::BaseObject* op, const cinema::Matrix& mg, const Inherited& inherited, maxon::UInt64 key, maxon::Bool own);
	/// The display colour an object without a material renders in, for the mesh @p op of a leaf whose object in the
	/// document is @p owner; false when it renders in the default grey (MaterialExporter::GetDisplayColorMaterialId).
	maxon::Bool GetDisplayColor(const cinema::BaseObject* op, const cinema::BaseObject* owner, cinema::Vector& color) const;

	class WriteState;
	/// Writes the leaf of an X-Particles trail (LEAF::TRAIL, 0.4.0): its material and its `curves` item (ExportTrail).
	/// @return  The item's id, or an empty string when nothing was written.
	maxon::Result<maxon::String> WriteTrail(SceneWriter& writer, WriteState& state, const Leaf& leaf);
	/// Writes the leaf of an X-Particles emitter (LEAF::XPARTICLES, 0.4.0): its particles read through Python (ReadXParticles,
	/// xparticles_reader.h) with what its material reads, as a `pointcloud` item (ExportParticleTable) sized by the tag that
	/// decides (GetEmitterParticleScale); where they cannot be read, a line in the console. The table stays in _tables for _elements.
	/// @return  The item's id, or an empty string when nothing was written.
	maxon::Result<maxon::String> WriteXParticles(SceneWriter& writer, WriteState& state, const Leaf& leaf);
	/// Writes the leaf of a particle group (LEAF::PARTICLES): its material and its `pointcloud` item (ExportParticles), each
	/// particle's radius times the Size Multiplier of the Cycles Object tag on the group (0.4.0); with that tag's "Render
	/// Particles as Spheres" off nothing, and a line in the console.
	/// @return  The item's id, or an empty string when nothing was written.
	maxon::Result<maxon::String> WriteParticles(SceneWriter& writer, WriteState& state, const Leaf& leaf);
	/// What a whole Write() does last, once every material and the world are written: the `empty` items of the
	/// objects their nodes name (GetNamedObjects), and with ExportSettings::noteFollowed the material ids.
	maxon::Result<void> FinishWrite(SceneWriter& writer, WriteState& state);
	/// What a whole Write() writes after the lights, volumes and camera: the `world` item from the environments the walk
	/// found, by roles (_worlds; the highest per role, a Background object behind the rest), naming the ones not used.
	/// Before it the environments linked to objects (@p itemIds: the item of each leaf), one `environment` item each.
	maxon::Result<void> WriteWorld(SceneWriter& writer, WriteState& state, const maxon::BaseArray<maxon::String>& itemIds);
	//----------------------------------------------------------------------------------------
	/// The Cycles Environments that are not (or not only) Blender's world, in the walk's order (environment_lights.cpp). Of those that
	/// light the scene:
	/// - One with a Light Linking list, or that a Cycles Object tag's light list names, lights beside the scene's environment.
	/// - Of the others the highest is the scene's, as without any list. It is linked too once a tag keeps it from an object.
	/// - Without such a one, the highest of the first kind that is kept from nothing is the world, and left out here.
	/// @param[out] tagIncludes  A Cycles Object tag's include list names an environment: its objects want no other one.
	//----------------------------------------------------------------------------------------
	maxon::Result<void> FindLinkedEnvironments(const maxon::BaseArray<maxon::String>& itemIds, maxon::BaseArray<LinkedEnvironment>& linked, maxon::Bool& tagIncludes) const;
	/// Takes from @p roles (per environment of the walk) what the linked ones are not candidates for: lighting as the world (in
	/// Cycles, and in Eevee where each gets a render of its own; else it cannot link, which is named), and everything for one made
	/// for the objects of its list.
	/// @return  False when no other environment lights as the world: the scene's own is among the linked ones.
	maxon::Bool TakeLinkedRoles(SceneWriter& writer, const maxon::BaseArray<LinkedEnvironment>& linked, maxon::BaseArray<EnvironmentRoles>& roles) const;
	/// Writes their `environment` items; one whose list includes nothing that renders is named instead.
	maxon::Result<void> WriteLinkedEnvironments(MaterialExporter& materials, const maxon::BaseArray<LinkedEnvironment>& linked);
	/// A light's or an environment's own list (@p include, @p listed) less what the tags keep away (@p kept): it reaches an
	/// object only when both agree.
	static maxon::Result<void> CombineLinking(maxon::Bool include, const maxon::BaseArray<maxon::String>& listed, const maxon::BaseArray<maxon::String>& kept,
		maxon::Bool& resultInclude, maxon::BaseArray<maxon::String>& result);
	/// Writes the `volume` items of a whole Write(), one per object of the document, @p owners their keys: each in the Redshift
	/// volume material or the material of Cycles nodes it wears (MaterialExporter::GetVolumeMaterialId) unless a Cycles Object
	/// tag's Volume tab is switched on (then the material is named as unused), else in its own material (ExportVolume).
	/// @param[out] ids  The item of each volume, or an empty string where nothing was written.
	maxon::Result<void> WriteVolumes(SceneWriter& writer, WriteState& state, const maxon::BaseArray<VolumeSource>& volumes,
		const maxon::BaseArray<maxon::UInt64>& owners, maxon::BaseArray<maxon::String>& ids);
	/// Writes the `lines` items of a whole Write() (0.3.0): per Line Art tab that counts, the items its leaves became
	/// (@p itemIds, per leaf), and with every one the items Line Art leaves out (a Cycles Fog's box, what the camera does not
	/// see). What draws no lines (hair, particles, volumes, fog) is named in the console.
	maxon::Result<void> WriteLines(SceneWriter& writer, const maxon::BaseArray<maxon::String>& itemIds);
	maxon::Result<void> WriteTraces(SceneWriter& writer, const maxon::BaseArray<maxon::String>& itemIds);
	/// The tags that count for a leaf, handed down to it.
	static void TakeTags(Leaf& leaf, const Inherited& inherited);
	/// What the mesh leaf @p leaf needs in Blender (@p resolved): its material slots from the texture tags that apply, its
	/// `mesh` and `points` items (written unless an equal mesh was written already or Blender holds it unchanged), and its
	/// material items. @p resolved has no mesh id when the object has no polygons.
	maxon::Result<void> Resolve(const Leaf& leaf, WriteState& state, Resolved& resolved);
	/// Everything the mesh items of @p leaf are made from (ExportSettings::reuse), as one hash.
	/// @param[in] count  Count the leaf in the statistics (false for the second reading after its export).
	maxon::UInt64 MeshSignature(const Leaf& leaf, const maxon::String& meshId, const struct MeshMaterials& materials, maxon::Bool count);
	/// Writes the `object` item of a mesh leaf, and with ExportSettings::noteFollowed notes it, or its
	/// owner when its place cannot be written alone.
	maxon::Result<void> WriteObject(SceneWriter& writer, const Leaf& leaf, const Resolved& resolved);
	/// Writes the `proxy` item of a Cycles Proxy leaf (one place, or a matrix per copy of the multi-instance
	/// it is in), with the same notes. A proxy without a file that is found is named in a warning and left out.
	/// @return  The item's id, or an empty string when nothing was written.
	maxon::Result<maxon::String> WriteProxy(SceneWriter& writer, const Leaf& leaf);
	/// Writes the `splats` item of a Gaussian splat leaf (0.4.0), with the notes WriteProxy makes. Nothing is written,
	/// and the console says why, for a Blender older than 5.3 (ExportSettings::blenderVersion; an unknown version is sent the
	/// item, and the bridge answers), for an object without a file that is found (of a file sequence: the file of the document's
	/// frame; a frame outside a range that is to show nothing writes nothing and says nothing). A material of Cycles nodes on the object
	/// replaces the tint and "lit" (its graph reads the splats' colour as the Attribute "radiance"); any other material is named
	/// as unused. A CollectOwners() export whose material the last whole export did not write is refused (IsRefused).
	/// @return  The item's id, or an empty string when nothing was written.
	maxon::Result<maxon::String> WriteSplats(SceneWriter& writer, WriteState& state, const Leaf& leaf);
	/// The walk went one level down inside a generator's cache: @p ml joins the tail. Returns the new
	/// index, or NOTOK when tails are not kept.
	maxon::Result<maxon::Int> ExtendTail(maxon::Int parent, const cinema::Matrix& ml);
	/// Notes that the place of what @p owner owns cannot be written alone.
	maxon::Result<void> NoteUnfollowed(const cinema::BaseObject* owner);
	/// Notes that only a whole export writes what @p owner owns (GetFixedOwners); it is unfollowed too.
	maxon::Result<void> NoteFixed(const cinema::BaseObject* owner);
	/// Notes an item written for what @p owner shows (TakeOwnedItems).
	maxon::Result<void> NoteOwned(const cinema::BaseObject* owner, const maxon::String& id);
	/// Notes that @p referrer shows @p root (GetReferences).
	maxon::Result<void> NoteReference(const cinema::BaseObject* referrer, const cinema::BaseObject* root);
	/// The light's include or exclude lists as item ids: what it lights and what casts its shadows
	/// (LightLinking). @p itemIds: the item written for each leaf, or empty.
	/// @return  False when the light has no such list.
	maxon::Result<maxon::Bool> GetLightLinking(const Leaf& light, const maxon::BaseArray<maxon::String>& itemIds, struct LightLinking& linking) const;
	/// @param[in] matrices  Global matrix of every copy.
	/// @param[in] colors    MoGraph colour of every copy as MoGraph stores it, or nullptr.
	/// @param[in] keys      The object keys of every copy (x the name key, y the Object ID), or nullptr.
	/// @param[in] parts     With it, every copy shows all of these meshes, each at its place in the copy, and
	///                      of @p resolved only what its materials ask of the object is used (a shadow catcher):
	///                      one item for an object made of several meshes, so that Blender has one instance per
	///                      copy and not one per copy and mesh.
	/// @param[in] copies    What a material reads of each copy besides (the protocol's `attributes`), and of all of them (`properties`).
	maxon::Result<void> WriteInstancer(SceneWriter& writer, const maxon::String& id, const Resolved& resolved,
		const maxon::BaseArray<cinema::Matrix>& matrices, const maxon::BaseArray<cinema::Vector>* colors, const maxon::BaseArray<maxon::Vector2d>* keys,
		const Visibility& visibility, const CopyData& copies, const maxon::BaseArray<InstancerPart>* parts = nullptr);
	/// The `properties` of the item that shows @p leaf, as JSON text: of the attributes its materials read
	/// (@p reads) those that are one value for the whole object. With @p perCopy false (an `object`) these
	/// are the object keys, the numbers of the clone it is, and user data of that name on the object or
	/// above it; with true (an `instancer`, whose keys and clone numbers go per copy) the user data alone.
	/// For each of them a Redshift user data node reads, the presence flag (PresenceAttribute), also for what an
	/// instancer sends per copy where its copies (@p copyElements, the particle or clone of each) have it.
	/// Empty when there are none. A name nothing serves is noted once (NoteUnserved).
	maxon::Result<maxon::String> LeafProperties(SceneWriter& writer, const Leaf& leaf, const Resolved& resolved, maxon::Bool perCopy,
		const maxon::BaseArray<ElementRef>* copyElements = nullptr);
	/// Says in the console which of the attributes a particle group's material reads (@p reads, or nullptr) particles do
	/// not have: a clone's, or the user's own (a point cloud carries no object properties).
	maxon::Result<void> NoteParticleReads(SceneWriter& writer, const maxon::BaseArray<maxon::String>* reads, const MaterialExporter& materials,
		const cinema::BaseObject* group);
	/// For an instancer whose copies show several meshes (@p parts, the copies of @p set, @p first its first leaf): what any
	/// of the parts' materials reads (@p joined), which particle or clone each copy is (@p elements), and both as @p copies
	/// for WriteInstancer, which then refers to the other two. Nothing is filled in when no material reads anything.
	maxon::Result<void> JoinReads(SceneWriter& writer, const maxon::BaseArray<Resolved>& parts, const InstanceSet& set, const Leaf& first,
		Resolved& joined, maxon::BaseArray<ElementRef>& elements, CopyData& copies);
	/// Says in the console, once per name, that the material of @p object reads an attribute the object has no data for.
	maxon::Result<void> NoteUnserved(SceneWriter& writer, const maxon::String& name, const cinema::BaseObject* object);

	cinema::BaseDocument* _doc;
	DocumentColors _colors;                    ///< the document's colour settings, for colours written here (lights, MoGraph)
	ExportSettings _settings;
	Coords _coords;
	maxon::BaseArray<Leaf> _leaves;            ///< what renders, in the walk's order
	maxon::BaseArray<TextureStack> _stacks;    ///< Leaf::stack and Inherited::stack index into it
	maxon::BaseArray<InstanceSet> _instanceSets;   ///< Leaf::instanceSet indexes into it
	maxon::BaseArray<ScatterResultRef> _scatterResults;   ///< the results of the Cycles Scatters walked (WalkScatter), held while the leaves point into their clones
	maxon::BaseArray<maxon::BaseArray<cinema::Matrix>*> _ownedMatrices;   ///< matrices of the instance sets made here (WalkTagInstances, WalkScatter)
	maxon::BaseArray<maxon::BaseArray<maxon::Color64>*> _ownedColors;     ///< colours of the instance sets made here (WalkScatter)
	maxon::BaseArray<maxon::BaseArray<maxon::Int32>*> _ownedIndices;      ///< InstanceSet::indices of the sets made here (WalkTagInstances)
	ElementReader _elements;                   ///< what a material reads per particle and per clone
	maxon::BaseArray<ParticleTable*> _tables;  ///< the particles of the X-Particles emitters written (WriteXParticles), owned; _elements refers to them
	maxon::BaseArray<maxon::String> _unserved; ///< attribute names already noted as read where there is no data (NoteUnserved)
	maxon::BaseArray<maxon::String> _notes;   ///< things skipped on purpose, reported as warnings
	XParticlesNotes _xparticles;               ///< what of X-Particles is not translated, named once per kind at the end of Collect()
	Cycles4DNotes _cycles4d;                   ///< what of Cycles 4D is not translated, named once per kind at the end of Collect() (0.4.0)
	cinema::BaseObject* _camera = nullptr;   ///< the camera the frame is rendered through (ExportSettings::camera, else FindRenderCamera); set by Collect() only
	/// What can be the world, in the order of the walk: the highest in the Object Manager first. Per role
	/// the first that asks for it is used (Write()); the others are named.
	struct WorldSource
	{
		WORLDPART kind = WORLDPART::SKY;
		cinema::BaseObject* object = nullptr;
		cinema::Matrix mg;
		cinema::BaseMaterial* material = nullptr;          ///< a Sky's
		const cinema::BaseObject* owner = nullptr;         ///< the object of the document it belongs to
		maxon::Bool own = false;                           ///< it is an object of the document itself (not made by a generator)
		EnvironmentRoles roles;                            ///< a Sky and a dome light: the camera's and the light's
		maxon::UInt64 key = 0;                             ///< a Cycles Environment's: identifies it from one export to the next
	};
	maxon::BaseArray<WorldSource> _worlds;
	maxon::BaseArray<WrittenEnvironment> _writtenEnvironments;
	WrittenWorld _writtenWorld;
	cinema::OcioConverter* _ocio = nullptr;   ///< for MoGraph colours; made when first needed
	maxon::Bool _ocioTried = false;
	const MotionSample* _motionOpen = nullptr;
	const MotionSample* _motionClose = nullptr;
	ExportStats _stats;
	maxon::BaseArray<WrittenLight> _writtenLights;
	maxon::BaseArray<TailNode> _tails;
	maxon::BaseArray<WrittenObject> _writtenObjects;
	maxon::BaseArray<const cinema::BaseObject*> _unfollowedOwners;
	maxon::BaseArray<const cinema::BaseObject*> _deformedOwners;
	maxon::BaseArray<const cinema::BaseObject*> _fixedOwners;
	maxon::BaseArray<ObjectReference> _references;
	maxon::BaseArray<OwnedItem> _ownedItems;
	MaterialIdTable _materialIds;
	maxon::BaseArray<NamedObject> _namedObjects;   ///< GetNamedObjects()
	/// CollectOwners(): the objects of the document to look at, and the objects above them.
	maxon::Bool _partial = false;
	maxon::HashSet<const cinema::BaseObject*> _only;
	maxon::HashSet<const cinema::BaseObject*> _onlyAbove;
	maxon::Bool _refused = false;
	maxon::Bool _lightLinking = false;

public:
	/// Copies of one mesh inside one generator are sent as one instancer from this number on.
	static const maxon::Int BATCH_MINIMUM = 16;
	/// Instances refer to instances at most this deep; what lies deeper is left out with a note (IsEndless).
	static const maxon::Int INSTANCE_DEPTH_MAXIMUM = 32;
	/// The copies of an instance set show up to this many meshes as one instancer (its `parts`); an object of
	/// more meshes is sent as one instancer per mesh, as before 0.3.0. Each part is a few nodes in Blender.
	static const maxon::Int INSTANCER_PARTS_MAXIMUM = 256;
};

/// The id of the `empty` item that stands for @p op, an object of the document a node of a material names
/// (NamedObject): "empty_" and the key the walk gives the object (its GUID, a particle group's marker), so the
/// same from one export to the next and in the render's copy of the document.
maxon::String NamedObjectId(const cinema::BaseObject* op);

} // namespace cyclesrender

#endif // CYCLESRENDER_SCENE_EXPORTER_H__
