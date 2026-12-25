// SPDX-License-Identifier: Apache-2.0
// Collects the items and binary blobs of one `scene` request (protocol/protocol.md), and
// reduces it to what changed since the last request (delta sync).

#ifndef CYCLESRENDER_SCENE_WRITER_H__
#define CYCLESRENDER_SCENE_WRITER_H__

#include "c4d.h"
#include "maxon/hashmap.h"

#include "../session/bridge_client.h"
#include "../session/json_writer.h"

namespace cyclesrender
{

/// A fast 64-bit fingerprint of raw bytes, continuing from @p seed. It only has to tell "same
/// as last time" from "changed"; it is not stored anywhere.
maxon::UInt64 HashBytes(const maxon::Char* data, maxon::Int count, maxon::UInt64 seed);

//----------------------------------------------------------------------------------------
/// What Blender currently holds: a fingerprint of every scene item, by item id. One per
/// live session; SceneWriter::KeepChanges() compares against it and brings it up to date.
///
/// For items whose export can be skipped (the IPR's meshes, SceneWriter::KeepMesh), it also
/// keeps the signatures of what each was made from (SceneWriter::NoteMeshSource).
//----------------------------------------------------------------------------------------
class SyncState
{
public:
	/// Forget everything, as after Blender's scene was cleared.
	void Reset() { _items.Reset(); _sources.Reset(); _sourcesAfter.Reset(); }
	maxon::Int GetItemCount() const { return _items.GetCount(); }
	/// True when Blender holds an item of this id.
	maxon::Bool Holds(const maxon::String& id) const { return _items.Find(id) != nullptr; }
	/// Makes this a copy of @p other (for comparing a fresh export with it, without changing it).
	maxon::Result<void> CopyFrom(const SyncState& other);

private:
	friend class SceneWriter;
	maxon::HashMap<maxon::String, maxon::UInt64> _items;
	maxon::HashMap<maxon::String, maxon::UInt64> _sources;   ///< item id -> signature of what it was made from
	maxon::HashMap<maxon::String, maxon::UInt64> _sourcesAfter;   ///< item id -> that signature as it read after the export (NoteMeshSource)
};

/// What Cinema 4D calls the thing a scene item shows (SceneWriter::NameItem).
struct ItemName
{
	maxon::String id;
	maxon::String name;
};

class SceneWriter;

//----------------------------------------------------------------------------------------
/// The Cinema 4D names of the items a Blender holds, in the order they were written: what a Blender file
/// saved from that scene calls them (`save_blend`, scene/blend_export.h). One per live session, next to its
/// SyncState; the names never travel with the items themselves (docs/architecture.md, decision 49).
//----------------------------------------------------------------------------------------
class ItemNames
{
public:
	void Reset() { _names.Reset(); _index.Reset(); }
	/// Takes the names @p writer gave its items, after its KeepChanges(): with @p whole the request held the whole
	/// scene and its names replace those known; otherwise the names of the items it sends are added (a step's).
	/// An item a step writes unchanged keeps the name it had when Blender got it, so that in the manual mode a
	/// rename waits for Reload like the rest (measured in the test export_blend_window: the file had the new name before).
	maxon::Result<void> Take(const SceneWriter& writer, maxon::Bool whole);
	const maxon::BaseArray<ItemName>& Get() const { return _names; }

private:
	maxon::BaseArray<ItemName> _names;
	maxon::HashMap<maxon::String, maxon::Int> _index;   ///< item id -> its entry in _names
};

//----------------------------------------------------------------------------------------
/// One `scene` request under construction. Exporters append items through BeginItem() and
/// bulk data through the Alloc functions. Allocate an item's blobs before or while the item
/// is open, and finish one item before the next: a blob belongs to the item that is closed
/// next, and its index counts from that item's first blob.
///
///   SceneWriter writer(true);
///   maxon::Int index = 0;
///   maxon::Float32* points = writer.AllocFloats(count * 3, index) iferr_return;
///   ... fill points ...
///   JsonWriter& json = writer.BeginItem("mesh", id);
///   json.Int("points", index);
///   writer.EndItem();
///   writer.Send(client, thread) iferr_return;
///
/// Not thread-safe: one thread at a time. In the IPR the main thread fills a writer and hands it to the worker thread,
/// which sends it.
//----------------------------------------------------------------------------------------
class SceneWriter
{
	MAXON_DISALLOW_COPY_AND_ASSIGN(SceneWriter);

public:
	/// @param[in] clear  True to make the bridge drop everything sent before.
	explicit SceneWriter(maxon::Bool clear);
	/// Lets go of the baked files the request names (HoldBakedFile).
	~SceneWriter();

