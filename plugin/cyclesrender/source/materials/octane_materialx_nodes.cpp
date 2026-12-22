// SPDX-License-Identifier: Apache-2.0
// The MaterialX texture nodes of Octane (octane_nodes.h, OctaneShaders::MaterialXTexture): generic Octane Shaders of a
// node type (scene/octane_ids.h, MXT_*), their inputs by pin id (octane_pins.h). Octane computes them as MaterialX defines them
// (measured: 80 value cases, each within 0.001 of Octane but for sampling), so each kind is the definition written in
// the walker's values: linear Rec.709 numbers, a float a grey, a vector2 (x, y, 0), constants folded. Reading order: the node's
// inputs, the small helpers, then the kinds by group: the arithmetic table, shaping (clamp, remap, range, smoothstep), channels and
// colours, compositing, conditionals, coordinates and placement, constants and images, ramps, noises, the roughness helpers, and
// the dispatch. 92 of Octane's 145 kinds are read (normalmap in a BSDF node's Normal pin only); the others are named. The
// measurements: docs/reference/c4d-sdk.md, "Octane", "MaterialX Surface".

#include "c4d.h"

#include "../scene/octane_ids.h"
#include "../scene/parameters.h"
#include "material_export.h"
#include "octane_nodes.h"
#include "octane_pins.h"

namespace cyclesrender
{

namespace
{

// One row of the arithmetic: the MaterialX node, Blender's operation, how many inputs, and whether Blender's Vector Math has the
// operation (else the Math node, per component). Modulo is composed of others (Arithmetic).
struct MxMath
{
	maxon::Int32 type;
	const maxon::Char* operation;
	maxon::Int inputs;
	maxon::Bool vector;
	maxon::Float64 second;   // MaterialX's default of the second input
};

const MxMath MX_MATH[] = {
	{ MXT_ADD, "ADD", 2, true, 0.0 }, { MXT_SUBTRACT, "SUBTRACT", 2, true, 0.0 }, { MXT_MULTIPLY, "MULTIPLY", 2, true, 1.0 }, { MXT_DIVIDE, "DIVIDE", 2, true, 1.0 },
	{ MXT_MODULO, "MODULO", 2, true, 1.0 }, { MXT_POWER, "POWER", 2, true, 1.0 }, { MXT_MIN, "MINIMUM", 2, true, 0.0 }, { MXT_MAX, "MAXIMUM", 2, true, 0.0 },
	{ MXT_ABSVAL, "ABSOLUTE", 1, true, 0.0 }, { MXT_SIGN, "SIGN", 1, true, 0.0 }, { MXT_FLOOR, "FLOOR", 1, true, 0.0 }, { MXT_CEIL, "CEIL", 1, true, 0.0 },
	{ MXT_FRACT, "FRACTION", 1, true, 0.0 }, { MXT_SIN, "SINE", 1, true, 0.0 }, { MXT_COS, "COSINE", 1, true, 0.0 }, { MXT_TAN, "TANGENT", 1, true, 0.0 },
	{ MXT_ROUND, "ROUND", 1, false, 0.0 }, { MXT_ASIN, "ARCSINE", 1, false, 0.0 }, { MXT_ACOS, "ARCCOSINE", 1, false, 0.0 }, { MXT_EXP, "EXPONENT", 1, false, 0.0 } };

} // namespace

// Linear Rec.709 from ACEScg and from ACES2065-1 (Bradford-adapted, as Blender's configuration converts them): the columns.
static const cinema::Vector ACESCG_TO_REC709[3] = { cinema::Vector(1.7050510, -0.1302564, -0.0240034), cinema::Vector(-0.6217921, 1.1408048, -0.1289690),
	cinema::Vector(-0.0832589, -0.0105484, 1.1529724) };
static const cinema::Vector ACES2065_TO_REC709[3] = { cinema::Vector(2.5216862, -0.2764799, -0.0153778), cinema::Vector(-1.1341310, 1.3727191, -0.1529754),
	cinema::Vector(-0.3875552, -0.0962392, 1.1683532) };

static maxon::Float64 SrgbDecode(maxon::Float64 x)
{
	x = maxon::Max(0.0, x);
	return x <= 0.04045 ? x / 12.92 : maxon::Pow((x + 0.055) / 1.055, 2.4);
}

//----------------------------------------------------------------------------------------
/// The reader of one MaterialX texture node.
//----------------------------------------------------------------------------------------
class MaterialXNode
{
public:
	MaterialXNode(OctaneShaders& shaders, cinema::BaseShader* node, const OctaneShaders::Walk& walk)
		: _shaders(shaders), _graph(shaders._graph), _node(node), _walk(walk), _pins(shaders, node), _type(Pins::NodeType(node)),
		  _inputType(_pins.Attribute(OCTANE_ATTRIBUTE_INPUT_TYPE, 0)), _toggle(_pins.Attribute(OCTANE_ATTRIBUTE_TOGGLE, 0) != 0),
		  _channel(walk.channel) { }

	maxon::Result<OctaneValue> Read();

private:
	using Value = OctaneValue;

	// --- inputs
	cinema::Vector Shaped(maxon::Int32 pin, const cinema::Vector& fallback) const;
	maxon::Result<Value> In(maxon::Int32 pin, const cinema::Vector& fallback);
	maxon::Result<Value> In(maxon::Int32 pin, maxon::Float64 fallback) { return In(pin, cinema::Vector(fallback)); }
	maxon::Result<Value> Float(maxon::Int32 pin, maxon::Float64 fallback);
	maxon::Result<Value> Second(maxon::Int32 pin, maxon::Float64 fallback);
	maxon::Float64 Constant(maxon::Int32 pin, maxon::Float64 fallback, const maxon::Char* what);
	Value NotTranslated();
	void NameAlpha();

	// --- helpers
	maxon::Result<Value> Each(const maxon::Char* operation, const Value& a, const Value& b = Value());
	maxon::Result<Value> VectorOp(const maxon::Char* operation, const Value& a, const Value& b, maxon::Bool scalar);
	maxon::Result<Value> Clamp01(const Value& a);
	maxon::Result<Value> Remap(const Value& in, const Value& inLow, const Value& inHigh, const Value& outLow, const Value& outHigh);
	maxon::Result<Value> Swizzle(const NodeOutput& blender);
	cinema::Vector FromSpace(const cinema::Vector& value, maxon::Int32 space);

	// --- the kinds
	maxon::Result<Value> Arithmetic(const MxMath& row);
	maxon::Result<Value> Shaping();
	maxon::Result<Value> SmoothStep();
	maxon::Result<Value> Channels();
	maxon::Result<Value> Colors();
	maxon::Result<Value> ColorCorrect();
	maxon::Result<Value> Compositing();
	maxon::Result<Value> Conditionals();
	maxon::Result<Value> Uv();
	maxon::Result<Value> Coordinates(maxon::Int32 pin);
	maxon::Result<Value> Position(maxon::Bool object);
	maxon::Result<Value> Geometry();
	maxon::Result<Value> Place2d();
	maxon::Result<Value> ConstantNode();
	maxon::Result<Value> Image(maxon::Bool tiled);
	maxon::Result<Value> Ramps();
	maxon::Result<Value> Noise(maxon::Bool threeD, maxon::Bool fractal);
	maxon::Result<Value> CellNoise(maxon::Bool threeD);
	maxon::Result<Value> Worley(maxon::Bool threeD);
	maxon::Result<Value> RoughnessHelper();

