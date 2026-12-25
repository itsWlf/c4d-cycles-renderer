// SPDX-License-Identifier: Apache-2.0
// The IPR's test hook: commands from test scripts, and the status they get back as JSON
// (ipr_testhook.h). Only active with the development setting g_cyclesRenderIprTest.

#include "c4d.h"
#include "c4d_basematerial.h"
#include "maxon/configuration.h"
#include "maxon/derived_nodeattributes.h"
#include "maxon/file_utilities.h"
#include "maxon/nodesgraph.h"
#include "maxon/splinemapper.h"

#include "../ids.h"
#include "../materials/cycles_curves.h"
#include "../nodespace/cycles_nodes.h"
#include "../nodespace/object_link.h"
#include "../nodespace/osl_script.h"
#include "../nodespace/path_commands.h"
#include "maxon/node_spaces.h"
#include "maxon/nodeslib.h"
#include "../session/json_writer.h"
#include "ipr_add.h"
#include "ipr_controller.h"
#include "ipr_dialog.h"
#include "ipr_image_area.h"
#include "ipr_navigation.h"
#include "ipr_testhook.h"
#include "ipr_trace.h"
#include "viewport_ipr.h"
#include "../materials/baked_files.h"
#include "../platform/process_stats.h"
#include "../platform/shared_memory.h"
#include "../objects/proxy_command.h"
#include "../objects/splat_object.h"
#include "../objects/scatter_object.h"
#include "../scene/fog_export.h"
#include "../scene/proxy_export.h"
#include "../scene/scene_exporter.h"
#include "../materials/material_export.h"
#include "../nodegraph_panel/panel_testhook.h"
#include "../prefs/devices.h"
#include "../prefs/settings.h"
#include "../sdk_compat.h"
#include "../session/blender_install.h"
#include "../tags/focus_picker.h"
#include "../texture_import/import_testhook.h"

MAXON_CONFIGURATION_BOOL(g_cyclesRenderIprTest, false, maxon::CONFIGURATION_CATEGORY::DEVELOPMENT,
	"Cycles Render: accept IPR commands from test scripts through the plugin's preferences container.");

