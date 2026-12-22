// SPDX-License-Identifier: Apache-2.0
// Octane's colour shaders (octane_nodes.h): Color Correction and the Gradient map, each measured against Octane's render (0.4.0;
// docs/reference/c4d-sdk.md, "Octane").

#include "c4d.h"
#include "customgui_gradient.h"

#include "../scene/octane_ids.h"
#include "../scene/parameters.h"
#include "../session/json_writer.h"
#include "material_export.h"
#include "octane_nodes.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
// Color Correction
//----------------------------------------------------------------------------------------

// The contrast's S-curve: 0.5 + 0.5 tanh(k (2x - 1)) / tanh(k), symmetric about 0.5 (measured: x and 1 - x go to y and 1 - y).
// Its k at contrast c, fitted to Octane's render at x = 0.25: 0.25: 0.248, 0.5: 0.479, 1: 0.905,
// 2: 1.54, 4: 2.305, 10: 3.335. A look-alike: the fit leaves 0.01 up to a contrast of 1; above that Octane's curve is steeper
// near 0.5 and flatter near 0 and 1 than one k gives (contrast 10: 0.124 at x = 0.4 against 0.208).
static maxon::Float64 ContrastK(maxon::Float64 contrast)
{
	static const maxon::Float64 TABLE[][2] = { { 0.0, 0.0 }, { 0.25, 0.248 }, { 0.5, 0.479 }, { 1.0, 0.905 }, { 2.0, 1.54 }, { 4.0, 2.305 }, { 10.0, 3.335 } };
	const maxon::Int count = sizeof(TABLE) / sizeof(TABLE[0]);
	if (contrast <= 0.0)
		return 0.0;
	if (contrast >= TABLE[count - 1][0])
		return TABLE[count - 1][1] * maxon::Sqrt(contrast / TABLE[count - 1][0]);
	for (maxon::Int i = 1; i < count; ++i)
	{
		if (contrast <= TABLE[i][0])
		{
			const maxon::Float64 f = (contrast - TABLE[i - 1][0]) / (TABLE[i][0] - TABLE[i - 1][0]);
			return TABLE[i - 1][1] + (TABLE[i][1] - TABLE[i - 1][1]) * f;
		}
	}
	return TABLE[count - 1][1];
}

maxon::Result<OctaneValue> OctaneShaders::SCurve(const OctaneValue& x, maxon::Float64 k)
{
	iferr_scope;
	// 0.5 + 0.5 tanh(k (2x - 1)) / tanh(k), on a grey.
	const maxon::Float64 e = maxon::Exp(2.0 * k);
	const maxon::Float64 scale = 0.5 * (e + 1.0) / (e - 1.0);   // 0.5 / tanh(k)
	const OctaneValue u = ScalarMath("MULTIPLY_ADD", x, OctaneValue::Of(2.0 * k), OctaneValue::Of(-k)) iferr_return;
	const OctaneValue curved = ScalarMath("TANH", u) iferr_return;
	return ScalarMath("MULTIPLY_ADD", curved, OctaneValue::Of(scale), OctaneValue::Of(0.5));
}

