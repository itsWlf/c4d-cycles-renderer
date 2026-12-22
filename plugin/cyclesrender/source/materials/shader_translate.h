// SPDX-License-Identifier: Apache-2.0
// Turns a Cinema 4D shader (what sits in a material channel's Texture field) into Blender nodes. The class is
// implemented in five files: shader_translate.cpp (the ways and the plain shaders), shader_blend.cpp (the blend modes),
// shader_layer.cpp (the Layer shader), shader_lighting.cpp (Cel, Lumas, Ambient Occlusion) and shader_noise.cpp (the
// Noise as a look-alike). Used by the classic material (material_export.cpp) and by every translator that meets a
// Cinema 4D shader in a channel.

#ifndef CYCLESRENDER_SHADER_TRANSLATE_H__
#define CYCLESRENDER_SHADER_TRANSLATE_H__

#include "c4d.h"
#include "lib_layershader.h"

#include "node_graph.h"

namespace cyclesrender
{

class MaterialExporter;

/// The amount from which the blend mode Levr counts as full strength, the only one it is translated at (shader_blend.cpp).
static constexpr maxon::Float64 LEVR_FULL_AMOUNT = 0.999;

//----------------------------------------------------------------------------------------
/// True when the setting @p id of @p node is another than on @p fresh, a node of the same type as Cinema 4D makes it:
/// for a line in the console about a setting that is not translated, which is to come only when the user changed it.
/// False without @p fresh (out of memory: the line is then left out).
//----------------------------------------------------------------------------------------
maxon::Bool DiffersFromNew(const cinema::BaseList2D* node, const cinema::BaseList2D* fresh, maxon::Int32 id);

//----------------------------------------------------------------------------------------
/// Three ways, tried in this order:
///
/// 1. Native: shaders with an exact counterpart become nodes: bitmap, colour, checkerboard,
///    gradient (along U or V), colorizer, fresnel, falloff, fusion and layer (every blend mode but Alpha Mask,
///    each measured against the Standard renderer: shader_blend.cpp), vertex map, MoGraph colour. They stay
///    sharp at any distance and cost nothing when they change. And as look-alikes, each said in the console:
///    Cel and Lumas (shader_lighting.cpp), and the Noise in Texture, Object and World space (shader_noise.cpp).
/// 2. Baked: any other shader that depends only on the UV coordinates (filter, tiles,
///    the gradient's other types, ...) is rendered by Cinema 4D into a texture, once, and
///    again only when it changes (MaterialExporter::GetBakedImageId).
/// 3. Neither: the caller falls back to the channel's plain value, and the user is told.
///
/// The ways are tried per shader of a tree, not per channel: a Fusion, Layer or Colorizer
/// stays nodes, and only the shader inside it that has no counterpart is baked, where it stands.
/// A translator that cannot do what a shader's settings ask returns an invalid output; what it built
/// is taken away again and way 2 is tried for that shader, with everything inside it (the nodes and links are taken
/// away; an image item written and a line said for the attempt stay). Add shaders in Native().
///
/// One translator serves one material's graph, on the thread of the export.
//----------------------------------------------------------------------------------------
class ShaderTranslator
{
public:
	/// @param[in] exporter      Gives the document, its colours, the image items and the console; must outlive this.
	/// @param[in] graph         The nodes are added here; must outlive this.
	/// @param[in] materialName  For the console's lines.
	ShaderTranslator(MaterialExporter& exporter, NodeGraph& graph, const maxon::String& materialName)
		: _exporter(exporter), _graph(graph), _materialName(materialName) { }

	/// Where textures are looked up: an output giving UV coordinates in Blender's convention.
	/// Invalid (the default): the mesh's render UV set.
	/// @param[in] box   The output is a point in a unit cube instead, and images are put on the
	///                  cube's six sides (Cinema 4D's cubic projection).
	/// @param[in] clip  Images are not repeated outside the UV square (the tag's "Tile" is off).
	/// @param[in] tiled The coordinates run past 0..1 because the tag has tiles or an offset (a gradient's line in the
	///                  console asks for it).
	void SetCoordinates(const NodeOutput& uv, maxon::Bool box = false, maxon::Bool clip = false, maxon::Bool tiled = false)
	{
		_uv = uv;
		_box = box;
		_clip = clip;
		_tiled = tiled;
	}
	/// SetCoordinates()'s output; invalid for the mesh's UV map.
	const NodeOutput& GetCoordinates() const { return _uv; }
	/// SetCoordinates()'s @p box and @p clip.
	maxon::Bool IsBoxMapped() const { return _box; }
	maxon::Bool IsClipped() const { return _clip; }