	/// Opens an item of the given kind and id and returns the writer for its other fields.
	/// The reference is valid until EndItem().
	JsonWriter& BeginItem(const maxon::Char* kind, const maxon::String& id);
	/// Closes the item BeginItem() opened.
	void EndItem();
	/// For the open item: whenever delta sync sends the item @p id (written earlier), this one
	/// is sent too, changed or not. For data that the bridge loses when it rebuilds the other.
	void SendWith(const maxon::String& id);
	//----------------------------------------------------------------------------------------
	/// For the item opened last (BeginItem, or KeepItem's): what Cinema 4D calls what it shows, the name a
	/// Blender file saved from the scene gives it (ItemNames, `save_blend`). Kept apart from the item: it is
	/// neither sent with it nor part of its fingerprint, so a whole export costs a string's copy per item and
	/// Blender renames nothing while it renders (measured: 10,000 objects built in 1.4 s with names, 0.35 to
	/// 0.75 s without; docs/reference/blender.md, "Saving a Blender file").
	//----------------------------------------------------------------------------------------
	void NameItem(const maxon::String& name);
	/// Every name NameItem() gave, with its item's id, in the order of the items; with @p sentOnly only those of
	/// the items KeepChanges() left to send.
	maxon::Result<void> GetItemNames(maxon::BaseArray<ItemName>& names, maxon::Bool sentOnly = false) const;

	/// Reserves a blob of @p count values and returns the memory to fill. The pointer stays
	/// valid until the writer is destroyed. @p blobIndex is what the item's field must hold.
	maxon::Result<maxon::Float32*> AllocFloats(maxon::Int count, maxon::Int& blobIndex);
	maxon::Result<maxon::Int32*> AllocInts(maxon::Int count, maxon::Int& blobIndex);
	/// The same for bytes that are no numbers (a file's content).
	maxon::Result<maxon::Char*> AllocBytes(maxon::Int count, maxon::Int& blobIndex);

	maxon::Int GetItemCount() const { return _items.GetCount(); }

	/// For materials/baked_files.cpp: the request names the baked file of image item @p id. It
	/// is not deleted while the writer exists, and Send() tells which Blender gets it.
	maxon::Result<void> HoldBakedFile(const maxon::String& id);

	/// For a partial request (KeepChanges with partial set): the item @p id is to go, if Blender holds
	/// it. A full request removes what it does not contain by itself.
	void RemoveItem(const maxon::String& id);

	/// Something the user should know about, shown in Cinema 4D's console after the export.
	void Warn(const maxon::String& message);
	const maxon::BaseArray<maxon::String>& GetWarnings() const { return _warnings; }

	/// After Send(): what the reply said of Open Shading Language, which the bridge switches on for the whole scene where
	/// something needs it. The sentence for the user, empty when nothing changed; it is among the warnings where it is news.
	const maxon::String& GetOslNotice() const { return _oslNotice; }
	maxon::Bool IsOslOn() const { return _oslOn; }

	//----------------------------------------------------------------------------------------
	/// Delta sync: drops every item @p state says Blender already holds unchanged, and lists
	/// for removal every item of @p state that this request no longer contains. @p state then
	/// describes Blender as it will be after Send(). With clear set, everything is kept.
	/// @param[in] partial  The request holds only some items (for example just the camera):
	///                     nothing is removed but what RemoveItem() named, and the other entries
	///                     of @p state stay.
	/// @return             The number of items left to send plus the number to remove.
	//----------------------------------------------------------------------------------------
	maxon::Result<maxon::Int> KeepChanges(SyncState& state, maxon::Bool partial = false);

