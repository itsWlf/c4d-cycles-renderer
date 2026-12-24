// SPDX-License-Identifier: Apache-2.0
// The preset material's recipes (preset_graph.h). Reading order: the textures (Coordinates, Image, ColorOf, NumberOf), what
// several recipes share (Normal, Principled, Finish), the recipes (Hair, ToonCycles, ToonEevee), then Build(), which chooses.

#include "c4d.h"

#include "mcyclespreset.h"
#include "vpcyclesrender.h"

#include "../scene/coords.h"
#include "../scene/parameters.h"
#include "../videopost/render_settings_map.h"
#include "material_export.h"
#include "image_files.h"
#include "preset_graph.h"
#include "preset_material.h"

namespace cyclesrender
{

// The first Blenders with the Principled BSDF's Thin Wall and its dispersion (nodespace/cycles_nodes_table.h).
static const maxon::Int32 THIN_WALL_SINCE = 502;
static const maxon::Int32 DISPERSION_SINCE = 503;

class PresetGraph
{
public:
	PresetGraph(MaterialExporter& exporter, NodeGraph& graph, const cinema::BaseMaterial* material, PresetSurface& result)
		: _exporter(exporter), _graph(graph), _material(material), _result(result), _preset(Int(CYCLESPRESET_PRESET)) { }

	maxon::Result<void> Build(maxon::Bool keepAlpha);

private:
	/// A setting: its value, and what is wired in instead when a map is used.
	struct Setting
	{
		cinema::Vector color;
		maxon::Float64 number = 0.0;
		NodeOutput link;
	};

	maxon::Float64 Float(maxon::Int32 id) const { return GetFloatParameter(_material, id, 0.0); }
	maxon::Int32 Int(maxon::Int32 id) const { return GetIntParameter(_material, id, 0); }
	maxon::Bool Bool(maxon::Int32 id) const { return GetBoolParameter(_material, id, false); }
	cinema::Vector Color(maxon::Int32 id) const { return _exporter.GetColors().Input(GetVectorParameter(_material, id, cinema::Vector(0.0))); }
	/// A length in document units as Blender's metres.
	maxon::Float64 Length(maxon::Int32 id) const { return Coords::FromDocument(_exporter.GetDocument()).Length(Float(id)); }
	/// Whether the Blender that renders lacks what came with @p since.
	maxon::Bool Lacks(maxon::Int32 since) const { return _exporter.GetBlenderVersion() != 0 && _exporter.GetBlenderVersion() < since; }
	void Warn(const maxon::String& text) { _exporter.Warn(FormatString("Material \"@\": @", _material->GetName(), text)); }
	maxon::Result<void> MaterialSetting(const maxon::Char* name, const maxon::String& json);

	maxon::Result<void> Coordinates();
	maxon::Result<NodeOutput> Image(maxon::Int32 map, maxon::Bool isColor);
	maxon::Result<NodeOutput> Math(const maxon::Char* operation, const NodeOutput& a, maxon::Float64 b, maxon::Bool reversed = false);
	maxon::Result<Setting> ColorOf(maxon::Int32 id, maxon::Int32 map);
	maxon::Result<Setting> NumberOf(maxon::Int32 id, maxon::Int32 map);
	maxon::Result<void> Feed(const Setting& setting, maxon::Int node, const maxon::Char* socket, maxon::Bool isColor);
	maxon::Result<void> LinkNormal(maxon::Int node);

	maxon::Result<void> Normal();
	maxon::Result<void> Displacement();
	maxon::Result<void> Opacity();
	maxon::Result<void> Principled();
	maxon::Result<void> Transparency(maxon::Int bsdf);
	maxon::Result<NodeOutput> ClearSheet();
	maxon::Result<void> Hair();
	maxon::Result<void> ToonCycles();
	maxon::Result<void> ToonEevee();
	maxon::Result<NodeOutput> Steps(const NodeOutput& value, const maxon::BaseArray<maxon::Float64>& bounds, const cinema::Vector& dark, maxon::Float64 smooth);
	maxon::Result<void> Rim();
	maxon::Result<void> AddEmission();

	MaterialExporter& _exporter;
	NodeGraph& _graph;
	const cinema::BaseMaterial* _material;
	PresetSurface& _result;
	maxon::Int32 _preset;

