// SPDX-License-Identifier: Apache-2.0
// The test hook's commands for converting a material (0.4.0; ipr_testhook.h): "roundtrip" translates each material of
// the active document, writes the translation as a material of Cycles nodes (materials/cycles_graph_writer.h) and translates
// that again, without a Blender; "places" reads where the Node Editor keeps a node's place (nodespace/node_place.h). And the
// command "Convert to Cycles Material" (0.4.0; materials/convert_command.h): "convertfolder" answers its folder question
// without a dialog, "convertlast" tells what its last run did, "convertkinds" the kind of every material, "convertoptions" shows its
// options dialog for a screenshot. And the conversion from Cycles nodes (0.4.0; materials/convert_from_cycles.h): "convertfrom"
// converts one material and inserts the result, "cyclesview" tells how the shared view reads a material of Cycles nodes.

#include "c4d.h"
#include "c4d_basematerial.h"
#include "maxon/graph.h"
#include "maxon/material/datadescription_material_standard_surface.h"
#include "maxon/material/materialexport.h"
#include "maxon/material/materialimport.h"
#include "maxon/material/materialparameter.h"
#include "maxon/nodesgraph.h"

#include "../materials/convert_command.h"
#include "../materials/convert_from_cycles.h"
#include "../materials/convert_material.h"
#include "../materials/cycles_graph_writer.h"
#include "../materials/exchange_material.h"
#include "../materials/material_export.h"
#include "../materials/octane_writer.h"
#include "../nodespace/cycles_nodes.h"
#include "../nodespace/node_place.h"
#include "../scene/scene_writer.h"
#include "../sdk_compat.h"
#include "../session/json_writer.h"
#include "ipr_testhook.h"

namespace cyclesrender
{

// The test's keeper: copies a file of the session into a folder the test chose, under the suggested name.
class FolderKeeper : public TextureKeeper
{
public:
	explicit FolderKeeper(const maxon::String& folder) : _folder(folder) { }

