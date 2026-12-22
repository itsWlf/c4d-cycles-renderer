// SPDX-License-Identifier: Apache-2.0
// OctaneRender's volume object (octane_volume.h): the walk's leaf (SceneExporter::AddOctaneVolumeLeaf), the fog volume as a box or a
// sampled grid, the VDB type as its file, each in its Volume Medium (materials/octane_medium.cpp).

#include "c4d.h"
#include "maxon/parallelfor.h"
#include "maxon/volume.h"
#include "maxon/volumeaccessors.h"
#include "maxon/volumetools.h"

#include "../materials/material_export.h"
#include "../materials/node_graph.h"
#include "../materials/octane_nodes.h"
#include "../session/json_writer.h"
#include "fog_export.h"
#include "octane_environment.h"
#include "octane_ids.h"
#include "octane_volume.h"
#include "parameters.h"
#include "scene_exporter.h"
#include "volume_export.h"

namespace cyclesrender
{

// The voxels a sampled grid has at most along the box's longest edge: the Cycles Fog's bound (fog_export.cpp).
static const maxon::Int32 GRID_CELLS_MAXIMUM = 1024;
// And in all: 2^27 (a cube of 512 along each edge), half a gigabyte of samples. A cube of the edge's bound alone would take eight
// times that, and as much again in the grid.
static const maxon::Float64 GRID_VOXELS_MAXIMUM = 134217728.0;

maxon::Bool IsOctaneVolume(const cinema::BaseObject* op)
{
	return op && op->GetType() == OCTANE_VOLUME_OBJECT;
}

maxon::Float64 OctaneVolumeUnitScale(maxon::Int32 unit)
{
	// The lengths in metres of the menu's entries 1 to 12: the powers of ten from a millimetre to a kilometre, then an inch, a foot,
	// a yard, a furlong and a mile.
	static const maxon::Float64 METRES[] = { 0.001, 0.01, 0.1, 1.0, 10.0, 100.0, 1000.0, 0.0254, 0.3048, 0.9144, 201.168, 1609.344 };
	return unit >= 1 && unit <= 12 ? METRES[unit - 1] : 1.0;
}

// The name of the grid a channel is mapped from (VOLOBJ_ABSORPTION_MAP and its siblings): Houdini's names, which Octane's menu shows.
static maxon::String MappedGrid(maxon::Int32 map)
{
	static const maxon::Char* const NAMES[] = { "density", "fuel", "heat", "burn", "temperature", "vel.x", "vel.y", "vel.z" };
	return map >= 1 && map <= 8 ? maxon::String(NAMES[map - 1]) : "density"_s;
}

// --- the file --------------------------------------------------------------------------------------

// @p file as it exists: as named, or next to the document.
static cinema::Filename Existing(const cinema::Filename& file, const cinema::BaseDocument* doc)
{
	if (!file.IsPopulated())
		return cinema::Filename();
	if (cinema::GeFExist(file))
		return file;
	if (doc)
	{
		const cinema::Filename beside = doc->GetDocumentPath() + file;
		if (cinema::GeFExist(beside))
			return beside;
		const cinema::Filename named = doc->GetDocumentPath() + cinema::Filename(file.GetFileString());
		if (cinema::GeFExist(named))
			return named;
	}
	return cinema::Filename();
}

cinema::Filename OctaneVolumeFile(const cinema::BaseObject* volume, const cinema::BaseDocument* doc, maxon::String& problem, maxon::String& note)
{
	cinema::Filename file = GetFilenameParameter(volume, VOLOBJ_VDB_FILE);
	if (!file.IsPopulated())
	{
		maxon::String text = GetStringParameter(volume, VOLOBJ_VDB_FILE);
		if (text.StartsWith("file:///"_s))
			text = text.GetPart(8, text.GetLength() - 8);
		file = cinema::Filename(text);
	}
	if (!file.IsPopulated())
	{
		problem = "no .vdb file is given"_s;
		return cinema::Filename();
	}
	const maxon::Int32 start = GetIntParameter(volume, VOLOBJ_VDB_START, 0);
	const maxon::Int32 end = GetIntParameter(volume, VOLOBJ_VDB_END, 0);
	if (end > start && doc)
	{
		// A sequence: the frame's number in place of the last run of digits in the file's name.
		const maxon::Int32 fps = maxon::Max(doc->GetFps(), maxon::Int32(1));
		maxon::Int32 frame = doc->GetTime().GetFrame(fps) + GetIntParameter(volume, VOLOBJ_VDB_OFFSET, 0);
		if (GetBoolParameter(volume, VOLOBJ_VDB_LOOP, true))
		{
			const maxon::Int32 length = end - start + 1;
			frame = start + ((frame - start) % length + length) % length;
		}
		else
		{
			frame = maxon::ClampValue(frame, start, end);
		}
		const maxon::String name = file.GetFileString();
		maxon::Int dot = NOTOK;
		if (!name.FindLast('.', &dot))
			dot = name.GetLength();   // no extension: the number ends the name
		maxon::Int last = dot;
		while (last > 0 && name[last - 1] >= '0' && name[last - 1] <= '9')
			--last;
		const maxon::Int width = dot - last;
		if (width > 0)
		{
			const maxon::Int digits = maxon::Max(width, maxon::Int(GetIntParameter(volume, VOLOBJ_VDB_DIGITS, 0)));
			maxon::String number = maxon::String::IntToString(frame);
			while (number.GetLength() < digits)
				number = "0"_s + number;
			file = file.GetDirectory() + cinema::Filename(name.GetPart(0, last) + number + name.GetPart(dot, name.GetLength() - dot));
		}
		else
		{
			note = FormatString("its .vdb sequence has no frame number at the end of the file name \"@\"; that file renders at every frame", name);
		}
	}
	const cinema::Filename found = Existing(file, doc);
	if (!found.IsPopulated())
		problem = FormatString("its .vdb file \"@\" is not found", file.GetString());
	return found;
}

// --- node helpers -------------------------------------------------------------------------------------

// Blender's Math node on an output and a number (or two outputs), clamped to 0..1 when asked.
static maxon::Result<NodeOutput> MathNode(NodeGraph& graph, const maxon::Char* operation, const NodeOutput& a, maxon::Float64 b, const NodeOutput& bOut = NodeOutput(),
	maxon::Bool clamp = false)
{
	iferr_scope;
	const maxon::Int node = graph.Add("ShaderNodeMath") iferr_return;
	graph.SetProperty(node, "operation", maxon::String(operation));
	graph.SetProperty(node, "use_clamp", clamp);
	graph.Link(a, node, "Value") iferr_return;
	graph.SetInput(node, "Value_001", b);
	if (bOut.IsValid())
	{
		graph.Link(bOut, node, "Value_001") iferr_return;
	}
	return NodeOutput { node, "Value"_s };
}

// The grid @p name of the volume, times @p scale.
static maxon::Result<NodeOutput> GridNode(NodeGraph& graph, const maxon::String& name, maxon::Float64 scale)
{
	iferr_scope;
	const maxon::Int attribute = graph.Add("ShaderNodeAttribute") iferr_return;
	graph.SetProperty(attribute, "attribute_name", name);
	const NodeOutput grid { attribute, "Fac"_s };
	if (scale == 1.0)
		return grid;
	return MathNode(graph, "MULTIPLY", grid, scale);
}

// The edge feather on the box in nodes: per axis of the Generated coordinates a linear ramp from each face over the feather times half
// the edge, multiplied (measured: the ramp's width per axis, the plateau's loss along the ray). Invalid for no feather.
static maxon::Result<NodeOutput> FeatherNodes(NodeGraph& graph, const NodeOutput& generated, maxon::Float64 feather)
{
	iferr_scope;
	if (feather <= 0.0)
		return NodeOutput();
	const maxon::Int separate = graph.Add("ShaderNodeSeparateXYZ") iferr_return;
	graph.Link(generated, separate, "Vector") iferr_return;
	NodeOutput product;
	for (const maxon::Char* axis : { "X", "Y", "Z" })
	{
		const NodeOutput g { separate, maxon::String(axis) };
		// min(g, 1 - g) / (feather / 2), held to 0..1.
		const maxon::Int flip = graph.Add("ShaderNodeMath") iferr_return;
		graph.SetProperty(flip, "operation", "SUBTRACT"_s);
		graph.SetInput(flip, "Value", 1.0);
		graph.Link(g, flip, "Value_001") iferr_return;
		const NodeOutput nearest = MathNode(graph, "MINIMUM", g, 0.0, NodeOutput { flip, "Value"_s }) iferr_return;
		const NodeOutput ramp = MathNode(graph, "MULTIPLY", nearest, 2.0 / feather, NodeOutput(), true) iferr_return;
		if (product.IsValid())
		{
			product = MathNode(graph, "MULTIPLY", product, 0.0, ramp) iferr_return;
		}
		else
		{
			product = ramp;
		}
	}
	return product;
}

// --- the material --------------------------------------------------------------------------------------

// Writes the medium of @p volume as the material @p materialId: the Volume Coefficients of OctaneShaders::Medium on the Material Output's
// Volume, nothing on its Surface. @p build adds the nodes that give the medium's inputs (the grids, the texture) to the graph first.
template <typename BUILD>
static maxon::Result<void> WriteMediumMaterial(SceneWriter& writer, MaterialExporter& materials, const cinema::BaseObject* volume,
	const maxon::String& materialId, BUILD&& build)
{
	iferr_scope;
	cinema::BaseDocument* const doc = materials.GetDocument();
	NodeGraph graph;
	OctaneShaders shaders(materials, graph, FormatString("Volume \"@\"", volume->GetName()), volume->GetName());
	OctaneMediumInputs inputs;
	build(graph, shaders, inputs) iferr_return;
	cinema::BaseShader* const medium = GetShaderParameter(volume, VOLOBJ_MEDIUM, doc);
	NodeOutput shaded = shaders.Medium(medium, inputs) iferr_return;
	const maxon::Int output = graph.Add("ShaderNodeOutputMaterial") iferr_return;
	if (shaded.IsValid())
	{
		graph.Link(shaded, output, "Volume") iferr_return;
	}
	JsonWriter& json = writer.BeginItem("material", materialId);
	graph.Write(json);
	writer.EndItem();
	return maxon::OK;
}

// --- the fog volume's texture, sampled -------------------------------------------------------------------

namespace
{
/// A Cinema 4D shader between InitRender() and FreeRender(), sampled at the place Octane gives a fog volume's texture.
class OctaneTextureSampler
{
public:
	OctaneTextureSampler() = default;
	~OctaneTextureSampler() { Free(); }
	MAXON_DISALLOW_COPY_AND_ASSIGN(OctaneTextureSampler);