maxon::Result<OctaneValue> OctaneShaders::ColorCorrection(cinema::BaseShader* shader, const Walk& walk)
{
	iferr_scope;
	// Measured (0.4.0) on (0.6, 0.3, 0.15) and others, each setting alone and in pairs: invert is 1 - x; hue turns the HSV hue
	// by hue x 180 degrees (0.25: +45); saturation moves towards the Rec.709 luminance (0: (0.8, 0.1, 0.1) gives 0.2488, the
	// luminance; 0.5 and 2 lerp and extrapolate); brightness, gain and 2^exposure multiply; gamma is x^gamma (2.2: 0.6 gives 0.325);
	// contrast is an S-curve about 0.5 (ContrastK). Their order, from the pairs: invert, hue, saturation, brightness, gamma,
	// contrast, gain and exposure; the mask then mixes the input (before the invert) with the result. An empty input is a grey of
	// 0.7 (measured).
	const OctaneValue input = Pin(shader, CC_TEXTURE, walk, cinema::Vector(0.7)) iferr_return;
	OctaneValue color = input;
	if (GetBoolParameter(shader, CC_INVERT, false))
	{
		color = VectorMath("SUBTRACT", OctaneValue::Of(1.0), color) iferr_return;
	}
	const maxon::Float64 hue = GetFloatParameter(shader, CC_HUE, 0.0);
	if (hue != 0.0)
	{
		// Blender's Hue/Saturation/Value turns the HSV hue as Octane does, 0.5 for none and one turn for 1.
		maxon::Float64 turn = 0.5 + hue * 0.5;
		turn -= maxon::Floor(turn);
		const NodeOutput in = Output(color) iferr_return;
		const maxon::Int hsv = _graph.Add("ShaderNodeHueSaturation") iferr_return;
		_graph.SetInput(hsv, "Hue", turn);
		_graph.SetInput(hsv, "Saturation", 1.0);
		_graph.SetInput(hsv, "Value", 1.0);
		_graph.SetInput(hsv, "Fac", 1.0);
		_graph.Link(in, hsv, "Color") iferr_return;
		color = OctaneValue::Of(NodeOutput { hsv, "Color"_s });
	}
	const maxon::Float64 saturation = GetFloatParameter(shader, CC_SATURATION, 1.0);
	if (saturation != 1.0)
	{
		const OctaneValue luminance = Dot(color, Luminance()) iferr_return;
		color = Lerp(OctaneValue::Of(saturation), luminance, color) iferr_return;
	}
	const OctaneValue brightness = PinNumber(shader, CC_BRIGHTNESS, CC_BRIGHTNESS_LINK, walk, 1.0) iferr_return;
	if (!brightness.IsConstant() || brightness.value != cinema::Vector(1.0))
	{
		color = VectorMath("MULTIPLY", color, brightness) iferr_return;
	}
	const maxon::Float64 gamma = GetFloatParameter(shader, CC_GAMMA, 1.0);
	if (gamma != 1.0 && gamma > 0.0)
	{
		if (color.IsConstant())
		{
			const cinema::Vector& v = color.value;
			color = OctaneValue::Of(cinema::Vector(v.x > 0.0 ? maxon::Pow(v.x, gamma) : 0.0, v.y > 0.0 ? maxon::Pow(v.y, gamma) : 0.0,
				v.z > 0.0 ? maxon::Pow(v.z, gamma) : 0.0));
		}
		else
		{
			const maxon::Int power = _graph.Add("ShaderNodeGamma") iferr_return;
			_graph.Link(color.out, power, "Color") iferr_return;
			_graph.SetInput(power, "Gamma", gamma);
			color = OctaneValue::Of(NodeOutput { power, "Color"_s });
		}
	}
	const maxon::Float64 contrast = GetFloatParameter(shader, CC_CONTRAST, 0.0);
	const maxon::Float64 k = ContrastK(contrast);
	if (k > 1e-6)
	{
		// Per component.
		OctaneValue parts[3];
		for (maxon::Int i = 0; i < 3; ++i)
		{
			const OctaneValue x = Component(color, i) iferr_return;
			parts[i] = SCurve(x, k) iferr_return;
		}
		color = Combine(parts[0], parts[1], parts[2]) iferr_return;
		NotTranslated(FormatString("the contrast of a Color correction node in @ is translated as a look-alike (an S-curve close to Octane's).",
			maxon::String(walk.channel)));
	}
	const maxon::Float64 factor = GetFloatParameter(shader, CC_GAIN, 1.0) * maxon::Pow(2.0, GetFloatParameter(shader, CC_EXPOSURE, 0.0));
	if (factor != 1.0)
	{
		color = VectorMath("MULTIPLY", color, OctaneValue::Of(factor)) iferr_return;
	}
	const maxon::Float64 mask = GetFloatParameter(shader, CC_MASK, 1.0);
	if (mask != 1.0)
	{
		color = Lerp(OctaneValue::Of(maxon::Clamp01(mask)), input, color) iferr_return;
	}
	return color;
}

//----------------------------------------------------------------------------------------
// Gradient map
//----------------------------------------------------------------------------------------

namespace
{
struct Knot
{
	maxon::Float64 position = 0.0;
	cinema::Vector color;
};
}