	virtual maxon::Result<maxon::String> Keep(const ImageInfo& image, const maxon::String& suggestedName) override
	{
		const cinema::Filename target = cinema::Filename(_folder) + cinema::Filename(suggestedName);
		if (!cinema::GeFExist(target) && !cinema::GeFCopyFile(cinema::Filename(image.path), target, GE_FCOPY_OVERWRITE))
			return maxon::String();
		return target.GetString();
	}

private:
	maxon::String _folder;
};

static void WriteNames(JsonWriter& json, const maxon::Char* key, const maxon::BaseArray<maxon::String>& names)
{
	json.BeginArray(key);
	for (const maxon::String& name : names)
		json.String(nullptr, name);
	json.EndArray();
}

// The options of "roundtrip": [eevee] [insert] [noplaces] [nonames] [keep <folder>] (keep last: the folder may hold spaces).
struct RoundTripOptions
{
	maxon::Bool eevee = false;
	maxon::Bool insert = false;
	maxon::Bool places = true;
	maxon::Bool names = true;
	maxon::String keep;
};

// One material there and back: {"name", "type", "a", "images_a", "warnings_a", "reads_a", "announced_a", "converted", "report",
// "b", "images_b", "warnings_b", "reads_b", "announced_b"}.
static maxon::Result<void> RoundTripOne(JsonWriter& json, cinema::BaseDocument* doc, cinema::BaseMaterial* material, const RoundTripOptions& options)
{
	iferr_scope;
	json.String("name", material->GetName());
	json.String("type", material->GetTypeName());

	SceneWriter writerA(true);
	MaterialExporter exporterA(writerA, doc);
	exporterA.SetEevee(options.eevee);
	maxon::BaseArray<MaterialLayer> layers;
	MaterialLayer layer;
	layer.material = material;
	layers.Append(layer) iferr_return;
	TranslatedMaterial a;
	exporterA.Translate(layers, a) iferr_return;
	exporterA.WriteTranslated(a, "a"_s);
	json.Raw("a", writerA.GetItemsJson("material"));
	json.Raw("images_a", writerA.GetItemsJson("image"));
	WriteNames(json, "warnings_a", writerA.GetWarnings());
	WriteNames(json, "reads_a", a.reads);
	WriteNames(json, "announced_a", a.announced);

	FolderKeeper keeper(options.keep);
	CyclesGraphOptions writing;
	writing.keeper = options.keep.IsPopulated() ? &keeper : nullptr;
	writing.places = options.places;
	writing.names = options.names;
	ConvertReport report;
	cinema::BaseMaterial* converted = WriteCyclesMaterial(exporterA, a, writing, report) iferr_return;
	finally
	{
		cinema::BaseMaterial::Free(converted);
	};
	json.Bool("converted", converted != nullptr);
	json.BeginObject("report");
	json.Int("nodes", report.nodes);
	json.Int("wires", report.wires);
	json.Int("files", report.files);
	json.Bool("empty", report.empty);
	WriteNames(json, "lines", report.lines);
	json.BeginArray("texels");
	for (const FrozenTexel& texel : report.texels)
	{
		json.BeginObject();
		json.String("image", texel.image);
		json.String("path", texel.path);
		json.Int("width", texel.width);
		json.Int("height", texel.height);
		json.EndObject();
	}
	json.EndArray();
	json.BeginArray("kept");
	for (const KeptFile& kept : report.kept)
	{
		json.BeginObject();
		json.String("image", kept.image);
		json.String("path", kept.path);
		json.EndObject();
	}
	json.EndArray();
	json.EndObject();
	if (!converted)
		return maxon::OK;

	SceneWriter writerB(true);
	MaterialExporter exporterB(writerB, doc);
	exporterB.SetEevee(options.eevee);
	layers[0].material = converted;
	TranslatedMaterial b;
	exporterB.Translate(layers, b) iferr_return;
	exporterB.WriteTranslated(b, "b"_s);
	json.Raw("b", writerB.GetItemsJson("material"));
	json.Raw("images_b", writerB.GetItemsJson("image"));
	WriteNames(json, "warnings_b", writerB.GetWarnings());
	WriteNames(json, "reads_b", b.reads);
	WriteNames(json, "announced_b", b.announced);

	if (options.insert)
	{
		// Beside its original, for a test that renders the two.
		converted->SetName(maxon::String(material->GetName()) + " (Cycles)"_s);
		doc->InsertMaterial(converted, material);
		converted = nullptr;
	}
	return maxon::OK;
}

maxon::String RoundTripAnswer(const maxon::String& argument)
{
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	if (!doc)
		return "{\"problem\":\"no document\"}"_s;
	RoundTripOptions options;
	maxon::String rest = argument;
	maxon::Int at = 0;
	if (rest.Find("keep "_s, &at))
	{
		options.keep = rest.GetPart(at + 5, rest.GetLength() - at - 5);
		rest = rest.GetPart(0, at);
	}
	options.eevee = rest.Find("eevee"_s, nullptr);
	options.insert = rest.Find("insert"_s, nullptr);
	options.places = !rest.Find("noplaces"_s, nullptr);
	options.names = !rest.Find("nonames"_s, nullptr);

	// The materials as they are now: those inserted on the way are not converted again.
	maxon::BaseArray<cinema::BaseMaterial*> materials;
	for (cinema::BaseMaterial* material = doc->GetFirstMaterial(); material; material = material->GetNext())
	{
		iferr (materials.Append(material))
			return "{\"problem\":\"no memory\"}"_s;
	}
	JsonWriter json;
	json.BeginObject();
	json.BeginArray("materials");
	for (cinema::BaseMaterial* material : materials)
	{
		json.BeginObject();
		iferr (RoundTripOne(json, doc, material, options))
			json.String("problem", err.GetMessage());
		json.EndObject();
	}
	json.EndArray();
	json.EndObject();
	if (options.insert)
		cinema::EventAdd();
	return json.GetText();
}

static maxon::Result<maxon::String> Places(const maxon::String& name)
{
	iferr_scope;
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	cinema::BaseMaterial* material = doc ? doc->GetFirstMaterial() : nullptr;
	while (material && material->GetName() != name)
		material = material->GetNext();
	if (!material || material->GetType() != Mmaterial)
		return "{\"problem\":\"no node material of that name\"}"_s;
	const cinema::NodeMaterial* const nodes = static_cast<const cinema::NodeMaterial*>(material);
	JsonWriter json;
	json.BeginObject();
	json.BeginArray("nodes");
	for (const maxon::Char* space : { CYCLES_NODESPACE_ID, "com.redshift3d.redshift4c4d.class.nodespace", "net.maxon.nodespace.standard" })
	{
		if (!nodes->HasSpace(maxon::Id(space)))
			continue;
		const maxon::nodes::NodesGraphModelRef model = nodes->GetGraph(maxon::Id(space)) iferr_return;
		model.GetViewRoot().GetInnerNodes(maxon::NODE_KIND::NODE, false, [&json](const maxon::GraphNode& node) -> maxon::Result<maxon::Bool>
			{
				json.BeginObject();
				json.String("id", node.GetId().ToString());
				json.Raw("place", DescribeNodePlace(node));
				json.EndObject();
				return true;
			}) iferr_return;
	}
	json.EndArray();
	json.EndObject();
	return json.GetText();
}

maxon::String PlacesAnswer(const maxon::String& name)
{
	iferr (const maxon::String answer = Places(name))
		return FormatString("{\"problem\":@}", JsonQuoted(err.GetMessage()));
	return answer;
}

maxon::String ConvertFolderAnswer(const maxon::String& argument)
{
	if (argument == "ask"_s)
		SetConvertFolderAnswer(CONVERTFOLDER::ASK, maxon::String());
	else if (argument == "refuse"_s)
		SetConvertFolderAnswer(CONVERTFOLDER::REFUSE, maxon::String());
	else
		SetConvertFolderAnswer(CONVERTFOLDER::FOLDER, argument);
	return "{\"problem\":\"\"}"_s;
}

maxon::String ConvertLastAnswer()
{
	const ConvertRun& run = GetLastConvertRun();
	JsonWriter json;
	json.BeginObject();
	json.Int("command", run.command);
	WriteNames(json, "made", run.made);
	json.Int("converted", run.converted);
	json.Int("with_notes", run.withNotes);
	json.Int("passed_cycles", run.passedCycles);
	json.Int("passed_not_loaded", run.passedNotLoaded);
	json.Int("passed_other", run.passedOther);
	json.Int("passed_not_cycles", run.passedNotCycles);
	json.Int("passed_world", run.passedWorld);
	json.Int("failed", run.failed);
	json.Int("tags", run.tags);
	json.Int("files_copied", run.filesCopied);
	json.Int("files_reused", run.filesReused);
	json.Int("questions", run.questions);
	json.String("folder", run.folder);
	json.Bool("replace", run.replace);
	json.Bool("replace_option", GetConvertReplaceOnObjects(run.command ? run.command : ID_CONVERT_TO_CYCLES_MATERIAL));
	json.Bool("replace_option_redshift", GetConvertReplaceOnObjects(ID_CONVERT_TO_REDSHIFT_MATERIAL));
	json.Bool("replace_option_octane", GetConvertReplaceOnObjects(ID_CONVERT_TO_OCTANE_MATERIAL));
	json.Bool("replace_option_standard", GetConvertReplaceOnObjects(ID_CONVERT_TO_STANDARD_NODE_MATERIAL));
	json.String("status", run.status);
	WriteNames(json, "console", run.console);
	json.EndObject();
	return json.GetText();
}

maxon::String ConvertKindsAnswer()
{
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	JsonWriter json;
	json.BeginObject();
	json.BeginArray("materials");
	for (cinema::BaseMaterial* material = doc ? doc->GetFirstMaterial() : nullptr; material; material = material->GetNext())
	{
		const CONVERTIBLE kind = GetConvertibleKind(material);
		json.BeginObject();
		json.String("name", material->GetName());
		json.Int("type", material->GetType());
		json.String("type_name", material->GetTypeName());
		json.String("kind", DescribeConvertibleKind(kind));
		json.Bool("convertible", CanConvert(kind));
		json.EndObject();
	}
	json.EndArray();
	json.EndObject();
	return json.GetText();
}

maxon::String ConvertOptionsAnswer(const maxon::String& argument)
{
	// "show" or "show <command id>"
	cinema::Int32 command = ID_CONVERT_TO_CYCLES_MATERIAL;
	if (argument.StartsWith("show "_s))
		command = cinema::Int32(ResultOr(argument.GetPart(5, argument.GetLength() - 5).ToInt32(), cinema::Int32(ID_CONVERT_TO_CYCLES_MATERIAL)));
	const maxon::Bool open = ShowConvertOptionsDialog(argument.StartsWith("show"_s), command);
	return FormatString("{\"problem\":\"\",\"open\":@}", open ? "true"_s : "false"_s);
}

// The material of that name in the active document, or nullptr.
static cinema::BaseMaterial* MaterialNamed(cinema::BaseDocument* doc, const maxon::String& name)
{
	cinema::BaseMaterial* material = doc ? doc->GetFirstMaterial() : nullptr;
	while (material && material->GetName() != name)
		material = material->GetNext();
	return material;
}

static maxon::Result<maxon::String> ConvertFrom(const maxon::String& argument)
{
	iferr_scope;
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	maxon::Int space = NOTOK;
	if (!argument.Find(" "_s, &space))
		return "{\"problem\":\"convertfrom <target> <material name>\"}"_s;
	const maxon::String targetName = argument.GetPart(0, space);
	const maxon::String name = argument.GetPart(space + 1, argument.GetLength() - space - 1);
	CONVERT_TARGET target = CONVERT_TARGET::REDSHIFT;
	if (targetName == "octane"_s)
		target = CONVERT_TARGET::OCTANE;
	else if (targetName == "standard"_s)
		target = CONVERT_TARGET::STANDARD_NODES;
	else if (targetName != "redshift"_s)
		return "{\"problem\":\"no such target\"}"_s;
	cinema::BaseMaterial* const material = MaterialNamed(doc, name);
	if (!material)
		return "{\"problem\":\"no material of that name\"}"_s;
	ConvertFromCyclesOptions options;
	options.eevee = ConvertOptions::FromDocument(doc).eevee;
	ConvertReport report;
	maxon::BaseArray<cinema::BaseMaterial*> made;
	finally
	{
		for (cinema::BaseMaterial* one : made)
			cinema::BaseMaterial::Free(one);
	};
	ConvertFromCyclesMaterial(doc, material, target, options, made, report) iferr_return;
	JsonWriter json;
	json.BeginObject();
	json.BeginArray("made");
	cinema::BaseMaterial* after = material;
	for (maxon::Int i = 0; i < made.GetCount(); ++i)
	{
		const maxon::String mainName = FormatString("@ (", name) + GetConvertTargetName(target) + ")"_s;
		if (i == 0)
			made[i]->SetName(mainName);
		else
			made[i]->SetName(FormatString("@ @", mainName, made[i]->GetName()));   // as the command names the parts: "Gold (Octane) A"
		json.String(nullptr, made[i]->GetName());
		doc->InsertMaterial(made[i], after);
		after = made[i];
		made[i] = nullptr;
	}
	json.EndArray();
	json.BeginObject("report");
	json.Int("nodes", report.nodes);
	json.Int("wires", report.wires);
	json.Int("files", report.files);
	json.Bool("empty", report.empty);
	WriteNames(json, "lines", report.lines);
	json.EndObject();
	json.Int("octane_pins_written_directly", GetOctanePinsWrittenDirectly());
	json.String("problem", maxon::String());
	json.EndObject();
	cinema::EventAdd();
	return json.GetText();
}

maxon::String ConvertFromAnswer(const maxon::String& argument)
{
	iferr (const maxon::String answer = ConvertFrom(argument))
		return FormatString("{\"problem\":@}", JsonQuoted(err.GetMessage()));
	return answer;
}

static maxon::Result<maxon::String> CyclesView(const maxon::String& name)
{
	iferr_scope;
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	cinema::BaseMaterial* const material = MaterialNamed(doc, name);
	if (!material)
		return "{\"problem\":\"no material of that name\"}"_s;
	SceneWriter writer(true);
	MaterialExporter exporter(writer, doc);
	maxon::BaseArray<MaterialLayer> layers;
	MaterialLayer layer;
	layer.material = material;
	layers.Append(layer) iferr_return;
	TranslatedMaterial translated;
	exporter.Translate(layers, translated) iferr_return;
	CyclesGraphView view;
	view.Init(exporter, translated) iferr_return;
	JsonWriter json;
	json.BeginObject();
	auto output = [&json](const maxon::Char* key, const NodeOutput& out)
	{
		json.BeginObject(key);
		json.Int("node", out.node);
		json.String("socket", out.socket);
		json.EndObject();
	};
	output("surface", view.surface);
	output("volume", view.volume);
	output("displacement", view.displacement);
	json.Int("output", view.output);
	json.String("refusal", GetConvertFromRefusal(material) == CONVERT_FROM_REFUSAL::NONE ? ""_s
		: GetConvertFromRefusal(material) == CONVERT_FROM_REFUSAL::WORLD ? "world"_s : "not_cycles"_s);
	json.BeginArray("nodes");
	for (maxon::Int i = 0; i < view.GetNodeCount(); ++i)
	{
		json.BeginObject();
		json.String("type", view.GetType(i));
		json.String("label", view.GetLabel(i));
		const CyclesNode* const definition = view.GetDefinition(i);
		json.BeginObject("inputs");
		for (maxon::Int k = 0; definition && k < definition->inputCount; ++k)
		{
			const CyclesSocket& socket = definition->inputs[k];
			const NodeOutput wire = view.GetWireAt(i, k);
			if (wire.IsValid())
			{
				json.String(socket.identifier, FormatString("@.", wire.node) + wire.socket);
			}
			else if (socket.kind == 'c' || socket.kind == 'v')
			{
				const cinema::Vector v = view.GetVector(i, socket.identifier);
				const maxon::Float64 values[3] = { v.x, v.y, v.z };
				json.Floats(socket.identifier, values, 3);
			}
			else if (socket.kind == 'f' || socket.kind == 'i' || socket.kind == 'b')
			{
				json.Float(socket.identifier, view.GetFloat(i, socket.identifier));
			}
		}
		json.EndObject();
		json.BeginObject("settings");
		for (maxon::Int k = 0; definition && k < definition->propertyCount; ++k)
		{
			const maxon::String identifier(definition->properties[k].identifier);
			if (identifier.Find(":"_s, nullptr) || definition->properties[k].kind == 'u' || definition->properties[k].kind == 'k' || definition->properties[k].kind == 'o')
				continue;
			json.String(definition->properties[k].identifier, view.GetOption(i, definition->properties[k].identifier));
		}
		json.EndObject();
		if (const ImageInfo* const image = view.GetImage(i))
		{
			json.String("image", image->path);
			json.String("colorspace", image->colorspace);
		}
		if (view.Is(i, "ShaderNodeTexImage"))
		{
			const UvPlacement placement = ReadUvPlacement(view, view.GetWire(i, "Vector")) iferr_return;
			json.BeginObject("placement");
			const maxon::Float64 m[6] = { placement.m[0][0], placement.m[0][1], placement.m[1][0], placement.m[1][1], placement.t[0], placement.t[1] };
			json.Floats("m_t", m, 6);
			json.Bool("known", placement.known);
			json.String("problem", placement.problem);
			json.EndObject();
		}
		json.EndObject();
	}
	json.EndArray();
	json.String("problem", maxon::String());
	json.EndObject();
	return json.GetText();
}

maxon::String CyclesViewAnswer(const maxon::String& name)
{
	iferr (const maxon::String answer = CyclesView(name))
		return FormatString("{\"problem\":@}", JsonQuoted(err.GetMessage()));
	return answer;
}

// "importsurface <name> <r> <g> <b> <metalness> <roughness> <specular>": Cinema 4D's own importer of a Standard Surface description
// into the Standard node space (maxon::material::NodeMaterialImporter), the mirror of the exchange "Convert to Cycles Material" reads, for deciding how "Convert to Standard Node Material" writes.
static maxon::Result<maxon::String> ImportSurface(const maxon::String& argument)
{
	iferr_scope;
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	if (!doc)
		return "{\"problem\":\"no document\"}"_s;
	maxon::BaseArray<maxon::String> parts;
	argument.Split(" "_s, true, parts) iferr_return;
	if (parts.GetCount() != 7)
		return "{\"problem\":\"importsurface <name> <r> <g> <b> <metalness> <roughness> <specular>\"}"_s;
	maxon::Float64 values[6];
	for (maxon::Int i = 0; i < 6; ++i)
		values[i] = ResultOr(parts[i + 1].ToFloat64(), maxon::Float64(0.0));
	namespace surface = maxon::MATERIAL::PORTBUNDLE::STANDARDSURFACE;
	maxon::material::MaterialExchangeData data;
	data._materialTypeId = surface::GetId();
	data._parameters = maxon::material::ParameterStorageInterface::LoadDefaults(data._materialTypeId) iferr_return;
	maxon::material::ParameterStorageInterface::Insert(data._parameters, surface::BASE_COLOR, maxon::Color(values[0], values[1], values[2]), true, 0) iferr_return;
	maxon::material::ParameterStorageInterface::Insert(data._parameters, surface::METALNESS, maxon::Float(values[3]), true, 0) iferr_return;
	maxon::material::ParameterStorageInterface::Insert(data._parameters, surface::SPECULAR_ROUGHNESS, maxon::Float(values[4]), true, 0) iferr_return;
	maxon::material::ParameterStorageInterface::Insert(data._parameters, surface::SPECULAR, maxon::Float(values[5]), true, 0) iferr_return;
	maxon::DataDictionary config;
	config.Set(maxon::material::IMPORT::CONFIG::NODESPACEID, maxon::Id("net.maxon.nodespace.standard")) iferr_return;
	cinema::BaseMaterial* const material = maxon::material::NodeMaterialImporter().CreateMaterial(data, *doc, config) iferr_return;
	if (!material)
		return "{\"problem\":\"the importer made nothing\"}"_s;
	if (!material->GetDocument())
		doc->InsertMaterial(material);
	material->SetName(parts[0]);
	cinema::EventAdd();
	return "{\"problem\":\"\"}"_s;
}

maxon::String ImportSurfaceAnswer(const maxon::String& argument)
{
	iferr (const maxon::String answer = ImportSurface(argument))
		return FormatString("{\"problem\":@}", JsonQuoted(err.GetMessage()));
	return answer;
}

// "exchange <name>": Cinema 4D's exchange description of the material as it arrives (0.4.0; materials/exchange_material.h),
// before anything of the reader: every parameter with its value as text, every texture with its kind and, for a buffer, its mean
// and corner pixel, every instruction.
static maxon::Result<maxon::String> ExchangeDump(const maxon::String& name)
{
	iferr_scope;
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	cinema::BaseMaterial* const material = MaterialNamed(doc, name);
	if (!material)
		return "{\"problem\":\"no material of that name\"}"_s;
	maxon::Id space = cinema::GetActiveNodeSpaceId();
	const cinema::NodeMaterial* const nodeMaterial = static_cast<const cinema::NodeMaterial*>(material);
	for (const maxon::Id& candidate : { maxon::Id("com.redshift3d.redshift4c4d.class.nodespace"), maxon::Id("net.maxon.nodespace.standard") })
	{
		if (nodeMaterial->HasSpace(candidate))
		{
			space = candidate;
			break;
		}
	}
	maxon::DataDictionary config;
	maxon::material::MaterialTypesMap types;
	types.Insert(maxon::MATERIAL::PORTBUNDLE::STANDARDSURFACE::GetId(), maxon::material::MaterialTypeSupport::DIRECT) iferr_return;
	config.Set(maxon::material::EXPORT::CONFIG::MATERIALTYPESWITHSUPPORT, std::move(types)) iferr_return;
	config.Set(maxon::material::EXPORT::CONFIG::NODESPACEID, space) iferr_return;
	config.Set(maxon::material::EXPORT::CONFIG::TEXTUREDIMENSIONS, maxon::IntVector2d(16, 16)) iferr_return;
	config.Set(maxon::material::EXPORT::CONFIG::TEXTURESUPPORT,
		maxon::material::EXPORT::TextureSupport::TEXTUREBUFFER | maxon::material::EXPORT::TextureSupport::IMAGEREFERENCE) iferr_return;
	const maxon::material::MaterialExchangeData data = maxon::material::MaterialExportInterface::Export(*material, config) iferr_return;

	JsonWriter json;
	json.BeginObject();
	json.String("type", data._materialTypeId.ToString());
	json.String("space", space.ToString());
	maxon::Bool measured = false;
	json.Bool("curve", ExchangeAppliesSrgbCurve(&measured));
	json.Bool("curve_measured", measured);
	json.BeginArray("parameters");
	for (const auto& entry : data._parameters)
	{
		const maxon::String key = entry.first.ToString();
		maxon::String value = entry.second.ToString();
		maxon::UInt stamp = 0;
		ifnoerr (const maxon::material::PackedConstantParameter& packed = entry.second.Get<maxon::material::PackedConstantParameter>())
		{
			value = (packed._isConstant ? ""_s : "textured "_s) + packed._value.ToString();
			stamp = packed._dynamicTimestamp;
		}
		json.BeginObject();
		json.String("id", key);
		json.String("value", value);
		json.Int("stamp", maxon::Int64(stamp));
		json.EndObject();
	}
	json.EndArray();
	json.BeginArray("textures");
	for (const auto& entry : data._textures)
	{
		json.BeginObject();
		json.String("id", entry.GetKey().ToString());
		const maxon::Data& textureData = entry.GetValue();
		ifnoerr (const maxon::material::ImageReference& reference = textureData.Get<maxon::material::ImageReference>())
		{
			json.String("file", reference._absolutePath.ToString());
		}
		ifnoerr (const maxon::material::TextureBuffer& buffer = textureData.Get<maxon::material::TextureBuffer>())
		{
			if (buffer._pixels.GetPointer() && buffer._pixels->GetCount() > 0)
			{
				maxon::Float64 mean[4] = { 0.0, 0.0, 0.0, 0.0 };
				for (const maxon::Vector4d32& pixel : *buffer._pixels)
				{
					mean[0] += pixel.x;
					mean[1] += pixel.y;
					mean[2] += pixel.z;
					mean[3] += pixel.w;
				}
				for (maxon::Float64& value : mean)
					value /= maxon::Float64(buffer._pixels->GetCount());
				const maxon::Vector4d32& first = (*buffer._pixels)[0];
				const maxon::Vector4d32& last = (*buffer._pixels)[buffer._pixels->GetCount() - 1];
				const maxon::Float64 corners[8] = { first.x, first.y, first.z, first.w, last.x, last.y, last.z, last.w };
				json.Int("width", buffer._dimensions.x);
				json.Int("height", buffer._dimensions.y);
				json.Floats("mean", mean, 4);
				json.Floats("first_last", corners, 8);
			}
		}
		json.EndObject();
	}
	json.EndArray();
	json.BeginArray("instructions");
	if (const auto* const instructions = ExchangeInstructions<maxon::material::InstructionSet>(data))
	{
		for (const auto& entry : *instructions)
		{
			for (const maxon::material::InstructionData& instruction : entry.GetValue()._instructions)
			{
				json.BeginObject();
				json.String("parameter", entry.GetKey().ToString());
				json.String("id", instruction._id.ToString());
				json.String("value", instruction._value.ToString());
				json.Bool("texture", instruction._isForTexture);
				json.EndObject();
			}
		}
	}
	json.EndArray();
	json.String("problem", maxon::String());
	json.EndObject();
	return json.GetText();
}

maxon::String ExchangeAnswer(const maxon::String& name)
{
	iferr (const maxon::String answer = ExchangeDump(name))
		return FormatString("{\"problem\":@}", JsonQuoted(err.GetMessage()));
	return answer;
}

} // namespace cyclesrender