	maxon::Bool _placed = false;     ///< Coordinates() has run
	NodeOutput _uv;                  ///< where the maps are looked up; invalid: the mesh's UV map
	maxon::Bool _box = false;        ///< _uv is a point for Blender's box projection (a cubic texture tag)
	maxon::Bool _clip = false;       ///< no picture outside the one copy
	NodeOutput _normal;              ///< of the normal and bump maps; invalid without
	NodeOutput _alpha;               ///< the opacity; invalid when opaque
};

maxon::Result<void> PresetGraph::MaterialSetting(const maxon::Char* name, const maxon::String& json)
{
	iferr_scope;
	_result.settings.names.Append(name) iferr_return;
	_result.settings.values.Append(json) iferr_return;
	return maxon::OK;
}

// The texture tag's placement, then the Mapping tab's: the picture is turned around the centre of the UV square and moved
// by the offset (V down, as on the tag), and its tiles are counted from the upper left corner, as the tag's are.
maxon::Result<void> PresetGraph::Coordinates()
{
	iferr_scope;
	if (_placed)
		return maxon::OK;
	_placed = true;
	const TextureMapping& tag = _exporter.GetCurrentMapping();
	if (!tag.IsPlain())
	{
		// (Cinema 4D's projection, not Redshift's, which GetCurrentProjection() gives.)
		const ProjectedUv projected = ProjectTextureTag(_graph, tag, _exporter.GetDocument()) iferr_return;
		if (projected.untranslated.IsPopulated())
			Warn(FormatString("@ is not translated yet.", projected.untranslated));
		_box = projected.box;
		_clip = projected.clip;
		_uv = projected.uv;
		if (!_box)
		{
			_uv = TileTextureTag(_graph, projected.uv, tag) iferr_return;
		}
	}
	_clip = _clip || !Bool(CYCLESPRESET_REPEAT);

	const maxon::Float64 tilesU = Float(CYCLESPRESET_TILES_U);
	const maxon::Float64 tilesV = Float(CYCLESPRESET_TILES_V);
	const maxon::Float64 offsetU = Float(CYCLESPRESET_OFFSET_U);
	const maxon::Float64 offsetV = Float(CYCLESPRESET_OFFSET_V);
	const maxon::Float64 angle = -Float(CYCLESPRESET_ROTATION);   // clockwise, as seen on the surface
	const maxon::Bool turned = angle != 0.0 || offsetU != 0.0 || offsetV != 0.0;
	const maxon::Bool tiled = tilesU != 1.0 || tilesV != 1.0;
	if (!turned && !tiled)
		return maxon::OK;
	if (!_uv.IsValid())
	{
		const maxon::Int coordinates = _graph.Add("ShaderNodeTexCoord") iferr_return;
		_uv = NodeOutput { coordinates, "UV"_s };
	}
	if (_box)
	{
		if (turned)
			Warn("the offset and rotation of its Mapping tab are not translated together with a cubic projection of its texture tag."_s);
		if (tiled)
		{
			const maxon::Int scale = _graph.Add("ShaderNodeVectorMath") iferr_return;
			_graph.SetProperty(scale, "operation", "MULTIPLY"_s);
			_graph.Link(_uv, scale, "Vector") iferr_return;
			_graph.SetInput(scale, "Vector_001", cinema::Vector(tilesU, tilesU, tilesV));
			_uv = NodeOutput { scale, "Vector"_s };
		}
		return maxon::OK;
	}
	if (turned)
	{
		// A Mapping of the type Texture gives R^-1 (uv - location): with location = centre + offset - R centre the turn
		// is around the centre.
		const maxon::Float64 c = maxon::Cos(angle);
		const maxon::Float64 s = maxon::Sin(angle);
		const maxon::Int place = _graph.Add("ShaderNodeMapping") iferr_return;
		_graph.SetProperty(place, "vector_type", "TEXTURE"_s);
		_graph.Link(_uv, place, "Vector") iferr_return;
		_graph.SetInput(place, "Location", cinema::Vector(0.5 + offsetU - 0.5 * (c - s), 0.5 - offsetV - 0.5 * (s + c), 0.0));
		_graph.SetInput(place, "Rotation", cinema::Vector(0.0, 0.0, angle));
		_uv = NodeOutput { place, "Vector"_s };
	}
	if (tiled)
	{
		const maxon::Int tile = _graph.Add("ShaderNodeVectorMath") iferr_return;
		_graph.SetProperty(tile, "operation", "MULTIPLY_ADD"_s);
		_graph.Link(_uv, tile, "Vector") iferr_return;
		_graph.SetInput(tile, "Vector_001", cinema::Vector(tilesU, tilesV, 1.0));
		_graph.SetInput(tile, "Vector_002", cinema::Vector(0.0, 1.0 - tilesV, 0.0));
		_uv = NodeOutput { tile, "Vector"_s };
	}
	return maxon::OK;
}

// The picture of the map whose numbers start at @p map: its colour, or for a number the channel chosen, inverted if asked.
// Invalid when it names no file or one that is not there.
maxon::Result<NodeOutput> PresetGraph::Image(maxon::Int32 map, maxon::Bool isColor)
{
	iferr_scope;
	const cinema::Filename name(FillTileToken(GetFilenameParameter(_material, map + CYCLESPRESET_MAP_FILE).GetString(), _exporter.GetDocument()));
	if (!name.IsPopulated())
		return NodeOutput();
	const maxon::String label = GetPresetSettingName(map);
	maxon::String problem;
	maxon::String path = _exporter.ResolveImagePath(name.GetString(), problem) iferr_return;
	cinema::Filename beside;
	if (!_exporter.GetDocument() && !cinema::GeFExist(cinema::Filename(path)) &&
		cinema::GenerateTexturePath(GetPresetFolder(_material), name, cinema::Filename(), &beside) && beside.IsPopulated())
		path = beside.GetString();   // a thumbnail (GetPresetFolder)
	if (problem.IsPopulated())
		Warn(FormatString("@: @", label, problem));
	if (path.IsEmpty() || !cinema::GeFExist(cinema::Filename(path)))
	{
		if (problem.IsEmpty())
			Warn(FormatString("the picture of its @, \"@\", was not found; the setting's own value is used.", label, name.GetString()));
		return NodeOutput();
	}
	ImageSequence sequence = GetPresetSequence(_material, map);
	const maxon::String missing = CheckImageFiles(path, _exporter.GetFrameOf(sequence), sequence);
	if (missing.IsPopulated())
		Warn(FormatString("@: @", label, missing));
	const ImageSequence* const played = sequence.IsSingle() ? nullptr : &sequence;

	maxon::String image;
	switch (GetIntParameter(_material, map + CYCLESPRESET_MAP_SPACE, CYCLESPRESET_SPACE_AUTO))
	{
		case CYCLESPRESET_SPACE_SRGB: image = _exporter.GetFileImageIdAs(path, "sRGB"_s, played) iferr_return; break;
		case CYCLESPRESET_SPACE_LINEAR: image = _exporter.GetFileImageIdAs(path, "Linear Rec.709"_s, played) iferr_return; break;
		case CYCLESPRESET_SPACE_DATA: image = _exporter.GetFileImageIdAs(path, "Non-Color"_s, played) iferr_return; break;
		default: image = _exporter.GetFileImageId(path, isColor, NOTOK, played) iferr_return; break;
	}
	Coordinates() iferr_return;
	const maxon::Int node = _graph.Add("ShaderNodeTexImage") iferr_return;
	_graph.SetProperty(node, "image", image);
	if (_box)
		_graph.SetProperty(node, "projection", "BOX"_s);
	if (_clip)
		_graph.SetProperty(node, "extension", "CLIP"_s);
	if (_uv.IsValid())
	{
		_graph.Link(_uv, node, "Vector") iferr_return;
	}
	const NodeOutput color { node, "Color"_s };
	if (isColor)
		return color;

	NodeOutput number = color;   // into a number's input: Blender takes the brightness
	const maxon::Int32 channel = GetIntParameter(_material, map + CYCLESPRESET_MAP_CHANNEL, CYCLESPRESET_CHANNEL_BRIGHTNESS);
	if (channel == CYCLESPRESET_CHANNEL_ALPHA)
	{
		number = NodeOutput { node, "Alpha"_s };
	}
	else if (channel != CYCLESPRESET_CHANNEL_BRIGHTNESS)
	{
		const maxon::Int separate = _graph.Add("ShaderNodeSeparateColor") iferr_return;
		_graph.Link(color, separate, "Color") iferr_return;
		number = NodeOutput { separate, channel == CYCLESPRESET_CHANNEL_RED ? "Red"_s : channel == CYCLESPRESET_CHANNEL_GREEN ? "Green"_s : "Blue"_s };
	}
	if (GetBoolParameter(_material, map + CYCLESPRESET_MAP_INVERT, false))
	{
		number = Math("SUBTRACT", number, 1.0, true) iferr_return;
	}
	return number;
}

/// a (operation) b, or b (operation) a when @p reversed.
maxon::Result<NodeOutput> PresetGraph::Math(const maxon::Char* operation, const NodeOutput& a, maxon::Float64 b, maxon::Bool reversed)
{
	iferr_scope;
	const maxon::Int node = _graph.Add("ShaderNodeMath") iferr_return;
	_graph.SetProperty(node, "operation", maxon::String(operation));
	_graph.Link(a, node, reversed ? "Value_001" : "Value") iferr_return;
	_graph.SetInput(node, reversed ? "Value" : "Value_001", b);
	return NodeOutput { node, "Value"_s };
}

maxon::Result<PresetGraph::Setting> PresetGraph::ColorOf(maxon::Int32 id, maxon::Int32 map)
{
	iferr_scope;
	Setting setting;
	setting.color = Color(id);
	const maxon::Float64 strength = maxon::Clamp01(Float(map + CYCLESPRESET_MAP_STRENGTH));
	if (strength <= 0.0)
		return setting;
	setting.link = Image(map, true) iferr_return;
	if (setting.link.IsValid() && strength < 1.0)
	{
		const maxon::Int mix = _graph.Add("ShaderNodeMix") iferr_return;
		_graph.SetProperty(mix, "data_type", "RGBA"_s);
		_graph.SetInput(mix, "Factor_Float", strength);
		_graph.SetInput(mix, "A_Color", setting.color);
		_graph.Link(setting.link, mix, "B_Color") iferr_return;
		setting.link = NodeOutput { mix, "Result_Color"_s };
	}
	return setting;
}

maxon::Result<PresetGraph::Setting> PresetGraph::NumberOf(maxon::Int32 id, maxon::Int32 map)
{
	iferr_scope;
	Setting setting;
	setting.number = Float(id);
	const maxon::Float64 strength = maxon::Clamp01(Float(map + CYCLESPRESET_MAP_STRENGTH));
	if (strength <= 0.0)
		return setting;
	setting.link = Image(map, false) iferr_return;
	if (setting.link.IsValid() && strength < 1.0)
	{
		const maxon::Int mix = _graph.Add("ShaderNodeMix") iferr_return;
		_graph.SetProperty(mix, "data_type", "FLOAT"_s);
		_graph.SetInput(mix, "Factor_Float", strength);
		_graph.SetInput(mix, "A_Float", setting.number);
		_graph.Link(setting.link, mix, "B_Float") iferr_return;
		setting.link = NodeOutput { mix, "Result_Float"_s };
	}
	return setting;
}

maxon::Result<void> PresetGraph::Feed(const Setting& setting, maxon::Int node, const maxon::Char* socket, maxon::Bool isColor)
{
	iferr_scope;
	if (setting.link.IsValid())
	{
		_graph.Link(setting.link, node, socket) iferr_return;
	}
	else if (isColor)
	{
		_graph.SetInput(node, socket, setting.color);
	}
	else
	{
		_graph.SetInput(node, socket, setting.number);
	}
	return maxon::OK;
}

maxon::Result<void> PresetGraph::LinkNormal(maxon::Int node)
{
	iferr_scope;
	if (_normal.IsValid())
	{
		_graph.Link(_normal, node, "Normal") iferr_return;
	}
	return maxon::OK;
}

// The normal map, and the bump map on top of it. The bump is Blender's own: a height in space, not Cinema 4D's step from
// texel to texel (a classic material's), since the setting is a length.
maxon::Result<void> PresetGraph::Normal()
{
	iferr_scope;
	const maxon::Float64 normalStrength = Float(CYCLESPRESET_NORMAL_MAP_STRENGTH);
	if (normalStrength > 0.0)
	{
		NodeOutput color = Image(CYCLESPRESET_NORMAL_MAP, false) iferr_return;
		if (color.IsValid())
		{
			if (Bool(CYCLESPRESET_NORMAL_FLIP_Y))
			{
				const maxon::Int flip = _graph.Add("ShaderNodeVectorMath") iferr_return;
				_graph.SetProperty(flip, "operation", "MULTIPLY_ADD"_s);
				_graph.Link(color, flip, "Vector") iferr_return;
				_graph.SetInput(flip, "Vector_001", cinema::Vector(1.0, -1.0, 1.0));
				_graph.SetInput(flip, "Vector_002", cinema::Vector(0.0, 1.0, 0.0));
				color = NodeOutput { flip, "Vector"_s };
			}
			const maxon::Int map = _graph.Add("ShaderNodeNormalMap") iferr_return;
			_graph.SetProperty(map, "space", "TANGENT"_s);
			_graph.SetInput(map, "Strength", normalStrength);
			_graph.Link(color, map, "Color") iferr_return;
			_normal = NodeOutput { map, "Normal"_s };
		}
	}
	const maxon::Float64 bumpStrength = Float(CYCLESPRESET_BUMP_MAP_STRENGTH);
	if (bumpStrength > 0.0)
	{
		const NodeOutput height = Image(CYCLESPRESET_BUMP_MAP, false) iferr_return;
		if (height.IsValid())
		{
			const maxon::Int bump = _graph.Add("ShaderNodeBump") iferr_return;
			_graph.SetInput(bump, "Strength", maxon::Clamp01(bumpStrength));
			_graph.SetInput(bump, "Distance", Length(CYCLESPRESET_BUMP_HEIGHT));
			_graph.Link(height, bump, "Height") iferr_return;
			LinkNormal(bump) iferr_return;
			_normal = NodeOutput { bump, "Normal"_s };
		}
	}
	return maxon::OK;
}

maxon::Result<void> PresetGraph::Displacement()
{
	iferr_scope;
	const maxon::Float64 strength = Float(CYCLESPRESET_DISPLACEMENT_MAP_STRENGTH);
	if (strength <= 0.0)
		return maxon::OK;
	const NodeOutput height = Image(CYCLESPRESET_DISPLACEMENT_MAP, false) iferr_return;
	if (!height.IsValid())
		return maxon::OK;
	const maxon::Int node = _graph.Add("ShaderNodeDisplacement") iferr_return;
	_graph.SetProperty(node, "space", "OBJECT"_s);
	_graph.Link(height, node, "Height") iferr_return;
	_graph.SetInput(node, "Midlevel", Float(CYCLESPRESET_DISPLACEMENT_MIDLEVEL));
	_graph.SetInput(node, "Scale", Length(CYCLESPRESET_DISPLACEMENT_HEIGHT) * strength);
	_result.displacement = NodeOutput { node, "Displacement"_s };
	const maxon::Int32 method = Int(CYCLESPRESET_DISPLACEMENT_METHOD);
	return MaterialSetting("displacement_method",
		method == CYCLESPRESET_DISPLACEMENT_GEOMETRY ? "\"DISPLACEMENT\""_s : method == CYCLESPRESET_DISPLACEMENT_BUMP ? "\"BUMP\""_s : "\"BOTH\""_s);
}

maxon::Result<void> PresetGraph::Opacity()
{
	iferr_scope;
	const Setting opacity = NumberOf(CYCLESPRESET_OPACITY, CYCLESPRESET_OPACITY_MAP) iferr_return;
	_alpha = opacity.link;
	if (!_alpha.IsValid() && opacity.number < 1.0)
	{
		const maxon::Int value = _graph.Add("ShaderNodeValue") iferr_return;
		_graph.SetOutputJson(value, "Value", JsonNumber(maxon::Clamp01(opacity.number)));
		_alpha = NodeOutput { value, "Value"_s };
	}
	return maxon::OK;
}

// Diffuse, Glossy, Transparent and Metallic.
maxon::Result<void> PresetGraph::Principled()
{
	iferr_scope;
	const maxon::Bool diffuse = _preset == CYCLESPRESET_PRESET_DIFFUSE;
	const maxon::Bool glossy = _preset == CYCLESPRESET_PRESET_GLOSSY;
	const maxon::Bool transparent = _preset == CYCLESPRESET_PRESET_TRANSPARENT;
	const maxon::Bool metallic = _preset == CYCLESPRESET_PRESET_METALLIC;

	if (transparent && Bool(CYCLESPRESET_THIN_WALL) && (_exporter.IsEevee() || Lacks(THIN_WALL_SINCE)))
	{
		_result.surface = ClearSheet() iferr_return;
		return AddEmission();
	}

	const maxon::Int bsdf = _graph.Add("ShaderNodeBsdfPrincipled") iferr_return;
	_result.surface = NodeOutput { bsdf, "BSDF"_s };
	const Setting color = ColorOf(CYCLESPRESET_COLOR, CYCLESPRESET_COLOR_MAP) iferr_return;
	Feed(color, bsdf, "Base Color", true) iferr_return;
	if (diffuse || glossy)
	{
		const Setting roughness = NumberOf(CYCLESPRESET_DIFFUSE_ROUGHNESS, CYCLESPRESET_DIFFUSE_ROUGHNESS_MAP) iferr_return;
		Feed(roughness, bsdf, "Diffuse Roughness", false) iferr_return;
		const Setting weight = NumberOf(CYCLESPRESET_SUBSURFACE_WEIGHT, CYCLESPRESET_SUBSURFACE_MAP) iferr_return;
		Feed(weight, bsdf, "Subsurface Weight", false) iferr_return;
		// (The radius is three lengths, no colour: not converted.)
		_graph.SetInput(bsdf, "Subsurface Radius", GetVectorParameter(_material, CYCLESPRESET_SUBSURFACE_RADIUS, cinema::Vector(1.0, 0.2, 0.1)));
		_graph.SetInput(bsdf, "Subsurface Scale", Length(CYCLESPRESET_SUBSURFACE_SCALE));
	}
	if (diffuse)
	{
		// Matte: no reflection at all but the sheen.
		_graph.SetInput(bsdf, "Specular IOR Level", 0.0);
		_graph.SetInput(bsdf, "Roughness", 1.0);
		_graph.SetInput(bsdf, "Sheen Weight", Float(CYCLESPRESET_SHEEN_WEIGHT));
		_graph.SetInput(bsdf, "Sheen Roughness", Float(CYCLESPRESET_SHEEN_ROUGHNESS));
		_graph.SetInput(bsdf, "Sheen Tint", Color(CYCLESPRESET_SHEEN_TINT));
	}
	else
	{
		const Setting roughness = NumberOf(CYCLESPRESET_ROUGHNESS, CYCLESPRESET_ROUGHNESS_MAP) iferr_return;
		Feed(roughness, bsdf, "Roughness", false) iferr_return;
		_graph.SetInput(bsdf, "Thin Film Thickness", Float(CYCLESPRESET_FILM_THICKNESS));
		_graph.SetInput(bsdf, "Thin Film IOR", Float(CYCLESPRESET_FILM_IOR));
	}
	if (glossy || transparent)
		_graph.SetInput(bsdf, "IOR", maxon::Max(1.0, Float(CYCLESPRESET_IOR)));
	if (glossy)
	{
		const Setting specular = NumberOf(CYCLESPRESET_SPECULAR, CYCLESPRESET_SPECULAR_MAP) iferr_return;
		Feed(specular, bsdf, "Specular IOR Level", false) iferr_return;
	}
	if (metallic)
	{
		const Setting metalness = NumberOf(CYCLESPRESET_METALNESS, CYCLESPRESET_METALNESS_MAP) iferr_return;
		Feed(metalness, bsdf, "Metallic", false) iferr_return;
	}
	if (glossy || metallic)
	{
		_graph.SetInput(bsdf, "Specular Tint", Color(CYCLESPRESET_SPECULAR_TINT));
		_graph.SetInput(bsdf, "Anisotropic", Float(CYCLESPRESET_ANISOTROPY));
		// Blender counts the turn in whole ones.
		_graph.SetInput(bsdf, "Anisotropic Rotation", Float(CYCLESPRESET_ANISOTROPY_ROTATION) / maxon::PI2);
		const Setting coat = NumberOf(CYCLESPRESET_COAT_WEIGHT, CYCLESPRESET_COAT_MAP) iferr_return;
		Feed(coat, bsdf, "Coat Weight", false) iferr_return;
		_graph.SetInput(bsdf, "Coat Roughness", Float(CYCLESPRESET_COAT_ROUGHNESS));
		_graph.SetInput(bsdf, "Coat IOR", maxon::Max(1.0, Float(CYCLESPRESET_COAT_IOR)));
		_graph.SetInput(bsdf, "Coat Tint", Color(CYCLESPRESET_COAT_TINT));
	}
	LinkNormal(bsdf) iferr_return;

	const Setting emission = ColorOf(CYCLESPRESET_EMISSION_COLOR, CYCLESPRESET_EMISSION_MAP) iferr_return;
	Feed(emission, bsdf, "Emission Color", true) iferr_return;
	_graph.SetInput(bsdf, "Emission Strength", Float(CYCLESPRESET_EMISSION_STRENGTH));

	if (transparent)
	{
		Transparency(bsdf) iferr_return;
	}
	return maxon::OK;
}

maxon::Result<void> PresetGraph::Transparency(maxon::Int bsdf)
{
	iferr_scope;
	const Setting transmission = NumberOf(CYCLESPRESET_TRANSMISSION, CYCLESPRESET_TRANSMISSION_MAP) iferr_return;
	Feed(transmission, bsdf, "Transmission Weight", false) iferr_return;
	const maxon::Bool thin = Bool(CYCLESPRESET_THIN_WALL);
	if (thin)
		_graph.SetInputJson(bsdf, "Thin Wall", "true"_s);
	const maxon::Float64 dispersion = Float(CYCLESPRESET_DISPERSION);
	if (dispersion > 0.0 && Lacks(DISPERSION_SINCE))
	{
		Warn("its dispersion needs Blender 5.3 or newer; it renders without."_s);
	}
	else if (dispersion > 0.0)
	{
		_graph.SetInput(bsdf, "Transmission Dispersion Scale", dispersion);
		_graph.SetInput(bsdf, "Transmission Dispersion Abbe Number", Float(CYCLESPRESET_DISPERSION_ABBE));
	}
	// Eevee sees through a surface that refracts only when told to trace it, and only while the scene traces rays (measured: it
	// shows the world alone else).
	MaterialSetting("use_raytrace_refraction", "true"_s) iferr_return;
	cinema::BaseDocument* const doc = _exporter.GetDocument();
	if (_exporter.IsEevee() && doc && !GetDocumentRenderSettings(doc).GetBool(EEVEE_RAYTRACING))
		Warn("Eevee shows what is behind it only with \"Raytracing\" switched on in the Render Settings; it shows the world alone now."_s);

	if (Bool(CYCLESPRESET_ABSORPTION) && !thin)
	{
		if (_exporter.IsEevee())
			Warn("its absorption does not show in Eevee, which leaves out the volume behind a surface that refracts."_s);
		// What is left after the distance d is the colour c: c = exp(-sigma d). Blender's node takes sigma = (1 - colour) * density.
		const cinema::Vector left = Color(CYCLESPRESET_ABSORPTION_COLOR);
		const maxon::Float64 distance = maxon::Max(Length(CYCLESPRESET_ABSORPTION_DISTANCE), 1e-6);
		cinema::Vector sigma;
		for (maxon::Int i = 0; i < 3; ++i)
			sigma[i] = -maxon::Ln(maxon::ClampValue(left[i], 1e-4, 1.0)) / distance;
		const maxon::Float64 density = maxon::Max(sigma.x, maxon::Max(sigma.y, sigma.z));
		if (density > 0.0)
		{
			const maxon::Int absorption = _graph.Add("ShaderNodeVolumeAbsorption") iferr_return;
			_graph.SetInput(absorption, "Color", cinema::Vector(1.0) - sigma / density);
			_graph.SetInput(absorption, "Density", density);
			_result.volume = NodeOutput { absorption, "Volume"_s };
		}
	}
	if (Bool(CYCLESPRESET_CLEAR_SHADOWS))
	{
		const maxon::Int path = _graph.Add("ShaderNodeLightPath") iferr_return;
		const maxon::Int clear = _graph.Add("ShaderNodeBsdfTransparent") iferr_return;
		const Setting color = ColorOf(CYCLESPRESET_COLOR, CYCLESPRESET_COLOR_MAP) iferr_return;
		Feed(color, clear, "Color", true) iferr_return;
		const maxon::Int mix = _graph.Add("ShaderNodeMixShader") iferr_return;
		_graph.Link(NodeOutput { path, "Is Shadow Ray"_s }, mix, "Fac") iferr_return;
		_graph.Link(_result.surface, mix, 1) iferr_return;
		_graph.Link(NodeOutput { clear, "BSDF"_s }, mix, 2) iferr_return;
		_result.surface = NodeOutput { mix, "Shader"_s };
	}
	return maxon::OK;
}

// A thin wall without the Principled BSDF's Thin Wall: what passes goes straight through, tinted, and the rest is reflected. For
// Blender 5.0 and 5.1, which lack it, and for Eevee, which shows through its Thin Wall only while it traces rays (measured: grey else).
maxon::Result<NodeOutput> PresetGraph::ClearSheet()
{
	iferr_scope;
	const maxon::Int clear = _graph.Add("ShaderNodeBsdfTransparent") iferr_return;
	const Setting color = ColorOf(CYCLESPRESET_COLOR, CYCLESPRESET_COLOR_MAP) iferr_return;
	Feed(color, clear, "Color", true) iferr_return;
	const maxon::Int reflection = _graph.Add("ShaderNodeBsdfGlossy") iferr_return;
	_graph.SetInput(reflection, "Color", cinema::Vector(1.0));
	const Setting roughness = NumberOf(CYCLESPRESET_ROUGHNESS, CYCLESPRESET_ROUGHNESS_MAP) iferr_return;
	Feed(roughness, reflection, "Roughness", false) iferr_return;
	LinkNormal(reflection) iferr_return;
	const maxon::Int fresnel = _graph.Add("ShaderNodeFresnel") iferr_return;
	// The node turns the index round on a back face, as inside glass, where all is reflected from 42 degrees on; a sheet has no
	// inside, so a back face is given the inverse and reflects as the front does.
	const maxon::Float64 ior = maxon::Max(1.0, Float(CYCLESPRESET_IOR));
	const maxon::Int geometry = _graph.Add("ShaderNodeNewGeometry") iferr_return;
	const maxon::Int side = _graph.Add("ShaderNodeMix") iferr_return;
	_graph.SetProperty(side, "data_type", "FLOAT"_s);
	_graph.Link(NodeOutput { geometry, "Backfacing"_s }, side, "Factor_Float") iferr_return;
	_graph.SetInput(side, "A_Float", ior);
	_graph.SetInput(side, "B_Float", 1.0 / ior);
	_graph.Link(NodeOutput { side, "Result_Float"_s }, fresnel, "IOR") iferr_return;
	LinkNormal(fresnel) iferr_return;
	const maxon::Int mix = _graph.Add("ShaderNodeMixShader") iferr_return;
	_graph.Link(NodeOutput { fresnel, "Fac"_s }, mix, "Fac") iferr_return;
	_graph.Link(NodeOutput { clear, "BSDF"_s }, mix, 1) iferr_return;
	_graph.Link(NodeOutput { reflection, "BSDF"_s }, mix, 2) iferr_return;
	if (Float(CYCLESPRESET_TRANSMISSION) < 1.0 || GetFilenameParameter(_material, CYCLESPRESET_TRANSMISSION_MAP).IsPopulated() || Float(CYCLESPRESET_FILM_THICKNESS) > 0.0 ||
		Float(CYCLESPRESET_DISPERSION) > 0.0)
	{
		Warn(FormatString("Thin Walled is rendered as a clear sheet with a reflection @, without its transmission, thin film and dispersion.",
			_exporter.IsEevee() ? "in Eevee"_s : "before Blender 5.2"_s));
	}
	return NodeOutput { mix, "Shader"_s };
}

// The colour a Principled Hair BSDF gives its melanin, for the stand-in in Eevee: the absorption of the two pigments
// (Chiang et al. 2016) turned back into a colour by the inverse of that model's fit for the roughness across the hair.
static cinema::Vector MelaninColor(maxon::Float64 melanin, maxon::Float64 redness, maxon::Float64 radialRoughness)
{
	const maxon::Float64 amount = -maxon::Ln(maxon::Max(1.0 - maxon::Clamp01(melanin), 1e-4));
	const cinema::Vector sigma = cinema::Vector(0.506, 0.841, 1.653) * (amount * (1.0 - redness)) + cinema::Vector(0.343, 0.733, 1.924) * (amount * redness);
	const maxon::Float64 x = maxon::Clamp01(radialRoughness);
	const maxon::Float64 fit = (((((0.245 * x) + 5.574) * x - 10.73) * x + 2.532) * x - 0.215) * x + 5.969;
	cinema::Vector color;
	for (maxon::Int i = 0; i < 3; ++i)
		color[i] = maxon::Exp(-maxon::Sqrt(sigma[i]) * fit);
	return color;
}

maxon::Result<void> PresetGraph::Hair()
{
	iferr_scope;
	const maxon::Bool melanin = Int(CYCLESPRESET_HAIR_COLORING) == CYCLESPRESET_HAIR_COLORING_MELANIN;
	if (_exporter.IsEevee())
	{
		Warn("the Hair preset is a shader of Cycles (Principled Hair BSDF); Eevee renders a glossy surface of the hair's colour, without its random settings."_s);
		const maxon::Int bsdf = _graph.Add("ShaderNodeBsdfPrincipled") iferr_return;
		if (melanin)
		{
			const cinema::Vector tint = Color(CYCLESPRESET_HAIR_TINT);
			const cinema::Vector color = MelaninColor(Float(CYCLESPRESET_HAIR_MELANIN), maxon::Clamp01(Float(CYCLESPRESET_HAIR_REDNESS)), Float(CYCLESPRESET_HAIR_RADIAL_ROUGHNESS));
			_graph.SetInput(bsdf, "Base Color", cinema::Vector(color.x * tint.x, color.y * tint.y, color.z * tint.z));
		}
		else
		{
			const Setting color = ColorOf(CYCLESPRESET_COLOR, CYCLESPRESET_COLOR_MAP) iferr_return;
			Feed(color, bsdf, "Base Color", true) iferr_return;
		}
		_graph.SetInput(bsdf, "Roughness", Float(CYCLESPRESET_HAIR_ROUGHNESS));
		_graph.SetInput(bsdf, "IOR", maxon::Max(1.0, Float(CYCLESPRESET_HAIR_IOR)));
		_graph.SetInput(bsdf, "Coat Weight", Float(CYCLESPRESET_HAIR_COAT));
		_result.surface = NodeOutput { bsdf, "BSDF"_s };
		return maxon::OK;
	}
	const maxon::Int bsdf = _graph.Add("ShaderNodeBsdfHairPrincipled") iferr_return;
	_graph.SetProperty(bsdf, "model", "CHIANG"_s);
	_graph.SetProperty(bsdf, "parametrization", melanin ? "MELANIN"_s : "COLOR"_s);
	if (melanin)
	{
		_graph.SetInput(bsdf, "Melanin", Float(CYCLESPRESET_HAIR_MELANIN));
		_graph.SetInput(bsdf, "Melanin Redness", Float(CYCLESPRESET_HAIR_REDNESS));
		_graph.SetInput(bsdf, "Tint", Color(CYCLESPRESET_HAIR_TINT));
		_graph.SetInput(bsdf, "Random Color", Float(CYCLESPRESET_HAIR_RANDOM_COLOR));
	}
	else
	{
		const Setting color = ColorOf(CYCLESPRESET_COLOR, CYCLESPRESET_COLOR_MAP) iferr_return;
		Feed(color, bsdf, "Color", true) iferr_return;
	}
	_graph.SetInput(bsdf, "Roughness", Float(CYCLESPRESET_HAIR_ROUGHNESS));
	_graph.SetInput(bsdf, "Radial Roughness", Float(CYCLESPRESET_HAIR_RADIAL_ROUGHNESS));
	_graph.SetInput(bsdf, "Random Roughness", Float(CYCLESPRESET_HAIR_RANDOM_ROUGHNESS));
	_graph.SetInput(bsdf, "Coat", Float(CYCLESPRESET_HAIR_COAT));
	_graph.SetInput(bsdf, "IOR", maxon::Max(1.0, Float(CYCLESPRESET_HAIR_IOR)));
	_graph.SetInput(bsdf, "Offset", Float(CYCLESPRESET_HAIR_OFFSET));
	_result.surface = NodeOutput { bsdf, "BSDF"_s };
	return maxon::OK;
}

maxon::Result<void> PresetGraph::ToonCycles()
{
	iferr_scope;
	if (_preset == CYCLESPRESET_PRESET_TOON_EEVEE)
		Warn("the preset Toon (Eevee) is made for Eevee (Shader to RGB); Cycles renders it with its Toon BSDF: one lit tone, without the steps, the shade tint and the exposure."_s);
	const maxon::Int diffuse = _graph.Add("ShaderNodeBsdfToon") iferr_return;
	_graph.SetProperty(diffuse, "component", "DIFFUSE"_s);
	const Setting color = ColorOf(CYCLESPRESET_COLOR, CYCLESPRESET_COLOR_MAP) iferr_return;
	Feed(color, diffuse, "Color", true) iferr_return;
	_graph.SetInput(diffuse, "Size", Float(CYCLESPRESET_TOON_SIZE));
	_graph.SetInput(diffuse, "Smooth", Float(CYCLESPRESET_TOON_SMOOTH));
	LinkNormal(diffuse) iferr_return;
	_result.surface = NodeOutput { diffuse, "BSDF"_s };
	if (Bool(CYCLESPRESET_HIGHLIGHT))
	{
		const maxon::Int glossy = _graph.Add("ShaderNodeBsdfToon") iferr_return;
		_graph.SetProperty(glossy, "component", "GLOSSY"_s);
		_graph.SetInput(glossy, "Color", Color(CYCLESPRESET_HIGHLIGHT_COLOR) * Float(CYCLESPRESET_HIGHLIGHT_STRENGTH));
		_graph.SetInput(glossy, "Size", Float(CYCLESPRESET_HIGHLIGHT_SIZE));
		_graph.SetInput(glossy, "Smooth", Float(CYCLESPRESET_HIGHLIGHT_SMOOTH));
		LinkNormal(glossy) iferr_return;
		const maxon::Int add = _graph.Add("ShaderNodeAddShader") iferr_return;
		_graph.Link(_result.surface, add, "Shader") iferr_return;
		_graph.Link(NodeOutput { glossy, "BSDF"_s }, add, "Shader_001") iferr_return;
		_result.surface = NodeOutput { add, "Shader"_s };
	}
	return maxon::OK;
}

// @p value cut into flat tones at @p bounds (rising), from @p dark up to white in equal steps. @p smooth, 0 to 1, is how much
// of the narrowest tone the change from one to the next takes.
maxon::Result<NodeOutput> PresetGraph::Steps(const NodeOutput& value, const maxon::BaseArray<maxon::Float64>& bounds, const cinema::Vector& dark, maxon::Float64 smooth)
{
	iferr_scope;
	maxon::Float64 narrowest = 1.0;
	maxon::Float64 last = 0.0;
	for (const maxon::Float64 bound : bounds)
	{
		narrowest = maxon::Min(narrowest, bound - last);
		last = bound;
	}
	narrowest = maxon::Min(narrowest, 1.0 - last);
	const maxon::Float64 half = 0.5 * maxon::Clamp01(smooth) * maxon::Max(narrowest, 0.0);
	const maxon::Bool sharp = half < 1e-4;

	maxon::String stops;
	auto stop = [&stops, &dark, &bounds](maxon::Float64 position, maxon::Int tone)
	{
		const cinema::Vector color = Blend(dark, cinema::Vector(1.0), maxon::Float64(tone) / maxon::Float64(bounds.GetCount()));
		if (stops.IsPopulated())
			stops += ","_s;
		stops += FormatString("[@,@,@,@,1]", JsonNumber(position), JsonNumber(color.x), JsonNumber(color.y), JsonNumber(color.z));
	};
	stop(0.0, 0);
	for (maxon::Int i = 0; i < bounds.GetCount(); ++i)
	{
		if (!sharp)
			stop(bounds[i] - half, i);
		stop(bounds[i] + (sharp ? 0.0 : half), i + 1);
	}
	const maxon::Int ramp = _graph.Add("ShaderNodeValToRGB") iferr_return;
	_graph.SetPropertyJson(ramp, "color_ramp", FormatString("{\"interpolation\":\"@\",\"elements\":[@]}", sharp ? "CONSTANT"_s : "LINEAR"_s, stops));
	_graph.Link(value, ramp, "Fac") iferr_return;
	return NodeOutput { ramp, "Color"_s };
}

maxon::Result<void> PresetGraph::ToonEevee()
{
	iferr_scope;
	const maxon::Bool own = _preset == CYCLESPRESET_PRESET_TOON_EEVEE;
	if (!own)
		Warn("the preset Toon (Cycles) is made for Cycles (Toon BSDF), which Eevee lacks; Eevee renders two flat tones of the same settings (Shader to RGB)."_s);

	// The light on a white surface, cut into tones, colours the material: the tones do not depend on its colour.
	const maxon::Int white = _graph.Add("ShaderNodeBsdfDiffuse") iferr_return;
	_graph.SetInput(white, "Color", cinema::Vector(1.0));
	LinkNormal(white) iferr_return;
	const maxon::Int light = _graph.Add("ShaderNodeShaderToRGB") iferr_return;
	_graph.Link(NodeOutput { white, "BSDF"_s }, light, "Shader") iferr_return;
	const NodeOutput exposed = Math("MULTIPLY", NodeOutput { light, "Color"_s }, own ? Float(CYCLESPRESET_TOON_EXPOSURE) : 1.0) iferr_return;
	maxon::BaseArray<maxon::Float64> bounds;
	if (own)
	{
		const maxon::Int32 steps = maxon::ClampValue(Int(CYCLESPRESET_TOON_STEPS), maxon::Int32(2), maxon::Int32(10));
		for (maxon::Int32 i = 1; i < steps; ++i)
		{
			bounds.Append(maxon::Float64(i) / steps) iferr_return;
		}
	}
	else
	{
		// The Toon BSDF's size is an angle: at 1 all that faces the light is lit.
		bounds.Append(maxon::ClampValue(1.0 - Float(CYCLESPRESET_TOON_SIZE), 0.01, 0.99)) iferr_return;
	}
	const NodeOutput tones = Steps(exposed, bounds, own ? Color(CYCLESPRESET_TOON_SHADE) : cinema::Vector(0.0), Float(CYCLESPRESET_TOON_SMOOTH)) iferr_return;
	const Setting color = ColorOf(CYCLESPRESET_COLOR, CYCLESPRESET_COLOR_MAP) iferr_return;
	const maxon::Int tinted = _graph.Add("ShaderNodeMix") iferr_return;
	_graph.SetProperty(tinted, "data_type", "RGBA"_s);
	_graph.SetProperty(tinted, "blend_type", "MULTIPLY"_s);
	_graph.SetInput(tinted, "Factor_Float", 1.0);
	Feed(color, tinted, "A_Color", true) iferr_return;
	_graph.Link(tones, tinted, "B_Color") iferr_return;
	NodeOutput shown { tinted, "Result_Color"_s };

	if (Bool(CYCLESPRESET_HIGHLIGHT))
	{
		// A soft reflection of the lights, cut once: a larger size is a rougher reflection, cut lower.
		const maxon::Float64 size = maxon::Clamp01(Float(CYCLESPRESET_HIGHLIGHT_SIZE));
		const maxon::Int glossy = _graph.Add("ShaderNodeBsdfGlossy") iferr_return;
		_graph.SetInput(glossy, "Color", cinema::Vector(1.0));
		_graph.SetInput(glossy, "Roughness", 0.15 + 0.6 * size);
		LinkNormal(glossy) iferr_return;
		const maxon::Int reflected = _graph.Add("ShaderNodeShaderToRGB") iferr_return;
		_graph.Link(NodeOutput { glossy, "BSDF"_s }, reflected, "Shader") iferr_return;
		maxon::BaseArray<maxon::Float64> cut;
		cut.Append(maxon::ClampValue(1.0 - size, 0.05, 0.95)) iferr_return;
		const NodeOutput mask = Steps(NodeOutput { reflected, "Color"_s }, cut, cinema::Vector(0.0), Float(CYCLESPRESET_HIGHLIGHT_SMOOTH)) iferr_return;
		const NodeOutput amount = Math("MULTIPLY", mask, maxon::Clamp01(Float(CYCLESPRESET_HIGHLIGHT_STRENGTH))) iferr_return;
		const maxon::Int lit = _graph.Add("ShaderNodeMix") iferr_return;
		_graph.SetProperty(lit, "data_type", "RGBA"_s);
		_graph.Link(amount, lit, "Factor_Float") iferr_return;
		_graph.Link(shown, lit, "A_Color") iferr_return;
		_graph.SetInput(lit, "B_Color", Color(CYCLESPRESET_HIGHLIGHT_COLOR));
		shown = NodeOutput { lit, "Result_Color"_s };
	}
	const maxon::Int flat = _graph.Add("ShaderNodeEmission") iferr_return;
	_graph.Link(shown, flat, "Color") iferr_return;
	_graph.SetInput(flat, "Strength", 1.0);
	_result.surface = NodeOutput { flat, "Emission"_s };
	return maxon::OK;
}

// A flat band where the surface turns away from the camera, over what is there; the same in both engines.
maxon::Result<void> PresetGraph::Rim()
{
	iferr_scope;
	if (!Bool(CYCLESPRESET_RIM) || Float(CYCLESPRESET_RIM_SIZE) <= 0.0)
		return maxon::OK;
	const maxon::Int facing = _graph.Add("ShaderNodeLayerWeight") iferr_return;
	_graph.SetInput(facing, "Blend", 0.5);   // 1 - |cos| as it is
	LinkNormal(facing) iferr_return;
	maxon::BaseArray<maxon::Float64> cut;
	cut.Append(maxon::ClampValue(1.0 - Float(CYCLESPRESET_RIM_SIZE), 0.0, 0.99)) iferr_return;
	const NodeOutput mask = Steps(NodeOutput { facing, "Facing"_s }, cut, cinema::Vector(0.0), Float(CYCLESPRESET_RIM_SMOOTH)) iferr_return;
	const maxon::Int band = _graph.Add("ShaderNodeEmission") iferr_return;
	_graph.SetInput(band, "Color", Color(CYCLESPRESET_RIM_COLOR));
	_graph.SetInput(band, "Strength", Float(CYCLESPRESET_RIM_STRENGTH));
	const maxon::Int mix = _graph.Add("ShaderNodeMixShader") iferr_return;
	_graph.Link(mask, mix, "Fac") iferr_return;
	_graph.Link(_result.surface, mix, 1) iferr_return;
	_graph.Link(NodeOutput { band, "Emission"_s }, mix, 2) iferr_return;
	_result.surface = NodeOutput { mix, "Shader"_s };
	return maxon::OK;
}

// The Emission tab, for a surface that is no Principled BSDF.
maxon::Result<void> PresetGraph::AddEmission()
{
	iferr_scope;
	if (Float(CYCLESPRESET_EMISSION_STRENGTH) <= 0.0)
		return maxon::OK;
	const maxon::Int emission = _graph.Add("ShaderNodeEmission") iferr_return;
	const Setting color = ColorOf(CYCLESPRESET_EMISSION_COLOR, CYCLESPRESET_EMISSION_MAP) iferr_return;
	Feed(color, emission, "Color", true) iferr_return;
	_graph.SetInput(emission, "Strength", Float(CYCLESPRESET_EMISSION_STRENGTH));
	const maxon::Int add = _graph.Add("ShaderNodeAddShader") iferr_return;
	_graph.Link(_result.surface, add, "Shader") iferr_return;
	_graph.Link(NodeOutput { emission, "Emission"_s }, add, "Shader_001") iferr_return;
	_result.surface = NodeOutput { add, "Shader"_s };
	return maxon::OK;
}

maxon::Result<void> PresetGraph::Build(maxon::Bool keepAlpha)
{
	iferr_scope;
	Opacity() iferr_return;
	const maxon::Bool hair = _preset == CYCLESPRESET_PRESET_HAIR;
	if (!hair)
	{
		Normal() iferr_return;
		Displacement() iferr_return;
	}
	if (hair)
	{
		Hair() iferr_return;
	}
	else if (_preset == CYCLESPRESET_PRESET_TOON_EEVEE || _preset == CYCLESPRESET_PRESET_TOON_CYCLES)
	{
		if (_exporter.IsEevee())
		{
			ToonEevee() iferr_return;
		}
		else
		{
			ToonCycles() iferr_return;
		}
		Rim() iferr_return;
		AddEmission() iferr_return;
	}
	else
	{
		Principled() iferr_return;
	}

	// The opacity over whatever was built, or handed to the caller.
	if (_alpha.IsValid() && keepAlpha)
	{
		_result.alpha = _alpha;
	}
	else if (_alpha.IsValid())
	{
		const maxon::Int clear = _graph.Add("ShaderNodeBsdfTransparent") iferr_return;
		const maxon::Int mix = _graph.Add("ShaderNodeMixShader") iferr_return;
		_graph.Link(_alpha, mix, "Fac") iferr_return;
		_graph.Link(NodeOutput { clear, "BSDF"_s }, mix, 1) iferr_return;
		_graph.Link(_result.surface, mix, 2) iferr_return;
		_result.surface = NodeOutput { mix, "Shader"_s };
	}
	return maxon::OK;
}

maxon::Result<void> BuildPresetSurface(MaterialExporter& exporter, NodeGraph& graph, const cinema::BaseMaterial* material, maxon::Bool keepAlpha, PresetSurface& result)
{
	return PresetGraph(exporter, graph, material, result).Build(keepAlpha);
}

} // namespace cyclesrender
