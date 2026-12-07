// SPDX-License-Identifier: Apache-2.0
// The test hook's commands for converting a material (0.4.0, C1; ipr_testhook.h): "roundtrip" translates each material of
// the active document, writes the translation as a material of Cycles nodes (materials/cycles_graph_writer.h) and translates
// that again, without a Blender; "places" reads where the Node Editor keeps a node's place (nodespace/node_place.h). And the
// command "Convert to Cycles Material" (0.4.0, C2; materials/convert_command.h): "convertfolder" answers its folder question
// without a dialog, "convertlast" tells what its last run did, "convertkinds" the kind of every material, "convertoptions" shows its
// options dialog for a screenshot.

#include "c4d.h"
#include "c4d_basematerial.h"
#include "maxon/graph.h"
#include "maxon/nodesgraph.h"

#include "../materials/convert_command.h"
#include "../materials/convert_material.h"
#include "../materials/cycles_graph_writer.h"
#include "../materials/material_export.h"
#include "../nodespace/cycles_nodes.h"
#include "../nodespace/node_place.h"
#include "../scene/scene_writer.h"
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
	WriteNames(json, "made", run.made);
	json.Int("converted", run.converted);
	json.Int("with_notes", run.withNotes);
	json.Int("passed_cycles", run.passedCycles);
	json.Int("passed_not_loaded", run.passedNotLoaded);
	json.Int("passed_other", run.passedOther);
	json.Int("failed", run.failed);
	json.Int("tags", run.tags);
	json.Int("files_copied", run.filesCopied);
	json.Int("files_reused", run.filesReused);
	json.Int("questions", run.questions);
	json.String("folder", run.folder);
	json.Bool("replace", run.replace);
	json.Bool("replace_option", GetConvertReplaceOnObjects());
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
	const maxon::Bool open = ShowConvertOptionsDialog(argument == "show"_s);
	return FormatString("{\"problem\":\"\",\"open\":@}", open ? "true"_s : "false"_s);
}

} // namespace cyclesrender
