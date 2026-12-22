// SPDX-License-Identifier: Apache-2.0
// The Octane shader walker (octane_nodes.h): Translate() and Evaluate() hand each shader to the function of its kind. Reading
// order: the walk, the values in nodes (folded where constant), then the kinds of this file: values, arithmetic, comparison,
// the channel nodes, random colour, references and reroutes, Cinema 4D's shaders. Add a kind in Evaluate() and in the file of
// its group (octane_nodes.h says which); the measurements behind each are in docs/reference/c4d-sdk.md, "Octane".

#include "c4d.h"

#include "../scene/octane_ids.h"
#include "../scene/parameters.h"
#include "material_export.h"
#include "octane_nodes.h"
#include "shader_translate.h"

namespace cyclesrender
{

// Shaders nested deeper than this are not followed (a loop, a RefShader pointing back, is found before: OctaneShaders::Visit).
static const maxon::Int MAX_DEPTH = 32;

maxon::Bool OctaneShaders::IsOctaneShader(maxon::Int32 type)
{
	for (const maxon::Int32 id : OCTANE_SHADERS)
	{
		if (id == type)
			return true;
	}
	return false;
}

cinema::Vector OctaneShaders::Color(const cinema::Vector& stored) const
{
	return _exporter.GetColors().FromRec709(stored);
}

void OctaneShaders::NotTranslated(const maxon::String& text)
{
	for (const maxon::String& said : _said)
	{
		if (said == text)
			return;
	}
	iferr (_said.Append(text))
		return;
	_exporter.Warn(FormatString("@: @", _label, text));
}

void OctaneShaders::NameSpent()
{
	NotTranslated(FormatString("its shaders and materials are linked into each other so often that reading each at every place takes more than @ steps; the "
		"rest is left out.", OCTANE_VISITS_MAXIMUM));
}

OctaneShaders::Visit::Visit(const OctaneShaders& shaders, const cinema::BaseList2D* node) : _work(*shaders._work)
{
	for (maxon::Int i = 0; i < _work.chainCount; ++i)
	{
		if (_work.chain[i] == node)
			_loop = true;
	}
	if (_loop)
		return;
	if (_work.visits >= OCTANE_VISITS_MAXIMUM)
	{
		_spent = true;
		return;
	}
	++_work.visits;
	if (_work.chainCount < OctaneWork::CHAIN_MAXIMUM)
	{
		_work.chain[_work.chainCount++] = node;
		_listed = true;
	}
}

OctaneShaders::Visit::~Visit()
{
	if (_listed)
		--_work.chainCount;
}

//----------------------------------------------------------------------------------------
// Small node helpers
//----------------------------------------------------------------------------------------

maxon::Result<NodeOutput> OctaneShaders::Constant(const cinema::Vector& color)
{
	iferr_scope;
	const maxon::Int node = _graph.Add("ShaderNodeCombineColor") iferr_return;
	_graph.SetInput(node, "Red", color.x);
	_graph.SetInput(node, "Green", color.y);
	_graph.SetInput(node, "Blue", color.z);
	return NodeOutput { node, "Color"_s };
}

maxon::Result<NodeOutput> OctaneShaders::Math(const maxon::Char* operation, const NodeOutput& a, maxon::Float64 b)
{
	iferr_scope;
	const maxon::Int node = _graph.Add("ShaderNodeMath") iferr_return;
	_graph.SetProperty(node, "operation", maxon::String(operation));
	_graph.Link(a, node, "Value") iferr_return;
	_graph.SetInput(node, "Value_001", b);
	return NodeOutput { node, "Value"_s };
}

maxon::Result<NodeOutput> OctaneShaders::Gray(const NodeOutput& color)
{
	iferr_scope;
	const maxon::Int node = _graph.Add("ShaderNodeRGBToBW") iferr_return;
	_graph.Link(color, node, "Color") iferr_return;
	return NodeOutput { node, "Val"_s };
}

maxon::Result<NodeOutput> OctaneShaders::MixColor(maxon::Float64 factor, const NodeOutput& a, const cinema::Vector& aValue, const NodeOutput& b,
	const cinema::Vector& bValue, const NodeOutput& factorOut)
{
	iferr_scope;
	const maxon::Int mix = _graph.Add("ShaderNodeMix") iferr_return;
	_graph.SetProperty(mix, "data_type", "RGBA"_s);
	_graph.SetProperty(mix, "blend_type", "MIX"_s);
	_graph.SetProperty(mix, "clamp_factor", factorOut.IsValid());
	_graph.SetInput(mix, "Factor_Float", factor);
	if (factorOut.IsValid())
	{
		_graph.Link(factorOut, mix, "Factor_Float") iferr_return;
	}
	_graph.SetInput(mix, "A_Color", aValue);
	_graph.SetInput(mix, "B_Color", bValue);
	if (a.IsValid())
	{
		_graph.Link(a, mix, "A_Color") iferr_return;
	}
	if (b.IsValid())
	{
		_graph.Link(b, mix, "B_Color") iferr_return;
	}
	return NodeOutput { mix, "Result_Color"_s };
}

// @p input times a matrix given by the images of the three unit vectors (its columns): three dot products.
static maxon::Result<NodeOutput> MatrixNodes(NodeGraph& graph, const NodeOutput& input, const cinema::Vector& red, const cinema::Vector& green,
	const cinema::Vector& blue)
{
	iferr_scope;
	const maxon::Int combine = graph.Add("ShaderNodeCombineXYZ") iferr_return;
	const cinema::Vector rows[3] = { cinema::Vector(red.x, green.x, blue.x), cinema::Vector(red.y, green.y, blue.y), cinema::Vector(red.z, green.z, blue.z) };
	static const maxon::Char* const SOCKETS[3] = { "X", "Y", "Z" };
	for (maxon::Int i = 0; i < 3; ++i)
	{
		const maxon::Int dot = graph.Add("ShaderNodeVectorMath") iferr_return;
		graph.SetProperty(dot, "operation", "DOT_PRODUCT"_s);
		graph.Link(input, dot, "Vector") iferr_return;
		graph.SetInput(dot, "Vector_001", rows[i]);
		graph.Link(NodeOutput { dot, "Value"_s }, combine, SOCKETS[i]) iferr_return;
	}
	return NodeOutput { combine, "Vector"_s };
}

maxon::Result<NodeOutput> OctaneShaders::ToRenderSpace(const NodeOutput& rec709)
{
	// The columns of the matrix DocumentColors::FromRec709 applies; none to apply in a document whose render space is Rec.709.
	const cinema::Vector red = Color(cinema::Vector(1.0, 0.0, 0.0));
	const cinema::Vector green = Color(cinema::Vector(0.0, 1.0, 0.0));
	const cinema::Vector blue = Color(cinema::Vector(0.0, 0.0, 1.0));
	if (red == cinema::Vector(1.0, 0.0, 0.0) && green == cinema::Vector(0.0, 1.0, 0.0) && blue == cinema::Vector(0.0, 0.0, 1.0))
		return rec709;
	return MatrixNodes(_graph, rec709, red, green, blue);
}

maxon::Result<NodeOutput> OctaneShaders::ToRec709(const NodeOutput& rendered)
{
	const cinema::Vector red = Color(cinema::Vector(1.0, 0.0, 0.0));
	const cinema::Vector green = Color(cinema::Vector(0.0, 1.0, 0.0));
	const cinema::Vector blue = Color(cinema::Vector(0.0, 0.0, 1.0));
	if (red == cinema::Vector(1.0, 0.0, 0.0) && green == cinema::Vector(0.0, 1.0, 0.0) && blue == cinema::Vector(0.0, 0.0, 1.0))
		return rendered;
	// The inverse of FromRec709's matrix: its columns are what the render space's unit vectors are in Rec.709.
	const cinema::Matrix forward(cinema::Vector(0.0), red, green, blue);
	const cinema::Matrix inverse = ~forward;
	return MatrixNodes(_graph, rendered, inverse.sqmat.v1, inverse.sqmat.v2, inverse.sqmat.v3);
}

//----------------------------------------------------------------------------------------
// The walk
//----------------------------------------------------------------------------------------

maxon::Result<NodeOutput> OctaneShaders::Translate(cinema::BaseShader* shader, maxon::Bool colorData, const maxon::Char* channel, maxon::Bool normalMap)
{
	iferr_scope;
	Walk walk;
	walk.colorData = colorData;
	walk.channel = channel;
	walk.normalMap = normalMap;
	const OctaneValue value = Evaluate(shader, walk) iferr_return;
	if (!value.valid)
		return NodeOutput();
	// A colour channel takes the render space; a data channel (and a normal map) Octane's numbers.
	const maxon::Bool convert = colorData && !normalMap;
	if (value.IsConstant())
		return Constant(convert ? Color(value.value) : value.value);
	return convert ? ToRenderSpace(value.out) : value.out;
}

maxon::Result<OctaneValue> OctaneShaders::EvaluateAt(cinema::BaseShader* shader, const NodeOutput& lookup, const maxon::Char* channel)
{
	Walk walk;
	walk.colorData = true;
	walk.channel = channel;
	walk.lookup = lookup;
	return Evaluate(shader, walk);
}

maxon::Result<OctaneValue> OctaneShaders::Evaluate(cinema::BaseShader* shader, const Walk& walk)
{
	iferr_scope;
	if (!shader)
		return OctaneValue();
	if (walk.depth > MAX_DEPTH)
	{
		NotTranslated(FormatString("the shaders linked into @ are nested too deeply; the deepest are left out.", maxon::String(walk.channel)));
		return OctaneValue();
	}
	const Visit visit(*this, shader);
	if (visit.IsLoop())
	{
		NotTranslated(FormatString("the shaders linked into @ form a loop at \"@\"; the link that closes the loop is left out.", maxon::String(walk.channel), shader->GetName()));
		return OctaneValue();
	}
	if (visit.IsSpent())
	{
		NameSpent();
		return OctaneValue();
	}
	const maxon::Int32 type = shader->GetType();
	// The shader's name labels the nodes made for it (a material converted to Cycles nodes, node_graph.h; never sent).
	NodeGraph::LabelScope scope(_graph, shader->GetName());
	if (!IsOctaneShader(type))
		return CinemaShader(shader, walk);
	cinema::BaseDocument* const doc = _exporter.GetDocument();
	switch (type)
	{
		case OCTANE_RGB_SPECTRUM: return RgbSpectrum(shader);
		case OCTANE_FLOAT_TEXTURE: return FloatTexture(shader);
		case OCTANE_IMAGE_TEXTURE: return ImageTexture(shader, walk);
		case OCTANE_MIX_TEXTURE: return MixTexture(shader, walk, false);
		case OCTANE_COSINE_MIX: return MixTexture(shader, walk, true);
		case OCTANE_MULTIPLY:
		case OCTANE_ADD:
		case OCTANE_SUBTRACT: return Arithmetic(shader, walk, type);
		case OCTANE_INVERT: return InvertTexture(shader, walk);
		case OCTANE_CLAMP: return ClampTexture(shader, walk);
		case OCTANE_COLOR_CORRECTION: return ColorCorrection(shader, walk);
		case OCTANE_GRADIENT: return GradientTexture(shader, walk);
		case OCTANE_COMPARE: return Comparison(shader, walk);
		case OCTANE_CHANNEL_PICKER: return ChannelPicker(shader, walk);
		case OCTANE_CHANNEL_MERGER: return ChannelMerger(shader, walk);
		case OCTANE_CHANNEL_MAPPER: return ChannelMapper(shader, walk);
		case OCTANE_CHANNEL_INVERTER: return ChannelInverter(shader, walk);
		case OCTANE_RANDOM_COLOR: return RandomColor(shader);
		case OCTANE_INSTANCE_RANGE: return InstanceRange(shader);
		case OCTANE_INSTANCE_HIGHLIGHT: return InstanceHighlight(shader, walk);
		case OCTANE_CHECKS: return Checks(shader, walk);
		case OCTANE_FALLOFF: return Falloff(shader, walk);
		case OCTANE_TRIPLANAR: return Triplanar(shader, walk);
		case OCTANE_UVW_TRANSFORM: return UvwTransform(shader, walk);
		case OCTANE_NOISE: return NoiseTexture(shader, walk);
		case OCTANE_TURBULENCE: return TurbulenceTexture(shader, walk);
		case OCTANE_MARBLE: return MarbleTexture(shader, walk);
		case OCTANE_RIDGED: return RidgedFractal(shader, walk);
		case OCTANE_C4D_NOISE: return CinemaNoise(shader, walk);
		case OCTANE_SINE_WAVE: return SineWave(shader, walk, GetIntParameter(shader, SINEWAVE_TYPE, 0));
		case OCTANE_TRIANGLE_WAVE: return SineWave(shader, walk, 1);
		case OCTANE_SAW_WAVE: return SineWave(shader, walk, 2);
		case OCTANE_DIRT: return DirtTexture(shader, walk);
		case OCTANE_CURVATURE: return CurvatureTexture(shader, walk);
		case OCTANE_W_COORDINATE: return WCoordinate();
		case OCTANE_POLYGON_SIDE: return PolygonSide(shader);
		// The links that only pass a shader on (measured: each renders what it links): RefShader, the wire and send reroutes,
		// a receive reroute (its Send node), a NodeGraph (its first output).
		case OCTANE_REFSHADER: return Evaluate(GetShaderParameter(shader, REFSHADER_LINK, doc), Deeper(walk));
		case OCTANE_WIRE_REROUTE:
		case OCTANE_SEND_REROUTE:
		case OCTANE_RECEIVE_REROUTE: return Evaluate(GetShaderParameter(shader, REROUTE_INPUT, doc), Deeper(walk));
		case OCTANE_NODEGRAPH: return Evaluate(GetShaderParameter(shader, NODEGRAPH_OUTPUT, doc), Deeper(walk));
		// The generic Octane Shader: a MaterialX texture node by its node type (0.4.0); any other type is named there.
		case OCTANE_GENERIC_SHADER: return MaterialXTexture(shader, walk);
		default: break;
	}
	// Named by the plugin's own name, the one Octane's Node Editor and the Attribute Manager show ("Marble texture").
	if (walk.depth == 0)
	{
		NotTranslated(FormatString("the Octane node \"@\" in @ is not translated yet; the channel's own value is used.", shader->GetTypeName(),
			maxon::String(walk.channel)));
	}
	else
	{
		NotTranslated(FormatString("the Octane node \"@\" in @ is not translated yet; the node it is linked into takes the value Octane gives an empty input.",
			shader->GetTypeName(), maxon::String(walk.channel)));
	}
	return OctaneValue();
}

maxon::Result<OctaneValue> OctaneShaders::Pin(cinema::BaseList2D* owner, maxon::Int32 linkId, const Walk& walk, const cinema::Vector& empty)
{
	iferr_scope;
	cinema::BaseShader* const linked = GetShaderParameter(owner, linkId, _exporter.GetDocument());
	if (!linked)
		return OctaneValue::Of(empty);
	const OctaneValue value = Evaluate(linked, Deeper(walk)) iferr_return;
	return value.valid ? value : OctaneValue::Of(empty);
}

maxon::Result<OctaneValue> OctaneShaders::PinNumber(cinema::BaseList2D* owner, maxon::Int32 valueId, maxon::Int32 linkId, const Walk& walk, maxon::Float64 fallback)
{
	// Measured on the Mix's amount and the Clamp's input and minimum: a linked shader replaces the float.
	return Pin(owner, linkId, walk, cinema::Vector(GetFloatParameter(owner, valueId, fallback)));
}

//----------------------------------------------------------------------------------------
// Values in nodes
//----------------------------------------------------------------------------------------

maxon::Result<NodeOutput> OctaneShaders::Output(const OctaneValue& value)
{
	if (value.IsConstant())
		return Constant(value.value);
	return value.out;
}

// The operations the MaterialX texture nodes add (0.4.0), as Blender's Math and Vector Math nodes compute them.
static maxon::Float64 FoldMore(const maxon::String& op, maxon::Float64 a, maxon::Float64 b)
{
	if (op == "MODULO"_s)
	{
		// The remainder with the sign of a (C's fmod), as Blender's Vector Math.
		if (b == 0.0)
			return 0.0;
		const maxon::Float64 ratio = a / b;
		return a - b * (ratio >= 0.0 ? maxon::Floor(ratio) : maxon::Ceil(ratio));
	}
	if (op == "FLOOR"_s)
		return maxon::Floor(a);
	if (op == "CEIL"_s)
		return maxon::Ceil(a);
	if (op == "FRACTION"_s || op == "FRACT"_s)
		return a - maxon::Floor(a);
	if (op == "ROUND"_s)
		return maxon::Floor(a + 0.5);
	if (op == "SIGN"_s)
		return a > 0.0 ? 1.0 : (a < 0.0 ? -1.0 : 0.0);
	if (op == "SINE"_s)
		return maxon::Sin(a);
	if (op == "TANGENT"_s)
		return maxon::Tan(a);
	if (op == "ARCSINE"_s)
		return maxon::ASin(maxon::ClampValue(a, -1.0, 1.0));
	if (op == "ARCCOSINE"_s)
		return maxon::ACos(maxon::ClampValue(a, -1.0, 1.0));
	if (op == "ARCTAN2"_s)
		return maxon::ATan2(a, b);
	if (op == "EXPONENT"_s)
		return maxon::Exp(a);
	if (op == "LOGARITHM"_s)
		return a > 0.0 && b > 0.0 && b != 1.0 ? maxon::Ln(a) / maxon::Ln(b) : 0.0;
	return 0.0;
}

// A Vector Math or Math operation on constants, as Blender computes it (only those the walker uses).
static maxon::Float64 Fold(const maxon::Char* operation, maxon::Float64 a, maxon::Float64 b, maxon::Float64 c)
{
	const maxon::String op(operation);
	maxon::Float64 result = 0.0;
	if (op == "ADD"_s)
		result = a + b;
	else if (op == "SUBTRACT"_s)
		result = a - b;
	else if (op == "MULTIPLY"_s)
		result = a * b;
	else if (op == "DIVIDE"_s)
		result = b != 0.0 ? a / b : 0.0;
	else if (op == "MULTIPLY_ADD"_s)
		result = a * b + c;
	else if (op == "MINIMUM"_s)
		result = maxon::Min(a, b);
	else if (op == "MAXIMUM"_s)
		result = maxon::Max(a, b);
	else if (op == "POWER"_s)
		result = (a >= 0.0 || b == maxon::Floor(b)) ? maxon::Pow(a, b) : 0.0;   // 0 only for a negative number to a broken power
	else if (op == "LESS_THAN"_s)
		result = a < b ? 1.0 : 0.0;
	else if (op == "GREATER_THAN"_s)
		result = a > b ? 1.0 : 0.0;
	else if (op == "COMPARE"_s)
		result = maxon::Abs(a - b) <= maxon::Max(c, 1e-5) ? 1.0 : 0.0;
	else if (op == "COSINE"_s)
		result = maxon::Cos(a);
	else if (op == "ABSOLUTE"_s)
		result = maxon::Abs(a);
	else if (op == "SQRT"_s)
		result = a > 0.0 ? maxon::Sqrt(a) : 0.0;
	else if (op == "TANH"_s)
		result = 1.0 - 2.0 / (maxon::Exp(2.0 * maxon::ClampValue(a, -40.0, 40.0)) + 1.0);
	else
		result = FoldMore(op, a, b);
	return result;
}

maxon::Result<OctaneValue> OctaneShaders::VectorMath(const maxon::Char* operation, const OctaneValue& a, const OctaneValue& b, const OctaneValue& c)
{
	iferr_scope;
	if (a.IsConstant() && b.IsConstant() && c.IsConstant())
	{
		return OctaneValue::Of(cinema::Vector(Fold(operation, a.value.x, b.value.x, c.value.x), Fold(operation, a.value.y, b.value.y, c.value.y),
			Fold(operation, a.value.z, b.value.z, c.value.z)));
	}
	const maxon::Int node = _graph.Add("ShaderNodeVectorMath") iferr_return;
	_graph.SetProperty(node, "operation", maxon::String(operation));
	const OctaneValue* const inputs[3] = { &a, &b, &c };
	static const maxon::Char* const SOCKETS[3] = { "Vector", "Vector_001", "Vector_002" };
	for (maxon::Int i = 0; i < 3; ++i)
	{
		_graph.SetInput(node, SOCKETS[i], inputs[i]->value);
		if (!inputs[i]->IsConstant())
		{
			_graph.Link(inputs[i]->out, node, SOCKETS[i]) iferr_return;
		}
	}
	return OctaneValue::Of(NodeOutput { node, "Vector"_s });
}

maxon::Result<OctaneValue> OctaneShaders::ScalarMath(const maxon::Char* operation, const OctaneValue& a, const OctaneValue& b, const OctaneValue& c)
{
	iferr_scope;
	if (a.IsConstant() && b.IsConstant() && c.IsConstant())
		return OctaneValue::Of(Fold(operation, a.value.x, b.value.x, c.value.x));
	const maxon::Int node = _graph.Add("ShaderNodeMath") iferr_return;
	_graph.SetProperty(node, "operation", maxon::String(operation));
	const OctaneValue* const inputs[3] = { &a, &b, &c };
	static const maxon::Char* const SOCKETS[3] = { "Value", "Value_001", "Value_002" };
	for (maxon::Int i = 0; i < 3; ++i)
	{
		_graph.SetInput(node, SOCKETS[i], inputs[i]->value.x);
		if (!inputs[i]->IsConstant())
		{
			_graph.Link(inputs[i]->out, node, SOCKETS[i]) iferr_return;
		}
	}
	return OctaneValue::Of(NodeOutput { node, "Value"_s });
}

maxon::Result<OctaneValue> OctaneShaders::Lerp(const OctaneValue& t, const OctaneValue& a, const OctaneValue& b)
{
	iferr_scope;
	if (t.IsConstant() && a.IsConstant() && b.IsConstant())
	{
		return OctaneValue::Of(cinema::Vector(a.value.x + (b.value.x - a.value.x) * t.value.x, a.value.y + (b.value.y - a.value.y) * t.value.y,
			a.value.z + (b.value.z - a.value.z) * t.value.z));
	}
	if (t.IsConstant() && t.value.x == t.value.y && t.value.y == t.value.z)
	{
		if (t.value.x == 0.0)
			return a;
		if (t.value.x == 1.0)
			return b;
	}
	// The Mix node on vectors: a factor per component (Octane mixes each by its own, measured with a coloured amount).
	const maxon::Int mix = _graph.Add("ShaderNodeMix") iferr_return;
	_graph.SetProperty(mix, "data_type", "VECTOR"_s);
	_graph.SetProperty(mix, "factor_mode", "NON_UNIFORM"_s);
	_graph.SetProperty(mix, "clamp_factor", false);
	_graph.SetInput(mix, "Factor_Vector", t.value);
	if (!t.IsConstant())
	{
		_graph.Link(t.out, mix, "Factor_Vector") iferr_return;
	}
	_graph.SetInput(mix, "A_Vector", a.value);
	if (!a.IsConstant())
	{
		_graph.Link(a.out, mix, "A_Vector") iferr_return;
	}
	_graph.SetInput(mix, "B_Vector", b.value);
	if (!b.IsConstant())
	{
		_graph.Link(b.out, mix, "B_Vector") iferr_return;
	}
	return OctaneValue::Of(NodeOutput { mix, "Result_Vector"_s });
}

maxon::Result<OctaneValue> OctaneShaders::Dot(const OctaneValue& a, const cinema::Vector& weights)
{
	iferr_scope;
	if (a.IsConstant())
		return OctaneValue::Of(a.value.x * weights.x + a.value.y * weights.y + a.value.z * weights.z);
	const maxon::Int dot = _graph.Add("ShaderNodeVectorMath") iferr_return;
	_graph.SetProperty(dot, "operation", "DOT_PRODUCT"_s);
	_graph.Link(a.out, dot, "Vector") iferr_return;
	_graph.SetInput(dot, "Vector_001", weights);
	return OctaneValue::Of(NodeOutput { dot, "Value"_s });
}

maxon::Result<OctaneValue> OctaneShaders::Component(const OctaneValue& a, maxon::Int index)
{
	iferr_scope;
	if (a.IsConstant())
		return OctaneValue::Of(index == 0 ? a.value.x : (index == 1 ? a.value.y : a.value.z));
	const maxon::Int separate = _graph.Add("ShaderNodeSeparateXYZ") iferr_return;
	_graph.Link(a.out, separate, "Vector") iferr_return;
	return OctaneValue::Of(NodeOutput { separate, index == 0 ? "X"_s : (index == 1 ? "Y"_s : "Z"_s) });
}

maxon::Result<OctaneValue> OctaneShaders::Combine(const OctaneValue& x, const OctaneValue& y, const OctaneValue& z)
{
	iferr_scope;
	if (x.IsConstant() && y.IsConstant() && z.IsConstant())
		return OctaneValue::Of(cinema::Vector(x.value.x, y.value.x, z.value.x));
	const maxon::Int combine = _graph.Add("ShaderNodeCombineXYZ") iferr_return;
	const OctaneValue* const inputs[3] = { &x, &y, &z };
	static const maxon::Char* const SOCKETS[3] = { "X", "Y", "Z" };
	for (maxon::Int i = 0; i < 3; ++i)
	{
		_graph.SetInput(combine, SOCKETS[i], inputs[i]->value.x);
		if (!inputs[i]->IsConstant())
		{
			_graph.Link(inputs[i]->out, combine, SOCKETS[i]) iferr_return;
		}
	}
	return OctaneValue::Of(NodeOutput { combine, "Vector"_s });
}

// HSV and HSL of a colour and back, with the hue in turns (0..1), as Blender's Separate and Combine Color compute them.
static cinema::Vector RgbToHsx(const cinema::Vector& rgb, maxon::Bool hsl)
{
	const maxon::Float64 high = maxon::Max(rgb.x, maxon::Max(rgb.y, rgb.z));
	const maxon::Float64 low = maxon::Min(rgb.x, maxon::Min(rgb.y, rgb.z));
	const maxon::Float64 range = high - low;
	maxon::Float64 hue = 0.0;
	if (range > 0.0)
	{
		if (high == rgb.x)
			hue = (rgb.y - rgb.z) / range;
		else if (high == rgb.y)
			hue = 2.0 + (rgb.z - rgb.x) / range;
		else
			hue = 4.0 + (rgb.x - rgb.y) / range;
		hue /= 6.0;
		if (hue < 0.0)
			hue += 1.0;
	}
	if (hsl)
	{
		const maxon::Float64 lightness = (high + low) * 0.5;
		const maxon::Float64 denominator = 1.0 - maxon::Abs(2.0 * lightness - 1.0);
		return cinema::Vector(hue, denominator > 0.0 ? range / denominator : 0.0, lightness);
	}
	return cinema::Vector(hue, high > 0.0 ? range / high : 0.0, high);
}

static cinema::Vector HsxToRgb(const cinema::Vector& hsx, maxon::Bool hsl)
{
	const maxon::Float64 h = (hsx.x - maxon::Floor(hsx.x)) * 6.0;
	maxon::Float64 chroma = 0.0;
	maxon::Float64 low = 0.0;
	if (hsl)
	{
		chroma = (1.0 - maxon::Abs(2.0 * hsx.z - 1.0)) * hsx.y;
		low = hsx.z - chroma * 0.5;
	}
	else
	{
		chroma = hsx.z * hsx.y;
		low = hsx.z - chroma;
	}
	const maxon::Float64 x = chroma * (1.0 - maxon::Abs(h - 2.0 * maxon::Floor(h * 0.5) - 1.0));
	cinema::Vector rgb(chroma, 0.0, x);
	if (h < 1.0)
		rgb = cinema::Vector(chroma, x, 0.0);
	else if (h < 2.0)
		rgb = cinema::Vector(x, chroma, 0.0);
	else if (h < 3.0)
		rgb = cinema::Vector(0.0, chroma, x);
	else if (h < 4.0)
		rgb = cinema::Vector(0.0, x, chroma);
	else if (h < 5.0)
		rgb = cinema::Vector(x, 0.0, chroma);
	return rgb + cinema::Vector(low);
}

// Linear Rec.709 to CIE XYZ (D65), and back (IEC 61966-2-1).
static const cinema::Vector REC709_TO_XYZ[3] = { cinema::Vector(0.4124, 0.2126, 0.0193), cinema::Vector(0.3576, 0.7152, 0.1192),
	cinema::Vector(0.1805, 0.0722, 0.9505) };
static const cinema::Vector XYZ_TO_REC709[3] = { cinema::Vector(3.2406, -0.9689, 0.0557), cinema::Vector(-1.5372, 1.8758, -0.2040),
	cinema::Vector(-0.4986, 0.0415, 1.0570) };

maxon::Result<OctaneValue> OctaneShaders::Convert(const OctaneValue& a, maxon::Int32 conversion, const Walk& walk, const maxon::Char* label)
{
	iferr_scope;
	switch (conversion)
	{
		case 0:
			return a;
		case 1:
		case 3:
		{
			// RGB to HSV or HSL (measured: hue in turns, Rec.709's numbers as they are).
			const maxon::Bool hsl = conversion == 3;
			if (a.IsConstant())
				return OctaneValue::Of(RgbToHsx(a.value, hsl));
			const maxon::Int separate = _graph.Add("ShaderNodeSeparateColor") iferr_return;
			_graph.SetProperty(separate, "mode", hsl ? "HSL"_s : "HSV"_s);
			_graph.Link(a.out, separate, "Color") iferr_return;
			return Combine(OctaneValue::Of(NodeOutput { separate, "Red"_s }), OctaneValue::Of(NodeOutput { separate, "Green"_s }),
				OctaneValue::Of(NodeOutput { separate, "Blue"_s }));
		}
		case 2:
		case 4:
		{
			const maxon::Bool hsl = conversion == 4;
			if (a.IsConstant())
				return OctaneValue::Of(HsxToRgb(a.value, hsl));
			const maxon::Int combine = _graph.Add("ShaderNodeCombineColor") iferr_return;
			_graph.SetProperty(combine, "mode", hsl ? "HSL"_s : "HSV"_s);
			// The hue wrapped, as HsxToRgb does: Blender's node takes a hue past 1 for the last sixth of the turn.
			const OctaneValue turns = Component(a, 0) iferr_return;
			const OctaneValue h = ScalarMath("FRACT", turns) iferr_return;
			const OctaneValue s = Component(a, 1) iferr_return;
			const OctaneValue v = Component(a, 2) iferr_return;
			_graph.Link(h.out, combine, "Red") iferr_return;
			_graph.Link(s.out, combine, "Green") iferr_return;
			_graph.Link(v.out, combine, "Blue") iferr_return;
			return OctaneValue::Of(NodeOutput { combine, "Color"_s });
		}
		case 9:
		case 10:
		{
			// RGB to XYZ (measured: the Y of a colour is its Rec.709 luminance) and back.
			const cinema::Vector* const columns = conversion == 9 ? REC709_TO_XYZ : XYZ_TO_REC709;
			if (a.IsConstant())
				return OctaneValue::Of(columns[0] * a.value.x + columns[1] * a.value.y + columns[2] * a.value.z);
			const NodeOutput converted = MatrixNodes(_graph, a.out, columns[0], columns[1], columns[2]) iferr_return;
			return OctaneValue::Of(converted);
		}
		default:
			NotTranslated(FormatString("the conversion of a @ in @ (xyY) is not translated; its colour is used as it is.", maxon::String(label),
				maxon::String(walk.channel)));
			return a;
	}
}

//----------------------------------------------------------------------------------------
// The kinds: values, arithmetic, comparison, channels
//----------------------------------------------------------------------------------------

maxon::Result<OctaneValue> OctaneShaders::RgbSpectrum(cinema::BaseShader* shader)
{
	// Its colour as stored: linear Rec.709 (measured within 0.003).
	return OctaneValue::Of(GetVectorParameter(shader, OCTANE_RGB_COLOR, cinema::Vector(0.9)));
}

maxon::Result<OctaneValue> OctaneShaders::FloatTexture(cinema::BaseShader* shader)
{
	// A number, used as a grey in colour channels (measured: 0.3 in the diffuse colour renders 0.3).
	return OctaneValue::Of(GetFloatParameter(shader, OCTANE_FLOAT_VALUE, 0.5));
}

maxon::Result<OctaneValue> OctaneShaders::MixTexture(cinema::BaseShader* shader, const Walk& walk, maxon::Bool cosine)
{
	iferr_scope;
	// Measured (0.4.0): amount 0 is texture 1, 1 is texture 2, linear between ((0.9, 0.1, 0.1) and (0.1, 0.2, 0.8) at 0.25:
	// (0.699, 0.124, 0.276)); a coloured amount mixes each component by its own; an empty texture pin is white. Cosine Mix takes
	// the amount through (1 - cos pi t) / 2 (0.25: 0.1454, 0.75: 0.8535 measured, 0.1464 and 0.8536 computed).
	OctaneValue amount = PinNumber(shader, cosine ? COSMIX_AMOUNT : MIX_AMOUNT, cosine ? COSMIX_AMOUNT_LINK : MIX_AMOUNT_LINK, walk, 0.5) iferr_return;
	const OctaneValue first = Pin(shader, cosine ? COSMIX_TEXTURE1 : MIX_TEXTURE1, walk, cinema::Vector(1.0)) iferr_return;
	const OctaneValue second = Pin(shader, cosine ? COSMIX_TEXTURE2 : MIX_TEXTURE2, walk, cinema::Vector(1.0)) iferr_return;
	if (cosine)
	{
		const OctaneValue gray = Dot(amount, Luminance()) iferr_return;
		const OctaneValue turned = ScalarMath("MULTIPLY", gray, OctaneValue::Of(maxon::PI)) iferr_return;
		const OctaneValue cos = ScalarMath("COSINE", turned) iferr_return;
		amount = ScalarMath("MULTIPLY_ADD", cos, OctaneValue::Of(-0.5), OctaneValue::Of(0.5)) iferr_return;
		if (amount.IsConstant())
			amount = OctaneValue::Of(amount.value.x);
	}
	return Lerp(amount, first, second);
}

maxon::Result<OctaneValue> OctaneShaders::Arithmetic(cinema::BaseShader* shader, const Walk& walk, maxon::Int32 kind)
{
	iferr_scope;
	// Per component and not clamped (measured: (0.2, 0.2, 0.2) - (0.5, 0.1, 0.5) + 0.5 renders (0.2, 0.6, 0.2)). An empty pin is
	// white for Multiply and black for Add and Subtract (measured: each renders its other texture).
	const cinema::Vector empty(kind == OCTANE_MULTIPLY ? 1.0 : 0.0);
	const OctaneValue a = Pin(shader, ARITH_TEXTURE1, walk, empty) iferr_return;
	const OctaneValue b = Pin(shader, ARITH_TEXTURE2, walk, empty) iferr_return;
	return VectorMath(kind == OCTANE_MULTIPLY ? "MULTIPLY" : (kind == OCTANE_ADD ? "ADD" : "SUBTRACT"), a, b);
}

maxon::Result<OctaneValue> OctaneShaders::InvertTexture(cinema::BaseShader* shader, const Walk& walk)
{
	iferr_scope;
	// 1 - x per component (measured); an empty input renders black, as 1 - white.
	const OctaneValue input = Pin(shader, INVERT_TEXTURE, walk, cinema::Vector(1.0)) iferr_return;
	return VectorMath("SUBTRACT", OctaneValue::Of(1.0), input);
}

maxon::Result<OctaneValue> OctaneShaders::ClampTexture(cinema::BaseShader* shader, const Walk& walk)
{
	iferr_scope;
	// Per component between the minimum and the maximum (measured: (0.1, 0.5, 0.9) between 0.3 and 0.7 renders (0.3, 0.5, 0.7)).
	const OctaneValue input = PinNumber(shader, CLAMP_INPUT, CLAMP_INPUT_LINK, walk, 0.5) iferr_return;
	const OctaneValue low = PinNumber(shader, CLAMP_MIN, CLAMP_MIN_LINK, walk, 0.0) iferr_return;
	const OctaneValue high = PinNumber(shader, CLAMP_MAX, CLAMP_MAX_LINK, walk, 1.0) iferr_return;
	const OctaneValue raised = VectorMath("MAXIMUM", input, low) iferr_return;
	return VectorMath("MINIMUM", raised, high);
}

maxon::Result<OctaneValue> OctaneShaders::Comparison(cinema::BaseShader* shader, const Walk& walk)
{
	iferr_scope;
	// Measured: A and B are compared by their Rec.709 luminance ((0.6, 0.2, 0.2), luminance 0.285, is not above 0.3; (0.1, 0.5,
	// 0.1), 0.385, is); empty inputs are white, but an empty "if false" is black.
	const OctaneValue a = Pin(shader, COMPARE_A, walk, cinema::Vector(1.0)) iferr_return;
	const OctaneValue b = Pin(shader, COMPARE_B, walk, cinema::Vector(1.0)) iferr_return;
	const OctaneValue ifTrue = Pin(shader, COMPARE_TRUE, walk, cinema::Vector(1.0)) iferr_return;
	const OctaneValue ifFalse = Pin(shader, COMPARE_FALSE, walk, cinema::Vector(0.0)) iferr_return;
	const OctaneValue left = Dot(a, Luminance()) iferr_return;
	const OctaneValue right = Dot(b, Luminance()) iferr_return;
	OctaneValue condition;
	switch (GetIntParameter(shader, COMPARE_OPERATION, 0))
	{
		case 1: condition = ScalarMath("GREATER_THAN", left, right) iferr_return; break;
		case 2: condition = ScalarMath("COMPARE", left, right, OctaneValue::Of(0.0)) iferr_return; break;
		case 3:
		{
			const OctaneValue same = ScalarMath("COMPARE", left, right, OctaneValue::Of(0.0)) iferr_return;
			condition = ScalarMath("SUBTRACT", OctaneValue::Of(1.0), same) iferr_return;
			break;
		}
		case 4:
		{
			const OctaneValue above = ScalarMath("GREATER_THAN", left, right) iferr_return;
			condition = ScalarMath("SUBTRACT", OctaneValue::Of(1.0), above) iferr_return;
			break;
		}
		case 5:
		{
			const OctaneValue below = ScalarMath("LESS_THAN", left, right) iferr_return;
			condition = ScalarMath("SUBTRACT", OctaneValue::Of(1.0), below) iferr_return;
			break;
		}
		default: condition = ScalarMath("LESS_THAN", left, right) iferr_return; break;
	}
	return Lerp(condition, ifFalse, ifTrue);
}

// The channel nodes' empty input, measured on the picker, mapper, inverter and merger alike: a grey of 0.7.
static const maxon::Float64 CHANNEL_EMPTY = 0.7;

maxon::Result<OctaneValue> OctaneShaders::ChannelPicker(cinema::BaseShader* shader, const Walk& walk)
{
	iferr_scope;
	// The channel of the converted input as a grey (measured: G of (0.2, 0.4, 0.6) 0.4; HSV's S of (0.6, 0.3, 0.15) 0.75, its hue
	// 0.0556 in turns; HSL's L 0.375; XYZ's Y 0.353, the luminance).
	const OctaneValue input = Pin(shader, PICKER_INPUT, walk, cinema::Vector(CHANNEL_EMPTY)) iferr_return;
	const OctaneValue converted = Convert(input, GetIntParameter(shader, PICKER_CONVERSION, 0), walk, "Channel picker") iferr_return;
	return Component(converted, maxon::ClampValue(maxon::Int(GetIntParameter(shader, PICKER_CHANNEL, 0)), maxon::Int(0), maxon::Int(2)));
}

maxon::Result<OctaneValue> OctaneShaders::ChannelMerger(cinema::BaseShader* shader, const Walk& walk)
{
	iferr_scope;
	// Each input gives its own channel (measured: (0.2, 0.4, 0.6) into red gives red 0.2, (0.6, 0.4, 0.2) into green gives green
	// 0.4), then the conversion (HSV to RGB of (0, 0.5, 0.8): (0.8, 0.4, 0.4)).
	OctaneValue parts[3];
	static const maxon::Int32 INPUTS[3] = { MERGER_RED, MERGER_GREEN, MERGER_BLUE };
	for (maxon::Int i = 0; i < 3; ++i)
	{
		const OctaneValue input = Pin(shader, INPUTS[i], walk, cinema::Vector(CHANNEL_EMPTY)) iferr_return;
		parts[i] = Component(input, i) iferr_return;
	}
	const OctaneValue merged = Combine(parts[0], parts[1], parts[2]) iferr_return;
	return Convert(merged, GetIntParameter(shader, MERGER_CONVERSION, 0), walk, "Channel merger");
}

maxon::Result<OctaneValue> OctaneShaders::ChannelMapper(cinema::BaseShader* shader, const Walk& walk)
{
	iferr_scope;
	// Each output channel takes the input's channel of its index (measured: indices 2, 0, 1 of (0.2, 0.4, 0.6): (0.6, 0.2, 0.4)).
	const OctaneValue input = Pin(shader, MAPPER_INPUT, walk, cinema::Vector(CHANNEL_EMPTY)) iferr_return;
	OctaneValue parts[3];
	static const maxon::Int32 INDICES[3] = { MAPPER_RED, MAPPER_GREEN, MAPPER_BLUE };
	for (maxon::Int i = 0; i < 3; ++i)
	{
		parts[i] = Component(input, maxon::ClampValue(maxon::Int(GetIntParameter(shader, INDICES[i], maxon::Int32(i))), maxon::Int(0), maxon::Int(2))) iferr_return;
	}
	return Combine(parts[0], parts[1], parts[2]);
}

maxon::Result<OctaneValue> OctaneShaders::ChannelInverter(cinema::BaseShader* shader, const Walk& walk)
{
	iferr_scope;
	// 1 - x for each channel switched on (measured: green of (0.2, 0.4, 0.6): (0.2, 0.6, 0.6)).
	const OctaneValue input = Pin(shader, CHANNEL_INVERTER_INPUT, walk, cinema::Vector(CHANNEL_EMPTY)) iferr_return;
	cinema::Vector scale(1.0);
	cinema::Vector offset(0.0);
	for (maxon::Int i = 0; i < 3; ++i)
	{
		if (GetBoolParameter(shader, CHANNEL_INVERTER_RED + maxon::Int32(i), false))
		{
			scale[i] = -1.0;
			offset[i] = 1.0;
		}
	}
	if (scale == cinema::Vector(1.0))
		return input;
	return VectorMath("MULTIPLY_ADD", input, OctaneValue::Of(scale), OctaneValue::Of(offset));
}

maxon::Result<OctaneValue> OctaneShaders::RandomColor(cinema::BaseShader* shader)
{
	iferr_scope;
	// A look-alike: a colour per object and per copy, from Blender's own random number of the object (Object Info) and the seed,
	// through White Noise. Octane's numbers are its own; the kind of picture (each object one flat colour, another per seed) is
	// the same.
	NotTranslated("a Random color node is translated as a look-alike: each object gets a random colour, not the one Octane gives it."_s);
	const maxon::Int info = _graph.Add("ShaderNodeObjectInfo") iferr_return;
	const maxon::Int noise = _graph.Add("ShaderNodeTexWhiteNoise") iferr_return;
	_graph.SetProperty(noise, "noise_dimensions", "2D"_s);
	const maxon::Int coordinates = _graph.Add("ShaderNodeCombineXYZ") iferr_return;
	_graph.Link(NodeOutput { info, "Random"_s }, coordinates, "X") iferr_return;
	_graph.SetInput(coordinates, "Y", maxon::Float64(GetIntParameter(shader, RANDOM_COLOR_SEED, 1)) * 0.137);
	_graph.Link(NodeOutput { coordinates, "Vector"_s }, noise, "Vector") iferr_return;
	return OctaneValue::Of(NodeOutput { noise, "Color"_s });
}

maxon::Result<OctaneValue> OctaneShaders::InstanceId()
{
	iferr_scope;
	// Each object that wears the material sends the ID of the Octane Object tag that counts for it (scene/octane_object.h).
	const maxon::Int attribute = _graph.Add("ShaderNodeAttribute") iferr_return;
	_graph.SetProperty(attribute, "attribute_type", "INSTANCER"_s);
	_graph.SetProperty(attribute, "attribute_name", maxon::String(OBJECT_OCTANE_INSTANCE_ID));
	_exporter.UseAttribute(maxon::String(OBJECT_OCTANE_INSTANCE_ID));
	return OctaneValue::Of(NodeOutput { attribute, "Fac"_s });
}

maxon::Result<OctaneValue> OctaneShaders::InstanceRange(cinema::BaseShader* shader)
{
	iferr_scope;
	// Measured (0.5.0, a maximum of 4): the IDs 0 to 4 render 0, 0.25, 0.5, 0.75, 1; 7 renders 0.5, counted round past the maximum,
	// (i mod (m + 1)) / m; -1 renders 0, as an object without a tag; "Invert" 1 minus that. A maximum of 0 is taken as 0 everywhere
	// (untested).
	const maxon::Int32 most = maxon::Max(GetIntParameter(shader, INSTANCE_RANGE_MAX, 0), maxon::Int32(0));
	OctaneValue value = OctaneValue::Of(0.0);
	if (most > 0)
	{
		const OctaneValue id = InstanceId() iferr_return;
		const OctaneValue positive = ScalarMath("MAXIMUM", id, OctaneValue::Of(0.0)) iferr_return;
		const OctaneValue wrapped = ScalarMath("MODULO", positive, OctaneValue::Of(maxon::Float64(most) + 1.0)) iferr_return;
		value = ScalarMath("DIVIDE", wrapped, OctaneValue::Of(maxon::Float64(most))) iferr_return;
	}
	if (GetBoolParameter(shader, INSTANCE_RANGE_INVERT, false))
	{
		value = ScalarMath("SUBTRACT", OctaneValue::Of(1.0), value) iferr_return;
	}
	return value;
}

maxon::Result<OctaneValue> OctaneShaders::InstanceHighlight(cinema::BaseShader* shader, const Walk& walk)
{
	iferr_scope;
	// Measured (0.5.0): the highlight colour where the Object tag's instance ID is the node's (2 among 0 to 4 and among 4, 2, 0, 7: only
	// the 2), the regular colour elsewhere and on an object without a tag; "Swap colors" swaps them. A fractional ID of the node is
	// compared as it is (untested).
	const OctaneValue highlight = Pin(shader, HIGHLIGHT_COLOR_LINK, walk, GetVectorParameter(shader, HIGHLIGHT_COLOR, cinema::Vector(1.0))) iferr_return;
	const OctaneValue regular = Pin(shader, HIGHLIGHT_REGULAR_LINK, walk, GetVectorParameter(shader, HIGHLIGHT_REGULAR, cinema::Vector(0.0))) iferr_return;
	const OctaneValue id = InstanceId() iferr_return;
	// The node's ID is a number with a fraction in its description; a whole number written by a script is kept as one (measured).
	const cinema::GeData wanted = GetParameterData(shader, HIGHLIGHT_ID);
	const maxon::Float64 highlighted = wanted.GetType() == cinema::DA_LONG ? maxon::Float64(wanted.GetInt32()) : GetFloatParameter(shader, HIGHLIGHT_ID, 0.0);
	const OctaneValue same = ScalarMath("COMPARE", id, OctaneValue::Of(highlighted), OctaneValue::Of(1e-3)) iferr_return;
	const maxon::Bool swap = GetBoolParameter(shader, HIGHLIGHT_SWAP, false);
	return Lerp(same, swap ? highlight : regular, swap ? regular : highlight);
}

maxon::Result<OctaneValue> OctaneShaders::CinemaShader(cinema::BaseShader* shader, const Walk& walk)
{
	iferr_scope;
	// Octane bakes a Cinema 4D shader itself ("C4D Shader resolution"); the plugin takes it as a classic material's channel
	// does: nodes where exact, a baked texture otherwise, on the texture tag's placement, or where the walk looks textures up (the sky's
	// direction, a volume's place, a side of a Triplanar).
	ShaderTranslator translator(_exporter, _graph, _name);
	const TextureMapping& mapping = _exporter.GetCurrentMapping();
	if (walk.uvwCount > 0 && shader->GetType() != Xcolor)
	{
		NotTranslated(FormatString("the UVW Transform above the Cinema 4D shader \"@\" in @ is not translated; the shader is not moved.", shader->GetName(),
			maxon::String(walk.channel)));
	}
	if (walk.lookup.IsValid())
	{
		translator.SetCoordinates(walk.lookup);
	}
	else if (!mapping.IsPlain())
	{
		const ProjectedUv projected = _exporter.GetCurrentProjection(_graph, _name) iferr_return;
		if (projected.box)
		{
			translator.SetCoordinates(projected.uv, true, projected.clip);
		}
		else
		{
			const NodeOutput uv = TileTextureTag(_graph, projected.uv, mapping) iferr_return;
			translator.SetCoordinates(uv, false, projected.clip);
		}
	}
	const NodeOutput output = translator.Translate(shader, walk.colorData && !walk.normalMap, walk.channel) iferr_return;
	if (!output.IsValid())
		return OctaneValue();
	// Its colours are the render space's; the walk computes in Rec.709.
	if (walk.colorData && !walk.normalMap)
	{
		const NodeOutput rec709 = ToRec709(output) iferr_return;
		return OctaneValue::Of(rec709);
	}
	return OctaneValue::Of(output);
}

} // namespace cyclesrender