	/// The axes of the texture tag the material sits on, in the object's space (TextureMapping::ml), for a tag with a
	/// projection other than UVW: a Noise shader in Texture space lies in them (shader_noise.cpp). Not set: the object's
	/// own axes, which is what a tag with its coordinates as made gives.
	void SetTextureAxes(const cinema::Matrix& axes)
	{
		_textureAxes = axes;
		_hasTextureAxes = true;
	}

	/// The shader's colour. Invalid when @p shader is null or could not be translated; in the
	/// second case a warning naming @p channel has been issued.
	/// @param[in] colorData  False for data such as heights and masks: files are read without colour conversion.
	maxon::Result<NodeOutput> Translate(cinema::BaseShader* shader, maxon::Bool colorData, const maxon::Char* channel);

	/// True for a bitmap shader whose file can be used as it is: no exposure, gamma, black or white point set, which change
	/// the pixels (baking applies them exactly).
	static maxon::Bool IsPlainBitmap(cinema::BaseShader* shader);

	/// The alpha channel of a bitmap shader's file. Invalid for anything else.
	maxon::Result<NodeOutput> ImageAlpha(cinema::BaseShader* shader);

	/// True when the shader and everything it reads depend only on the UV coordinates.
	static maxon::Bool CanBake(cinema::BaseShader* shader);
	/// True for a Noise shader that Translate() makes a look-alike in its space (Texture, Object or World, and a type
	/// that has one; shader_noise.cpp) instead of a baked picture.
	static maxon::Bool IsNoiseLookAlike(cinema::BaseShader* shader);

private:
	/// Way 1: @p shader as nodes, by its type; invalid for a type without a translator and for settings its translator
	/// cannot follow (what it added to the graph is then the caller's to take away, Any()).
	maxon::Result<NodeOutput> Native(cinema::BaseShader* shader, maxon::Bool colorData);
	/// Ways 1 and 2 for one shader of a tree: Native(), else the shader baked (CanBake). Invalid for nullptr and when
	/// neither works; says nothing itself (Translate() does, for the channel).
	maxon::Result<NodeOutput> Any(cinema::BaseShader* shader, maxon::Bool colorData);
	/// An Image Texture node of the image item @p imageId at the coordinates of SetCoordinates(), and its output
	/// @p output ("Color" or "Alpha"). @p closest: no interpolation between texels.
	maxon::Result<NodeOutput> Image(const maxon::String& imageId, maxon::Bool closest, const maxon::Char* output);

	/// The translators of Native(), one per shader type; each returns an invalid output for what it cannot follow.
	maxon::Result<NodeOutput> Bitmap(cinema::BaseShader* shader, maxon::Bool colorData);
	maxon::Result<NodeOutput> PlainColor(cinema::BaseShader* shader);
	maxon::Result<NodeOutput> Checkerboard(cinema::BaseShader* shader);
	maxon::Result<NodeOutput> GradientShader(cinema::BaseShader* shader);
	maxon::Result<NodeOutput> Colorizer(cinema::BaseShader* shader, maxon::Bool colorData);
	maxon::Result<NodeOutput> Fresnel(cinema::BaseShader* shader);
	maxon::Result<NodeOutput> FalloffShader(cinema::BaseShader* shader);
	/// The shaders that read the lighting and the surroundings (shader_lighting.cpp).
	maxon::Result<NodeOutput> Cel(cinema::BaseShader* shader);
	maxon::Result<NodeOutput> Lumas(cinema::BaseShader* shader);
	maxon::Result<NodeOutput> AmbientOcclusion(cinema::BaseShader* shader);
	/// How much the document's lights light the shaded point: for the Cel shader (@p cel) the largest of
	/// max(0, N . L) over the lights, whatever their brightness, as one number; else the sum of their
	/// brightness and colour times max(0, N . L), as a colour. With @p shadows in Eevee: from a Diffuse BSDF
	/// through Shader to RGB, the lights' shadows included; otherwise (and always in Cycles, which has no
	/// Shader to RGB) from the lights' directions, without shadows.
	maxon::Result<NodeOutput> LightTerm(maxon::Bool cel, maxon::Bool shadows);
	/// The Noise shader in Texture, Object or World space as a look-alike (shader_noise.cpp; 0.4.0); invalid in the
	/// other spaces and for a type without a look-alike (then it is baked).
	maxon::Result<NodeOutput> NoiseShader(cinema::BaseShader* shader);
	/// The point the Noise shader reads in @p space (SLA_NOISE_SPACE_...), in Cinema 4D's document units along Cinema 4D's
	/// axes, times @p frequency and moved by @p shift per axis, as a vector for Blender's textures.
	maxon::Result<NodeOutput> NoisePoint(maxon::Int32 space, const cinema::Vector& frequency, const cinema::Vector& shift);
	/// The Fusion shader: its base and blend channels (each as nodes or baked by itself) through Blend(), with its mask.
	maxon::Result<NodeOutput> Fusion(cinema::BaseShader* shader, maxon::Bool colorData);
	/// The Layer shader as nodes (shader_layer.cpp): its shader layers with their blend modes, and the effect
	/// layers Brightness/Contrast, HSL, Posterize, Clamp and Clip; a layer that cannot be translated is left out
	/// and named. A stack that can be baked and holds a layer that is not translated is baked whole instead.
	maxon::Result<NodeOutput> Layer(cinema::BaseShader* shader, maxon::Bool colorData);
	/// An effect layer applied to @p below; invalid when it is not translated (@p what says why).
	maxon::Result<NodeOutput> EffectLayer(cinema::LayerShaderLayer* layer, const NodeOutput& below, maxon::String& what);
	/// Names a layer of a Layer shader that is left out.
	void NoteLayer(const maxon::String& what);
	/// The Vertex Map shader and the MoGraph Color shader: an Attribute node reading the mesh's or the clone's data by name.
	maxon::Result<NodeOutput> MeshAttribute(cinema::BaseShader* shader);