// The gradient's colour at t as Octane interpolates (measured on three knots, 0.4.0): 0 constant (the knot on the left),
// 1 linear, 2 smooth step (3f^2 - 2f^3 within a segment), 3 Hermite with the finite-difference tangents (p[k+1] - p[k-1]) /
// (t[k+1] - t[k-1]), one-sided at the ends (0.125 between knots at 0 and 0.5: 0.234 measured, 0.234 computed); held at the ends.
static cinema::Vector GradientAt(const maxon::BaseArray<Knot>& knots, maxon::Int32 interpolation, maxon::Float64 t)
{
	const maxon::Int count = knots.GetCount();
	if (t <= knots[0].position)
		return knots[0].color;
	if (t >= knots[count - 1].position)
		return knots[count - 1].color;
	maxon::Int i = 0;
	while (i < count - 2 && t >= knots[i + 1].position)
		++i;
	const Knot& a = knots[i];
	const Knot& b = knots[i + 1];
	const maxon::Float64 width = b.position - a.position;
	const maxon::Float64 f = width > 0.0 ? (t - a.position) / width : 1.0;
	switch (interpolation)
	{
		case 0: return a.color;
		case 2: return a.color + (b.color - a.color) * (f * f * (3.0 - 2.0 * f));
		case 3:
		{
			auto tangent = [&knots, count](maxon::Int k) -> cinema::Vector
			{
				const maxon::Int lo = k > 0 ? k - 1 : k;
				const maxon::Int hi = k + 1 < count ? k + 1 : k;
				const maxon::Float64 span = knots[hi].position - knots[lo].position;
				return span > 0.0 ? (knots[hi].color - knots[lo].color) / span : cinema::Vector(0.0);
			};
			const maxon::Float64 f2 = f * f, f3 = f2 * f;
			return a.color * (2.0 * f3 - 3.0 * f2 + 1.0) + tangent(i) * (width * (f3 - 2.0 * f2 + f)) + b.color * (-2.0 * f3 + 3.0 * f2)
				+ tangent(i + 1) * (width * (f3 - f2));
		}
		default: return a.color + (b.color - a.color) * f;
	}
}

maxon::Result<OctaneValue> OctaneShaders::GradientTexture(cinema::BaseShader* shader, const Walk& walk)
{
	iferr_scope;
	const cinema::GeData data = GetParameterData(shader, GRADMAP_GRADIENT);
	const cinema::Gradient* const gradient = static_cast<const cinema::Gradient*>(data.GetCustomDataTypeI(CUSTOMDATATYPE_GRADIENT));
	if (!gradient || gradient->GetKnotCount() < 1)
	{
		NotTranslated(FormatString("a Gradient map in @ has no gradient; the channel's own value is used.", maxon::String(walk.channel)));
		return OctaneValue();
	}
	if (GetIntParameter(shader, GRADMAP_SPACE, 0) == 1)
	{
		NotTranslated(FormatString("a Gradient map in @ interpolates in a perceptual space, which is translated as the physical one (measured: within 0.02).",
			maxon::String(walk.channel)));
	}

	// The position: the Rec.709 luminance of the input (measured: (0.6, 0.2, 0.1) sits at 0.278), held at the ends; without an
	// input the middle, 0.5 (measured: a black-to-white gradient renders 0.5 all over).
	OctaneValue t = OctaneValue::Of(0.5);
	if (GetShaderParameter(shader, GRADMAP_INPUT, _exporter.GetDocument()))
	{
		const OctaneValue input = Pin(shader, GRADMAP_INPUT, walk, cinema::Vector(0.5)) iferr_return;
		t = Dot(input, Luminance()) iferr_return;
	}
	return GradientRamp(gradient, GetIntParameter(shader, GRADMAP_INTERPOLATION, 1), t);
}

