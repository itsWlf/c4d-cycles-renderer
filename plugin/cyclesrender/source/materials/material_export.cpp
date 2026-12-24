// SPDX-License-Identifier: Apache-2.0
// Materials as scene items (material_export.h).
//
// In this file, in order: how a texture tag places textures (TextureMapping); the classic
// material as a node graph (ClassicMaterialGraph, one method per channel); image items and
// the cache of baked shaders; and at the end the dispatch: WriteLayers() decides which
// translator a material goes to, GetMaterialId() hands out ids and writes each material once.

#include "c4d.h"
#include "c4d_reflection.h"
#include "mmaterial.h"
#include "maxon/file_utilities.h"
#include "maxon/spinlock.h"
#include "ttexture.h"
#include "xbitmap.h"
#include "xslagradient.h"
#include "xslanoise.h"

#include "cycles_node_material.h"
#include "../ids.h"
#include "exchange_material.h"
#include "../nodespace/cycles_nodes.h"
#include "octane_material.h"
#include "redshift_legacy.h"
#include "redshift_material.h"
#include "shader_translate.h"

#include "../nodespace/object_link.h"
#include "../scene/coords.h"
#include "../scene/parameters.h"
#include "../scene/scene_exporter.h"
#include "../sdk_compat.h"
#include "baked_files.h"
#include "image_files.h"
#include "material_export.h"
#include "preset_graph.h"
#include "preset_material.h"

namespace cyclesrender
{

// Blender's names for two ways an image file is read; which one colours take is the
// document's business (DocumentColors::ImageColorSpace).
static const maxon::Char* const COLORSPACE_LINEAR_COLOR = "Linear Rec.709";
static const maxon::Char* const COLORSPACE_DATA = "Non-Color";

// File types that store scene-linear values rather than display-encoded ones.
static maxon::Bool IsLinearFile(const cinema::Filename& file)
{
	return file.CheckSuffix("exr"_s) || file.CheckSuffix("hdr"_s);
}

// File types whose alpha channel Cinema 4D's "Image Alpha" option reads.
static maxon::Bool CanHoldAlpha(const cinema::Filename& name)
{
	// The name of an Asset Browser image is a URL ("asset:///file_...~.png?name=...&db=..."), whose suffix is not its end.
	cinema::Filename file = name;
	maxon::Int urlMark = 0;
	if (name.GetString().Find("://"_s, &urlMark))
		file = cinema::Filename("asset."_s + maxon::Url(name.GetString()).GetSuffix());
	return file.CheckSuffix("png"_s) || file.CheckSuffix("tif"_s) || file.CheckSuffix("tiff"_s) || file.CheckSuffix("tga"_s) ||
		file.CheckSuffix("psd"_s) || file.CheckSuffix("exr"_s) || file.CheckSuffix("webp"_s);
}

// Sign of the turn around the Y axis along which U grows in spherical and cylindrical
// projection; see ProjectTextureTag().
static const maxon::Float64 SPHERICAL_U_DIRECTION = -1.0;
// U at the tag's +X axis.
static const maxon::Float64 SPHERICAL_U_START = 0.5;

TextureMapping TextureMapping::Read(const cinema::BaseTag* tag)
{
	TextureMapping mapping;
	if (!tag || !tag->IsInstanceOf(Ttexture))
		return mapping;
	mapping.projection = GetIntParameter(tag, TEXTURETAG_PROJECTION, TEXTURETAG_PROJECTION_UVW);
	mapping.offsetX = GetFloatParameter(tag, TEXTURETAG_OFFSETX, 0.0);
	mapping.offsetY = GetFloatParameter(tag, TEXTURETAG_OFFSETY, 0.0);
	mapping.lengthX = GetFloatParameter(tag, TEXTURETAG_LENGTHX, 1.0);
	mapping.lengthY = GetFloatParameter(tag, TEXTURETAG_LENGTHY, 1.0);
	mapping.tile = GetBoolParameter(tag, TEXTURETAG_TILE, true);
	mapping.side = GetIntParameter(tag, TEXTURETAG_SIDE, TEXTURETAG_SIDE_FRONTANDBACK);
	mapping.seamless = GetBoolParameter(tag, TEXTURETAG_SEAMLESS, false);
	if (mapping.projection != TEXTURETAG_PROJECTION_UVW)
		mapping.ml = static_cast<const cinema::TextureTag*>(tag)->GetMl();
	return mapping;
}

maxon::Bool TextureMapping::IsPlain() const
{
	return projection == TEXTURETAG_PROJECTION_UVW && offsetX == 0.0 && offsetY == 0.0 && lengthX == 1.0 && lengthY == 1.0 && tile;
}

maxon::String TextureMapping::GetKey() const
{
	if (IsPlain())
		return maxon::String();
	// Every number through JsonNumber, with nine digits: a bare "@" prints three digits after the point, and two tags
	// of 45 and of 46 tiles (lengths 0.0222 and 0.0217) then had one key, so the second object got the first one's material.
	maxon::String key = FormatString("@/@/@/@/@/@", projection, JsonNumber(offsetX), JsonNumber(offsetY), JsonNumber(lengthX), JsonNumber(lengthY), tile);
	if (projection != TEXTURETAG_PROJECTION_UVW)
	{
		const cinema::Vector* const rows[4] = { &ml.off, &ml.sqmat.v1, &ml.sqmat.v2, &ml.sqmat.v3 };
		for (const cinema::Vector* const row : rows)
			key += FormatString("/@,@,@", JsonNumber(row->x), JsonNumber(row->y), JsonNumber(row->z));
	}
	return key;
}

static maxon::Float64 MaxComponent(const cinema::Vector& v)
{
	return maxon::Max(v.x, maxon::Max(v.y, v.z));
}

//----------------------------------------------------------------------------------------
// Builds the node graph of one classic material around a Principled BSDF.
//----------------------------------------------------------------------------------------
class ClassicMaterialGraph
{
public:
	/// The nodes are added to @p graph, which may hold other materials of a stack already.
	ClassicMaterialGraph(MaterialExporter& exporter, NodeGraph& graph, cinema::Material* material, const TextureMapping& mapping)
		: _exporter(exporter), _graph(graph), _material(material), _mapping(mapping), _shaders(exporter, graph, material->GetName()) { }

	/// Builds the surface. Nothing is linked to an output node; the caller does that.
	maxon::Result<void> Build();
	NodeOutput GetSurface() const { return NodeOutput { _bsdf, "BSDF"_s }; }
	/// How much of the surface there is, 0 to 1; invalid without an alpha channel.
	const NodeOutput& GetAlpha() const { return _alpha; }
	/// For the output's Displacement socket; invalid without a displacement channel.
	const NodeOutput& GetDisplacement() const { return _displacement; }
	/// Lets the surface's own Alpha input do the cutting out (for a material with nothing below it).
	maxon::Result<void> ApplyAlphaToSurface();

private:
	// What gives the colour (or with @p wantAlpha the alpha channel) of the shader in a channel's texture slot, as nodes or
	// baked (ShaderTranslator). The result is invalid when the slot is empty or its shader is not translated, which is named.
	maxon::Result<NodeOutput> Texture(cinema::BaseShader* shader, maxon::Bool colorData, const maxon::Char* channel, maxon::Bool wantAlpha = false);

	// Colour of a channel: its colour times brightness, combined with its texture as the
	// channel's mix mode and mix strength say. Sets or links the input @p socket of the BSDF.
	maxon::Result<void> ColorChannel(const maxon::Char* socket, const maxon::Char* channel, maxon::Int32 colorId, maxon::Int32 brightnessId,
		maxon::Int32 shaderId, maxon::Int32 mixModeId, maxon::Int32 mixStrengthId, const cinema::Vector& tintTowards, maxon::Float64 tintAmount);

	// A normal for the BSDF made from a height map, the way Cinema 4D's bump channel does it.
	maxon::Result<NodeOutput> Bump(const maxon::String& image, maxon::Float64 strength);

	// The Diffusion channel: its brightness, or its texture mixed with it as the
	// channel's mix mode says, darkens the colour channel. Read here, applied by ColorChannel() to the base colour.
	maxon::Result<void> Diffusion();
	// Names the channels that are not translated (Environment, Fog, Glow, the old Specular Color), each once.
	void NameOtherChannels();
	// How much of a reflectance layer there is: its strength (the layer's own opacity), its reflection strength and the
	// textures of both, as one number and, with a texture, one output to multiply by.
	struct LayerWeight
	{
		maxon::Float64 value = 1.0;
		NodeOutput texture;   ///< times value; invalid without a texture
	};
	maxon::Result<LayerWeight> ReadLayerWeight(maxon::Int32 base, maxon::Bool specularOnly);
	// Sets @p socket of the BSDF to @p factor times the weight, linking its texture through a Math node.
	maxon::Result<void> SetWeighted(const maxon::Char* socket, maxon::Float64 factor, const LayerWeight& weight);
	// Names what of the reflectance layer at @p base (the layer's data id, which its parameters' ids are added to) is not
	// translated: its bump, its Fresnel textures, its colour where that is not used (@p colorUsed false), its mask's colour
	// and mixing, its anisotropy and the woven cloth type.
	void NameLayerDrops(maxon::Int32 base, maxon::Bool colorUsed);
	// The Reflectance channel: one specular lobe and a clear coat from its first two layers (the comment at the definition).
	maxon::Result<void> Reflectance();
	// Names what the one Principled BSDF cannot give a transparent material: its transparency's own blurriness and index
	// beside those of the reflectance, and its absorption. After Reflectance().
	void NameTransparencyDrops(maxon::Float64 transmission);
	// Names settings of the texture tag that are not translated.
	void NameTagDrops();
	// The Alpha channel: sets _alpha, which the caller applies (ApplyAlphaToSurface, or a Mix Shader over the layer below).
	maxon::Result<void> Alpha();
	// The Normal channel, or failing that the Bump channel (Bump), into the BSDF's Normal.
	maxon::Result<void> BumpAndNormal();
	// The Displacement channel: sets _displacement.
	maxon::Result<void> Displacement();
	// The texture tag's placement, handed to the shader translator before any channel is read.
	maxon::Result<void> Coordinates();

	// True when the channel with the switch @p channelSwitch (MATERIAL_USE_...) is on.
	maxon::Bool Uses(maxon::Int32 channelSwitch) const { return GetBoolParameter(_material, channelSwitch, false); }
	// Says in the console that @p what of this material is not translated.
	void NotTranslated(const maxon::Char* what) { NotTranslated(maxon::String(what)); }
	void NotTranslated(const maxon::String& what)
	{
		_exporter.GetWriter().Warn(FormatString("Material \"@\": @ is not translated yet.", _material->GetName(), what));
	}