	//----------------------------------------------------------------------------------------
	/// Skipping the export of a mesh Blender already has. ExportMesh() writes two items, the mesh
	/// @p meshId and its points; NoteMeshSource() then attaches @p signature, a hash of everything
	/// they were made from (scene_exporter.cpp, MeshSignature), and KeepChanges() stores it in the
	/// SyncState. Next time KeepMesh() with the same signature puts the two items into the request
	/// as Blender holds them, by their fingerprints and without their content, instead of an export.
	///
	/// @p after is the same signature taken again once the mesh was exported. It can differ although
	/// nothing changed: Cinema 4D 2027 makes the data of some tags of a generator's mesh only when it
	/// is asked for (a primitive's UVW tag), and such a tag's data hash is another before and after
	/// (measured: docs/reference/c4d-sdk.md, "Skipping unchanged meshes in the IPR"). KeepMesh() takes
	/// either.
	/// @return  False, with nothing added, unless @p state holds both items made from @p signature.
	//----------------------------------------------------------------------------------------
	maxon::Bool KeepMesh(const SyncState& state, const maxon::String& meshId, maxon::UInt64 signature);
	void NoteMeshSource(const maxon::String& meshId, maxon::UInt64 signature, maxon::UInt64 after);
	//----------------------------------------------------------------------------------------
	/// The same for one item of any kind (a hair's `curves`): NoteItemSource() attaches @p signature to
	/// the item that was written last, which must be @p id; KeepItem() with the same signature puts the
	/// item into the request as Blender holds it, without its content, instead of making it again.
	/// @return  False, with nothing added, unless @p state holds the item made from @p signature.
	//----------------------------------------------------------------------------------------
	maxon::Bool KeepItem(const SyncState& state, const maxon::String& id, maxon::UInt64 signature);
	void NoteItemSource(const maxon::String& id, maxon::UInt64 signature);
	/// True when KeepChanges() found an item of KeepMesh() that Blender does not hold as kept: the
	/// request lacks its content and must be made again without KeepMesh(). Never seen; a guard.
	maxon::Bool IsMissingKeptItems() const { return _missingKept; }
	/// After KeepChanges(): the ids of the items it left to send and of those it lists for removal.
	maxon::Result<maxon::BaseArray<maxon::String>> GetChangedIds() const;

	/// The items of one kind as a JSON array of their headers, as they would be sent. For tests.
	maxon::String GetItemsJson(const maxon::Char* kind) const;

	/// Sends the request and waits for the reply. The writer cannot be used afterwards. @p cancel and @p patience are
	/// BridgeClient::Request's: a thread whose break ends the wait, and the seconds after which it ends with an error
	/// (0: without a limit); the connection is of no more use after either.
	maxon::Result<void> Send(BridgeClient& client, cinema::BaseThread* cancel, maxon::Float64 patience = 0.0);

private:
	struct Item
	{
		maxon::String id;
		JsonWriter json;
		maxon::Int firstBlob = 0;
		maxon::Int blobCount = 0;
		maxon::Bool send = true;
		maxon::Int sendWith = NOTOK;     ///< index of the item whose sending forces this one
		maxon::Bool kept = false;        ///< KeepMesh(): no content, only the fingerprint below
		maxon::UInt64 keptFingerprint = 0;
		maxon::Bool hasSource = false;   ///< NoteMeshSource() or KeepMesh() gave it its signatures
		maxon::UInt64 source = 0;
		maxon::UInt64 sourceAfter = 0;
		maxon::String name;              ///< NameItem(): not sent, not fingerprinted
	};

	maxon::UInt64 Fingerprint(const Item& item) const;

	maxon::Bool _clear;
	maxon::BaseArray<Item> _items;
	maxon::BaseArray<Blob> _blobs;
	maxon::BaseArray<maxon::String> _removed;
	maxon::BaseArray<maxon::String> _toRemove;     ///< RemoveItem(): checked against the state by KeepChanges()
	maxon::BaseArray<maxon::String> _warnings;
	maxon::String _oslNotice;
	maxon::Bool _oslOn = false;
	maxon::BaseArray<maxon::String> _bakedFiles;   ///< image item ids of baked files the request names
	maxon::Int _itemFirstBlob = 0;   ///< index of the first blob of the item being written
	maxon::Bool _itemOpen = false;
	maxon::Bool _missingKept = false;
	JsonWriter _discarded;           ///< receives the fields of an item that could not be stored
	maxon::Bool _itemDiscarded = false;   ///< the item opened last is that one: the last of _items is another
};

} // namespace cyclesrender

#endif // CYCLESRENDER_SCENE_WRITER_H__