maxon::Result<OctaneValue> OctaneShaders::GradientRamp(const cinema::Gradient* gradient, maxon::Int32 interpolation, const OctaneValue& t)
{
	iferr_scope;
	if (!gradient || gradient->GetKnotCount() < 1)
		return OctaneValue();
	// The knots are Cinema 4D colours (measured: in an OCIO document Octane takes them in the render space, ACEScg, unlike its own
	// colour parameters), brought into the walk's Rec.709 here.
	const cinema::Vector red = Color(cinema::Vector(1.0, 0.0, 0.0));
	const cinema::Vector green = Color(cinema::Vector(0.0, 1.0, 0.0));
	const cinema::Vector blue = Color(cinema::Vector(0.0, 0.0, 1.0));
	const cinema::Matrix toRec709 = ~cinema::Matrix(cinema::Vector(0.0), red, green, blue);
	maxon::BaseArray<Knot> knots;
	for (maxon::Int32 i = 0; i < gradient->GetKnotCount(); ++i)
	{
		const maxon::GradientKnot knot = gradient->GetKnot(i);
		Knot made;
		made.position = knot.pos;
		made.color = toRec709 * _exporter.GetColors().Input(cinema::Vector(knot.col.r, knot.col.g, knot.col.b) * knot.brightness);
		knots.Append(made) iferr_return;
	}
	for (maxon::Int i = 1; i < knots.GetCount(); ++i)
	{
		for (maxon::Int j = i; j > 0 && knots[j].position < knots[j - 1].position; --j)
			std::swap(knots[j], knots[j - 1]);
	}
	if (t.IsConstant())
		return OctaneValue::Of(GradientAt(knots, interpolation, t.value.x));

	// Constant, linear and smooth step are Blender's Constant, Linear and Ease ramps; Hermite is sampled at 32 positions. A Color
	// Ramp holds no negative colour (a knot of the render space can be one in Rec.709): the stops are raised by the lowest component
	// and the ramp's output lowered again.
	maxon::Float64 lowest = 0.0;
	for (maxon::Int step = 0; step <= 64; ++step)
	{
		const cinema::Vector color = GradientAt(knots, interpolation, knots[0].position + (knots[knots.GetCount() - 1].position - knots[0].position) * maxon::Float64(step) / 64.0);
		lowest = maxon::Min(lowest, maxon::Min(color.x, maxon::Min(color.y, color.z)));
	}
	for (const Knot& knot : knots)
		lowest = maxon::Min(lowest, maxon::Min(knot.color.x, maxon::Min(knot.color.y, knot.color.z)));
	const cinema::Vector raise(-lowest);
	const maxon::Char* kind = interpolation == 0 ? "CONSTANT" : (interpolation == 2 ? "EASE" : "LINEAR");
	JsonWriter ramp;
	ramp.BeginObject();
	ramp.BeginArray("elements");
	if (interpolation == 3 || knots.GetCount() > 32)
	{
		if (knots.GetCount() > 32)
			NotTranslated("a gradient of more than 32 knots is translated by 32 colours evenly along it, blended linearly (Blender's Color Ramp holds 32)."_s);
		kind = "LINEAR";
		const maxon::Float64 first = knots[0].position;
		const maxon::Float64 last = knots[knots.GetCount() - 1].position;
		const maxon::Int steps = last > first ? 31 : 0;
		for (maxon::Int step = 0; step <= steps; ++step)
		{
			const maxon::Float64 position = steps ? first + (last - first) * maxon::Float64(step) / maxon::Float64(steps) : first;
			const cinema::Vector color = GradientAt(knots, interpolation, position) + raise;
			const maxon::Float64 element[5] = { position, color.x, color.y, color.z, 1.0 };
			ramp.Floats(nullptr, element, 5);
		}
	}
	else
	{
		for (const Knot& knot : knots)
		{
			const cinema::Vector color = knot.color + raise;
			const maxon::Float64 element[5] = { knot.position, color.x, color.y, color.z, 1.0 };
			ramp.Floats(nullptr, element, 5);
		}
	}
	ramp.EndArray();
	ramp.String("interpolation", maxon::String(kind));
	ramp.EndObject();
	const maxon::Int node = _graph.Add("ShaderNodeValToRGB") iferr_return;
	_graph.SetPropertyJson(node, "color_ramp", ramp.GetText());
	_graph.Link(t.out, node, "Fac") iferr_return;
	const OctaneValue ramped = OctaneValue::Of(NodeOutput { node, "Color"_s });
	if (lowest >= 0.0)
		return ramped;
	return VectorMath("SUBTRACT", ramped, OctaneValue::Of(raise));
}

} // namespace cyclesrender
