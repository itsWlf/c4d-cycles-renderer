// SPDX-License-Identifier: Apache-2.0
// A document built from a Cycles Render Scene (crs_builder.h), second part: lights, cameras, materials, the world, the
// render settings and the document's colour management. The geometry is in crs_builder.cpp.
//
// Each reader here is the inverse of the scene export's writer of the same thing (light_export.cpp and
// lights/light_settings.cpp, camera_export.cpp, cycles_node_material.cpp through materials/cycles_graph_writer.h,
// environment_export.cpp, videopost/render_settings_map.cpp), so that the document, exported again, says what the file said.

#include "c4d.h"
#include "customgui_inexclude.h"
#include "ddoc.h"
#include "drendersettings.h"
#include "ocamera.h"
#include "ttexture.h"

#include "ocyclesenvironment.h"
#include "ocycleslight.h"
#include "tcyclescamera.h"
#include "vpcyclesrender.h"

#include "../ids.h"
#include "../materials/cycles_graph_writer.h"
#include "../sdk_compat.h"
#include "../videopost/render_settings_map.h"
#include "crs_builder_impl.h"

namespace cyclesrender
{

static void Set(cinema::BaseList2D* node, maxon::Int32 id, const cinema::GeData& value)
{
	node->SetParameter(CreateDescID(cinema::DescLevel(id)), value, cinema::DESCFLAGS_SET::NONE);
}

// The length of column @p c of a row-major 4 x 4 matrix: an object's scale along that axis.
static maxon::Float64 AxisScale(const maxon::Float64* m, maxon::Int c)
{
	return cinema::Vector(m[c], m[4 + c], m[8 + c]).GetLength();
}

// ---- Lights --------------------------------------------------------------------------------------------------------------

// True when the light's node tree is an Emission wired into the Light Output and nothing else: then its colour and strength.
maxon::Bool CrsBuilder::PlainLightTree(maxon::Int item, cinema::Vector& tint, maxon::Float64& strength) const
{
	const maxon::Int nodes = Member(item, "nodes");
	const maxon::Int links = Member(item, "links");
	if (_tree.Count(nodes) != 2 || _tree.Count(links) != 1)
		return false;
	maxon::Int emission = NOTOK;
	maxon::Int output = NOTOK;
	for (maxon::Int node = _tree.First(nodes); node != NOTOK; node = _tree.Next(node))
	{
		const maxon::String type = _tree.Text(_tree.Member(node, "type"_s));
		if (type == "ShaderNodeEmission"_s)
			emission = node;
		else if (type == "ShaderNodeOutputLight"_s)
			output = node;
	}
	const maxon::Int link = _tree.First(links);
	if (emission == NOTOK || output == NOTOK || _tree.Text(_tree.Item(link, 0)) != _tree.Text(_tree.Member(emission, "name"_s)) ||
		_tree.Text(_tree.Item(link, 2)) != _tree.Text(_tree.Member(output, "name"_s)))
		return false;
	const maxon::Int inputs = _tree.Member(emission, "inputs"_s);
	tint = Colour(_tree.Member(inputs, "Color"_s), cinema::Vector(1.0));
	const maxon::Int value = _tree.Member(inputs, "Strength"_s);
	strength = _tree.Kind(value) == JsonTree::KIND::NUMBER ? _tree.Number(value) : 1.0;
	return true;
}

maxon::Result<void> CrsBuilder::LightItem(maxon::Int item)
{
	iferr_scope;
	maxon::Float64 m[16];
	if (!Matrix16(item, "matrix", m))
		return LeftOut(FormatString("The light \"@\" has no matrix in the file; it is left out.", NameOf(item)));
	cinema::BaseObject* const op = cinema::BaseObject::Alloc(ID_LIGHT_OBJECT);
	if (!op)
		return LeftOut(FormatString("The light \"@\": a Cycles Light could not be made; it is left out.", NameOf(item)));
	Place(op, item, AimedMatrix(m)) iferr_return;

	const maxon::String type = Text(item, "type");
	const maxon::Bool area = type == "AREA"_s;
	if (type.IsPopulated() && !area && type != "SUN"_s && type != "SPOT"_s && type != "POINT"_s)
	{
		LeftOut(FormatString("The light \"@\": its type \"@\" is not known to this plugin; it is a point light.", NameOf(item), type)) iferr_return;
	}
	Set(op, CYCLESLIGHT_TYPE, type == "SUN"_s ? CYCLESLIGHT_TYPE_SUN : type == "SPOT"_s ? CYCLESLIGHT_TYPE_SPOT : area ? CYCLESLIGHT_TYPE_AREA : CYCLESLIGHT_TYPE_POINT);
	Set(op, CYCLESLIGHT_ENERGY, Number(item, "energy", 10.0));
	Set(op, CYCLESLIGHT_COLOR, Colour(Member(item, "color"), cinema::Vector(1.0)));

	// Numbers and switches that are the same on both sides; lengths are metres in the file and document units here.
	struct Field { const maxon::Char* key; maxon::Int32 id; maxon::Char kind; };   // f number, l length, b switch, p percent as a fraction
	const Field fields[] =
	{
		{ "use_shadow", CYCLESLIGHT_CAST_SHADOW, 'b' }, { "shadow_soft_size", CYCLESLIGHT_RADIUS, 'l' }, { "spot_size", CYCLESLIGHT_SPOT_SIZE, 'f' },
		{ "spot_blend", CYCLESLIGHT_SPOT_BLEND, 'f' }, { "angle", CYCLESLIGHT_ANGLE, 'f' }, { "spread", CYCLESLIGHT_SPREAD, 'f' },
		{ "use_soft_falloff", CYCLESLIGHT_SOFT_FALLOFF, 'b' }, { "exposure", CYCLESLIGHT_EXPOSURE, 'f' }, { "normalize", CYCLESLIGHT_NORMALIZE, 'b' },
		{ "use_temperature", CYCLESLIGHT_USE_TEMPERATURE, 'b' }, { "temperature", CYCLESLIGHT_TEMPERATURE, 'f' },
		{ "diffuse_factor", CYCLESLIGHT_EEVEE_DIFFUSE_FACTOR, 'f' }, { "specular_factor", CYCLESLIGHT_EEVEE_SPECULAR_FACTOR, 'f' },
		{ "transmission_factor", CYCLESLIGHT_EEVEE_TRANSMISSION_FACTOR, 'f' }, { "volume_factor", CYCLESLIGHT_EEVEE_VOLUME_FACTOR, 'f' },
		{ "use_custom_distance", CYCLESLIGHT_EEVEE_USE_CUSTOM_DISTANCE, 'b' }, { "cutoff_distance", CYCLESLIGHT_EEVEE_CUSTOM_DISTANCE, 'l' },
		{ "use_shadow_jitter", CYCLESLIGHT_EEVEE_SHADOW_JITTER, 'b' }, { "shadow_jitter_overblur", CYCLESLIGHT_EEVEE_SHADOW_OVERBLUR, 'p' },
		{ "shadow_filter_radius", CYCLESLIGHT_EEVEE_SHADOW_FILTER, 'f' }, { "shadow_maximum_resolution", CYCLESLIGHT_EEVEE_SHADOW_RESOLUTION, 'l' },
		{ "use_absolute_resolution", CYCLESLIGHT_EEVEE_SHADOW_ABSOLUTE, 'b' }
	};
	for (const Field& field : fields)
	{
		if (!Has(item, field.key))
			continue;
		const maxon::Float64 value = Number(item, field.key);
		switch (field.kind)
		{
			case 'b': Set(op, field.id, value != 0.0); break;
			case 'l': Set(op, field.id, value * _unitsPerMetre); break;
			case 'p': Set(op, field.id, value / 100.0); break;
			default: Set(op, field.id, value); break;
		}
	}

	// An area light's shape and sizes. Blender scales them with the object; the Cycles Light's place keeps no scale, so the
	// object's scale goes into the sizes (and a square or disc scaled unevenly is a rectangle or ellipse).
	if (area)
	{
		const maxon::String shapeName = Text(item, "shape");
		maxon::Int32 shape = shapeName == "RECTANGLE"_s ? CYCLESLIGHT_SHAPE_RECTANGLE : shapeName == "DISK"_s ? CYCLESLIGHT_SHAPE_DISK :
			shapeName == "ELLIPSE"_s ? CYCLESLIGHT_SHAPE_ELLIPSE : CYCLESLIGHT_SHAPE_SQUARE;
		if (shape == CYCLESLIGHT_SHAPE_SQUARE && shapeName.IsPopulated() && shapeName != "SQUARE"_s)
		{
			LeftOut(FormatString("The light \"@\": its shape \"@\" is not known to this plugin; it is a square.", NameOf(item), shapeName)) iferr_return;
		}
		const maxon::Float64 scaleX = AxisScale(m, 0);
		const maxon::Float64 scaleY = AxisScale(m, 1);
		const maxon::Float64 size = Number(item, "size", 1.0);
		const maxon::Bool twoSizes = shape == CYCLESLIGHT_SHAPE_RECTANGLE || shape == CYCLESLIGHT_SHAPE_ELLIPSE;
		const maxon::Float64 sizeY = twoSizes ? Number(item, "size_y", size) : size;
		if (!twoSizes && maxon::Abs(scaleX - scaleY) > 1e-6 * maxon::Max(scaleX, scaleY))
			shape = shape == CYCLESLIGHT_SHAPE_DISK ? CYCLESLIGHT_SHAPE_ELLIPSE : CYCLESLIGHT_SHAPE_RECTANGLE;
		Set(op, CYCLESLIGHT_SHAPE, shape);
		Set(op, CYCLESLIGHT_SIZE, size * scaleX * _unitsPerMetre);
		Set(op, CYCLESLIGHT_SIZE_Y, sizeY * scaleY * _unitsPerMetre);
	}

	const maxon::Int cycles = Member(item, "cycles");
	if (_tree.Kind(cycles) == JsonTree::KIND::OBJECT)
	{
		if (Has(cycles, "max_bounces"))
			Set(op, CYCLESLIGHT_MAX_BOUNCES, IntIn(cycles, "max_bounces", 0, 1024, 1024));   // the parameter's own range
		if (Has(cycles, "use_multiple_importance_sampling"))
			Set(op, CYCLESLIGHT_MULTIPLE_IMPORTANCE, Switch(cycles, "use_multiple_importance_sampling", true));
		if (Has(cycles, "is_caustics_light"))
			Set(op, CYCLESLIGHT_SHADOW_CAUSTICS, Switch(cycles, "is_caustics_light", false));
		if (Has(cycles, "is_portal"))
			Set(op, CYCLESLIGHT_PORTAL, Switch(cycles, "is_portal", false));
	}
	const maxon::Int visibility = Member(item, "visibility");
	if (_tree.Kind(visibility) == JsonTree::KIND::OBJECT)
	{
		Set(op, CYCLESLIGHT_VISIBLE_CAMERA, Switch(visibility, "camera", false));
		Set(op, CYCLESLIGHT_VISIBLE_DIFFUSE, Switch(visibility, "diffuse", true));
		Set(op, CYCLESLIGHT_VISIBLE_GLOSSY, Switch(visibility, "glossy", true));
		Set(op, CYCLESLIGHT_VISIBLE_TRANSMISSION, Switch(visibility, "transmission", true));
		Set(op, CYCLESLIGHT_VISIBLE_VOLUME_SCATTER, Switch(visibility, "volume_scatter", true));
	}
	if (Has(item, "nodes"))
	{
		// A tree that is one Emission into the Light Output, with nothing wired into the Emission, multiplies the light by the
		// Emission's colour and strength: that is carried in the light's own colour and power. Any other tree is named.
		cinema::Vector tint(1.0);
		maxon::Float64 strength = 1.0;
		if (PlainLightTree(item, tint, strength))
		{
			const cinema::Vector color = Colour(Member(item, "color"), cinema::Vector(1.0));
			Set(op, CYCLESLIGHT_COLOR, cinema::Vector(color.x * tint.x, color.y * tint.y, color.z * tint.z));
			Set(op, CYCLESLIGHT_ENERGY, Number(item, "energy", 10.0) * strength);
		}
		else
		{
			LeftOut(FormatString("The light \"@\": its node tree is not carried (a Cycles Light has none); it shines with its colour and power.", NameOf(item))) iferr_return;
		}
	}
	if (Has(item, "linking") || Has(item, "shadow_linking"))
	{
		_linking.Append(CrsPendingLinking { op, item }) iferr_return;
	}
	return Count("Cycles Lights");
}

// The light's `linking` as the Cycles Light's own list. Its shadows follow that list here; a `shadow_linking` that says
// something else is named. So is what the list means otherwise: a listed object counts with everything below it here
// (scene_exporter.cpp, GetLightLinking), for itself alone in Blender.
maxon::Result<void> CrsBuilder::LightLinking(const CrsPendingLinking& pending)
{
	iferr_scope;
	const maxon::Int item = pending.item;
	const maxon::Int linking = Member(item, "linking");
	if (_tree.Kind(linking) == JsonTree::KIND::OBJECT)
	{
		cinema::GeData data(CUSTOMDATATYPE_INEXCLUDE_LIST, cinema::DEFAULTVALUE);
		cinema::InExcludeData* const list = data.GetCustomDataTypeWritable<cinema::InExcludeData>();
		maxon::Int missing = 0;
		maxon::HashSet<cinema::BaseObject*> listed;
		const maxon::Int objects = Member(linking, "objects");
		for (maxon::Int entry = _tree.First(objects); list && entry != NOTOK; entry = _tree.Next(entry))
		{
			cinema::BaseObject** const found = _objects.FindValue(_tree.Text(entry));
			if (found)
			{
				list->InsertObject(*found, 0);
				listed.Insert(*found) iferr_return;
			}
			else
			{
				++missing;
			}
		}
		const maxon::String mode = Text(linking, "mode");
		const maxon::Bool include = mode == "INCLUDE"_s;
		if (!include && mode.IsPopulated() && mode != "EXCLUDE"_s)
		{
			LeftOut(FormatString("The light \"@\": the mode \"@\" of its light linking is not known to this plugin; its list excludes.", NameOf(item), mode)) iferr_return;
		}
		Set(pending.light, CYCLESLIGHT_LINKING_MODE, include ? CYCLESLIGHT_LINKING_MODE_INCLUDE : CYCLESLIGHT_LINKING_MODE_EXCLUDE);
		Set(pending.light, CYCLESLIGHT_LINKING_LIST, data);
		if (missing)
		{
			LeftOut(FormatString(include && listed.IsEmpty() ? "The light \"@\": @ objects of its light linking were not built; its list is empty, and it lights everything."_s
				: "The light \"@\": @ objects of its light linking were not built; they are not in its list."_s, NameOf(item), missing)) iferr_return;
		}
		// The objects below a listed one that the file does not list (nulls, lights and cameras take no light).
		maxon::Int below = 0;
		for (const auto& entry : _objects)
		{
			cinema::BaseObject* const op = entry.GetValue();
			const maxon::Int32 type = op->GetType();
			if (listed.IsEmpty() || type == Onull || type == Ocamera || type == ID_LIGHT_OBJECT || listed.Contains(op))
				continue;
			maxon::Bool under = false;
			for (cinema::BaseObject* above = op->GetUp(); above && !under; above = above->GetUp())
				under = listed.Contains(above);
			if (under)
				++below;
		}
		if (below)
		{
			LeftOut(FormatString("The light \"@\": its light linking names objects that have others below them; a list of Cinema 4D counts for those too, so @ more objects are @ "
				"than in Blender.", NameOf(item), below, include ? "lit"_s : "left dark"_s)) iferr_return;
		}
	}
	// What the shadows would follow without a shadow list: the light linking. Anything else has its place only on the
	// objects (the Cycles Object tag's shadow list), which a file's light does not say per object.
	const maxon::Int shadows = Member(item, "shadow_linking");
	if (_tree.Kind(shadows) == JsonTree::KIND::OBJECT)
	{
		const maxon::Bool same = _tree.Kind(linking) == JsonTree::KIND::OBJECT && _tree.Source(shadows) == _tree.Source(linking);
		if (!same)
		{
			LeftOut(FormatString("The light \"@\": which objects cast its shadows is set apart from which it lights (shadow linking); that is not carried, and its shadows "
				"follow its light linking.", NameOf(item))) iferr_return;
		}
	}
	return maxon::OK;
}

// ---- Cameras -------------------------------------------------------------------------------------------------------------

maxon::Result<void> CrsBuilder::CameraItem(maxon::Int item)
{
	iferr_scope;
	maxon::Float64 m[16];
	if (!Matrix16(item, "matrix", m))
		return LeftOut(FormatString("The camera \"@\" has no matrix in the file; it is left out.", NameOf(item)));
	cinema::BaseObject* const op = cinema::BaseObject::Alloc(Ocamera);
	if (!op)
		return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
	Place(op, item, AimedMatrix(m)) iferr_return;

	// The sensor spans the picture's width on both sides (camera_export.cpp, ExportCamera).
	Set(op, CAMERAOBJECT_APERTURE, Number(item, "sensor_width", 36.0));
	Set(op, CAMERA_FOCUS, Number(item, "lens", 50.0));
	// Blender's shift is a fraction of the picture's width for both axes, upwards positive; Cinema 4D's film offset a
	// fraction of the width and of the height, downwards positive.
	const maxon::Float64 width = _width > 0 ? maxon::Float64(_width) : 16.0;
	const maxon::Float64 height = _height > 0 ? maxon::Float64(_height) : 9.0;
	Set(op, CAMERAOBJECT_FILM_OFFSET_X, Number(item, "shift_x", 0.0));
	Set(op, CAMERAOBJECT_FILM_OFFSET_Y, -Number(item, "shift_y", 0.0) * width * _pixelAspect / height);
	if (Has(item, "clip_start"))
	{
		Set(op, CAMERAOBJECT_NEAR_CLIPPING_ENABLE, true);
		Set(op, CAMERAOBJECT_NEAR_CLIPPING, Number(item, "clip_start") * _unitsPerMetre);
	}
	if (Has(item, "clip_end"))
	{
		Set(op, CAMERAOBJECT_FAR_CLIPPING_ENABLE, true);
		Set(op, CAMERAOBJECT_FAR_CLIPPING, Number(item, "clip_end") * _unitsPerMetre);
	}

	cinema::BaseTag* const tag = op->MakeTag(ID_CAMERA_TAG);
	const maxon::String type = Text(item, "type");
	const maxon::Int dof = Member(item, "dof");
	if (!tag)
	{
		LeftOut(FormatString("The camera \"@\": the Cycles Camera tag could not be made; its depth of field and lens type are not set.", NameOf(item))) iferr_return;
	}
	else
	{
		if (_tree.Kind(dof) == JsonTree::KIND::OBJECT)
		{
			Set(tag, CYCLESCAMERA_DOF_ENABLE, true);
			Set(tag, CYCLESCAMERA_DOF_FOCUS_DISTANCE, Number(dof, "focus_distance", 10.0) * _unitsPerMetre);
			Set(tag, CYCLESCAMERA_DOF_FSTOP, Number(dof, "fstop", 2.8));
			Set(tag, CYCLESCAMERA_DOF_BLADES, IntIn(dof, "blades", 0, 16, 0));   // the parameter's own range
			Set(tag, CYCLESCAMERA_DOF_ROTATION, Number(dof, "rotation", 0.0));
			Set(tag, CYCLESCAMERA_DOF_RATIO, Number(dof, "ratio", 1.0));
			Set(op, CAMERAOBJECT_TARGETDISTANCE, Number(dof, "focus_distance", 10.0) * _unitsPerMetre);
		}
		if (type == "ORTHO"_s)
		{
			Set(tag, CYCLESCAMERA_LENS_TYPE, CYCLESCAMERA_LENS_TYPE_ORTHOGRAPHIC);
			Set(tag, CYCLESCAMERA_LENS_ORTHO_SCALE, Number(item, "ortho_scale", 6.0) * _unitsPerMetre);
		}
		else if (type == "PANO"_s)
		{
			Set(tag, CYCLESCAMERA_LENS_TYPE, CYCLESCAMERA_LENS_TYPE_PANORAMIC);
			const maxon::Int panorama = Member(item, "panorama");
			const maxon::Char* const types[] = { "EQUIRECTANGULAR", "EQUIANGULAR_CUBEMAP_FACE", "MIRRORBALL", "FISHEYE_EQUIDISTANT", "FISHEYE_EQUISOLID",
				"FISHEYE_LENS_POLYNOMIAL", "CENTRAL_CYLINDRICAL" };
			const maxon::String panoramaType = Text(panorama, "panorama_type");
			maxon::Bool known = panoramaType.IsEmpty();
			for (maxon::Int32 i = 0; i < maxon::Int32(SIZEOF(types) / SIZEOF(types[0])); ++i)
			{
				if (panoramaType == maxon::String(types[i]))
				{
					Set(tag, CYCLESCAMERA_LENS_PANORAMA_TYPE, i);   // the tag's options are in this order (tcyclescamera.h)
					known = true;
				}
			}
			if (!known)
			{
				LeftOut(FormatString("The camera \"@\": its panorama type \"@\" is not known to this plugin; the Cycles Camera tag keeps its default.", NameOf(item), panoramaType)) iferr_return;
			}
			struct Field { const maxon::Char* key; maxon::Int32 id; };
			const Field fields[] =
			{
				{ "fisheye_fov", CYCLESCAMERA_LENS_FISHEYE_FOV }, { "fisheye_lens", CYCLESCAMERA_LENS_FISHEYE_LENS }, { "latitude_min", CYCLESCAMERA_LENS_LATITUDE_MIN },
				{ "latitude_max", CYCLESCAMERA_LENS_LATITUDE_MAX }, { "longitude_min", CYCLESCAMERA_LENS_LONGITUDE_MIN }, { "longitude_max", CYCLESCAMERA_LENS_LONGITUDE_MAX },
				{ "fisheye_polynomial_k0", CYCLESCAMERA_LENS_POLYNOMIAL_K0 }, { "fisheye_polynomial_k1", CYCLESCAMERA_LENS_POLYNOMIAL_K1 },
				{ "fisheye_polynomial_k2", CYCLESCAMERA_LENS_POLYNOMIAL_K2 }, { "fisheye_polynomial_k3", CYCLESCAMERA_LENS_POLYNOMIAL_K3 },
				{ "fisheye_polynomial_k4", CYCLESCAMERA_LENS_POLYNOMIAL_K4 }, { "central_cylindrical_range_u_min", CYCLESCAMERA_LENS_CYLINDER_U_MIN },
				{ "central_cylindrical_range_u_max", CYCLESCAMERA_LENS_CYLINDER_U_MAX }, { "central_cylindrical_range_v_min", CYCLESCAMERA_LENS_CYLINDER_V_MIN },
				{ "central_cylindrical_range_v_max", CYCLESCAMERA_LENS_CYLINDER_V_MAX }, { "central_cylindrical_radius", CYCLESCAMERA_LENS_CYLINDER_RADIUS }
			};
			for (const Field& field : fields)
			{
				if (Has(panorama, field.key))
					Set(tag, field.id, Number(panorama, field.key));
			}
		}
		else if (type.IsPopulated() && type != "PERSP"_s)
		{
			LeftOut(FormatString("The camera \"@\": its lens type \"@\" is not carried; it is a perspective camera.", NameOf(item), type)) iferr_return;
		}
	}
	if (Has(item, "motion"))
	{
		LeftOut(FormatString("The camera \"@\": its movement during the shutter is not carried; it stands still.", NameOf(item))) iferr_return;
	}
	if (Switch(item, "active", false) && _ownDocument)
	{
		cinema::BaseDraw* const view = _doc->GetRenderBaseDraw();
		if (view)
		{
			view->SetSceneCamera(op);
		}
		else
		{
			LeftOut(FormatString("The camera \"@\" is the scene's camera, and the document has no view to set it in; choose it in the view by hand.", NameOf(item))) iferr_return;
		}
	}
	return Count(tag ? "cameras with a Cycles Camera tag" : "cameras");
}

// ---- Materials and the world ----------------------------------------------------------------------------------------------

// A zero-ended copy of @p text in @p storage, for the calls that take a C string (they copy it).
static maxon::Result<const maxon::Char*> CString(const maxon::String& text, maxon::BaseArray<maxon::Char>& storage)
{
	iferr_scope;
	storage = text.GetCString() iferr_return;
	storage.Append('\0') iferr_return;
	return storage.GetFirst();
}

// The item's `nodes` and `links` as a NodeGraph: values passed through as the JSON they are, an image named by the id the
// exporter gives its file (the graph writer finds the file under it).
maxon::Result<void> CrsBuilder::GraphFrom(maxon::Int item, NodeGraph& graph)
{
	iferr_scope;
	maxon::HashMap<maxon::String, maxon::Int> byName;
	maxon::BaseArray<maxon::Char> storage;
	const maxon::Int nodes = Member(item, "nodes");
	for (maxon::Int node = _tree.First(nodes); node != NOTOK; node = _tree.Next(node))
	{
		const maxon::Char* const type = CString(_tree.Text(_tree.Member(node, "type"_s)), storage) iferr_return;
		const maxon::Int index = graph.Add(type) iferr_return;
		byName.Insert(_tree.Text(_tree.Member(node, "name"_s)), index) iferr_return;
		const maxon::Int props = _tree.Member(node, "props"_s);
		for (maxon::Int p = _tree.First(props); p != NOTOK; p = _tree.Next(p))
		{
			const maxon::Char* const name = CString(_tree.Key(p), storage) iferr_return;
			if (_tree.Key(p) != "image"_s)
			{
				graph.SetPropertyJson(index, name, _tree.Source(p));
				continue;
			}
			const maxon::Int* const image = _images.FindValue(_tree.Text(p));
			if (!image)
			{
				// (No id at all: a node without a picture in Blender too.)
				if (_tree.Text(p).IsPopulated())
				{
					LeftOut(FormatString("\"@\": the picture of its node \"@\" is not in the file; the node names none.", NameOf(item), _tree.Text(_tree.Member(node, "name"_s)))) iferr_return;
				}
				continue;
			}
			const maxon::String path = ResolvePath(Text(*image, "path"));
			const maxon::String id = _exporter->GetFileImageIdAs(path, Has(*image, "colorspace") ? Text(*image, "colorspace") : "sRGB"_s) iferr_return;
			graph.SetProperty(index, name, id);
			if (!cinema::GeFExist(cinema::Filename(path), false))
			{
				LeftOut(FormatString("The picture @ is not there; the material names it all the same.", path)) iferr_return;
			}
			if (Has(*image, "alpha_mode") && Text(*image, "alpha_mode") != "STRAIGHT"_s)
			{
				LeftOut(FormatString("The picture @: its alpha mode @ is not carried; it is read with straight alpha.", cinema::Filename(path).GetFileString(), Text(*image, "alpha_mode"))) iferr_return;
			}
		}
		const maxon::Int inputs = _tree.Member(node, "inputs"_s);
		for (maxon::Int p = _tree.First(inputs); p != NOTOK; p = _tree.Next(p))
		{
			const maxon::Char* const name = CString(_tree.Key(p), storage) iferr_return;
			graph.SetInputJson(index, name, _tree.Source(p));
		}
		const maxon::Int outputs = _tree.Member(node, "outputs"_s);
		for (maxon::Int p = _tree.First(outputs); p != NOTOK; p = _tree.Next(p))
		{
			const maxon::Char* const name = CString(_tree.Key(p), storage) iferr_return;
			graph.SetOutputJson(index, name, _tree.Source(p));
		}
	}
	const maxon::Int links = Member(item, "links");
	for (maxon::Int link = _tree.First(links); link != NOTOK; link = _tree.Next(link))
	{
		const maxon::Int* const from = byName.FindValue(_tree.Text(_tree.Item(link, 0)));
		const maxon::Int* const to = byName.FindValue(_tree.Text(_tree.Item(link, 2)));
		if (!from || !to)
		{
			LeftOut(FormatString("\"@\": a wire from \"@\" to \"@\" is left out: the file has no node of that name in the graph.", NameOf(item), _tree.Text(_tree.Item(link, 0)),
				_tree.Text(_tree.Item(link, 2)))) iferr_return;
			continue;
		}
		const maxon::Int fromSocket = _tree.Item(link, 1);
		const maxon::Int toSocket = _tree.Item(link, 3);
		const NodeOutput output { *from, _tree.Text(fromSocket) };
		if (_tree.Kind(toSocket) == JsonTree::KIND::NUMBER)
		{
			graph.Link(output, *to, maxon::Int(_tree.Number(toSocket))) iferr_return;
		}
		else
		{
			const maxon::Char* const name = CString(_tree.Text(toSocket), storage) iferr_return;
			graph.Link(output, *to, name) iferr_return;
		}
	}
	return maxon::OK;
}

maxon::Result<void> CrsBuilder::MaterialItem(maxon::Int item)
{
	iferr_scope;
	if (Switch(item, "native", false))
		return LeftOut(FormatString("The material \"@\" is stored as Blender's own data (a native material), which a file of Blender's export does not write; it is left out.", NameOf(item)));
	TranslatedMaterial translated;
	translated.name = NameOf(item);
	// One material that cannot be written is left out; it does not keep the rest of the file from being opened.
	iferr (GraphFrom(item, translated.graph))
	{
		return LeftOut(FormatString("The material \"@\" could not be read and is left out (@).", translated.name, err.GetMessage()));
	}
	// The material's own settings (`props`) are settings of the Material Output in the node space.
	maxon::BaseArray<maxon::BaseArray<maxon::Char>> names;
	const maxon::Int props = Member(item, "props");
	names.EnsureCapacity(_tree.Count(props)) iferr_return;
	for (maxon::Int p = _tree.First(props); p != NOTOK; p = _tree.Next(p))
	{
		maxon::BaseArray<maxon::Char> name = _tree.Key(p).GetCString() iferr_return;
		name.Append('\0') iferr_return;
		names.Append(std::move(name)) iferr_return;
		translated.settings.names.Append(names.GetLast()->GetFirst()) iferr_return;
		translated.settings.values.Append(_tree.Source(p)) iferr_return;
	}
	CyclesGraphOptions options;
	options.colors = _nodeColors;
	ConvertReport report;
	maxon::Result<cinema::BaseMaterial*> written = WriteCyclesMaterial(*_exporter, translated, options, report);
	if (written == maxon::FAILED)
		return LeftOut(FormatString("The material \"@\" could not be written as Cycles nodes and is left out (@).", translated.name, written.GetError().GetMessage()));
	cinema::BaseMaterial* const material = written.GetValue();
	if (material)
	{
		_doc->InsertMaterial(material, _lastMaterial);
		_lastMaterial = material;
	}
	for (const maxon::String& line : report.lines)
	{
		LeftOut(line) iferr_return;
	}
	if (!material)
		return maxon::OK;   // the report said why
	_materials.Insert(Text(item, "id"), material) iferr_return;
	return Count("materials of Cycles nodes");
}

// The world: a Cycles World Material with the file's graph, on a Cycles Environment of the type Material.
maxon::Result<void> CrsBuilder::WorldItem(maxon::Int item)
{
	iferr_scope;
	if (_hasWorld)
		return LeftOut("The file holds more than one world; the first one is built."_s);
	TranslatedMaterial translated;
	translated.name = Has(item, "name") ? Text(item, "name") : "World"_s;
	cinema::BaseObject* const op = cinema::BaseObject::Alloc(ID_ENVIRONMENT_OBJECT);
	if (!op)
		return LeftOut("The world: a Cycles Environment could not be made; it is left out."_s);
	op->SetName(translated.name);
	_doc->InsertObject(op, nullptr, _lastTop);
	_lastTop = op;
	_hasWorld = true;
	CyclesGraphOptions options;
	options.world = true;
	options.colors = _nodeColors;
	ConvertReport report;
	cinema::BaseMaterial* material = nullptr;
	iferr (GraphFrom(item, translated.graph))
	{
		LeftOut(FormatString("The world could not be read; it is black (@).", err.GetMessage())) iferr_return;
	}
	else
	{
		maxon::Result<cinema::BaseMaterial*> written = WriteCyclesMaterial(*_exporter, translated, options, report);
		if (written == maxon::FAILED)
		{
			LeftOut(FormatString("The world could not be written as Cycles nodes; it is black (@).", written.GetError().GetMessage())) iferr_return;
		}
		else
		{
			material = written.GetValue();
		}
	}
	if (material)
	{
		_doc->InsertMaterial(material, _lastMaterial);
		_lastMaterial = material;
	}
	for (const maxon::String& line : report.lines)
	{
		LeftOut(line) iferr_return;
	}
	if (!material)
	{
		// Nothing of the graph reaches the World Output: Blender renders such a world black. (Or it was not written, as said above.)
		Set(op, CYCLESENV_TYPE, CYCLESENV_TYPE_COLOR);
		Set(op, CYCLESENV_COLOR, cinema::Vector(0.0));
		return Count("Cycles Environments");
	}
	Set(op, CYCLESENV_TYPE, CYCLESENV_TYPE_MATERIAL);
	cinema::TextureTag* const tag = cinema::TextureTag::Alloc();
	if (!tag)
		return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
	op->InsertTag(tag);
	tag->SetMaterial(material);
	const maxon::Int visibility = Member(item, "visibility");
	if (_tree.Kind(visibility) == JsonTree::KIND::OBJECT && (!Switch(visibility, "diffuse", true) || !Switch(visibility, "glossy", true) || !Switch(visibility, "transmission", true)))
	{
		LeftOut("The world is hidden from some kinds of rays in Blender (its ray visibility); a Cycles Environment has no such setting, and every ray sees it."_s) iferr_return;
	}
	Count("Cycles World Materials") iferr_return;
	return Count("Cycles Environments");
}

// ---- The render settings ----------------------------------------------------------------------------------------------------

// OCIO in the file's working space, which Blender's colours and the file's numbers are in. A new document of Cinema 4D 2024
// has Basic colour management; the name of a space differs between colour configurations, so each known name is tried.
maxon::Result<void> CrsBuilder::ColourManagement(maxon::Int settings)
{
	iferr_scope;
	const maxon::String asked = Text(settings, "working_space");
	if (asked.IsEmpty())
		return maxon::OK;
	Set(_doc, cinema::DOCUMENT_COLOR_MANAGEMENT, cinema::DOCUMENT_COLOR_MANAGEMENT_OCIO);
	// What is true of the document: its colours are in the render space already. The mark does not keep Cinema 4D 2025 and
	// later from converting the colours of a document a loader hands it (measured: it changed nothing); the loader undoes that
	// conversion itself (crs_loader.cpp, ImportColorUndo; docs/reference/c4d-sdk.md, "A scene loader").
	Set(_doc, cinema::DOCUMENT_COLOR_MANAGEMENT_OCIO_CONVERTED, true);
	_doc->UpdateOcioColorSpaces();
	maxon::CString render, display, view, thumbnails;
	_doc->GetActiveOcioColorSpacesNames(render, display, view, thumbnails);
	const maxon::String rec709[] = { "scene-linear Rec.709-sRGB"_s, "Linear Rec.709 (sRGB)"_s, "Linear Rec.709"_s, "lin_rec709"_s, "Utility - Linear - sRGB"_s };
	const maxon::String acescg[] = { "ACEScg"_s, "ACES - ACEScg"_s };
	const maxon::String rec2020[] = { "scene-linear Rec.2020"_s, "Linear Rec.2020"_s, "lin_rec2020"_s, "Utility - Linear - Rec.2020"_s };
	maxon::Block<const maxon::String> candidates;
	if (asked == "ACEScg"_s)
		candidates = maxon::Block<const maxon::String>(acescg, 2);
	else if (asked == "Linear Rec.709"_s)
		candidates = maxon::Block<const maxon::String>(rec709, 5);
	else if (asked == "Linear Rec.2020"_s)
		candidates = maxon::Block<const maxon::String>(rec2020, 4);
	maxon::Bool taken = false;
	for (const maxon::String& candidate : candidates)
	{
		if (maxon::String(render) == candidate)
		{
			taken = true;
			break;
		}
		SetOcioColorSpaceNames(_doc, candidate, maxon::String(display), maxon::String(view));
		_doc->GetActiveOcioColorSpacesNames(render, display, view, thumbnails);
		if (maxon::String(render) == candidate)
		{
			taken = true;
			break;
		}
	}
	if (!taken)
	{
		LeftOut(FormatString("Blender's working colour space \"@\" was not found in Cinema 4D's colour configuration; the document's render space is \"@\", and the "
			"scene's colours are read as if they were in it.", asked, maxon::String(render))) iferr_return;
	}
	return maxon::OK;
}

// Blender's view settings: the view transform by its name where Cinema 4D's colour configuration has one of that name;
// the rest is named where it is not at its neutral value (the values rendered are the same; only how a screen shows them differs).
maxon::Result<void> CrsBuilder::ViewSetting(const maxon::String& path, maxon::Int value)
{
	iferr_scope;
	if (path == "view_settings.view_transform"_s)
	{
		maxon::CString render, display, view, thumbnails;
		_doc->GetActiveOcioColorSpacesNames(render, display, view, thumbnails);
		const maxon::String asked = _tree.Text(value);
		if (maxon::String(view) != asked)
		{
			SetOcioColorSpaceNames(_doc, maxon::String(render), maxon::String(display), asked);
			maxon::CString viewNow;
			_doc->GetActiveOcioColorSpacesNames(render, display, viewNow, thumbnails);
			if (maxon::String(viewNow) != asked)
			{
				LeftOut(FormatString("Blender's view transform \"@\" is not in Cinema 4D's colour configuration; the document shows its pictures through \"@\". The rendered "
					"values are the same; the picture on screen and in an 8-bit file looks different.", asked, maxon::String(viewNow))) iferr_return;
			}
		}
	}
	else if (path == "view_settings.look"_s)
	{
		if (_tree.Text(value) != "None"_s && _tree.Text(value).IsPopulated())
		{
			LeftOut(FormatString("Blender's look \"@\" is not carried.", _tree.Text(value))) iferr_return;
		}
	}
	else if (path == "view_settings.exposure"_s)
	{
		if (_tree.Number(value) != 0.0)
		{
			LeftOut(FormatString("The view's exposure of @ stops is not carried (the Cycles Camera tag's Color tab has an exposure).", maxon::String::FloatToString(_tree.Number(value), 1, 3))) iferr_return;
		}
	}
	else if (path == "view_settings.gamma"_s)
	{
		if (_tree.Number(value) != 1.0)
		{
			LeftOut(FormatString("The view's gamma of @ is not carried (the Cycles Camera tag's Color tab has a gamma).", maxon::String::FloatToString(_tree.Number(value), 1, 3))) iferr_return;
		}
	}
	// (display_settings.display_device: the screen is this machine's, not the scene's.)
	return maxon::OK;
}

// `settings.values` by Blender's paths into the page's settings (the inverse of WriteRenderSettings).
maxon::Result<void> CrsBuilder::SettingValues(maxon::Int settings, cinema::BaseContainer& data)
{
	iferr_scope;
	maxon::String unknown;
	maxon::Int unknownCount = 0;
	maxon::Float64 fps = 24.0;        // Blender's default, which a file does not write
	maxon::Float64 fpsBase = 1.0;
	const maxon::Int values = Member(settings, "values");
	// Simplify's own numbers count only while Simplify is on; Blender writes them whenever they differ from their defaults.
	maxon::Bool simplify = false;
	for (maxon::Int pair = _tree.First(values); pair != NOTOK; pair = _tree.Next(pair))
		simplify = simplify || (_tree.Text(_tree.Item(pair, 0)) == "render.use_simplify"_s && _tree.Number(_tree.Item(pair, 1)) != 0.0);
	for (maxon::Int pair = _tree.First(values); pair != NOTOK; pair = _tree.Next(pair))
	{
		const maxon::String path = _tree.Text(_tree.Item(pair, 0));
		const maxon::Int value = _tree.Item(pair, 1);
		const JsonTree::KIND kind = _tree.Kind(value);
		if (!simplify && path.StartsWith("render.simplify_"_s))
			continue;
		if (path == "render.fps"_s && kind == JsonTree::KIND::NUMBER)
		{
			fps = _tree.Number(value);
		}
		else if (path == "render.fps_base"_s && kind == JsonTree::KIND::NUMBER)
		{
			fpsBase = _tree.Number(value);
		}
		else if (path.StartsWith("view_settings."_s) || path.StartsWith("display_settings."_s))
		{
			ViewSetting(path, value) iferr_return;
		}
		else
		{
			// A value of another kind (null, a list) is no number to set: for it only whether the page has the setting is asked.
			// A number is held to what a whole setting can store; no setting of Blender's reaches that.
			const maxon::Bool usable = kind == JsonTree::KIND::NUMBER || kind == JsonTree::KIND::SWITCH || kind == JsonTree::KIND::TEXT;
			cinema::BaseContainer aside;
			const SETTINGBYPATH done = SetRenderSettingByPath(usable ? data : aside, path, kind == JsonTree::KIND::TEXT,
				maxon::ClampValue(_tree.Number(value), -2147483647.0, 2147483647.0), _tree.Text(value));
			if (done == SETTINGBYPATH::REFUSED || (done == SETTINGBYPATH::SET && !usable))
			{
				LeftOut(FormatString("The render setting @ cannot be @ on the Cycles Render page; it keeps its default.", path, _tree.Source(value))) iferr_return;
			}
			else if (done == SETTINGBYPATH::UNKNOWN)
			{
				unknown += (unknownCount ? ", "_s : maxon::String()) + path;
				++unknownCount;
			}
		}
	}
	if (unknownCount)
	{
		LeftOut(FormatString("@ of Blender's render settings have no place on the Cycles Render page and are left out: @.", unknownCount, unknown)) iferr_return;
	}
	const maxon::Float64 rate = fpsBase > 0.0 ? fps / fpsBase : fps;
	const maxon::Int32 whole = maxon::Int32(maxon::ClampValue(rate + 0.5, 1.0, 32767.0));   // Blender's own largest rate
	_doc->SetFps(whole);
	if (maxon::Abs(rate - maxon::Float64(whole)) > 1e-6)
	{
		LeftOut(FormatString("Blender's frame rate of @ is not a whole number; the document has @.", maxon::String::FloatToString(rate, 1, 3), whole)) iferr_return;
	}

	maxon::String passes;
	const maxon::Int viewLayer = Member(settings, "view_layer");
	for (maxon::Int pair = _tree.First(viewLayer); pair != NOTOK; pair = _tree.Next(pair))
	{
		const maxon::String property = _tree.Text(_tree.Item(pair, 0));
		const maxon::Bool on = _tree.Number(_tree.Item(pair, 1)) != 0.0;
		if (!SetRenderPassByProperty(data, property, on) && on)
			passes += (passes.IsPopulated() ? ", "_s : maxon::String()) + property;
	}
	if (passes.IsPopulated())
	{
		LeftOut(FormatString("These settings of Blender's view layer have no place on the Cycles Render page and are left out: @.", passes)) iferr_return;
	}
	return maxon::OK;
}

maxon::Result<void> CrsBuilder::Settings()
{
	iferr_scope;
	// A file without a world: Blender renders it black, so the document gets a black Cycles Environment and not the plugin's own default.
	if (!_hasWorld)
	{
		cinema::BaseObject* const op = cinema::BaseObject::Alloc(ID_ENVIRONMENT_OBJECT);
		if (op)
		{
			op->SetName("World"_s);
			_doc->InsertObject(op, nullptr, _lastTop);
			_lastTop = op;
			Set(op, CYCLESENV_TYPE, CYCLESENV_TYPE_COLOR);
			Set(op, CYCLESENV_COLOR, cinema::Vector(0.0));
			Count("Cycles Environments") iferr_return;
		}
	}
	const maxon::Int settings = Member(0, "settings");
	cinema::RenderData* const renderData = _doc->GetActiveRenderData();
	if (!renderData)
		return LeftOut("The document has no render settings; Blender's are left out."_s);
	renderData->SetName("Cycles Render"_s);
	Set(renderData, RDATA_RENDERENGINE, ID_CYCLES_VIDEOPOST);
	cinema::BaseVideoPost* post = renderData->GetFirstVideoPost();
	while (post && post->GetType() != ID_CYCLES_VIDEOPOST)
		post = post->GetNext();
	if (!post)
	{
		post = cinema::BaseVideoPost::Alloc(ID_CYCLES_VIDEOPOST);
		if (!post)
			return LeftOut("Cycles Render could not be added to the render settings; Blender's are left out."_s);
		renderData->InsertVideoPost(post);
	}
	cinema::BaseContainer& data = post->GetDataInstanceRef();
	const maxon::String engine = Text(settings, "engine");
	data.SetInt32(CYCLES_ENGINE, engine == "EEVEE"_s ? CYCLES_ENGINE_EEVEE : CYCLES_ENGINE_CYCLES);
	if (engine.IsPopulated() && engine != "EEVEE"_s && engine != "CYCLES"_s)
	{
		LeftOut(FormatString("The render engine \"@\" is not known to this plugin; the document renders with Cycles.", engine)) iferr_return;
	}
	SettingValues(settings, data) iferr_return;

	if (_width > 0 && _height > 0)
	{
		Set(renderData, RDATA_XRES, maxon::Float64(_width));
		Set(renderData, RDATA_YRES, maxon::Float64(_height));
		Set(renderData, RDATA_PIXELASPECT, _pixelAspect);
		Set(renderData, RDATA_FILMASPECT, maxon::Float64(_width) * _pixelAspect / maxon::Float64(_height));
	}
	if (Has(0, "frame"))
	{
		// (Held to the frames Blender has.)
		const cinema::BaseTime time(maxon::ClampValue(Number(0, "frame"), -1048574.0, 1048574.0), maxon::Float64(_doc->GetFps()));
		_doc->SetTime(time);
		Set(renderData, RDATA_FRAMERATE, maxon::Float64(_doc->GetFps()));
		Set(renderData, RDATA_FRAMESEQUENCE, RDATA_FRAMESEQUENCE_CURRENTFRAME);
	}
	return Count("render settings (Cycles Render)");
}

} // namespace cyclesrender
