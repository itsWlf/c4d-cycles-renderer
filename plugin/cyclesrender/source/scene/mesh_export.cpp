// SPDX-License-Identifier: Apache-2.0
// One polygon object as a `mesh` item and a `points` item (mesh_export.h).

#include "c4d.h"
#include "tphong.h"

#include "../sdk_compat.h"
#include "mesh_export.h"
#include "parameters.h"

namespace cyclesrender
{

// The axis swap mirrors the mesh, so each face is sent with its corners in reverse order to
// keep its front side. Corner 0 stays first. Every per-corner array uses the same order.
static const maxon::Int32 QUAD_ORDER[4] = { 0, 3, 2, 1 };
static const maxon::Int32 TRIANGLE_ORDER[3] = { 0, 2, 1 };

// Blender keeps at most this many UV maps in a mesh (its MAX_MTFACE); one more fails the whole request.
static const maxon::Int UV_MAPS_MAXIMUM = 8;

static inline const maxon::Int32* CornerOrder(const cinema::CPolygon& polygon, maxon::Int32& count)
{
	if (polygon.IsTriangle())
	{
		count = 3;
		return TRIANGLE_ORDER;
	}
	count = 4;
	return QUAD_ORDER;
}

// Frees the array CreatePhongNormals() hands out when the export leaves, on every path.
class PhongNormals
{
	MAXON_DISALLOW_COPY_AND_ASSIGN(PhongNormals);

public:
	explicit PhongNormals(const cinema::PolygonObject* op) : _normals(op->CreatePhongNormals()) { }
	~PhongNormals() { DeleteMem(_normals); }
	const cinema::Vector32* Get() const { return _normals; }

private:
	cinema::Vector32* _normals;
};

// A named array of the mesh item: {"name": ..., "domain": ..., "data": blob}.
struct NamedBlob
{
	maxon::String name;
	maxon::Int blob = NOTOK;
	maxon::Bool perCorner = false;
};

// Blender keeps UV sets, colours and other attributes of a mesh under one set of names.
static maxon::Bool IsNameFree(const maxon::String& name, const maxon::BaseArray<NamedBlob>& a, const maxon::BaseArray<NamedBlob>& b,
	const maxon::BaseArray<NamedBlob>& c)
{
	for (const maxon::BaseArray<NamedBlob>* list : { &a, &b, &c })
	{
		for (const NamedBlob& entry : *list)
		{
			if (entry.name == name)
				return false;
		}
	}
	return true;
}

static void WriteNamedBlobs(JsonWriter& json, const maxon::Char* field, const maxon::BaseArray<NamedBlob>& entries, maxon::Bool withDomain)
{
	if (entries.IsEmpty())
		return;
	json.BeginArray(field);
	for (const NamedBlob& entry : entries)
	{
		json.BeginObject();
		json.String("name", entry.name);
		if (withDomain)
			json.String("domain", entry.perCorner ? "CORNER"_s : "POINT"_s);
		json.Int("data", entry.blob);
		json.EndObject();
	}
	json.EndArray();
}

maxon::Result<maxon::Bool> ExportMesh(SceneWriter& writer, const Coords& coords, const cinema::PolygonObject* op, const maxon::String& meshId,
	const MeshMaterials& materials, const MeshMotion& motion)
{
	iferr_scope;

	const cinema::Vector* const points = op->GetPointR();
	const cinema::CPolygon* const polygons = op->GetPolygonR();
	const maxon::Int32 pointCount = op->GetPointCount();
	const maxon::Int32 polygonCount = op->GetPolygonCount();
	if (!points || !polygons || pointCount <= 0 || polygonCount <= 0)
		return false;

	maxon::Int cornerCount = 0;
	for (maxon::Int32 i = 0; i < polygonCount; ++i)
		cornerCount += polygons[i].IsTriangle() ? 3 : 4;

	// --- the mesh item: everything but positions and normals -------------------------------

	// Faces
	maxon::Int cornersBlob = 0;
	maxon::Int sizesBlob = 0;
	maxon::Int32* const outCorners = writer.AllocInts(cornerCount, cornersBlob) iferr_return;
	maxon::Int32* const outSizes = writer.AllocInts(polygonCount, sizesBlob) iferr_return;
	maxon::Int corner = 0;
	for (maxon::Int32 i = 0; i < polygonCount; ++i)
	{
		maxon::Int32 count = 0;
		const maxon::Int32* const order = CornerOrder(polygons[i], count);
		for (maxon::Int32 c = 0; c < count; ++c)
			outCorners[corner++] = polygons[i][order[c]];
		outSizes[i] = count;
	}

	maxon::Int slotsBlob = NOTOK;
	if (materials.polygonSlots)
	{
		maxon::Int32* const outSlots = writer.AllocInts(polygonCount, slotsBlob) iferr_return;
		maxon::MemCopyType(outSlots, materials.polygonSlots, polygonCount);
	}

	maxon::BaseArray<NamedBlob> uvSets;
	maxon::BaseArray<NamedBlob> floatMaps;
	maxon::BaseArray<NamedBlob> colorMaps;
	maxon::Int renderUv = NOTOK;
	maxon::Int uvSetsLeftOut = 0;
	// A tag that cannot be sent is named: what reads it (a texture, a Vertex Map shader, an attribute) misses it.
	const auto warnTag = [&writer, op](const maxon::Char* kind, const maxon::String& tagName, const maxon::Char* why)
	{
		writer.Warn(FormatString("Object \"@\": its @ tag \"@\" is not sent to Blender: @.", op->GetName(), maxon::String(kind), tagName, maxon::String(why)));
	};
	static const maxon::Char* const WRONG_COUNT = "it has no data, or not for as many points or polygons as the object has";
	static const maxon::Char* const NO_NAME = "it has no name, and materials find it by its name";
	static const maxon::Char* const NAME_TAKEN = "another tag of the object has the same name";
	for (const cinema::BaseTag* tag = op->GetFirstTag(); tag; tag = tag->GetNext())
	{
		maxon::String name = tag->GetName();
		if (tag->IsInstanceOf(Tuvw))
		{
			// Cinema 4D's V runs down from the top of the image, Blender's up from the bottom.
			const cinema::UVWTag* const uvwTag = static_cast<const cinema::UVWTag*>(tag);
			cinema::ConstUVWHandle handle = uvwTag->GetDataAddressR();
			if (!handle || uvwTag->GetDataCount() != polygonCount)
			{
				warnTag("UVW", name, WRONG_COUNT);
				continue;
			}
			// The last place is kept for the set the textures use, while that is still to come.
			const maxon::Bool renderToCome = materials.renderUv && materials.renderUv != uvwTag && renderUv == NOTOK;
			if (uvSets.GetCount() >= UV_MAPS_MAXIMUM - (renderToCome ? 1 : 0))
			{
				++uvSetsLeftOut;
				continue;
			}
			// Several UVW tags usually carry the same name; each still becomes a set of its own.
			if (name.IsEmpty())
				name = "UVW"_s;
			const maxon::String baseName = name;
			for (maxon::Int suffix = 1; !IsNameFree(name, uvSets, floatMaps, colorMaps); ++suffix)
				name = FormatString("@.@", baseName, suffix);

			NamedBlob entry;
			entry.name = name;
			maxon::Float32* const outUvs = writer.AllocFloats(cornerCount * 2, entry.blob) iferr_return;
			corner = 0;
			for (maxon::Int32 i = 0; i < polygonCount; ++i)
			{
				cinema::UVWStruct uvw;
				cinema::UVWTag::Get(handle, i, uvw);
				maxon::Int32 count = 0;
				const maxon::Int32* const order = CornerOrder(polygons[i], count);
				for (maxon::Int32 c = 0; c < count; ++c, ++corner)
				{
					const cinema::Vector& uv = uvw[order[c]];
					outUvs[corner * 2] = maxon::Float32(uv.x);
					outUvs[corner * 2 + 1] = maxon::Float32(1.0 - uv.y);
				}
			}
			if (uvwTag == materials.renderUv)
				renderUv = uvSets.GetCount();
			uvSets.Append(std::move(entry)) iferr_return;
		}
		else if (tag->IsInstanceOf(Tvertexmap))
		{
			// One weight per point. A material's Vertex Map shader finds it by the tag's name; of
			// two tags with one name the first is the one found.
			const cinema::VertexMapTag* const mapTag = static_cast<const cinema::VertexMapTag*>(tag);
			const maxon::Float32* const weights = mapTag->GetDataAddressR();
			const maxon::Bool counts = weights && mapTag->GetDataCount() == pointCount;
			if (!counts || name.IsEmpty() || !IsNameFree(name, uvSets, floatMaps, colorMaps))
			{
				warnTag("Vertex Map", name, !counts ? WRONG_COUNT : name.IsEmpty() ? NO_NAME : NAME_TAKEN);
				continue;
			}
			NamedBlob entry;
			entry.name = name;
			maxon::Float32* const out = writer.AllocFloats(pointCount, entry.blob) iferr_return;
			maxon::MemCopyType(out, weights, pointCount);
			floatMaps.Append(std::move(entry)) iferr_return;
		}
		else if (tag->IsInstanceOf(Tvertexcolor))
		{
			const cinema::VertexColorTag* const colorTag = static_cast<const cinema::VertexColorTag*>(tag);
			cinema::ConstVertexColorHandle handle = colorTag->GetDataAddressR();
			const maxon::Bool perPoint = colorTag->IsPerPointColor();
			const maxon::Bool counts = handle && colorTag->GetDataCount() == (perPoint ? pointCount : polygonCount);
			if (!counts || name.IsEmpty() || !IsNameFree(name, uvSets, floatMaps, colorMaps))
			{
				warnTag("Vertex Color", name, !counts ? WRONG_COUNT : name.IsEmpty() ? NO_NAME : NAME_TAKEN);
				continue;
			}
			NamedBlob entry;
			entry.name = name;
			entry.perCorner = !perPoint;
			if (perPoint)
			{
				maxon::Float32* const out = writer.AllocFloats(maxon::Int(pointCount) * 4, entry.blob) iferr_return;
				for (maxon::Int32 i = 0; i < pointCount; ++i)
				{
					const maxon::ColorA32 color = cinema::VertexColorTag::Get(handle, nullptr, nullptr, i);
					out[i * 4 + 0] = color.r;
					out[i * 4 + 1] = color.g;
					out[i * 4 + 2] = color.b;
					out[i * 4 + 3] = color.a;
				}
			}
			else
			{
				maxon::Float32* const out = writer.AllocFloats(cornerCount * 4, entry.blob) iferr_return;
				corner = 0;
				for (maxon::Int32 i = 0; i < polygonCount; ++i)
				{
					cinema::VertexColorStruct colors;
					cinema::VertexColorTag::Get(handle, i, colors);
					const maxon::ColorA32* const perCorner[4] = { &colors.a, &colors.b, &colors.c, &colors.d };
					maxon::Int32 count = 0;
					const maxon::Int32* const order = CornerOrder(polygons[i], count);
					for (maxon::Int32 c = 0; c < count; ++c, ++corner)
					{
						const maxon::ColorA32& color = *perCorner[order[c]];
						out[corner * 4 + 0] = color.r;
						out[corner * 4 + 1] = color.g;
						out[corner * 4 + 2] = color.b;
						out[corner * 4 + 3] = color.a;
					}
				}
			}
			colorMaps.Append(std::move(entry)) iferr_return;
		}
	}
	if (uvSetsLeftOut > 0)
	{
		writer.Warn(FormatString("Object \"@\": it has more UVW tags than the @ UV maps a mesh can have in Blender; @ of them are left out (not the one its textures use).",
			op->GetName(), UV_MAPS_MAXIMUM, uvSetsLeftOut));
	}

	{
		JsonWriter& json = writer.BeginItem("mesh", meshId);
		json.Int("point_count", pointCount);
		json.Int("corner_verts", cornersBlob);
		json.Int("face_sizes", sizesBlob);
		json.Bool("smooth", false);
		WriteNamedBlobs(json, "uvs", uvSets, false);
		if (renderUv > 0)
			json.Int("uv_render", renderUv);
		WriteNamedBlobs(json, "floats", floatMaps, true);
		WriteNamedBlobs(json, "colors", colorMaps, true);
		json.Int("slots", materials.slotCount);
		if (slotsBlob != NOTOK)
			json.Int("material_indices", slotsBlob);
		writer.EndItem();
	}

	// --- the points item -------------------------------------------------------------------

	maxon::Int pointsBlob = 0;
	maxon::Float32* const outPoints = writer.AllocFloats(maxon::Int(pointCount) * 3, pointsBlob) iferr_return;
	for (maxon::Int32 i = 0; i < pointCount; ++i)
		coords.Point(points[i], outPoints + maxon::Int(i) * 3);

	// Shading normals, one per face corner
	maxon::Int normalsBlob = NOTOK;
	const cinema::NormalTag* const normalTag = static_cast<const cinema::NormalTag*>(op->GetTag(Tnormal));
	const cinema::ConstNormalHandle normalData = normalTag && normalTag->GetDataCount() == polygonCount ? normalTag->GetDataAddressR() : nullptr;
	if (normalTag && !normalData)
		warnTag("Normal", normalTag->GetName(), "it has no data, or not for as many polygons as the object has; the Phong tag's normals are used");
	if (normalData)
	{
		maxon::Float32* const outNormals = writer.AllocFloats(cornerCount * 3, normalsBlob) iferr_return;
		corner = 0;
		for (maxon::Int32 i = 0; i < polygonCount; ++i)
		{
			cinema::NormalStruct normals;
			cinema::NormalTag::Get(normalData, i, normals);
			const cinema::Vector* const perCorner[4] = { &normals.a, &normals.b, &normals.c, &normals.d };
			maxon::Int32 count = 0;
			const maxon::Int32* const order = CornerOrder(polygons[i], count);
			for (maxon::Int32 c = 0; c < count; ++c, ++corner)
				Coords::Direction(cinema::Vector32(*perCorner[order[c]]), outNormals + corner * 3);
		}
	}
	else
	{
		const PhongNormals phong(op);
		if (phong.Get())
		{
			maxon::Float32* const outNormals = writer.AllocFloats(cornerCount * 3, normalsBlob) iferr_return;
			corner = 0;
			for (maxon::Int32 i = 0; i < polygonCount; ++i)
			{
				maxon::Int32 count = 0;
				const maxon::Int32* const order = CornerOrder(polygons[i], count);
				for (maxon::Int32 c = 0; c < count; ++c, ++corner)
					Coords::Direction(phong.Get()[maxon::Int(i) * 4 + order[c]], outNormals + corner * 3);
			}
		}
	}

	// Motion blur: how far each point goes from shutter open to shutter close.
	maxon::Int motionBlob = NOTOK;
	if (motion.open && motion.close && motion.count == pointCount)
	{
		maxon::Bool moves = false;
		for (maxon::Int32 i = 0; i < pointCount && !moves; ++i)
			moves = motion.open[i] != motion.close[i];
		if (moves)
		{
			maxon::Float32* const outMotion = writer.AllocFloats(maxon::Int(pointCount) * 3, motionBlob) iferr_return;
			for (maxon::Int32 i = 0; i < pointCount; ++i)
				coords.Point(cinema::Vector(motion.close[i] - motion.open[i]), outMotion + maxon::Int(i) * 3);
		}
	}

	JsonWriter& json = writer.BeginItem("points", meshId + ".points"_s);
	json.String("mesh", meshId);
	json.Int("points", pointsBlob);
	if (motionBlob != NOTOK)
		json.Int("motion", motionBlob);
	if (normalsBlob != NOTOK)
		json.Int("normals", normalsBlob);
	// When the mesh is built again its points are gone, so they must follow it.
	writer.SendWith(meshId);
	writer.EndItem();
	return true;
}

// One array of a mesh into @p hash: Cinema 4D's own hash of the tag's data (MESHHASH::DATA_HASH; the
// tag is not asked for its data or their number, see mesh_export.h), or the data themselves.
static maxon::UInt64 HashVariableTag(const cinema::VariableTag* tag, MESHHASH how, maxon::UInt64 hash)
{
	if (how == MESHHASH::DATA_HASH)
	{
		const maxon::UniqueHash data = tag->GetDataHash();
		hash = (hash ^ data.low) * 0x100000001B3ull;
		return (hash ^ data.high) * 0x9E3779B97F4A7C15ull;
	}
	if (const void* const data = tag->GetLowlevelDataAddressR())
		hash = HashBytes(static_cast<const maxon::Char*>(data), maxon::Int(tag->GetDataCount()) * tag->GetDataSize(), hash);
	return hash;
}

// The arrays and tags of HashMeshContent(), the arrays read as @p how says.
static maxon::UInt64 HashSource(const cinema::PolygonObject* op, MESHHASH how)
{
	const maxon::Int32 pointCount = op->GetPointCount();
	const maxon::Int32 polygonCount = op->GetPolygonCount();
	maxon::UInt64 hash = maxon::UInt64(pointCount) * 0x9E3779B97F4A7C15ull + maxon::UInt64(polygonCount);
	// Points and polygons are tags too (Tpoint, Tpolygon), which is where their data hashes are; an
	// object without them (none seen) has its arrays hashed.
	maxon::Bool pointsHashed = false;
	maxon::Bool polygonsHashed = false;
	if (how == MESHHASH::DATA_HASH)
	{
		for (const cinema::BaseTag* tag = op->GetFirstTag(); tag; tag = tag->GetNext())
		{
			const maxon::Int32 type = tag->GetType();
			if ((type == Tpoint && !pointsHashed) || (type == Tpolygon && !polygonsHashed))
			{
				hash = HashVariableTag(static_cast<const cinema::VariableTag*>(tag), how, hash * 31 + maxon::UInt64(type));
				pointsHashed = pointsHashed || type == Tpoint;
				polygonsHashed = polygonsHashed || type == Tpolygon;
			}
		}
	}
	if (!pointsHashed)
	{
		if (const cinema::Vector* const points = op->GetPointR())
			hash = HashBytes(reinterpret_cast<const maxon::Char*>(points), maxon::Int(pointCount) * SIZEOF(cinema::Vector), hash);
	}
	if (!polygonsHashed)
	{
		if (const cinema::CPolygon* const polygons = op->GetPolygonR())
			hash = HashBytes(reinterpret_cast<const maxon::Char*>(polygons), maxon::Int(polygonCount) * SIZEOF(cinema::CPolygon), hash);
	}

	for (const cinema::BaseTag* tag = op->GetFirstTag(); tag; tag = tag->GetNext())
	{
		const maxon::Int32 type = tag->GetType();
		if (type == Tphong)
		{
			// The Phong tag decides the normals.
			hash = hash * 31 + maxon::UInt64(GetBoolParameter(tag, PHONGTAG_PHONG_ANGLELIMIT, false));
			hash = hash * 31 + maxon::UInt64(GetFloatParameter(tag, PHONGTAG_PHONG_ANGLE, 0.0) * 1e6);
			hash = hash * 31 + maxon::UInt64(GetBoolParameter(tag, PHONGTAG_PHONG_USEEDGES, false));
		}
		else if (type == Tuvw || type == Tnormal || type == Tvertexmap || type == Tvertexcolor)
		{
			hash = hash * 31 + maxon::UInt64(type) + maxon::UInt64(tag->GetName().GetHashCode());
			hash = HashVariableTag(static_cast<const cinema::VariableTag*>(tag), how, hash);
		}
		else if (type == Tpolygonselection)
		{
			hash = hash * 31 + maxon::UInt64(tag->GetName().GetHashCode());
			const cinema::BaseSelect* const selection = static_cast<const cinema::SelectionTag*>(tag)->GetBaseSelect();
			for (maxon::Int32 segment = 0; selection && segment < selection->GetSegments(); ++segment)
			{
				maxon::Int32 from = 0;
				maxon::Int32 to = 0;
				if (selection->GetRange(segment, polygonCount, &from, &to))
					hash = (hash ^ (maxon::UInt64(from) << 32 | maxon::UInt64(to))) * 0x100000001B3ull;
			}
		}
	}
	return hash;
}

// A selection by its ranges, as HashSource hashes the polygon selections.
static maxon::UInt64 HashSelection(const cinema::BaseSelect* selection, maxon::Int32 maxElements, maxon::UInt64 hash)
{
	hash = hash * 31 + maxon::UInt64(selection ? selection->GetCount() : -1);
	for (maxon::Int32 segment = 0; selection && segment < selection->GetSegments(); ++segment)
	{
		maxon::Int32 from = 0;
		maxon::Int32 to = 0;
		if (selection->GetRange(segment, maxElements, &from, &to))
			hash = (hash ^ (maxon::UInt64(maxon::UInt32(from)) << 32 | maxon::UInt64(maxon::UInt32(to)))) * 0x100000001B3ull;
	}
	return hash;
}

maxon::UInt64 HashMeshContent(const cinema::PolygonObject* op, MESHHASH how)
{
	maxon::UInt64 hash = HashSource(op, how);
	const maxon::Int32 polygonCount = op->GetPolygonCount();
	// CreatePhongNormals() breaks the normals at these edges (indexed 4 * polygon + edge).
	hash = HashSelection(op->GetPhongBreak(), polygonCount * 4, hash);
	// N-gons: which polygons form one.
	const maxon::Int32 ngons = NgonCount(op);
	hash = hash * 31 + maxon::UInt64(ngons);
	if (ngons > 0)
	{
		maxon::Int32 count = 0;
		maxon::Int32* map = nullptr;
		if (const_cast<cinema::PolygonObject*>(op)->GetPolygonTranslationMap(count, map) && map)
			hash = HashBytes(reinterpret_cast<const maxon::Char*>(map), maxon::Int(polygonCount) * SIZEOF(maxon::Int32), hash + maxon::UInt64(count));
		DeleteMem(map);
	}
	for (const cinema::BaseTag* tag = op->GetFirstTag(); tag; tag = tag->GetNext())
	{
		if (tag->IsInstanceOf(Tvertexcolor))
			hash = hash * 31 + (static_cast<const cinema::VertexColorTag*>(tag)->IsPerPointColor() ? 2 : 1);
	}
	return hash;
}

maxon::UInt64 HashMeshIdentity(const cinema::PolygonObject* op)
{
	maxon::UInt64 hash = maxon::UInt64(reinterpret_cast<maxon::UInt>(op)) * 0x9E3779B97F4A7C15ull;
	hash = (hash ^ op->GetGUID()) * 0x100000001B3ull;
	hash = (hash ^ op->GetDirty(cinema::DIRTYFLAGS::DATA)) * 0x100000001B3ull;
	for (const cinema::BaseTag* tag = op->GetFirstTag(); tag; tag = tag->GetNext())
	{
		hash = (hash ^ maxon::UInt64(tag->GetType())) * 0x100000001B3ull;
		hash = (hash ^ maxon::UInt64(reinterpret_cast<maxon::UInt>(tag))) * 0x100000001B3ull;
		hash = (hash ^ tag->GetDirty(cinema::DIRTYFLAGS::DATA)) * 0x100000001B3ull;
		hash = (hash ^ maxon::UInt64(tag->GetName().GetHashCode())) * 0x100000001B3ull;
	}
	return hash;
}

} // namespace cyclesrender