	/// A Color Ramp node set up like the gradient in parameter @p id, fed by @p factor.
	/// Invalid when the gradient uses something a Color Ramp does not have.
	maxon::Result<NodeOutput> Ramp(cinema::BaseShader* shader, maxon::Int32 id, const NodeOutput& factor);
	/// One of U and V of the texture coordinates as a number, in Blender's convention (V = 0 at the bottom).
	maxon::Result<NodeOutput> Coordinate(maxon::Bool v);
	/// Mixes @p top over @p bottom (black when invalid) with one of the Layer shader's blend modes (the Fusion
	/// shader's are the same, FusionBlendMode), as the Standard renderer computes it, by @p amount times
	/// @p mask when that is valid (shader_blend.cpp). Invalid for Alpha Mask and for Levr below an amount of 1.
	maxon::Result<NodeOutput> Blend(maxon::Int32 layerBlendMode, const NodeOutput& bottom, const NodeOutput& top, maxon::Float64 amount, const NodeOutput& mask);
	/// A Mix node in colour mode: @p blendType (Blender's) of @p a (black when invalid) and @p b, by
	/// @p factor or, when that is invalid, by @p amount; @p clampResult holds the result to 0..1.
	maxon::Result<NodeOutput> MixColors(const maxon::Char* blendType, const NodeOutput& a, const NodeOutput& b, const NodeOutput& factor,
		maxon::Float64 amount, maxon::Bool clampResult = false);
	/// The blend modes Blender has no Mix node for, at full strength: Soft Light, Saturation, Luminance, Levr,
	/// Dodge, Burn, Darken, Lighten.
	maxon::Result<NodeOutput> SoftLight(const NodeOutput& a, const NodeOutput& b);
	maxon::Result<NodeOutput> HslMix(const NodeOutput& a, const NodeOutput& b, maxon::Bool lightness);
	maxon::Result<NodeOutput> Levr(const NodeOutput& a, const NodeOutput& b);
	/// Dodge and Burn: @p a with its HSL lightness screened or burnt by @p b's.
	maxon::Result<NodeOutput> HslLightness(const NodeOutput& a, const NodeOutput& b, maxon::Bool dodge);
	/// Darken and Lighten: the whole colour whose mean is lower (@p darker) or higher.
	maxon::Result<NodeOutput> ByMean(const NodeOutput& a, const NodeOutput& b, maxon::Bool darker);
	/// A colour output of black.
	maxon::Result<NodeOutput> Black();
	/// 1 - @p color, per channel.
	maxon::Result<NodeOutput> Invert(const NodeOutput& color);
	/// The mean of @p color's three channels as a number: what Cinema 4D's shaders take where they need one value.
	maxon::Result<NodeOutput> Brightness(const NodeOutput& color);

	MaterialExporter& _exporter;
	NodeGraph& _graph;
	maxon::String _materialName;
	const maxon::Char* _channel = "";      ///< the channel being translated (Translate), for the console's lines; not owned
	NodeOutput _uv;                        ///< SetCoordinates()
	maxon::Bool _box = false;
	maxon::Bool _clip = false;
	maxon::Bool _tiled = false;
	cinema::Matrix _textureAxes;           ///< SetTextureAxes()
	maxon::Bool _hasTextureAxes = false;
};

} // namespace cyclesrender

#endif // CYCLESRENDER_SHADER_TRANSLATE_H__