	OctaneShaders& _shaders;
	NodeGraph& _graph;
	cinema::BaseShader* _node;
	const OctaneShaders::Walk& _walk;
	Pins _pins;
	maxon::Int32 _type;
	maxon::Int32 _inputType;   // OCTANE_MX_TYPE_*: how many numbers of a Vector4d count
	maxon::Bool _toggle;       // the second input is a float
	maxon::String _channel;
};

//----------------------------------------------------------------------------------------
// Inputs
//----------------------------------------------------------------------------------------

// The pin's own value as the node's input type says: a float its first number as a grey, a vector2 (x, y, 0), anything else the
// first three numbers (a colour4's or vector4's fourth is dropped).
cinema::Vector MaterialXNode::Shaped(maxon::Int32 pin, const cinema::Vector& fallback) const
{
	if (!_pins.Has(pin))
		return fallback;
	maxon::Float64 numbers[4];
	if (!_pins.Vector4(pin, numbers))
		return _pins.VectorValue(pin, fallback);
	if (_inputType == OCTANE_MX_TYPE_FLOAT)
		return cinema::Vector(numbers[0]);
	if (_inputType == OCTANE_MX_TYPE_VECTOR2)
		return cinema::Vector(numbers[0], numbers[1], 0.0);
	return cinema::Vector(numbers[0], numbers[1], numbers[2]);
}

// An input: what is linked into it (measured: a link replaces the value; Octane's own textures and MaterialX's mix freely), else
// its value.
maxon::Result<OctaneValue> MaterialXNode::In(maxon::Int32 pin, const cinema::Vector& fallback)
{
	iferr_scope;
	if (cinema::BaseShader* const linked = _pins.Link(pin))
	{
		const Value value = _shaders.Evaluate(linked, OctaneShaders::Deeper(_walk)) iferr_return;
		if (value.valid)
			return value;
	}
	return Value::Of(Shaped(pin, fallback));
}

// An input that is one number whatever the node's type (a mix amount, an index, a noise's pivot).
maxon::Result<OctaneValue> MaterialXNode::Float(maxon::Int32 pin, maxon::Float64 fallback)
{
	iferr_scope;
	if (cinema::BaseShader* const linked = _pins.Link(pin))
	{
		const Value value = _shaders.Evaluate(linked, OctaneShaders::Deeper(_walk)) iferr_return;
		if (value.valid)
			return value;
	}
	return Value::Of(_pins.Number(pin, fallback));
}

// The second input of a node with "toggle secondary input type": a float then (colour x float).
maxon::Result<OctaneValue> MaterialXNode::Second(maxon::Int32 pin, maxon::Float64 fallback)
{
	if (_toggle)
		return Float(pin, fallback);
	return In(pin, fallback);
}

// A number the translation needs as a constant (an index, an octave count): its value; a texture there is named.
maxon::Float64 MaterialXNode::Constant(maxon::Int32 pin, maxon::Float64 fallback, const maxon::Char* what)
{
	if (_pins.Link(pin))
		_shaders.NotTranslated(FormatString("a texture in @ of a MaterialX node in @ is not translated; its value is used.", maxon::String(what), _channel));
	return _pins.Number(pin, fallback);
}

// Names the node and gives nothing: the channel's own value counts, or the own value of the input it is linked into.
OctaneValue MaterialXNode::NotTranslated()
{
	const maxon::Char* const name = OctaneMaterialXNodeName(_type);
	const maxon::String what = name ? FormatString("the MaterialX node \"@\"", maxon::String(name))
		: FormatString("an Octane node of type @ (a generic \"@\")", _type, _node->GetTypeName());
	if (_walk.depth == 0)
		_shaders.NotTranslated(FormatString("@ in @ is not translated; the channel's own value is used.", what, _channel));
	else
		_shaders.NotTranslated(FormatString("@ in @ is not translated; the node it is linked into takes its own value there.", what, _channel));
	return Value();
}

// Names a premult or unpremult whose input has an alpha: its own fourth number, or a MaterialX node with four numbers linked in (by
// its input or output type, or a combine that makes a fourth). Any other input has the alpha 1, which changes nothing.
void MaterialXNode::NameAlpha()
{
	maxon::Bool alpha = false;
	if (cinema::BaseShader* const linked = _pins.Link(MXP_IN))
	{
		const maxon::Int32 type = Pins::GenericType(linked);
		const Pins from(_shaders, linked);
		const maxon::Int32 input = from.Attribute(OCTANE_ATTRIBUTE_INPUT_TYPE, 0);
		const maxon::Int32 output = from.Attribute(OCTANE_ATTRIBUTE_OUTPUT_TYPE, input);
		alpha = type != 0 && (output == OCTANE_MX_TYPE_COLOR4 || output == OCTANE_MX_TYPE_VECTOR4 || type == MXT_COMBINE4 || type == MXT_COMBINE2_COLOR3FLOAT ||
			type == MXT_COMBINE2_VECTOR3FLOAT || type == MXT_COMBINE2_VECTOR2VECTOR2);
	}
	else
	{
		maxon::Float64 numbers[4];
		alpha = _pins.Vector4(MXP_IN, numbers) && numbers[3] != 1.0;
	}
	if (alpha)
		_shaders.NotTranslated(FormatString("the alpha of a premult or unpremult node in @ is not translated; the colour is used as it is.", _channel));
}

//----------------------------------------------------------------------------------------
// Helpers
//----------------------------------------------------------------------------------------

// Blender's Math node on each of the three numbers (the operations its Vector Math lacks).
maxon::Result<OctaneValue> MaterialXNode::Each(const maxon::Char* operation, const Value& a, const Value& b)
{
	iferr_scope;
	Value parts[3];
	for (maxon::Int i = 0; i < 3; ++i)
	{
		const Value x = _shaders.Component(a, i) iferr_return;
		const Value y = _shaders.Component(b, i) iferr_return;
		parts[i] = _shaders.ScalarMath(operation, x, y) iferr_return;
	}
	return _shaders.Combine(parts[0], parts[1], parts[2]);
}

// Vector Math's operations on whole vectors: NORMALIZE and CROSS_PRODUCT give a vector, LENGTH, DOT_PRODUCT and DISTANCE a number.
maxon::Result<OctaneValue> MaterialXNode::VectorOp(const maxon::Char* operation, const Value& a, const Value& b, maxon::Bool scalar)
{
	iferr_scope;
	if (a.IsConstant() && b.IsConstant())
	{
		const maxon::String op(operation);
		const cinema::Vector& u = a.value;
		const cinema::Vector& v = b.value;
		if (op == "LENGTH"_s)
			return Value::Of(u.GetLength());
		if (op == "DISTANCE"_s)
			return Value::Of((u - v).GetLength());
		if (op == "DOT_PRODUCT"_s)
			return Value::Of(u.x * v.x + u.y * v.y + u.z * v.z);
		if (op == "CROSS_PRODUCT"_s)
			return Value::Of(cinema::Vector(u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x));
		const maxon::Float64 length = u.GetLength();
		return Value::Of(length > 0.0 ? u * (1.0 / length) : cinema::Vector(0.0));
	}
	const maxon::Int node = _graph.Add("ShaderNodeVectorMath") iferr_return;
	_graph.SetProperty(node, "operation", maxon::String(operation));
	_graph.SetInput(node, "Vector", a.value);
	_graph.SetInput(node, "Vector_001", b.value);
	if (!a.IsConstant())
	{
		_graph.Link(a.out, node, "Vector") iferr_return;
	}
	if (!b.IsConstant())
	{
		_graph.Link(b.out, node, "Vector_001") iferr_return;
	}
	return Value::Of(NodeOutput { node, scalar ? "Value"_s : "Vector"_s });
}

maxon::Result<OctaneValue> MaterialXNode::Clamp01(const Value& a)
{
	iferr_scope;
	const Value raised = _shaders.VectorMath("MAXIMUM", a, Value::Of(0.0)) iferr_return;
	return _shaders.VectorMath("MINIMUM", raised, Value::Of(1.0));
}

// (in - inLow) / (inHigh - inLow) x (outHigh - outLow) + outLow, not clamped (measured: 0.2 to 0.4 of (0.2, 0.4, 0.6) is (0.24, 0.28, 0.32)).
maxon::Result<OctaneValue> MaterialXNode::Remap(const Value& in, const Value& inLow, const Value& inHigh, const Value& outLow, const Value& outHigh)
{
	iferr_scope;
	const Value moved = _shaders.VectorMath("SUBTRACT", in, inLow) iferr_return;
	const Value inRange = _shaders.VectorMath("SUBTRACT", inHigh, inLow) iferr_return;
	const Value t = _shaders.VectorMath("DIVIDE", moved, inRange) iferr_return;
	const Value outRange = _shaders.VectorMath("SUBTRACT", outHigh, outLow) iferr_return;
	return _shaders.VectorMath("MULTIPLY_ADD", t, outRange, outLow);
}

// A point or direction of Blender (X right, Y away, Z up) in Octane's frame: Cinema 4D's (X right, Y up, Z away) with Z negated
// (measured: a face looking at Cinema 4D's -Z has the world normal (0, 0, 1)).
maxon::Result<OctaneValue> MaterialXNode::Swizzle(const NodeOutput& blender)
{
	iferr_scope;
	const maxon::Int separate = _graph.Add("ShaderNodeSeparateXYZ") iferr_return;
	_graph.Link(blender, separate, "Vector") iferr_return;
	const NodeOutput away = _shaders.Math("MULTIPLY", NodeOutput { separate, "Y"_s }, -1.0) iferr_return;
	const maxon::Int combine = _graph.Add("ShaderNodeCombineXYZ") iferr_return;
	_graph.Link(NodeOutput { separate, "X"_s }, combine, "X") iferr_return;
	_graph.Link(NodeOutput { separate, "Z"_s }, combine, "Y") iferr_return;
	_graph.Link(away, combine, "Z") iferr_return;
	return Value::Of(NodeOutput { combine, "Vector"_s });
}

// A colour stored in a constant's or an image's colour space (the Image Texture's ids), in linear Rec.709: sRGB (1, the default) is
// decoded (measured: 0.5 renders 0.214), non-colour data (0) and linear sRGB (2) are the numbers, ACEScg (4) is converted (measured:
// (0.5, 0.25, 0.1) renders (0.689, 0.219, 0.071)); ACES2065-1 (3) converted too (untested); an OCIO space of its own is named.
cinema::Vector MaterialXNode::FromSpace(const cinema::Vector& value, maxon::Int32 space)
{
	switch (space)
	{
		case IMAGETEX_SPACE_NONCOLOR:
		case IMAGETEX_SPACE_LINEAR: return value;
		case IMAGETEX_SPACE_ACESCG: return ACESCG_TO_REC709[0] * value.x + ACESCG_TO_REC709[1] * value.y + ACESCG_TO_REC709[2] * value.z;
		case IMAGETEX_SPACE_ACES2065: return ACES2065_TO_REC709[0] * value.x + ACES2065_TO_REC709[1] * value.y + ACES2065_TO_REC709[2] * value.z;
		case IMAGETEX_SPACE_SRGB: break;
		default:
			_shaders.NotTranslated(FormatString("a MaterialX node in @ is in an OCIO colour space of its own, which is not translated; it is read as sRGB.", _channel));
			break;
	}
	return cinema::Vector(SrgbDecode(value.x), SrgbDecode(value.y), SrgbDecode(value.z));
}

//----------------------------------------------------------------------------------------
// The arithmetic and shaping
//----------------------------------------------------------------------------------------

// Per component and not clamped, on greys and colours alike (measured: add, subtract, multiply (also colour x float), divide,
// modulo, absval, floor, fract, sin (radians), power, min, max; the others by their definitions). MaterialX's modulo has the sign of
// the second input (a - b floor(a / b): -0.25 modulo 1 is 0.75), Blender's Vector Math that of the first: so it is written as b times
// the fraction of a / b, the same number, and 0 where b is 0, as Blender's.
maxon::Result<OctaneValue> MaterialXNode::Arithmetic(const MxMath& row)
{
	iferr_scope;
	const maxon::Bool unary = row.inputs == 1;
	const Value a = In(unary ? MXP_IN : MXP_IN1, 0.0) iferr_return;
	Value b;
	if (!unary)
	{
		b = Second(MXP_IN2, row.second) iferr_return;
	}
	if (row.type == MXT_MODULO)
	{
		const Value ratio = _shaders.VectorMath("DIVIDE", a, b) iferr_return;
		const Value fraction = _shaders.VectorMath("FRACTION", ratio, Value()) iferr_return;
		return _shaders.VectorMath("MULTIPLY", b, fraction);
	}
	if (row.vector)
		return _shaders.VectorMath(row.operation, a, b);
	return Each(row.operation, a, b);
}

maxon::Result<OctaneValue> MaterialXNode::Shaping()
{
	iferr_scope;
	switch (_type)
	{
		case MXT_SQRT:
		{
			const Value in = In(MXP_IN, 0.0) iferr_return;
			return _shaders.VectorMath("POWER", in, Value::Of(0.5));
		}
		case MXT_LN:
		{
			const Value in = In(MXP_IN, 1.0) iferr_return;
			return Each("LOGARITHM", in, Value::Of(2.718281828459045));
		}
		case MXT_ATAN2:
		{
			const Value y = In(MXP_INY, 0.0) iferr_return;
			const Value x = In(MXP_INX, 1.0) iferr_return;
			return Each("ARCTAN2", y, x);
		}
		case MXT_SAFEPOWER:
		{
			// sign(x) |x|^y
			const Value x = In(MXP_IN1, 0.0) iferr_return;
			const Value y = Second(MXP_IN2, 1.0) iferr_return;
			const Value sign = _shaders.VectorMath("SIGN", x, Value()) iferr_return;
			const Value size = _shaders.VectorMath("ABSOLUTE", x, Value()) iferr_return;
			const Value power = _shaders.VectorMath("POWER", size, y) iferr_return;
			return _shaders.VectorMath("MULTIPLY", sign, power);
		}
		case MXT_CLAMP:
		{
			// Measured: (0.2, 0.4, 0.6) between 0.3 and 0.5 is (0.3, 0.4, 0.5).
			const Value in = In(MXP_IN, 0.0) iferr_return;
			const Value low = In(MXP_LOW, 0.0) iferr_return;
			const Value high = In(MXP_HIGH, 1.0) iferr_return;
			const Value raised = _shaders.VectorMath("MAXIMUM", in, low) iferr_return;
			return _shaders.VectorMath("MINIMUM", raised, high);
		}
		case MXT_INVERT:
		{
			// amount - in (measured: amount 0.5 of (0.2, 0.4, 0.6) is (0.3, 0.1, 0)).
			const Value in = In(MXP_IN, 0.0) iferr_return;
			const Value amount = In(MXP_AMOUNT, 1.0) iferr_return;
			return _shaders.VectorMath("SUBTRACT", amount, in);
		}
		case MXT_MIX:
		{
			// bg (1 - mix) + fg mix, a coloured mix per component (measured: (0.25, 0.5, 0.75) of red and blue is (0.275, 0.100, 0.275)).
			const Value fg = In(MXP_FG, 0.0) iferr_return;
			const Value bg = In(MXP_BG, 0.0) iferr_return;
			const Value amount = In(MXP_MIX, 0.0) iferr_return;
			return _shaders.Lerp(amount, bg, fg);
		}
		case MXT_CONTRAST:
		{
			// (in - pivot) amount + pivot, not clamped.
			const Value in = In(MXP_IN, 0.0) iferr_return;
			const Value amount = In(MXP_AMOUNT, 1.0) iferr_return;
			const Value pivot = In(MXP_PIVOT, 0.5) iferr_return;
			const Value moved = _shaders.VectorMath("SUBTRACT", in, pivot) iferr_return;
			return _shaders.VectorMath("MULTIPLY_ADD", moved, amount, pivot);
		}
		case MXT_REMAP:
		case MXT_RANGE:
		{
			const Value in = In(MXP_IN, 0.0) iferr_return;
			const Value inLow = In(MXP_INLOW, 0.0) iferr_return;
			const Value inHigh = In(MXP_INHIGH, 1.0) iferr_return;
			const Value outLow = In(MXP_OUTLOW, 0.0) iferr_return;
			const Value outHigh = In(MXP_OUTHIGH, 1.0) iferr_return;
			if (_type == MXT_REMAP)
				return Remap(in, inLow, inHigh, outLow, outHigh);
			// range: into 0..1, x^(1 / gamma) there (measured: gamma 2 is the square root), out again, then the clamp with doclamp.
			Value t = Remap(in, inLow, inHigh, Value::Of(0.0), Value::Of(1.0)) iferr_return;
			const Value gamma = In(MXP_GAMMA, 1.0) iferr_return;
			if (!gamma.IsConstant() || gamma.value != cinema::Vector(1.0))
			{
				const Value inverse = _shaders.VectorMath("DIVIDE", Value::Of(1.0), gamma) iferr_return;
				const Value positive = _shaders.VectorMath("MAXIMUM", t, Value::Of(0.0)) iferr_return;
				t = _shaders.VectorMath("POWER", positive, inverse) iferr_return;
			}
			Value result = Remap(t, Value::Of(0.0), Value::Of(1.0), outLow, outHigh) iferr_return;
			if (Constant(MXP_DOCLAMP, 0.0, "doclamp") != 0.0)
			{
				const Value raised = _shaders.VectorMath("MAXIMUM", result, outLow) iferr_return;
				result = _shaders.VectorMath("MINIMUM", raised, outHigh) iferr_return;
			}
			return result;
		}
		default: break;
	}
	return SmoothStep();
}

// smoothstep: t = (in - low) / (high - low) held to 0..1, then t^2 (3 - 2 t) (measured: (0.25, 0.5, 0.9) is (0.156, 0.500, 0.972)):
// Blender's Map Range, Smooth Step, on vectors.
maxon::Result<OctaneValue> MaterialXNode::SmoothStep()
{
	iferr_scope;
	const Value in = In(MXP_IN, 0.0) iferr_return;
	const Value low = In(MXP_LOW, 0.0) iferr_return;
	const Value high = In(MXP_HIGH, 1.0) iferr_return;
	if (in.IsConstant() && low.IsConstant() && high.IsConstant())
	{
		cinema::Vector result;
		for (maxon::Int i = 0; i < 3; ++i)
		{
			const maxon::Float64 range = high.value[i] - low.value[i];
			const maxon::Float64 t = range != 0.0 ? maxon::Clamp01((in.value[i] - low.value[i]) / range) : (in.value[i] < low.value[i] ? 0.0 : 1.0);
			result[i] = t * t * (3.0 - 2.0 * t);
		}
		return Value::Of(result);
	}
	const maxon::Int node = _graph.Add("ShaderNodeMapRange") iferr_return;
	_graph.SetProperty(node, "data_type", "FLOAT_VECTOR"_s);
	_graph.SetProperty(node, "interpolation_type", "SMOOTHSTEP"_s);
	const Value* const inputs[3] = { &in, &low, &high };
	static const maxon::Char* const SOCKETS[3] = { "Vector", "From_Min_FLOAT3", "From_Max_FLOAT3" };
	for (maxon::Int i = 0; i < 3; ++i)
	{
		_graph.SetInput(node, SOCKETS[i], inputs[i]->value);
		if (!inputs[i]->IsConstant())
		{
			_graph.Link(inputs[i]->out, node, SOCKETS[i]) iferr_return;
		}
	}
	_graph.SetInput(node, "To_Min_FLOAT3", cinema::Vector(0.0));
	_graph.SetInput(node, "To_Max_FLOAT3", cinema::Vector(1.0));
	return Value::Of(NodeOutput { node, "Vector"_s });
}

//----------------------------------------------------------------------------------------
// Channels and colours
//----------------------------------------------------------------------------------------

// combine, extract, convert, and the vector operations.
maxon::Result<OctaneValue> MaterialXNode::Channels()
{
	iferr_scope;
	switch (_type)
	{
		case MXT_COMBINE2:
		case MXT_COMBINE3:
		case MXT_COMBINE4:
		{
			// Each input a float (measured: combine3 of 0.2, 0.4 and 0.6 is that colour); a fourth is dropped.
			const Value x = Float(MXP_IN1, 0.0) iferr_return;
			const Value y = Float(MXP_IN2, 0.0) iferr_return;
			Value z = Value::Of(0.0);
			if (_type != MXT_COMBINE2)
			{
				z = Float(MXP_IN3, 0.0) iferr_return;
			}
			const Value first = _shaders.Component(x, 0) iferr_return;
			const Value second = _shaders.Component(y, 0) iferr_return;
			const Value third = _shaders.Component(z, 0) iferr_return;
			return _shaders.Combine(first, second, third);
		}
		case MXT_COMBINE2_VECTOR2FLOAT:
		case MXT_COMBINE2_VECTOR2VECTOR2:
		{
			// (x, y) of the first input, then the second's float (or, of two vector2, nothing: the second pair would be a fourth number).
			const Value pair = In(MXP_IN1, 0.0) iferr_return;
			const Value x = _shaders.Component(pair, 0) iferr_return;
			const Value y = _shaders.Component(pair, 1) iferr_return;
			Value z = Value::Of(0.0);
			if (_type == MXT_COMBINE2_VECTOR2FLOAT)
			{
				const Value third = Float(MXP_IN2, 0.0) iferr_return;
				z = _shaders.Component(third, 0) iferr_return;
			}
			return _shaders.Combine(x, y, z);
		}
		case MXT_COMBINE2_VECTOR3FLOAT:
		case MXT_COMBINE2_COLOR3FLOAT:
		case MXT_CONVERT:
		case MXT_PREMULT:
		case MXT_UNPREMULT:
			// The three numbers as they are: a float is a grey and a vector2 (x, y, 0) already (measured for convert), a fourth number
			// (an alpha) is not carried.
			if (_type == MXT_PREMULT || _type == MXT_UNPREMULT)
				NameAlpha();
			return In(_type == MXT_COMBINE2_VECTOR3FLOAT || _type == MXT_COMBINE2_COLOR3FLOAT ? MXP_IN1 : MXP_IN, 0.0);
		case MXT_EXTRACT2:
		case MXT_EXTRACT3:
		case MXT_EXTRACT4:
		{
			// The component of its index, also of a linked colour (measured); a fourth is not carried: 1.
			const Value in = In(MXP_IN, 0.0) iferr_return;
			const maxon::Int index = maxon::Int(Constant(MXP_INDEX, 0.0, "the index"));
			if (index >= 3)
			{
				_shaders.NotTranslated(FormatString("the fourth number read by an extract4 node in @ is not translated; it is 1.", _channel));
				return Value::Of(1.0);
			}
			return _shaders.Component(in, maxon::ClampValue(index, maxon::Int(0), maxon::Int(2)));
		}
		case MXT_NORMALIZE:
		case MXT_MAGNITUDE:
		{
			const Value in = In(MXP_IN, 0.0) iferr_return;
			return VectorOp(_type == MXT_NORMALIZE ? "NORMALIZE" : "LENGTH", in, Value(), _type == MXT_MAGNITUDE);
		}
		case MXT_DOTPRODUCT:
		case MXT_CROSSPRODUCT:
		case MXT_DISTANCE:
		{
			const Value a = In(MXP_IN1, 0.0) iferr_return;
			const Value b = In(MXP_IN2, 0.0) iferr_return;
			return VectorOp(_type == MXT_DOTPRODUCT ? "DOT_PRODUCT" : (_type == MXT_CROSSPRODUCT ? "CROSS_PRODUCT" : "DISTANCE"), a, b, _type != MXT_CROSSPRODUCT);
		}
		default: break;
	}
	return Colors();
}

maxon::Result<OctaneValue> MaterialXNode::Colors()
{
	iferr_scope;
	const Value in = In(MXP_IN, 0.0) iferr_return;
	switch (_type)
	{
		case MXT_LUMINANCE:
		case MXT_SATURATE:
		{
			// The dot product with its lumacoeffs pin, whose default is ACEScg's (measured: (0.2, 0.4, 0.6) gives 0.356, not Rec.709's
			// 0.372); saturate mixes the luminance and the colour by its amount (0.5: (0.278, 0.378, 0.478)).
			const cinema::Vector weights = _pins.Has(MXP_LUMACOEFFS) ? _pins.VectorValue(MXP_LUMACOEFFS, cinema::Vector(0.2722287, 0.6740818, 0.0536895))
				: cinema::Vector(0.2722287, 0.6740818, 0.0536895);
			const Value luminance = _shaders.Dot(in, weights) iferr_return;
			if (_type == MXT_LUMINANCE)
				return luminance;
			const Value amount = Float(MXP_AMOUNT, 1.0) iferr_return;
			return _shaders.Lerp(amount, luminance, in);
		}
		case MXT_RGBTOHSV: return _shaders.Convert(in, 1, _walk, "rgbtohsv");
		case MXT_HSVTORGB: return _shaders.Convert(in, 2, _walk, "hsvtorgb");
		case MXT_HSVADJUST:
		{
			// h + amount.x in turns, s x amount.y, v x amount.z (measured: 0.25 turns (0.2, 0.4, 0.6) into (0.6, 0.2, 0.6)).
			const cinema::Vector amount = _pins.Has(MXP_AMOUNT) ? _pins.VectorValue(MXP_AMOUNT, cinema::Vector(0.0, 1.0, 1.0)) : cinema::Vector(0.0, 1.0, 1.0);
			if (_pins.Link(MXP_AMOUNT))
				_shaders.NotTranslated(FormatString("a texture in the amount of an hsvadjust node in @ is not translated; its value is used.", _channel));
			const Value hsv = _shaders.Convert(in, 1, _walk, "hsvadjust") iferr_return;
			const Value adjusted = _shaders.VectorMath("MULTIPLY_ADD", hsv, Value::Of(cinema::Vector(1.0, amount.y, amount.z)), Value::Of(cinema::Vector(amount.x, 0.0, 0.0))) iferr_return;
			return _shaders.Convert(adjusted, 2, _walk, "hsvadjust");
		}
		default: break;
	}
	return NotTranslated();
}

// colorcorrect in MaterialX's order: hue (in turns, through HSV), saturation (as saturate), gamma (x^(1 / gamma)), lift
// (x (1 - lift) + lift), gain (a factor), contrast about its pivot, exposure (x 2^exposure). Gamma, saturation and gain measured;
// the others and the order read in MaterialX's definition.
maxon::Result<OctaneValue> MaterialXNode::ColorCorrect()
{
	iferr_scope;
	Value color = In(MXP_IN, 1.0) iferr_return;
	const maxon::Float64 hue = Constant(MXP_HUE, 0.0, "the hue");
	if (hue != 0.0)
	{
		const Value hsv = _shaders.Convert(color, 1, _walk, "colorcorrect") iferr_return;
		const Value turned = _shaders.VectorMath("ADD", hsv, Value::Of(cinema::Vector(hue, 0.0, 0.0))) iferr_return;
		color = _shaders.Convert(turned, 2, _walk, "colorcorrect") iferr_return;
	}
	const Value saturation = Float(MXP_SATURATION, 1.0) iferr_return;
	if (!saturation.IsConstant() || saturation.value != cinema::Vector(1.0))
	{
		const Value luminance = _shaders.Dot(color, cinema::Vector(0.2722287, 0.6740818, 0.0536895)) iferr_return;
		color = _shaders.Lerp(saturation, luminance, color) iferr_return;
	}
	const Value gamma = Float(MXP_GAMMA, 1.0) iferr_return;
	if (!gamma.IsConstant() || gamma.value != cinema::Vector(1.0))
	{
		const Value inverse = _shaders.VectorMath("DIVIDE", Value::Of(1.0), gamma) iferr_return;
		const Value positive = _shaders.VectorMath("MAXIMUM", color, Value::Of(0.0)) iferr_return;
		color = _shaders.VectorMath("POWER", positive, inverse) iferr_return;
	}
	const Value lift = Float(MXP_LIFT, 0.0) iferr_return;
	if (!lift.IsConstant() || lift.value != cinema::Vector(0.0))
	{
		const Value rest = _shaders.VectorMath("SUBTRACT", Value::Of(1.0), lift) iferr_return;
		color = _shaders.VectorMath("MULTIPLY_ADD", color, rest, lift) iferr_return;
	}
	const Value gain = Float(MXP_GAIN, 1.0) iferr_return;
	if (!gain.IsConstant() || gain.value != cinema::Vector(1.0))
	{
		color = _shaders.VectorMath("MULTIPLY", color, gain) iferr_return;
	}
	const Value contrast = Float(MXP_CONTRAST, 1.0) iferr_return;
	if (!contrast.IsConstant() || contrast.value != cinema::Vector(1.0))
	{
		const Value pivot = Float(MXP_PIVOT, 0.5) iferr_return;
		const Value moved = _shaders.VectorMath("SUBTRACT", color, pivot) iferr_return;
		color = _shaders.VectorMath("MULTIPLY_ADD", moved, contrast, pivot) iferr_return;
	}
	const maxon::Float64 exposure = Constant(MXP_EXPOSURE, 0.0, "the exposure");
	if (exposure != 0.0)
	{
		color = _shaders.VectorMath("MULTIPLY", color, Value::Of(maxon::Pow(2.0, exposure))) iferr_return;
	}
	return color;
}

// The compositing nodes (fg, bg, mix), their mix the part of the effect taken (measured on plus: 0.5 of it): plus bg + mix fg,
// minus bg - mix fg, difference |bg - fg|, screen 1 - (1 - fg)(1 - bg) (these measured); overlay (it switches on bg: measured),
// burn and dodge as Blender's Mix node blends them with bg as its first colour, at a factor of 1: their mix is outside the formula
// too (mix x blend + (1 - mix) x bg, MaterialX's definition), where Blender's factor is inside it. Blender holds the blend to 0..1.
maxon::Result<OctaneValue> MaterialXNode::Compositing()
{
	iferr_scope;
	const Value fg = In(MXP_FG, 0.0) iferr_return;
	const Value bg = In(MXP_BG, 0.0) iferr_return;
	const Value amount = Float(MXP_MIX, 1.0) iferr_return;
	switch (_type)
	{
		case MXT_PLUS: return _shaders.VectorMath("MULTIPLY_ADD", fg, amount, bg);
		case MXT_MINUS:
		{
			const Value negative = _shaders.VectorMath("MULTIPLY", amount, Value::Of(-1.0)) iferr_return;
			return _shaders.VectorMath("MULTIPLY_ADD", fg, negative, bg);
		}
		case MXT_DIFFERENCE:
		{
			const Value apart = _shaders.VectorMath("SUBTRACT", bg, fg) iferr_return;
			const Value size = _shaders.VectorMath("ABSOLUTE", apart, Value()) iferr_return;
			return _shaders.Lerp(amount, bg, size);
		}
		case MXT_SCREEN:
		{
			const Value a = _shaders.VectorMath("SUBTRACT", Value::Of(1.0), fg) iferr_return;
			const Value b = _shaders.VectorMath("SUBTRACT", Value::Of(1.0), bg) iferr_return;
			const Value product = _shaders.VectorMath("MULTIPLY", a, b) iferr_return;
			const Value screen = _shaders.VectorMath("SUBTRACT", Value::Of(1.0), product) iferr_return;
			return _shaders.Lerp(amount, bg, screen);
		}
		default: break;
	}
	const maxon::Int mix = _graph.Add("ShaderNodeMix") iferr_return;
	_graph.SetProperty(mix, "data_type", "RGBA"_s);
	_graph.SetProperty(mix, "blend_type", _type == MXT_OVERLAY ? "OVERLAY"_s : (_type == MXT_BURN ? "BURN"_s : "DODGE"_s));
	_graph.SetProperty(mix, "clamp_factor", false);
	// Overlay is linear in the factor, so it stays inside; burn and dodge are not.
	const maxon::Bool outside = _type != MXT_OVERLAY;
	_graph.SetInput(mix, "Factor_Float", outside ? 1.0 : amount.value.x);
	if (!outside && !amount.IsConstant())
	{
		_graph.Link(amount.out, mix, "Factor_Float") iferr_return;
	}
	_graph.SetInput(mix, "A_Color", bg.value);
	if (!bg.IsConstant())
	{
		_graph.Link(bg.out, mix, "A_Color") iferr_return;
	}
	_graph.SetInput(mix, "B_Color", fg.value);
	if (!fg.IsConstant())
	{
		_graph.Link(fg.out, mix, "B_Color") iferr_return;
	}
	const Value blended = Value::Of(NodeOutput { mix, "Result_Color"_s });
	if (outside)
		return _shaders.Lerp(amount, bg, blended);
	return blended;
}

// ifgreater (value1 > value2: in1, else in2), ifgreatereq, ifequal, and switch (which 0 is in1, 1 in2, ...: a constant index).
maxon::Result<OctaneValue> MaterialXNode::Conditionals()
{
	iferr_scope;
	if (_type == MXT_SWITCH)
	{
		static const maxon::Int32 INPUTS[10] = { MXP_IN1, MXP_IN2, MXP_IN3, MXP_IN4, MXP_IN5, MXP_IN5 + 1, MXP_IN5 + 2, MXP_IN5 + 3, MXP_IN5 + 4, MXP_IN5 + 5 };
		const maxon::Int which = maxon::ClampValue(maxon::Int(maxon::Floor(Constant(MXP_WHICH, 0.0, "\"which\""))), maxon::Int(0), maxon::Int(9));
		return In(INPUTS[which], 0.0);
	}
	const Value first = Float(MXP_VALUE1, 1.0) iferr_return;
	const Value second = Float(MXP_VALUE2, 0.0) iferr_return;
	const Value left = _shaders.Component(first, 0) iferr_return;
	const Value right = _shaders.Component(second, 0) iferr_return;
	const Value ifTrue = In(MXP_IN1, 0.0) iferr_return;
	const Value ifFalse = In(MXP_IN2, 0.0) iferr_return;
	Value condition;
	if (_type == MXT_IFGREATER)
	{
		condition = _shaders.ScalarMath("GREATER_THAN", left, right) iferr_return;
	}
	else if (_type == MXT_IFGREATEREQ)
	{
		const Value below = _shaders.ScalarMath("LESS_THAN", left, right) iferr_return;
		condition = _shaders.ScalarMath("SUBTRACT", Value::Of(1.0), below) iferr_return;
	}
	else
	{
		condition = _shaders.ScalarMath("COMPARE", left, right, Value::Of(0.00001)) iferr_return;
	}
	return _shaders.Lerp(condition, ifFalse, ifTrue);
}

//----------------------------------------------------------------------------------------
// Coordinates and placement
//----------------------------------------------------------------------------------------

// texcoord: (u, v, 0) with v up (measured: (0, 0) at the picture's lower left on a plane seen from its front), on the texture tag's
// projection, offset and tiles as every Octane texture (the tag's tiles with a MaterialX image: tested), or what a Triplanar above
// gives. A box projection gives the point in space, which only an image can take: the UV map then, as for Checks.
maxon::Result<OctaneValue> MaterialXNode::Uv()
{
	iferr_scope;
	maxon::Bool box = false;
	maxon::Bool clip = false;
	NodeOutput uv = _shaders.Placement(_node, NOTOK, NOTOK, _walk, box, clip) iferr_return;
	if (box)
		_shaders.NotTranslated(FormatString("the texture coordinates of a MaterialX node in @ on a box projection are not translated; they are the UV map's.", _channel));
	else if (clip)
		_shaders.NotTranslated(FormatString("the texture tag's \"Tile\" off is not translated for the texture coordinates of a MaterialX node in @; they go on outside the one copy.",
			_channel));
	if (!uv.IsValid() || box)
	{
		const maxon::Int coordinates = _graph.Add("ShaderNodeTexCoord") iferr_return;
		uv = NodeOutput { coordinates, "UV"_s };
	}
	return Value::Of(uv);
}

// A texcoord input: what is linked into it, else the UV map.
maxon::Result<OctaneValue> MaterialXNode::Coordinates(maxon::Int32 pin)
{
	iferr_scope;
	if (cinema::BaseShader* const linked = _pins.Link(pin))
	{
		const Value value = _shaders.Evaluate(linked, OctaneShaders::Deeper(_walk)) iferr_return;
		if (value.valid)
			return value;
	}
	return Uv();
}

// position: in metres whatever the document's unit (measured: a plane of 90 cm spans -0.4 to 0.4 in object space; a plane 50 cm
// right of the origin reads 0.5 in world x), in Octane's frame.
maxon::Result<OctaneValue> MaterialXNode::Position(maxon::Bool object)
{
	iferr_scope;
	if (object)
	{
		const maxon::Int coordinates = _graph.Add("ShaderNodeTexCoord") iferr_return;
		return Swizzle(NodeOutput { coordinates, "Object"_s });
	}
	const maxon::Int geometry = _graph.Add("ShaderNodeNewGeometry") iferr_return;
	return Swizzle(NodeOutput { geometry, "Position"_s });
}

// position, normal and tangent, in the node's space ("world", the default, or "object").
maxon::Result<OctaneValue> MaterialXNode::Geometry()
{
	iferr_scope;
	const maxon::Bool object = _pins.Text(MXP_SPACE, "world"_s) == "object"_s;
	if (_type == MXT_POSITION)
		return Position(object);
	if (_type == MXT_NORMAL)
	{
		if (object)
		{
			const maxon::Int coordinates = _graph.Add("ShaderNodeTexCoord") iferr_return;
			return Swizzle(NodeOutput { coordinates, "Normal"_s });
		}
		const maxon::Int geometry = _graph.Add("ShaderNodeNewGeometry") iferr_return;
		return Swizzle(NodeOutput { geometry, "Normal"_s });
	}
	// The tangent of the UV map (untested against Octane).
	const maxon::Int tangent = _graph.Add("ShaderNodeTangent") iferr_return;
	_graph.SetProperty(tangent, "direction_type", "UV_MAP"_s);
	NodeOutput direction { tangent, "Tangent"_s };
	if (object)
	{
		const maxon::Int transform = _graph.Add("ShaderNodeVectorTransform") iferr_return;
		_graph.SetProperty(transform, "vector_type", "VECTOR"_s);
		_graph.SetProperty(transform, "convert_from", "WORLD"_s);
		_graph.SetProperty(transform, "convert_to", "OBJECT"_s);
		_graph.Link(direction, transform, "Vector") iferr_return;
		direction = NodeOutput { transform, "Vector"_s };
	}
	return Swizzle(direction);
}

// place2d and rotate2d, as MaterialX defines them (measured on 8 x 8 points a plane): place2d in order 0 ((uv - pivot) / scale,
// turned, - offset) + pivot, in order 1 ((uv - pivot - offset) turned, / scale) + pivot, the turn (x cos a + y sin a, y cos a - x
// sin a) for rotate = a degrees; rotate2d that turn alone.
maxon::Result<OctaneValue> MaterialXNode::Place2d()
{
	iferr_scope;
	const maxon::Bool rotateOnly = _type == MXT_ROTATE2D;
	Value uv;
	if (rotateOnly)
	{
		uv = In(MXP_IN, 0.0) iferr_return;
	}
	else
	{
		uv = Coordinates(MXP_TEXCOORD) iferr_return;
	}
	const NodeOutput at = _shaders.Output(uv) iferr_return;
	const maxon::Float64 angle = -Constant(rotateOnly ? MXP_AMOUNT : MXP_ROTATE, 0.0, "the rotation") * (maxon::PI / 180.0);
	if (rotateOnly)
	{
		const maxon::Int turn = _graph.Add("ShaderNodeVectorRotate") iferr_return;
		_graph.SetProperty(turn, "rotation_type", "Z_AXIS"_s);
		_graph.Link(at, turn, "Vector") iferr_return;
		_graph.SetInput(turn, "Center", cinema::Vector(0.0));
		_graph.SetInput(turn, "Angle", angle);
		return Value::Of(NodeOutput { turn, "Vector"_s });
	}
	const auto pair = [this](maxon::Int32 pin, maxon::Float64 fallback) -> cinema::Vector
	{
		const cinema::Vector value = _pins.Has(pin) ? _pins.VectorValue(pin, cinema::Vector(fallback)) : cinema::Vector(fallback);
		return cinema::Vector(value.x, value.y, 0.0);
	};
	if (_pins.Link(MXP_OFFSET) || _pins.Link(MXP_SCALE) || _pins.Link(MXP_PIVOT))
		_shaders.NotTranslated(FormatString("a texture in the offset, scale or pivot of a place2d node in @ is not translated; the values are used.", _channel));
	const cinema::Vector pivot = pair(MXP_PIVOT, 0.0);
	const cinema::Vector offset = pair(MXP_OFFSET, 0.0);
	cinema::Vector scale = pair(MXP_SCALE, 1.0);
	if (scale.x == 0.0 || scale.y == 0.0)
	{
		_shaders.NotTranslated(FormatString("a place2d node in @ scales to 0; its scale is not translated.", _channel));
		scale = cinema::Vector(1.0, 1.0, 0.0);
	}
	const cinema::Vector inverse(1.0 / scale.x, 1.0 / scale.y, 1.0);
	const maxon::Bool translateFirst = Constant(MXP_OPERATIONORDER, 0.0, "the operation order") >= 0.5;
	const Value centred = _shaders.VectorMath("SUBTRACT", Value::Of(at), Value::Of(translateFirst ? pivot + offset : pivot)) iferr_return;
	NodeOutput placed;
	if (!translateFirst)
	{
		// Blender's Mapping of type Point scales, turns, then moves.
		const maxon::Int mapping = _graph.Add("ShaderNodeMapping") iferr_return;
		_graph.SetProperty(mapping, "vector_type", "POINT"_s);
		_graph.Link(centred.out, mapping, "Vector") iferr_return;
		_graph.SetInput(mapping, "Scale", inverse);
		_graph.SetInput(mapping, "Rotation", cinema::Vector(0.0, 0.0, angle));
		_graph.SetInput(mapping, "Location", cinema::Vector(-offset.x, -offset.y, 0.0));
		placed = NodeOutput { mapping, "Vector"_s };
	}
	else
	{
		const maxon::Int turn = _graph.Add("ShaderNodeVectorRotate") iferr_return;
		_graph.SetProperty(turn, "rotation_type", "Z_AXIS"_s);
		_graph.Link(centred.out, turn, "Vector") iferr_return;
		_graph.SetInput(turn, "Center", cinema::Vector(0.0));
		_graph.SetInput(turn, "Angle", angle);
		const Value scaled = _shaders.VectorMath("MULTIPLY", Value::Of(NodeOutput { turn, "Vector"_s }), Value::Of(inverse)) iferr_return;
		placed = scaled.out;
	}
	return _shaders.VectorMath("ADD", Value::Of(placed), Value::Of(pivot));
}

//----------------------------------------------------------------------------------------
// Constants and images
//----------------------------------------------------------------------------------------

// constant: its value in its colour space, sRGB by default (measured: 0.5 renders 0.214); a float- or vector-typed constant is not
// converted (0.3 renders 0.3).
maxon::Result<OctaneValue> MaterialXNode::ConstantNode()
{
	iferr_scope;
	const maxon::Bool color = _inputType == OCTANE_MX_TYPE_COLOR3 || _inputType == OCTANE_MX_TYPE_COLOR4 || _inputType == 0;
	const maxon::Int32 space = _pins.Space(MXP_COLORSPACE, IMAGETEX_SPACE_SRGB);
	if (cinema::BaseShader* const linked = _pins.Link(MXP_VALUE))
	{
		const Value value = _shaders.Evaluate(linked, OctaneShaders::Deeper(_walk)) iferr_return;
		if (value.valid)
			return value;
	}
	const cinema::Vector value = Shaped(MXP_VALUE, cinema::Vector(0.0));
	return Value::Of(color ? FromSpace(value, space) : value);
}

// image and tiledimage: Octane's own Image Texture pixel for pixel at its defaults (measured, 64 of 64 points): the file, the colour
// space (sRGB by default: a pixel of 200 renders 0.578; raw and linear 0.784), the address modes per direction ("periodic",
// "mirror", "clamp", and "constant": the default colour outside 0..1), the default colour for a missing file (the default colour as
// its numbers are, whatever the colour space: measured, 0.5 renders 0.5 in both uses); tiledimage at uv x uvtiling - uvoffset.
maxon::Result<OctaneValue> MaterialXNode::Image(maxon::Bool tiled)
{
	iferr_scope;
	const maxon::Int32 space = _pins.Space(MXP_COLORSPACE, IMAGETEX_SPACE_SRGB);
	if (_pins.Link(MXP_DEFAULT))
		_shaders.NotTranslated(FormatString("a texture in the default colour of a MaterialX image in @ is not translated; its value is used.", _channel));
	const cinema::Vector fill = Shaped(MXP_DEFAULT, cinema::Vector(0.0));
	const maxon::String name = _pins.Text(MXP_FILE);
	if (name.IsEmpty())
		return Value::Of(fill);
	maxon::String problem;
	const maxon::String path = _shaders._exporter.ResolveImagePath(name, problem) iferr_return;
	if (problem.IsPopulated())
		_shaders.NotTranslated(FormatString("a MaterialX image in @: @", _channel, problem));
	if (path.IsEmpty())
		return Value::Of(fill);

	OctaneShaders::ImageRead read;
	const maxon::Char* colorspace = "sRGB";
	switch (space)
	{
		case IMAGETEX_SPACE_NONCOLOR:
		case IMAGETEX_SPACE_LINEAR: colorspace = "Non-Color"; read.managed = false; break;
		case IMAGETEX_SPACE_ACESCG: colorspace = "ACEScg"; break;
		case IMAGETEX_SPACE_ACES2065: colorspace = "ACES2065-1"; break;
		default: break;   // sRGB; an OCIO space of its own is read as sRGB too
	}
	read.image = _shaders._exporter.GetFileImageIdAs(path, colorspace) iferr_return;
	if (read.image.IsEmpty())
		return Value::Of(fill);
	read.fill = fill;
	read.channel = _walk.channel;
	if (tiled)
	{
		// (uv x tiling - offset: measured, 61 and 63 of 64 points; (uv - offset) x tiling 32.)
		const Value uv = Coordinates(MXP_TEXCOORD) iferr_return;
		const cinema::Vector tiling = _pins.Has(MXP_UVTILING) ? _pins.VectorValue(MXP_UVTILING, cinema::Vector(1.0)) : cinema::Vector(1.0);
		const cinema::Vector offset = _pins.Has(MXP_UVOFFSET) ? _pins.VectorValue(MXP_UVOFFSET, cinema::Vector(0.0)) : cinema::Vector(0.0);
		const Value placed = _shaders.VectorMath("MULTIPLY_ADD", uv, Value::Of(cinema::Vector(tiling.x, tiling.y, 1.0)),
			Value::Of(cinema::Vector(-offset.x, -offset.y, 0.0))) iferr_return;
		read.at = placed.out;
	}
	else if (_pins.Link(MXP_TEXCOORD))
	{
		const Value uv = Coordinates(MXP_TEXCOORD) iferr_return;
		read.at = _shaders.Output(uv) iferr_return;
	}
	else
	{
		read.at = _shaders.Placement(_node, NOTOK, NOTOK, _walk, read.box, read.clip) iferr_return;
	}
	if (!tiled)
	{
		// The address modes as the Image Texture's border modes: 0 wrap, 1 the fill colour, 3 clamp, 4 mirror.
		const auto mode = [this](maxon::Int32 pin) -> maxon::Int32
		{
			const maxon::String word = _pins.Text(pin, "periodic"_s);
			return word == "mirror"_s ? 4 : (word == "clamp"_s ? 3 : (word == "constant"_s ? 1 : 0));
		};
		read.borderU = mode(MXP_UADDRESSMODE);
		read.borderV = mode(MXP_VADDRESSMODE);
	}
	Value color = _shaders.ImageNodes(read) iferr_return;
	if (_pins.Attribute(OCTANE_ATTRIBUTE_OUTPUT_TYPE, OCTANE_MX_TYPE_COLOR3) == OCTANE_MX_TYPE_FLOAT)
	{
		// A float image: its first channel.
		color = _shaders.Component(color, 0) iferr_return;
	}
	return color;
}

// ramplr (valuel at u = 0 to valuer at 1), ramptb (valueb at v = 0 to valuet at the top), ramp4 (the four corners), splitlr and
// splittb (one value below center, the other above; center counted from the left and from the bottom).
maxon::Result<OctaneValue> MaterialXNode::Ramps()
{
	iferr_scope;
	const Value uv = Coordinates(MXP_TEXCOORD) iferr_return;
	const Value u = _shaders.Component(uv, 0) iferr_return;
	const Value v = _shaders.Component(uv, 1) iferr_return;
	if (_type == MXT_SPLITLR || _type == MXT_SPLITTB)
	{
		const maxon::Bool across = _type == MXT_SPLITLR;
		const Value center = Float(MXP_CENTER, 0.5) iferr_return;
		const Value edge = _shaders.Component(center, 0) iferr_return;
		const Value above = _shaders.ScalarMath("GREATER_THAN", across ? u : v, edge) iferr_return;
		const Value low = In(across ? MXP_VALUEL : MXP_VALUEB, 0.0) iferr_return;
		const Value high = In(across ? MXP_VALUER : MXP_VALUET, 0.0) iferr_return;
		return _shaders.Lerp(above, low, high);
	}
	const Value s = Clamp01(u) iferr_return;
	const Value t = Clamp01(v) iferr_return;
	if (_type == MXT_RAMPLR || _type == MXT_RAMPTB)
	{
		const maxon::Bool across = _type == MXT_RAMPLR;
		const Value low = In(across ? MXP_VALUEL : MXP_VALUEB, 0.0) iferr_return;
		const Value high = In(across ? MXP_VALUER : MXP_VALUET, 0.0) iferr_return;
		return _shaders.Lerp(across ? s : t, low, high);
	}
	const Value bottomLeft = In(MXP_VALUEBL, 0.0) iferr_return;
	const Value bottomRight = In(MXP_VALUEBR, 0.0) iferr_return;
	const Value topLeft = In(MXP_VALUETL, 0.0) iferr_return;
	const Value topRight = In(MXP_VALUETR, 0.0) iferr_return;
	const Value bottom = _shaders.Lerp(s, bottomLeft, bottomRight) iferr_return;
	const Value top = _shaders.Lerp(s, topLeft, topRight) iferr_return;
	return _shaders.Lerp(t, bottom, top);
}

//----------------------------------------------------------------------------------------
// The noises (look-alikes: the same kind and scale of pattern, not the same pattern)
//----------------------------------------------------------------------------------------

// noise2d, noise3d, fractal2d, fractal3d as Blender's Noise Texture (fBM, not normalised: signed), one lattice cell per unit of what
// the graph feeds (the UV map, or the object's position in metres): detail = octaves - 1, roughness = diminish, the lacunarity; the
// 2D ones times 0.75 (measured on planes at 8 cells: Octane's spread 0.125 against Blender's 0.165, 7.0 against 6.5 crossings a row;
// in 3D 0.112 against 0.116). A float-typed noise is one noise, any other three different ones (measured).
maxon::Result<OctaneValue> MaterialXNode::Noise(maxon::Bool threeD, maxon::Bool fractal)
{
	iferr_scope;
	Value at;
	if (threeD && !_pins.Link(MXP_POSITION))
	{
		at = Position(true) iferr_return;
	}
	else
	{
		at = Coordinates(threeD ? MXP_POSITION : MXP_TEXCOORD) iferr_return;
	}
	const NodeOutput coordinates = _shaders.Output(at) iferr_return;
	const maxon::Int noise = _graph.Add("ShaderNodeTexNoise") iferr_return;
	_graph.SetProperty(noise, "noise_dimensions", threeD ? "3D"_s : "2D"_s);
	_graph.SetProperty(noise, "noise_type", "FBM"_s);
	_graph.SetProperty(noise, "normalize", false);
	_graph.Link(coordinates, noise, "Vector") iferr_return;
	_graph.SetInput(noise, "Scale", 1.0);
	_graph.SetInput(noise, "Detail", fractal ? maxon::Max(0.0, Constant(MXP_OCTAVES, 3.0, "the octaves") - 1.0) : 0.0);
	_graph.SetInput(noise, "Roughness", fractal ? maxon::Clamp01(Constant(MXP_DIMINISH, 0.5, "\"diminish\"")) : 0.5);
	_graph.SetInput(noise, "Lacunarity", fractal ? Constant(MXP_LACUNARITY, 2.0, "the lacunarity") : 2.0);
	_graph.SetInput(noise, "Distortion", 0.0);
	const Value raw = Value::Of(NodeOutput { noise, _inputType == OCTANE_MX_TYPE_FLOAT ? "Fac"_s : "Color"_s });
	Value amplitude = In(MXP_AMPLITUDE, 1.0) iferr_return;
	if (!threeD)
	{
		amplitude = _shaders.VectorMath("MULTIPLY", amplitude, Value::Of(0.75)) iferr_return;
	}
	Value pivot = Value::Of(0.0);
	if (!fractal)
	{
		pivot = Float(MXP_PIVOT, 0.0) iferr_return;
	}
	return _shaders.VectorMath("MULTIPLY_ADD", raw, amplitude, pivot);
}

// cellnoise2d and cellnoise3d: Blender's White Noise of the cell (measured: 8 x 8 cells at 8, spread 0.29 against 0.27).
maxon::Result<OctaneValue> MaterialXNode::CellNoise(maxon::Bool threeD)
{
	iferr_scope;
	Value at;
	if (threeD && !_pins.Link(MXP_POSITION))
	{
		at = Position(true) iferr_return;
	}
	else
	{
		at = Coordinates(threeD ? MXP_POSITION : MXP_TEXCOORD) iferr_return;
	}
	const Value cell = _shaders.VectorMath("FLOOR", at, Value()) iferr_return;
	const NodeOutput coordinates = _shaders.Output(cell) iferr_return;
	const maxon::Int noise = _graph.Add("ShaderNodeTexWhiteNoise") iferr_return;
	_graph.SetProperty(noise, "noise_dimensions", threeD ? "3D"_s : "2D"_s);
	_graph.Link(coordinates, noise, "Vector") iferr_return;
	return Value::Of(NodeOutput { noise, "Value"_s });
}

// worleynoise2d and worleynoise3d: Blender's Voronoi, Euclidean, its randomness the jitter (measured: jitter 0 a regular grid in
// both): the distance to the nearest point (F1); a vector output's second number the distance to the second nearest (F2: mean 0.698
// against 0.696); style 1 the cell's colour (seen, not compared). A third number has no counterpart (Blender has F1 and F2): F2.
maxon::Result<OctaneValue> MaterialXNode::Worley(maxon::Bool threeD)
{
	iferr_scope;
	Value at;
	if (threeD && !_pins.Link(MXP_POSITION))
	{
		at = Position(true) iferr_return;
	}
	else
	{
		at = Coordinates(threeD ? MXP_POSITION : MXP_TEXCOORD) iferr_return;
	}
	const NodeOutput coordinates = _shaders.Output(at) iferr_return;
	const maxon::Float64 jitter = maxon::Clamp01(Constant(MXP_JITTER, 1.0, "the jitter"));
	const auto voronoi = [&](const maxon::String& feature) -> maxon::Result<maxon::Int>
	{
		iferr_scope;
		const maxon::Int node = _graph.Add("ShaderNodeTexVoronoi") iferr_return;
		_graph.SetProperty(node, "voronoi_dimensions", threeD ? "3D"_s : "2D"_s);
		_graph.SetProperty(node, "distance", "EUCLIDEAN"_s);
		_graph.SetProperty(node, "feature", feature);
		_graph.SetProperty(node, "normalize", false);
		_graph.Link(coordinates, node, "Vector") iferr_return;
		_graph.SetInput(node, "Scale", 1.0);
		_graph.SetInput(node, "Detail", 0.0);
		_graph.SetInput(node, "Randomness", jitter);
		return node;
	};
	const maxon::Int nearest = voronoi("F1"_s) iferr_return;
	if (Constant(MXP_STYLE, 0.0, "the style") >= 0.5)
		return Value::Of(NodeOutput { nearest, "Color"_s });
	const Value first = Value::Of(NodeOutput { nearest, "Distance"_s });
	if (_pins.Attribute(OCTANE_ATTRIBUTE_OUTPUT_TYPE, OCTANE_MX_TYPE_VECTOR3) == OCTANE_MX_TYPE_FLOAT)
		return first;
	const maxon::Int second = voronoi("F2"_s) iferr_return;
	const Value next = Value::Of(NodeOutput { second, "Distance"_s });
	return _shaders.Combine(first, next, next);
}

// The roughness helpers, as values (a lobe's roughness pin reads them through: octane_materialx.cpp): each gives the microfacet's
// alpha as (alpha x, alpha y, 0): roughness_dual r^2 per component, roughness_anisotropy r^2 and glossiness_anisotropy (1 - g)^2
// (measured: roughness 0.447 is the ball of alpha 0.20; their anisotropy rendered nothing in Octane and is named).
maxon::Result<OctaneValue> MaterialXNode::RoughnessHelper()
{
	iferr_scope;
	Value amount;
	if (_type == MXT_ROUGHNESS_DUAL)
	{
		amount = In(MXB_P_ROUGHNESS, 0.0) iferr_return;
	}
	else
	{
		if (_pins.Link(MXB_P_ANISOTROPY) || _pins.Number(MXB_P_ANISOTROPY, 0.0) != 0.0)
			_shaders.NotTranslated("the anisotropy of a roughness_anisotropy or glossiness_anisotropy node is not translated (Octane rendered none from it when "
				"measured); the lobe is isotropic."_s);
		amount = Float(_type == MXT_GLOSSINESS_ANISOTROPY ? MXP_GLOSSINESS : MXB_P_ROUGHNESS, 0.0) iferr_return;
		if (_type == MXT_GLOSSINESS_ANISOTROPY)
		{
			amount = _shaders.VectorMath("SUBTRACT", Value::Of(1.0), amount) iferr_return;
		}
	}
	const Value alpha = _shaders.VectorMath("MULTIPLY", amount, amount) iferr_return;
	const Value x = _shaders.Component(alpha, 0) iferr_return;
	const Value y = _shaders.Component(alpha, 1) iferr_return;
	return _shaders.Combine(x, y, Value::Of(0.0));
}

//----------------------------------------------------------------------------------------
// The dispatch
//----------------------------------------------------------------------------------------

maxon::Result<OctaneValue> MaterialXNode::Read()
{
	for (const MxMath& row : MX_MATH)
	{
		if (row.type == _type)
			return Arithmetic(row);
	}
	switch (_type)
	{
		case MXT_SQRT: case MXT_LN: case MXT_ATAN2: case MXT_SAFEPOWER: case MXT_CLAMP: case MXT_INVERT: case MXT_MIX: case MXT_CONTRAST:
		case MXT_REMAP: case MXT_RANGE: case MXT_SMOOTHSTEP:
			return Shaping();
		case MXT_COMBINE2: case MXT_COMBINE3: case MXT_COMBINE4: case MXT_COMBINE2_VECTOR2FLOAT: case MXT_COMBINE2_VECTOR2VECTOR2:
		case MXT_COMBINE2_VECTOR3FLOAT: case MXT_COMBINE2_COLOR3FLOAT: case MXT_CONVERT: case MXT_PREMULT: case MXT_UNPREMULT:
		case MXT_EXTRACT2: case MXT_EXTRACT3: case MXT_EXTRACT4: case MXT_NORMALIZE: case MXT_MAGNITUDE: case MXT_DOTPRODUCT:
		case MXT_CROSSPRODUCT: case MXT_DISTANCE: case MXT_LUMINANCE: case MXT_SATURATE: case MXT_RGBTOHSV: case MXT_HSVTORGB:
		case MXT_HSVADJUST:
			return Channels();
		case MXT_COLORCORRECT: return ColorCorrect();
		case MXT_PLUS: case MXT_MINUS: case MXT_DIFFERENCE: case MXT_SCREEN: case MXT_OVERLAY: case MXT_BURN: case MXT_DODGE:
			return Compositing();
		case MXT_IFGREATER: case MXT_IFGREATEREQ: case MXT_IFEQUAL: case MXT_SWITCH:
			return Conditionals();
		case MXT_TEXCOORD:
			if (_pins.Integer(MXP_INDEX, 0) != 0)
				_shaders.NotTranslated(FormatString("a texcoord node in @ reads a UV set other than the first, which is not translated; it reads the first.", _channel));
			return Uv();
		case MXT_POSITION: case MXT_NORMAL: case MXT_TANGENT: return Geometry();
		case MXT_PLACE2D: case MXT_ROTATE2D: return Place2d();
		case MXT_CONSTANT: return ConstantNode();
		case MXT_IMAGE: return Image(false);
		case MXT_TILEDIMAGE: return Image(true);
		case MXT_RAMPLR: case MXT_RAMPTB: case MXT_RAMP4: case MXT_SPLITLR: case MXT_SPLITTB: return Ramps();
		case MXT_NOISE2D: return Noise(false, false);
		case MXT_NOISE3D: return Noise(true, false);
		case MXT_FRACTAL2D: return Noise(false, true);
		case MXT_FRACTAL3D: return Noise(true, true);
		case MXT_CELLNOISE2D: return CellNoise(false);
		case MXT_CELLNOISE3D: return CellNoise(true);
		case MXT_WORLEYNOISE2D: return Worley(false);
		case MXT_WORLEYNOISE3D: return Worley(true);
		case MXT_ROUGHNESS_DUAL: case MXT_ROUGHNESS_ANISOTROPY: case MXT_GLOSSINESS_ANISOTROPY: return RoughnessHelper();
		case MXT_NORMALMAP:
			// A normal, not a value: a lobe's Normal pin reads it (octane_materialx.cpp).
			_shaders.NotTranslated(FormatString("a MaterialX normalmap node in @ is translated only in a BSDF node's Normal pin; here it is left out.", _channel));
			return Value();
		default: break;
	}
	return NotTranslated();
}

maxon::Result<OctaneValue> OctaneShaders::MaterialXTexture(cinema::BaseShader* shader, const Walk& walk)
{
	MaterialXNode node(*this, shader, walk);
	return node.Read();
}

} // namespace cyclesrender
