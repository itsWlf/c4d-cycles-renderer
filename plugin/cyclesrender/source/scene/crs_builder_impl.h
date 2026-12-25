// SPDX-License-Identifier: Apache-2.0
// The builder of crs_builder.h, shared by its source files: crs_builder.cpp (the file's header, the hierarchy, meshes,
// objects, instancers, volumes, curves, points) and crs_builder_items.cpp (lights, cameras, materials, the world, the render
// settings), with crs_builder_traces.cpp (trace sets). Not for anything else to include.

#ifndef CYCLESRENDER_CRS_BUILDER_IMPL_H__
#define CYCLESRENDER_CRS_BUILDER_IMPL_H__

#include "c4d.h"
#include "maxon/hashmap.h"

#include "../materials/material_export.h"
#include "../materials/node_graph.h"
#include "../session/json_reader.h"
#include "crs_builder.h"
#include "crs_file.h"
#include "scene_writer.h"

namespace cyclesrender
{

/// A Cinema 4D polygon of a mesh: the four Blender corners its corners take their values from (a triangle's last twice),
/// in Cinema 4D's order, which is Blender's reversed (coords.h: swapping two axes mirrors space), and the Blender face.
struct CrsPolygon
{
	maxon::Int32 corner[4];
	maxon::Int32 face;
};

/// A Blender face of more than four corners: its first corner, how many it has, and the face.
struct CrsNgon
{
	maxon::Int32 first;
	maxon::Int32 count;
	maxon::Int32 face;
};

/// A `mesh` item built once, cloned for every object that shows it. Not in the document.
struct CrsMeshTemplate
{
	cinema::PolygonObject* op = nullptr;
	maxon::Int slots = 1;                    ///< material slots; with several, the polygon selections "Slot <n>" exist
};

/// The first object built of a mesh: a later object of the same mesh and materials is an Instance of it.
struct CrsFirstObject
{
	cinema::BaseObject* op = nullptr;
	maxon::String id;                        ///< its item's id
	maxon::String materials;                 ///< its item's `materials`, as written
};

/// A light whose linking waits until every item is built (its lists may name items that come later).
struct CrsPendingLinking
{
	cinema::BaseObject* light = nullptr;
	maxon::Int item = NOTOK;
};

//----------------------------------------------------------------------------------------
/// Builds one document from one file (BuildCrsDocument).
//----------------------------------------------------------------------------------------
class CrsBuilder
{
	MAXON_DISALLOW_COPY_AND_ASSIGN(CrsBuilder);

public:
	/// The parameters are BuildCrsDocument's.
	CrsBuilder(cinema::BaseDocument* doc, const CrsFile& file, CrsBuildResult& result, ColorStore* nodeColors, maxon::Bool ownDocument, cinema::BaseThread* cancel);
	~CrsBuilder();

	maxon::Result<void> Build();

private:
	// ---- the header's values (crs_builder.cpp)
	maxon::Int Member(maxon::Int item, const maxon::Char* key) const { return _tree.Member(item, maxon::String(key)); }
	maxon::Bool Has(maxon::Int item, const maxon::Char* key) const { return _tree.Kind(Member(item, key)) != JsonTree::KIND::NONE; }
	maxon::String Text(maxon::Int item, const maxon::Char* key) const { return _tree.Text(Member(item, key)); }
	maxon::Float64 Number(maxon::Int item, const maxon::Char* key, maxon::Float64 fallback = 0.0) const;
	maxon::Bool Switch(maxon::Int item, const maxon::Char* key, maxon::Bool fallback) const;
	/// A number as a whole one, held to @p low .. @p high: a damaged file may hold any number, and one that does not fit an
	/// Int32 must not be cast to it.
	maxon::Int32 IntIn(maxon::Int item, const maxon::Char* key, maxon::Int32 low, maxon::Int32 high, maxon::Int32 fallback) const;
	/// What the user calls the item: its `name`, else its id.
	maxon::String NameOf(maxon::Int item) const;
	/// A blob of @p item by the item-relative index in @p value (a number of the header); nullptr when it is not there.
	const maxon::Char* BlobBytes(maxon::Int item, maxon::Int value, maxon::Int& bytes) const;
	template <typename T> const T* Blob(maxon::Int item, const maxon::Char* key, maxon::Int& count) const
	{
		maxon::Int bytes = 0;
		const maxon::Char* const data = BlobBytes(item, Member(item, key), bytes);
		count = bytes / maxon::Int(SIZEOF(T));
		return reinterpret_cast<const T*>(data);
	}
	template <typename T> const T* BlobOf(maxon::Int item, maxon::Int value, maxon::Int& count) const
	{
		maxon::Int bytes = 0;
		const maxon::Char* const data = BlobBytes(item, value, bytes);
		count = bytes / maxon::Int(SIZEOF(T));
		return reinterpret_cast<const T*>(data);
	}
	maxon::Bool Matrix16(maxon::Int item, const maxon::Char* key, maxon::Float64* out) const;
	cinema::Vector Colour(maxon::Int list, const cinema::Vector& fallback) const;
	/// A path of the file as one of this machine: a relative one against the file's folder.
	maxon::String ResolvePath(const maxon::String& path) const;

	// ---- Blender's axes and metres into the document's (the inverse of coords.h)
	cinema::Vector Point(const maxon::Float32* p) const { return cinema::Vector(p[0], p[2], p[1]) * _unitsPerMetre; }
	cinema::Matrix ObjectMatrix(const maxon::Float64* m) const;
	cinema::Matrix AimedMatrix(const maxon::Float64* m) const;
	cinema::Matrix VolumeMatrix(const maxon::Float64* m) const;