	MaterialExporter& _exporter;
	NodeGraph& _graph;
	cinema::Material* _material;
	TextureMapping _mapping;
	ShaderTranslator _shaders;
	maxon::Int _bsdf = NOTOK;
	maxon::Float64 _roughness = 0.5;   ///< what Reflectance() gave the BSDF's Roughness (a texture multiplies it)
	maxon::Float64 _layerIor = 0.0;    ///< the IOR of a dielectric layer that Reflectance() gave the BSDF, or 0
	NodeOutput _alpha;
	NodeOutput _displacement;
	cinema::Vector _baseColor;         ///< what the colour channel gave the BSDF's Base Color: this constant,
	NodeOutput _baseColorOut;          ///< or, when valid, this output
	maxon::Float64 _diffusion = 1.0;   ///< Diffusion(): the base colour's factor
	NodeOutput _diffusionTexture;      ///< or what gives it
};

maxon::Result<NodeOutput> ClassicMaterialGraph::Texture(cinema::BaseShader* shader, maxon::Bool colorData, const maxon::Char* channel, maxon::Bool wantAlpha)
{
	if (wantAlpha)
		return _shaders.ImageAlpha(shader);
	return _shaders.Translate(shader, colorData, channel);
}

maxon::Result<void> ClassicMaterialGraph::ColorChannel(const maxon::Char* socket, const maxon::Char* channel, maxon::Int32 colorId, maxon::Int32 brightnessId,
	maxon::Int32 shaderId, maxon::Int32 mixModeId, maxon::Int32 mixStrengthId, const cinema::Vector& tintTowards, maxon::Float64 tintAmount)
{
	iferr_scope;

	// The brightness counts before the document's colour conversion (measured, DocumentColors::Input).
	const cinema::Vector color = _exporter.GetColors().Input(GetVectorParameter(_material, colorId, cinema::Vector(1.0)) * GetFloatParameter(_material, brightnessId, 1.0));
	const cinema::Vector tinted = color * (1.0 - tintAmount) + tintTowards * tintAmount;

	const NodeOutput texture = Texture(GetShaderParameter(_material, shaderId, _exporter.GetDocument()), true, channel) iferr_return;
	// The Diffusion channel darkens the colour channel (Diffusion()).
	const maxon::Bool diffused = colorId == MATERIAL_COLOR_COLOR && (_diffusion != 1.0 || _diffusionTexture.IsValid());
	auto finish = [this, socket, diffused, colorId, &tintTowards, tintAmount](const NodeOutput& textured) -> maxon::Result<void>
	{
		iferr_scope;
		// The tint counts for what the texture made of the colour, as it does for a plain colour: a picture under a
		// transparency of 90 % gives a tenth, not all of what passes through.
		NodeOutput out = textured;
		if (tintAmount > 0.0)
		{
			const maxon::Int tint = _graph.Add("ShaderNodeMix") iferr_return;
			_graph.SetProperty(tint, "data_type", "RGBA"_s);
			_graph.SetProperty(tint, "blend_type", "MIX"_s);
			_graph.SetInput(tint, "Factor_Float", tintAmount);
			_graph.Link(textured, tint, "A_Color") iferr_return;
			_graph.SetInput(tint, "B_Color", tintTowards);
			out = NodeOutput { tint, "Result_Color"_s };
		}
		if (!diffused)
		{
			_graph.Link(out, _bsdf, socket) iferr_return;
			if (colorId == MATERIAL_COLOR_COLOR)
				_baseColorOut = out;
			return maxon::OK;
		}
		const maxon::Int darken = _graph.Add("ShaderNodeMix") iferr_return;
		_graph.SetProperty(darken, "data_type", "RGBA"_s);
		_graph.SetProperty(darken, "blend_type", "MULTIPLY"_s);
		_graph.SetInput(darken, "Factor_Float", 1.0);
		_graph.Link(out, darken, "A_Color") iferr_return;
		_graph.SetInput(darken, "B_Color", cinema::Vector(_diffusion));
		if (_diffusionTexture.IsValid())
		{
			_graph.Link(_diffusionTexture, darken, "B_Color") iferr_return;
		}
		_graph.Link(NodeOutput { darken, "Result_Color"_s }, _bsdf, socket) iferr_return;
		_baseColorOut = NodeOutput { darken, "Result_Color"_s };
		return maxon::OK;
	};
	if (!texture.IsValid())
	{
		if (diffused && _diffusionTexture.IsValid())
		{
			// A plain colour times a textured diffusion.
			const maxon::Int darken = _graph.Add("ShaderNodeMix") iferr_return;
			_graph.SetProperty(darken, "data_type", "RGBA"_s);
			_graph.SetProperty(darken, "blend_type", "MULTIPLY"_s);
			_graph.SetInput(darken, "Factor_Float", 1.0);
			_graph.SetInput(darken, "A_Color", tinted);
			_graph.Link(_diffusionTexture, darken, "B_Color") iferr_return;
			_graph.Link(NodeOutput { darken, "Result_Color"_s }, _bsdf, socket) iferr_return;
			_baseColorOut = NodeOutput { darken, "Result_Color"_s };
			return maxon::OK;
		}
		_graph.SetInput(_bsdf, socket, diffused ? tinted * _diffusion : tinted);
		if (colorId == MATERIAL_COLOR_COLOR)
			_baseColor = diffused ? tinted * _diffusion : tinted;
		return maxon::OK;
	}

	const maxon::Int32 mode = GetIntParameter(_material, mixModeId, MATERIAL_TEXTUREMIXING_NORMAL);
	const maxon::Float64 strength = GetFloatParameter(_material, mixStrengthId, 1.0);
	if (mode == MATERIAL_TEXTUREMIXING_NORMAL && strength >= 0.999)
	{
		// The texture replaces the colour completely.
		return finish(texture);
	}

	const maxon::Int mix = _graph.Add("ShaderNodeMix") iferr_return;
	_graph.SetProperty(mix, "data_type", "RGBA"_s);
	switch (mode)
	{
		case MATERIAL_TEXTUREMIXING_ADD: _graph.SetProperty(mix, "blend_type", "ADD"_s); break;
		case MATERIAL_TEXTUREMIXING_SUBTRACT: _graph.SetProperty(mix, "blend_type", "SUBTRACT"_s); break;
		case MATERIAL_TEXTUREMIXING_MULTIPLY: _graph.SetProperty(mix, "blend_type", "MULTIPLY"_s); break;
		default: _graph.SetProperty(mix, "blend_type", "MIX"_s); break;
	}
	_graph.SetInput(mix, "Factor_Float", strength);
	_graph.SetInput(mix, "A_Color", color);
	_graph.Link(texture, mix, "B_Color") iferr_return;
	return finish(NodeOutput { mix, "Result_Color"_s });
}

maxon::Result<void> ClassicMaterialGraph::Diffusion()
{
	iferr_scope;
	if (!Uses(MATERIAL_USE_DIFFUSION))
		return maxon::OK;
	// Measured next to the Standard renderer: the colour channel times the brightness; with a texture, times the texture
	// mixed with the brightness as the channel's mix mode and strength say (Normal at 100 %: the texture alone).
	const maxon::Float64 brightness = GetFloatParameter(_material, MATERIAL_DIFFUSION_BRIGHTNESS, 1.0);
	_diffusion = brightness;
	const NodeOutput texture = Texture(GetShaderParameter(_material, MATERIAL_DIFFUSION_SHADER, _exporter.GetDocument()), false, "diffusion") iferr_return;
	if (texture.IsValid())
	{
		const maxon::Int32 mode = GetIntParameter(_material, MATERIAL_DIFFUSION_TEXTUREMIXING, MATERIAL_TEXTUREMIXING_NORMAL);
		const maxon::Float64 strength = GetFloatParameter(_material, MATERIAL_DIFFUSION_TEXTURESTRENGTH, 1.0);
		if (mode == MATERIAL_TEXTUREMIXING_NORMAL && strength >= 0.999)
		{
			_diffusionTexture = texture;
		}
		else
		{
			const maxon::Int mix = _graph.Add("ShaderNodeMix") iferr_return;
			_graph.SetProperty(mix, "data_type", "RGBA"_s);
			switch (mode)
			{
				case MATERIAL_TEXTUREMIXING_ADD: _graph.SetProperty(mix, "blend_type", "ADD"_s); break;
				case MATERIAL_TEXTUREMIXING_SUBTRACT: _graph.SetProperty(mix, "blend_type", "SUBTRACT"_s); break;
				case MATERIAL_TEXTUREMIXING_MULTIPLY: _graph.SetProperty(mix, "blend_type", "MULTIPLY"_s); break;
				default: _graph.SetProperty(mix, "blend_type", "MIX"_s); break;
			}
			_graph.SetInput(mix, "Factor_Float", strength);
			_graph.SetInput(mix, "A_Color", cinema::Vector(brightness));
			_graph.Link(texture, mix, "B_Color") iferr_return;
			_diffusionTexture = NodeOutput { mix, "Result_Color"_s };
		}
	}
	// It can also darken the luminance, the specular and the reflection: not translated.
	maxon::String also;
	if (GetBoolParameter(_material, MATERIAL_DIFFUSION_AFFECT_LUMINANCE, false) && Uses(MATERIAL_USE_LUMINANCE))
		also = "luminance"_s;
	if ((GetBoolParameter(_material, MATERIAL_DIFFUSION_AFFECT_SPECULAR, true) || GetBoolParameter(_material, MATERIAL_DIFFUSION_AFFECT_REFLECTION, false)) &&
		Uses(MATERIAL_USE_REFLECTION))
		also += (also.IsEmpty() ? ""_s : " and "_s) + "reflectance"_s;
	if (also.IsPopulated() && (brightness != 1.0 || texture.IsValid()))
	{
		_exporter.GetWriter().Warn(FormatString("Material \"@\": the Diffusion channel darkens the colour channel only; that it also affects the @ "
			"is not translated.", _material->GetName(), also));
	}
	return maxon::OK;
}

void ClassicMaterialGraph::NameOtherChannels()
{
	struct Channel { maxon::Int32 use; const maxon::Char* name; };
	static const Channel CHANNELS[] = { { MATERIAL_USE_ENVIRONMENT, "Environment" }, { MATERIAL_USE_FOG, "Fog" }, { MATERIAL_USE_GLOW, "Glow" },
		{ MATERIAL_USE_SPECULARCOLOR, "Specular Color" } };
	maxon::String names;
	for (const Channel& channel : CHANNELS)
	{
		if (Uses(channel.use))
			names += (names.IsEmpty() ? ""_s : ", "_s) + maxon::String(channel.name);
	}
	if (names.IsPopulated())
		_exporter.GetWriter().Warn(FormatString("Material \"@\": the channel @ is not translated; the material renders without it.", _material->GetName(), names));
}

maxon::Result<ClassicMaterialGraph::LayerWeight> ClassicMaterialGraph::ReadLayerWeight(maxon::Int32 base, maxon::Bool specularOnly)
{
	iferr_scope;
	// The layer's strength (the amount of its "Layer Mask", the percentage beside the layer in the list), the mask's texture, and
	// the texture of its reflection strength (of its specular strength for a layer that only has highlights): each multiplies how
	// much of the layer there is. Measured next to the Standard renderer.
	LayerWeight weight;
	weight.value = maxon::Clamp01(GetFloatParameter(_material, base + REFLECTION_LAYER_TRANS_BRIGHTNESS, 1.0));
	const maxon::Int32 slots[2] = { base + REFLECTION_LAYER_TRANS_TEXTURE, base + (specularOnly ? REFLECTION_LAYER_MAIN_SHADER_SPECULAR : REFLECTION_LAYER_MAIN_SHADER_REFLECTION) };
	const maxon::Char* const names[2] = { "reflectance layer mask", specularOnly ? "reflectance specular strength" : "reflectance reflection strength" };
	for (maxon::Int i = 0; i < 2; ++i)
	{
		const NodeOutput texture = Texture(GetShaderParameter(_material, slots[i], _exporter.GetDocument()), false, names[i]) iferr_return;
		if (!texture.IsValid())
			continue;
		if (!weight.texture.IsValid())
		{
			weight.texture = texture;
			continue;
		}
		const maxon::Int both = _graph.Add("ShaderNodeMath") iferr_return;
		_graph.SetProperty(both, "operation", "MULTIPLY"_s);
		_graph.Link(weight.texture, both, "Value") iferr_return;
		_graph.Link(texture, both, "Value_001") iferr_return;
		weight.texture = NodeOutput { both, "Value"_s };
	}
	// The other strength's texture counts for a part of the layer that is not translated.
	if (GetShaderParameter(_material, base + (specularOnly ? REFLECTION_LAYER_MAIN_SHADER_REFLECTION : REFLECTION_LAYER_MAIN_SHADER_SPECULAR), _exporter.GetDocument()))
	{
		NotTranslated(specularOnly ? "the reflection-strength texture of a reflectance layer that only has highlights"
			: "the specular-strength texture of a reflectance layer (its extra highlight)");
	}
	return weight;
}

maxon::Result<void> ClassicMaterialGraph::SetWeighted(const maxon::Char* socket, maxon::Float64 factor, const LayerWeight& weight)
{
	iferr_scope;
	_graph.SetInput(_bsdf, socket, maxon::Clamp01(factor * weight.value));
	if (!weight.texture.IsValid())
		return maxon::OK;
	const maxon::Int scale = _graph.Add("ShaderNodeMath") iferr_return;
	_graph.SetProperty(scale, "operation", "MULTIPLY"_s);
	_graph.Link(weight.texture, scale, "Value") iferr_return;
	_graph.SetInput(scale, "Value_001", factor * weight.value);
	_graph.Link(NodeOutput { scale, "Value"_s }, _bsdf, socket) iferr_return;
	return maxon::OK;
}

void ClassicMaterialGraph::NameLayerDrops(maxon::Int32 base, maxon::Bool colorUsed)
{
	cinema::BaseDocument* const doc = _exporter.GetDocument();
	if (GetShaderParameter(_material, base + REFLECTION_LAYER_MAIN_SHADER_BUMP_CUSTOM, doc) &&
		GetIntParameter(_material, base + REFLECTION_LAYER_MAIN_VALUE_BUMP_MODE, 0) != 0)
		NotTranslated("a reflectance layer's own bump or normal map (the material's Bump and Normal channels are)");
	if (GetShaderParameter(_material, base + REFLECTION_LAYER_FRESNEL_SHADER_IOR, doc) || GetShaderParameter(_material, base + REFLECTION_LAYER_FRESNEL_SHADER_ETA, doc) ||
		GetShaderParameter(_material, base + REFLECTION_LAYER_FRESNEL_SHADER_STRENGTH, doc))
		NotTranslated("a texture on a reflectance layer's Fresnel (its IOR or strength)");
	if (!colorUsed && GetShaderParameter(_material, base + REFLECTION_LAYER_COLOR_TEXTURE, doc))
		NotTranslated("the colour texture of a reflectance layer with a dielectric Fresnel or with highlights only, or of one below full strength");
	if (!colorUsed && !(GetVectorParameter(_material, base + REFLECTION_LAYER_COLOR_COLOR, cinema::Vector(1.0)) *
		GetFloatParameter(_material, base + REFLECTION_LAYER_COLOR_BRIGHTNESS, 1.0) == cinema::Vector(1.0)))
		NotTranslated("the colour of a reflectance layer with a dielectric Fresnel or with highlights only, or of one below full strength");
	const maxon::Bool maskTexture = GetShaderParameter(_material, base + REFLECTION_LAYER_TRANS_TEXTURE, doc) != nullptr;
	if (!(GetVectorParameter(_material, base + REFLECTION_LAYER_TRANS_COLOR, cinema::Vector(1.0)) == cinema::Vector(1.0)))
		NotTranslated("the colour of a reflectance layer's mask (its amount and texture are)");
	if (maskTexture && (GetIntParameter(_material, base + REFLECTION_LAYER_TRANS_MIX_MODE, MATERIAL_TEXTUREMIXING_NORMAL) != MATERIAL_TEXTUREMIXING_NORMAL ||
		GetFloatParameter(_material, base + REFLECTION_LAYER_TRANS_MIX_STRENGTH, 1.0) < 0.999))
		NotTranslated("the mix mode and mix strength of a reflectance layer's mask texture (the texture counts in full)");
	const maxon::Int32 distribution = GetIntParameter(_material, base + REFLECTION_LAYER_MAIN_DISTRIBUTION, REFLECTION_DISTRIBUTION_GGX);
	if (distribution == REFLECTION_DISTRIBUTION_ANISOTROPIC)
		NotTranslated("the anisotropy of a reflectance layer (it reflects alike in every direction)");
	else if (distribution == REFLECTION_DISTRIBUTION_IRAWAN)
		NotTranslated("the woven cloth of a reflectance layer of the type Irawan (it renders as an ordinary reflection)");
}

// The reflectance channel is a stack of any number of layers; the Principled BSDF has one
// specular lobe and one clear coat. This is an approximation for the usual one or two layers,
// and is not meant to be complete. Diffuse layers (Lambertian, Oren-Nayar) are skipped, and named. Each layer's strength,
// mask texture and reflection-strength texture scale it (ReadLayerWeight). Of the others, the first two count:
//
// One layer decides the specular lobe:
//   legacy specular (the "Default Specular" of a new material): highlights only.
//     roughness = width, specular level = 0.5 at the default strength of 20 %.
//   reflection without Fresnel: reflects equally at every angle, like a metal.
//     metallic = reflection strength, and at full strength the layer colour becomes the base colour.
//   dielectric Fresnel: specular level = 0.5 * reflection strength, IOR from the layer.
//   conductor Fresnel: metallic = reflection strength, layer colour becomes the base colour.
//
// With two layers, one of which has a dielectric Fresnel, that one becomes the clear coat
// (weight = reflection strength, with its roughness and IOR) and the other the lobe. If both
// or neither are dielectric, the first is the lobe and the second is left out with a warning,
// as are all layers after the second.
maxon::Result<void> ClassicMaterialGraph::Reflectance()
{
	iferr_scope;

	_graph.SetInput(_bsdf, "Roughness", 0.5);
	_graph.SetInput(_bsdf, "Specular IOR Level", 0.0);
	if (!Uses(MATERIAL_USE_REFLECTION))
		return maxon::OK;

	if (maxon::Abs(GetFloatParameter(_material, REFLECTION_LAYER_GLOBAL_REFLECTION, 1.0) - 1.0) > 1e-4 ||
		maxon::Abs(GetFloatParameter(_material, REFLECTION_LAYER_GLOBAL_SPECULAR, 1.0) - 1.0) > 1e-4)
		NotTranslated("the global reflection and specular brightness of the Reflectance channel (its layers keep their full strength)");

	// The data ids of the layers that reflect.
	maxon::BaseArray<maxon::Int32> layers;
	const maxon::Int32 layerCount = _material->GetReflectionLayerCount();
	for (maxon::Int32 i = 0; i < layerCount; ++i)
	{
		cinema::ReflectionLayer* const layer = _material->GetReflectionLayerIndex(i);
		if (!layer)
			continue;
		const maxon::Int32 distribution = GetIntParameter(_material, layer->GetDataID() + REFLECTION_LAYER_MAIN_DISTRIBUTION, REFLECTION_DISTRIBUTION_GGX);
		if (distribution == REFLECTION_DISTRIBUTION_LAMBERTIAN || distribution == REFLECTION_DISTRIBUTION_ORENNAYAR)
		{
			// (Such a layer is a diffuse surface of its own, which the one Principled BSDF has no place for.)
			NotTranslated("a Lambertian or Oren-Nayar reflectance layer (a diffuse layer; the Color channel is the diffuse surface)");
			continue;
		}
		layers.Append(layer->GetDataID()) iferr_return;
	}
	if (layers.IsEmpty())
		return maxon::OK;

	auto isSpecularOnly = [this](maxon::Int32 base)
	{
		const maxon::Int32 distribution = GetIntParameter(_material, base + REFLECTION_LAYER_MAIN_DISTRIBUTION, REFLECTION_DISTRIBUTION_GGX);
		return distribution == REFLECTION_DISTRIBUTION_SPECULAR_BLINN || distribution == REFLECTION_DISTRIBUTION_SPECULAR_PHONG;
	};
	auto isDielectric = [this, &isSpecularOnly](maxon::Int32 base)
	{
		return !isSpecularOnly(base) && GetIntParameter(_material, base + REFLECTION_LAYER_FRESNEL_MODE, REFLECTION_FRESNEL_NONE) == REFLECTION_FRESNEL_DIELECTRIC;
	};

	maxon::Int32 lobe = layers[0];
	maxon::Int32 coat = NOTOK;
	if (layers.GetCount() >= 2)
	{
		if (isDielectric(layers[1]) && !isDielectric(layers[0]))
		{
			coat = layers[1];
		}
		else if (isDielectric(layers[0]) && !isDielectric(layers[1]))
		{
			lobe = layers[1];
			coat = layers[0];
		}
		else
		{
			NotTranslated("the second reflectance layer (two layers of the same kind)");
		}
	}
	if (layers.GetCount() > 2)
		NotTranslated("more than two reflectance layers");

	// --- the specular lobe ---
	{
		const maxon::Int32 base = lobe;
		const maxon::Float64 roughness = maxon::Clamp01(GetFloatParameter(_material, base + REFLECTION_LAYER_MAIN_VALUE_ROUGHNESS, 0.5));
		const maxon::Float64 reflection = maxon::Clamp01(GetFloatParameter(_material, base + REFLECTION_LAYER_MAIN_VALUE_REFLECTION, 1.0));
		const maxon::Float64 specular = GetFloatParameter(_material, base + REFLECTION_LAYER_MAIN_VALUE_SPECULAR, 0.2);
		const cinema::Vector layerColor = _exporter.GetColors().Input(GetVectorParameter(_material, base + REFLECTION_LAYER_COLOR_COLOR, cinema::Vector(1.0)) *
			GetFloatParameter(_material, base + REFLECTION_LAYER_COLOR_BRIGHTNESS, 1.0));

		_graph.SetInput(_bsdf, "Roughness", roughness);
		_roughness = roughness;
		const NodeOutput roughnessTexture = Texture(GetShaderParameter(_material, base + REFLECTION_LAYER_MAIN_SHADER_ROUGHNESS, _exporter.GetDocument()),
			false, "reflectance roughness") iferr_return;
		if (roughnessTexture.IsValid())
		{
			const maxon::Int scale = _graph.Add("ShaderNodeMath") iferr_return;
			_graph.SetProperty(scale, "operation", "MULTIPLY"_s);
			_graph.Link(roughnessTexture, scale, "Value") iferr_return;
			_graph.SetInput(scale, "Value_001", roughness);
			_graph.Link(NodeOutput { scale, "Value"_s }, _bsdf, "Roughness") iferr_return;
		}

		// The layer's strength, its mask and the texture of its reflection strength scale it.
		const LayerWeight weight = ReadLayerWeight(base, isSpecularOnly(base)) iferr_return;
		maxon::Bool colorUsed = false;
		if (isSpecularOnly(base))
		{
			// 0.2 is the specular strength of a new material's "Default Specular", which gives the Principled BSDF's default
			// level of 0.5 (the table above).
			SetWeighted("Specular IOR Level", maxon::Clamp01(0.5 * specular / 0.2), weight) iferr_return;
		}
		else if (isDielectric(base))
		{
			SetWeighted("Specular IOR Level", 0.5 * reflection, weight) iferr_return;
			_layerIor = maxon::Max(1.0, GetFloatParameter(_material, base + REFLECTION_LAYER_FRESNEL_VALUE_IOR, 1.5));
			_graph.SetInput(_bsdf, "IOR", _layerIor);
		}
		else
		{
			const maxon::Int32 fresnel = GetIntParameter(_material, base + REFLECTION_LAYER_FRESNEL_MODE, REFLECTION_FRESNEL_NONE);
			_graph.SetInput(_bsdf, "Specular IOR Level", 0.5);
			SetWeighted("Metallic", reflection, weight) iferr_return;
			if (reflection * weight.value >= 0.99 || fresnel == REFLECTION_FRESNEL_CONDUCTOR)
			{
				// The layer's colour is the metal's: with its texture, mixed as the layer's colour mix mode says. (A layer of less than
				// full strength keeps the colour channel's colour: the Principled BSDF has one colour for both.)
				colorUsed = true;
				NodeOutput metal;
				const NodeOutput colorTexture = Texture(GetShaderParameter(_material, base + REFLECTION_LAYER_COLOR_TEXTURE, _exporter.GetDocument()),
					true, "reflectance layer colour") iferr_return;
				if (colorTexture.IsValid())
				{
					const maxon::Int32 mode = GetIntParameter(_material, base + REFLECTION_LAYER_COLOR_MIX_MODE, MATERIAL_TEXTUREMIXING_NORMAL);
					const maxon::Int mix = _graph.Add("ShaderNodeMix") iferr_return;
					_graph.SetProperty(mix, "data_type", "RGBA"_s);
					_graph.SetProperty(mix, "blend_type", mode == MATERIAL_TEXTUREMIXING_ADD ? "ADD"_s : mode == MATERIAL_TEXTUREMIXING_SUBTRACT ? "SUBTRACT"_s
						: mode == MATERIAL_TEXTUREMIXING_MULTIPLY ? "MULTIPLY"_s : "MIX"_s);
					_graph.SetInput(mix, "Factor_Float", GetFloatParameter(_material, base + REFLECTION_LAYER_COLOR_MIX_STRENGTH, 1.0));
					_graph.SetInput(mix, "A_Color", layerColor);
					_graph.Link(colorTexture, mix, "B_Color") iferr_return;
					metal = NodeOutput { mix, "Result_Color"_s };
				}
				if (weight.texture.IsValid())
				{
					// Where the mask or the reflection texture takes the layer away, the colour channel's colour shows.
					const maxon::Int shown = _graph.Add("ShaderNodeMix") iferr_return;
					_graph.SetProperty(shown, "data_type", "RGBA"_s);
					_graph.SetProperty(shown, "blend_type", "MIX"_s);
					_graph.Link(weight.texture, shown, "Factor_Float") iferr_return;
					_graph.SetInput(shown, "A_Color", _baseColor);
					if (_baseColorOut.IsValid())
					{
						_graph.Link(_baseColorOut, shown, "A_Color") iferr_return;
					}
					_graph.SetInput(shown, "B_Color", layerColor);
					if (metal.IsValid())
					{
						_graph.Link(metal, shown, "B_Color") iferr_return;
					}
					metal = NodeOutput { shown, "Result_Color"_s };
				}
				_graph.SetInput(_bsdf, "Base Color", layerColor);
				if (metal.IsValid())
				{
					_graph.Link(metal, _bsdf, "Base Color") iferr_return;
				}
			}
		}
		NameLayerDrops(base, colorUsed);
	}

	// --- the clear coat ---
	if (coat != NOTOK)
	{
		const LayerWeight weight = ReadLayerWeight(coat, false) iferr_return;
		SetWeighted("Coat Weight", maxon::Clamp01(GetFloatParameter(_material, coat + REFLECTION_LAYER_MAIN_VALUE_REFLECTION, 1.0)), weight) iferr_return;
		NameLayerDrops(coat, false);
		_graph.SetInput(_bsdf, "Coat Roughness", maxon::Clamp01(GetFloatParameter(_material, coat + REFLECTION_LAYER_MAIN_VALUE_ROUGHNESS, 0.0)));
		_graph.SetInput(_bsdf, "Coat IOR", maxon::Max(1.0, GetFloatParameter(_material, coat + REFLECTION_LAYER_FRESNEL_VALUE_IOR, 1.5)));
	}
	return maxon::OK;
}

void ClassicMaterialGraph::NameTransparencyDrops(maxon::Float64 transmission)
{
	if (transmission <= 0.0)
		return;
	// The Principled BSDF has one roughness and one IOR, for what it reflects and for what passes through.
	const maxon::Float64 refraction = maxon::Max(1.0, GetFloatParameter(_material, MATERIAL_TRANSPARENCY_REFRACTION, 1.0));
	const maxon::Float64 blur = GetFloatParameter(_material, MATERIAL_TRANSPARENCY_DISPERSION_EX, 0.0);
	if ((refraction != 1.0 || blur > 0.0) && maxon::Abs(_roughness - blur) > 0.005)
	{
		_exporter.Warn(FormatString("Material \"@\": the transparency's own blurriness (@ %) is not translated; what is seen through it is blurred by the material's one "
			"roughness (@ %), that of its reflection.", _material->GetName(), maxon::Int(blur * 100.0 + 0.5), maxon::Int(_roughness * 100.0 + 0.5)));
	}
	if (_layerIor > 0.0 && maxon::Abs(_layerIor - refraction) > 1e-4)
	{
		_exporter.Warn(FormatString("Material \"@\": the transparency's refraction (@) is not used; it refracts with the index of its dielectric reflectance layer (@), "
			"as the material has one index for both.", _material->GetName(), JsonNumber(refraction), JsonNumber(_layerIor)));
	}
	if (!(GetVectorParameter(_material, MATERIAL_TRANSPARENCY_ABSORPTIONCOLOR, cinema::Vector(1.0)) == cinema::Vector(1.0)))
		NotTranslated("the absorption colour and distance of the transparency (what passes through is not tinted by the thickness)");
}

maxon::Result<void> ClassicMaterialGraph::Alpha()
{
	iferr_scope;

	if (!Uses(MATERIAL_USE_ALPHA))
		return maxon::OK;

	cinema::BaseShader* const shader = GetShaderParameter(_material, MATERIAL_ALPHA_SHADER, _exporter.GetDocument());
	if (!shader)
		return maxon::OK;

	// "Image Alpha" reads the file's alpha channel when it has one, otherwise its brightness.
	const maxon::Bool fromAlphaChannel = GetBoolParameter(_material, MATERIAL_ALPHA_IMAGEALPHA, true) && shader->GetType() == Xbitmap &&
		CanHoldAlpha(GetFilenameParameter(shader, BITMAPSHADER_FILENAME)) && _exporter.ImageHasAlpha(shader);
	NodeOutput alpha = Texture(shader, false, "alpha", fromAlphaChannel) iferr_return;
	if (!alpha.IsValid())
		return maxon::OK;
	if (!fromAlphaChannel && !GetBoolParameter(_material, MATERIAL_ALPHA_SOFT, true))
		NotTranslated("an alpha channel with \"Soft\" off, which cuts out a colour (the texture's brightness is the alpha)");

	if (GetBoolParameter(_material, MATERIAL_ALPHA_INVERT, false))
	{
		const maxon::Int invert = _graph.Add("ShaderNodeMath") iferr_return;
		_graph.SetProperty(invert, "operation", "SUBTRACT"_s);
		_graph.SetInput(invert, "Value", 1.0);
		_graph.Link(alpha, invert, "Value_001") iferr_return;
		alpha = NodeOutput { invert, "Value"_s };
	}
	_alpha = alpha;
	return maxon::OK;
}

maxon::Result<void> ClassicMaterialGraph::ApplyAlphaToSurface()
{
	iferr_scope;
	if (_alpha.IsValid())
	{
		_graph.Link(_alpha, _bsdf, "Alpha") iferr_return;
	}
	return maxon::OK;
}

// Cinema 4D's bump works in the texture, not in space: it tilts the normal by the difference in
// height between neighbouring texels, times the strength. The same material therefore looks the
// same on a small and on a large object, and a finer texture of the same pattern gives a
// shallower relief. Blender's Bump node works in space, so the same rule is built from nodes:
// the height is read at the shading point and one texel further along U and along V, and the two
// differences become the slopes of a tangent-space normal.
//
// BUMP_SLOPE_PER_TEXEL is measured against the Standard renderer (docs/reference/c4d-sdk.md,
// "Bump"): at 100 % strength a height step of 1 (black to white) between two texels tilts the
// normal by a slope of 7.4.
static const maxon::Float64 BUMP_SLOPE_PER_TEXEL = 7.4;

maxon::Result<NodeOutput> ClassicMaterialGraph::Bump(const maxon::String& image, maxon::Float64 strength)
{
	iferr_scope;

	NodeOutput uv = _shaders.GetCoordinates();
	if (!uv.IsValid())
	{
		const maxon::Int coordinates = _graph.Add("ShaderNodeTexCoord") iferr_return;
		uv = NodeOutput { coordinates, "UV"_s };
	}
	// With the tag's "Tile" off all three look-ups are 0 outside the one copy, so the surface is smooth there.
	const maxon::Bool clip = _shaders.IsClipped();
	const maxon::Int here = _graph.Add("ShaderNodeTexImage") iferr_return;
	_graph.SetProperty(here, "image", image);
	if (clip)
		_graph.SetProperty(here, "extension", "CLIP"_s);
	_graph.Link(uv, here, "Vector") iferr_return;

	// The bridge replaces {"image", "is"} by the size of one texel in UV units.
	const maxon::String steps[2] = {
		FormatString("[{\"image\":\"@\",\"is\":\"texel_width\"},0,0]", image),
		FormatString("[0,{\"image\":\"@\",\"is\":\"texel_height\"},0]", image) };
	maxon::Int ahead[2] = { NOTOK, NOTOK };
	for (maxon::Int axis = 0; axis < 2; ++axis)
	{
		const maxon::Int shift = _graph.Add("ShaderNodeMapping") iferr_return;
		_graph.SetProperty(shift, "vector_type", "POINT"_s);
		_graph.SetInputJson(shift, "Location", steps[axis]);
		_graph.Link(uv, shift, "Vector") iferr_return;
		ahead[axis] = _graph.Add("ShaderNodeTexImage") iferr_return;
		_graph.SetProperty(ahead[axis], "image", image);
		if (clip)
			_graph.SetProperty(ahead[axis], "extension", "CLIP"_s);
		_graph.Link(NodeOutput { shift, "Vector"_s }, ahead[axis], "Vector") iferr_return;
	}

	// (height ahead in U, height ahead in V) - (height here, height here)
	const maxon::Int heightsAhead = _graph.Add("ShaderNodeCombineXYZ") iferr_return;
	_graph.Link(NodeOutput { ahead[0], "Color"_s }, heightsAhead, "X") iferr_return;
	_graph.Link(NodeOutput { ahead[1], "Color"_s }, heightsAhead, "Y") iferr_return;
	const maxon::Int heightsHere = _graph.Add("ShaderNodeCombineXYZ") iferr_return;
	_graph.Link(NodeOutput { here, "Color"_s }, heightsHere, "X") iferr_return;
	_graph.Link(NodeOutput { here, "Color"_s }, heightsHere, "Y") iferr_return;
	const maxon::Int difference = _graph.Add("ShaderNodeVectorMath") iferr_return;
	_graph.SetProperty(difference, "operation", "SUBTRACT"_s);
	_graph.Link(NodeOutput { heightsAhead, "Vector"_s }, difference, "Vector") iferr_return;
	_graph.Link(NodeOutput { heightsHere, "Vector"_s }, difference, "Vector_001") iferr_return;

	// A surface rising along U leans its normal back along U: normal = (-slopeU, -slopeV, 1),
	// written the way a normal map stores it, colour = normal / 2 + 1/2.
	const maxon::Float64 slope = BUMP_SLOPE_PER_TEXEL * strength;
	const maxon::Int encode = _graph.Add("ShaderNodeVectorMath") iferr_return;
	_graph.SetProperty(encode, "operation", "MULTIPLY_ADD"_s);
	_graph.Link(NodeOutput { difference, "Vector"_s }, encode, "Vector") iferr_return;
	_graph.SetInput(encode, "Vector_001", cinema::Vector(-0.5 * slope, -0.5 * slope, 0.0));
	_graph.SetInput(encode, "Vector_002", cinema::Vector(0.5, 0.5, 1.0));

	const maxon::Int map = _graph.Add("ShaderNodeNormalMap") iferr_return;
	_graph.SetProperty(map, "space", "TANGENT"_s);
	_graph.SetInput(map, "Strength", 1.0);
	_graph.Link(NodeOutput { encode, "Vector"_s }, map, "Color") iferr_return;
	return NodeOutput { map, "Normal"_s };
}

maxon::Result<void> ClassicMaterialGraph::BumpAndNormal()
{
	iferr_scope;

	NodeOutput normal;

	if (Uses(MATERIAL_USE_NORMAL))
	{
		const NodeOutput texture = Texture(GetShaderParameter(_material, MATERIAL_NORMAL_SHADER, _exporter.GetDocument()), false, "normal") iferr_return;
		if (texture.IsValid())
		{
			const maxon::Int map = _graph.Add("ShaderNodeNormalMap") iferr_return;
			_graph.SetProperty(map, "space", "TANGENT"_s);
			_graph.SetInput(map, "Strength", GetFloatParameter(_material, MATERIAL_NORMAL_STRENGTH, 1.0));
			// "Flip X (Red)" and its neighbours turn a channel round: c becomes 1 - c.
			NodeOutput color = texture;
			const maxon::Bool flips[3] = { GetBoolParameter(_material, MATERIAL_NORMAL_REVERSEX, false), GetBoolParameter(_material, MATERIAL_NORMAL_REVERSEY, false),
				GetBoolParameter(_material, MATERIAL_NORMAL_REVERSEZ, false) };
			if (flips[0] || flips[1] || flips[2])
			{
				const maxon::Int turn = _graph.Add("ShaderNodeVectorMath") iferr_return;
				_graph.SetProperty(turn, "operation", "MULTIPLY_ADD"_s);
				_graph.Link(texture, turn, "Vector") iferr_return;
				_graph.SetInput(turn, "Vector_001", cinema::Vector(flips[0] ? -1.0 : 1.0, flips[1] ? -1.0 : 1.0, flips[2] ? -1.0 : 1.0));
				_graph.SetInput(turn, "Vector_002", cinema::Vector(flips[0] ? 1.0 : 0.0, flips[1] ? 1.0 : 0.0, flips[2] ? 1.0 : 0.0));
				color = NodeOutput { turn, "Vector"_s };
			}
			if (GetBoolParameter(_material, MATERIAL_NORMAL_SWAP, false))
				NotTranslated("\"Swap Y & Z\" of the normal channel");
			if (GetIntParameter(_material, MATERIAL_NORMAL_SPACE, MATERIAL_NORMAL_SPACE_TANGENT) != MATERIAL_NORMAL_SPACE_TANGENT)
				NotTranslated("the method Object or World of the normal channel (the map is read as a tangent-space one)");
			_graph.Link(color, map, "Color") iferr_return;
			normal = NodeOutput { map, "Normal"_s };
		}
	}

	if (Uses(MATERIAL_USE_BUMP))
	{
		cinema::BaseShader* const shader = GetShaderParameter(_material, MATERIAL_BUMP_SHADER, _exporter.GetDocument());
		if (shader && normal.IsValid())
		{
			// Asked first, so that no shader is baked for nothing.
			NotTranslated("a bump map together with a normal map (the normal map is used)");
		}
		else if (shader)
		{
			// The bump graph steps from texel to texel, so it needs an image: the bitmap's file as it is, or the shader baked
			// into one (a bitmap with an exposure, a gamma, a black or white point too).
			maxon::String image;
			if (ShaderTranslator::IsPlainBitmap(shader))
			{
				image = _exporter.GetImageId(shader, false) iferr_return;
			}
			if (image.IsEmpty() && ShaderTranslator::CanBake(shader))
			{
				image = _exporter.GetBakedImageId(shader) iferr_return;
			}
			if (image.IsEmpty())
			{
				_exporter.GetWriter().Warn(FormatString("Material \"@\": the @ shader in the bump channel is not translated; the surface stays smooth.",
					_material->GetName(), shader->GetTypeName()));
			}
			else
			{
				if (_shaders.IsBoxMapped())
				{
					NotTranslated("the cubic projection of a bump map (its relief is laid on from above only; the pictures of the other channels are projected from six sides)");
				}
				normal = Bump(image, GetFloatParameter(_material, MATERIAL_BUMP_STRENGTH, 0.2)) iferr_return;
			}
		}
	}

	if (normal.IsValid())
	{
		_graph.Link(normal, _bsdf, "Normal") iferr_return;
	}
	return maxon::OK;
}

maxon::Result<void> ClassicMaterialGraph::Build()
{
	iferr_scope;

	_bsdf = _graph.Add("ShaderNodeBsdfPrincipled") iferr_return;
	NameTagDrops();
	Coordinates() iferr_return;

	// Transparency: the Principled BSDF tints what passes through with its base colour, so the
	// base colour moves towards the transparency colour by the amount of transparency.
	maxon::Float64 transmission = 0.0;
	cinema::Vector transmissionTint(1.0);
	if (Uses(MATERIAL_USE_TRANSPARENCY))
	{
		// A colour parameter like any other (docs/reference/c4d-sdk.md, "Colour management"; not measured).
		const cinema::Vector transparency = _exporter.GetColors().Input(GetVectorParameter(_material, MATERIAL_TRANSPARENCY_COLOR, cinema::Vector(1.0)) *
			GetFloatParameter(_material, MATERIAL_TRANSPARENCY_BRIGHTNESS, 1.0));
		transmission = maxon::Clamp01(MaxComponent(transparency));
		if (transmission > 1e-6)
			transmissionTint = transparency / MaxComponent(transparency);
		_graph.SetInput(_bsdf, "Transmission Weight", transmission);
		_graph.SetInput(_bsdf, "IOR", maxon::Max(1.0, GetFloatParameter(_material, MATERIAL_TRANSPARENCY_REFRACTION, 1.0)));
		if (GetShaderParameter(_material, MATERIAL_TRANSPARENCY_SHADER, _exporter.GetDocument()))
			NotTranslated("a texture in the transparency channel");
	}

	{
		NodeGraph::LabelScope scope(_graph, "Diffusion"_s);
		Diffusion() iferr_return;
	}
	if (Uses(MATERIAL_USE_COLOR))
	{
		if (GetIntParameter(_material, MATERIAL_COLOR_MODEL, MATERIAL_COLOR_MODEL_LAMBERTIAN) != MATERIAL_COLOR_MODEL_LAMBERTIAN)
			NotTranslated("the model Oren-Nayar of the colour channel, with its diffuse level and roughness (it renders as Lambertian)");
		if (maxon::Abs(GetFloatParameter(_material, MATERIAL_COLOR_DIFFUSEFALLOFF, 0.0)) > 1e-4)
			NotTranslated("the diffuse falloff of the colour channel");
		// (Labels name the nodes of a material converted to Cycles nodes, node_graph.h; they are never sent.)
		NodeGraph::LabelScope scope(_graph, "Color"_s);
		ColorChannel("Base Color", "colour", MATERIAL_COLOR_COLOR, MATERIAL_COLOR_BRIGHTNESS, MATERIAL_COLOR_SHADER,
			MATERIAL_COLOR_TEXTUREMIXING, MATERIAL_COLOR_TEXTURESTRENGTH, transmissionTint, transmission) iferr_return;
	}
	else
	{
		// Without a colour channel the surface has no diffuse reflection.
		_graph.SetInput(_bsdf, "Base Color", transmissionTint * transmission);
		_baseColor = transmissionTint * transmission;
	}

	if (Uses(MATERIAL_USE_LUMINANCE))
	{
		NodeGraph::LabelScope scope(_graph, "Luminance"_s);
		ColorChannel("Emission Color", "luminance", MATERIAL_LUMINANCE_COLOR, MATERIAL_LUMINANCE_BRIGHTNESS, MATERIAL_LUMINANCE_SHADER,
			MATERIAL_LUMINANCE_TEXTUREMIXING, MATERIAL_LUMINANCE_TEXTURESTRENGTH, cinema::Vector(0.0), 0.0) iferr_return;
		_graph.SetInput(_bsdf, "Emission Strength", 1.0);
	}

	{
		NodeGraph::LabelScope scope(_graph, "Reflectance"_s);
		Reflectance() iferr_return;
	}
	NameTransparencyDrops(transmission);
	{
		NodeGraph::LabelScope scope(_graph, "Alpha"_s);
		Alpha() iferr_return;
	}
	{
		NodeGraph::LabelScope scope(_graph, "Bump"_s);
		BumpAndNormal() iferr_return;
	}
	{
		NodeGraph::LabelScope scope(_graph, "Displacement"_s);
		Displacement() iferr_return;
	}
	NameOtherChannels();
	return maxon::OK;
}

// Cinema 4D moves the surface along its normal by the texture's brightness times the height
// (and the strength), in document units. "Intensity (Centered)" takes mid grey as no movement.
// Blender's Displacement node does the same; what it moves are the points the mesh has
// (Cycles), plus a bump for the detail in between (both engines).
maxon::Result<void> ClassicMaterialGraph::Displacement()
{
	iferr_scope;

	if (!Uses(MATERIAL_USE_DISPLACEMENT))
		return maxon::OK;
	const maxon::Int32 type = GetIntParameter(_material, MATERIAL_DISPLACEMENT_TYPE, MATERIAL_DISPLACEMENT_TYPE_CENTEREDINTENSITY);
	if (type != MATERIAL_DISPLACEMENT_TYPE_INTENSITY && type != MATERIAL_DISPLACEMENT_TYPE_CENTEREDINTENSITY)
	{
		NotTranslated("a displacement by colour (red/green, RGB)");
		return maxon::OK;
	}
	const NodeOutput height = Texture(GetShaderParameter(_material, MATERIAL_DISPLACEMENT_SHADER, _exporter.GetDocument()), false, "displacement") iferr_return;
	if (!height.IsValid())
		return maxon::OK;
	const maxon::Int node = _graph.Add("ShaderNodeDisplacement") iferr_return;
	_graph.SetProperty(node, "space", "OBJECT"_s);
	_graph.Link(height, node, "Height") iferr_return;
	// Measured: "Intensity (Centered)", the default, moves from -height (black) to +height (white).
	const maxon::Bool centered = type == MATERIAL_DISPLACEMENT_TYPE_CENTEREDINTENSITY;
	_graph.SetInput(node, "Midlevel", centered ? 0.5 : 0.0);
	_graph.SetInput(node, "Scale", Coords::FromDocument(_exporter.GetDocument()).Length(GetFloatParameter(_material, MATERIAL_DISPLACEMENT_HEIGHT, 5.0)) *
		GetFloatParameter(_material, MATERIAL_DISPLACEMENT_STRENGTH, 1.0) * (centered ? 2.0 : 1.0));
	_displacement = NodeOutput { node, "Displacement"_s };
	return maxon::OK;
}

// A point of the object in the texture tag's axes, each component then scaled and shifted:
// out[k] = (tag space point)[k] * scale[k] + shift[k], with the components in Cinema 4D's
// order (X, Y up, Z). Blender's object coordinates are Cinema 4D's local ones with Y and Z
// swapped, in metres.
static maxon::Result<NodeOutput> TextureSpacePoint(NodeGraph& graph, const TextureMapping& mapping, cinema::BaseDocument* doc,
	const maxon::Float64 scale[3], const maxon::Float64 shift[3])
{
	iferr_scope;

	const maxon::Float64 unit = Coords::FromDocument(doc).GetScale();
	const cinema::Matrix inverse = ~mapping.ml;
	// What one metre along Blender's X, Y and Z is in the tag's axes.
	const cinema::Vector alongX = inverse.sqmat * (cinema::Vector(1.0, 0.0, 0.0) / unit);
	const cinema::Vector alongY = inverse.sqmat * (cinema::Vector(0.0, 0.0, 1.0) / unit);
	const cinema::Vector alongZ = inverse.sqmat * (cinema::Vector(0.0, 1.0, 0.0) / unit);

	const maxon::Int coordinates = graph.Add("ShaderNodeTexCoord") iferr_return;
	const maxon::Int combine = graph.Add("ShaderNodeCombineXYZ") iferr_return;
	const maxon::Char* const sockets[3] = { "X", "Y", "Z" };
	for (maxon::Int k = 0; k < 3; ++k)
	{
		const maxon::Int dot = graph.Add("ShaderNodeVectorMath") iferr_return;
		graph.SetProperty(dot, "operation", "DOT_PRODUCT"_s);
		graph.Link(NodeOutput { coordinates, "Object"_s }, dot, "Vector") iferr_return;
		graph.SetInput(dot, "Vector_001", cinema::Vector(alongX[k], alongY[k], alongZ[k]) * scale[k]);
		const maxon::Int add = graph.Add("ShaderNodeMath") iferr_return;
		graph.SetProperty(add, "operation", "ADD"_s);
		graph.Link(NodeOutput { dot, "Value"_s }, add, "Value") iferr_return;
		graph.SetInput(add, "Value_001", inverse.off[k] * scale[k] + shift[k]);
		graph.Link(NodeOutput { add, "Value"_s }, combine, sockets[k]) iferr_return;
	}
	return NodeOutput { combine, "Vector"_s };
}

// The texture tag's projection (before its offset and length). The result is a UV pair in Blender's
// convention (V up), or for the cubic projection a point for Blender's box projection of images.
//
//   UVW          the mesh's UV coordinates (left invalid: the image's own default)
//   flat         the tag's XY plane: -1..1 becomes 0..1
//   cylindrical  around the tag's Y axis; height -1..1 becomes 0..1
//   spherical    around the tag's Y axis; pole to pole
//   cubic        flat from six sides (Blender's box projection of images)
maxon::Result<ProjectedUv> ProjectTextureTag(NodeGraph& graph, const TextureMapping& mapping, cinema::BaseDocument* doc, maxon::Bool redshift)
{
	iferr_scope;

	ProjectedUv projected;
	projected.clip = !mapping.tile;
	const maxon::Float64 lengthX = maxon::Abs(mapping.lengthX) > 1e-9 ? mapping.lengthX : 1.0;
	const maxon::Float64 lengthY = maxon::Abs(mapping.lengthY) > 1e-9 ? mapping.lengthY : 1.0;

	if (mapping.projection == TEXTURETAG_PROJECTION_UVW)
		return projected;
	if (mapping.projection == TEXTURETAG_PROJECTION_FLAT)
	{
		const maxon::Float64 scale[3] = { 0.5, 0.5, 0.0 };
		const maxon::Float64 shift[3] = { 0.5, 0.5, 0.0 };
		projected.uv = TextureSpacePoint(graph, mapping, doc, scale, shift) iferr_return;
		return projected;
	}
	if (mapping.projection == TEXTURETAG_PROJECTION_CUBIC)
	{
		// The cube's sides are 2 units of the tag's axes; tiles shrink them around the centre.
		const maxon::Float64 scale[3] = { 0.5 / lengthX, 0.5 / lengthY, 0.5 / lengthX };
		const maxon::Float64 shift[3] = { 0.5, 0.5, 0.5 };
		const NodeOutput point = TextureSpacePoint(graph, mapping, doc, scale, shift) iferr_return;
		// Back to Blender's order of axes, which is what its box projection goes by.
		const maxon::Int separate = graph.Add("ShaderNodeSeparateXYZ") iferr_return;
		graph.Link(point, separate, "Vector") iferr_return;
		const maxon::Int combine = graph.Add("ShaderNodeCombineXYZ") iferr_return;
		graph.Link(NodeOutput { separate, "X"_s }, combine, "X") iferr_return;
		graph.Link(NodeOutput { separate, "Z"_s }, combine, "Y") iferr_return;
		graph.Link(NodeOutput { separate, "Y"_s }, combine, "Z") iferr_return;
		projected.uv = NodeOutput { combine, "Vector"_s };
		projected.box = true;
		if (mapping.offsetX != 0.0 || mapping.offsetY != 0.0)
			projected.untranslated = "the offset of a cubic projection"_s;
		return projected;
	}
	if (mapping.projection == TEXTURETAG_PROJECTION_CYLINDRICAL || mapping.projection == TEXTURETAG_PROJECTION_SPHERICAL)
	{
		const maxon::Float64 scale[3] = { 1.0, 1.0, 1.0 };
		const maxon::Float64 shift[3] = { 0.0, 0.0, 0.0 };
		const NodeOutput point = TextureSpacePoint(graph, mapping, doc, scale, shift) iferr_return;
		const maxon::Int separate = graph.Add("ShaderNodeSeparateXYZ") iferr_return;
		graph.Link(point, separate, "Vector") iferr_return;

		// U: the angle around the Y axis, as a fraction of the full turn. Measured against the
		// Standard renderer: U is 0.5 towards +X (SPHERICAL_U_START) and grows towards -Z (the side facing a default camera).
		const maxon::Int angle = graph.Add("ShaderNodeMath") iferr_return;
		graph.SetProperty(angle, "operation", "ARCTAN2"_s);
		graph.Link(NodeOutput { separate, "Z"_s }, angle, "Value") iferr_return;
		graph.Link(NodeOutput { separate, "X"_s }, angle, "Value_001") iferr_return;
		const maxon::Int turn = graph.Add("ShaderNodeMath") iferr_return;
		graph.SetProperty(turn, "operation", "MULTIPLY"_s);
		graph.Link(NodeOutput { angle, "Value"_s }, turn, "Value") iferr_return;
		graph.SetInput(turn, "Value_001", (redshift ? -SPHERICAL_U_DIRECTION : SPHERICAL_U_DIRECTION) / maxon::PI2);
		const maxon::Int shifted = graph.Add("ShaderNodeMath") iferr_return;
		graph.SetProperty(shifted, "operation", "ADD"_s);
		graph.Link(NodeOutput { turn, "Value"_s }, shifted, "Value") iferr_return;
		graph.SetInput(shifted, "Value_001", redshift ? 0.0 : SPHERICAL_U_START);
		const maxon::Int wrap = graph.Add("ShaderNodeMath") iferr_return;
		graph.SetProperty(wrap, "operation", "FRACT"_s);
		graph.Link(NodeOutput { shifted, "Value"_s }, wrap, "Value") iferr_return;

		NodeOutput v;
		if (mapping.projection == TEXTURETAG_PROJECTION_CYLINDRICAL)
		{
			const maxon::Int height = graph.Add("ShaderNodeMath") iferr_return;
			graph.SetProperty(height, "operation", "MULTIPLY_ADD"_s);
			graph.Link(NodeOutput { separate, "Y"_s }, height, "Value") iferr_return;
			graph.SetInput(height, "Value_001", 0.5);
			graph.SetInput(height, "Value_002", 0.5);
			v = NodeOutput { height, "Value"_s };
		}
		else
		{
			// V up = 1 - (angle from the +Y pole) / pi = 0.5 + asin(y / length) / pi
			const maxon::Int length = graph.Add("ShaderNodeVectorMath") iferr_return;
			graph.SetProperty(length, "operation", "LENGTH"_s);
			graph.Link(point, length, "Vector") iferr_return;
			const maxon::Int ratio = graph.Add("ShaderNodeMath") iferr_return;
			graph.SetProperty(ratio, "operation", "DIVIDE"_s);
			graph.Link(NodeOutput { separate, "Y"_s }, ratio, "Value") iferr_return;
			graph.Link(NodeOutput { length, "Value"_s }, ratio, "Value_001") iferr_return;
			const maxon::Int latitude = graph.Add("ShaderNodeMath") iferr_return;
			graph.SetProperty(latitude, "operation", "ARCSINE"_s);
			graph.Link(NodeOutput { ratio, "Value"_s }, latitude, "Value") iferr_return;
			const maxon::Int height = graph.Add("ShaderNodeMath") iferr_return;
			graph.SetProperty(height, "operation", "MULTIPLY_ADD"_s);
			graph.Link(NodeOutput { latitude, "Value"_s }, height, "Value") iferr_return;
			graph.SetInput(height, "Value_001", 1.0 / maxon::PI);
			graph.SetInput(height, "Value_002", 0.5);
			v = NodeOutput { height, "Value"_s };
		}
		const maxon::Int combine = graph.Add("ShaderNodeCombineXYZ") iferr_return;
		graph.Link(NodeOutput { wrap, "Value"_s }, combine, "X") iferr_return;
		graph.Link(v, combine, "Y") iferr_return;
		projected.uv = NodeOutput { combine, "Vector"_s };
		return projected;
	}
	projected.untranslated = "this projection of its texture tag (UVW mapping is used)"_s;
	return projected;
}

maxon::Result<NodeOutput> TileTextureTag(NodeGraph& graph, const NodeOutput& uv, const TextureMapping& mapping)
{
	iferr_scope;

	const maxon::Float64 lengthX = maxon::Abs(mapping.lengthX) > 1e-9 ? mapping.lengthX : 1.0;
	const maxon::Float64 lengthY = maxon::Abs(mapping.lengthY) > 1e-9 ? mapping.lengthY : 1.0;
	if (mapping.offsetX == 0.0 && mapping.offsetY == 0.0 && lengthX == 1.0 && lengthY == 1.0)
		return uv;
	NodeOutput at = uv;
	if (!at.IsValid())
	{
		const maxon::Int coordinates = graph.Add("ShaderNodeTexCoord") iferr_return;
		at = NodeOutput { coordinates, "UV"_s };
	}
	// Offset and length are given with V running down: u' = (u - offsetX) / lengthX and the
	// same for v. Written for Blender's V, which runs up: V' = V / lengthY + 1 - (1 - offsetY) / lengthY.
	const maxon::Int place = graph.Add("ShaderNodeVectorMath") iferr_return;
	graph.SetProperty(place, "operation", "MULTIPLY_ADD"_s);
	graph.Link(at, place, "Vector") iferr_return;
	graph.SetInput(place, "Vector_001", cinema::Vector(1.0 / lengthX, 1.0 / lengthY, 1.0));
	graph.SetInput(place, "Vector_002", cinema::Vector(-mapping.offsetX / lengthX, 1.0 - (1.0 - mapping.offsetY) / lengthY, 0.0));
	return NodeOutput { place, "Vector"_s };
}

void ClassicMaterialGraph::NameTagDrops()
{
	if (_mapping.side != TEXTURETAG_SIDE_FRONTANDBACK)
		NotTranslated("the side (front or back only) of its texture tag (the material shows on both)");
	if (_mapping.seamless && _mapping.tile && !_mapping.IsPlain())
		NotTranslated("\"Seamless\" of its texture tag (every tile lies the same way round)");
}

// Where the textures of this material are looked up: the texture tag's projection, then its
// offset and length (tiles): ProjectTextureTag, TileTextureTag.
maxon::Result<void> ClassicMaterialGraph::Coordinates()
{
	iferr_scope;

	if (_mapping.IsPlain())
		return maxon::OK;
	// A Noise shader in Texture space lies in the tag's axes (read for every projection but UVW, TextureMapping::Read).
	if (_mapping.projection != TEXTURETAG_PROJECTION_UVW)
		_shaders.SetTextureAxes(_mapping.ml);
	const ProjectedUv projected = ProjectTextureTag(_graph, _mapping, _exporter.GetDocument()) iferr_return;
	if (projected.untranslated.IsPopulated())
		NotTranslated(projected.untranslated);
	if (projected.box)
	{
		_shaders.SetCoordinates(projected.uv, true, projected.clip);
		return maxon::OK;
	}
	NodeOutput uv = TileTextureTag(_graph, projected.uv, _mapping) iferr_return;
	if (!uv.IsValid())
	{
		const maxon::Int coordinates = _graph.Add("ShaderNodeTexCoord") iferr_return;
		uv = NodeOutput { coordinates, "UV"_s };
	}
	const maxon::Bool tiled = _mapping.offsetX != 0.0 || _mapping.offsetY != 0.0 || _mapping.lengthX != 1.0 || _mapping.lengthY != 1.0;
	_shaders.SetCoordinates(uv, false, projected.clip, tiled);
	return maxon::OK;
}

maxon::Result<ProjectedUv> MaterialExporter::GetCurrentProjection(NodeGraph& graph, const maxon::String& materialName)
{
	iferr_scope;
	if (_projected)
		return _currentProjection;
	_currentProjection = ProjectTextureTag(graph, _currentMapping, _doc, true) iferr_return;
	_projected = true;
	if (_currentProjection.untranslated.IsPopulated())
		Warn(FormatString("Material \"@\": @ is not translated yet.", materialName, _currentProjection.untranslated));
	return _currentProjection;
}

//----------------------------------------------------------------------------------------

maxon::Result<maxon::String> MaterialExporter::GetImageId(cinema::BaseShader* shader, maxon::Bool colorData)
{
	iferr_scope;

	if (!shader || shader->GetType() != Xbitmap)
		return maxon::String();
	const cinema::Filename name = GetFilenameParameter(shader, BITMAPSHADER_FILENAME);
	if (!name.IsPopulated())
		return maxon::String();
	// Resolve the name the way Cinema 4D does: next to the document, in its "tex" folder, in
	// the texture search paths. An unresolved name is sent as it is; the bridge reports it.
	cinema::Filename resolved;
	if (!cinema::GenerateTexturePath(_doc ? _doc->GetDocumentPath() : cinema::Filename(), name, cinema::Filename(), &resolved) || !resolved.IsPopulated())
		resolved = name;
	// An image of the Asset Browser (the name is then a URL, "asset:///..."): copied out, so that Blender can open it.
	maxon::Int urlMark = 0;
	if (resolved.GetString().Find("://"_s, &urlMark))
	{
		maxon::String problem;
		const maxon::String copied = ResolveImagePath(resolved.GetString(), problem) iferr_return;
		if (problem.IsPopulated())
			Warn(FormatString("Bitmap shader: @", problem));
		if (copied.IsEmpty())
			return maxon::String();
		resolved = cinema::Filename(copied);
	}

	// With "Basic" colour management the bitmap's own colour profile says what its values are.
	const maxon::Int32 profile = GetIntParameter(shader, BITMAPSHADER_COLORPROFILE, BITMAPSHADER_COLORPROFILE_EMBEDDED);
	if (colorData && !_colors.ImageColorSpace(IsLinearFile(resolved), profile))
		return maxon::String();
	// What the shader's Timing page plays (0.5.0).
	ImageSequence sequence = GetBitmapSequence(shader, _doc);
	const maxon::String missing = sequence.IsSingle() ? maxon::String() : CheckImageFiles(resolved.GetString(), GetFrameOf(sequence), sequence);
	if (missing.IsPopulated())
	{
		const cinema::BaseList2D* const main = shader->GetMain();
		Warn(FormatString("Material \"@\": a Bitmap shader: @", main ? maxon::String(main->GetName()) : maxon::String(), missing));
	}
	return GetFileImageId(resolved.GetString(), colorData, profile, sequence.IsSingle() ? nullptr : &sequence);
}

maxon::Result<maxon::String> MaterialExporter::GetPixelImageId(const maxon::BaseArray<maxon::Vector4d32>& pixels, maxon::Int32 width, maxon::Int32 height)
{
	iferr_scope;

	if (width < 1 || height < 1 || pixels.GetCount() < maxon::Int(width) * height)
		return maxon::String();
	const maxon::UInt64 hash = HashBytes(reinterpret_cast<const maxon::Char*>(pixels.GetFirst()), pixels.GetCount() * SIZEOF(maxon::Vector4d32),
		maxon::UInt64(width) * 0x9E3779B97F4A7C15ull + maxon::UInt64(height));
	const maxon::String id = FormatString("image_pixels_@", maxon::String::HexToString(hash, false));
	if (_images.Find(id))
		return id;

	// The same pixels written before in this session are written again only if their file is gone.
	maxon::String path = FindBakedFile(id, _doc, _writer) iferr_return;
	if (path.IsEmpty())
	{
		const cinema::Filename file = NewBakedFileName(id);
		if (!file.IsPopulated())
			return maxon::String();
		cinema::AutoAlloc<cinema::BaseBitmap> bitmap;
		if (!bitmap || bitmap->Init(width, height, 96) != cinema::IMAGERESULT::OK)
			return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
		for (maxon::Int32 y = 0; y < height; ++y)
		{
			// 16 bytes from one pixel to the next: the alpha value is skipped.
			bitmap->SetPixelCnt(0, y, width, reinterpret_cast<maxon::UChar*>(const_cast<maxon::Vector4d32*>(pixels.GetFirst() + maxon::Int(y) * width)),
				16, cinema::COLORMODE::RGBf, cinema::PIXELCNT::NONE);
		}
		if (bitmap->Save(file, FILTER_EXR, nullptr, cinema::SAVEBIT::USE32BITCHANNELS) != cinema::IMAGERESULT::OK)
		{
			cinema::GeFKill(file);   // what was written before saving failed; the name is this session's own
			return maxon::String();
		}
		path = AddBakedFile(id, file, _doc, _writer) iferr_return;
	}
	_images.Insert(id, id) iferr_return;
	RememberImage(id, path, maxon::String(COLORSPACE_DATA), ImageInfo::ORIGIN::PIXELS, width, height, maxon::String()) iferr_return;
	JsonWriter& json = _writer.BeginItem("image", id);
	json.String("path", path);
	json.String("colorspace", maxon::String(COLORSPACE_DATA));
	_writer.EndItem();
	return id;
}

maxon::Result<void> MaterialExporter::RememberImage(const maxon::String& id, const maxon::String& path, const maxon::String& colorspace, ImageInfo::ORIGIN origin,
	maxon::Int32 width, maxon::Int32 height, const maxon::String& what)
{
	iferr_scope;
	ImageInfo info;
	info.id = id;
	info.path = path;
	info.colorspace = colorspace;
	info.origin = origin;
	info.width = width;
	info.height = height;
	info.what = what;
	if (const maxon::Url* const copied = _assetCopies.FindValue(cinema::Filename(path).GetString()))
	{
		info.origin = ImageInfo::ORIGIN::ASSET;
		info.source = *copied;
	}
	_imageInfo.Insert(id, std::move(info)) iferr_return;
	return maxon::OK;
}

const maxon::Char* MaterialExporter::GetFileColorSpace(const maxon::String& path) const
{
	return _colors.ImageColorSpace(IsLinearFile(cinema::Filename(path)), NOTOK);
}

maxon::Result<maxon::String> MaterialExporter::GetFileImageId(const maxon::String& path, maxon::Bool colorData, maxon::Int32 bitmapProfile, const ImageSequence* sequence)
{
	iferr_scope;

	const cinema::Filename resolved(path);
	const maxon::Char* colorspace = colorData ? _colors.ImageColorSpace(IsLinearFile(resolved), bitmapProfile) : COLORSPACE_DATA;
	if (!colorspace)
	{
		// A file without a bitmap shader to bake (a node material's, a Redshift dome's).
		colorspace = COLORSPACE_LINEAR_COLOR;
		_writer.Warn(FormatString("The image \"@\" holds linear values; with Linear Workflow off Cinema 4D renders them with the sRGB curve "
			"applied, which Blender cannot do when it loads the file. Its values are used as they are, so it renders darker.", resolved.GetFileString()));
	}
	return GetFileImageIdAs(path, maxon::String(colorspace), sequence);
}

maxon::Result<maxon::String> MaterialExporter::GetFileImageIdAs(const maxon::String& path, const maxon::String& colorspace, const ImageSequence* sequence)
{
	iferr_scope;

	maxon::String key = path + "|"_s + colorspace;
	if (sequence)
	{
		// (Each set of settings is an image of its own; the frame is no part of the id.)
		key += sequence->source == IMAGESOURCE::TILED ? "|tiles"_s : sequence->timing.IsPopulated() ? "|timing "_s + sequence->timing : FormatString("|@ @ @ @ @ @", sequence->source == IMAGESOURCE::MOVIE ? "movie"_s : "sequence"_s, sequence->frames, sequence->start, sequence->offset, sequence->cyclic, sequence->refresh);
	}
	if (const auto* const known = _images.Find(key))
		return known->GetValue();

	// The id follows from the file and its colour space, so a material whose texture changes
	// refers to a different image and is sent again.
	const maxon::String id = FormatString("image_@", maxon::String::HexToString(maxon::UInt64(key.GetHashCode()), false));
	_images.Insert(key, id) iferr_return;
	RememberImage(id, path, colorspace, ImageInfo::ORIGIN::FILE, 0, 0, maxon::String()) iferr_return;
	if (ImageInfo* const info = sequence ? _imageInfo.FindValue(id) : nullptr)
		info->sequence = *sequence;
	JsonWriter& json = _writer.BeginItem("image", id);
	json.String("path", path);
	json.String("colorspace", colorspace);
	if (sequence)
		json.String("source", sequence->source == IMAGESOURCE::TILED ? "TILED"_s : sequence->source == IMAGESOURCE::MOVIE ? "MOVIE"_s : "SEQUENCE"_s);
	if (sequence && sequence->Plays())
	{
		json.BeginObject("sequence");
		json.Int("frames", sequence->frames);
		json.Int("start", sequence->start);
		json.Int("offset", sequence->offset);
		json.Bool("cyclic", sequence->cyclic);
		json.Bool("auto_refresh", sequence->refresh);
		json.EndObject();
		json.Int("frame", GetFrameOf(*sequence));
	}
	_writer.EndItem();
	return id;
}

maxon::Result<maxon::String> MaterialExporter::ResolveImageUrl(const maxon::Url& url, maxon::String& problem)
{
	iferr_scope;
	problem = maxon::String();
	const cinema::Filename documentFolder = _doc ? _doc->GetDocumentPath() : cinema::Filename();
	const maxon::Id scheme = url.GetScheme();
	maxon::Url file = url;
	if (scheme == maxon::URLSCHEME_RELATIVE)
	{
		// Relative to the document's folder ("Make Relative", nodespace/path_commands.cpp).
		if (documentFolder.IsPopulated())
		{
			const maxon::Url folder = cinema::MaxonConvert(documentFolder, cinema::MAXONCONVERTMODE::NONE);
			file = (folder + url) iferr_return;
			file = file.Normalize() iferr_return;	// "../tex/a.png" climbs out of the folder
		}
		else
		{
			problem = FormatString("the path \"@\" is relative to the document's folder, but the document has never been saved; "
				"it is looked for in Cinema 4D's texture paths only.", url.GetPath());
		}
	}
	else if (scheme != maxon::URLSCHEME_FILESYSTEM)
	{
		// A file Blender cannot open by itself, an image of the Asset Browser above all (asset:///):
		// its bytes are copied into this session's folder once, and kept like a baked texture.
		const maxon::String id = FormatString("image_copy_@", maxon::String::HexToString(maxon::UInt64(url.ToString(nullptr).GetHashCode()), false));
		maxon::String path = FindBakedFile(id, _doc, _writer) iferr_return;
		if (path.IsPopulated())
		{
			_assetCopies.Insert(cinema::Filename(path).GetString(), url) iferr_return;   // (FindImage: a conversion names the URL, not the copy)
			return path;
		}
		maxon::BaseArray<maxon::Char> bytes;
		iferr (maxon::FileUtilities::ReadFileToMemory(url, bytes))
		{
			problem = FormatString("the file \"@\" could not be read (@).", url.ToString(nullptr), err.GetMessage());
			return maxon::String();
		}
		cinema::Filename copy = NewBakedFileName(id);
		if (!copy.IsPopulated())
		{
			problem = "the plugin's folder for texture files could not be made."_s;
			return maxon::String();
		}
		// Blender chooses the reader by the file's suffix: the URL's own ("file_...~.png"), or failing that the
		// one of the name the URL carries ("?name=wood.png&db=...").
		maxon::String suffix = url.GetSuffix();
		if (suffix.IsEmpty())
		{
			const maxon::String text = url.ToString(nullptr);
			maxon::Int start = 0;
			if (text.Find("name="_s, &start))
			{
				maxon::Int end = text.GetLength();
				maxon::Int ampersand = 0;
				if (text.Find("&"_s, &ampersand, start))
					end = ampersand;
				const maxon::String named = text.GetPart(start + 5, end - start - 5);
				const maxon::Int dot = named.FindLastIndex('.');
				if (dot >= 0)
					suffix = named.GetPart(dot + 1, named.GetLength() - dot - 1);
			}
		}
		copy.SetSuffix(suffix);
		const maxon::Url target = cinema::MaxonConvert(copy, cinema::MAXONCONVERTMODE::WRITE);
		iferr (maxon::FileUtilities::WriteArray(target, maxon::Block<maxon::Char>(bytes.GetFirst(), bytes.GetCount())))
		{
			cinema::GeFKill(copy);
			problem = FormatString("the file \"@\" could not be copied (@).", url.ToString(nullptr), err.GetMessage());
			return maxon::String();
		}
		path = AddBakedFile(id, copy, _doc, _writer) iferr_return;
		_assetCopies.Insert(cinema::Filename(path).GetString(), url) iferr_return;
		return path;
	}

	// Found the way Cinema 4D finds a bitmap: next to the document, in its "tex" folder, in the
	// texture search paths. An unresolved name is sent as it is; the bridge reports it.
	const maxon::String path = file.GetSystemPath() iferr_return;
	cinema::Filename resolved;
	if (cinema::GenerateTexturePath(documentFolder, cinema::Filename(path), cinema::Filename(), &resolved) && resolved.IsPopulated())
		return resolved.GetString();
	return path;
}

maxon::Result<maxon::String> MaterialExporter::ResolveImagePath(const maxon::String& path, maxon::String& problem)
{
	iferr_scope;
	problem = maxon::String();
	maxon::Int position = 0;
	if (path.Find("://"_s, &position))
		return ResolveImageUrl(maxon::Url(path), problem);
	cinema::Filename resolved;
	if (cinema::GenerateTexturePath(_doc ? _doc->GetDocumentPath() : cinema::Filename(), cinema::Filename(path), cinema::Filename(), &resolved) && resolved.IsPopulated())
		return resolved.GetString();
	return path;
}

// Shaders baked by this process, for tests. Exports run on the main thread (IPR) and on
// render threads, hence the lock.
static maxon::Spinlock g_bakeLock;
static maxon::Int g_bakeCount = 0;

maxon::Int MaterialExporter::GetBakeCount()
{
	maxon::ScopedLock lock(g_bakeLock);
	return g_bakeCount;
}

// A fingerprint of the settings of the shader and of every shader inside it. It is made from
// the settings themselves, as Cinema 4D would save them: the same shader in the copy of the
// document that a render works on gives the same fingerprint, and two shaders of one kind in
// one material do not. (Dirty counters fail on both counts.) A bitmap shader's picture counts
// with the time its file was last changed, so that a texture edited on disk is baked again.
maxon::UInt64 ShaderFingerprint(cinema::BaseShader* shader, const cinema::BaseDocument* doc, maxon::UInt64 hash)
{
	hash = (hash ^ maxon::UInt64(shader->GetType())) * 0x100000001B3ull;
	// Links (a Filter's texture, a Layer's layers, a shader's object) are left out of what is
	// written: a link is written as the identity of what it points to, which Cinema 4D 2024 gives
	// anew in every render's copy of the document (measured: every render baked a Filter
	// over a bitmap again). What a link points to counts by its type and name here, and a shader
	// inside by its own fingerprint below.
	cinema::BaseContainer settings = shader->GetDataInstanceRef();
	maxon::BaseArray<maxon::Int32> links;
	for (maxon::Int32 index = 0; settings.GetIndexId(index) != NOTOK; ++index)
	{
		const maxon::Int32 id = settings.GetIndexId(index);
		const cinema::GeData* const value = settings.GetIndexData(index);
		if (!value || value->GetType() != cinema::DA_ALIASLINK)
			continue;
		const cinema::BaseList2D* const target = value->GetLink(doc);
		hash = (hash ^ maxon::UInt64(id)) * 0x100000001B3ull;
		hash = (hash ^ maxon::UInt64(target ? target->GetType() : 0) ^ maxon::UInt64(target ? target->GetName().GetHashCode() : 0)) * 0x100000001B3ull;
		// An object of points (the spline of a Spline shader) by its points too: moved ones give another picture.
		if (target && target->IsInstanceOf(Opoint))
		{
			const cinema::PointObject* const object = static_cast<const cinema::PointObject*>(target);
			const cinema::Vector* const points = object->GetPointR();
			for (maxon::Int32 i = 0; points && i < object->GetPointCount(); ++i)
			{
				const maxon::Float64 place[3] = { points[i].x, points[i].y, points[i].z };
				hash = HashBytes(reinterpret_cast<const maxon::Char*>(place), SIZEOF(place), hash);
			}
		}
		iferr (links.Append(id))
			return hash;
	}
	for (const maxon::Int32 id : links)
		settings.RemoveData(id);
	cinema::AutoAlloc<cinema::HyperFile> file;
	cinema::AutoAlloc<cinema::MemoryFileStruct> memory;
	if (file && memory)
	{
		cinema::Filename name;
		name.SetMemoryWriteMode(memory);
		if (file->Open(0, name, cinema::FILEOPEN::WRITE, cinema::FILEDIALOG::NONE))
		{
			file->WriteContainer(settings);
			file->Close();
			void* data = nullptr;
			maxon::Int size = 0;
			memory->GetData(data, size, false);
			if (data && size > 0)
				hash = HashBytes(static_cast<const maxon::Char*>(data), size, hash);
		}
	}
	if (shader->GetType() == Xbitmap)
	{
		const cinema::Filename name = GetFilenameParameter(shader, BITMAPSHADER_FILENAME);
		cinema::Filename resolved;
		cinema::LocalFileTime changed;
		changed.Init();
		if (name.IsPopulated() && cinema::GenerateTexturePath(doc->GetDocumentPath(), name, cinema::Filename(), &resolved) &&
			cinema::GeGetFileTime(resolved, GE_FILETIME_MODIFIED, &changed))
		{
			const maxon::UInt16 parts[6] = { changed.year, changed.month, changed.day, changed.hour, changed.minute, changed.second };
			hash = HashBytes(reinterpret_cast<const maxon::Char*>(parts), SIZEOF(parts), hash);
		}
	}
	for (cinema::BaseShader* first : { shader->GetFirstShader(), shader->GetDown() })
	{
		for (cinema::BaseShader* child = first; child; child = child->GetNext())
			hash = ShaderFingerprint(child, doc, hash);
	}
	return hash;
}

//----------------------------------------------------------------------------------------
// Bakes a copy of @p shader in a document of its own, with @p doc's settings and path. The way
// out when baking the shader where it is fails: Cinema 4D 2024.5 could not bake a shader with a
// bitmap inside it (Filter, Fusion, Layer over a bitmap) in the render document it had prepared
// for its own renderer, while the same shaders without a bitmap baked (measured; 2026 and 2027
// bake them in place).
//----------------------------------------------------------------------------------------
static maxon::Bool BakeCopy(cinema::BaseShader* shader, const cinema::BaseDocument* doc, cinema::BaseBitmap& bitmap, maxon::Int32 colorProfile,
	maxon::Bool linearWorkflow, maxon::Int32 resolution)
{
	cinema::AutoAlloc<cinema::BaseDocument> own;
	cinema::AutoAlloc<cinema::AliasTrans> links;
	if (!own || !links || !links->Init(doc))
		return false;
	// The document's settings and its folder, for relative paths. The colour settings one by one
	// as parameters, then OCIO's colour spaces made up to date: they decide how a bitmap's colours
	// are taken in, and a new document of 2024 has Basic colour management.
	own->SetData(cinema::DOCUMENTSETTINGS::DOCUMENT, doc->GetData(cinema::DOCUMENTSETTINGS::DOCUMENT));
	for (const maxon::Int32 id : { cinema::DOCUMENT_COLOR_MANAGEMENT, cinema::DOCUMENT_LINEARWORKFLOW, cinema::DOCUMENT_COLORPROFILE,
		cinema::DOCUMENT_OCIO_CONFIG, cinema::DOCUMENT_OCIO_RENDER_COLORSPACE, cinema::DOCUMENT_OCIO_DISPLAY_COLORSPACE,
		cinema::DOCUMENT_OCIO_VIEW_TRANSFORM, cinema::DOCUMENT_OCIO_VIEW_TRANSFORM_THUMBNAILS })
	{
		cinema::GeData value;
		if (doc->GetParameter(CreateDescID(cinema::DescLevel(id)), value, cinema::DESCFLAGS_GET::NONE))
			own->SetParameter(CreateDescID(cinema::DescLevel(id)), value, cinema::DESCFLAGS_SET::NONE);
	}
	own->UpdateOcioColorSpaces();
	own->SetDocumentPath(doc->GetDocumentPath());
	// The time, for a shader that changes over time by itself: its picture is made for every frame (GetBakedImageId).
	own->SetFps(doc->GetFps());
	own->SetTime(doc->GetTime());
	cinema::BaseMaterial* const material = cinema::BaseMaterial::Alloc(Mmaterial);
	if (!material)
		return false;
	own->InsertMaterial(material);
	// The links between the shaders (a Filter's texture, a Layer's layers) point to the copies.
	cinema::BaseShader* const copy = static_cast<cinema::BaseShader*>(shader->GetClone(cinema::COPYFLAGS::NONE, links));
	if (!copy)
		return false;
	material->InsertShader(copy);
	links->Translate(true);
	return copy->BakeShaderIntoBaseBitmap(bitmap, *own, nullptr, false, colorProfile, linearWorkflow, true, 0, resolution - 1, 0, resolution - 1);
}

//----------------------------------------------------------------------------------------
// True when the shader or one inside it gives another picture at another time with the same
// settings: it says so itself (SHADERINFO::TIMEDEPENDENT, which the Noise shader reports when
// its animation speed is not 0, measured), or it is a bitmap shader playing a movie or an
// image sequence. (Such a bitmap is baked only where something else asks for it, an exposure or a
// shader around it; by itself its files are sent as they are: GetImageId.) A shader animated by keys needs no such care: its settings change, and with
// them the fingerprint.
//----------------------------------------------------------------------------------------
static maxon::Bool IsTimeDependent(cinema::BaseShader* shader)
{
	if (shader->GetRenderInfo() & cinema::SHADERINFO::TIMEDEPENDENT)
		return true;
	if (shader->GetType() == Xbitmap &&
		GetIntParameter(shader, BITMAPSHADER_TIMING_TO, 0) != GetIntParameter(shader, BITMAPSHADER_TIMING_FROM, 0))
		return true;
	for (cinema::BaseShader* first : { shader->GetFirstShader(), shader->GetDown() })
	{
		for (cinema::BaseShader* child = first; child; child = child->GetNext())
		{
			if (IsTimeDependent(child))
				return true;
		}
	}
	return false;
}

maxon::UInt64 ShaderSurroundings(cinema::BaseShader* shader, const cinema::BaseDocument* doc, maxon::UInt64 hash)
{
	const maxon::Int32 colorProfile = GetIntParameter(doc, cinema::DOCUMENT_COLORPROFILE, cinema::DOCUMENT_COLORPROFILE_SRGB);
	const maxon::Bool linearWorkflow = GetBoolParameter(doc, cinema::DOCUMENT_LINEARWORKFLOW, true);
	hash = (hash ^ maxon::UInt64(colorProfile) ^ (maxon::UInt64(linearWorkflow) << 8) ^
		(maxon::UInt64(GetIntParameter(doc, cinema::DOCUMENT_COLOR_MANAGEMENT, 0)) << 16) ^
		(maxon::UInt64(GetIntParameter(doc, cinema::DOCUMENT_OCIO_RENDER_COLORSPACE, 0)) << 24)) * 0x100000001B3ull;
	hash = (hash ^ maxon::UInt64(GetFilenameParameter(doc, cinema::DOCUMENT_OCIO_CONFIG).GetString().GetHashCode())) * 0x100000001B3ull;
	if (IsTimeDependent(shader))
		hash = (hash ^ maxon::UInt64(doc->GetTime().GetFrame(doc->GetFps()) + 1)) * 0x100000001B3ull;
	return hash;
}

// The plugin ids of shaders that are baked although they read more than the UV coordinates, and what each reads.
// Measured next to the Standard renderer on two cubes of different display colours and a ball under one light, the shader in
// the colour channel, block difference of the pictures (a Checkerboard as the control: 0.08): Variation 0.24, Display Color
// 0.75, Backlight (black in Cinema 4D, grey baked), ChanLum 0.38, Polygon Hair 0.61, Spots (of Sketch and Toon) 0.52. Not
// shown wrong at their default settings, and so not named: Weathering and Art (black in both without a texture), the Camera
// Shader (no camera), the Beat Shader (frame 0), Hatch (0.11).
namespace
{
struct BakedReader
{
	maxon::Int32 type;
	const maxon::Char* reads;
};
} // namespace
static const BakedReader BAKED_READERS[] = {
	{ 1033825, "the object and the polygon it shades" },   // Xvariation
	{ 1033961, "each object's display colour" },           // Xobjectcolor
	{ 1011108, "the light behind the surface" },           // Backlight
	{ 1007539, "the light that falls on the surface" },    // Xchanlum
	{ 1017667, "the object's polygons" },                  // Xpolygonhair
	{ 1012160, "the lights and the view" } };              // Xspots

// Names what a baked picture of @p shader, or of a shader inside it, cannot show: a
// Noise in a space other than UV (2D) and a Gradient of a 3D type are baked as their pattern over the UV square (measured: the
// Noise's seven spaces bake to the same file), and the shaders of BAKED_READERS as one picture. One line per shader found, each
// time the shader is baked for an image item (the scene writer says a repeated line once). @p depth ends a tree deeper than 16.
static void NameBakeLimits(cinema::BaseShader* shader, const maxon::String& owner, SceneWriter& writer, maxon::Int depth = 0)
{
	if (!shader || depth > 16)
		return;
	const maxon::Int32 type = shader->GetType();
	if (type == Xnoise)
	{
		const maxon::Int32 space = GetIntParameter(shader, SLA_NOISE_SPACE, SLA_NOISE_SPACE_UV);
		if (space != SLA_NOISE_SPACE_UV)
		{
			// A Noise in Texture, Object or World space is a look-alike in its space wherever a channel takes
			// nodes (shader_noise.cpp); what is baked is the rest: a type without a look-alike, the spaces that follow the
			// camera, and a channel that needs a picture (bump, a sky's texture).
			const maxon::Char* const name = space == SLA_NOISE_SPACE_TEXTURE ? "Texture" : space == SLA_NOISE_SPACE_OBJECT ? "Object" : space == SLA_NOISE_SPACE_WORLD ? "World"
				: space == SLA_NOISE_SPACE_CAMERA ? "Camera" : space == SLA_NOISE_SPACE_SCREEN ? "Screen" : "Raster";
			const maxon::Char* const why = space != SLA_NOISE_SPACE_TEXTURE && space != SLA_NOISE_SPACE_OBJECT && space != SLA_NOISE_SPACE_WORLD ? "the space is not translated"
				: ShaderTranslator::IsNoiseLookAlike(shader) ? "this channel needs a picture, or the shader around it is baked as a whole" : "its noise type has no look-alike";
			writer.Warn(FormatString("Material \"@\": a Noise shader in the space \"@\" is baked into a picture in UV space (@); "
				"its pattern lies on the object otherwise than in Cinema 4D.", owner, maxon::String(name), maxon::String(why)));
		}
	}
	else if (type == Xgradient)
	{
		const maxon::Int32 kind = GetIntParameter(shader, SLA_GRADIENT_TYPE, SLA_GRADIENT_TYPE_2D_U);
		if (kind == SLA_GRADIENT_TYPE_3D_LINEAR || kind == SLA_GRADIENT_TYPE_3D_CYLINDRICAL || kind == SLA_GRADIENT_TYPE_3D_SPHERICAL)
		{
			writer.Warn(FormatString("Material \"@\": a Gradient shader of a 3D type is baked into a picture over the UV square (its space is not translated); "
				"it lies on the object otherwise than in Cinema 4D.", owner));
		}
	}
	else
	{
		for (const BakedReader& reader : BAKED_READERS)
		{
			if (type == reader.type)
			{
				writer.Warn(FormatString("Material \"@\": the @ shader reads @, which is not translated; it is baked into one picture over the UV square "
					"and does not show that.", owner, shader->GetTypeName(), maxon::String(reader.reads)));
			}
		}
	}
	for (cinema::BaseShader* first : { shader->GetFirstShader(), shader->GetDown() })
	{
		for (cinema::BaseShader* child = first; child; child = child->GetNext())
			NameBakeLimits(child, owner, writer, depth + 1);
	}
}

maxon::Result<maxon::String> MaterialExporter::GetBakedImageId(cinema::BaseShader* shader)
{
	iferr_scope;

	if (!shader || !_doc)
		return maxon::String();
	{
		const cinema::BaseList2D* const main = shader->GetMain();
		NameBakeLimits(shader, main ? maxon::String(main->GetName()) : maxon::String(), _writer);
	}

	// What the picture depends on besides the shaders' settings. The owner's name: two
	// materials may hold shaders that look alike to the fingerprint but differ in what they
	// link to. The document's colour settings, which decide the values baked. The frame, only
	// when the shader changes over time by itself: otherwise every frame of an animation would
	// be baked again.
	const cinema::BaseList2D* const owner = shader->GetMain();
	const maxon::Int32 colorProfile = GetIntParameter(_doc, cinema::DOCUMENT_COLORPROFILE, cinema::DOCUMENT_COLORPROFILE_SRGB);
	const maxon::Bool linearWorkflow = GetBoolParameter(_doc, cinema::DOCUMENT_LINEARWORKFLOW, true);
	maxon::UInt64 key = ShaderFingerprint(shader, _doc, maxon::UInt64(_bakeResolution) * 0x9E3779B97F4A7C15ull);
	key = (key ^ maxon::UInt64(owner ? owner->GetName().GetHashCode() : 0)) * 0x100000001B3ull;
	key = ShaderSurroundings(shader, _doc, key);
	const maxon::String id = FormatString("image_baked_@", maxon::String::HexToString(key, false));
	if (_images.Find(id))
		return id;

	// Baked before in this session (baked_files.h), or now.
	maxon::String path = FindBakedFile(id, _doc, _writer) iferr_return;
	if (path.IsEmpty())
	{
		const cinema::Filename file = NewBakedFileName(id);
		if (!file.IsPopulated())
		{
			_writer.Warn("The folder for baked shaders could not be created in Cinema 4D's preferences folder."_s);
			return maxon::String();
		}

		cinema::AutoAlloc<cinema::BaseBitmap> bitmap;
		if (!bitmap || bitmap->Init(_bakeResolution, _bakeResolution, 96) != cinema::IMAGERESULT::OK)
			return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
		const maxon::Bool baked = shader->BakeShaderIntoBaseBitmap(*bitmap, *_doc, nullptr, false, colorProfile, linearWorkflow,
			true, 0, _bakeResolution - 1, 0, _bakeResolution - 1) || BakeCopy(shader, _doc, *bitmap, colorProfile, linearWorkflow, _bakeResolution);
		if (!baked || bitmap->Save(file, FILTER_EXR, nullptr, cinema::SAVEBIT::USE32BITCHANNELS) != cinema::IMAGERESULT::OK)
		{
			cinema::GeFKill(file);   // what was written before saving failed; the name is this session's own
			_writer.Warn(FormatString("The @ shader \"@\" could not be baked into a texture.", shader->GetTypeName(), shader->GetName()));
			return maxon::String();
		}
		path = AddBakedFile(id, file, _doc, _writer) iferr_return;

		maxon::ScopedLock lock(g_bakeLock);
		++g_bakeCount;
	}

	_images.Insert(id, id) iferr_return;
	RememberImage(id, path, maxon::String(COLORSPACE_DATA), ImageInfo::ORIGIN::BAKED, _bakeResolution, _bakeResolution,
		FormatString("the @ shader \"@\"", shader->GetTypeName(), shader->GetName())) iferr_return;
	// Baked values are already what Cinema 4D calculates with (the render space, or with
	// "Basic" colour management the space Linear Workflow says): no conversion on loading.
	JsonWriter& json = _writer.BeginItem("image", id);
	json.String("path", path);
	json.String("colorspace", maxon::String(COLORSPACE_DATA));
	_writer.EndItem();
	return id;
}

maxon::Result<void> MaterialExporter::WritePlainMaterial(const maxon::String& id, const cinema::Vector& color, maxon::Float64 specular, maxon::Float64 dissolve)
{
	iferr_scope;

	NodeGraph graph;
	const maxon::Int bsdf = graph.Add("ShaderNodeBsdfPrincipled") iferr_return;
	const maxon::Int output = graph.Add("ShaderNodeOutputMaterial") iferr_return;
	graph.SetInput(bsdf, "Base Color", color);
	graph.SetInput(bsdf, "Roughness", 0.5);
	graph.SetInput(bsdf, "Specular IOR Level", specular);
	const NodeOutput surface = Dissolve(graph, NodeOutput { bsdf, "BSDF"_s }, dissolve) iferr_return;
	graph.Link(surface, output, "Surface") iferr_return;

	JsonWriter& json = _writer.BeginItem("material", id);
	graph.Write(json);
	_writer.EndItem();
	return maxon::OK;
}

maxon::Bool MaterialExporter::ImageHasAlpha(cinema::BaseShader* shader)
{
	const cinema::Filename name = GetFilenameParameter(shader, BITMAPSHADER_FILENAME);
	cinema::Filename resolved;
	if (!cinema::GenerateTexturePath(_doc ? _doc->GetDocumentPath() : cinema::Filename(), name, cinema::Filename(), &resolved) || !resolved.IsPopulated())
		resolved = name;
	const maxon::String path = resolved.GetString();
	if (const auto* const known = _imageAlpha.Find(path))
		return known->GetValue();
	// An image of the Asset Browser: the copy Blender gets (GetImageId, which names what goes wrong with it).
	maxon::Int urlMark = 0;
	if (path.Find("://"_s, &urlMark))
	{
		maxon::String problem;
		iferr (const maxon::String copied = ResolveImagePath(path, problem))
			return false;
		if (copied.IsEmpty())
			return false;
		resolved = cinema::Filename(copied);
	}
	// The file has to be opened to know. A file that cannot be read counts as having none.
	cinema::AutoAlloc<cinema::BaseBitmap> bitmap;
	const maxon::Bool hasAlpha = bitmap && bitmap->Init(resolved) == cinema::IMAGERESULT::OK && bitmap->GetInternalChannel() != nullptr;
	_imageAlpha.Insert(path, hasAlpha) iferr_ignore("It is then looked up again next time.");
	return hasAlpha;
}

// A node material has the type of a classic material; what tells them apart is that it holds a node graph, in whichever
// node space: the three the plugin reads itself (Standard, Redshift, Cycles) or another renderer's (Arnold, V-Ray).
static maxon::Bool IsNodeMaterial(const cinema::BaseMaterial* material)
{
	return material->IsNodeBased();
}

maxon::Bool MaterialExporter::HasAlpha(cinema::BaseMaterial* material)
{
	if (HasPresetOpacity(material))
		return true;
	return material && material->GetType() == Mmaterial && !IsNodeMaterial(material) && GetBoolParameter(material, MATERIAL_USE_ALPHA, false) &&
		GetParameterData(material, MATERIAL_ALPHA_SHADER).GetLink(material->GetDocument()) != nullptr;
}

maxon::Result<void> MaterialExporter::WriteLayers(const maxon::BaseArray<MaterialLayer>& layers, const maxon::String& id)
{
	iferr_scope;
	// The image items the graph needs are written while it is built, before the material item.
	TranslatedMaterial translated;
	Translate(layers, translated) iferr_return;
	WriteTranslated(translated, id);
	return maxon::OK;
}

void MaterialExporter::WriteTranslated(const TranslatedMaterial& translated, const maxon::String& id)
{
	JsonWriter& json = _writer.BeginItem("material", id);
	if (_itemNames)
		json.String("name", translated.name);
	// The same name for a Blender file saved from the scene (save_blend), which the item does not carry.
	_writer.NameItem(translated.name);
	translated.graph.Write(json);
	// A material of Cycles nodes brings Blender's own material settings; a displacement asks for its method.
	if (!translated.settings.names.IsEmpty())
	{
		json.BeginObject("props");
		for (maxon::Int i = 0; i < translated.settings.names.GetCount(); ++i)
			json.Raw(translated.settings.names[i], translated.settings.values[i]);
		json.EndObject();
	}
	_writer.EndItem();
}

maxon::Result<void> MaterialExporter::Translate(const maxon::BaseArray<MaterialLayer>& layers, TranslatedMaterial& result)
{
	iferr_scope;

	// What the material asks of the scene is collected while it is translated (UseAttribute).
	_currentReads.Reset();
	_currentAnnounced.Reset();
	NodeGraph& graph = result.graph;
	CyclesMaterialSettings& settings = result.settings;
	const maxon::Int output = graph.Add("ShaderNodeOutputMaterial") iferr_return;
	NodeOutput surface;
	NodeOutput displacement;
	NodeOutput volume;   // inside the surface (an Octane material's medium)
	// The Material Output has one displacement: the topmost layer's that has one, on the whole object.
	auto displace = [this, &displacement](const NodeOutput& layerDisplacement, const cinema::BaseMaterial* material)
	{
		if (!layerDisplacement.IsValid())
			return;
		if (displacement.IsValid())
		{
			Warn(FormatString("Material \"@\": its displacement replaces that of the material below it on the whole object, also where its alpha lets that one through.",
				material->GetName()));
		}
		displacement = layerDisplacement;
	};
	for (maxon::Int i = 0; i < layers.GetCount(); ++i)
	{
		cinema::BaseMaterial* const material = layers[i].material;
		NodeOutput layerSurface;
		NodeOutput layerAlpha;
		if (material->GetType() == Mmaterial && !IsNodeMaterial(material))
		{
			ClassicMaterialGraph classic(*this, graph, static_cast<cinema::Material*>(material), layers[i].mapping);
			classic.Build() iferr_return;
			layerSurface = classic.GetSurface();
			if (surface.IsValid())
			{
				layerAlpha = classic.GetAlpha();
			}
			else
			{
				classic.ApplyAlphaToSurface() iferr_return;
			}
			displace(classic.GetDisplacement(), material);
		}
		else if (IsPresetMaterial(material))
		{
			_currentMapping = layers[i].mapping;
			finally
			{
				_currentMapping = TextureMapping();
			};
			PresetSurface preset;
			BuildPresetSurface(*this, graph, material, surface.IsValid(), preset) iferr_return;
			layerSurface = preset.surface;
			layerAlpha = preset.alpha;
			settings = std::move(preset.settings);   // the topmost layer's count
			displace(preset.displacement, material);
			if (preset.volume.IsValid())
				volume = preset.volume;
		}
		else
		{
			// A Redshift material is read from its Standard Material node; any other node
			// material, as Cinema 4D describes it to other programs.
			// A material of Cycles nodes goes to Blender as it is; an Octane material (0.4.0) channel by channel.
			// The texture tag's placement is read for classic, Redshift and Octane materials (since 0.3.0:
			// Redshift's Texture node and the nodes that read UV coordinates take it, GetCurrentProjection; Octane's
			// Image Texture and Cinema 4D shaders in its channels too).
			NodeOutput layerDisplacement;
			CyclesMaterialSettings layerSettings;
			NodeOutput layerInside;   // a volume wired into its Material Output: inside the mesh, as in Blender (0.4.0)
			maxon::Bool described = BuildCyclesNodeSurface(*this, graph, material, layerSurface, layerDisplacement, layerSettings, nullptr, nullptr,
				&layerInside) iferr_return;
			if (described)
				settings = std::move(layerSettings);   // the topmost layer's count
			if (described)
				displace(layerDisplacement, material);
			if (described && layerInside.IsValid())
				volume = layerInside;
			if (described && !layerSurface.IsValid())
			{
				// Only a displacement is wired in: the surface shows nothing.
				const maxon::Int transparent = graph.Add("ShaderNodeBsdfTransparent") iferr_return;
				layerSurface = NodeOutput { transparent, "BSDF"_s };
			}
			if (!described)
			{
				// The texture tag's mapping, for the Redshift translation while it writes this layer (GetCurrentMapping).
				_currentMapping = layers[i].mapping;
				_projected = false;
				finally
				{
					_currentMapping = TextureMapping();
					_projected = false;
				};
				// (A Redshift material's displacement, 0.4.0: its Displacement node at the Output.)
				described = BuildRedshiftSurface(*this, graph, material, layerSurface, &layerDisplacement) iferr_return;
				if (!described)
				{
					// The legacy "RS Shader Graph" (0.3.0): its Xpresso graph read as a Redshift node graph.
					described = BuildRedshiftShaderGraph(*this, graph, material, layerSurface, &layerDisplacement) iferr_return;
				}
				displace(layerDisplacement, material);
				if (!described)
				{
					// An OctaneRender material (0.4.0): its channels and the Octane shaders linked into them, on the texture tag's
					// placement as Redshift's are; its medium as the Material Output's Volume and its displacement.
					NodeOutput layerVolume;
					described = BuildOctaneSurface(*this, graph, material, layerSurface, layerVolume, layerDisplacement) iferr_return;
					if (described)
						displace(layerDisplacement, material);
					if (described && layerVolume.IsValid())
						volume = layerVolume;
				}
			}
			if (!described && !layers[i].mapping.IsPlain())
			{
				Warn(FormatString("Material \"@\": the projection, offset and tiles of its texture tag are translated for classic, Redshift and Octane materials only; "
					"this one is placed as with UVW mapping, no offset and no tiles.", material->GetName()));
			}
			if (!described)
			{
				described = BuildExchangeSurface(*this, graph, material, layerSurface) iferr_return;
			}
			if (!described)
			{
				Warn(FormatString("Material \"@\": this @ material could not be translated; a plain material of its average colour is used.",
					material->GetName(), material->GetTypeName()));
				const maxon::Int bsdf = graph.Add("ShaderNodeBsdfPrincipled") iferr_return;
				graph.SetInput(bsdf, "Base Color", material->GetAverageColor());
				graph.SetInput(bsdf, "Roughness", 0.5);
				graph.SetInput(bsdf, "Specular IOR Level", 0.5);
				layerSurface = NodeOutput { bsdf, "BSDF"_s };
			}
		}

		if (surface.IsValid() && layerAlpha.IsValid())
		{
			// The material below shows where this one's alpha is 0.
			const maxon::Int mix = graph.Add("ShaderNodeMixShader") iferr_return;
			graph.Link(layerAlpha, mix, "Fac") iferr_return;
			graph.Link(surface, mix, 1) iferr_return;
			graph.Link(layerSurface, mix, 2) iferr_return;
			surface = NodeOutput { mix, "Shader"_s };
		}
		else
		{
			surface = layerSurface;
		}
	}
	surface = Dissolve(graph, surface, _dissolve) iferr_return;
	graph.Link(surface, output, "Surface") iferr_return;
	if (displacement.IsValid())
	{
		graph.Link(displacement, output, "Displacement") iferr_return;
	}
	if (volume.IsValid())
	{
		graph.Link(volume, output, "Volume") iferr_return;
	}

	result.name = maxon::String();
	for (const MaterialLayer& layer : layers)
	{
		if (result.name.IsPopulated())
			result.name += " + "_s;
		result.name += maxon::String(layer.material->GetName());
	}
	// A material of Cycles nodes brings Blender's own material settings; otherwise a displacement moves the mesh's points,
	// and adds a bump for what lies between them.
	if (settings.names.IsEmpty() && displacement.IsValid())
	{
		settings.names.Append("displacement_method") iferr_return;
		settings.values.Append("\"BOTH\""_s) iferr_return;
	}
	result.reads.CopyFrom(_currentReads) iferr_return;
	result.announced.CopyFrom(_currentAnnounced) iferr_return;
	return maxon::OK;
}

maxon::Result<maxon::Bool> MaterialExporter::TranslateVolume(cinema::BaseMaterial* material, TranslatedMaterial& result)
{
	iferr_scope;
	const maxon::Bool cycles = IsCyclesNodeMaterial(material);
	if (!cycles && !IsRedshiftVolumeMaterial(material))
		return false;
	// The image items and warnings come while the graph is built, before the material item.
	NodeGraph& graph = result.graph;
	NodeOutput volume;
	maxon::Bool built = false;
	if (cycles)
	{
		// A material of Cycles nodes: what its graph wires into the Material Output's Volume input, with the grids read by name
		// (Attribute, Volume Info, a Principled Volume's attribute names), as Blender renders a volume object. Its Surface and
		// Displacement do nothing on a volume and are not linked.
		NodeOutput surface;
		NodeOutput displacement;
		built = BuildCyclesNodeSurface(*this, graph, material, surface, displacement, result.settings, nullptr, &volume) iferr_return;
		_currentReads.Reset();   // the grids it reads are the volume's own, not data sent with what wears it
		_currentAnnounced.Reset();
		if (built && !volume.IsValid())
		{
			built = false;
			Warn(FormatString("Material \"@\": nothing is wired into the Volume input of its Material Output for @; a volume that wears it is shaded with its own "
				"defaults (or a Cycles Object tag's Volume tab).", material->GetName(), _eevee ? "Eevee"_s : "Cycles"_s));
		}
	}
	else
	{
		built = BuildRedshiftVolume(*this, graph, material, volume) iferr_return;
	}
	if (!built)
		return false;
	const maxon::Int output = graph.Add("ShaderNodeOutputMaterial") iferr_return;
	graph.Link(volume, output, "Volume") iferr_return;
	result.name = maxon::String(material->GetName());
	return true;
}

void MaterialExporter::Warn(const maxon::String& message)
{
	_writer.Warn(message);
}

maxon::Result<void> MaterialExporter::TakeIds(MaterialIdTable& table)
{
	iferr_scope;
	table.ids = std::move(_materials);
	table.reads = std::move(_reads);
	table.hasDefault = _defaultId.IsPopulated();
	_materials.Reset();
	_reads.Reset();
	return maxon::OK;
}

maxon::Result<maxon::String> MaterialExporter::GetMaterialId(cinema::BaseMaterial* material)
{
	iferr_scope;

	maxon::BaseArray<MaterialLayer> layers;
	if (material)
	{
		MaterialLayer layer;
		layer.material = material;
		layers.Append(layer) iferr_return;
	}
	return GetMaterialId(layers);
}

// The key a dissolve adds to a material's (GetMaterialId with a dissolve): empty at 1.
static maxon::String DissolveKey(maxon::Float64 dissolve)
{
	return dissolve < 1.0 ? FormatString("dissolve:@;", maxon::String::FloatToString(maxon::Max(dissolve, 0.0), -1, 9)) : maxon::String();
}

maxon::Result<NodeOutput> MaterialExporter::Dissolve(NodeGraph& graph, const NodeOutput& surface, maxon::Float64 dissolve)
{
	iferr_scope;
	if (dissolve >= 1.0 || !surface.IsValid())
		return surface;
	const maxon::Int transparent = graph.Add("ShaderNodeBsdfTransparent") iferr_return;
	const maxon::Int mix = graph.Add("ShaderNodeMixShader") iferr_return;
	graph.SetInput(mix, "Fac", maxon::Max(dissolve, 0.0));
	graph.Link(NodeOutput { transparent, "BSDF"_s }, mix, 1) iferr_return;
	graph.Link(surface, mix, 2) iferr_return;
	return NodeOutput { mix, "Shader"_s };
}

maxon::Result<maxon::String> MaterialExporter::GetDisplayColorMaterialId(const cinema::Vector& color, maxon::Float64 dissolve)
{
	iferr_scope;
	const maxon::String key = FormatString("display:@,@,@", maxon::String::FloatToString(color.x, -1, 9), maxon::String::FloatToString(color.y, -1, 9),
		maxon::String::FloatToString(color.z, -1, 9)) + DissolveKey(dissolve);
	if (_known)
	{
		// Only what an earlier export wrote (SetKnownIds).
		const auto* const known = _known->ids.Find(key);
		_unknown = _unknown || !known;
		return known ? known->GetValue() : maxon::String();
	}
	if (const auto* const known = _materials.Find(key))
		return known->GetValue();
	const maxon::String id = FormatString("material_display_@", _materials.GetCount());
	_materials.Insert(key, id) iferr_return;
	// As the default material (GetMaterialId with no layers), in another colour.
	WritePlainMaterial(id, _colors.Input(color), _redshiftScene ? 0.0 : 0.5, dissolve) iferr_return;
	return id;
}

maxon::Result<maxon::String> MaterialExporter::GetEmissionMaterialId(const cinema::Vector& radiance)
{
	iferr_scope;
	const maxon::String key = FormatString("emission:@,@,@", maxon::String::FloatToString(radiance.x, -1, 9), maxon::String::FloatToString(radiance.y, -1, 9),
		maxon::String::FloatToString(radiance.z, -1, 9));
	if (_known)
	{
		// Only what an earlier export wrote (SetKnownIds).
		const auto* const known = _known->ids.Find(key);
		_unknown = _unknown || !known;
		return known ? known->GetValue() : maxon::String();
	}
	if (const auto* const known = _materials.Find(key))
		return known->GetValue();
	const maxon::String id = FormatString("material_emission_@", _materials.GetCount());
	_materials.Insert(key, id) iferr_return;
	NodeGraph graph;
	const maxon::Int emission = graph.Add("ShaderNodeEmission") iferr_return;
	const maxon::Int output = graph.Add("ShaderNodeOutputMaterial") iferr_return;
	// The colour's largest channel as the strength, so that the colour stays within 0 to 1.
	const maxon::Float64 strength = maxon::Max(maxon::Max(radiance.x, radiance.y), maxon::Max(radiance.z, 0.0));
	graph.SetInput(emission, "Color", strength > 0.0 ? radiance / strength : cinema::Vector(0.0));
	graph.SetInput(emission, "Strength", strength);
	graph.Link(NodeOutput { emission, "Emission"_s }, output, "Surface") iferr_return;
	JsonWriter& json = _writer.BeginItem("material", id);
	graph.Write(json);
	_writer.EndItem();
	return id;
}

maxon::Result<maxon::String> MaterialExporter::GetVolumeMaterialId(cinema::BaseMaterial* material)
{
	iferr_scope;
	const maxon::Bool cycles = IsCyclesNodeMaterial(material);
	if (!cycles && !IsRedshiftVolumeMaterial(material))
		return maxon::String();
	const maxon::String key = FormatString("volume:@", maxon::String::HexToString(maxon::UInt64(reinterpret_cast<maxon::UInt>(material)), false));
	if (_known)
	{
		// Only what an earlier export wrote (SetKnownIds).
		const auto* const known = _known->ids.Find(key);
		_unknown = _unknown || !known;
		return known ? known->GetValue() : maxon::String();
	}
	if (const auto* const known = _materials.Find(key))
		return known->GetValue();
	// The image items and warnings come while the graph is built, before the material item. Blender's settings of the material
	// (Volume Sampling, Interpolation, Step Rate, ...) come from its Material Output.
	TranslatedMaterial translated;
	const maxon::Bool built = TranslateVolume(material, translated) iferr_return;
	maxon::String id;
	if (built)
	{
		id = FormatString("material_volume_@", _materials.GetCount());
		WriteTranslated(translated, id);
	}
	// A material that could not be translated is remembered too (an empty id), so that it is said once.
	_materials.Insert(key, id) iferr_return;
	return id;
}

maxon::Result<maxon::String> MaterialExporter::GetMaterialId(const maxon::BaseArray<MaterialLayer>& layers)
{
	iferr_scope;

	if (layers.IsEmpty())
	{
		if (_known)
		{
			_unknown = _unknown || !_known->hasDefault;
			return _known->hasDefault ? "material_default"_s : maxon::String();
		}
		if (_defaultId.IsEmpty())
		{
			// What Cinema 4D renders for an object without a material: its 80 % grey, which is
			// 0.604 in linear light, with a soft highlight. Cinema 4D 2024 takes the grey as it
			// stands in an OCIO document (sdk_compat.h).
			_defaultId = "material_default"_s;
			WritePlainMaterial(_defaultId, cinema::Vector(_colors.IsOcio() ? DEFAULT_GREY_OCIO : 0.604), _redshiftScene ? 0.0 : 0.5) iferr_return;
		}
		return _defaultId;
	}

	maxon::String key;
	for (const MaterialLayer& layer : layers)
		key += FormatString("@:@;", maxon::String::HexToString(maxon::UInt64(reinterpret_cast<maxon::UInt>(layer.material)), false), layer.mapping.GetKey());
	if (_known)
	{
		// Only what an earlier export wrote (SetKnownIds).
		const auto* const known = _known->ids.Find(key);
		_unknown = _unknown || !known;
		return known ? known->GetValue() : maxon::String();
	}
	if (const auto* const known = _materials.Find(key))
		return known->GetValue();

	const maxon::String id = FormatString("material_@", _materials.GetCount());
	_materials.Insert(key, id) iferr_return;
	// (Materials are written one after the other, never one inside another: a list of its own suffices.)
	_currentReads.Reset();
	WriteLayers(layers, id) iferr_return;
	if (!_currentReads.IsEmpty())
	{
		_reads.Insert(id, std::move(_currentReads)) iferr_return;
		_currentReads.Reset();
	}
	return id;
}

maxon::Result<maxon::String> MaterialExporter::GetMaterialId(const maxon::BaseArray<MaterialLayer>& layers, maxon::Float64 dissolve)
{
	iferr_scope;
	if (dissolve >= 1.0)
		return GetMaterialId(layers);
	// The key of the stack as GetMaterialId(layers) makes it ("default" for none), and the dissolve.
	maxon::String key = layers.IsEmpty() ? "default;"_s : maxon::String();
	for (const MaterialLayer& layer : layers)
		key += FormatString("@:@;", maxon::String::HexToString(maxon::UInt64(reinterpret_cast<maxon::UInt>(layer.material)), false), layer.mapping.GetKey());
	key += DissolveKey(dissolve);
	if (_known)
	{
		const auto* const known = _known->ids.Find(key);
		_unknown = _unknown || !known;
		return known ? known->GetValue() : maxon::String();
	}
	if (const auto* const known = _materials.Find(key))
		return known->GetValue();
	const maxon::String id = FormatString("material_@", _materials.GetCount());
	_materials.Insert(key, id) iferr_return;
	if (layers.IsEmpty())
	{
		// The default material (GetMaterialId with no layers), dissolved.
		WritePlainMaterial(id, cinema::Vector(_colors.IsOcio() ? DEFAULT_GREY_OCIO : 0.604), _redshiftScene ? 0.0 : 0.5, dissolve) iferr_return;
		return id;
	}
	// Translate() mixes the stack's surface with the Transparent BSDF before it links it to the output.
	_dissolve = dissolve;
	finally
	{
		_dissolve = 1.0;
	};
	_currentReads.Reset();
	WriteLayers(layers, id) iferr_return;
	if (!_currentReads.IsEmpty())
	{
		_reads.Insert(id, std::move(_currentReads)) iferr_return;
		_currentReads.Reset();
	}
	return id;
}

void MaterialExporter::UseAttribute(const maxon::String& name, maxon::Bool announce)
{
	if (name.IsEmpty())
		return;
	if (announce && !_announced.Contains(name))
	{
		_announced.Append(name) iferr_ignore("Out of memory: a missing attribute is not named.");
	}
	if (announce && !_currentAnnounced.Contains(name))
	{
		_currentAnnounced.Append(name) iferr_ignore("Out of memory: a conversion does not keep the announcement (TranslatedMaterial).");
	}
	if (_currentReads.Contains(name))
		return;
	_currentReads.Append(name) iferr_ignore("Out of memory: the attribute is not sent, and reads as 0.");
}

void MaterialExporter::UseObjectKeys()
{
	UseAttribute(maxon::String(OBJECT_NAME_KEY));
	UseAttribute(maxon::String(OBJECT_ID_KEY));
}

const maxon::BaseArray<maxon::String>* MaterialExporter::GetReads(const maxon::String& materialId) const
{
	const auto* const entry = (_known ? _known->reads : _reads).Find(materialId);
	return entry ? &entry->GetValue() : nullptr;
}

maxon::Result<maxon::String> MaterialExporter::UseObject(const cinema::BaseMaterial* material, const maxon::Uuid& link)
{
	iferr_scope;
	// Through the material's own link, in the document the material is in: for a final frame the render's
	// copy, whose objects the link finds as it finds them in the original (docs/reference/c4d-sdk.md, "A node
	// port that links an object of the scene"). An object of another document is none.
	cinema::BaseObject* const object = FindLinkedObject(material, link) iferr_return;
	if (!object || object->GetDocument() != _doc)
		return maxon::String();
	for (const NamedObject& named : _namedObjects)
	{
		if (named.object == object)
			return named.id;
	}
	NamedObject named;
	named.object = object;
	named.id = NamedObjectId(object);
	_namedObjects.Append(named) iferr_return;
	return named.id;
}

} // namespace cyclesrender
