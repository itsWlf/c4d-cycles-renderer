// SPDX-License-Identifier: Apache-2.0
// Cinema 4D shaders as Blender nodes, or baked to a texture (shader_translate.h).
// To translate another shader into nodes, add a case to ShaderTranslator::Native().

#include "c4d.h"
#include "customgui_gradient.h"
#include "lib_layershader.h"
#include "xbitmap.h"
#include "xcheckerboard.h"
#include "xcolor.h"
#include "xmg_color.h"
#include "xslacolorizer.h"
#include "xslafalloff.h"
#include "xslafresnel.h"
#include "xslafusion.h"
#include "xslagradient.h"
#include "xslavertexmap.h"

#include "../scene/parameters.h"
#include "material_export.h"
#include "shader_translate.h"

namespace cyclesrender
{

// A Color Ramp holds at most this many stops.
static const maxon::Int MAX_RAMP_STOPS = 32;

// Shaders whose result depends on more than the UV coordinates: the view, the mesh, the scene.
// A tree containing one of them cannot be baked into a texture.
// (1025614 is the Subsurface Scattering shader of the channels' Effects menu, beside the old Xsss: baked, it was a grey picture
// where Cinema 4D renders the scattering, block difference 1.9, measured; it is named and left out.)
static const maxon::Int32 NOT_BAKEABLE[] = { Xfresnel, Xvertexmap, Xmgcolor, Xmgmultishader, Xfalloff, Xlumas, Xproximal, Xnormaldirection,
	Xambientocclusion, Xsss, 1025614, Xthinfilm, Xspectral, Xterrainmask, Xcel };

maxon::Bool DiffersFromNew(const cinema::BaseList2D* node, const cinema::BaseList2D* fresh, maxon::Int32 id)
{
	return node && fresh && !(GetParameterData(node, id) == GetParameterData(fresh, id));
}

maxon::Bool ShaderTranslator::CanBake(cinema::BaseShader* shader)
{
	if (!shader)
		return true;
	for (maxon::Int32 type : NOT_BAKEABLE)
	{
		if (shader->GetType() == type)
			return false;
	}
	// The shaders inside a shader are in its shader list, or below it in the hierarchy.
	for (cinema::BaseShader* first : { shader->GetFirstShader(), shader->GetDown() })
	{
		for (cinema::BaseShader* child = first; child; child = child->GetNext())
		{
			if (!CanBake(child))
				return false;
		}
	}
	return true;
}

maxon::Result<NodeOutput> ShaderTranslator::Translate(cinema::BaseShader* shader, maxon::Bool colorData, const maxon::Char* channel)
{
	iferr_scope;

	if (!shader)
		return NodeOutput();
	_channel = channel;
	// The shader's name labels the nodes made for it (a material converted to Cycles nodes, node_graph.h; never sent).
	NodeGraph::LabelScope scope(_graph, shader->GetName());
	const NodeOutput result = Any(shader, colorData) iferr_return;
	if (!result.IsValid())
	{
		_exporter.GetWriter().Warn(FormatString("Material \"@\": the @ shader in the @ channel is not translated; the channel's plain value is used.",
			_materialName, shader->GetTypeName(), channel));
	}
	return result;
}

maxon::Result<NodeOutput> ShaderTranslator::Any(cinema::BaseShader* shader, maxon::Bool colorData)
{
	iferr_scope;

	if (!shader)
		return NodeOutput();
	// Nodes first. A translation that gives up half way (a blend mode, a gradient a Color Ramp cannot hold) leaves nothing
	// behind: the shader is then baked as it stands, with everything inside it.
	const NodeGraph::Mark mark = _graph.GetMark();
	const NodeOutput native = Native(shader, colorData) iferr_return;
	if (native.IsValid())
		return native;
	_graph.Rollback(mark);
	if (!CanBake(shader))
		return NodeOutput();
	const maxon::String image = _exporter.GetBakedImageId(shader) iferr_return;
	if (image.IsEmpty())
		return NodeOutput();
	return Image(image, false, "Color");
}

maxon::Result<NodeOutput> ShaderTranslator::Native(cinema::BaseShader* shader, maxon::Bool colorData)
{
	switch (shader->GetType())
	{
		case Xbitmap: return Bitmap(shader, colorData);
		case Xcolor: return PlainColor(shader);
		case Xcheckerboard: return Checkerboard(shader);
		case Xgradient: return GradientShader(shader);
		case Xcolorizer: return Colorizer(shader, colorData);
		case Xfresnel: return Fresnel(shader);
		case Xfalloff: return FalloffShader(shader);
		case Xcel: return Cel(shader);
		case Xlumas: return Lumas(shader);
		case Xambientocclusion: return AmbientOcclusion(shader);
		case Xfusion: return Fusion(shader, colorData);
		case Xlayer: return Layer(shader, colorData);
		case Xnoise: return NoiseShader(shader);
		case Xvertexmap:
		case Xmgcolor: return MeshAttribute(shader);
		default: return NodeOutput();
	}
}

maxon::Result<NodeOutput> ShaderTranslator::Image(const maxon::String& imageId, maxon::Bool closest, const maxon::Char* output)
{
	iferr_scope;

	const maxon::Int node = _graph.Add("ShaderNodeTexImage") iferr_return;
	_graph.SetProperty(node, "image", imageId);
	if (closest)
		_graph.SetProperty(node, "interpolation", "Closest"_s);
	if (_box)
		_graph.SetProperty(node, "projection", "BOX"_s);
	if (_clip)
		_graph.SetProperty(node, "extension", "CLIP"_s);
	if (_uv.IsValid())
	{
		_graph.Link(_uv, node, "Vector") iferr_return;
	}
	return NodeOutput { node, maxon::String(output) };
}

maxon::Bool ShaderTranslator::IsPlainBitmap(cinema::BaseShader* shader)
{
	return shader && shader->GetType() == Xbitmap && GetFloatParameter(shader, BITMAPSHADER_EXPOSURE, 0.0) == 0.0 &&
		GetFloatParameter(shader, BITMAPSHADER_GAMMA, 1.0) == 1.0 && GetFloatParameter(shader, BITMAPSHADER_BLACKPOINT, 0.0) == 0.0 &&
		GetFloatParameter(shader, BITMAPSHADER_WHITEPOINT, 1.0) == 1.0;
}

maxon::Result<NodeOutput> ShaderTranslator::Bitmap(cinema::BaseShader* shader, maxon::Bool colorData)
{
	iferr_scope;

	if (!IsPlainBitmap(shader))
		return NodeOutput();
	const maxon::String image = _exporter.GetImageId(shader, colorData) iferr_return;
	if (image.IsEmpty())
		return NodeOutput();
	return Image(image, GetIntParameter(shader, BITMAPSHADER_INTERPOLATION, BITMAPSHADER_INTERPOLATION_MIP) == BITMAPSHADER_INTERPOLATION_NONE, "Color");
}

maxon::Result<NodeOutput> ShaderTranslator::PlainColor(cinema::BaseShader* shader)
{
	iferr_scope;

	const cinema::Vector color = _exporter.GetColors().Input(GetVectorParameter(shader, COLORSHADER_COLOR, cinema::Vector(1.0)) * GetFloatParameter(shader, COLORSHADER_BRIGHTNESS, 1.0));
	const maxon::Int node = _graph.Add("ShaderNodeCombineColor") iferr_return;
	_graph.SetInput(node, "Red", color.x);
	_graph.SetInput(node, "Green", color.y);
	_graph.SetInput(node, "Blue", color.z);
	return NodeOutput { node, "Color"_s };
}

maxon::Result<NodeOutput> ShaderTranslator::Checkerboard(cinema::BaseShader* shader)
{
	iferr_scope;

	// Under a cubic projection the coordinates are a point in space, and with "Tile" off nothing may show outside the one
	// copy: only an Image Texture node does either (Image()), so the pattern is baked for it.
	if (_box || _clip)
		return NodeOutput();
	// A frequency of 1 is one pair of fields, so two fields, across the UV square. Blender's
	// Checker Texture makes fields of size 1; the coordinates are scaled to fit.
	const maxon::Float64 frequencyU = GetFloatParameter(shader, CHECKERBOARDSHADER_SCALEX, 1.0);
	const maxon::Float64 frequencyV = GetFloatParameter(shader, CHECKERBOARDSHADER_SCALEY, 1.0);
	NodeOutput uv = _uv;
	if (!uv.IsValid())
	{
		const maxon::Int coordinates = _graph.Add("ShaderNodeTexCoord") iferr_return;
		uv = NodeOutput { coordinates, "UV"_s };
	}
	// Cinema 4D counts the fields from the top of the UV square, Blender from the bottom:
	// V is turned over (1 - V) before it is scaled.
	const maxon::Int scale = _graph.Add("ShaderNodeVectorMath") iferr_return;
	_graph.SetProperty(scale, "operation", "MULTIPLY_ADD"_s);
	_graph.Link(uv, scale, "Vector") iferr_return;
	_graph.SetInput(scale, "Vector_001", cinema::Vector(2.0 * frequencyU, -2.0 * frequencyV, 1.0));
	_graph.SetInput(scale, "Vector_002", cinema::Vector(0.0, 2.0 * frequencyV, 0.0));
	const maxon::Int checker = _graph.Add("ShaderNodeTexChecker") iferr_return;
	_graph.Link(NodeOutput { scale, "Vector"_s }, checker, "Vector") iferr_return;
	_graph.SetInput(checker, "Scale", 1.0);
	// Measured: the field at the top left shows Cinema 4D's first colour, and Blender's second.
	const DocumentColors& colors = _exporter.GetColors();
	_graph.SetInput(checker, "Color2", colors.Input(GetVectorParameter(shader, CHECKERBOARDSHADER_COLOR1, cinema::Vector(0.0))));
	_graph.SetInput(checker, "Color1", colors.Input(GetVectorParameter(shader, CHECKERBOARDSHADER_COLOR2, cinema::Vector(1.0))));
	return NodeOutput { checker, "Color"_s };
}

maxon::Result<NodeOutput> ShaderTranslator::ImageAlpha(cinema::BaseShader* shader)
{
	iferr_scope;

	if (!shader || shader->GetType() != Xbitmap)
		return NodeOutput();
	const maxon::String image = _exporter.GetImageId(shader, false) iferr_return;
	if (image.IsEmpty())
		return NodeOutput();
	return Image(image, false, "Alpha");
}

maxon::Result<NodeOutput> ShaderTranslator::MeshAttribute(cinema::BaseShader* shader)
{
	iferr_scope;

	// Data of the mesh, found by name: the mesh exporter names vertex maps and vertex colours
	// after their tags.
	if (shader->GetType() == Xvertexmap)
	{
		const cinema::GeData link = GetParameterData(shader, SLA_DIRTY_VMAP_OBJECT);
		const cinema::BaseList2D* const tag = link.GetLink(_exporter.GetDocument());
		if (!tag || !(tag->IsInstanceOf(Tvertexmap) || tag->IsInstanceOf(Tvertexcolor)))
			return NodeOutput();
		const maxon::Int node = _graph.Add("ShaderNodeAttribute") iferr_return;
		_graph.SetProperty(node, "attribute_type", "GEOMETRY"_s);
		_graph.SetProperty(node, "attribute_name", maxon::String(tag->GetName()));
		const NodeOutput value { node, "Color"_s };
		if (GetBoolParameter(shader, SLA_DIRTY_VMAP_INVERT, false))
			return Invert(value);
		return value;
	}
	// The colour MoGraph gives each clone. Clones are sent as instancers carrying it.
	if (GetIntParameter(shader, MGCOLORSHADER_MODE, MGCOLORSHADER_MODE_COLOR) != MGCOLORSHADER_MODE_COLOR)
		return NodeOutput();
	const maxon::Int node = _graph.Add("ShaderNodeAttribute") iferr_return;
	_graph.SetProperty(node, "attribute_type", "INSTANCER"_s);
	_graph.SetProperty(node, "attribute_name", "mograph_color"_s);
	return NodeOutput { node, "Color"_s };
}

maxon::Result<NodeOutput> ShaderTranslator::Invert(const NodeOutput& color)
{
	iferr_scope;

	const maxon::Int invert = _graph.Add("ShaderNodeInvert") iferr_return;
	_graph.SetInput(invert, "Fac", 1.0);
	_graph.Link(color, invert, "Color") iferr_return;
	return NodeOutput { invert, "Color"_s };
}

maxon::Result<NodeOutput> ShaderTranslator::Brightness(const NodeOutput& color)
{
	iferr_scope;

	// Cinema 4D's shaders weigh the three channels equally when they need one number.
	const maxon::Int separate = _graph.Add("ShaderNodeSeparateColor") iferr_return;
	_graph.Link(color, separate, "Color") iferr_return;
	const maxon::Int sum = _graph.Add("ShaderNodeMath") iferr_return;
	_graph.SetProperty(sum, "operation", "ADD"_s);
	_graph.Link(NodeOutput { separate, "Red"_s }, sum, "Value") iferr_return;
	_graph.Link(NodeOutput { separate, "Green"_s }, sum, "Value_001") iferr_return;
	const maxon::Int mean = _graph.Add("ShaderNodeMath") iferr_return;
	_graph.SetProperty(mean, "operation", "MULTIPLY_ADD"_s);
	_graph.Link(NodeOutput { separate, "Blue"_s }, mean, "Value") iferr_return;
	_graph.SetInput(mean, "Value_001", 1.0 / 3.0);
	const maxon::Int scaled = _graph.Add("ShaderNodeMath") iferr_return;
	_graph.SetProperty(scaled, "operation", "MULTIPLY"_s);
	_graph.Link(NodeOutput { sum, "Value"_s }, scaled, "Value") iferr_return;
	_graph.SetInput(scaled, "Value_001", 1.0 / 3.0);
	_graph.Link(NodeOutput { scaled, "Value"_s }, mean, "Value_002") iferr_return;
	return NodeOutput { mean, "Value"_s };
}

maxon::Result<NodeOutput> ShaderTranslator::Coordinate(maxon::Bool v)
{
	iferr_scope;

	NodeOutput uv = _uv;
	if (!uv.IsValid())
	{
		const maxon::Int coordinates = _graph.Add("ShaderNodeTexCoord") iferr_return;
		uv = NodeOutput { coordinates, "UV"_s };
	}
	const maxon::Int separate = _graph.Add("ShaderNodeSeparateXYZ") iferr_return;
	_graph.Link(uv, separate, "Vector") iferr_return;
	// Measured against the Standard renderer: the gradient along V starts at the bottom of the
	// UV square, which is where Blender's V starts too.
	return NodeOutput { separate, v ? "Y"_s : "X"_s };
}

maxon::Result<NodeOutput> ShaderTranslator::Ramp(cinema::BaseShader* shader, maxon::Int32 id, const NodeOutput& factor)
{
	iferr_scope;

	const cinema::GeData data = GetParameterData(shader, id);
	const cinema::Gradient* const gradient = static_cast<const cinema::Gradient*>(data.GetCustomDataTypeI(CUSTOMDATATYPE_GRADIENT));
	if (!gradient)
		return NodeOutput();
	const maxon::Int32 count = gradient->GetKnotCount();
	if (count < 1 || count > MAX_RAMP_STOPS)
		return NodeOutput();

	// A Color Ramp has one interpolation for all its stops and no bias between them (a knot's bias: below).
	maxon::BaseArray<maxon::GradientKnot> knots;
	for (maxon::Int32 i = 0; i < count; ++i)
	{
		const maxon::GradientKnot knot = gradient->GetKnot(i);
		if (knot.interpolation != gradient->GetKnot(0).interpolation)
			return NodeOutput();
		knots.Append(knot) iferr_return;
	}
	const maxon::Char* interpolation = nullptr;
	switch (knots[0].interpolation)
	{
		case maxon::GRADIENT_INTERPOLATION_TYPE::LINEARKNOT: interpolation = "LINEAR"; break;
		case maxon::GRADIENT_INTERPOLATION_TYPE::SMOOTHKNOT: interpolation = "EASE"; break;
		case maxon::GRADIENT_INTERPOLATION_TYPE::NONE: interpolation = "CONSTANT"; break;
		default: return NodeOutput();
	}
	// By position; knots at one position keep their order.
	for (maxon::Int i = 1; i < knots.GetCount(); ++i)
	{
		for (maxon::Int k = i; k > 0 && knots[k].pos < knots[k - 1].pos; --k)
			std::swap(knots[k], knots[k - 1]);
	}

	JsonWriter ramp;
	ramp.BeginObject();
	ramp.String("interpolation", maxon::String(interpolation));
	ramp.BeginArray("elements");
	maxon::Int stops = 0;
	for (maxon::Int i = 0; i < knots.GetCount(); ++i)
	{
		const maxon::GradientKnot& knot = knots[i];
		// A knot is a colour parameter like any other (measured with a stepped gradient in "Basic" mode).
		const cinema::Vector color = _exporter.GetColors().Input(cinema::Vector(knot.col.r, knot.col.g, knot.col.b) * knot.brightness);
		const maxon::Float64 element[5] = { knot.pos, color.x, color.y, color.z, 1.0 };
		ramp.Floats(nullptr, element, 5);
		++stops;
		// A knot's bias is where, between it and the next knot, the colour is halfway (measured in the Standard
		// renderer: 0.75 put the half value at three quarters, and the last knot's bias does nothing; the segment
		// is stretched on both sides of it). A stop of the mean colour there is exact for linear knots and close
		// for smooth ones.
		if (i + 1 < knots.GetCount() && maxon::Abs(knot.bias - 0.5) > 1e-4 && knots[0].interpolation != maxon::GRADIENT_INTERPOLATION_TYPE::NONE)
		{
			const maxon::GradientKnot& next = knots[i + 1];
			const cinema::Vector nextColor = _exporter.GetColors().Input(cinema::Vector(next.col.r, next.col.g, next.col.b) * next.brightness);
			const cinema::Vector middle = (color + nextColor) * 0.5;
			const maxon::Float64 extra[5] = { knot.pos + maxon::Clamp01(knot.bias) * (next.pos - knot.pos), middle.x, middle.y, middle.z, 1.0 };
			ramp.Floats(nullptr, extra, 5);
			++stops;
		}
	}
	ramp.EndArray();
	if (stops > MAX_RAMP_STOPS)
		return NodeOutput();
	ramp.EndObject();

	const maxon::Int node = _graph.Add("ShaderNodeValToRGB") iferr_return;
	_graph.SetPropertyJson(node, "color_ramp", ramp.GetText());
	_graph.Link(factor, node, "Fac") iferr_return;
	return NodeOutput { node, "Color"_s };
}

maxon::Result<NodeOutput> ShaderTranslator::GradientShader(cinema::BaseShader* shader)
{
	iferr_scope;

	// Along U or V a gradient is a Color Ramp over one coordinate. The other types and
	// turbulence are baked. ("Cycle" makes no difference between 0 and 1.) A cubic projection and "Tile" off need a picture,
	// as for the Checkerboard.
	const maxon::Int32 type = GetIntParameter(shader, SLA_GRADIENT_TYPE, SLA_GRADIENT_TYPE_2D_U);
	if ((type != SLA_GRADIENT_TYPE_2D_U && type != SLA_GRADIENT_TYPE_2D_V) ||
		GetFloatParameter(shader, SLA_GRADIENT_TURBULENCE, 0.0) != 0.0 || GetFloatParameter(shader, SLA_GRADIENT_ANGLE, 0.0) != 0.0 || _box || _clip)
		return NodeOutput();
	// A Color Ramp holds its end colours outside 0..1. What Cinema 4D's gradient does there was not measured.
	if (_tiled)
	{
		_exporter.GetWriter().Warn(FormatString("Material \"@\": the Gradient shader in the @ channel lies under a texture tag with tiles or an offset; it is not repeated "
			"with the tiles, but keeps its end colours outside the first one.", _materialName, _channel));
	}
	const NodeOutput coordinate = Coordinate(type == SLA_GRADIENT_TYPE_2D_V) iferr_return;
	return Ramp(shader, SLA_GRADIENT_GRADIENT, coordinate);
}

maxon::Result<NodeOutput> ShaderTranslator::Colorizer(cinema::BaseShader* shader, maxon::Bool colorData)
{
	iferr_scope;

	cinema::BaseShader* const inputShader = GetShaderParameter(shader, SLA_COLORIZER_TEXTURE, _exporter.GetDocument());
	const maxon::Int32 input = GetIntParameter(shader, SLA_COLORIZER_INPUT, SLA_COLORIZER_INPUT_LUMINANCE);
	if (!inputShader || (input != SLA_COLORIZER_INPUT_LUMINANCE && input != SLA_COLORIZER_INPUT_RED && input != SLA_COLORIZER_INPUT_GREEN && input != SLA_COLORIZER_INPUT_BLUE))
		return NodeOutput();
	// A gradient a Color Ramp cannot hold: asked first, so that the input is not baked for nothing.
	{
		const NodeGraph::Mark mark = _graph.GetMark();
		const NodeOutput anything = Black() iferr_return;
		const NodeOutput ramp = Ramp(shader, SLA_COLORIZER_GRADIENT, anything) iferr_return;
		_graph.Rollback(mark);
		if (!ramp.IsValid())
			return NodeOutput();
	}
	// The input as nodes, or baked by itself.
	const NodeOutput color = Any(inputShader, colorData) iferr_return;
	if (!color.IsValid())
		return NodeOutput();
	NodeOutput factor;
	if (input == SLA_COLORIZER_INPUT_LUMINANCE)
	{
		factor = Brightness(color) iferr_return;
	}
	else
	{
		const maxon::Int separate = _graph.Add("ShaderNodeSeparateColor") iferr_return;
		_graph.Link(color, separate, "Color") iferr_return;
		factor = NodeOutput { separate, input == SLA_COLORIZER_INPUT_RED ? "Red"_s : (input == SLA_COLORIZER_INPUT_GREEN ? "Green"_s : "Blue"_s) };
	}
	return Ramp(shader, SLA_COLORIZER_GRADIENT, factor);
}

maxon::Result<NodeOutput> ShaderTranslator::Fresnel(cinema::BaseShader* shader)
{
	iferr_scope;

	// The gradient runs over the angle between the surface and the view: its left end where
	// the surface is seen edge-on, its right end where it faces the viewer.
	if (GetBoolParameter(shader, SLA_FRESNEL_PHY_ENABLE, false))
		return NodeOutput();
	{
		cinema::AutoAlloc<cinema::BaseShader> fresh(Xfresnel);
		if (DiffersFromNew(shader, fresh.GetPointer(), SLA_FRESNEL_RENDER))
		{
			_exporter.GetWriter().Warn(FormatString("Material \"@\": the Fresnel shader's setting \"Render\" (which sides of the surface it shades) in the @ channel is not "
				"translated; both sides show its gradient.", _materialName, _channel));
		}
	}
	const maxon::Int geometry = _graph.Add("ShaderNodeNewGeometry") iferr_return;
	const maxon::Int dot = _graph.Add("ShaderNodeVectorMath") iferr_return;
	_graph.SetProperty(dot, "operation", "DOT_PRODUCT"_s);
	_graph.Link(NodeOutput { geometry, "Normal"_s }, dot, "Vector") iferr_return;
	_graph.Link(NodeOutput { geometry, "Incoming"_s }, dot, "Vector_001") iferr_return;
	const maxon::Int facing = _graph.Add("ShaderNodeMath") iferr_return;
	_graph.SetProperty(facing, "operation", "ABSOLUTE"_s);
	_graph.Link(NodeOutput { dot, "Value"_s }, facing, "Value") iferr_return;
	return Ramp(shader, SLA_FRESNEL_GRADIENT, NodeOutput { facing, "Value"_s });
}

maxon::Result<NodeOutput> ShaderTranslator::FalloffShader(cinema::BaseShader* shader)
{
	iferr_scope;

	// Measured with the Standard renderer (docs/reference/c4d-sdk.md, "Materials and shaders", "Falloff shader": a ball
	// under a parallel camera, 116 normals per case): the gradient's position is (1 + N . V) / 2, N the surface's
	// normal and V the shader's vector made unit length, in the shader's space: World as it is, Object in the object's
	// axes (a turned ball followed its axes), Camera in the camera's (a turned camera followed it). Within 0.011 of a
	// smooth gradient's ease for a vector along an axis, 0.03 for a slanted one. "Use Bump" is not followed.
	cinema::Vector vector = GetVectorParameter(shader, SLA_FALLOFF_VECTOR, cinema::Vector(0.0, 1.0, 0.0));
	if (vector.GetLength() < 1e-9)
		return NodeOutput();
	vector.Normalize();
	const maxon::Int32 space = GetIntParameter(shader, SLA_FALLOFF_SPACE, SLA_FALLOFF_SPACE_OBJECT);
	const maxon::Int geometry = _graph.Add("ShaderNodeNewGeometry") iferr_return;
	NodeOutput normal { geometry, "Normal"_s };
	// Cinema 4D's axes x, y, z are Blender's x, z, y, in the world and an object alike. The Vector Transform node's
	// camera space is Cinema 4D's own, x right, y up, z ahead, in Cycles and Eevee alike (measured).
	cinema::Vector direction(vector.x, vector.z, vector.y);
	if (space == SLA_FALLOFF_SPACE_OBJECT || space == SLA_FALLOFF_SPACE_CAMERA)
	{
		const maxon::Int transform = _graph.Add("ShaderNodeVectorTransform") iferr_return;
		_graph.SetProperty(transform, "vector_type", "NORMAL"_s);
		_graph.SetProperty(transform, "convert_from", "WORLD"_s);
		_graph.SetProperty(transform, "convert_to", space == SLA_FALLOFF_SPACE_CAMERA ? "CAMERA"_s : "OBJECT"_s);
		_graph.Link(normal, transform, "Vector") iferr_return;
		const maxon::Int unit = _graph.Add("ShaderNodeVectorMath") iferr_return;
		_graph.SetProperty(unit, "operation", "NORMALIZE"_s);
		_graph.Link(NodeOutput { transform, "Vector"_s }, unit, "Vector") iferr_return;
		normal = NodeOutput { unit, "Vector"_s };
		if (space == SLA_FALLOFF_SPACE_CAMERA)
			direction = vector;
	}
	const maxon::Int dot = _graph.Add("ShaderNodeVectorMath") iferr_return;
	_graph.SetProperty(dot, "operation", "DOT_PRODUCT"_s);
	_graph.Link(normal, dot, "Vector") iferr_return;
	_graph.SetInput(dot, "Vector_001", direction);
	const maxon::Int position = _graph.Add("ShaderNodeMath") iferr_return;
	_graph.SetProperty(position, "operation", "MULTIPLY_ADD"_s);
	_graph.Link(NodeOutput { dot, "Value"_s }, position, "Value") iferr_return;
	_graph.SetInput(position, "Value_001", 0.5);
	_graph.SetInput(position, "Value_002", 0.5);
	return Ramp(shader, SLA_FALLOFF_GRADIENT, NodeOutput { position, "Value"_s });
}

// The Fusion shader's blend modes, in the Layer shader's numbering.
static maxon::Int32 FusionBlendMode(maxon::Int32 mode)
{
	switch (mode)
	{
		case SLA_FUSION_MODE_NORMAL: return cinema::BlendNormal;
		case SLA_FUSION_MODE_MULTIPLY: return cinema::BlendMultiply;
		case SLA_FUSION_MODE_SCREEN: return cinema::BlendScreen;
		case SLA_FUSION_MODE_DARKEN: return cinema::BlendDarken;
		case SLA_FUSION_MODE_LIGHTEN: return cinema::BlendLighten;
		case SLA_FUSION_MODE_ADD: return cinema::BlendAdd;
		case SLA_FUSION_MODE_SUBTRACT: return cinema::BlendSubtract;
		case SLA_FUSION_MODE_DIFFERENCE: return cinema::BlendDifference;
		case SLA_FUSION_MODE_EXCLUSION: return cinema::BlendExclusion;
		case SLA_FUSION_MODE_OVERLAY: return cinema::BlendOverlay;
		case SLA_FUSION_MODE_HARD_LIGHT: return cinema::BlendHardLight;
		case SLA_FUSION_MODE_SOFT_LIGHT: return cinema::BlendSoftLight;
		case SLA_FUSION_MODE_DODGE: return cinema::BlendDodge;
		case SLA_FUSION_MODE_BURN: return cinema::BlendBurn;
		case SLA_FUSION_MODE_HUE: return cinema::BlendHue;
		case SLA_FUSION_MODE_SAT: return cinema::BlendSat;
		case SLA_FUSION_MODE_COLOR: return cinema::BlendColor;
		case SLA_FUSION_MODE_LUMINANCE: return cinema::BlendLuminance;
		case SLA_FUSION_MODE_LEVR: return cinema::BlendLevr;
		default: return NOTOK;
	}
}

maxon::Result<NodeOutput> ShaderTranslator::Fusion(cinema::BaseShader* shader, maxon::Bool colorData)
{
	iferr_scope;

	cinema::BaseDocument* const doc = _exporter.GetDocument();
	cinema::BaseShader* const baseShader = GetShaderParameter(shader, SLA_FUSION_BASE_CHANNEL, doc);
	cinema::BaseShader* const blendShader = GetShaderParameter(shader, SLA_FUSION_BLEND_CHANNEL, doc);
	cinema::BaseShader* const maskShader = GetBoolParameter(shader, SLA_FUSION_USE_MASK, false) ? GetShaderParameter(shader, SLA_FUSION_MASK_CHANNEL, doc) : nullptr;
	const maxon::Int32 mode = FusionBlendMode(GetIntParameter(shader, SLA_FUSION_MODE, SLA_FUSION_MODE_NORMAL));
	const maxon::Float64 amount = GetFloatParameter(shader, SLA_FUSION_BLEND, 1.0);
	if (mode == NOTOK || !blendShader)
		return NodeOutput();
	// Levr below 100 % has no translation (Blend()): asked first, so that no channel is baked for nothing.
	if (mode == cinema::BlendLevr && amount < LEVR_FULL_AMOUNT)
		return NodeOutput();
	// Nothing of the blend channel shows at an amount of 0 without a mask (measured: every mode is the base
	// channel mixed with its result by the amount, Levr aside): the base alone, whatever the blend channel holds.
	if (amount <= 0.0 && !maskShader && mode != cinema::BlendLevr)
	{
		NodeOutput result = Any(baseShader, colorData) iferr_return;
		if (baseShader && !result.IsValid())
			return NodeOutput();
		if (!result.IsValid())
		{
			result = Black() iferr_return;
		}
		if (GetBoolParameter(shader, SLA_FUSION_INVERT_OUTPUT, false))
		{
			result = Invert(result) iferr_return;
		}
		return result;
	}
	// Each channel as nodes, or baked by itself, so that a bitmap beside a baked shader keeps its own resolution.
	const NodeOutput base = Any(baseShader, colorData) iferr_return;
	const NodeOutput blend = Any(blendShader, colorData) iferr_return;
	if (!blend.IsValid() || (baseShader && !base.IsValid()))
		return NodeOutput();
	NodeOutput mask;
	if (maskShader)
	{
		const NodeOutput maskColor = Any(maskShader, false) iferr_return;
		if (!maskColor.IsValid())
			return NodeOutput();
		mask = Brightness(maskColor) iferr_return;
		if (GetBoolParameter(shader, SLA_FUSION_INVERT_MASK, false))
		{
			const maxon::Int invert = _graph.Add("ShaderNodeMath") iferr_return;
			_graph.SetProperty(invert, "operation", "SUBTRACT"_s);
			_graph.SetInput(invert, "Value", 1.0);
			_graph.Link(mask, invert, "Value_001") iferr_return;
			mask = NodeOutput { invert, "Value"_s };
		}
	}
	NodeOutput result = Blend(mode, base, blend, amount, mask) iferr_return;
	if (result.IsValid() && GetBoolParameter(shader, SLA_FUSION_INVERT_OUTPUT, false))
	{
		result = Invert(result) iferr_return;
	}
	return result;
}

} // namespace cyclesrender