namespace cyclesrender
{

// Keys in the plugin's preferences container, next to the settings of prefs/settings.cpp.
static const maxon::Int32 KEY_COMMAND = 9000;
static const maxon::Int32 KEY_ANSWER = 9001;

static const maxon::Char* StateName(IPRSTATE state)
{
	switch (state)
	{
		case IPRSTATE::STOPPED: return "stopped";
		case IPRSTATE::STARTING: return "starting";
		case IPRSTATE::RUNNING: return "running";
		case IPRSTATE::PAUSED: return "paused";
		case IPRSTATE::FAILED: return "failed";
	}
	return "";
}

static const maxon::Char* ViewName(VIEWSTATE state)
{
	switch (state)
	{
		case VIEWSTATE::STOPPED: return "stopped";
		case VIEWSTATE::RENDERING: return "rendering";
		case VIEWSTATE::PAUSED: return "paused";
		case VIEWSTATE::DONE: return "done";
	}
	return "";
}

static cinema::BaseObject* FindCameraByName(cinema::BaseObject* first, const maxon::String& name)
{
	for (cinema::BaseObject* op = first; op; op = op->GetNext())
	{
		if ((op->GetType() == Ocamera || op->GetType() == Orscamera) && op->GetName() == name)
			return op;
		if (cinema::BaseObject* const found = FindCameraByName(op->GetDown(), name))
			return found;
	}
	return nullptr;
}

// The newest frame as "CRF1", width, height, then RGB float32 with the top row first: the
// format the test scripts read.
static maxon::Result<void> SaveFrame(const Frame& frame, const maxon::String& path)
{
	iferr_scope;

	maxon::BaseArray<maxon::Char> bytes;
	const maxon::Int pixelCount = maxon::Int(frame.width) * frame.height;
	bytes.Resize(12 + pixelCount * 3 * SIZEOF(maxon::Float32)) iferr_return;
	const maxon::UInt32 header[2] = { maxon::UInt32(frame.width), maxon::UInt32(frame.height) };
	maxon::MemCopyType(bytes.GetFirst(), "CRF1", 4);
	maxon::MemCopyType(bytes.GetFirst() + 4, reinterpret_cast<const maxon::Char*>(header), 8);
	maxon::Float32* const out = reinterpret_cast<maxon::Float32*>(bytes.GetFirst() + 12);
	for (maxon::Int i = 0; i < pixelCount; ++i)
	{
		out[i * 3 + 0] = frame.pixels[i * 4 + 0];
		out[i * 3 + 1] = frame.pixels[i * 4 + 1];
		out[i * 3 + 2] = frame.pixels[i * 4 + 2];
	}
	maxon::FileUtilities::WriteArray(maxon::Url(path), maxon::Block<maxon::Char>(bytes.GetFirst(), bytes.GetCount())) iferr_return;
	return maxon::OK;
}

// The newest frame as the IPR window shows it (DisplayTransform for the active document, without
// the window's darkened border), in the same file format with the display values 0..255 as 0..1.
static maxon::Result<void> SaveDisplay(const Frame& frame, const maxon::String& path)
{
	iferr_scope;

	DisplayTransform transform;
	transform.Update(cinema::GetActiveDocument()) iferr_return;
	Frame shown;
	shown.width = frame.width;
	shown.height = frame.height;
	shown.frameId = frame.frameId;
	const maxon::Int pixelCount = maxon::Int(frame.width) * frame.height;
	shown.pixels.Resize(pixelCount * 4) iferr_return;
	for (maxon::Int i = 0; i < pixelCount; ++i)
	{
		maxon::UChar bytes[3];
		transform.Apply(frame.pixels.GetFirst() + i * 4, bytes);
		for (maxon::Int c = 0; c < 3; ++c)
			shown.pixels[i * 4 + c] = maxon::Float32(bytes[c]) / 255.0f;
		shown.pixels[i * 4 + 3] = 1.0f;
	}
	return SaveFrame(shown, path);
}

// The newest frame as the window's "Save Image" writes it (CreateFrameBitmap, 32-bit EXR), for
// the whole frame.
static maxon::Result<void> SavePicture(const Frame& frame, const maxon::String& path)
{
	iferr_scope;

	cinema::BaseBitmap* bitmap = CreateFrameBitmap(frame, 0, 0, frame.width, frame.height, cinema::GetActiveDocument());
	if (!bitmap)
		return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
	const maxon::Bool saved = bitmap->Save(cinema::Filename(path), FILTER_EXR, nullptr, cinema::SAVEBIT::USE32BITCHANNELS) == cinema::IMAGERESULT::OK;
	cinema::BaseBitmap::Free(bitmap);
	if (!saved)
		return maxon::IoError(MAXON_SOURCE_LOCATION, maxon::Url(path), "the picture could not be saved"_s);
	return maxon::OK;
}

// The numbers of "a,b,c" (CurveCommand).
static maxon::Result<maxon::BaseArray<maxon::Float>> Numbers(const maxon::String& text)
{
	iferr_scope;
	maxon::BaseArray<maxon::Float> numbers;
	text.Split(","_s, true, [&numbers](const maxon::String& part) -> maxon::Result<maxon::Bool>
		{
			iferr_scope;
			const maxon::Float number = part.ToFloat() iferr_return;
			numbers.Append(number) iferr_return;
			return true;
		}) iferr_return;
	return numbers;
}

// "curve <node> <port> [<knots> [<range>]]" (ipr_testhook.h): sets and reads a curve setting of a
// Cycles node, because Python cannot make a maxon::SplineMapper.
static maxon::Result<maxon::String> CurveCommand(const maxon::String& argument)
{
	iferr_scope;
	maxon::BaseArray<maxon::String> parts;
	argument.Split(" "_s, true, [&parts](const maxon::String& part) -> maxon::Result<maxon::Bool>
		{
			iferr_scope;
			if (part.IsPopulated())
			{
				parts.Append(part) iferr_return;
			}
			return true;
		}) iferr_return;
	if (parts.GetCount() < 2)
		return "{\"problem\":\"curve <node> <port> [<knots> [<range>]]\"}"_s;
	maxon::Id nodeId;
	nodeId.Init(parts[0]) iferr_return;
	maxon::Id portId;
	portId.Init(parts[1]) iferr_return;

	const maxon::Id space(CYCLES_NODESPACE_ID);
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	for (cinema::BaseMaterial* material = doc ? doc->GetFirstMaterial() : nullptr; material; material = material->GetNext())
	{
		if (!material->IsInstanceOf(Mmaterial))
			continue;
		const cinema::NodeMaterial* const nodeMaterial = static_cast<const cinema::NodeMaterial*>(material);
		if (!nodeMaterial->HasSpace(space))
			continue;
		const maxon::nodes::NodesGraphModelRef model = nodeMaterial->GetGraph(space) iferr_return;
		if (!model)
			continue;
		const maxon::GraphNode node = model.GetViewRoot().FindChild(nodeId) iferr_return;
		if (!node.IsValid())
			continue;
		const maxon::GraphNode inputs = node.GetInputs() iferr_return;
		const maxon::GraphNode port = inputs.FindChild(portId) iferr_return;
		if (!port.IsValid())
			continue;
		const maxon::IdAndVersion asset = OptOrDefault(node.GetValue<decltype(maxon::nodes::AssetId)>()) iferr_return;
		const CyclesNode* const definition = FindCyclesNode(asset.Get<0>());
		const CyclesProperty* property = nullptr;
		for (maxon::Int i = 0; definition && i < definition->propertyCount; ++i)
		{
			if (definition->properties[i].kind == 'k' && maxon::CString(definition->properties[i].port) == portId.ToCString())
				property = &definition->properties[i];
		}
		if (!property)
			return "{\"problem\":\"that port is no curve of a Cycles node\"}"_s;
		maxon::Vector2d areaMin;
		maxon::Vector2d areaMax;
		GetCyclesCurveArea(*property, areaMin, areaMax);

		if (parts.GetCount() > 2)
		{
			// "x,y,kind[,left x,left y,right x,right y];..." with kind b (Bezier), l (linear) or c
			// (cubic), or "none"; then the range "min x,min y,max x,max y" (0,0,1,1 if not given,
			// the only one Cinema 4D's control keeps).
			maxon::SplineMapper spline = maxon::SplineMapper::Create() iferr_return;
			maxon::Vector2d min(0.0, 0.0);
			maxon::Vector2d max(1.0, 1.0);
			if (parts.GetCount() > 3)
			{
				const maxon::BaseArray<maxon::Float> range = Numbers(parts[3]) iferr_return;
				if (range.GetCount() == 4)
				{
					min = maxon::Vector2d(range[0], range[1]);
					max = maxon::Vector2d(range[2], range[3]);
				}
			}
			spline.SetRange(min, max) iferr_return;
			if (parts[2] != "none"_s)
			{
				maxon::Int index = 0;
				parts[2].Split(";"_s, true, [&spline, &index](const maxon::String& text) -> maxon::Result<maxon::Bool>
					{
						iferr_scope;
						// The third field is a letter, so the fields are read one by one.
						maxon::BaseArray<maxon::String> fields;
						text.Split(","_s, true, [&fields](const maxon::String& field) -> maxon::Result<maxon::Bool>
							{
								iferr_scope;
								fields.Append(field) iferr_return;
								return true;
							}) iferr_return;
						if (fields.GetCount() < 2)
							return true;
						maxon::SplineMapperKnot knot;
						knot.position.x = fields[0].ToFloat() iferr_return;
						knot.position.y = fields[1].ToFloat() iferr_return;
						const maxon::String kind = fields.GetCount() > 2 ? fields[2] : "b"_s;
						knot.interpolation = kind == "l"_s ? maxon::SPLINEMAPPER_KNOT_INTERPOLATION_TYPE::LINEAR
							: kind == "c"_s ? maxon::SPLINEMAPPER_KNOT_INTERPOLATION_TYPE::CUBIC : maxon::SPLINEMAPPER_KNOT_INTERPOLATION_TYPE::BEZIER;
						if (fields.GetCount() > 6)
						{
							knot.tangentLeft.x = fields[3].ToFloat() iferr_return;
							knot.tangentLeft.y = fields[4].ToFloat() iferr_return;
							knot.tangentRight.x = fields[5].ToFloat() iferr_return;
							knot.tangentRight.y = fields[6].ToFloat() iferr_return;
						}
						++index;
						knot.flags = maxon::SPLINEMAPPER_KNOT_FLAGS(index << 16);
						spline.InsertKnot(index - 1, knot) iferr_return;
						return true;
					}) iferr_return;
			}
			maxon::GraphTransaction transaction = model.BeginTransaction() iferr_return;
			port.SetPortValue(spline) iferr_return;
			transaction.Commit() iferr_return;
		}

		// What the port holds now, how Cinema 4D evaluates it, and what the exporter sends.
		const maxon::Opt<const maxon::SplineMapper&> value = port.GetEffectivePortValue<maxon::SplineMapper>() iferr_return;
		if (!value)
			return "{\"problem\":\"the port has no value\"}"_s;
		maxon::SplineMapper sorted = *value;
		sorted.SortKnots() iferr_return;
		maxon::Vector2d min;
		maxon::Vector2d max;
		sorted.GetRange(min, max);
		maxon::Float from = min.x;
		maxon::Float to = max.x;
		JsonWriter json;
		json.BeginObject();
		json.String("material", material->GetName());
		const maxon::Float64 range[4] = { min.x, min.y, max.x, max.y };
		json.Floats("range", range, 4);
		const maxon::Float64 area[4] = { areaMin.x, areaMin.y, areaMax.x, areaMax.y };
		json.Floats("area", area, 4);
		json.Float("tension", sorted.GetTension());
		json.BeginArray("knots");
		for (const maxon::SplineMapperKnot& knot : sorted.GetKnots())
		{
			// x, y, interpolation (0 Bezier, 1 linear, 2 cubic), left tangent, right tangent, flags
			const maxon::Float64 numbers[8] = { knot.position.x, knot.position.y, maxon::Float64(maxon::Int(knot.interpolation)), knot.tangentLeft.x,
				knot.tangentLeft.y, knot.tangentRight.x, knot.tangentRight.y, maxon::Float64(maxon::Int(knot.flags)) };
			json.Floats(nullptr, numbers, 8);
			from = maxon::Min(from, knot.position.x);
			to = maxon::Max(to, knot.position.x);
		}
		json.EndArray();
		// Cinema 4D's own evaluation at 1001 even positions across the span (range and knots).
		json.BeginArray("c4d");
		for (maxon::Int i = 0; i <= 1000; ++i)
		{
			const maxon::Float x = from + (to - from) * maxon::Float(i) / 1000.0;
			const maxon::Float64 point[2] = { x, sorted.GetPoint(x).y };
			json.Floats(nullptr, point, 2);
		}
		json.EndArray();
		CurvePoints sent;
		maxon::BaseArray<maxon::String> problems;
		SampleCurve(*value, areaMin, areaMax, sent, problems) iferr_return;
		json.BeginArray("sent");
		for (const maxon::Vector2d& point : sent.points)
		{
			const maxon::Float64 numbers[2] = { point.x, point.y };
			json.Floats(nullptr, numbers, 2);
		}
		json.EndArray();
		json.BeginArray("problems");
		for (const maxon::String& problem : problems)
			json.String(nullptr, problem);
		json.EndArray();
		json.EndObject();
		return json.GetText();
	}
	return "{\"problem\":\"no Cycles node of that id with that port in the materials of the active document\"}"_s;
}

// The graph of the first material of the active document in the Cycles node space.
static maxon::Result<maxon::nodes::NodesGraphModelRef> FirstCyclesGraph(maxon::String& materialName)
{
	iferr_scope;
	const maxon::Id space(CYCLES_NODESPACE_ID);
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	for (cinema::BaseMaterial* material = doc ? doc->GetFirstMaterial() : nullptr; material; material = material->GetNext())
	{
		if (!material->IsInstanceOf(Mmaterial))
			continue;
		const cinema::NodeMaterial* const nodeMaterial = static_cast<const cinema::NodeMaterial*>(material);
		if (!nodeMaterial->HasSpace(space))
			continue;
		const maxon::nodes::NodesGraphModelRef model = nodeMaterial->GetGraph(space) iferr_return;
		if (model)
		{
			materialName = material->GetName();
			return model;
		}
	}
	return maxon::nodes::NodesGraphModelRef();
}

// "imagedrop <file>", "pathcommand relative|absolute <node id>", "path <node id>", "oslread <node id>" (ipr_testhook.h):
// what Cinema 4D does with an image dropped on the Node Editor, as far as a script can reach it,
// the two path buttons of the image nodes, and the button of an OSL Script node.
static maxon::Result<maxon::String> ImageNodeCommand(const maxon::String& command, const maxon::String& argument)
{
	iferr_scope;
	maxon::String materialName;
	const maxon::nodes::NodesGraphModelRef model = FirstCyclesGraph(materialName) iferr_return;
	if (!model)
		return "{\"problem\":\"the active document has no material of Cycles nodes\"}"_s;
	JsonWriter json;
	json.BeginObject();
	json.String("material", materialName);

	if (command == "imagedrop"_s)
	{
		// What the space tells Cinema 4D (NODESPACE::IMAGENODEASSETID, IMAGENODEPORTS), used as the
		// drop uses it: a node of that asset, the file in the second port. (The drop itself, a mouse
		// over the Node Editor, cannot be made by a script.)
		const maxon::DataDictionary spaceData = maxon::nodes::NodeSpaceHelpersInterface::GetNodeSpaceData(maxon::Id(CYCLES_NODESPACE_ID));
		const maxon::Id asset = spaceData.Get(maxon::nodes::NODESPACE::IMAGENODEASSETID, maxon::Id());
		const maxon::nodes::NODESPACE::ImageNodePortTuple ports = spaceData.Get(maxon::nodes::NODESPACE::IMAGENODEPORTS, maxon::nodes::NODESPACE::ImageNodePortTuple());
		json.String("asset", asset.ToString());
		const maxon::NodePath* const paths[4] = { &ports.first, &ports.second, &ports.third, &ports.fourth };
		json.BeginArray("ports");
		for (const maxon::NodePath* path : paths)
			json.String(nullptr, path->IsEmpty() ? maxon::String() : maxon::String(path->GetLastId().ToCString()));
		json.EndArray();
		if (asset.IsEmpty() || ports.second.IsEmpty())
		{
			json.String("problem", "the space names no image node"_s);
			json.EndObject();
			return json.GetText();
		}
		const maxon::nodes::NodeTemplate nodeTemplate = maxon::nodes::NodesLib::LoadTemplate(maxon::AssetInterface::GetBuiltinRepository(), asset) iferr_return;
		maxon::GraphTransaction transaction = model.BeginTransaction() iferr_return;
		const maxon::GraphNode node = model.AddChild(maxon::Id(), nodeTemplate) iferr_return;
		const maxon::GraphNode outputs = node.GetOutputs() iferr_return;
		const maxon::GraphNode inputs = node.GetInputs() iferr_return;
		const maxon::GraphNode result = outputs.FindChild(ports.first.GetLastId()) iferr_return;
		const maxon::GraphNode file = inputs.FindChild(ports.second.GetLastId()) iferr_return;
		const maxon::GraphNode first = inputs.FindChild(ports.third.GetLastId()) iferr_return;
		const maxon::GraphNode last = inputs.FindChild(ports.fourth.GetLastId()) iferr_return;
		json.Bool("ports_found", result.IsValid() && file.IsValid() && first.IsValid() && last.IsValid());
		if (file.IsValid())
		{
			maxon::Url url;
			url.SetSystemPath(argument) iferr_return;
			file.SetPortValue(url) iferr_return;
		}
		transaction.Commit() iferr_return;
		json.String("node", maxon::String(node.GetId().ToCString()));
	}
	else
	{
		maxon::String nodeName = argument;
		maxon::Bool relative = true;
		if (command == "pathcommand"_s)
		{
			maxon::Int space = 0;
			if (!argument.Find(" "_s, &space))
				return "{\"problem\":\"pathcommand relative|absolute <node id>\"}"_s;
			relative = argument.GetLeftPart(space) == "relative"_s;
			nodeName = argument.GetRightPart(space + 1);
		}
		maxon::Id nodeId;
		nodeId.Init(nodeName) iferr_return;
		const maxon::GraphNode node = model.GetViewRoot().FindChild(nodeId) iferr_return;
		if (!node.IsValid())
			return "{\"problem\":\"no node of that id\"}"_s;
		if (command == "pathcommand"_s)
		{
			const maxon::String result = InvokePathCommand(relative, model, node) iferr_return;
			json.String("result", result);
		}
		if (command == "oslread"_s)
		{
			const maxon::String result = InvokeReadOslScript(model, node) iferr_return;
			json.String("result", result);
			json.EndObject();
			return json.GetText();
		}
		const maxon::GraphNode inputs = node.GetInputs() iferr_return;
		const maxon::GraphNode file = inputs.FindChild(maxon::Id("prop.image_file")) iferr_return;
		maxon::Url url;
		if (file.IsValid())
		{
			url = file.GetEffectivePortValue<maxon::Url>().GetValueOr(maxon::Url()) iferr_return;
		}
		json.String("scheme", url.GetScheme().ToString());
		json.String("path", url.GetPath());
	}
	json.EndObject();
	return json.GetText();
}

// The bytes of an object's marker as hex, for a probe of what a link field's Uuid is made of.
static maxon::String MarkerText(const cinema::BaseObject* op)
{
	void* data = nullptr;
	maxon::Int32 size = 0;
	op->GetMarker().GetMemory(data, size);
	static const maxon::Char* const DIGITS = "0123456789abcdef";
	maxon::String text;
	const maxon::UChar* const bytes = static_cast<const maxon::UChar*>(data);
	for (maxon::Int32 i = 0; bytes && i < size; ++i)
	{
		const maxon::Char pair[3] = { DIGITS[bytes[i] >> 4], DIGITS[bytes[i] & 15], 0 };
		text += maxon::String(pair);
	}
	return text;
}

static const cinema::BaseObject* FindObjectNamed(const cinema::BaseObject* op, const maxon::String& name);

// The first material of Cycles nodes of @p doc, or nullptr.
static cinema::BaseMaterial* FirstCyclesMaterial(cinema::BaseDocument* doc)
{
	const maxon::Id space(CYCLES_NODESPACE_ID);
	for (cinema::BaseMaterial* material = doc ? doc->GetFirstMaterial() : nullptr; material; material = material->GetNext())
	{
		if (material->IsInstanceOf(Mmaterial) && static_cast<const cinema::NodeMaterial*>(material)->HasSpace(space))
			return material;
	}
	return nullptr;
}

// "handle <object> [<index> <x> <y> <z>]" (ipr_testhook.h): the handles an object of the plugin offers in the viewport
// (ObjectData::GetHandleCount, GetHandle) and, with an index and a place, that handle moved there as a drag of it
// ends: in one undo step, GetHandle and SetHandle as Cinema 4D's own MoveHandle calls them.
static maxon::Result<maxon::String> HandleCommand(const maxon::String& argument)
{
	iferr_scope;
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	maxon::BaseArray<maxon::String> parts;
	argument.Split(" "_s, true, [&parts](const maxon::String& part) -> maxon::Result<maxon::Bool>
		{
			iferr_scope;
			if (part.IsPopulated())
			{
				parts.Append(part) iferr_return;
			}
			return true;
		}) iferr_return;
	cinema::BaseObject* const op = doc && !parts.IsEmpty() ? doc->SearchObject(parts[0]) : nullptr;
	// Only the plugin's own objects: another module's ObjectData must not be called from this one (GetNodeData, c4d_baselist.h).
	const maxon::Int32 type = op ? op->GetType() : 0;
	const maxon::Bool own = type == ID_LIGHT_OBJECT || type == ID_FOG_OBJECT || type == ID_ENVIRONMENT_OBJECT || type == ID_SCATTER_OBJECT ||
		type == ID_PROXY_OBJECT || type == ID_SPLAT_OBJECT;
	cinema::ObjectData* const data = own ? op->GetNodeData<cinema::ObjectData>() : nullptr;
	if (!data)
		return "{\"problem\":\"handle <object> [<index> <x> <y> <z>]: no such object of a plugin\"}"_s;
	maxon::Bool moved = false;
	if (parts.GetCount() >= 5)
	{
		const cinema::Int32 index = parts[1].ToInt32() iferr_return;
		const maxon::Float x = parts[2].ToFloat() iferr_return;
		const maxon::Float y = parts[3].ToFloat() iferr_return;
		const maxon::Float z = parts[4].ToFloat() iferr_return;
		const cinema::Vector p(x, y, z);
		if (index >= 0 && index < data->GetHandleCount(op))
		{
			doc->StartUndo();
			doc->AddUndo(cinema::UNDOTYPE::CHANGE_SMALL, op);
			cinema::HandleInfo info;
			data->GetHandle(op, index, info);
			data->SetHandle(op, index, p, info);
			op->SetDirty(cinema::DIRTYFLAGS::DATA);
			doc->EndUndo();
			cinema::EventAdd();
			moved = true;
		}
	}
	JsonWriter json;
	json.BeginObject();
	json.Bool("moved", moved);
	const cinema::Int32 count = data->GetHandleCount(op);
	json.Int("count", count);
	json.BeginArray("handles");
	for (cinema::Int32 i = 0; i < count; ++i)
	{
		cinema::HandleInfo info;
		data->GetHandle(op, i, info);
		const maxon::Float64 values[6] = { info.position.x, info.position.y, info.position.z, info.direction.x, info.direction.y, info.direction.z };
		json.Floats(nullptr, values, 6);
	}
	json.EndArray();
	json.EndObject();
	return json.GetText();
}

// "objectlink probe <object>", "objectlink set <node id> [<object>]", "objectlink get <node id>" (ipr_testhook.h): a
// setting of a Cycles node that links an object of the scene (nodespace/object_link.h), as far as a script cannot
// reach it (it cannot drop an object into the field, and Python has no conversion between the field's Uuid and an object).
static maxon::Result<maxon::String> ObjectLinkCommand(const maxon::String& argument)
{
	iferr_scope;
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	cinema::BaseMaterial* const material = FirstCyclesMaterial(doc);
	if (!material)
		return "{\"problem\":\"the active document has no material of Cycles nodes\"}"_s;
	maxon::String verb = argument;
	maxon::String rest;
	maxon::Int space = 0;
	if (argument.Find(" "_s, &space))
	{
		verb = argument.GetLeftPart(space);
		rest = argument.GetRightPart(space + 1);
	}
	JsonWriter json;
	json.BeginObject();
	json.String("material", material->GetName());
	if (verb == "probe"_s)
	{
		// What the Uuid is made of, and what it finds again in the document and in a copy of it.
		cinema::BaseObject* const op = const_cast<cinema::BaseObject*>(FindObjectNamed(doc->GetFirstObject(), rest));
		if (!op)
			return "{\"problem\":\"no object of that name in the active document\"}"_s;
		const maxon::Uuid link = MakeObjectLink(material, op) iferr_return;
		const maxon::Uuid again = MakeObjectLink(material, op) iferr_return;
		json.String("uuid", link.ToString());
		json.Bool("same_uuid_again", link.ToString() == again.ToString());
		json.String("marker", MarkerText(op));
		json.String("guid", maxon::String::UIntToString(op->GetGUID()));
		const cinema::BaseObject* const back = FindLinkedObject(material, link) iferr_return;
		json.Bool("back_is_object", back == op);
		cinema::BaseDocument* copy = static_cast<cinema::BaseDocument*>(doc->GetClone(cinema::COPYFLAGS::NONE, nullptr));
		if (copy)
		{
			const cinema::BaseObject* const twin = FindObjectNamed(copy->GetFirstObject(), rest);
			const cinema::BaseObject* const inCopy = FindLinkedObject(FirstCyclesMaterial(copy), link) iferr_return;
			json.Bool("copy_resolves", inCopy != nullptr);
			json.Bool("copy_is_twin", inCopy && inCopy == twin);
			json.String("copy_marker", twin ? MarkerText(twin) : maxon::String());
			json.String("copy_guid", twin ? maxon::String::UIntToString(twin->GetGUID()) : maxon::String());
			cinema::BaseDocument::Free(copy);
		}
		// Another object (a copy of it, in no document): another key.
		cinema::BaseObject* loose = static_cast<cinema::BaseObject*>(op->GetClone(cinema::COPYFLAGS::NONE, nullptr));
		if (loose)
		{
			iferr (const maxon::Uuid looseLink = MakeObjectLink(material, loose))
			{
				json.String("clone_problem", err.GetMessage());
			}
			else
			{
				json.String("clone_uuid", looseLink.ToString());
				const cinema::BaseObject* const looseBack = FindLinkedObject(material, looseLink) iferr_return;
				json.Bool("clone_resolves", looseBack != nullptr);
			}
			json.String("clone_marker", MarkerText(loose));
			cinema::BaseObject::Free(loose);
		}
		// A key the material does not hold.
		maxon::Uuid unknown;
		unknown.CreateId() iferr_return;
		const cinema::BaseObject* const unknownBack = FindLinkedObject(material, unknown) iferr_return;
		json.Bool("unknown_resolves", unknownBack != nullptr);
		json.EndObject();
		return json.GetText();
	}
	if (verb != "set"_s && verb != "get"_s)
		return "{\"problem\":\"objectlink probe <object> | set <node id> [<object>] | get <node id>\"}"_s;
	maxon::String nodeName = rest;
	maxon::String objectName;
	if (verb == "set"_s && rest.Find(" "_s, &space))
	{
		nodeName = rest.GetLeftPart(space);
		objectName = rest.GetRightPart(space + 1);
	}
	const maxon::nodes::NodesGraphModelRef model = static_cast<const cinema::NodeMaterial*>(material)->GetGraph(maxon::Id(CYCLES_NODESPACE_ID)) iferr_return;
	if (!model)
		return "{\"problem\":\"the material has no graph\"}"_s;
	maxon::Id nodeId;
	nodeId.Init(nodeName) iferr_return;
	const maxon::GraphNode node = model.GetViewRoot().FindChild(nodeId) iferr_return;
	if (!node.IsValid())
		return "{\"problem\":\"no node of that id\"}"_s;
	const maxon::GraphNode inputs = node.GetInputs() iferr_return;
	maxon::GraphNode port = inputs.FindChild(maxon::Id("prop.object")) iferr_return;
	if (!port.IsValid())
		return "{\"problem\":\"the node has no prop.object\"}"_s;
	if (verb == "set"_s)
	{
		cinema::BaseObject* op = nullptr;
		if (objectName.IsPopulated())
		{
			op = const_cast<cinema::BaseObject*>(FindObjectNamed(doc->GetFirstObject(), objectName));
			if (!op)
				return "{\"problem\":\"no object of that name in the active document\"}"_s;
		}
		const maxon::Uuid link = MakeObjectLink(material, op) iferr_return;
		maxon::GraphTransaction transaction = model.BeginTransaction() iferr_return;
		port.SetPortValue(link) iferr_return;
		transaction.Commit() iferr_return;
		port = inputs.FindChild(maxon::Id("prop.object")) iferr_return;
	}
	const maxon::Uuid stored = port.GetEffectivePortValue<maxon::Uuid>().GetValueOr(maxon::Uuid()) iferr_return;
	json.String("uuid", stored.IsEmpty() ? maxon::String() : stored.ToString());
	const cinema::BaseObject* const found = FindLinkedObject(material, stored) iferr_return;
	json.String("object", found ? maxon::String(found->GetName()) : maxon::String());
	json.EndObject();
	return json.GetText();
}

// The status's fields of the export of a Blender file (IprController::ExportBlendFile, 0.4.0).
static void WriteExportStatus(JsonWriter& json, IprController& ipr)
{
	static const maxon::Char* const STATES[] = { "none", "running", "done", "failed" };
	const IprExportStatus& status = ipr.GetExportStatus();
	json.String("export_state", maxon::String(STATES[maxon::ClampValue(maxon::Int(status.state), maxon::Int(0), maxon::Int(3))]));
	json.String("export_path", status.result.path.IsPopulated() ? status.result.path : status.path);
	json.String("export_message", status.message);
	json.String("export_text", ipr.GetExportText());
	json.Bool("export_stale", status.stale);
	json.Bool("export_possible", ipr.CanExportBlendFile());
	json.Int("export_bytes", status.result.bytes);
	json.Float("export_seconds", status.result.seconds);
	json.Float("export_round_trip", status.finished > 0.0 ? status.finished - status.started : 0.0);
	json.Int("export_packed", status.result.packed);
	json.BeginArray("export_files");
	for (const maxon::String& file : status.result.files)
		json.String(nullptr, file);
	json.EndArray();
	json.BeginArray("export_warnings");
	for (const maxon::String& warning : status.result.warnings)
		json.String(nullptr, warning);
	json.EndArray();
}

// The status's fields of what renders, as Blender reported it, and the status line's words for it (which also say
// how an export of a Blender file goes).
static void WriteDeviceStatus(JsonWriter& json, IprController& ipr, const Frame* shown)
{
	const IprDeviceInfo device = ipr.GetDeviceInfo();
	json.String("device", device.device);
	json.String("device_engine", device.engine);
	json.String("device_type", device.backend);
	json.String("device_names", device.devices);
	json.Int("device_threads", device.threads);
	json.String("display_gpu", device.displayGpu);
	json.String("device_text", ipr.GetDeviceText());
	json.String("window_device_text", GetIprDialogDeviceText());
	json.String("osl_notice", ipr.GetOslNotice());
	json.String("window_osl_notice", GetIprDialogOslNotice());
	json.Int("threads_free", GetIprThreadsFree());
	json.Int("logical_processors", platform::GetLogicalProcessorCount());
	json.Int("c4d_priority", ipr.GetOwnPriority());
	json.Int("blender_priority", ipr.GetBlenderPriority());
	json.Int("blender_priority_now", platform::GetProcessPriorityRank(ipr.GetBlenderProcessId()));
	json.Int("blender_pid", ipr.GetBlenderProcessId());
	// For tests that read the newest published frame themselves (without a window), and the one
	// the window shows.
	json.String("state_block", ipr.GetSessionToken().IsEmpty() ? maxon::String() : "cyclesrender_"_s + ipr.GetSessionToken() + "_state"_s);
	json.Int("shown_frame", shown ? maxon::Int64(shown->frameId) : 0);
	// The status line also says how an export of a Blender file goes.
	WriteExportStatus(json, ipr);
}

// What the window tells the controller while a change is in progress, without the window:
// "redrawn" is EVMSG_DOCUMENTRECALCULATED (the next tick looks at the document's change counters),
// "step" a tool's step (IprController::FollowStep, a whole export allowed), "evaluated" a step inside an
// evaluation of the document, as the scene hook's (no whole export), "unevaluated" the same as a frame's
// call makes it in a modal loop (no whole export, and no cache of the document is read),
// "quiet <seconds>" sets the time until a step may collect objects again (the guard of heavy meshes; 0:
// at once). False for any other command.
static maxon::Bool RunFollowCommand(const maxon::String& command, const maxon::String& argument, IprController& ipr)
{
	if (command == "redrawn"_s)
	{
		ipr.NoteRedraw();
	}
	else if (command == "step"_s)
	{
		ipr.FollowStep(true);
	}
	else if (command == "evaluated"_s)
	{
		ipr.FollowStep(false);
	}
	else if (command == "unevaluated"_s)
	{
		ipr.FollowStep(false, false);
	}
	else if (command == "quiet"_s)
	{
		iferr (const maxon::Float64 seconds = argument.ToFloat64())
			return false;
		ipr.SetMeshQuietForTest(seconds);
	}
	else
	{
		return false;
	}
	return true;
}

// The status's fields of what the IPR did with the last changes.
static void WriteFollowStatus(JsonWriter& json, IprController& ipr)
{
	json.Bool("optimized_updates", GetIprOptimizedUpdates());
	json.Bool("manual_refresh", ipr.IsManualRefresh());
	json.Bool("refresh_waiting", ipr.IsRefreshWaiting());
	json.Int("hairs_generated", ipr.GetLastExportStats().hairsGenerated);
	json.Int("hairs_kept", ipr.GetLastExportStats().hairsKept);
	json.Int("gated", ipr.GetGatedCount());
	json.Int("alone", ipr.GetAloneCount());
	json.Int("settled", ipr.GetSettleCount());
	json.Bool("settle_pending", ipr.IsSettlePending());
	json.Bool("whole_needed", ipr.WasWholeNeeded());
	json.Float("alone_ms", ipr.GetLastAloneMilliseconds());
	json.Int("alone_objects", ipr.GetLastAloneObjects());
	json.Int("alone_owners", ipr.GetLastAloneOwners());
	json.Int("alone_meshes", ipr.GetLastAloneMeshes());
	json.Int("alone_kept", ipr.GetLastAloneKept());
	json.Int("postponed", ipr.GetPostponedCount());
	json.Int("whole_reason", maxon::Int(ipr.GetLastWholeReason()));
	json.Float("mesh_quiet_ms", ipr.GetMeshQuietMilliseconds());
	json.Int("objects_followed", ipr.GetFollowedObjectCount());
	json.Int("nodes_followed", ipr.GetFollowedNodeCount());
	json.Int("meshes_by_data_hash", ipr.GetLastExportStats().meshesByDataHash);
}

// The mean RGB of @p frame on a coarse grid, which is enough to tell pictures apart and cheap for large frames.
static void MeanOfFrame(const Frame& frame, maxon::Float64* mean)
{
	const maxon::Int pixelCount = maxon::Int(frame.width) * frame.height;
	const maxon::Int step = pixelCount > 40000 ? pixelCount / 40000 : 1;
	maxon::Int counted = 0;
	for (maxon::Int i = 0; i < pixelCount; i += step, ++counted)
	{
		mean[0] += frame.pixels[i * 4 + 0];
		mean[1] += frame.pixels[i * 4 + 1];
		mean[2] += frame.pixels[i * 4 + 2];
	}
	if (counted > 0)
	{
		mean[0] /= maxon::Float64(counted);
		mean[1] /= maxon::Float64(counted);
		mean[2] /= maxon::Float64(counted);
	}
}

// The test hook's "fognoise": what the last export of a Cycles Fog with a voxel grid (a noise, a texture or
// both) measured.
static maxon::String FogNoiseAnswer()
{
	const FogNoiseStats stats = GetLastFogNoiseStats();
	JsonWriter answer;
	answer.BeginObject();
	answer.BeginArray("cells");
	for (const maxon::Int32 count : stats.cells)
		answer.Int(nullptr, count);
	answer.EndArray();
	answer.Float("sample_ms", stats.sampleMs);
	answer.Float("save_ms", stats.saveMs);
	answer.Bool("reused", stats.reused);
	answer.Int("type", stats.type);
	answer.Int("seed", stats.seed);
	answer.Bool("noise", stats.noise);
	answer.Bool("textured", stats.textured);
	answer.Bool("main_thread", stats.mainThread);
	answer.Int("filled", stats.filled);
	answer.EndObject();
	return answer.GetText();
}

// The test hook's "scatter [name]": what the Cycles Scatter object of the active document named so (without a
// name: the active object) computed at its last evaluation (objects/scatter_object.h). Its copies in its own
// axes, at most SCATTER_ANSWER_COPIES of them: per copy its place, its three axes (each axis's length is the
// scale along it), its MoGraph colour and its source.
static const maxon::Int SCATTER_ANSWER_COPIES = 200000;

static const cinema::BaseObject* FindObjectNamed(const cinema::BaseObject* op, const maxon::String& name)
{
	for (; op; op = op->GetNext())
	{
		if (maxon::String(op->GetName()) == name)
			return op;
		if (const cinema::BaseObject* const found = FindObjectNamed(op->GetDown(), name))
			return found;
	}
	return nullptr;
}

// The test hook's "splat <name>": what the Cycles Splat object of the active document named so holds of its file and draws
// in the viewport (objects/splat_object.h, DescribeSplat).
static maxon::String SplatAnswer(const maxon::String& name)
{
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	cinema::BaseObject* const found = doc ? doc->SearchObject(name) : nullptr;
	cinema::BaseObject* const op = found && found->GetType() == ID_SPLAT_OBJECT ? found : nullptr;
	JsonWriter json;
	json.BeginObject();
	json.Bool("found", op != nullptr);
	if (op)
		json.Raw("splat", DescribeSplat(op));
	json.EndObject();
	return json.GetText();
}

// The test hook's "proxy [name]" and "proxyread [name]": the Cycles Proxy object of the active document named
// so (without a name: the active object) as scene/proxy_export.h describes it (DescribeProxy); "proxyread"
// first does what its button "Read File" does (ReadProxyFile: starts a Blender) and adds "read", the
// sentence for the status bar, or "error".
static maxon::String ProxyAnswer(const maxon::String& name, maxon::Bool read)
{
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	const cinema::BaseObject* const found = !doc ? nullptr : name.IsPopulated() ? FindObjectNamed(doc->GetFirstObject(), name) : doc->GetActiveObject();
	cinema::BaseObject* const op = const_cast<cinema::BaseObject*>(found && found->GetType() == ID_PROXY_OBJECT ? found : nullptr);
	JsonWriter json;
	json.BeginObject();
	json.Bool("found", op != nullptr);
	if (op && read)
	{
		iferr (const maxon::String message = ReadProxyFile(op, doc))
			json.String("error", err.GetMessage());
		else
			json.String("read", message);
	}
	if (op)
		json.Raw("proxy", DescribeProxy(op, doc));
	json.EndObject();
	return json.GetText();
}

static maxon::String ScatterAnswer(const maxon::String& name)
{
	const cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	const cinema::BaseObject* const op = !doc ? nullptr : name.IsPopulated() ? FindObjectNamed(doc->GetFirstObject(), name) : doc->GetActiveObject();
	// Held while it is read: the drawing thread may publish the next one meanwhile.
	const ScatterResultRef result = GetScatterResult(op);
	JsonWriter json;
	json.BeginObject();
	json.Bool("found", result != nullptr);
	if (result)
	{
		const ScatterCopies& copies = result->copies;
		const maxon::Int count = maxon::Min(copies.matrices.GetCount(), SCATTER_ANSWER_COPIES);
		json.Int("count", copies.matrices.GetCount());
		json.Int("candidates", result->stats.candidates);
		json.Int("placed", result->stats.placed);
		json.Int("hidden", result->stats.hidden);
		json.Int("triangles", result->stats.triangles);
		json.Int("effectors_run", result->stats.effectorsRun);
		json.Bool("fields_sampled", result->stats.fieldsSampled);
		json.Float("distribute_ms", result->stats.distributeMs);
		json.Float("effector_ms", result->stats.effectorMs);
		json.Int("evaluations", GetScatterEvaluations(op));
		json.Bool("cancelled", result->stats.cancelled);
		json.Bool("capped", result->stats.capped);
		json.Int("builds", result->builds);
		// Something the copies follow from changed after they were computed (GetCurrentScatterCopies computes them again).
		json.Bool("stale", ScatterDependencies(op, doc) != result->dependencies);
		json.BeginArray("sources");
		for (const ScatterSource& source : result->sources)
			json.String(nullptr, source.name);
		json.EndArray();
		json.BeginArray("skipped");
		for (const maxon::String& skipped : result->skipped)
			json.String(nullptr, skipped);
		json.EndArray();
		json.BeginArray("warnings");
		for (const maxon::String& warning : result->warnings)
			json.String(nullptr, warning);
		json.EndArray();
		maxon::BaseArray<maxon::Float64> positions;
		maxon::BaseArray<maxon::Float64> axes;
		maxon::BaseArray<maxon::Float64> colors;
		maxon::BaseArray<maxon::Float64> sources;
		iferr_scope_handler
		{
			return "{\"found\":false,\"error\":\"out of memory\"}"_s;
		};
		for (maxon::Int i = 0; i < count; ++i)
		{
			const cinema::Matrix& m = copies.matrices[i];
			const cinema::Vector values[4] = { m.off, m.sqmat.v1, m.sqmat.v2, m.sqmat.v3 };
			for (maxon::Int k = 0; k < 4; ++k)
			{
				maxon::BaseArray<maxon::Float64>& target = k == 0 ? positions : axes;
				target.Append(values[k].x) iferr_return;
				target.Append(values[k].y) iferr_return;
				target.Append(values[k].z) iferr_return;
			}
			colors.Append(copies.colors[i].x) iferr_return;
			colors.Append(copies.colors[i].y) iferr_return;
			colors.Append(copies.colors[i].z) iferr_return;
			sources.Append(maxon::Float64(copies.sources[i])) iferr_return;
		}
		json.Floats("positions", positions.GetFirst(), positions.GetCount());
		json.Floats("axes", axes.GetFirst(), axes.GetCount());
		json.Floats("colors", colors.GetFirst(), colors.GetCount());
		json.Floats("copy_sources", sources.GetFirst(), sources.GetCount());
	}
	json.EndObject();
	return json.GetText();
}

// "exportblend <file>": File > "Export Blender File..." without the window (IprController::ExportBlendFile). The request is
// posted; "tick" until export_state is "done" or "failed". A refusal is the problem. False for any other command.
static maxon::Bool RunExportCommand(const maxon::String& command, const maxon::String& argument, IprController& ipr, maxon::String& problem)
{
	if (command != "exportblend"_s)
		return false;
	problem = ipr.ExportBlendFile(argument);
	return true;
}

static maxon::String Execute(const maxon::String& commandLine)
{
	IprController& ipr = IprController::Get();

	maxon::String command = commandLine;
	maxon::String argument;
	maxon::Int space = 0;
	if (commandLine.Find(" "_s, &space))
	{
		command = commandLine.GetLeftPart(space);
		argument = commandLine.GetRightPart(space + 1);
	}
	maxon::Int32 number = 0;
	iferr (number = argument.ToInt32())
		number = 0;	// not every command takes a number
	maxon::String problem;
	// The newest frame: the window's, the view driver's (not taken here then), or, without either, fetched here.
	static Frame fetched;
	const Frame* const shown = IsIprInView() ? GetViewportIprFrame() : GetIprDialogFrame();
	if (!shown && ipr.ReadFrame(fetched))
		ipr.NoteFrame(fetched);
	const Frame& frame = shown ? *shown : fetched;

	if (RunIprDialogCommand(command, argument, problem) || RunExportCommand(command, argument, ipr, problem))
	{
		// A command for the window, or the export of a Blender file; it has been carried out.
	}
	else if (command == "start"_s)
	{
		ipr.Start();
	}
	else if (command == "stop"_s)
	{
		ipr.Stop();
	}
	else if (command == "pause"_s)
	{
		ipr.TogglePause();
	}
	else if (command == "reload"_s)
	{
		ipr.Reload();
	}
	else if (command == "tick"_s)
	{
		ipr.Tick();
	}
	else if (command == "changed"_s)
	{
		ipr.MarkSceneChanged();
	}
	else if (command == "navigate"_s)
	{
		// "navigate orbit|pan|dolly <x> <y> <dx> <dy> [steps] [ctrl] [cancel]": a navigating drag in the
		// picture as the window makes it (ipr_navigation.h), without the window and the mouse: it begins at
		// the image point (x, y) of the size the IPR renders at, with the picture at 100 %, and the mouse
		// goes (dx, dy) screen pixels in that many steps (1 if not given); after each the camera is sent
		// as in the window. "ctrl": Ctrl held; "cancel": ends as Escape does.
		maxon::BaseArray<maxon::String> parts;
		iferr (argument.Split(" "_s, true, parts))
			return "{\"problem\":\"no memory\"}"_s;
		if (parts.GetCount() < 5)
			return "{\"problem\":\"navigate orbit|pan|dolly <x> <y> <dx> <dy> [steps] [ctrl] [cancel]\"}"_s;
		const IPRNAV mode = parts[0] == "orbit"_s ? IPRNAV::ORBIT : parts[0] == "pan"_s ? IPRNAV::PAN : parts[0] == "dolly"_s ? IPRNAV::DOLLY : IPRNAV::NONE;
		maxon::Float64 numbers[4] = { 0.0, 0.0, 0.0, 0.0 };
		for (maxon::Int i = 0; i < 4; ++i)
			numbers[i] = ResultOr(parts[i + 1].ToFloat(), 0.0);
		const maxon::Int steps = parts.GetCount() > 5 ? maxon::ClampValue(maxon::Int(ResultOr(parts[5].ToInt(), maxon::Int64(1))), maxon::Int(1), maxon::Int(1000)) : 1;
		maxon::Bool ctrl = false;
		maxon::Bool cancel = false;
		for (maxon::Int i = 6; i < parts.GetCount(); ++i)
		{
			ctrl = ctrl || parts[i] == "ctrl"_s;
			cancel = cancel || parts[i] == "cancel"_s;
		}
		IprNavigation navigation;
		const maxon::String refused = BeginIprNavigation(navigation, mode, numbers[0], numbers[1], 0, 0, 1.0, ctrl);
		JsonWriter json;
		json.BeginObject();
		json.String("refused", refused);
		if (refused.IsEmpty())
		{
			json.String("camera", navigation.GetCamera()->GetName());
			json.Bool("editor_camera", navigation.GetView() && navigation.GetView()->GetEditorCamera() == navigation.GetCamera());
			json.Bool("picked", navigation.IsPicked());
			const maxon::Float64 pivot[3] = { navigation.GetPivot().x, navigation.GetPivot().y, navigation.GetPivot().z };
			json.Floats("pivot", pivot, 3);
			json.Float("pick_ms", navigation.GetPickMilliseconds());
			const NavigationPrefs& prefs = navigation.GetPrefs();
			json.BeginObject("prefs");
			json.Int("camera_mode", prefs.cameraMode);
			json.Int("point_of_interest", prefs.pointOfInterest);
			json.Int("cursor_placement", prefs.cursorPlacement);
			json.Int("dolly_to_cursor", prefs.dollyToCursor);
			json.Bool("reverse_orbit", prefs.reverseOrbit);
			json.Bool("trackball", prefs.trackball);
			json.Int("ctrl_modifier", prefs.ctrlModifier);
			json.Float("orbit_speed", prefs.orbitSpeed);
			json.EndObject();
			for (maxon::Int i = 0; i < steps; ++i)
			{
				navigation.Step(numbers[2] / maxon::Float64(steps), numbers[3] / maxon::Float64(steps));
				ipr.FollowCamera();
			}
			if (cancel)
				navigation.Cancel();
			else
				navigation.End();
		}
		json.EndObject();
		return json.GetText();
	}
	else if (command == "lights"_s)
	{
		// What the scene hook has done in a modal loop (FollowIprEvaluation): the lights alone.
		ipr.FollowLights();
	}
	else if (RunFollowCommand(command, argument, ipr))
	{
		// A change in progress, as the window reports it to the controller.
	}
	else if (command == "kill"_s)
	{
		ipr.KillBlenderForTest();
	}
	else if (command == "pass"_s)
	{
		ipr.SetPass(number);
	}
	else if (command == "engine"_s)
	{
		ipr.SetEngineOverride(number);
	}
	else if (command == "lock"_s)
	{
		ipr.SetCameraLock(number != 0);
	}
	else if (command == "window"_s)
	{
		ipr.ShowBlenderWindow(number != 0);
	}
	else if (command == "fitwindow"_s)
	{
		ipr.SetFitWindow(number != 0);
	}
	else if (command == "winsize"_s)
	{
		// "winsize 800x300": stands in for a window of that size when there is none.
		maxon::Int cross = 0;
		maxon::Int32 windowWidth = 0;
		maxon::Int32 windowHeight = 0;
		if (argument.Find("x"_s, &cross))
		{
			iferr (windowWidth = argument.GetLeftPart(cross).ToInt32())
				windowWidth = 0;
			iferr (windowHeight = argument.GetRightPart(cross + 1).ToInt32())
				windowHeight = 0;
		}
		ipr.SetWindowSize(windowWidth, windowHeight);
	}
	else if (command == "scale"_s)
	{
		maxon::Float64 scale = 1.0;
		iferr (scale = argument.ToFloat())
			scale = 1.0;
		ipr.SetResolutionScale(scale > 0.0 ? scale : 1.0);
	}
	else if (command == "camera"_s)
	{
		if (argument == "render"_s)
		{
			ipr.SetCamera(IPRCAMERA::RENDER_VIEW);
		}
		else if (argument == "auto"_s)
		{
			ipr.SetCamera(IPRCAMERA::AUTO);
		}
		else
		{
			cinema::BaseDocument* const doc = cinema::GetActiveDocument();
			cinema::BaseObject* const camera = doc ? FindCameraByName(doc->GetFirstObject(), argument) : nullptr;
			if (camera)
			{
				ipr.SetCamera(IPRCAMERA::OBJECT, camera);
			}
			else
			{
				problem = "no camera object of that name"_s;
			}
		}
	}
	else if (command == "frame"_s || command == "display"_s || command == "picture"_s)
	{
		if (frame.frameId == 0)
		{
			problem = "no frame yet"_s;
		}
		else if (command == "frame"_s)
		{
			iferr (SaveFrame(frame, argument))
				problem = err.GetMessage();
		}
		else if (command == "display"_s)
		{
			iferr (SaveDisplay(frame, argument))
				problem = err.GetMessage();
		}
		else
		{
			iferr (SavePicture(frame, argument))
				problem = err.GetMessage();
		}
	}
	else if (command == "free"_s)
	{
		IprController::Free();
		fetched = Frame();
		return "{\"state\":\"freed\"}"_s;
	}
	else if (command == "verify"_s)
	{
		// The active document exported whole against what Blender holds (IprController::VerifySync).
		iferr (const maxon::String answer = ipr.VerifySync())
			return FormatString("{\"problem\":@}", JsonQuoted(err.GetMessage()));
		return answer;
	}
	else if (command == "versioned"_s)
	{
		// The materials of the active document as they would be sent to a Blender of the version
		// given (BlenderVersionCode(), 502 for 5.2), whatever Blender is installed: what that version
		// lacks is left out (materials/cycles_node_material.cpp). Answers the material items and the
		// warnings.
		cinema::BaseDocument* const doc = cinema::GetActiveDocument();
		if (!doc)
			return "{\"problem\":\"no document\"}"_s;
		iferr (const maxon::Int32 code = argument.ToInt32())
			return "{\"problem\":\"versioned wants a version such as 502\"}"_s;
		ExportSettings settings;
		settings.blenderVersion = code;
		settings.blenderVersionText = BlenderVersionName(settings.blenderVersion);
		SceneExporter exporter(doc, settings);
		SceneWriter writer(true);
		iferr (exporter.Collect())
			return FormatString("{\"problem\":@}", JsonQuoted(err.GetMessage()));
		iferr (exporter.Write(writer))
			return FormatString("{\"problem\":@}", JsonQuoted(err.GetMessage()));
		JsonWriter answer;
		answer.BeginObject();
		answer.Raw("materials", writer.GetItemsJson("material"));
		answer.BeginArray("warnings");
		for (const maxon::String& warning : writer.GetWarnings())
			answer.String(nullptr, warning);
		answer.EndArray();
		answer.EndObject();
		return answer.GetText();
	}
	else if (command == "sources"_s)
	{
		// What the mesh leaves of the active document were made from (SceneExporter::GetSourceListing).
		cinema::BaseDocument* const doc = cinema::GetActiveDocument();
		if (!doc)
			return "{\"problem\":\"no document\"}"_s;
		SceneExporter exporter(doc, ExportSettings());
		iferr (exporter.Collect())
			return FormatString("{\"problem\":@}", JsonQuoted(err.GetMessage()));
		iferr (const maxon::String listing = exporter.GetSourceListing())
			return FormatString("{\"problem\":@}", JsonQuoted(err.GetMessage()));
		return listing;
	}
	else if (command == "trace"_s)
	{
		// "trace on" / "trace off" switch the timeline (ipr_trace.h) and forget it; "trace" hands it
		// over and forgets it.
		if (argument == "on"_s || argument == "off"_s)
		{
			SetIprTracing(argument == "on"_s);
			return "{\"trace\":[]}"_s;
		}
		return FormatString("{\"trace\":@,\"now\":@}", TakeIprTrace(), maxon::String::FloatToString(platform::UnixTime(), -1, 6));
	}
	else if (command == "curve"_s || command == "objectlink"_s || command == "handle"_s)
	{
		iferr (const maxon::String answer = (command == "curve"_s ? CurveCommand(argument) : command == "handle"_s ? HandleCommand(argument) : ObjectLinkCommand(argument)))
			return FormatString("{\"problem\":@}", JsonQuoted(err.GetMessage()));
		return answer;
	}
	else if (command == "add"_s)
	{
		// What the window's "Add" menu does, without the window: material, camera, camera_tag,
		// object_tag, light, light_tag, fog, environment, world_material, scatter, proxy, splat. "add follow" runs what the message plugin runs after a change
		// (c4dpy has no message loop): the render view through undo and redo of "add camera".
		if (argument == "follow"_s)
		{
			const maxon::Int set = FollowAddedCameras();
			return FormatString("{\"views_set\":@,\"switches\":@}", set, GetAddedCameraSwitchCount());
		}
		const IPRADD what = argument == "material"_s ? IPRADD::CYCLES_MATERIAL : argument == "camera"_s ? IPRADD::CAMERA_WITH_TAG
			: argument == "camera_tag"_s ? IPRADD::CAMERA_TAG : argument == "light"_s ? IPRADD::CYCLES_LIGHT
			: argument == "light_tag"_s ? IPRADD::LIGHT_TAG : argument == "fog"_s ? IPRADD::CYCLES_FOG
			: argument == "environment"_s ? IPRADD::CYCLES_ENVIRONMENT : argument == "world_material"_s ? IPRADD::CYCLES_WORLD_MATERIAL
			: argument == "scatter"_s ? IPRADD::CYCLES_SCATTER : argument == "proxy"_s ? IPRADD::CYCLES_PROXY : argument == "splat"_s ? IPRADD::CYCLES_SPLAT : IPRADD::OBJECT_TAG;
		maxon::String message;
		const maxon::Int added = AddToDocument(cinema::GetActiveDocument(), what, message);
		JsonWriter json;
		json.BeginObject();
		json.Int("added", added);
		json.String("message", message);
		json.EndObject();
		return json.GetText();
	}
	else if (command == "imagedrop"_s || command == "pathcommand"_s || command == "path"_s || command == "oslread"_s)
	{
		iferr (const maxon::String answer = ImageNodeCommand(command, argument))
			return FormatString("{\"problem\":@}", JsonQuoted(err.GetMessage()));
		return answer;
	}
	else if (command == "devices"_s)
	{
		// The Preferences page's Cycles Render Devices (prefs/devices.h): "find" asks a Blender as the
		// button does, "type <n>" chooses a type, "use <index> <0|1>" ticks a checkbox of the page,
		// "reset" forgets everything; then the settings as JSON.
		if (argument == "find"_s)
		{
			iferr (FindDevices())
				return FormatString("{\"problem\":@}", JsonQuoted(err.GetMessage()));
		}
		else if (argument.StartsWith("type "_s))
		{
			iferr (const maxon::Int type = argument.GetPart(5, argument.GetLength() - 5).ToInt())
				return "{\"problem\":\"no type\"}"_s;
			SetDeviceType(DEVICETYPE(maxon::Int32(type)));
		}
		else if (argument.StartsWith("use "_s))
		{
			maxon::BaseArray<maxon::String> parts;
			iferr (argument.Split(" "_s, true, parts))
				return "{\"problem\":\"no memory\"}"_s;
			iferr (const DeviceSettings settings = GetDeviceSettings())
				return "{\"problem\":\"no settings\"}"_s;
			iferr (const maxon::BaseArray<CyclesDevice> boxes = DevicesOfType(settings, settings.type))
				return "{\"problem\":\"no list\"}"_s;
			const maxon::Int index = parts.GetCount() == 3 ? ResultOr(parts[1].ToInt(), maxon::Int64(-1)) : -1;
			if (index < 0 || index >= boxes.GetCount())
				return "{\"problem\":\"no such checkbox\"}"_s;
			SetDeviceUse(boxes[index].id, parts[2] == "1"_s);
		}
		else if (argument == "reset"_s)
		{
			ResetDeviceSettings();
		}
		return DescribeDeviceSettings();
	}
	else if (command == "blender"_s)
	{
		// The Preferences page's Blender: "blender <path>" stores a path as the page's field
		// does, "blender none" empties it, "blender detect" is the Detect button; then what the plugin
		// makes of it: the path, the page's status line, and why no Blender can be started (empty when
		// one can, GetBlenderProblem).
		maxon::Bool detected = false;
		if (argument == "none"_s)
			SetBlenderPath(cinema::Filename());
		else if (argument == "detect"_s)
			detected = DetectAndStoreBlender();
		else if (argument.IsPopulated())
			SetBlenderPath(cinema::Filename(argument));
		JsonWriter json;
		json.BeginObject();
		json.String("path", GetBlenderPath().GetString());
		json.String("in_use", GetBlenderPathOrDetect().GetString());
		json.String("status", GetBlenderStatus());
		json.String("problem", GetBlenderProblem());
		json.Bool("detected", detected);
		json.EndObject();
		return json.GetText();
	}
	else if (command == "defaultengine"_s)
	{
		// The Preferences page's Default Engine: "defaultengine <0|1>" sets it as the page
		// does; then {"default_engine"}.
		if (argument.IsPopulated())
			SetDefaultEngine(number);
		return FormatString("{\"default_engine\":@}", GetDefaultEngine());
	}
	else if (command == "threadsfree"_s)
	{
		// The Preferences page's "CPU Threads Left Free": "threadsfree <n>" sets it as the page
		// does; then {"threads_free"}.
		if (argument.IsPopulated())
			SetIprThreadsFree(number);
		return FormatString("{\"threads_free\":@}", GetIprThreadsFree());
	}
	else if (command == "bakes"_s)
	{
		// The baked files instead of the status; "bakes check" first compares the documents with
		// the document list (as the message hook does), "bakes cleanup" first runs the clean-up of
		// earlier sessions that runs at start-up.
		if (argument == "check"_s)
			CheckOpenDocuments();
		else if (argument == "cleanup"_s)
			RemoveBakedFilesOfEarlierSessions();
		const maxon::String files = DescribeBakedFiles();
		return FormatString("{\"bakes\":@,\"store\":@}", MaterialExporter::GetBakeCount(), files);
	}
	else if (command != "status"_s)
	{
		problem = "unknown command"_s;
	}

	maxon::Float64 mean[3] = { 0.0, 0.0, 0.0 };
	MeanOfFrame(frame, mean);

	const FrameStatus status = ipr.GetStatus();
	const IprMemory memory = ipr.GetMemory();
	maxon::Int32 width = 0;
	maxon::Int32 height = 0;
	ipr.GetSize(width, height);

	JsonWriter json;
	json.BeginObject();
	json.String("state", maxon::String(StateName(ipr.GetState())));
	json.String("message", ipr.GetMessage());
	json.Bool("blender_missing", ipr.IsBlenderMissing());
	json.String("window_message", GetIprDialogMessage());
	json.String("problem", problem);
	json.Bool("idle", ipr.IsIdle());
	json.Int("frame", maxon::Int64(status.frameId));
	json.String("view", maxon::String(ViewName(status.state)));
	json.Int("sample", status.sample);
	json.Int("samples", status.samples);
	json.Int("width", status.width);
	json.Int("height", status.height);
	json.Int("wanted_width", width);
	json.Int("wanted_height", height);
	const maxon::Float64 cameraFrame[2] = { ipr.GetFraming().frameWidth, ipr.GetFraming().frameHeight };
	json.Floats("camera_frame", cameraFrame, 2);
	json.Bool("fit_window", ipr.IsFitWindow());
	json.Int("window_cameras", GetIprDialogCameraCount());
	maxon::Int32 regionX0 = 0;
	maxon::Int32 regionY0 = 0;
	maxon::Int32 regionX1 = 0;
	maxon::Int32 regionY1 = 0;
	if (ipr.GetRegion(regionX0, regionY0, regionX1, regionY1))
	{
		const maxon::Float64 region[4] = { maxon::Float64(regionX0), maxon::Float64(regionY0), maxon::Float64(regionX1), maxon::Float64(regionY1) };
		json.Floats("region", region, 4);
	}
	json.Int("frame_width", frame.width);
	json.Int("frame_height", frame.height);
	json.Float("elapsed", ipr.GetElapsedSeconds());
	json.Int("scenes_sent", ipr.GetSentSceneCount());
	json.Int("requests_sent", ipr.GetSentRequestCount());
	json.Int("changes", ipr.GetLastChangeCount());
	json.Int("meshes_exported", ipr.GetLastExportStats().meshesExported);
	json.Int("meshes_kept", ipr.GetLastExportStats().meshesKept);
	json.Int("meshes_by_identity", ipr.GetLastExportStats().meshesByIdentity);
	json.Float("export_ms", ipr.GetLastExportMilliseconds());
	json.Float("mesh_ms", ipr.GetLastExportStats().meshMilliseconds);
	json.Float("lights_ms", ipr.GetLastLightsMilliseconds());
	json.Int("lights_followed", ipr.GetFollowedLightCount());
	json.Bool("live_updates", GetIprLiveUpdates());
	WriteFollowStatus(json, ipr);
	WriteDeviceStatus(json, ipr, shown);
	json.Int("engine", ipr.GetEngine());
	json.Int("pass", ipr.GetPass());
	json.Int("pass_count", ipr.GetPasses().GetCount());
	json.Bool("locked", ipr.IsCameraLocked());
	json.Int("ram", memory.ram);
	json.Int("ram_total", memory.ramTotal);
	json.Int("vram", memory.vram);
	json.Int("vram_total", memory.vramTotal);
	json.Floats("mean", mean, 3);
	json.Int("bakes", MaterialExporter::GetBakeCount());
	maxon::Float64 zoom = 0.0;
	maxon::Float64 zoomField = 0.0;
	maxon::Float64 convertMilliseconds = 0.0;
	maxon::Bool windowOpen = false;
	GetIprDialogInfo(zoom, zoomField, convertMilliseconds, windowOpen);
	json.Float("latency_ms", ipr.GetLastLatencyMilliseconds());
	json.Floats("latency_parts_ms", ipr.GetLastLatencyParts(), 4);
	json.Bool("window_open", windowOpen);
	json.Float("zoom", zoom);
	json.Float("zoom_field", zoomField);
	json.Float("convert_ms", convertMilliseconds);
	maxon::Int32 imageLeft = 0;
	maxon::Int32 imageTop = 0;
	maxon::Int32 imageWidth = 0;
	maxon::Int32 imageHeight = 0;
	maxon::Float64 imageCenter[2] = { 0.0, 0.0 };
	if (GetIprImageScreenRect(imageLeft, imageTop, imageWidth, imageHeight, imageCenter[0], imageCenter[1]))
	{
		// Where the picture is on the screen, for tests that post mouse messages to it.
		const maxon::Float64 rect[4] = { maxon::Float64(imageLeft), maxon::Float64(imageTop), maxon::Float64(imageWidth), maxon::Float64(imageHeight) };
		json.Floats("image_rect", rect, 4);
		json.Floats("image_center", imageCenter, 2);
	}
	json.EndObject();
	return json.GetText();
}

maxon::Bool RunIprTestCommand()
{
	if (!g_cyclesRenderIprTest)
		return false;

	const cinema::BaseContainer* const stored = cinema::GetWorldPluginData(ID_CYCLES_VIDEOPOST);
	const maxon::String command = stored ? stored->GetString(KEY_COMMAND) : maxon::String();
	if (command.IsEmpty())
		return false;

	cinema::BaseContainer answer;
	answer.SetString(KEY_COMMAND, maxon::String());
	// (Answered here, beside Execute(), which is at the style check's limit of length.)
	answer.SetString(KEY_ANSWER, command.StartsWith("viewport "_s) ? ViewportIprAnswer(command.GetPart(9, command.GetLength() - 9))
		: command == "fognoise"_s ? FogNoiseAnswer()
		: command.StartsWith("focuspick "_s) ? FocusPickAnswer(command.GetPart(10, command.GetLength() - 10))
		: command == "scatter"_s ? ScatterAnswer(maxon::String())
		: command.StartsWith("scatter "_s) ? ScatterAnswer(command.GetPart(8, command.GetLength() - 8))
		: command == "proxy"_s || command == "proxyread"_s ? ProxyAnswer(maxon::String(), command == "proxyread"_s)
		: command.StartsWith("proxy "_s) ? ProxyAnswer(command.GetPart(6, command.GetLength() - 6), false)
		: command.StartsWith("proxyread "_s) ? ProxyAnswer(command.GetPart(10, command.GetLength() - 10), true)
		: command == "roundtrip"_s || command.StartsWith("roundtrip "_s) ? RoundTripAnswer(command.GetPart(9, command.GetLength() - 9))
		: command.StartsWith("places "_s) ? PlacesAnswer(command.GetPart(7, command.GetLength() - 7))
		: command.StartsWith("convertfolder "_s) ? ConvertFolderAnswer(command.GetPart(14, command.GetLength() - 14))
		: command == "convertlast"_s ? ConvertLastAnswer()
		: command == "convertkinds"_s ? ConvertKindsAnswer()
		: command.StartsWith("convertoptions "_s) ? ConvertOptionsAnswer(command.GetPart(15, command.GetLength() - 15))
		: command.StartsWith("convertfrom "_s) ? ConvertFromAnswer(command.GetPart(12, command.GetLength() - 12))
		: command.StartsWith("cyclesview "_s) ? CyclesViewAnswer(command.GetPart(11, command.GetLength() - 11))
		: command.StartsWith("importsurface "_s) ? ImportSurfaceAnswer(command.GetPart(14, command.GetLength() - 14))
		: command.StartsWith("exchange "_s) ? ExchangeAnswer(command.GetPart(9, command.GetLength() - 9))
		: command.StartsWith("nodepanel "_s) ? NodePanelAnswer(command.GetPart(10, command.GetLength() - 10))
		: command.StartsWith("splat "_s) ? SplatAnswer(command.GetPart(6, command.GetLength() - 6))
		: command.StartsWith("proxyfile "_s) ? CreateProxyFileAnswer(command.GetPart(10, command.GetLength() - 10))
		: command == "proxylast"_s ? CreateProxyLastAnswer()
		: command.StartsWith("textureimport "_s) ? TextureImportAnswer(command.GetPart(14, command.GetLength() - 14))
		: Execute(command));
	cinema::SetWorldPluginData(ID_CYCLES_VIDEOPOST, answer, true);
	return true;
}

} // namespace cyclesrender
