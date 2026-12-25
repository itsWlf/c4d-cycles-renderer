// SPDX-License-Identifier: Apache-2.0
// A document built from a Cycles Render Scene (crs_builder.h): the file's header, the hierarchy, and the items that are
// geometry: empties, meshes and the objects that show them, instancers, volumes, curves and point clouds. Lights, cameras,
// materials, the world and the render settings are in crs_builder_items.cpp.
//
// Reading order: the header's values and blobs; Blender's axes into Cinema 4D's (the inverse of coords.cpp); Place(), which
// makes the hierarchy; then one function per item kind; Build() walks the items in the file's order.

#include "c4d.h"
#include "customgui_unitscale.h"
#include "lib_hair.h"
#include "lib_instanceobject.h"
#include "lib_modeling.h"
#include "mhairmaterial.h"
#include "ohair.h"
#include "oinstance.h"
#include "ovolumesequence.h"
#include "thairmaterial.h"
#include "tphong.h"
#include "ttexture.h"

#include "tcyclesobject.h"

#include "../ids.h"
#include "../sdk_compat.h"
#include "coords.h"
#include "crs_builder_impl.h"
#include "parameters.h"

namespace cyclesrender
{

// ---- The result --------------------------------------------------------------------------------------------------

maxon::String CrsBuildResult::Summary() const
{
	maxon::String text;
	for (const Count& entry : built)
	{
		if (text.IsPopulated())
			text += ", "_s;
		text += FormatString("@ @", entry.count, entry.what);
	}
	return text.IsPopulated() ? text : "nothing"_s;
}

maxon::Result<void> CrsBuilder::Count(const maxon::Char* what, maxon::Int count)
{
	iferr_scope;
	if (count <= 0)
		return maxon::OK;
	const maxon::String name(what);
	for (CrsBuildResult::Count& entry : _result.built)
	{
		if (entry.what == name)
		{
			entry.count += count;
			return maxon::OK;
		}
	}
	CrsBuildResult::Count entry;
	entry.what = name;
	entry.count = count;
	_result.built.Append(std::move(entry)) iferr_return;
	return maxon::OK;
}

maxon::Result<void> CrsBuilder::LeftOut(const maxon::String& sentence)
{
	iferr_scope;
	if (!_said.Contains(sentence))
	{
		_said.Insert(sentence) iferr_return;
		_result.leftOut.Append(sentence) iferr_return;
	}
	return maxon::OK;
}

// ---- The header's values -----------------------------------------------------------------------------------------

CrsBuilder::CrsBuilder(cinema::BaseDocument* doc, const CrsFile& file, CrsBuildResult& result, ColorStore* nodeColors, maxon::Bool ownDocument,
	cinema::BaseThread* cancel)
	: _doc(doc), _file(file), _result(result), _nodeColors(nodeColors), _ownDocument(ownDocument), _cancel(cancel), _writer(true)
{
}

CrsBuilder::~CrsBuilder()
{
	DeleteObj(_exporter);
	for (auto& entry : _meshes)
	{
		cinema::PolygonObject* op = entry.GetValue().op;
		cinema::PolygonObject::Free(op);
	}
}

maxon::Float64 CrsBuilder::Number(maxon::Int item, const maxon::Char* key, maxon::Float64 fallback) const
{
	const maxon::Int value = Member(item, key);
	const JsonTree::KIND kind = _tree.Kind(value);
	return kind == JsonTree::KIND::NUMBER || kind == JsonTree::KIND::SWITCH ? _tree.Number(value) : fallback;
}

maxon::Bool CrsBuilder::Switch(maxon::Int item, const maxon::Char* key, maxon::Bool fallback) const
{
	return Number(item, key, fallback ? 1.0 : 0.0) != 0.0;
}

maxon::Int32 CrsBuilder::IntIn(maxon::Int item, const maxon::Char* key, maxon::Int32 low, maxon::Int32 high, maxon::Int32 fallback) const
{
	return maxon::Int32(maxon::ClampValue(Number(item, key, maxon::Float64(fallback)), maxon::Float64(low), maxon::Float64(high)));
}

maxon::String CrsBuilder::NameOf(maxon::Int item) const
{
	const maxon::String name = Text(item, "name");
	return name.IsPopulated() ? name : Text(item, "id");
}

const maxon::Char* CrsBuilder::BlobBytes(maxon::Int item, maxon::Int value, maxon::Int& bytes) const
{
	bytes = 0;
	if (_tree.Kind(value) != JsonTree::KIND::NUMBER || _tree.Kind(Member(item, "blobs")) != JsonTree::KIND::NUMBER)
		return nullptr;
	// (Compared before it is cast: a damaged file may hold a number no integer holds.)
	const maxon::Float64 number = Number(item, "blobs") + _tree.Number(value);
	if (!(number >= 0.0) || number >= maxon::Float64(_file.blobStart.GetCount()))
		return nullptr;
	const maxon::Int index = maxon::Int(number);
	bytes = _file.blobLength[index];
	return _file.bytes.GetFirst() + _file.blobStart[index];
}

maxon::Bool CrsBuilder::Matrix16(maxon::Int item, const maxon::Char* key, maxon::Float64* out) const
{
	const maxon::Int list = Member(item, key);
	if (_tree.Kind(list) != JsonTree::KIND::LIST || _tree.Count(list) != 16)
		return false;
	maxon::Int i = 0;
	for (maxon::Int value = _tree.First(list); value != NOTOK; value = _tree.Next(value))
		out[i++] = _tree.Number(value);
	return true;
}

cinema::Vector CrsBuilder::Colour(maxon::Int list, const cinema::Vector& fallback) const
{
	if (_tree.Kind(list) != JsonTree::KIND::LIST || _tree.Count(list) < 3)
		return fallback;
	return cinema::Vector(_tree.Number(_tree.Item(list, 0)), _tree.Number(_tree.Item(list, 1)), _tree.Number(_tree.Item(list, 2)));
}

maxon::String CrsBuilder::ResolvePath(const maxon::String& path) const
{
	if (path.IsEmpty())
		return path;
	const maxon::Bool absolute = path.StartsWith("/"_s) || path.StartsWith("\\"_s) || (path.GetLength() > 1 && path[1] == ':');
	if (absolute)
		return path;
	maxon::String relative = path;
	iferr (relative.Replace("/"_s, "\\"_s))
		return path;
	maxon::String folder = _file.folder.GetString();
	if (folder.IsPopulated() && !folder.EndsWith("\\"_s) && !folder.EndsWith("/"_s))
		folder += "\\"_s;
	return folder + relative;
}

// ---- Blender's axes and metres into the document's ----------------------------------------------------------------

static cinema::Vector SwapAxes(const cinema::Vector& v)
{
	return cinema::Vector(v.x, v.z, v.y);
}

// Column @p c of a row-major 4 x 4 matrix.
static cinema::Vector Column(const maxon::Float64* m, maxon::Int c)
{
	return cinema::Vector(m[c], m[4 + c], m[8 + c]);
}

// The inverse of Coords::ObjectMatrix: Blender's X, Y, Z axes are Cinema 4D's X, Z, Y.
cinema::Matrix CrsBuilder::ObjectMatrix(const maxon::Float64* m) const
{
	cinema::Matrix result;
	result.sqmat.v1 = SwapAxes(Column(m, 0));
	result.sqmat.v2 = SwapAxes(Column(m, 2));
	result.sqmat.v3 = SwapAxes(Column(m, 1));
	result.off = SwapAxes(Column(m, 3)) * _unitsPerMetre;
	return result;
}

// The inverse of Coords::AimedMatrix: a camera or light looks along Blender's -Z and Cinema 4D's +Z. A scale is not kept
// (the export the other way normalises too); a mirrored one is left as it is.
cinema::Matrix CrsBuilder::AimedMatrix(const maxon::Float64* m) const
{
	cinema::Matrix result;
	result.sqmat.v1 = SwapAxes(Column(m, 0)).GetNormalized();
	result.sqmat.v2 = SwapAxes(Column(m, 1)).GetNormalized();
	result.sqmat.v3 = -SwapAxes(Column(m, 2)).GetNormalized();
	result.off = SwapAxes(Column(m, 3)) * _unitsPerMetre;
	return result;
}

// The inverse of Coords::RawMatrix for a Volume Loader whose file unit is a metre: Cinema 4D negates the file's Z.
cinema::Matrix CrsBuilder::VolumeMatrix(const maxon::Float64* m) const
{
	cinema::Matrix result;
	result.sqmat.v1 = SwapAxes(Column(m, 0));
	result.sqmat.v2 = SwapAxes(Column(m, 1));
	result.sqmat.v3 = -SwapAxes(Column(m, 2));
	result.off = SwapAxes(Column(m, 3)) * _unitsPerMetre;
	return result;
}

// ---- The hierarchy, and what objects share -------------------------------------------------------------------------

maxon::Result<void> CrsBuilder::Place(cinema::BaseObject* op, maxon::Int item, const cinema::Matrix& mg)
{
	iferr_scope;
	op->SetName(NameOf(item));
	cinema::BaseObject* parent = nullptr;
	if (Has(item, "parent"))
	{
		cinema::BaseObject** const found = _objects.FindValue(Text(item, "parent"));
		if (found)
			parent = *found;
	}
	if (parent)
	{
		cinema::BaseObject** const last = _lastChild.FindValue(parent);
		_doc->InsertObject(op, parent, last ? *last : nullptr);
		_lastChild.Insert(parent, op) iferr_return;
	}
	else
	{
		_doc->InsertObject(op, nullptr, _lastTop);
		_lastTop = op;
	}
	// The file's matrix is the world's: the local one follows from the parent's.
	op->SetMg(mg);
	_objects.Insert(Text(item, "id"), op) iferr_return;
	if (!parent && Has(item, "parent"))
	{
		LeftOut(FormatString("\"@\": its parent \"@\" is not in the file before it; it is at the top of the hierarchy.", NameOf(item), Text(item, "parent"))) iferr_return;
	}
	return maxon::OK;
}

static maxon::String SlotName(maxon::Int slot)
{
	return FormatString("Slot @", slot + 1);
}

// Whether @p above (nullptr: nothing) or an object above it hands a material to what is below it: a texture tag counts for
// everything below its object, on top of which an object's own tags lie (scene_exporter.cpp, ExtendStack).
static maxon::Bool HandsMaterialDown(cinema::BaseObject* above)
{
	for (; above; above = above->GetUp())
	{
		for (cinema::BaseTag* tag = above->GetFirstTag(); tag; tag = tag->GetNext())
		{
			if (tag->IsInstanceOf(Ttexture) && static_cast<cinema::TextureTag*>(tag)->GetMaterial())
				return true;
		}
	}
	return false;
}

// Blender's default surface: a Diffuse BSDF of 0.8, which is what Cycles renders for a slot without a material.
maxon::Result<cinema::BaseMaterial*> CrsBuilder::DefaultMaterial()
{
	iferr_scope;
	if (_defaultTried)
		return _defaultMaterial;
	_defaultTried = true;
	TranslatedMaterial translated;
	translated.name = "No Material"_s;
	const maxon::Int surface = translated.graph.Add("ShaderNodeBsdfDiffuse") iferr_return;
	translated.graph.SetInput(surface, "Color", cinema::Vector(0.8));
	const maxon::Int output = translated.graph.Add("ShaderNodeOutputMaterial") iferr_return;
	translated.graph.Link(NodeOutput { surface, "BSDF"_s }, output, "Surface") iferr_return;
	CyclesGraphOptions options;
	options.colors = _nodeColors;
	ConvertReport report;
	maxon::Result<cinema::BaseMaterial*> written = WriteCyclesMaterial(*_exporter, translated, options, report);
	if (written == maxon::FAILED || !written.GetValue())
	{
		LeftOut("Blender's default material could not be made: an object without a material takes the one of the object above it."_s) iferr_return;
		return _defaultMaterial;
	}
	_defaultMaterial = written.GetValue();
	_doc->InsertMaterial(_defaultMaterial, _lastMaterial);
	_lastMaterial = _defaultMaterial;
	Count("materials for slots without one") iferr_return;
	return _defaultMaterial;
}

// One texture tag per material slot; with several slots each restricted to the slot's polygon selection.
maxon::Result<void> CrsBuilder::AssignMaterials(cinema::BaseObject* op, maxon::Int item, maxon::Int slots)
{
	iferr_scope;
	const maxon::Int list = Member(item, "materials");
	const maxon::Bool inherits = HandsMaterialDown(op->GetUp());
	const maxon::Int count = maxon::Max(slots, _tree.Count(list));
	maxon::Int entry = _tree.First(list);
	for (maxon::Int slot = 0; slot < count; ++slot)
	{
		cinema::BaseMaterial* material = nullptr;
		if (entry != NOTOK)
		{
			if (_tree.Kind(entry) == JsonTree::KIND::TEXT)   // (null is an empty slot)
			{
				cinema::BaseMaterial** const found = _materials.FindValue(_tree.Text(entry));
				if (found)
				{
					material = *found;
				}
				else
				{
					LeftOut(FormatString("\"@\": the material of slot @ was not built; the slot has none.", NameOf(item), slot + 1)) iferr_return;
				}
			}
			entry = _tree.Next(entry);
		}
		if (!material && inherits && slot < slots)
		{
			material = DefaultMaterial() iferr_return;
		}
		if (!material)
			continue;
		cinema::TextureTag* const tag = cinema::TextureTag::Alloc();
		if (!tag)
			return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
		op->InsertTag(tag, op->GetLastTag());
		tag->SetMaterial(material);
		tag->SetParameter(ConstDescIDLevel(TEXTURETAG_PROJECTION), TEXTURETAG_PROJECTION_UVW, cinema::DESCFLAGS_SET::NONE);
		if (slots > 1)
		{
			tag->SetParameter(ConstDescIDLevel(TEXTURETAG_RESTRICTION), SlotName(slot), cinema::DESCFLAGS_SET::NONE);
		}
	}
	return maxon::OK;
}

// A field of an item's `visibility`, its parameter on the Cycles Object tag, and the value both have when nothing is said.
struct VisibilityFlag
{
	const maxon::Char* key;
	maxon::Int32 id;
	maxon::Bool fallback;
};

static const VisibilityFlag VISIBILITY_FLAGS[] =
{
	{ "camera", CYCLESOBJECT_VISIBILITY_CAMERA, true }, { "diffuse", CYCLESOBJECT_VISIBILITY_DIFFUSE, true }, { "glossy", CYCLESOBJECT_VISIBILITY_GLOSSY, true },
	{ "transmission", CYCLESOBJECT_VISIBILITY_TRANSMISSION, true }, { "volume_scatter", CYCLESOBJECT_VISIBILITY_VOLUME_SCATTER, true },
	{ "shadow", CYCLESOBJECT_VISIBILITY_SHADOW, true }, { "holdout", CYCLESOBJECT_VISIBILITY_HOLDOUT, false },
	{ "shadow_catcher", CYCLESOBJECT_VISIBILITY_SHADOW_CATCHER, false }
};

// Whether the nearest Cycles Object tag above @p op that sets the ray visibility hands it one that is not the default. That
// tag sets every flag anew for its object and all below it (scene_exporter.cpp, InheritObjectTags).
static maxon::Bool InheritsVisibility(cinema::BaseObject* op)
{
	for (cinema::BaseObject* above = op->GetUp(); above; above = above->GetUp())
	{
		const cinema::BaseTag* const tag = above->GetTag(ID_OBJECT_TAG);
		if (!tag || !GetBoolParameter(tag, CYCLESOBJECT_VISIBILITY_ENABLE, false))
			continue;
		for (const VisibilityFlag& flag : VISIBILITY_FLAGS)
		{
			if (GetBoolParameter(tag, flag.id, flag.fallback) != flag.fallback)
				return true;
		}
		return false;
	}
	return false;
}

// The item's `visibility` as a Cycles Object tag with its Visibility tab on.
maxon::Result<void> CrsBuilder::ObjectTag(cinema::BaseObject* op, maxon::Int item)
{
	iferr_scope;
	const maxon::Int visibility = Member(item, "visibility");
	if (_tree.Kind(visibility) != JsonTree::KIND::OBJECT && !InheritsVisibility(op))
		return maxon::OK;
	cinema::BaseTag* const tag = op->MakeTag(ID_OBJECT_TAG);
	if (!tag)
		return LeftOut(FormatString("\"@\": the Cycles Object tag could not be made; its ray visibility is not set.", NameOf(item)));
	tag->SetParameter(ConstDescIDLevel(CYCLESOBJECT_VISIBILITY_ENABLE), true, cinema::DESCFLAGS_SET::NONE);
	for (const VisibilityFlag& flag : VISIBILITY_FLAGS)
	{
		tag->SetParameter(CreateDescID(cinema::DescLevel(flag.id)), Switch(visibility, flag.key, flag.fallback), cinema::DESCFLAGS_SET::NONE);
	}
	if (Number(visibility, "pass_index") != 0.0)
	{
		LeftOut(FormatString("\"@\": its pass index @ has no place in Cinema 4D; the Object Index pass shows the plugin's own numbers.", NameOf(item),
			maxon::Int(Number(visibility, "pass_index")))) iferr_return;
	}
	Count("Cycles Object tags") iferr_return;
	return maxon::OK;
}

// The item's `properties` as user data of the same names, which a material's Attribute node reads (protocol.md,
// "Attributes a material reads": any other name).
maxon::Result<void> CrsBuilder::UserData(cinema::BaseObject* op, maxon::Int item)
{
	iferr_scope;
	const maxon::Int properties = Member(item, "properties");
	if (_tree.Kind(properties) != JsonTree::KIND::OBJECT)
		return maxon::OK;
	cinema::DynamicDescription* const description = op->GetDynamicDescriptionWritable();
	for (maxon::Int value = _tree.First(properties); value != NOTOK; value = _tree.Next(value))
	{
		const maxon::String& name = _tree.Key(value);
		const JsonTree::KIND kind = _tree.Kind(value);
		const maxon::Bool number = kind == JsonTree::KIND::NUMBER || kind == JsonTree::KIND::SWITCH;
		const maxon::Bool vector = kind == JsonTree::KIND::LIST && _tree.Count(value) >= 3;
		if (!description || (!number && !vector))
		{
			LeftOut(FormatString("\"@\": its property \"@\" is not carried.", NameOf(item), name)) iferr_return;
			continue;
		}
		cinema::BaseContainer settings = cinema::GetCustomDataTypeDefault(number ? cinema::DTYPE_REAL : cinema::DTYPE_VECTOR);
		settings.SetString(cinema::DESC_NAME, name);
		settings.SetString(cinema::DESC_SHORT_NAME, name);
		const cinema::DescID id = description->Alloc(settings);
		if (number)
			op->SetParameter(id, cinema::GeData(_tree.Number(value)), cinema::DESCFLAGS_SET::NONE);
		else
			op->SetParameter(id, cinema::GeData(Colour(value, cinema::Vector(0.0))), cinema::DESCFLAGS_SET::NONE);
		if (kind == JsonTree::KIND::LIST && _tree.Count(value) > 3)
		{
			LeftOut(FormatString("\"@\": the fourth number (the alpha) of its property \"@\" is not carried; user data holds three.", NameOf(item), name)) iferr_return;
		}
	}
	return maxon::OK;
}

// ---- Items ------------------------------------------------------------------------------------------------------------

maxon::Result<void> CrsBuilder::EmptyItem(maxon::Int item)
{
	iferr_scope;
	cinema::BaseObject* const op = cinema::BaseObject::Alloc(Onull);
	if (!op)
		return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
	maxon::Float64 m[16];
	cinema::Matrix mg;
	if (Matrix16(item, "matrix", m))
		mg = ObjectMatrix(m);
	Place(op, item, mg) iferr_return;
	return Count(Switch(item, "collection", false) ? "nulls for collections" : "nulls");
}

// The polygons of @p op that lie after the first @p from, each matched to the n-gon face whose points it uses, appended to
// @p polygons with the Blender corners its corners take their values from. False when one of them fits no face.
static maxon::Result<maxon::Bool> MatchNgonPolygons(cinema::PolygonObject* op, maxon::Int32 from, const maxon::Int32* cornerVerts,
	const maxon::BaseArray<CrsNgon>& ngonFaces, maxon::BaseArray<CrsPolygon>& polygons)
{
	iferr_scope;
	maxon::HashMap<maxon::Int32, maxon::BaseArray<maxon::Int32>> facesOfPoint;
	for (maxon::Int32 f = 0; f < maxon::Int32(ngonFaces.GetCount()); ++f)
	{
		for (maxon::Int32 k = 0; k < ngonFaces[f].count; ++k)
		{
			const maxon::Int32 point = cornerVerts[ngonFaces[f].first + k];
			maxon::BaseArray<maxon::Int32>* list = facesOfPoint.FindValue(point);
			if (!list)
			{
				maxon::BaseArray<maxon::Int32>& entry = facesOfPoint.InsertKey(point) iferr_return;
				list = &entry;
			}
			list->Append(f) iferr_return;
		}
	}
	const cinema::CPolygon* const made = op->GetPolygonR();
	const maxon::Int32 count = op->GetPolygonCount();
	for (maxon::Int32 i = from; i < count; ++i)
	{
		const maxon::Int32 pointsOf[4] = { made[i].a, made[i].b, made[i].c, made[i].d };
		const maxon::BaseArray<maxon::Int32>* const candidates = facesOfPoint.FindValue(pointsOf[0]);
		maxon::Bool matched = false;
		for (maxon::Int c = 0; candidates && c < candidates->GetCount() && !matched; ++c)
		{
			const CrsNgon& face = ngonFaces[(*candidates)[c]];
			CrsPolygon polygon;
			polygon.face = face.face;
			maxon::Bool all = true;
			for (maxon::Int k = 0; k < 4 && all; ++k)
			{
				maxon::Int32 corner = NOTOK;
				for (maxon::Int32 j = 0; j < face.count && corner == NOTOK; ++j)
				{
					if (cornerVerts[face.first + j] == pointsOf[k])
						corner = face.first + j;
				}
				all = corner != NOTOK;
				polygon.corner[k] = corner;
			}
			if (all)
			{
				polygons.Append(polygon) iferr_return;
				matched = true;
			}
		}
		if (!matched)
			return false;
	}
	return true;
}

// Makes the faces of more than four corners n-gons of @p op, which holds the triangles and quads: Cinema 4D's modeling
// library adds each by its points (in Cinema 4D's direction, Blender's reversed) and cuts it into the polygons an n-gon is
// made of, which come after the ones that were there (docs/reference/c4d-sdk.md, "N-gons from code"). Where that fails
// the faces are fans of triangles. @p polygons gets an entry for every polygon added. Returns the number of n-gons.
maxon::Result<maxon::Int> CrsBuilder::MeshNgons(maxon::Int item, cinema::PolygonObject*& op, const maxon::Int32* cornerVerts,
	const maxon::BaseArray<CrsNgon>& ngonFaces, maxon::BaseArray<CrsPolygon>& polygons)
{
	iferr_scope;
	const maxon::Int32 plainCount = op->GetPolygonCount();
	const maxon::Int32 pointCount = op->GetPointCount();
	cinema::PolygonObject* copy = static_cast<cinema::PolygonObject*>(op->GetClone(cinema::COPYFLAGS::NONE, nullptr));
	finally
	{
		cinema::PolygonObject::Free(copy);
	};
	maxon::Bool made = false;
	if (copy)
	{
		cinema::AutoAlloc<cinema::Modeling> modeling;
		made = modeling && modeling->InitObject(copy);
		maxon::BaseArray<maxon::Int32> outline;
		for (maxon::Int f = 0; made && f < ngonFaces.GetCount(); ++f)
		{
			outline.Flush();
			for (maxon::Int32 k = 0; k < ngonFaces[f].count; ++k)
			{
				outline.Append(cornerVerts[ngonFaces[f].first + (ngonFaces[f].count - k) % ngonFaces[f].count]) iferr_return;
			}
			made = modeling->CreateNgon(copy, outline.GetFirst(), maxon::Int32(outline.GetCount())) != 0;
		}
		made = made && modeling->Commit(copy, MODELING_COMMIT_NONE);
		// Only what was added may differ: the points and the first polygons are the ones the tags are written for.
		made = made && copy->GetPointCount() == pointCount && copy->GetPolygonCount() > plainCount && copy->GetNgonCount() == maxon::Int32(ngonFaces.GetCount());
		for (maxon::Int32 i = 0; made && i < plainCount; ++i)
		{
			const cinema::CPolygon& a = copy->GetPolygonR()[i];
			const cinema::CPolygon& b = op->GetPolygonR()[i];
			made = a.a == b.a && a.b == b.b && a.c == b.c && a.d == b.d;
		}
		if (made)
		{
			const maxon::Int before = polygons.GetCount();
			made = MatchNgonPolygons(copy, plainCount, cornerVerts, ngonFaces, polygons) iferr_return;
			if (!made)
			{
				polygons.Resize(before) iferr_return;
			}
		}
	}
	if (made)
	{
		cinema::PolygonObject::Free(op);
		op = copy;
		copy = nullptr;
		return ngonFaces.GetCount();
	}

	// Fans of triangles instead.
	const maxon::Int32 first = maxon::Int32(polygons.GetCount());
	for (const CrsNgon& face : ngonFaces)
	{
		for (maxon::Int32 k = 1; k + 1 < face.count; ++k)
		{
			polygons.Append(CrsPolygon { { face.first, face.first + k + 1, face.first + k, face.first + k }, face.face }) iferr_return;
		}
	}
	if (!op->ResizeObject(pointCount, maxon::Int32(polygons.GetCount())))
		return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
	cinema::CPolygon* const out = op->GetPolygonW();
	for (maxon::Int32 i = first; i < maxon::Int32(polygons.GetCount()); ++i)
	{
		const CrsPolygon& p = polygons[i];
		out[i] = cinema::CPolygon(cornerVerts[p.corner[0]], cornerVerts[p.corner[1]], cornerVerts[p.corner[2]], cornerVerts[p.corner[3]]);
	}
	LeftOut(FormatString("The mesh \"@\": its @ faces of more than four corners could not be made n-gons; they are triangles.", Text(item, "id"), ngonFaces.GetCount())) iferr_return;
	return 0;
}

// The most material slots a mesh of the file is taken to have. Blender counts an object's slots in 16 bits, so a larger
// number is not one Blender wrote, and without a bound a damaged file could ask for a selection tag per slot without end.
static const maxon::Float64 SLOTS_MAXIMUM = 32767.0;

maxon::Result<void> CrsBuilder::MeshItem(maxon::Int item)
{
	iferr_scope;
	// (A second mesh in the place of the first would leave the objects built of the first as its Instances.)
	if (_meshes.FindValue(Text(item, "id")))
		return LeftOut(FormatString("The mesh \"@\" is in the file more than once; the first one is built.", Text(item, "id")));
	maxon::Int pointFloats = 0, cornerCount = 0, faceCount = 0;
	const maxon::Float32* const points = Blob<maxon::Float32>(item, "points", pointFloats);
	const maxon::Int32* const cornerVerts = Blob<maxon::Int32>(item, "corner_verts", cornerCount);
	const maxon::Int32* const sizes = Blob<maxon::Int32>(item, "face_sizes", faceCount);
	if (!points || !cornerVerts || !sizes)
		return LeftOut(FormatString("The mesh \"@\" has no points or no faces in the file; what shows it is a null.", Text(item, "id")));
	const maxon::Int pointCount = pointFloats / 3;

	// Triangles and quads as they are; faces of more corners are kept apart and made n-gons below.
	maxon::BaseArray<CrsPolygon> polygons;
	maxon::BaseArray<CrsNgon> ngonFaces;
	maxon::Int at = 0;
	maxon::Int broken = 0;
	for (maxon::Int f = 0; f < faceCount; ++f)
	{
		const maxon::Int32 n = sizes[f];
		// A size below zero, or one that reaches past the corners the file has: where the faces after it begin is not
		// known any more, so they are left out with it. (Tested before the offset moves: a negative size must never
		// take it below zero, where the next face would read in front of the corners.)
		if (n < 0 || n > cornerCount - at)
		{
			broken += faceCount - f;
			break;
		}
		const maxon::Int32 c0 = maxon::Int32(at);
		at += n;
		if (n < 3)
		{
			++broken;
			continue;
		}
		maxon::Bool inRange = true;
		for (maxon::Int32 k = 0; k < n; ++k)
			inRange = inRange && cornerVerts[c0 + k] >= 0 && cornerVerts[c0 + k] < pointCount;
		if (!inRange)
		{
			++broken;
			continue;
		}
		if (n == 3)
		{
			polygons.Append(CrsPolygon { { c0, c0 + 2, c0 + 1, c0 + 1 }, maxon::Int32(f) }) iferr_return;
		}
		else if (n == 4)
		{
			polygons.Append(CrsPolygon { { c0, c0 + 3, c0 + 2, c0 + 1 }, maxon::Int32(f) }) iferr_return;
		}
		else
		{
			ngonFaces.Append(CrsNgon { c0, n, maxon::Int32(f) }) iferr_return;
		}
	}
	if (broken)
	{
		LeftOut(FormatString("The mesh \"@\": @ faces name points the mesh does not have, or have fewer than three corners; they are left out.", Text(item, "id"), broken)) iferr_return;
	}

	const maxon::Int32 plainCount = maxon::Int32(polygons.GetCount());
	cinema::PolygonObject* op = cinema::PolygonObject::Alloc(maxon::Int32(pointCount), plainCount);
	if (!op)
		return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
	finally
	{
		cinema::PolygonObject::Free(op);
	};
	cinema::Vector* const outPoints = op->GetPointW();
	for (maxon::Int i = 0; i < pointCount; ++i)
		outPoints[i] = Point(points + i * 3);
	cinema::CPolygon* const outPolygons = op->GetPolygonW();
	for (maxon::Int32 i = 0; i < plainCount; ++i)
	{
		const CrsPolygon& p = polygons[i];
		outPolygons[i] = cinema::CPolygon(cornerVerts[p.corner[0]], cornerVerts[p.corner[1]], cornerVerts[p.corner[2]], cornerVerts[p.corner[3]]);
	}
	maxon::Int ngons = 0;
	if (!ngonFaces.IsEmpty())
	{
		ngons = MeshNgons(item, op, cornerVerts, ngonFaces, polygons) iferr_return;
	}
	maxon::BaseArray<maxon::Int32> corners;      // four Blender corners per polygon
	maxon::BaseArray<maxon::Int32> faces;        // the Blender face per polygon
	corners.EnsureCapacity(polygons.GetCount() * 4) iferr_return;
	faces.EnsureCapacity(polygons.GetCount()) iferr_return;
	for (const CrsPolygon& p : polygons)
	{
		for (maxon::Int k = 0; k < 4; ++k)
		{
			corners.Append(p.corner[k]) iferr_return;
		}
		faces.Append(p.face) iferr_return;
	}

	MeshTags(item, op, corners, faces, pointCount, cornerCount) iferr_return;
	op->Message(MSG_UPDATE);

	CrsMeshTemplate made;
	made.op = op;
	made.slots = maxon::Int(maxon::ClampValue(Number(item, "slots", 1.0), 1.0, SLOTS_MAXIMUM));
	_meshes.Insert(Text(item, "id"), made) iferr_return;
	op = nullptr;
	Count("n-gons", ngons) iferr_return;
	return maxon::OK;
}

// Everything bound to the mesh as tags: UV maps, colours, floats, normals, and a polygon selection per material slot.
maxon::Result<void> CrsBuilder::MeshTags(maxon::Int item, cinema::PolygonObject* op, const maxon::BaseArray<maxon::Int32>& corners,
	const maxon::BaseArray<maxon::Int32>& faces, maxon::Int pointCount, maxon::Int cornerCount)
{
	iferr_scope;
	const maxon::Int32 polygonCount = maxon::Int32(faces.GetCount());
	const maxon::String meshName = Text(item, "id");

	// UV maps: a UVW tag each, by name; V turned (Blender's v = 0 is the bottom of the picture). The map that renders is the
	// first tag, which is the one a texture tag and an Image Texture without a UV input take.
	const maxon::Int uvList = Member(item, "uvs");
	const maxon::Int uvRender = maxon::Int(Number(item, "uv_render", 0.0));
	cinema::BaseTag* lastUv = nullptr;
	maxon::Int uvIndex = 0;
	for (maxon::Int uv = _tree.First(uvList); uv != NOTOK; uv = _tree.Next(uv), ++uvIndex)
	{
		maxon::Int floats = 0;
		const maxon::Float32* const data = BlobOf<maxon::Float32>(item, _tree.Member(uv, "data"_s), floats);
		if (!data || floats < cornerCount * 2)
		{
			LeftOut(FormatString("The mesh \"@\": the UV map \"@\" has no data for every face corner; it is left out.", meshName, _tree.Text(_tree.Member(uv, "name"_s)))) iferr_return;
			continue;
		}
		cinema::UVWTag* const tag = cinema::UVWTag::Alloc(polygonCount);
		if (!tag)
			return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
		cinema::UVWHandle handle = tag->GetDataAddressW();
		for (maxon::Int32 i = 0; i < polygonCount; ++i)
		{
			cinema::UVWStruct uvw;
			cinema::Vector* const out[4] = { &uvw.a, &uvw.b, &uvw.c, &uvw.d };
			for (maxon::Int k = 0; k < 4; ++k)
			{
				const maxon::Int32 c = corners[i * 4 + k];
				*out[k] = cinema::Vector(data[c * 2], 1.0 - data[c * 2 + 1], 0.0);
			}
			cinema::UVWTag::Set(handle, i, uvw);
		}
		tag->SetName(_tree.Text(_tree.Member(uv, "name"_s)));
		if (uvIndex == uvRender && uvIndex != 0)
		{
			op->InsertTag(tag, nullptr);     // first
		}
		else
		{
			op->InsertTag(tag, lastUv);
			lastUv = tag;
		}
		if (!lastUv)
			lastUv = tag;
		Count("UV maps") iferr_return;
	}

	// Colour attributes: a Vertex Color tag each, per point or per polygon corner.
	const maxon::Int colorList = Member(item, "colors");
	for (maxon::Int color = _tree.First(colorList); color != NOTOK; color = _tree.Next(color))
	{
		maxon::Int floats = 0;
		const maxon::Float32* const data = BlobOf<maxon::Float32>(item, _tree.Member(color, "data"_s), floats);
		const maxon::Bool perPoint = _tree.Text(_tree.Member(color, "domain"_s)) != "CORNER"_s;
		if (!data || floats < (perPoint ? pointCount : cornerCount) * 4)
		{
			LeftOut(FormatString("The mesh \"@\": the colour attribute \"@\" has no data for every element; it is left out.", meshName, _tree.Text(_tree.Member(color, "name"_s)))) iferr_return;
			continue;
		}
		cinema::VertexColorTag* const tag = cinema::VertexColorTag::Alloc(maxon::Int32(pointCount));
		if (!tag)
			return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
		tag->SetName(_tree.Text(_tree.Member(color, "name"_s)));
		op->InsertTag(tag, op->GetLastTag());
		if (!perPoint && !tag->SetPerPointMode(false))
		{
			// Still a value per point: the values per corner below would not fit its data.
			cinema::VertexColorTag* unused = tag;
			tag->Remove();
			cinema::VertexColorTag::Free(unused);
			LeftOut(FormatString("The mesh \"@\": a Vertex Color tag did not take the colour attribute \"@\" per face corner; it is left out.", meshName,
				_tree.Text(_tree.Member(color, "name"_s)))) iferr_return;
			continue;
		}
		cinema::VertexColorHandle handle = tag->GetDataAddressW();
		if (perPoint)
		{
			for (maxon::Int32 i = 0; i < maxon::Int32(pointCount); ++i)
				cinema::VertexColorTag::Set(handle, nullptr, nullptr, i, maxon::ColorA32(data[i * 4], data[i * 4 + 1], data[i * 4 + 2], data[i * 4 + 3]));
		}
		else
		{
			for (maxon::Int32 i = 0; i < polygonCount; ++i)
			{
				cinema::VertexColorStruct values;
				maxon::ColorA32* const out[4] = { &values.a, &values.b, &values.c, &values.d };
				for (maxon::Int k = 0; k < 4; ++k)
				{
					const maxon::Int32 c = corners[i * 4 + k];
					*out[k] = maxon::ColorA32(data[c * 4], data[c * 4 + 1], data[c * 4 + 2], data[c * 4 + 3]);
				}
				cinema::VertexColorTag::Set(handle, i, values);
			}
		}
		Count("vertex colours") iferr_return;
	}

	// Float attributes on points: a Vertex Map each.
	const maxon::Int floatList = Member(item, "floats");
	for (maxon::Int entry = _tree.First(floatList); entry != NOTOK; entry = _tree.Next(entry))
	{
		maxon::Int count = 0;
		const maxon::Float32* const data = BlobOf<maxon::Float32>(item, _tree.Member(entry, "data"_s), count);
		if (!data || count < pointCount)
		{
			LeftOut(FormatString("The mesh \"@\": the attribute \"@\" has no value for every point; it is left out.", meshName, _tree.Text(_tree.Member(entry, "name"_s)))) iferr_return;
			continue;
		}
		cinema::VariableTag* const tag = cinema::VariableTag::Alloc(Tvertexmap, maxon::Int32(pointCount));
		if (!tag)
			return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
		maxon::Float32* const out = static_cast<cinema::VertexMapTag*>(tag)->GetDataAddressW();
		if (out)
			maxon::MemCopyType(out, data, pointCount);
		tag->SetName(_tree.Text(_tree.Member(entry, "name"_s)));
		op->InsertTag(tag, op->GetLastTag());
		Count("vertex maps") iferr_return;
	}

	// Corner normals: a Normal tag, with a Phong tag without an angle limit beside it; `smooth` alone: the Phong tag.
	maxon::Int normalFloats = 0;
	const maxon::Float32* normals = Blob<maxon::Float32>(item, "normals", normalFloats);
	if (normals && normalFloats < cornerCount * 3)
		normals = nullptr;
	if (normals || Switch(item, "smooth", false))
	{
		cinema::BaseTag* const phong = cinema::BaseTag::Alloc(Tphong);
		if (!phong)
			return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
		op->InsertTag(phong, op->GetLastTag());
		phong->SetParameter(ConstDescIDLevel(PHONGTAG_PHONG_ANGLELIMIT), false, cinema::DESCFLAGS_SET::NONE);
	}
	if (normals)
	{
		cinema::NormalTag* const tag = cinema::NormalTag::Alloc(polygonCount);
		if (!tag)
			return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
		cinema::NormalHandle handle = tag->GetDataAddressW();
		for (maxon::Int32 i = 0; i < polygonCount; ++i)
		{
			cinema::NormalStruct values;
			cinema::Vector* const out[4] = { &values.a, &values.b, &values.c, &values.d };
			for (maxon::Int k = 0; k < 4; ++k)
			{
				const maxon::Int32 c = corners[i * 4 + k];
				*out[k] = cinema::Vector(normals[c * 3], normals[c * 3 + 2], normals[c * 3 + 1]);
			}
			cinema::NormalTag::Set(handle, i, values);
		}
		op->InsertTag(tag, op->GetLastTag());
	}

	// Material slots: with several, a polygon selection per slot ("Slot 1", ...), which the objects' texture tags name.
	const maxon::Int slots = maxon::Int(maxon::ClampValue(Number(item, "slots", 1.0), 1.0, SLOTS_MAXIMUM));
	maxon::Int indexCount = 0;
	const maxon::Int32* const indices = Blob<maxon::Int32>(item, "material_indices", indexCount);
	maxon::BaseArray<cinema::BaseSelect*> selections;
	for (maxon::Int slot = 0; slots > 1 && slot < slots; ++slot)
	{
		cinema::SelectionTag* const tag = cinema::SelectionTag::Alloc(Tpolygonselection);
		if (!tag)
			return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
		tag->SetName(SlotName(slot));
		op->InsertTag(tag, op->GetLastTag());
		selections.Append(tag->GetWritableBaseSelect()) iferr_return;
	}
	for (maxon::Int32 i = 0; selections.IsPopulated() && i < polygonCount; ++i)
	{
		const maxon::Int32 index = indices && faces[i] < indexCount ? indices[faces[i]] : 0;
		if (index >= 0 && index < selections.GetCount() && selections[index])
			selections[index]->Select(i);
	}
	return maxon::OK;
}

maxon::Result<void> CrsBuilder::ObjectItem(maxon::Int item)
{
	iferr_scope;
	maxon::Float64 m[16];
	if (!Matrix16(item, "matrix", m))
		return LeftOut(FormatString("\"@\" has no matrix in the file; it is left out.", NameOf(item)));
	const maxon::String meshId = Text(item, "mesh");
	const CrsMeshTemplate* const mesh = _meshes.FindValue(meshId);
	if (!mesh)
	{
		cinema::BaseObject* const empty = cinema::BaseObject::Alloc(Onull);
		if (!empty)
			return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
		Place(empty, item, ObjectMatrix(m)) iferr_return;
		LeftOut(FormatString("\"@\": its mesh is not in the file; it is a null.", NameOf(item))) iferr_return;
		return Count("nulls");
	}
	// A second object of one mesh with the same materials is an Instance of the first (Blender's linked duplicates), unless
	// the first has objects below it, which an Instance would show too. Nor is an object with
	// an empty slot one where an object above it would hand the Instance its material.
	const maxon::String materials = _tree.Source(Member(item, "materials"));
	const CrsFirstObject* const first = _firstOfMesh.FindValue(meshId);
	maxon::Bool emptySlot = _tree.Count(Member(item, "materials")) < mesh->slots;
	for (maxon::Int entry = _tree.First(Member(item, "materials")); entry != NOTOK; entry = _tree.Next(entry))
		emptySlot = emptySlot || !_materials.FindValue(_tree.Text(entry));
	cinema::BaseObject** const parent = _objects.FindValue(Text(item, "parent"));
	const maxon::Bool takesParents = emptySlot && parent && HandsMaterialDown(*parent);
	if (first && first->materials == materials && !takesParents && !_parents.Contains(first->id) && !Has(item, "visibility") && !Has(item, "properties"))
	{
		cinema::BaseObject* const instance = cinema::BaseObject::Alloc(Oinstance);
		if (!instance)
			return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
		Place(instance, item, ObjectMatrix(m)) iferr_return;
		ObjectTag(instance, item) iferr_return;
		cinema::GeData link;
		link.SetBaseList2D(first->op);
		instance->SetParameter(ConstDescIDLevel(INSTANCEOBJECT_LINK), link, cinema::DESCFLAGS_SET::NONE);
		return Count("instances");
	}
	cinema::BaseObject* const op = static_cast<cinema::BaseObject*>(mesh->op->GetClone(cinema::COPYFLAGS::NONE, nullptr));
	if (!op)
		return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
	Place(op, item, ObjectMatrix(m)) iferr_return;
	AssignMaterials(op, item, mesh->slots) iferr_return;
	ObjectTag(op, item) iferr_return;
	UserData(op, item) iferr_return;
	// (An Instance shows the first object's own visibility and user data as well: one that has either is not a first.)
	if (!first && !Has(item, "visibility") && !Has(item, "properties"))
	{
		CrsFirstObject entry;
		entry.op = op;
		entry.id = Text(item, "id");
		entry.materials = materials;
		_firstOfMesh.Insert(meshId, std::move(entry)) iferr_return;
	}
	return Count("polygon objects");
}

// Many copies: a Null with the item's name that holds the mesh at the first copy's place and, for the others, one Instance
// object in Multi-Instance mode with a matrix per copy. The mesh is the first copy and not a hidden original, because the
// scene export leaves out what a switched-off object shows, its instances too (docs/architecture.md, decision 68).
maxon::Result<void> CrsBuilder::InstancerItem(maxon::Int item)
{
	iferr_scope;
	if (Has(item, "parts"))
		return LeftOut(FormatString("The instances \"@\" show several meshes joined (`parts`), which a file of Blender's does not write; they are left out.", NameOf(item)));
	const CrsMeshTemplate* const mesh = _meshes.FindValue(Text(item, "mesh"));
	maxon::Int floats = 0;
	const maxon::Float32* const matrices = Blob<maxon::Float32>(item, "matrices", floats);
	const maxon::Int copies = floats / 16;
	if (!mesh || !matrices || copies < 1)
		return LeftOut(FormatString("The instances \"@\" have no mesh or no matrices in the file; they are left out.", NameOf(item)));
	const auto copyMatrix = [this, matrices](maxon::Int index) -> cinema::Matrix
	{
		maxon::Float64 m[16];
		for (maxon::Int k = 0; k < 16; ++k)
			m[k] = matrices[index * 16 + k];
		return ObjectMatrix(m);
	};

	cinema::BaseObject* const holder = cinema::BaseObject::Alloc(Onull);
	if (!holder)
		return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
	Place(holder, item, cinema::Matrix()) iferr_return;
	cinema::BaseObject* const first = static_cast<cinema::BaseObject*>(mesh->op->GetClone(cinema::COPYFLAGS::NONE, nullptr));
	if (!first)
		return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
	first->SetName(NameOf(item));
	_doc->InsertObject(first, holder, nullptr);
	first->SetMg(copyMatrix(0));
	AssignMaterials(first, item, mesh->slots) iferr_return;
	ObjectTag(holder, item) iferr_return;
	UserData(first, item) iferr_return;
	Count("instanced objects") iferr_return;
	if (copies > 1)
	{
		cinema::InstanceObject* const instance = static_cast<cinema::InstanceObject*>(cinema::BaseObject::Alloc(Oinstance));
		if (!instance)
			return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
		instance->SetName(NameOf(item) + " copies"_s);
		_doc->InsertObject(instance, holder, first);
		instance->SetMg(cinema::Matrix());
		instance->SetParameter(ConstDescIDLevel(INSTANCEOBJECT_RENDERINSTANCE_MODE), INSTANCEOBJECT_RENDERINSTANCE_MODE_MULTIINSTANCE, cinema::DESCFLAGS_SET::NONE);
		instance->SetReferenceObject(first) iferr_return;
		maxon::BaseArray<cinema::Matrix> placed;
		placed.EnsureCapacity(copies - 1) iferr_return;
		for (maxon::Int i = 1; i < copies; ++i)
		{
			placed.Append(copyMatrix(i)) iferr_return;
		}
		instance->SetInstanceMatrices(placed) iferr_return;
		Count("multi-instances") iferr_return;
		Count("copies in them", copies - 1) iferr_return;
	}
	if (Has(item, "colors") || _tree.Count(Member(item, "floats")) > 0 || _tree.Count(Member(item, "attributes")) > 0)
	{
		LeftOut(FormatString("The instances \"@\": the colours and numbers each copy carries for a material (their attributes) are not carried.", NameOf(item))) iferr_return;
	}
	return maxon::OK;
}

maxon::Result<void> CrsBuilder::VolumeItem(maxon::Int item)
{
	iferr_scope;
	maxon::Float64 m[16];
	if (!Matrix16(item, "matrix", m))
		return LeftOut(FormatString("The volume \"@\" has no matrix in the file; it is left out.", NameOf(item)));
	cinema::BaseObject* const op = cinema::BaseObject::Alloc(Ovolumeloader);
	if (!op)
		return LeftOut(FormatString("The volume \"@\": a Volume Loader could not be made; it is left out.", NameOf(item)));
	Place(op, item, VolumeMatrix(m)) iferr_return;
	ObjectTag(op, item) iferr_return;
	const maxon::String path = ResolvePath(Text(item, "path"));
	op->SetParameter(ConstDescIDLevel(ID_VOLUMESEQUENCE_PATH), cinema::Filename(path), cinema::DESCFLAGS_SET::NONE);
	// One unit of the file is a metre, as Blender reads it.
	cinema::UnitScaleData* unit = cinema::UnitScaleData::Alloc();
	if (unit)
	{
		unit->SetUnitScale(1.0, cinema::DOCUMENT_UNIT::M);
		op->SetParameter(ConstDescIDLevel(ID_VOLUMESEQUENCE_UNIT_SCALE), cinema::GeData(*unit, CUSTOMDATATYPE_UNITSCALE), cinema::DESCFLAGS_SET::NONE);
		cinema::UnitScaleData::Free(unit);
	}
	if (!cinema::GeFExist(cinema::Filename(path), false))
	{
		LeftOut(FormatString("The volume \"@\": its file @ is not there; the Volume Loader names it all the same.", NameOf(item), path)) iferr_return;
	}
	if (_tree.Count(Member(item, "materials")) > 0 && _tree.Kind(_tree.First(Member(item, "materials"))) == JsonTree::KIND::TEXT)
	{
		AssignMaterials(op, item, 1) iferr_return;
	}
	else
	{
		// Without a material Blender renders a volume with its default volume shader (a Principled Volume as it is added:
		// density 1, grey 0.5), which the Cycles Object tag's Volume tab holds at its defaults.
		cinema::BaseTag* const own = op->GetTag(ID_OBJECT_TAG);
		cinema::BaseTag* const tag = own ? own : op->MakeTag(ID_OBJECT_TAG);
		if (tag)
			tag->SetParameter(ConstDescIDLevel(CYCLESOBJECT_VOLUME_ENABLE), true, cinema::DESCFLAGS_SET::NONE);
		if (HandsMaterialDown(op->GetUp()))
		{
			LeftOut(FormatString("The volume \"@\" has no material and hangs below an object that has one: Blender renders it with its default volume, here it takes the "
				"material of the object above it.", NameOf(item))) iferr_return;
		}
	}
	return Count("Volume Loaders");
}

// Hair: the curves are the guides of a Hair object that grows one hair per guide; their width at root and tip is its Hair
// material's, the material that shades them the object's texture tag (as the scene export reads a Hair object).
maxon::Result<void> CrsBuilder::CurvesItem(maxon::Int item)
{
	iferr_scope;
	maxon::Float64 m[16];
	maxon::Int floats = 0;
	const maxon::Float32* const points = Blob<maxon::Float32>(item, "points", floats);
	const maxon::Int perCurve = maxon::Int(Number(item, "points_per_curve"));
	// (Divided, not multiplied: a huge points_per_curve times three would wrap around and pass.)
	if (!Matrix16(item, "matrix", m) || !points || perCurve < 2 || perCurve > floats / 3)
		return LeftOut(FormatString("The curves \"@\" have no matrix or no points in the file; they are left out.", NameOf(item)));
	const maxon::Int count = floats / 3 / perCurve;
	cinema::HairObject* const hair = cinema::HairObject::Alloc();
	if (!hair)
		return LeftOut(FormatString("The curves \"@\": a Hair object could not be made; they are left out.", NameOf(item)));
	// A Hair object's guides are kept in the world's axes whatever its own place (the hairs of one placed elsewhere did not
	// render where its matrix put them): the object stays at the origin and the points are put into the world here.
	Place(hair, item, cinema::Matrix()) iferr_return;
	const cinema::Matrix toWorld = ObjectMatrix(m);
	cinema::HairGuides* guides = cinema::HairGuides::Alloc(maxon::Int32(count), maxon::Int32(perCurve - 1));
	if (!guides)
		return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
	// As the SDK's hair generator example does: locked, the guides handed over (not cloned), then filled.
	hair->Lock(_doc, nullptr, false, 0);
	const maxon::Bool taken = hair->SetGuides(guides, false);
	if (taken)
	{
		cinema::Vector* const out = guides->GetPoints();
		for (maxon::Int i = 0; out && i < count * perCurve; ++i)
			out[i] = toWorld * Point(points + i * 3);
	}
	hair->Unlock();
	if (!taken)
	{
		cinema::HairGuides::Free(guides);
		return LeftOut(FormatString("The curves \"@\": the Hair object did not take the guides; it is empty.", NameOf(item)));
	}
	// As many hairs as guides, with the guides' segments; the root placement stays "Auto" (with the hair-guide placement
	// every hair began at the origin, measured).
	hair->SetParameter(ConstDescIDLevel(HAIRSTYLE_HAIR_COUNT), maxon::Int32(count), cinema::DESCFLAGS_SET::NONE);
	hair->SetParameter(ConstDescIDLevel(HAIRSTYLE_HAIR_SEGMENTS), maxon::Int32(perCurve - 1), cinema::DESCFLAGS_SET::NONE);

	// The width: the Hair material's thickness at the root and at the tip (document units, whole widths), from the first
	// curve's first and last radius; radii that differ from curve to curve are not carried.
	maxon::Int radiusCount = 0;
	const maxon::Float32* const radii = Blob<maxon::Float32>(item, "radii", radiusCount);
	if (radii && radiusCount >= count * perCurve)
	{
		cinema::BaseMaterial* const material = cinema::BaseMaterial::Alloc(Mhair);
		cinema::BaseTag* const tag = material ? hair->MakeTag(Thairmaterial) : nullptr;
		if (material && tag)
		{
			material->SetName(NameOf(item));
			_doc->InsertMaterial(material, _lastMaterial);
			_lastMaterial = material;
			material->SetParameter(ConstDescIDLevel(HAIRMATERIAL_USE_THICKNESS), true, cinema::DESCFLAGS_SET::NONE);
			material->SetParameter(ConstDescIDLevel(HAIRMATERIAL_THICKNESS_ROOT), maxon::Float64(radii[0]) * 2.0 * _unitsPerMetre, cinema::DESCFLAGS_SET::NONE);
			material->SetParameter(ConstDescIDLevel(HAIRMATERIAL_THICKNESS_TIP), maxon::Float64(radii[perCurve - 1]) * 2.0 * _unitsPerMetre, cinema::DESCFLAGS_SET::NONE);
			cinema::GeData link;
			link.SetBaseList2D(material);
			tag->SetParameter(ConstDescIDLevel(HAIRMATERIAL_TAG_LINK), link, cinema::DESCFLAGS_SET::NONE);
			Count("Hair materials (the curves' width)") iferr_return;
		}
		else
		{
			cinema::BaseMaterial* unused = material;
			cinema::BaseMaterial::Free(unused);
		}
		maxon::Bool varied = false;
		for (maxon::Int i = 0; i < count * perCurve && !varied; ++i)
		{
			const maxon::Int k = i % perCurve;
			const maxon::Float64 expected = maxon::Float64(radii[0]) + (maxon::Float64(radii[perCurve - 1]) - maxon::Float64(radii[0])) * maxon::Float64(k) / maxon::Float64(perCurve - 1);
			varied = maxon::Abs(maxon::Float64(radii[i]) - expected) > 1e-5 + 0.01 * expected;
		}
		if (varied)
		{
			LeftOut(FormatString("The curves \"@\": their radii differ from curve to curve or do not run evenly from root to tip; every hair has the first curve's root and tip width.", NameOf(item))) iferr_return;
		}
	}
	AssignMaterials(hair, item, 1) iferr_return;
	ObjectTag(hair, item) iferr_return;
	Count("Hair objects") iferr_return;
	return Count("guides in them", count);
}

maxon::Result<void> CrsBuilder::PointCloudItem(maxon::Int item)
{
	iferr_scope;
	maxon::Float64 m[16];
	maxon::Int floats = 0;
	const maxon::Float32* const points = Blob<maxon::Float32>(item, "points", floats);
	if (!Matrix16(item, "matrix", m) || !points)
		return LeftOut(FormatString("The points \"@\" have no matrix or no points in the file; they are left out.", NameOf(item)));
	const maxon::Int count = floats / 3;
	cinema::PolygonObject* const op = cinema::PolygonObject::Alloc(maxon::Int32(count), 0);
	if (!op)
		return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
	Place(op, item, ObjectMatrix(m)) iferr_return;
	cinema::Vector* const out = op->GetPointW();
	for (maxon::Int i = 0; out && i < count; ++i)
		out[i] = Point(points + i * 3);
	// The radii as a Vertex Map named "radius" (metres), so that they are not lost.
	maxon::Int radiusCount = 0;
	const maxon::Float32* const radii = Blob<maxon::Float32>(item, "radii", radiusCount);
	if (radii && radiusCount >= count && count > 0)
	{
		cinema::VariableTag* const tag = cinema::VariableTag::Alloc(Tvertexmap, maxon::Int32(count));
		if (tag)
		{
			maxon::Float32* const values = static_cast<cinema::VertexMapTag*>(tag)->GetDataAddressW();
			if (values)
				maxon::MemCopyType(values, radii, count);
			tag->SetName("radius"_s);
			op->InsertTag(tag, op->GetLastTag());
		}
	}
	op->Message(MSG_UPDATE);
	LeftOut(FormatString("The points \"@\" (@ of them) are a Polygon Object of points only: Cinema 4D has no object that renders bare points as spheres, so they render "
		"nothing until they feed a generator (a Cloner or a Cycles Scatter in Object mode); their radii are the Vertex Map \"radius\", in metres; their colours and "
		"attributes are left out.", NameOf(item), count)) iferr_return;
	return Count("point objects");
}

// ---- The whole file ------------------------------------------------------------------------------------------------------

maxon::Result<void> CrsBuilder::Build()
{
	iferr_scope;
	// (Until the header is known to be one, an error is the file's: the command line has an exit code of its own for it.)
	_result.unreadable = true;
	_tree.Parse(_file.header) iferr_return;
	if (_tree.Kind(0) != JsonTree::KIND::OBJECT || Text(0, "op") != "scene_file"_s)
		return maxon::IllegalArgumentError(MAXON_SOURCE_LOCATION, "the file's header is not that of a Cycles Render Scene (its \"op\" is not \"scene_file\")"_s);
	_result.unreadable = false;

	const maxon::Float64 metresPerUnit = Coords::FromDocument(_doc).GetScale();
	_unitsPerMetre = metresPerUnit > 0.0 ? 1.0 / metresPerUnit : 100.0;
	const maxon::Int render = Member(0, "render");
	// Within Blender's own limits: 65536 pixels, and pixels up to 200 times as wide as high or as high as wide.
	_width = IntIn(render, "width", 0, 65536, 0);
	_height = IntIn(render, "height", 0, 65536, 0);
	_pixelAspect = Number(render, "pixel_aspect", 1.0);
	if (!(_pixelAspect >= 1.0 / 200.0 && _pixelAspect <= 200.0))
	{
		LeftOut("The file's pixel aspect is not one Blender has; the picture has square pixels."_s) iferr_return;
		_pixelAspect = 1.0;
	}

	// The document's colours first: the material exporter reads them once, and a picture's colour space is chosen by them.
	if (_ownDocument)
	{
		ColourManagement(Member(0, "settings")) iferr_return;
	}
	_exporter = NewObj(MaterialExporter, _writer, _doc) iferr_return;

	const maxon::Int report = Member(0, "report");
	for (maxon::Int sentence = _tree.First(report); sentence != NOTOK; sentence = _tree.Next(sentence))
	{
		_result.report.Append(_tree.Text(sentence)) iferr_return;
	}

	const maxon::Int items = Member(0, "items");
	for (maxon::Int item = _tree.First(items); item != NOTOK; item = _tree.Next(item))
	{
		if (Has(item, "parent"))
		{
			_parents.Insert(Text(item, "parent")) iferr_return;
		}
	}
	for (maxon::Int item = _tree.First(items); item != NOTOK; item = _tree.Next(item))
	{
		if (_cancel && _cancel->TestBreak())
			return maxon::OperationCancelledError(MAXON_SOURCE_LOCATION);
		const maxon::String kind = Text(item, "kind");
		if (kind == "image"_s)
		{
			_images.Insert(Text(item, "id"), item) iferr_return;
		}
		else if (kind == "mesh"_s)
		{
			MeshItem(item) iferr_return;
		}
		else if (kind == "object"_s)
		{
			ObjectItem(item) iferr_return;
		}
		else if (kind == "empty"_s)
		{
			EmptyItem(item) iferr_return;
		}
		else if (kind == "instancer"_s)
		{
			InstancerItem(item) iferr_return;
		}
		else if (kind == "light"_s)
		{
			LightItem(item) iferr_return;
		}
		else if (kind == "camera"_s)
		{
			CameraItem(item) iferr_return;
		}
		else if (kind == "volume"_s)
		{
			VolumeItem(item) iferr_return;
		}
		else if (kind == "curves"_s)
		{
			CurvesItem(item) iferr_return;
		}
		else if (kind == "pointcloud"_s)
		{
			PointCloudItem(item) iferr_return;
		}
		else if (kind == "material"_s)
		{
			MaterialItem(item) iferr_return;
		}
		else if (kind == "world"_s)
		{
			WorldItem(item) iferr_return;
		}
		else if (kind == "trace_sets"_s)
		{
			_traceSets = item;     // names items of the whole file: built after them
		}
		else if (!_unknownKinds.Contains(kind))
		{
			_unknownKinds.Append(kind) iferr_return;
			LeftOut(FormatString("Items of the kind \"@\" are not known to this plugin; they are left out.", kind)) iferr_return;
		}
	}
	for (const CrsPendingLinking& pending : _linking)
	{
		LightLinking(pending) iferr_return;
	}
	TraceSets() iferr_return;
	if (_ownDocument)
	{
		Settings() iferr_return;
	}
	else
	{
		LeftOut("The file is added to a scene that is there: its render settings, colour management, picture size, frame rate, frame and active camera are left out, and its "
			"colours are taken as they are written."_s) iferr_return;
	}
	return maxon::OK;
}

maxon::Result<void> BuildCrsDocument(cinema::BaseDocument* doc, const CrsFile& file, CrsBuildResult& result, ColorStore* nodeColors, maxon::Bool ownDocument,
	cinema::BaseThread* cancel)
{
	iferr_scope;
	if (!doc)
		return maxon::NullptrError(MAXON_SOURCE_LOCATION);
	CrsBuilder builder(doc, file, result, nodeColors, ownDocument, cancel);
	builder.Build() iferr_return;
	return maxon::OK;
}

} // namespace cyclesrender