	/// Prepares @p shader for sampling at the time of @p doc (neither nullptr for a true result). False when the shader refuses.
	maxon::Bool Init(cinema::BaseShader* shader, const cinema::BaseDocument* doc)
	{
		Free();
		const cinema::InitRenderStruct irs(doc);
		if (!shader || shader->InitRender(irs) != cinema::INITRENDERRESULT::OK)
			return false;
		_shader = shader;
		_time = doc->GetTime().Get();
		return true;
	}

	/// The mean of the shader's colour at @p p (as Octane's sampler gives it), held to 0..1. Called from many threads at once, as
	/// Cinema 4D's renderers call a shader.
	maxon::Float64 Sample(const cinema::Vector& p) const
	{
		cinema::ChannelData cd;
		cd.p = p;
		cd.n = cinema::Vector(0.0, 0.0, -1.0);
		cd.d = cinema::Vector(0.0);
		cd.t = _time;
		cd.texflag = TEX_TILE;
		cd.vd = nullptr;
		cd.off = 0.0;
		cd.scale = 0.0;
		const cinema::Vector color = _shader->Sample(&cd);
		return maxon::Clamp01((color.x + color.y + color.z) / 3.0);
	}

	/// Ends the sampling (FreeRender); the destructor does it too.
	void Free()
	{
		if (_shader)
			_shader->FreeRender();
		_shader = nullptr;
	}

private:
	cinema::BaseShader* _shader = nullptr;	// the shader being sampled, not owned; nullptr outside Init() .. Free()
	maxon::Float64 _time = 0.0;							// the document's time in seconds, for animated shaders
};
}

// The place Octane's sampler gives a texture at @p at (0..1 of the box along each axis) of a box of @p size: 0..1 itself (measured:
// a Cinema 4D gradient's U runs from the box's -X face to its +X face, V from its bottom to its top), -1..1, or the legacy object
// place over 100 document units (measured in a centimetre document: U from 0 at the middle).
static cinema::Vector SamplerPlace(const cinema::Vector& at, const cinema::Vector& size, maxon::Int32 sampler)
{
	if (sampler == VOLOBJ_SAMPLE_COORD_NEGPOS)
		return at * 2.0 - cinema::Vector(1.0);
	if (sampler == VOLOBJ_SAMPLE_COORD_LEGACY)
		return cinema::Vector((at.x - 0.5) * size.x, (at.y - 0.5) * size.y, (at.z - 0.5) * size.z) / 100.0;
	return at;
}

// The edge feather at @p at (0..1 along each axis): per axis min(at, 1 - at) / (feather / 2), held to 0..1, multiplied.
static maxon::Float64 Feather(const cinema::Vector& at, maxon::Float64 feather)
{
	if (feather <= 0.0)
		return 1.0;
	const maxon::Float64 x = maxon::Clamp01(maxon::Min(at.x, 1.0 - at.x) * 2.0 / feather);
	const maxon::Float64 y = maxon::Clamp01(maxon::Min(at.y, 1.0 - at.y) * 2.0 / feather);
	const maxon::Float64 z = maxon::Clamp01(maxon::Min(at.z, 1.0 - at.z) * 2.0 / feather);
	return x * y * z;
}

// The fog volume with a Cinema 4D shader as its texture: its grid sampled and saved, a `volume` item in its medium.
static maxon::Result<maxon::Bool> ExportSampledFog(SceneWriter& writer, MaterialExporter& materials, const Coords& coords, cinema::BaseDocument* doc,
	const cinema::BaseObject* volume, cinema::BaseShader* shader, const cinema::Vector& size, const cinema::Matrix& mg, const maxon::String& id)
{
	iferr_scope;
	const maxon::Int32 sampler = GetIntParameter(volume, VOLOBJ_SAMPLE_COORD, VOLOBJ_SAMPLE_COORD_01);
	const maxon::Float64 gamma = maxon::Max(GetFloatParameter(volume, VOLOBJ_VOXEL_GAMMA, 1.0), 0.001);
	const maxon::Float64 feather = maxon::Clamp01(GetFloatParameter(volume, VOLOBJ_EDGE_FEATHER, 0.0));
	// The voxels: the object's voxel size over its render multiplier (assumed from its name, "Voxel mult. (Render)"; measured that
	// a multiplier of 2 sharpens a gradient's steps), at most GRID_CELLS_MAXIMUM along the longest edge.
	const maxon::Float64 longest = maxon::Max(size.x, maxon::Max(size.y, size.z));
	const maxon::Float64 asked = GetFloatParameter(volume, VOLOBJ_VOXEL_SIZE, 5.0) / maxon::Max(GetFloatParameter(volume, VOLOBJ_VOXEL_MULTIPLIER, 1.0), 1.0);
	maxon::Float64 voxel = maxon::Max(asked, longest / maxon::Float64(GRID_CELLS_MAXIMUM));
	// (The cells along an edge shorter than a voxel are one, so a flat box counts by its other edges; each turn makes the voxel at
	// least a hundredth larger, so this ends.)
	const auto cells = [](maxon::Float64 edge, maxon::Float64 step) { return maxon::Max(1.0, maxon::Floor(edge / step + 0.5)); };
	maxon::Float64 count = cells(size.x, voxel) * cells(size.y, voxel) * cells(size.z, voxel);
	while (count > GRID_VOXELS_MAXIMUM)
	{
		voxel *= maxon::Max(1.01, maxon::Pow(count / GRID_VOXELS_MAXIMUM, 1.0 / 3.0));
		count = cells(size.x, voxel) * cells(size.y, voxel) * cells(size.z, voxel);
	}
	const maxon::Int32 nx = maxon::Max(maxon::Int32(1), maxon::Int32(maxon::Floor(size.x / voxel + 0.5)));
	const maxon::Int32 ny = maxon::Max(maxon::Int32(1), maxon::Int32(maxon::Floor(size.y / voxel + 0.5)));
	const maxon::Int32 nz = maxon::Max(maxon::Int32(1), maxon::Int32(maxon::Floor(size.z / voxel + 0.5)));
	if (voxel > asked)
	{
		writer.Warn(FormatString("Volume \"@\": its voxels of @ would make too large a grid of its texture; it is sampled in @ x @ x @ voxels of @.", volume->GetName(),
			asked, nx, ny, nz, voxel));
	}
	const cinema::Vector cell(size.x / nx, size.y / ny, size.z / nz);
	const cinema::Vector first = -size * 0.5 + cell * 0.5;

	// Everything the grid follows from, so that the file is reused while it is the same (as the Cycles Fog's).
	const maxon::Float64 numbers[] = { size.x, size.y, size.z, maxon::Float64(nx), maxon::Float64(ny), maxon::Float64(nz), maxon::Float64(sampler), gamma, feather };
	// (The seed spells "octfv", so that this key never meets another kind of grid's.)
	maxon::UInt64 key = HashBytes(reinterpret_cast<const maxon::Char*>(numbers), SIZEOF(numbers), 0x6F63746676ull);
	key = ShaderFingerprint(shader, doc, key * 0x100000001B3ull);
	key = ShaderSurroundings(shader, doc, key * 0x100000001B3ull);
	cinema::Filename file = FindVolumeFile(id, key);
	if (!file.IsPopulated())
	{
		OctaneTextureSampler texture;
		if (!texture.Init(shader, doc))
		{
			writer.Warn(FormatString("Volume \"@\": its texture \"@\" could not be prepared for sampling; the volume is left out.", volume->GetName(), shader->GetName()));
			return false;
		}
		maxon::BaseArray<maxon::Float32> values;
		// (A grid there is no memory for costs this volume, not the whole scene.)
		iferr (values.Resize(maxon::Int(nx) * ny * nz))
		{
			writer.Warn(FormatString("Volume \"@\": there is not enough memory to sample its texture in @ x @ x @ voxels; the volume is left out. A larger voxel size needs less.",
				volume->GetName(), nx, ny, nz));
			return false;
		}
		maxon::ParallelFor::Dynamic(0, maxon::Int(nz), [&](maxon::Int k)
		{
			for (maxon::Int32 j = 0; j < ny; ++j)
			{
				for (maxon::Int32 i = 0; i < nx; ++i)
				{
					const cinema::Vector at((i + 0.5) / nx, (j + 0.5) / ny, (maxon::Float64(k) + 0.5) / nz);
					maxon::Float64 value = texture.Sample(SamplerPlace(at, size, sampler));
					if (gamma != 1.0 && value > 0.0)
						value = maxon::Pow(value, 1.0 / gamma);
					values[(k * ny + j) * nx + i] = maxon::Float32(value * Feather(at, feather));
				}
			}
		});
		texture.Free();
		maxon::Volume grid;
		const auto fill = [&]() -> maxon::Result<void>
		{
			iferr_scope;
			grid = maxon::VolumeToolsInterface::CreateNewFloat32Volume(0.0f) iferr_return;
			maxon::Matrix transform;
			transform.sqmat.v1 = maxon::Vector(cell.x, 0.0, 0.0);
			transform.sqmat.v2 = maxon::Vector(0.0, cell.y, 0.0);
			transform.sqmat.v3 = maxon::Vector(0.0, 0.0, cell.z);
			transform.off = maxon::Vector(first.x, first.y, first.z);
			grid.SetGridTransform(transform) iferr_return;
			grid.SetGridClass(maxon::GRIDCLASS::FOG) iferr_return;
			grid.SetGridName("density"_s);
			maxon::GridAccessorRef<maxon::Float32> access = maxon::GridAccessorCreationInterface::Create<maxon::Float32>() iferr_return;
			access.InitWithWriteAccess(grid) iferr_return;
			for (maxon::Int32 k = 0; k < nz; ++k)
			{
				for (maxon::Int32 j = 0; j < ny; ++j)
				{
					for (maxon::Int32 i = 0; i < nx; ++i)
					{
						const maxon::Float32 value = values[(maxon::Int(k) * ny + j) * nx + i];
						if (value > 0.0f)
						{
							access.SetValue(maxon::IntVector32(i, j, k), value) iferr_return;
						}
					}
				}
			}
			return maxon::OK;
		};
		iferr (fill())
		{
			writer.Warn(FormatString("Volume \"@\": its voxel grid of @ x @ x @ could not be made and the volume is left out. @", volume->GetName(), nx, ny, nz, err.GetMessage()));
			return false;
		}
		maxon::BaseArray<maxon::Volume> grids;
		grids.Append(std::move(grid)) iferr_return;
		iferr (file = SaveVolumeFile(id, grids, key))
		{
			writer.Warn(FormatString("Volume \"@\": its voxel grid could not be written for Blender and the volume is left out. @", volume->GetName(), err));
			return false;
		}
	}

	// The medium times the sampled grid (the texture, its gamma and the feather already in it).
	const maxon::String materialId = id + ".material"_s;
	WriteMediumMaterial(writer, materials, volume, materialId, [](NodeGraph& graph, OctaneShaders&, OctaneMediumInputs& inputs) -> maxon::Result<void>
	{
		iferr_scope;
		const NodeOutput grid = GridNode(graph, "density"_s, 1.0) iferr_return;
		inputs.absorption = grid;
		inputs.scattering = grid;
		inputs.emits = false;
		return maxon::OK;
	}) iferr_return;
	maxon::Float64 matrix[16];
	coords.RawMatrix(mg, 1.0, matrix);
	JsonWriter& json = writer.BeginItem("volume", id);
	json.String("path", file.GetString());
	json.Floats("matrix", matrix, 16);
	json.BeginArray("materials");
	json.String(nullptr, materialId);
	json.EndArray();
	writer.EndItem();
	writer.NameItem(volume->GetName());
	return true;
}

// --- the export ------------------------------------------------------------------------------------------

maxon::Result<OctaneVolumeWritten> ExportOctaneVolume(SceneWriter& writer, MaterialExporter& materials, const Coords& coords, cinema::BaseDocument* doc,
	const cinema::BaseObject* volume, const cinema::Matrix& mg, const maxon::String& id)
{
	iferr_scope;
	OctaneVolumeWritten written;
	const maxon::String name = volume->GetName();
	const maxon::Int32 type = GetIntParameter(volume, VOLOBJ_TYPE, VOLOBJ_TYPE_GENERATOR);
	cinema::BaseShader* const medium = GetShaderParameter(volume, VOLOBJ_MEDIUM, doc);
	if (type == VOLOBJ_TYPE_SDF)
	{
		writer.Warn(FormatString("Volume \"@\": Octane's SDF volume is not translated; it renders nothing.", name));
		return written;
	}
	if (medium && medium->GetType() != OCTANE_VOLUME_MEDIUM)
	{
		writer.Warn(FormatString("Volume \"@\": its medium \"@\" (@) is not translated, only the Volume Medium is; the volume renders nothing.", name,
			medium->GetName(), medium->GetTypeName()));
		return written;
	}

	if (type == VOLOBJ_TYPE_VDB)
	{
		maxon::String problem;
		VolumeSource source;
		source.owner = volume;
		source.mg = mg;
		maxon::String note;
		source.file = OctaneVolumeFile(volume, doc, problem, note);
		if (!source.file.IsPopulated())
		{
			writer.Warn(FormatString("Volume \"@\": @; it renders nothing.", name, problem));
			return written;
		}
		if (note.IsPopulated())
			writer.Warn(FormatString("Volume \"@\": @.", name, note));
		source.fileScale = OctaneVolumeUnitScale(GetIntParameter(volume, VOLOBJ_VDB_UNIT, VOLOBJ_VDB_UNIT_METER));
		if (GetBoolParameter(volume, VOLOBJ_MOTION_BLUR, false))
			writer.Warn(FormatString("Volume \"@\": its velocity motion blur is not translated.", name));
		const maxon::String materialId = id + ".material"_s;
		WriteMediumMaterial(writer, materials, volume, materialId, [volume](NodeGraph& graph, OctaneShaders&, OctaneMediumInputs& inputs) -> maxon::Result<void>
		{
			iferr_scope;
			// Each channel times the grid it is mapped from and its scale (measured: absorption and scattering by density and their scales;
			// the emission by the temperature grid, its scale 1 for a volume Octane's command makes, 50 for one a script makes).
			inputs.absorption = GridNode(graph, MappedGrid(GetIntParameter(volume, VOLOBJ_ABSORPTION_MAP, 1)),
				GetFloatParameter(volume, VOLOBJ_ABSORPTION_SCALE, 1.0)) iferr_return;
			inputs.scattering = GridNode(graph, MappedGrid(GetIntParameter(volume, VOLOBJ_SCATTER_MAP, 1)),
				GetFloatParameter(volume, VOLOBJ_SCATTER_SCALE, 1.0)) iferr_return;
			inputs.emission = GridNode(graph, MappedGrid(GetIntParameter(volume, VOLOBJ_EMISSION_MAP, 5)),
				GetFloatParameter(volume, VOLOBJ_EMISSION_SCALE, 1.0)) iferr_return;
			return maxon::OK;
		}) iferr_return;
		written.written = ExportVolume(writer, coords, doc, id, source, materialId) iferr_return;
		return written;
	}

	// The generator: a box of its size (centred), its texture.
	const cinema::Vector size = GetVectorParameter(volume, VOLOBJ_SIZE, cinema::Vector(200.0, 100.0, 100.0));
	if (size.x <= 0.0 || size.y <= 0.0 || size.z <= 0.0)
	{
		writer.Warn(FormatString("Volume \"@\": its box has no volume (Size @, @, @) and renders nothing.", name, size.x, size.y, size.z));
		return written;
	}
	if (medium && GetShaderParameter(medium, VOLMED_EMISSION, doc))
		writer.Warn(FormatString("Volume \"@\": the emission of its medium is left out: Octane renders none from a fog volume (measured).", name));
	cinema::BaseShader* const texture = GetShaderParameter(volume, VOLOBJ_TEXTURE, doc);
	if (texture && !OctaneShaders::IsOctaneShader(texture->GetType()))
	{
		written.written = ExportSampledFog(writer, materials, coords, doc, volume, texture, size, mg, id) iferr_return;
		return written;
	}

	// No texture, or an Octane texture: the box, its material reading the texture in nodes on the box's Generated coordinates.
	const maxon::Int32 sampler = GetIntParameter(volume, VOLOBJ_SAMPLE_COORD, VOLOBJ_SAMPLE_COORD_01);
	const maxon::Float64 gamma = maxon::Max(GetFloatParameter(volume, VOLOBJ_VOXEL_GAMMA, 1.0), 0.001);
	const maxon::Float64 feather = maxon::Clamp01(GetFloatParameter(volume, VOLOBJ_EDGE_FEATHER, 0.0));
	if (texture && sampler == VOLOBJ_SAMPLE_COORD_LEGACY)
		writer.Warn(FormatString("Volume \"@\": the legacy sampler of an Octane texture is not translated; it is read as \"Range:0..1\".", name));
	WriteBoxMesh(writer, coords, size, id) iferr_return;
	written.meshId = id;
	written.materialId = id + ".material"_s;
	WriteMediumMaterial(writer, materials, volume, written.materialId,
		[texture, sampler, gamma, feather](NodeGraph& graph, OctaneShaders& shaders, OctaneMediumInputs& inputs) -> maxon::Result<void>
	{
		iferr_scope;
		inputs.emits = false;
		const maxon::Int coordinates = graph.Add("ShaderNodeTexCoord") iferr_return;
		const NodeOutput generated { coordinates, "Generated"_s };
		// Octane's place on the box in Blender's UV convention: U along X, V up the box from its bottom (Blender's Generated Z is
		// Cinema 4D's Y). Measured with an image whose top half is white: it shows in the box's lower half.
		const maxon::Int separate = graph.Add("ShaderNodeSeparateXYZ") iferr_return;
		graph.Link(generated, separate, "Vector") iferr_return;
		const maxon::Float64 scale = sampler == VOLOBJ_SAMPLE_COORD_NEGPOS ? 2.0 : 1.0;
		const maxon::Float64 shift = sampler == VOLOBJ_SAMPLE_COORD_NEGPOS ? -1.0 : 0.0;
		const maxon::Int u = graph.Add("ShaderNodeMath") iferr_return;
		graph.SetProperty(u, "operation", "MULTIPLY_ADD"_s);
		graph.Link(NodeOutput { separate, "X"_s }, u, "Value") iferr_return;
		graph.SetInput(u, "Value_001", scale);
		graph.SetInput(u, "Value_002", shift);
		const maxon::Int v = graph.Add("ShaderNodeMath") iferr_return;
		graph.SetProperty(v, "operation", "MULTIPLY_ADD"_s);
		graph.Link(NodeOutput { separate, "Z"_s }, v, "Value") iferr_return;
		graph.SetInput(v, "Value_001", -scale);
		graph.SetInput(v, "Value_002", 1.0 - shift);
		const maxon::Int lookup = graph.Add("ShaderNodeCombineXYZ") iferr_return;
		graph.Link(NodeOutput { u, "Value"_s }, lookup, "X") iferr_return;
		graph.Link(NodeOutput { v, "Value"_s }, lookup, "Y") iferr_return;
		inputs.lookup = NodeOutput { lookup, "Vector"_s };

		NodeOutput factor;
		maxon::Float64 constant = 1.0;
		if (texture)
		{
			const OctaneValue value = shaders.EvaluateAt(texture, inputs.lookup, "the volume's Texture") iferr_return;
			if (value.valid && value.IsConstant())
			{
				constant = maxon::Clamp01((value.value.x + value.value.y + value.value.z) / 3.0);
				if (gamma != 1.0 && constant > 0.0)
					constant = maxon::Pow(constant, 1.0 / gamma);
			}
			else if (value.valid)
			{
				// The mean of the texture's colour, held to 0..1, to 1 / gamma.
				const maxon::Int mean = graph.Add("ShaderNodeVectorMath") iferr_return;
				graph.SetProperty(mean, "operation", "DOT_PRODUCT"_s);
				graph.Link(value.out, mean, "Vector") iferr_return;
				graph.SetInput(mean, "Vector_001", cinema::Vector(1.0 / 3.0));
				factor = MathNode(graph, "MULTIPLY", NodeOutput { mean, "Value"_s }, 1.0, NodeOutput(), true) iferr_return;
				if (gamma != 1.0)
				{
					factor = MathNode(graph, "POWER", factor, 1.0 / gamma) iferr_return;
				}
			}
		}
		const NodeOutput feathered = FeatherNodes(graph, generated, feather) iferr_return;
		if (feathered.IsValid())
		{
			if (factor.IsValid())
			{
				factor = MathNode(graph, "MULTIPLY", factor, 0.0, feathered) iferr_return;
			}
			else
			{
				factor = MathNode(graph, "MULTIPLY", feathered, constant) iferr_return;
			}
		}
		else if (!factor.IsValid() && constant != 1.0)
		{
			const maxon::Int value = graph.Add("ShaderNodeMath") iferr_return;
			graph.SetProperty(value, "operation", "ADD"_s);
			graph.SetInput(value, "Value", constant);
			graph.SetInput(value, "Value_001", 0.0);
			factor = NodeOutput { value, "Value"_s };
		}
		inputs.absorption = factor;
		inputs.scattering = factor;
		return maxon::OK;
	}) iferr_return;
	written.written = true;
	return written;
}

// --- the walk's leaf ---------------------------------------------------------------------------------------

maxon::Result<void> SceneExporter::AddOctaneVolumeLeaf(cinema::BaseObject* op, const cinema::Matrix& mg, const Inherited& inherited, const maxon::String& path,
	maxon::UInt64 key, maxon::Bool inCache)
{
	iferr_scope;
	if (inherited.instanceSet != NOTOK)
	{
		_notes.Append(FormatString("Volume \"@\": an Octane volume inside a multi-instance is not exported.", op->GetName())) iferr_return;
		return maxon::OK;
	}
	// A material on the volume does nothing in Octane (measured: a red diffuse material on a fog volume left its transmittance as it was).
	for (const cinema::BaseTag* tag = op->GetFirstTag(); tag; tag = tag->GetNext())
	{
		if (tag->IsInstanceOf(Ttexture))
		{
			_notes.Append(FormatString("Volume \"@\": its material is not used; Octane shades a volume object by its Volume Medium alone.", op->GetName())) iferr_return;
			break;
		}
	}
	Leaf leaf;
	leaf.kind = LEAF::OCTANE_VOLUME;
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
	leaf.linkTag = inherited.linkTag;
	leaf.shadowLinkTag = inherited.shadowLinkTag;
	leaf.visibility = inherited.visibility;
	_leaves.Append(std::move(leaf)) iferr_return;
	return maxon::OK;
}

} // namespace cyclesrender