	// ---- what was built and what was not
	maxon::Result<void> Count(const maxon::Char* what, maxon::Int count = 1);
	maxon::Result<void> LeftOut(const maxon::String& sentence);

	// ---- the hierarchy and what objects share
	/// Inserts @p op (owned by the document from then on) below the item's `parent` after what was inserted there before,
	/// gives it its name and its world matrix, and notes it under the item's id.
	maxon::Result<void> Place(cinema::BaseObject* op, maxon::Int item, const cinema::Matrix& mg);
	/// The item's `materials` as texture tags. A slot without a material gets Blender's default one where an object above
	/// @p op would hand it its own (Blender inherits no material, Cinema 4D does).
	maxon::Result<void> AssignMaterials(cinema::BaseObject* op, maxon::Int item, maxon::Int slots);
	/// What Blender renders for a slot without a material, made when first asked for; nullptr when it could not be made.
	maxon::Result<cinema::BaseMaterial*> DefaultMaterial();
	/// The item's `visibility` as a Cycles Object tag; for an item without one, a tag at its defaults where an object above
	/// @p op would hand it another (the tag counts for everything below it, Blender's visibility for one object).
	maxon::Result<void> ObjectTag(cinema::BaseObject* op, maxon::Int item);
	maxon::Result<void> UserData(cinema::BaseObject* op, maxon::Int item);

	// ---- the items (crs_builder.cpp)
	maxon::Result<void> EmptyItem(maxon::Int item);
	maxon::Result<void> MeshItem(maxon::Int item);
	maxon::Result<maxon::Int> MeshNgons(maxon::Int item, cinema::PolygonObject*& op, const maxon::Int32* cornerVerts, const maxon::BaseArray<CrsNgon>& ngonFaces,
		maxon::BaseArray<CrsPolygon>& polygons);
	maxon::Result<void> MeshTags(maxon::Int item, cinema::PolygonObject* op, const maxon::BaseArray<maxon::Int32>& corners, const maxon::BaseArray<maxon::Int32>& faces,
		maxon::Int pointCount, maxon::Int cornerCount);
	maxon::Result<void> ObjectItem(maxon::Int item);
	maxon::Result<void> InstancerItem(maxon::Int item);
	maxon::Result<void> VolumeItem(maxon::Int item);
	maxon::Result<void> CurvesItem(maxon::Int item);
	maxon::Result<void> PointCloudItem(maxon::Int item);

	// ---- the items (crs_builder_items.cpp)
	maxon::Result<void> LightItem(maxon::Int item);
	maxon::Bool PlainLightTree(maxon::Int item, cinema::Vector& tint, maxon::Float64& strength) const;
	maxon::Result<void> LightLinking(const CrsPendingLinking& pending);
	/// The `trace_sets` item as Cycles Object tags (crs_builder_traces.cpp); nothing without one.
	maxon::Result<void> TraceSets();
	maxon::Result<void> CameraItem(maxon::Int item);
	maxon::Result<void> MaterialItem(maxon::Int item);
	maxon::Result<void> WorldItem(maxon::Int item);
	maxon::Result<void> GraphFrom(maxon::Int item, NodeGraph& graph);
	maxon::Result<void> Settings();
	maxon::Result<void> SettingValues(maxon::Int settings, cinema::BaseContainer& data);
	maxon::Result<void> ColourManagement(maxon::Int settings);
	maxon::Result<void> ViewSetting(const maxon::String& path, maxon::Int value);

	cinema::BaseDocument* _doc;
	const CrsFile& _file;
	CrsBuildResult& _result;
	ColorStore* _nodeColors;         ///< for the graph writer (BuildCrsDocument)
	maxon::Bool _ownDocument;        ///< the document's own settings are the file's to set (BuildCrsDocument)
	cinema::BaseThread* _cancel;     ///< tested between the items, or nullptr
	JsonTree _tree;
	SceneWriter _writer;             ///< never sent: the material exporter wants one
	MaterialExporter* _exporter = nullptr;   ///< made once the document's colours are set; its image table is what the graph writer reads a picture's file from
	maxon::Float64 _unitsPerMetre = 100.0;
	maxon::Int _width = 0;           ///< the picture's size (the header's `render`), for a camera's lens shift
	maxon::Int _height = 0;
	maxon::Float64 _pixelAspect = 1.0;
	maxon::HashMap<maxon::String, CrsMeshTemplate> _meshes;
	maxon::HashMap<maxon::String, CrsFirstObject> _firstOfMesh;
	maxon::HashMap<maxon::String, cinema::BaseObject*> _objects;       ///< item id -> the object in the document
	maxon::HashMap<maxon::String, cinema::BaseMaterial*> _materials;   ///< item id -> the material in the document
	maxon::HashMap<maxon::String, maxon::Int> _images;                 ///< item id -> the image item
	maxon::HashSet<maxon::String> _parents;                            ///< ids some item names as its parent
	maxon::HashMap<cinema::BaseObject*, cinema::BaseObject*> _lastChild;
	maxon::BaseArray<CrsPendingLinking> _linking;
	maxon::Int _traceSets = NOTOK;   ///< the file's `trace_sets` item
	cinema::BaseObject* _lastTop = nullptr;
	cinema::BaseMaterial* _lastMaterial = nullptr;
	cinema::BaseMaterial* _defaultMaterial = nullptr;                  ///< DefaultMaterial(), in the document
	maxon::Bool _defaultTried = false;
	maxon::HashSet<maxon::String> _said;                               ///< the sentences of CrsBuildResult::leftOut, to say each once
	maxon::Bool _hasWorld = false;
	maxon::BaseArray<maxon::String> _unknownKinds;
};

} // namespace cyclesrender

#endif // CYCLESRENDER_CRS_BUILDER_IMPL_H__
