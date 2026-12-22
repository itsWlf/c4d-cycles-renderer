// SPDX-License-Identifier: Apache-2.0
// A material of Cycles nodes written as Octane materials (octane_writer.h). Reading order: the values (a constant or an Octane
// shader made), making shaders and setting their parameters and OpenPBR's pins, the arithmetic every node kind is built of, the
// walk over the Cycles graph from the Material Output's Surface (SurfaceOf: the BSDFs and shader mixes as materials; ValueOf:
// everything that gives a colour, a number or a vector), then Write. Each rule is the forward translation's read backwards; where it
// sits there is named, and docs/reference/c4d-sdk.md, "Converting to an Octane material", has what was measured.
//
// Octane computes in linear Rec.709 (the forward walk does too, octane_nodes.h): a constant colour of the Cycles graph (render-space
// numbers) is brought into Rec.709 here, and the forward translation brings the walk's result back into the render space. A constant is
// calculated on as Cycles does (on the render space's numbers) and held at 0 only where it is written into a parameter. Linear
// steps (mixing, adding, scaling by a number) give the same either way; a step per channel on colours (a product of two colours, a
// power, a clamp, a channel, a hue) is computed in Rec.709 by Octane and in the render space by Cycles, which differ where the render
// space is not Rec.709 (ACEScg, the default): said once per material. A Non-Color picture is the exception: its numbers are the file's
// in both programs, so no matrix belongs between them (Value::data).
//
// A Cycles node that feeds several inputs of one material is made once and linked from each (Octane takes one shader linked from
// several parameters and shaders, measured: docs/reference/c4d-sdk.md, "Converting to an Octane material"). Each material of a
// conversion (a Mix material's parts) has shaders of its own.

#include "c4d.h"
#include "c4d_basematerial.h"
#include "customgui_gradient.h"
#include "maxon/hashmap.h"

#include "../scene/coords.h"
#include "../scene/document_colors.h"
#include "../scene/octane_ids.h"
#include "../sdk_compat.h"
#include "octane_writer.h"

namespace cyclesrender
{

static const maxon::Int MAX_DEPTH = 64;
/// More shaders than this in one conversion is taken for a graph that branches too often to copy per use.
static const maxon::Int MAX_SHADERS = 4000;
/// The same for the BSDFs and shader mixes: each place one is used makes materials of its own (a Mix Shader with a Transparent BSDF, or
/// an Add Shader with an Emission, changes the material it is given), so a shared one is converted once per use.
static const maxon::Int MAX_SURFACES = 1000;
/// The bound a Clamp shader is given for "no bound" (measured: Minimum, Maximum, Darken and Lighten render right with it).
static const maxon::Float64 UNBOUNDED = 1.0e6;
/// The forward translation's Perlin look-alike (octane_noise.cpp): Blender's noise at 10.45 times the UV coordinates.
static const maxon::Float64 OCTANE_PERLIN_FREQUENCY = 10.45;

static maxon::Int g_pinsWrittenDirectly = 0;

maxon::Int GetOctanePinsWrittenDirectly()
{
	return g_pinsWrittenDirectly;
}

// The writer's own types, in an unnamed namespace: redshift_writer.cpp has a Surface of its own in this namespace, and two classes of
// one name break the one-definition rule (measured: the linker took one copy constructor for both, and the Redshift writer crashed).
namespace
{

// A value: a constant (a colour of linear Rec.709, or a number in x, y and z), or the output of an Octane shader made; or none, where
// the Cycles node has no Octane counterpart (failed: a constant is a value like any other).
struct Value
{
	cinema::BaseShader* shader = nullptr;
	cinema::Vector value;        ///< a constant's; a colour outside Rec.709 has a negative part here (held at 0 when written)
	maxon::Bool grey = true;     ///< equal channels (a number, a grey): the same in Rec.709 and the render space
	maxon::Bool data = false;    ///< a shader whose channels are the Cycles node's own numbers, not a colour of Rec.709 (a Non-Color picture)
	maxon::Bool failed = false;  ///< no value: OctaneWriter::_problem says why

	maxon::Bool IsConstant() const { return shader == nullptr; }
	/// True when Octane's channels are Cycles' numbers as they stand.
	maxon::Bool IsPlain() const { return grey || data; }
	static Value Number(maxon::Float64 x) { Value v; v.value = cinema::Vector(x); return v; }
	static Value Of(cinema::BaseShader* made, maxon::Bool isGrey, maxon::Bool isData = false)
	{
		Value v;
		v.shader = made;
		v.grey = isGrey;
		v.data = isData && !isGrey;
		return v;
	}
	static Value Failed() { Value v; v.failed = true; return v; }
};

// What came of one Cycles output, kept for every other input it feeds.
struct Memo
{
	Value value;
	maxon::String problem;       ///< why the value failed
	maxon::Bool active = false;  ///< being evaluated: met again, the nodes are wired in a loop
};

// A closure as an Octane material made for it.
struct Surface
{
	cinema::BaseMaterial* material = nullptr;
	/// An OpenPBR made for this closure alone without emission: an Add Shader with an Emission gives it its emission.
	maxon::Bool emissionFree = false;

	maxon::Bool IsValid() const { return material != nullptr; }
};

class OctaneWriter
{
public:
	OctaneWriter(MaterialExporter& exporter, const CyclesGraphView& view, const ConvertFromCyclesOptions& options, ConvertReport& report)
		: _exporter(exporter), _view(view), _options(options), _report(report), _notes(view.GetName(), report), _colors(exporter.GetColors()) { }

	~OctaneWriter()
	{
		for (cinema::BaseMaterial* material : _materials)
			cinema::BaseMaterial::Free(material);
	}

	maxon::Result<void> Write(maxon::BaseArray<cinema::BaseMaterial*>& made);

private:
	// The material shaders are inserted into while one is written (saved and given back by Target).
	class Target
	{
	public:
		Target(OctaneWriter& writer, cinema::BaseMaterial* material) : _writer(writer), _previous(writer._target) { writer._target = material; }
		~Target() { _writer._target = _previous; }
	private:
		OctaneWriter& _writer;
		cinema::BaseMaterial* _previous;
	};

	maxon::String Words(maxon::Int node) const { return _view.Words(node); }

	// --- making
	maxon::Result<cinema::BaseMaterial*> NewMaterial(maxon::Int32 type, maxon::Int cyclesNode);
	maxon::Result<cinema::BaseShader*> Make(maxon::Int32 type, maxon::Int cyclesNode = NOTOK);
	void Set(cinema::BaseList2D* node, maxon::Int32 id, const cinema::GeData& data);
	void SetLink(cinema::BaseList2D* node, maxon::Int32 id, cinema::BaseList2D* linked);
	maxon::Result<void> SetPin(cinema::BaseMaterial* material, maxon::Int32 pin, const cinema::GeData& data, maxon::Int32 dtype);
	maxon::Result<void> Pin(cinema::BaseMaterial* material, maxon::Int32 pin, const Value& value, maxon::Bool color);
	maxon::Result<void> PinLink(cinema::BaseMaterial* material, maxon::Int32 pin, cinema::BaseShader* shader);
	maxon::Result<cinema::BaseShader*> AsShader(const Value& value);
	maxon::Result<void> Link(cinema::BaseList2D* owner, maxon::Int32 linkId, const Value& value);
	maxon::Result<void> Pair(cinema::BaseList2D* owner, maxon::Int32 valueId, maxon::Int32 linkId, const Value& value);

	// --- colours and arithmetic (constants folded)
	cinema::Vector Held(const cinema::Vector& rec709);
	Value Constant(const cinema::Vector& own, maxon::Bool grey) const;
	cinema::Vector Numbers(const Value& x) const;
	cinema::Vector OctaneWeights(const Value& x, const cinema::Vector& weights) const;
	void PerChannel(const Value& a, const Value* b = nullptr, const Value* c = nullptr);
	maxon::Result<Value> Arith(maxon::Int32 kind, const Value& a, const Value& b, maxon::Int cyclesNode = NOTOK);
	maxon::Result<Value> Lerp(const Value& factor, const Value& a, const Value& b, maxon::Int cyclesNode = NOTOK);
	maxon::Result<Value> Clamped(const Value& x, const Value& low, const Value& high, maxon::Int cyclesNode = NOTOK);
	maxon::Result<Value> Inverted(const Value& x, maxon::Int cyclesNode = NOTOK);
	maxon::Result<Value> Power(const Value& x, maxon::Float64 exponent, maxon::Int cyclesNode = NOTOK);
	maxon::Result<Value> Luminance(const Value& x, maxon::Int cyclesNode = NOTOK);
	maxon::Result<Value> WeightedSum(const Value& x, const cinema::Vector& u, maxon::Int cyclesNode = NOTOK);
	cinema::Vector RenderRow(maxon::Int index) const;
	maxon::Result<Value> Channel(const Value& x, maxon::Int index, maxon::Int cyclesNode = NOTOK);
	maxon::Result<Value> Merged(const Value (&parts)[3], maxon::Int cyclesNode = NOTOK);
	maxon::Result<Value> Combined(const Value (&parts)[3], maxon::Int cyclesNode = NOTOK);

	// --- the walk
	maxon::String KeyOf(const NodeOutput& from) const;
	maxon::Result<Value> Input(maxon::Int node, const maxon::Char* input, maxon::Int depth, maxon::Bool luminanceTaken = false);
	maxon::Result<Value> AsNumber(const NodeOutput& from, const Value& x, maxon::Bool luminanceTaken);
	maxon::Result<void> CombineInputs(maxon::Int node, maxon::Int depth, Value (&parts)[3]);
	maxon::Result<Value> ValueOf(const NodeOutput& from, maxon::Int depth);
	maxon::Result<Value> MakeValue(const NodeOutput& from, maxon::Int depth);
	maxon::Result<Value> Texture(const NodeOutput& from);
	maxon::Result<cinema::BaseShader*> Placement(const UvPlacement& placement, maxon::Float64 centre, maxon::Float64 frequency, maxon::Int node,
		const maxon::Char* what);
	maxon::Result<Value> Ramp(const NodeOutput& from, maxon::Int depth);
	maxon::Result<Value> Noise(const NodeOutput& from);
	maxon::Result<Value> Mix(const NodeOutput& from, maxon::Int depth);
	maxon::Result<Value> MathNode(const NodeOutput& from, maxon::Int depth);
	maxon::Result<Value> VectorMathNode(const NodeOutput& from, maxon::Int depth);
	maxon::Result<Value> ColorNode(const NodeOutput& from, maxon::Int depth, maxon::Bool& handled);

	maxon::Bool OwnOpenPbr(const NodeOutput& from) const;
	maxon::Result<Surface> SurfaceOf(const NodeOutput& from, maxon::Int depth);
	maxon::Result<Surface> MakeSurface(const NodeOutput& from, maxon::Int depth);
	maxon::Result<Surface> OpenPbr(maxon::Int node, maxon::Int depth);
	maxon::Result<Surface> Lobe(maxon::Int node, maxon::Int depth);
	maxon::Result<Surface> MixShader(maxon::Int node, maxon::Int depth);
	maxon::Result<Surface> AddShader(maxon::Int node, maxon::Int depth);
	maxon::Result<void> NormalOf(cinema::BaseMaterial* material, maxon::Int node, const maxon::Char* input, maxon::Bool coat, maxon::Int depth);
	maxon::Result<void> Emission(cinema::BaseMaterial* material, const Value& strength, const Value& color);
	maxon::Result<void> Displacement(cinema::BaseMaterial* material, const NodeOutput& from);

	MaterialExporter& _exporter;
	const CyclesGraphView& _view;
	const ConvertFromCyclesOptions& _options;
	ConvertReport& _report;
	ConvertNotes _notes;
	const DocumentColors& _colors;
	maxon::BaseArray<cinema::BaseMaterial*> _materials;   ///< every material made, in the order made; owned until handed over
	maxon::BaseArray<maxon::String> _labels;              ///< the Cycles node's name of each (empty: none)
	cinema::BaseMaterial* _target = nullptr;              ///< the material the shaders made now go into
	maxon::Int _shaders = 0;
	maxon::Int _surfaces = 0;                             ///< how many times SurfaceOf walked into a shader
	maxon::BaseArray<maxon::Int> _surfacePath;            ///< the shaders being walked, from the Material Output on
	maxon::HashMap<maxon::String, Memo> _values;          ///< what came of (material, Cycles node, output), a failure too
	maxon::Bool _unconfirmed = false;                     ///< a parameter Octane did not take has been named
	maxon::String _problem;                               ///< why the last ValueOf or SurfaceOf gave nothing; empty: already said
};

// ---- Making materials and shaders --------------------------------------------------------------------------------------------

maxon::Result<cinema::BaseMaterial*> OctaneWriter::NewMaterial(maxon::Int32 type, maxon::Int cyclesNode)
{
	iferr_scope;
	cinema::BaseMaterial* material = cinema::BaseMaterial::Alloc(type);
	if (!material)
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, FormatString("Octane's material @ could not be made (is Octane loaded?)", type));
	iferr (_materials.Append(material))
	{
		cinema::BaseMaterial::Free(material);
		return err;
	}
	_labels.Append(_options.names && cyclesNode != NOTOK ? _view.GetLabel(cyclesNode) : maxon::String()) iferr_return;
	++_report.nodes;
	return material;
}

maxon::Result<cinema::BaseShader*> OctaneWriter::Make(maxon::Int32 type, maxon::Int cyclesNode)
{
	iferr_scope;
	if (!_target)
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, "an Octane shader made outside a material"_s);
	if (++_shaders > MAX_SHADERS)
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, FormatString("more than @ Octane shaders: the graph branches too often to be copied per use", MAX_SHADERS));
	cinema::BaseShader* const shader = cinema::BaseShader::Alloc(type);
	if (!shader)
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, FormatString("Octane's shader @ could not be made (is Octane loaded?)", type));
	// Every shader into the material that uses it, a shader's shaders too (as the measurements from Python and Octane's own tests do; the
	// forward walk reads either).
	_target->InsertShader(shader);
	if (_options.names && cyclesNode != NOTOK && _view.GetLabel(cyclesNode).IsPopulated())
		shader->SetName(_view.GetLabel(cyclesNode));
	++_report.nodes;
	return shader;
}

// SetParameter answers whether the parameter was set; a plugin may answer no for one it did take, so the line says no more than that. The
// first is named: another version of Octane that knows a parameter by another id would refuse it in every shader of the kind.
void OctaneWriter::Set(cinema::BaseList2D* node, maxon::Int32 id, const cinema::GeData& data)
{
	if (node->SetParameter(CreateDescID(cinema::DescLevel(id)), data, cinema::DESCFLAGS_SET::NONE) || _unconfirmed)
		return;
	_unconfirmed = true;
	_notes.Say(FormatString("Octane did not confirm a setting written into its \"@\" (parameter @); if the converted material looks different, compare "
		"that node's settings with the Cycles node's.", node->GetTypeName(), id)) iferr_ignore("Said once at most.");
}

void OctaneWriter::SetLink(cinema::BaseList2D* node, maxon::Int32 id, cinema::BaseList2D* linked)
{
	cinema::GeData data;
	data.SetBaseList2D(linked);
	Set(node, id, data);
	++_report.wires;
}

// OpenPBR's inputs: values in the sub-container 1001, links in 1002, by pin id (scene/octane_ids.h, "dynamic nodes"), through the
// two-level DescID as measured from Python; where SetParameter refuses one, the container is written directly.
maxon::Result<void> OctaneWriter::SetPin(cinema::BaseMaterial* material, maxon::Int32 pin, const cinema::GeData& data, maxon::Int32 dtype)
{
	const maxon::Int32 container = dtype == cinema::DTYPE_BASELISTLINK ? OCTANE_NODE_PIN_LINKS : OCTANE_NODE_PIN_VALUES;
	const cinema::DescID id = CreateDescID(cinema::DescLevel(container, cinema::DTYPE_SUBCONTAINER, 0), cinema::DescLevel(pin, dtype, 0));
	if (material->SetParameter(id, data, cinema::DESCFLAGS_SET::NONE))
		return maxon::OK;
	++g_pinsWrittenDirectly;
	cinema::BaseContainer& own = material->GetDataInstanceRef();
	cinema::BaseContainer pins = own.GetContainer(container);
	pins.SetData(pin, data);
	own.SetContainer(container, pins);
	return maxon::OK;
}

maxon::Result<void> OctaneWriter::PinLink(cinema::BaseMaterial* material, maxon::Int32 pin, cinema::BaseShader* shader)
{
	iferr_scope;
	cinema::GeData data;
	data.SetBaseList2D(shader);
	SetPin(material, pin, data, cinema::DTYPE_BASELISTLINK) iferr_return;
	++_report.wires;
	return maxon::OK;
}

// A pin's value (a colour of Rec.709 or a number), or the shader linked into it (which Octane renders in place of the value).
maxon::Result<void> OctaneWriter::Pin(cinema::BaseMaterial* material, maxon::Int32 pin, const Value& value, maxon::Bool color)
{
	iferr_scope;
	if (!value.IsConstant())
		return PinLink(material, pin, value.shader);
	if (color)
		return SetPin(material, pin, cinema::GeData(value.grey ? value.value : Held(value.value)), cinema::DTYPE_VECTOR);
	return SetPin(material, pin, cinema::GeData(cinema::Float(value.value.x)), cinema::DTYPE_REAL);
}

// A constant as a shader, for a parameter that takes only a link: an RGB Spectrum (its colour as stored: Rec.709, forward
// RgbSpectrum) or a Float (a grey).
maxon::Result<cinema::BaseShader*> OctaneWriter::AsShader(const Value& value)
{
	iferr_scope;
	if (!value.IsConstant())
		return value.shader;
	if (value.grey)
	{
		cinema::BaseShader* const shader = Make(OCTANE_FLOAT_TEXTURE) iferr_return;
		Set(shader, OCTANE_FLOAT_VALUE, cinema::GeData(cinema::Float(value.value.x)));
		return shader;
	}
	cinema::BaseShader* const shader = Make(OCTANE_RGB_SPECTRUM) iferr_return;
	Set(shader, OCTANE_RGB_COLOR, cinema::GeData(Held(value.value)));
	return shader;
}

maxon::Result<void> OctaneWriter::Link(cinema::BaseList2D* owner, maxon::Int32 linkId, const Value& value)
{
	iferr_scope;
	cinema::BaseShader* const shader = AsShader(value) iferr_return;
	SetLink(owner, linkId, shader);
	return maxon::OK;
}

// A parameter with a number beside its link (Clamp's, Mix's amount, Color Correction's brightness): the number, or the link.
maxon::Result<void> OctaneWriter::Pair(cinema::BaseList2D* owner, maxon::Int32 valueId, maxon::Int32 linkId, const Value& value)
{
	iferr_scope;
	if (value.IsConstant() && value.grey)
	{
		Set(owner, valueId, cinema::GeData(cinema::Float(value.value.x)));
		return maxon::OK;
	}
	return Link(owner, linkId, value);
}

// ---- Colours and arithmetic ---------------------------------------------------------------------------------------------------

// A colour of linear Rec.709 as it is written, held at 0 below: an ACEScg colour outside Rec.709 has a negative part.
cinema::Vector OctaneWriter::Held(const cinema::Vector& rec709)
{
	const cinema::Vector held(maxon::Max(0.0, rec709.x), maxon::Max(0.0, rec709.y), maxon::Max(0.0, rec709.z));
	if (held != rec709 && maxon::Min(rec709.x, maxon::Min(rec709.y, rec709.z)) < -1e-4)
	{
		_notes.Say("a colour outside Rec.709 was held to it (Octane's colours are linear Rec.709)."_s) iferr_ignore("Said once at most.");
	}
	return held;
}

// A constant of the Cycles node's own numbers (the render space's), and back: what is folded per channel is folded on these.
Value OctaneWriter::Constant(const cinema::Vector& own, maxon::Bool grey) const
{
	Value constant;
	constant.grey = grey;
	constant.value = grey ? own : _colors.ToRec709(own);
	return constant;
}

cinema::Vector OctaneWriter::Numbers(const Value& x) const
{
	return x.IsPlain() ? x.value : _colors.FromRec709(x.value);
}

// Weights @p weights on the Cycles node's own numbers as weights on Octane's channels of @p x: (M c) . w = c . (M^T w), c Octane's Rec.709
// colour, M FromRec709; a Non-Color picture's channels are those numbers already.
cinema::Vector OctaneWriter::OctaneWeights(const Value& x, const cinema::Vector& weights) const
{
	if (x.data)
		return weights;
	return RenderRow(0) * weights.x + RenderRow(1) * weights.y + RenderRow(2) * weights.z;
}

// Said once per material where a step per channel meets a colour in a document whose render space is not Rec.709.
void OctaneWriter::PerChannel(const Value& a, const Value* b, const Value* c)
{
	if (_colors.IsRec709() || (a.IsPlain() && (!b || b->IsPlain()) && (!c || c->IsPlain())))
		return;
	_notes.Say("Octane computes colours in linear Rec.709, this document in its render space: products, powers, clamps, channels and hues of "
		"colours differ a little (sums and mixes do not)."_s) iferr_ignore("Said once at most.");
}

// Multiply, Add, Subtract per component, not clamped (forward: Arithmetic; an empty pin white for Multiply, black for the others).
maxon::Result<Value> OctaneWriter::Arith(maxon::Int32 kind, const Value& a, const Value& b, maxon::Int cyclesNode)
{
	iferr_scope;
	if (a.IsConstant() && b.IsConstant())
	{
		Value folded;
		folded.grey = a.grey && b.grey;
		if (kind == OCTANE_MULTIPLY && !a.grey && !b.grey)
		{
			const cinema::Vector u = Numbers(a);
			const cinema::Vector v = Numbers(b);
			return Constant(cinema::Vector(u.x * v.x, u.y * v.y, u.z * v.z), false);
		}
		if (kind == OCTANE_MULTIPLY)
			folded.value = cinema::Vector(a.value.x * b.value.x, a.value.y * b.value.y, a.value.z * b.value.z);
		else
			folded.value = kind == OCTANE_ADD ? a.value + b.value : a.value - b.value;
		return folded;
	}
	if (kind == OCTANE_MULTIPLY)
	{
		if (b.IsConstant() && b.grey && b.value.x == 1.0)
			return a;
		if (a.IsConstant() && a.grey && a.value.x == 1.0)
			return b;
		if (!(a.grey || b.grey))
			PerChannel(a, &b);
	}
	else if (b.IsConstant() && b.value == cinema::Vector(0.0))
	{
		return a;
	}
	else if (kind == OCTANE_ADD && a.IsConstant() && a.value == cinema::Vector(0.0))
	{
		return b;
	}
	cinema::BaseShader* const shader = Make(kind, cyclesNode) iferr_return;
	Link(shader, ARITH_TEXTURE1, a) iferr_return;
	Link(shader, ARITH_TEXTURE2, b) iferr_return;
	return Value::Of(shader, a.grey && b.grey, a.IsPlain() && b.IsPlain());
}

// (1 - f) a + f b, per component (forward: MixTexture: amount 0 is texture 1, 1 texture 2, measured).
maxon::Result<Value> OctaneWriter::Lerp(const Value& factor, const Value& a, const Value& b, maxon::Int cyclesNode)
{
	iferr_scope;
	if (factor.IsConstant() && factor.grey)
	{
		const maxon::Float64 f = factor.value.x;
		if (f == 0.0 && cyclesNode == NOTOK)
			return a;
		if (f == 1.0 && cyclesNode == NOTOK)
			return b;
		if (a.IsConstant() && b.IsConstant())
		{
			Value folded;
			folded.value = a.value + (b.value - a.value) * f;
			folded.grey = a.grey && b.grey;
			return folded;
		}
	}
	cinema::BaseShader* const shader = Make(OCTANE_MIX_TEXTURE, cyclesNode) iferr_return;
	Pair(shader, MIX_AMOUNT, MIX_AMOUNT_LINK, factor) iferr_return;
	Link(shader, MIX_TEXTURE1, a) iferr_return;
	Link(shader, MIX_TEXTURE2, b) iferr_return;
	return Value::Of(shader, a.grey && b.grey && factor.grey, a.IsPlain() && b.IsPlain() && factor.IsPlain());
}

// Per component between the two (forward: ClampTexture).
maxon::Result<Value> OctaneWriter::Clamped(const Value& x, const Value& low, const Value& high, maxon::Int cyclesNode)
{
	iferr_scope;
	if (x.IsConstant() && low.IsConstant() && high.IsConstant())
	{
		const cinema::Vector v = Numbers(x);
		const cinema::Vector lowest = Numbers(low);
		const cinema::Vector highest = Numbers(high);
		return Constant(cinema::Vector(maxon::Min(maxon::Max(v.x, lowest.x), highest.x), maxon::Min(maxon::Max(v.y, lowest.y), highest.y),
			maxon::Min(maxon::Max(v.z, lowest.z), highest.z)), x.grey && low.grey && high.grey);
	}
	PerChannel(x, &low, &high);
	cinema::BaseShader* const shader = Make(OCTANE_CLAMP, cyclesNode) iferr_return;
	Pair(shader, CLAMP_INPUT, CLAMP_INPUT_LINK, x) iferr_return;
	Pair(shader, CLAMP_MIN, CLAMP_MIN_LINK, low) iferr_return;
	Pair(shader, CLAMP_MAX, CLAMP_MAX_LINK, high) iferr_return;
	return Value::Of(shader, x.grey && low.grey && high.grey, x.IsPlain() && low.IsPlain() && high.IsPlain());
}

// 1 - x per component (forward: InvertTexture). The same in Rec.709 and the render space: white is white in both.
maxon::Result<Value> OctaneWriter::Inverted(const Value& x, maxon::Int cyclesNode)
{
	iferr_scope;
	if (x.IsConstant())
	{
		Value folded = x;
		folded.value = cinema::Vector(1.0) - x.value;
		return folded;
	}
	cinema::BaseShader* const shader = Make(OCTANE_INVERT, cyclesNode) iferr_return;
	Link(shader, INVERT_TEXTURE, x) iferr_return;
	return Value::Of(shader, x.grey, x.data);
}

static cinema::Vector PowerOf(const cinema::Vector& x, maxon::Float64 exponent)
{
	return cinema::Vector(x.x > 0.0 ? maxon::Pow(x.x, exponent) : 0.0, x.y > 0.0 ? maxon::Pow(x.y, exponent) : 0.0, x.z > 0.0 ? maxon::Pow(x.z, exponent) : 0.0);
}

// x^exponent per component of Octane's colour: Color Correction's gamma (forward: ColorCorrection, gamma is x^gamma, measured).
maxon::Result<Value> OctaneWriter::Power(const Value& x, maxon::Float64 exponent, maxon::Int cyclesNode)
{
	iferr_scope;
	if (x.IsConstant())
	{
		Value folded = x;
		folded.value = PowerOf(x.value, exponent);
		return folded;
	}
	PerChannel(x);
	cinema::BaseShader* const shader = Make(OCTANE_COLOR_CORRECTION, cyclesNode) iferr_return;
	Link(shader, CC_TEXTURE, x) iferr_return;
	Set(shader, CC_GAMMA, cinema::GeData(cinema::Float(exponent)));
	return Value::Of(shader, x.grey, x.data);
}

// The luminance as a grey: the Channel picker's Y of its RGB to XYZ conversion (forward: Convert 9, "the Y of a colour is its Rec.709
// luminance", measured), which is Blender's RGB to BW in any render space (the luminance does not depend on the primaries' numbers). A
// Non-Color picture's numbers Blender weighs by the render space's luminance (ACEScg 0.27, 0.67, 0.06 against 0.21, 0.72, 0.07 here): the
// same for a grey picture, which nearly all are that feed a number, and not worth a Multiply in front of each.
maxon::Result<Value> OctaneWriter::Luminance(const Value& x, maxon::Int cyclesNode)
{
	iferr_scope;
	if (x.grey)
		return x;
	if (x.IsConstant())
		return Value::Number(0.2126 * x.value.x + 0.7152 * x.value.y + 0.0722 * x.value.z);
	cinema::BaseShader* const shader = Make(OCTANE_CHANNEL_PICKER, cyclesNode) iferr_return;
	Link(shader, PICKER_INPUT, x) iferr_return;
	Set(shader, PICKER_CONVERSION, cinema::GeData(cinema::Int32(9)));
	Set(shader, PICKER_CHANNEL, cinema::GeData(cinema::Int32(1)));
	return Value::Of(shader, true);
}

// u . c of a colour c of Rec.709 (Octane's value) with constant weights @p u, as a grey: the luminance (the Channel picker's Y, Rec.709's
// weights) of c times u over those weights, the negative weights apart and subtracted. Exact, without a matrix node: a channel of the
// render space, a Vector Math dot product of Cycles (on the render space's numbers) and the colour Combine makes all come to this.
maxon::Result<Value> OctaneWriter::WeightedSum(const Value& x, const cinema::Vector& u, maxon::Int cyclesNode)
{
	iferr_scope;
	if (x.IsConstant())
		return Value::Number(u.x * x.value.x + u.y * x.value.y + u.z * x.value.z);
	if (x.grey)
		return Arith(OCTANE_MULTIPLY, x, Value::Number(u.x + u.y + u.z), cyclesNode);
	static const cinema::Vector LUMINANCE(0.2126, 0.7152, 0.0722);
	Value parts[2];
	for (maxon::Int sign = 0; sign < 2; ++sign)
	{
		const cinema::Vector w(maxon::Max(0.0, sign ? -u.x : u.x), maxon::Max(0.0, sign ? -u.y : u.y), maxon::Max(0.0, sign ? -u.z : u.z));
		parts[sign] = Value::Number(0.0);
		if (w == cinema::Vector(0.0))
			continue;
		Value weights;
		weights.value = cinema::Vector(w.x / LUMINANCE.x, w.y / LUMINANCE.y, w.z / LUMINANCE.z);
		weights.grey = false;
		cinema::BaseShader* const multiply = Make(OCTANE_MULTIPLY) iferr_return;
		Link(multiply, ARITH_TEXTURE1, x) iferr_return;
		Link(multiply, ARITH_TEXTURE2, weights) iferr_return;
		parts[sign] = Luminance(Value::Of(multiply, false), parts[1 - sign].IsConstant() && sign == 1 ? cyclesNode : NOTOK) iferr_return;
	}
	if (parts[1].IsConstant())
		return parts[0];
	return Arith(OCTANE_SUBTRACT, parts[0], parts[1], cyclesNode);
}

// The render space's row @p index of FromRec709: channel @p index of the render space is that row . the Rec.709 colour.
cinema::Vector OctaneWriter::RenderRow(maxon::Int index) const
{
	const cinema::Vector columns[3] = { _colors.FromRec709(cinema::Vector(1.0, 0.0, 0.0)), _colors.FromRec709(cinema::Vector(0.0, 1.0, 0.0)),
		_colors.FromRec709(cinema::Vector(0.0, 0.0, 1.0)) };
	auto part = [index](const cinema::Vector& v) { return index == 0 ? v.x : (index == 1 ? v.y : v.z); };
	return cinema::Vector(part(columns[0]), part(columns[1]), part(columns[2]));
}

// One channel of the render space as a grey: the Channel picker's own in a Rec.709 space and of a Non-Color picture, else a weighted sum
// of Rec.709's.
maxon::Result<Value> OctaneWriter::Channel(const Value& x, maxon::Int index, maxon::Int cyclesNode)
{
	iferr_scope;
	if (x.grey)
		return x;
	if (x.IsConstant())
	{
		const cinema::Vector own = Numbers(x);
		return Value::Number(index == 0 ? own.x : (index == 1 ? own.y : own.z));
	}
	if (!x.data && !_colors.IsRec709())
		return WeightedSum(x, RenderRow(index), cyclesNode);
	cinema::BaseShader* const shader = Make(OCTANE_CHANNEL_PICKER, cyclesNode) iferr_return;
	Link(shader, PICKER_INPUT, x) iferr_return;
	Set(shader, PICKER_CHANNEL, cinema::GeData(cinema::Int32(index)));
	return Value::Of(shader, true);
}

// Three numbers as the channels of one colour, as they stand: Octane's Channel merger.
maxon::Result<Value> OctaneWriter::Merged(const Value (&parts)[3], maxon::Int cyclesNode)
{
	iferr_scope;
	cinema::BaseShader* const shader = Make(OCTANE_CHANNEL_MERGER, cyclesNode) iferr_return;
	const maxon::Int32 ids[3] = { MERGER_RED, MERGER_GREEN, MERGER_BLUE };
	for (maxon::Int i = 0; i < 3; ++i)
	{
		Link(shader, ids[i], parts[i]) iferr_return;
	}
	return Value::Of(shader, false);
}

// A colour of three numbers of the render space (Cycles' Combine Color and Combine XYZ) as Octane's Rec.709: the Channel merger in a
// Rec.709 space; else sum_j g_j ToRec709(e_j), its positive and negative parts apart (Octane's colours are not taken below 0).
maxon::Result<Value> OctaneWriter::Combined(const Value (&parts)[3], maxon::Int cyclesNode)
{
	iferr_scope;
	if (parts[0].IsConstant() && parts[1].IsConstant() && parts[2].IsConstant())
	{
		const cinema::Vector own(parts[0].value.x, parts[1].value.x, parts[2].value.x);
		return Constant(own, own.x == own.y && own.y == own.z);
	}
	if (_colors.IsRec709())
		return Merged(parts, cyclesNode);
	Value sums[2] = { Value::Number(0.0), Value::Number(0.0) };
	for (maxon::Int j = 0; j < 3; ++j)
	{
		const cinema::Vector column = _colors.ToRec709(cinema::Vector(j == 0 ? 1.0 : 0.0, j == 1 ? 1.0 : 0.0, j == 2 ? 1.0 : 0.0));
		for (maxon::Int sign = 0; sign < 2; ++sign)
		{
			Value weights;
			weights.value = cinema::Vector(maxon::Max(0.0, sign ? -column.x : column.x), maxon::Max(0.0, sign ? -column.y : column.y),
				maxon::Max(0.0, sign ? -column.z : column.z));
			weights.grey = false;
			if (weights.value == cinema::Vector(0.0))
				continue;
			const Value term = Arith(OCTANE_MULTIPLY, parts[j], weights) iferr_return;
			sums[sign] = Arith(OCTANE_ADD, sums[sign], term) iferr_return;
		}
	}
	const Value result = Arith(OCTANE_SUBTRACT, sums[0], sums[1], cyclesNode) iferr_return;
	Value colour = result;
	colour.grey = false;
	return colour;
}

// ---- The walk: values ---------------------------------------------------------------------------------------------------------

// An input of a Cycles node: what is wired into it, converted (into a number input as a number: AsNumber); else (or when that has no
// Octane shader) its own value, a colour brought into Rec.709.
maxon::Result<Value> OctaneWriter::Input(maxon::Int node, const maxon::Char* input, maxon::Int depth, maxon::Bool luminanceTaken)
{
	iferr_scope;
	const NodeOutput wire = _view.GetWire(node, input);
	const CyclesNode* const definition = _view.GetDefinition(node);
	maxon::Char kind = 'f';
	const maxon::Char* label = input;
	for (maxon::Int i = 0; definition && i < definition->inputCount; ++i)
	{
		if (maxon::String(definition->inputs[i].identifier) == maxon::String(input))
		{
			kind = definition->inputs[i].kind;
			label = definition->inputs[i].label;
		}
	}
	const maxon::Bool number = kind != 'c' && kind != 'v';
	Value constant;
	if (number)
	{
		constant = Value::Number(_view.GetFloat(node, input));
	}
	else
	{
		const cinema::Vector own = _view.GetVector(node, input);
		constant = Constant(own, own.x == own.y && own.y == own.z);
	}
	if (!wire.IsValid())
		return constant;
	const Value wired = ValueOf(wire, depth + 1) iferr_return;
	if (!wired.failed)
	{
		if (number)
			return AsNumber(wire, wired, luminanceTaken);
		return wired;
	}
	if (_problem.IsPopulated())
	{
		_notes.Say(FormatString("@; the @ input of @ keeps its own value.", _problem, maxon::String(label), Words(node))) iferr_return;
		_problem = maxon::String();
	}
	return constant;
}

// What came of an output is kept per material: the shaders belong to the material they were made in.
maxon::String OctaneWriter::KeyOf(const NodeOutput& from) const
{
	return FormatString("@|@|", reinterpret_cast<maxon::UInt>(_target), from.node) + from.socket;
}

// A value wired into a number input, as Blender makes a number of it: a colour's luminance, the mean of a vector's three numbers (in the
// render space; Cycles' conversions between its sockets). @p luminanceTaken: the Octane shader it goes into takes a colour's luminance by
// itself (Gradient map and Comparison, measured), so a colour goes in as it is.
maxon::Result<Value> OctaneWriter::AsNumber(const NodeOutput& from, const Value& x, maxon::Bool luminanceTaken)
{
	iferr_scope;
	if (x.grey)
		return x;
	maxon::Bool vector = false;
	const CyclesNode* const definition = _view.GetDefinition(from.node);
	for (maxon::Int i = 0; definition && i < definition->outputCount; ++i)
	{
		if (from.socket == maxon::String(definition->outputs[i].identifier))
			vector = definition->outputs[i].kind == 'v';
	}
	if (x.IsConstant())
	{
		if (!vector)
			return Luminance(x);
		const cinema::Vector own = Numbers(x);
		return Value::Number((own.x + own.y + own.z) / 3.0);
	}
	if (!vector && luminanceTaken)
		return x;
	// Made once per output and material, as the value itself.
	const maxon::String key = KeyOf(from) + "|number"_s;
	if (const Memo* const known = _values.FindValue(key))
		return known->value;
	Memo memo;
	if (vector)
	{
		memo.value = WeightedSum(x, OctaneWeights(x, cinema::Vector(1.0 / 3.0))) iferr_return;
	}
	else
	{
		memo.value = Luminance(x) iferr_return;
	}
	_values.Insert(key, memo) iferr_return;
	return memo.value;
}

// One value per Cycles output and material, linked from every input it feeds there. Every result is kept, a constant and a failure (with
// its problem, which each input it feeds names) too: a node wired twice from the one before it, again and again, would otherwise be
// evaluated 2^n times. A loop is cut at the wire that closes it, as if that wire were not there, and so is one that nests too deeply; the
// values of the nodes around it are those of the graph without that wire, whichever input asks for them, so they are kept as well.
maxon::Result<Value> OctaneWriter::ValueOf(const NodeOutput& from, maxon::Int depth)
{
	iferr_scope;
	_problem = maxon::String();
	const maxon::String key = KeyOf(from);
	if (const Memo* const known = _values.FindValue(key))
	{
		if (known->active)
		{
			_problem = FormatString("the nodes are wired in a loop at @", Words(from.node));
			return Value::Failed();
		}
		_problem = known->problem;
		return known->value;
	}
	if (depth > MAX_DEPTH)
	{
		_problem = "the nodes are nested too deeply"_s;
		return Value::Failed();
	}
	Memo memo;
	memo.active = true;
	_values.Insert(key, memo) iferr_return;
	memo.value = MakeValue(from, depth) iferr_return;
	if (memo.value.failed)
		memo.problem = _problem;
	memo.active = false;
	_values.Insert(key, memo) iferr_return;
	return memo.value;
}

maxon::Result<Value> OctaneWriter::MakeValue(const NodeOutput& from, maxon::Int depth)
{
	iferr_scope;
	const maxon::Int node = from.node;
	if (_view.Is(node, "ShaderNodeTexImage"))
		return Texture(from);
	if (_view.Is(node, "ShaderNodeValToRGB"))
		return Ramp(from, depth);
	if (_view.Is(node, "ShaderNodeTexNoise"))
		return Noise(from);
	if (_view.Is(node, "ShaderNodeMix"))
		return Mix(from, depth);
	if (_view.Is(node, "ShaderNodeMath"))
		return MathNode(from, depth);
	if (_view.Is(node, "ShaderNodeVectorMath"))
		return VectorMathNode(from, depth);
	if (_view.Is(node, "ShaderNodeRGB"))
	{
		// RGB Spectrum: its colour as stored, linear Rec.709 (forward: RgbSpectrum).
		const cinema::Vector own = _view.GetOutputValue(node, "Color");
		cinema::BaseShader* const shader = Make(OCTANE_RGB_SPECTRUM, node) iferr_return;
		Set(shader, OCTANE_RGB_COLOR, cinema::GeData(Held(_colors.ToRec709(own))));
		return Value::Of(shader, own.x == own.y && own.y == own.z);
	}
	if (_view.Is(node, "ShaderNodeValue"))
	{
		cinema::BaseShader* const shader = Make(OCTANE_FLOAT_TEXTURE, node) iferr_return;
		Set(shader, OCTANE_FLOAT_VALUE, cinema::GeData(cinema::Float(_view.GetOutputValue(node, "Value").x)));
		return Value::Of(shader, true);
	}
	maxon::Bool handled = false;
	const Value value = ColorNode(from, depth, handled) iferr_return;
	if (handled)
		return value;
	_problem = FormatString("@ has no Octane counterpart", Words(node));
	return Value::Failed();
}

// The decomposition of a placement M uv + t into the Transform Octane looks a texture up through: D R(-r) (uv - c - T) + c, D the
// inverse scales (forward: ApplyTransform, "R(-r) (uv - c - t) / s + c", Blender's Mapping of type Texture: the turn before the
// scale), about the centre c (an Image Texture's the middle of the UV square, a procedural's the origin, both measured), with the
// texture's own @p frequency (a procedural's Blender look-alike runs at 10.45 per unit, octane_noise.cpp) taken out first.
// Exact where M's rows are perpendicular (no turn, or equal scales); otherwise said, and nullptr.
maxon::Result<cinema::BaseShader*> OctaneWriter::Placement(const UvPlacement& placement, maxon::Float64 centre, maxon::Float64 frequency, maxon::Int node,
	const maxon::Char* what)
{
	iferr_scope;
	maxon::Float64 m[2][2] = { { placement.m[0][0] / frequency, placement.m[0][1] / frequency }, { placement.m[1][0] / frequency, placement.m[1][1] / frequency } };
	const maxon::Float64 t[2] = { placement.t[0] / frequency, placement.t[1] / frequency };
	const maxon::Float64 d0 = maxon::Sqrt(m[0][0] * m[0][0] + m[0][1] * m[0][1]);
	const maxon::Float64 d1 = maxon::Sqrt(m[1][0] * m[1][0] + m[1][1] * m[1][1]);
	if (d0 < 1e-9 || d1 < 1e-9)
	{
		_notes.Say(FormatString("@ is scaled to nothing; @ is looked up on the UV map.", Words(node), maxon::String(what))) iferr_return;
		return nullptr;
	}
	if (m[0][0] * m[1][1] - m[0][1] * m[1][0] < 0.0)
	{
		// What Octane's Transform does at a negative scale was not measured.
		_notes.Say(FormatString("@ is mirrored (a negative scale), which is not converted to Octane's Transform; @ is looked up on the UV map.", Words(node),
			maxon::String(what))) iferr_return;
		return nullptr;
	}
	// Rows: (cos, -sin) d0 and (sin, cos) d1 of the angle psi = -r.
	const maxon::Float64 psi = maxon::ATan2(-m[0][1], m[0][0]);
	const maxon::Float64 c = maxon::Cos(psi);
	const maxon::Float64 s = maxon::Sin(psi);
	const maxon::Float64 residual = maxon::Abs(m[1][0] - d1 * s) + maxon::Abs(m[1][1] - d1 * c);
	if (residual > 1e-6 * (d0 + d1))
	{
		_notes.Say(FormatString("@ is turned and scaled unequally, which Octane's Transform cannot do (it turns before it scales); @ is looked up on the "
			"UV map.", Words(node), maxon::String(what))) iferr_return;
		return nullptr;
	}
	// T = M^-1 (c - t) - c, M^-1 = R(-psi) D^-1.
	const maxon::Float64 ux = (centre - t[0]) / d0;
	const maxon::Float64 uy = (centre - t[1]) / d1;
	const maxon::Float64 tx = c * ux + s * uy - centre;
	const maxon::Float64 ty = -s * ux + c * uy - centre;
	cinema::BaseShader* const transform = Make(OCTANE_TRANSFORM) iferr_return;
	Set(transform, TRANSFORM_TYPE, cinema::GeData(cinema::Int32(TRANSFORM_TYPE_2D)));
	// "Lock Aspect Ratio" first: on (its default) S.Y set alone sets S.X too (measured).
	Set(transform, TRANSFORM_LOCK_ASPECT, cinema::GeData(cinema::Int32(0)));
	Set(transform, TRANSFORM_SX, cinema::GeData(cinema::Float(1.0 / d0)));
	Set(transform, TRANSFORM_SY, cinema::GeData(cinema::Float(1.0 / d1)));
	Set(transform, TRANSFORM_TX, cinema::GeData(cinema::Float(tx)));
	Set(transform, TRANSFORM_TY, cinema::GeData(cinema::Float(ty)));
	if (maxon::Abs(psi) > 1e-12)
		Set(transform, TRANSFORM_RZ, cinema::GeData(cinema::Float(-psi * 180.0 / maxon::PI)));
	return transform;
}

// The Image Texture as Octane's (forward: ImageTexture): its file (a file of this session through the keeper: Octane reads no Asset
// Browser URL), its colour space by Blender's name, legacy gamma 1, its border modes, its placement as a Transform; the Alpha output
// as a second Image Texture of the type Alpha.
maxon::Result<Value> OctaneWriter::Texture(const NodeOutput& from)
{
	iferr_scope;
	const maxon::Int node = from.node;
	const ImageInfo* const image = _view.GetImage(node);
	if (!image)
	{
		_problem = FormatString("@ names no file", Words(node));
		return Value::Failed();
	}
	const maxon::Bool alpha = from.socket == "Alpha"_s;
	cinema::BaseShader* const shader = Make(OCTANE_IMAGE_TEXTURE, node) iferr_return;
	const maxon::String file = cinema::Filename(image->path).GetFileString();

	maxon::String path = image->path;
	if (image->origin != ImageInfo::ORIGIN::FILE)
	{
		maxon::String kept;
		if (_options.keeper)
		{
			kept = _options.keeper->Keep(*image, KeptFileName(_view.GetName(), image->id, image->path)) iferr_return;
		}
		if (kept.IsPopulated())
		{
			path = kept;
			++_report.files;
			KeptFile copy;
			copy.image = image->id;
			copy.path = kept;
			_report.kept.Append(std::move(copy)) iferr_return;
		}
		else
		{
			_notes.Say(FormatString("the picture \"@\" is a file of this session (@), deleted when the document is closed; the Octane material names it all the same.",
				file, image->origin == ImageInfo::ORIGIN::ASSET ? "a copy of an Asset Browser file, whose URL Octane does not read"_s : "made by the conversion to Cycles"_s))
				iferr_return;
		}
	}
	// The file as text, as measured from Python (a Filename set through SetParameter left the shader black in
	// Octane's render, measured).
	Set(shader, IMAGETEX_FILE, cinema::GeData(path));

	// The colour space (forward: Non-Color and linear sRGB are the file's numbers, sRGB decoded, ACEScg and
	// ACES2065-1 converted), and the legacy gamma at 1 (counted only by the space "linear sRGB + legacy gamma").
	maxon::Int32 space = IMAGETEX_SPACE_SRGB;
	if (image->colorspace == "Non-Color"_s)
	{
		space = IMAGETEX_SPACE_NONCOLOR;
	}
	else if (image->colorspace == "Linear Rec.709"_s)
	{
		space = IMAGETEX_SPACE_LINEAR;
	}
	else if (image->colorspace == "ACEScg"_s)
	{
		space = IMAGETEX_SPACE_ACESCG;
	}
	else if (image->colorspace == "ACES2065-1"_s)
	{
		space = IMAGETEX_SPACE_ACES2065;
	}
	else if (image->colorspace != "sRGB"_s)
	{
		_notes.Say(FormatString("@ reads \"@\" in the colour space \"@\", which Octane's Image Texture has no choice for; it reads it as sRGB.", Words(node),
			file, image->colorspace)) iferr_return;
	}
	Set(shader, IMAGETEX_COLOR_SPACE, cinema::GeData(space));
	Set(shader, IMAGETEX_GAMMA, cinema::GeData(cinema::Float(1.0)));
	if (alpha)
		Set(shader, IMAGETEX_TYPE, cinema::GeData(cinema::Int32(2)));

	// Border modes (forward: 0 wrap, 1 black, 3 clamp, 4 mirror; measured).
	const maxon::String extension = _view.GetOption(node, "extension");
	maxon::Int32 border = 0;
	if (extension == "CLIP"_s)
		border = 1;
	else if (extension == "EXTEND"_s)
		border = 3;
	else if (extension == "MIRROR"_s)
		border = 4;
	if (border != 0)
	{
		Set(shader, IMAGETEX_BORDER_U, cinema::GeData(border));
		Set(shader, IMAGETEX_BORDER_V, cinema::GeData(border));
	}

	// Where it is looked up.
	const UvPlacement placement = ReadUvPlacement(_view, _view.GetWire(node, "Vector")) iferr_return;
	if (!placement.known)
	{
		_notes.Say(FormatString("@: @, which an Octane Image Texture cannot do; it is looked up on the UV map.", Words(node), placement.problem)) iferr_return;
	}
	else if (!placement.IsIdentity())
	{
		cinema::BaseShader* const transform = Placement(placement, 0.5, 1.0, node, "the picture") iferr_return;
		if (transform)
			SetLink(shader, IMAGETEX_TRANSFORM_LINK, transform);
	}
	if (placement.uvMap.IsPopulated())
	{
		_notes.Say(FormatString("@ is looked up on the UV map \"@\"; the Octane material uses the object's first UV map.", Words(node), placement.uvMap)) iferr_return;
	}
	if (_view.GetOption(node, "projection") != "FLAT"_s)
	{
		_notes.Say(FormatString("@ projects its picture \"@\"; the Octane Image Texture looks it up on the UV map.", Words(node), _view.GetOption(node, "projection"))) iferr_return;
	}
	if (_view.GetOption(node, "interpolation") == "Closest"_s)
	{
		_notes.Say(FormatString("@ shows its pixels unfiltered (Closest); Octane's Image Texture filters them.", Words(node))) iferr_return;
	}
	return Value::Of(shader, alpha, image->colorspace == "Non-Color"_s);
}

// The Color Ramp as Octane's Gradient map (forward: GradientTexture): its knots in the render space (Octane takes a Cinema 4D gradient's
// colours in the render space, measured), its position the luminance of the input (a grey: the Fac).
maxon::Result<Value> OctaneWriter::Ramp(const NodeOutput& from, maxon::Int depth)
{
	iferr_scope;
	const maxon::Int node = from.node;
	if (from.socket == "Alpha"_s)
	{
		_problem = FormatString("the Alpha output of @ has no Octane counterpart (the Gradient map has a colour output only)", Words(node));
		return Value::Failed();
	}
	maxon::BaseArray<CyclesGraphView::Stop> stops;
	maxon::String interpolation;
	_view.GetRamp(node, stops, interpolation) iferr_return;
	if (stops.IsEmpty())
	{
		_problem = FormatString("@ has no stops", Words(node));
		return Value::Failed();
	}
	const Value fac = Input(node, "Fac", depth, true) iferr_return;
	cinema::BaseShader* const shader = Make(OCTANE_GRADIENT, node) iferr_return;
	Link(shader, GRADMAP_INPUT, fac) iferr_return;
	maxon::Int32 mode = 1;
	if (interpolation == "CONSTANT"_s)
	{
		mode = 0;
	}
	else if (interpolation == "EASE"_s)
	{
		mode = 2;
	}
	else if (interpolation == "B_SPLINE"_s || interpolation == "CARDINAL"_s)
	{
		mode = 3;
		_notes.Say(FormatString("@ interpolates as \"@\"; Octane's Hermite interpolation is a look-alike of it.", Words(node), interpolation)) iferr_return;
	}
	Set(shader, GRADMAP_INTERPOLATION, cinema::GeData(mode));
	maxon::Bool alpha = false;
	maxon::Bool grey = true;
	cinema::GeData data(CUSTOMDATATYPE_GRADIENT, cinema::DEFAULTVALUE);
	cinema::Gradient* const gradient = static_cast<cinema::Gradient*>(data.GetCustomDataTypeWritableI(CUSTOMDATATYPE_GRADIENT));
	if (!gradient)
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, "no gradient could be made"_s);
	gradient->FlushKnots();
	for (const CyclesGraphView::Stop& stop : stops)
	{
		alpha = alpha || stop.alpha != 1.0;
		grey = grey && stop.color.x == stop.color.y && stop.color.y == stop.color.z;
		const cinema::Vector color = _colors.Uninput(stop.color);
		maxon::GradientKnot knot;
		knot.col = maxon::Color(color.x, color.y, color.z);
		knot.brightness = 1.0;
		knot.pos = stop.position;
		knot.bias = 0.5;
		knot.interpolation = maxon::GRADIENT_INTERPOLATION_TYPE::LINEARKNOT;
		gradient->InsertKnot(knot);
	}
	Set(shader, GRADMAP_GRADIENT, data);
	if (alpha)
	{
		_notes.Say(FormatString("the alpha of the stops of @ is left out (Octane's Gradient map has colours only).", Words(node))) iferr_return;
	}
	return Value::Of(shader, grey);
}

// The Noise Texture as Octane's Noise of the type Perlin, a look-alike (the inverse of octane_noise.cpp's Perlin
// look-alike: Blender's fBM noise at 10.45 per unit of the Noise's own coordinates, detail = octaves - 1, roughness = omega): on the UV
// map through a Transform that gives Blender's scale. The same kind of pattern, not the same picture.
maxon::Result<Value> OctaneWriter::Noise(const NodeOutput& from)
{
	iferr_scope;
	const maxon::Int node = from.node;
	const maxon::String dimensions = _view.GetOption(node, "noise_dimensions");
	if (dimensions != "3D"_s && dimensions != "2D"_s)
	{
		_problem = FormatString("@ is a noise of @, which Octane's Noise is not", Words(node), dimensions);
		return Value::Failed();
	}
	maxon::String left;
	auto leftOut = [&left](const maxon::String& what) { left += (left.IsPopulated() ? ", "_s : maxon::String()) + what; };
	if (_view.GetOption(node, "noise_type") != "FBM"_s)
		leftOut(FormatString("its type @ (an fBM is made)", _view.GetOption(node, "noise_type")));
	if (_view.GetFloat(node, "Distortion") != 0.0 || _view.GetWire(node, "Distortion").IsValid())
		leftOut("its distortion"_s);
	if (maxon::Abs(_view.GetFloat(node, "Lacunarity") - 2.0) > 1e-6)
		leftOut("its lacunarity (Octane's is 2)"_s);
	if (!_view.GetSwitch(node, "normalize"))
		leftOut("\"Normalize\" off"_s);
	for (const maxon::Char* input : { "Scale", "Detail", "Roughness", "Lacunarity" })
	{
		if (_view.GetWire(node, input).IsValid())
			leftOut(FormatString("what is wired into its @ (its value is used)", maxon::String(input)));
	}
	if (from.socket == "Color"_s)
		leftOut("its colour output's three noises (one grey noise is made)"_s);
	const maxon::Float64 scale = maxon::Max(1e-6, _view.GetFloat(node, "Scale"));
	const maxon::Float64 detail = maxon::ClampValue(_view.GetFloat(node, "Detail"), 0.0, 15.0);
	if (maxon::Abs(detail - maxon::Floor(detail + 0.5)) > 1e-6)
		leftOut("its detail's fraction (Octane's octaves are whole)"_s);
	cinema::BaseShader* const shader = Make(OCTANE_NOISE, node) iferr_return;
	Set(shader, NOISE_TYPE, cinema::GeData(cinema::Int32(NOISE_TYPE_PERLIN)));
	Set(shader, NOISE_OCTAVES, cinema::GeData(cinema::Int32(maxon::Floor(detail + 0.5) + 1)));
	Set(shader, NOISE_OMEGA, cinema::GeData(cinema::Float(maxon::Clamp01(_view.GetFloat(node, "Roughness")))));
	UvPlacement placement;
	const NodeOutput vector = _view.GetWire(node, "Vector");
	if (!vector.IsValid())
	{
		leftOut("its Generated coordinates (Octane's Noise is laid on the UV map)"_s);
	}
	else
	{
		placement = ReadUvPlacement(_view, vector) iferr_return;
		if (!placement.known)
		{
			leftOut(FormatString("its coordinates (@; Octane's Noise is laid on the UV map)", placement.problem));
			placement = UvPlacement();
		}
	}
	// Blender looks the noise up at Scale (M uv + t); the forward look-alike at 10.45 D R (uv - T) about the origin.
	for (maxon::Int r = 0; r < 2; ++r)
	{
		placement.t[r] *= scale;
		for (maxon::Int c = 0; c < 2; ++c)
			placement.m[r][c] *= scale;
	}
	cinema::BaseShader* const transform = Placement(placement, 0.0, OCTANE_PERLIN_FREQUENCY, node, "the noise") iferr_return;
	if (transform)
		SetLink(shader, NOISE_TRANSFORM_LINK, transform);
	_notes.Say(FormatString("@ became Octane's Noise (Perlin), a look-alike: the same kind of pattern, not the same picture@.", Words(node),
		left.IsPopulated() ? "; left out: "_s + left : maxon::String())) iferr_return;
	return Value::Of(shader, true);
}

// The Mix node (forward: MixTexture, Arithmetic, ClampTexture): Mix for MIX, Multiply, Add and Subtract mixed in by the factor,
// Darken and Lighten as a Clamp of A by B, Screen through two Inverts; the other blend modes mixed (said).
maxon::Result<Value> OctaneWriter::Mix(const NodeOutput& from, maxon::Int depth)
{
	iferr_scope;
	const maxon::Int node = from.node;
	const maxon::String type = _view.GetOption(node, "data_type");
	if (type == "ROTATION"_s)
	{
		_problem = FormatString("@ mixes rotations, which Octane has no shader for", Words(node));
		return Value::Failed();
	}
	const maxon::Bool perAxis = type == "VECTOR"_s && _view.GetOption(node, "factor_mode") == "NON_UNIFORM"_s;
	if (perAxis)
	{
		_notes.Say(FormatString("@ mixes by a factor per axis; it is converted with a factor per channel, as Octane's Mix takes a colour.", Words(node))) iferr_return;
	}
	Value factor = Input(node, perAxis ? "Factor_Vector" : "Factor_Float", depth) iferr_return;
	if (_view.GetSwitch(node, "clamp_factor"))
	{
		factor = Clamped(factor, Value::Number(0.0), Value::Number(1.0)) iferr_return;
	}
	const maxon::Bool clampResult = _view.GetSwitch(node, "clamp_result");
	Value result;
	if (type == "FLOAT"_s || type == "VECTOR"_s)
	{
		const maxon::Bool number = type == "FLOAT"_s;
		const Value a = Input(node, number ? "A_Float" : "A_Vector", depth) iferr_return;
		const Value b = Input(node, number ? "B_Float" : "B_Vector", depth) iferr_return;
		result = Lerp(factor, a, b, node) iferr_return;
	}
	else
	{
		const Value a = Input(node, "A_Color", depth) iferr_return;
		const Value b = Input(node, "B_Color", depth) iferr_return;
		const maxon::String blend = _view.GetOption(node, "blend_type");
		Value op;
		maxon::Bool done = true;
		if (blend == "MIX"_s)
		{
			result = Lerp(factor, a, b, node) iferr_return;
		}
		else
		{
			if (blend == "MULTIPLY"_s)
			{
				op = Arith(OCTANE_MULTIPLY, a, b) iferr_return;
			}
			else if (blend == "ADD"_s)
			{
				op = Arith(OCTANE_ADD, a, b) iferr_return;
			}
			else if (blend == "SUBTRACT"_s)
			{
				op = Arith(OCTANE_SUBTRACT, a, b) iferr_return;
			}
			else if (blend == "DARKEN"_s)
			{
				op = Clamped(a, Value::Number(-UNBOUNDED), b) iferr_return;
			}
			else if (blend == "LIGHTEN"_s)
			{
				op = Clamped(a, b, Value::Number(UNBOUNDED)) iferr_return;
			}
			else if (blend == "SCREEN"_s)
			{
				// 1 - (1 - a)(1 - b)
				const Value ia = Inverted(a) iferr_return;
				const Value ib = Inverted(b) iferr_return;
				const Value product = Arith(OCTANE_MULTIPLY, ia, ib) iferr_return;
				op = Inverted(product) iferr_return;
			}
			else
			{
				done = false;
			}
			if (!done)
			{
				_notes.Say(FormatString("@ blends by \"@\", which Octane has no shader for here; it mixes the two instead.", Words(node), blend)) iferr_return;
				result = Lerp(factor, a, b, node) iferr_return;
			}
			else
			{
				result = Lerp(factor, a, op, node) iferr_return;
			}
		}
	}
	if (clampResult)
	{
		result = Clamped(result, Value::Number(0.0), Value::Number(1.0)) iferr_return;
	}
	return result;
}

// The Math node on numbers (greys): Octane's Add, Subtract, Multiply, Clamp, Comparison and Color Correction's gamma for a power;
// a division by a constant as a multiplication. The others named.
maxon::Result<Value> OctaneWriter::MathNode(const NodeOutput& from, maxon::Int depth)
{
	iferr_scope;
	const maxon::Int node = from.node;
	const maxon::String op = _view.GetOption(node, "operation");
	const maxon::Bool compares = op == "LESS_THAN"_s || op == "GREATER_THAN"_s;
	const Value a = Input(node, "Value", depth, compares) iferr_return;
	const Value b = Input(node, "Value_001", depth, compares) iferr_return;
	Value result;
	maxon::Bool done = true;
	if (op == "ADD"_s)
	{
		result = Arith(OCTANE_ADD, a, b, node) iferr_return;
	}
	else if (op == "SUBTRACT"_s)
	{
		result = Arith(OCTANE_SUBTRACT, a, b, node) iferr_return;
	}
	else if (op == "MULTIPLY"_s)
	{
		result = Arith(OCTANE_MULTIPLY, a, b, node) iferr_return;
	}
	else if (op == "MULTIPLY_ADD"_s)
	{
		const Value c = Input(node, "Value_002", depth) iferr_return;
		const Value product = Arith(OCTANE_MULTIPLY, a, b) iferr_return;
		result = Arith(OCTANE_ADD, product, c, node) iferr_return;
	}
	else if (op == "DIVIDE"_s && b.IsConstant())
	{
		result = Arith(OCTANE_MULTIPLY, a, Value::Number(b.value.x != 0.0 ? 1.0 / b.value.x : 0.0), node) iferr_return;
	}
	else if (op == "MINIMUM"_s)
	{
		result = Clamped(a, Value::Number(-UNBOUNDED), b, node) iferr_return;
	}
	else if (op == "MAXIMUM"_s)
	{
		result = Clamped(a, b, Value::Number(UNBOUNDED), node) iferr_return;
	}
	else if ((op == "POWER"_s && b.IsConstant() && b.value.x > 0.0) || op == "SQRT"_s)
	{
		result = Power(a, op == "SQRT"_s ? 0.5 : b.value.x, node) iferr_return;
	}
	else if (compares)
	{
		// Comparison of the luminances: A < B (0) or A > B (1), "if true" 1, "if false" 0 (forward: Comparison).
		if (a.IsConstant() && b.IsConstant())
		{
			result = Value::Number((op == "LESS_THAN"_s ? a.value.x < b.value.x : a.value.x > b.value.x) ? 1.0 : 0.0);
		}
		else
		{
			cinema::BaseShader* const shader = Make(OCTANE_COMPARE, node) iferr_return;
			Link(shader, COMPARE_A, a) iferr_return;
			Link(shader, COMPARE_B, b) iferr_return;
			Link(shader, COMPARE_TRUE, Value::Number(1.0)) iferr_return;
			Link(shader, COMPARE_FALSE, Value::Number(0.0)) iferr_return;
			Set(shader, COMPARE_OPERATION, cinema::GeData(cinema::Int32(op == "LESS_THAN"_s ? 0 : 1)));
			result = Value::Of(shader, true);
		}
	}
	else
	{
		done = false;
	}
	if (!done)
	{
		_problem = FormatString("@ (@) has no Octane shader@", Words(node), op, op == "DIVIDE"_s || op == "POWER"_s ? " for what is wired into its second value"_s : maxon::String());
		return Value::Failed();
	}
	if (_view.GetSwitch(node, "use_clamp"))
	{
		result = Clamped(result, Value::Number(0.0), Value::Number(1.0)) iferr_return;
	}
	return result;
}

// The Vector Math node: Add, Subtract, Multiply, Scale, Multiply Add, Minimum, Maximum, a division by a constant, a dot product with a
// constant, typed or wired (exact: the forward translation's ToRec709 and ToRenderSpace chains are made of these and Combine XYZ).
maxon::Result<Value> OctaneWriter::VectorMathNode(const NodeOutput& from, maxon::Int depth)
{
	iferr_scope;
	const maxon::Int node = from.node;
	const maxon::String op = _view.GetOption(node, "operation");
	const Value a = Input(node, "Vector", depth) iferr_return;
	const Value b = Input(node, "Vector_001", depth) iferr_return;
	if (op == "DOT_PRODUCT"_s && (a.IsConstant() || b.IsConstant()))
	{
		// v . w on the Cycles node's own numbers, w the constant; a typed w as typed, without the way through Rec.709 and back.
		const maxon::Bool firstConstant = a.IsConstant();
		const maxon::Char* const constantInput = firstConstant ? "Vector" : "Vector_001";
		const cinema::Vector w = _view.GetWire(node, constantInput).IsValid() ? Numbers(firstConstant ? a : b) : _view.GetVector(node, constantInput);
		const Value& v = firstConstant ? b : a;
		return WeightedSum(v, OctaneWeights(v, w), node);
	}
	if (op == "ADD"_s)
		return Arith(OCTANE_ADD, a, b, node);
	if (op == "SUBTRACT"_s)
		return Arith(OCTANE_SUBTRACT, a, b, node);
	if (op == "MULTIPLY"_s)
		return Arith(OCTANE_MULTIPLY, a, b, node);
	if (op == "SCALE"_s)
	{
		const Value scale = Input(node, "Scale", depth) iferr_return;
		return Arith(OCTANE_MULTIPLY, a, scale, node);
	}
	if (op == "MULTIPLY_ADD"_s)
	{
		const Value c = Input(node, "Vector_002", depth) iferr_return;
		const Value product = Arith(OCTANE_MULTIPLY, a, b) iferr_return;
		return Arith(OCTANE_ADD, product, c, node);
	}
	if (op == "MINIMUM"_s)
		return Clamped(a, Value::Number(-UNBOUNDED), b, node);
	if (op == "MAXIMUM"_s)
		return Clamped(a, b, Value::Number(UNBOUNDED), node);
	if (op == "DIVIDE"_s && a.IsConstant() && b.IsConstant())
	{
		// Cycles gives 0 where the divisor is 0.
		const cinema::Vector u = Numbers(a);
		const cinema::Vector v = Numbers(b);
		return Constant(cinema::Vector(v.x != 0.0 ? u.x / v.x : 0.0, v.y != 0.0 ? u.y / v.y : 0.0, v.z != 0.0 ? u.z / v.z : 0.0), a.grey && b.grey);
	}
	if (op == "DIVIDE"_s && b.IsConstant() && (b.grey ? b.value.x != 0.0 : maxon::Min(b.value.x, maxon::Min(b.value.y, b.value.z)) > 0.0))
	{
		// The divisor is a vector of the render space; as a factor per channel it is taken in Rec.709 numbers as they stand (a grey: exact).
		Value inverse;
		inverse.value = cinema::Vector(1.0 / b.value.x, 1.0 / b.value.y, 1.0 / b.value.z);
		inverse.grey = b.grey;
		return Arith(OCTANE_MULTIPLY, a, inverse, node);
	}
	_problem = FormatString("@ (@) has no Octane shader", Words(node), op);
	return Value::Failed();
}

// The three numbers a Combine Color or Combine XYZ node makes its colour or vector of.
maxon::Result<void> OctaneWriter::CombineInputs(maxon::Int node, maxon::Int depth, Value (&parts)[3])
{
	iferr_scope;
	const maxon::Bool color = _view.Is(node, "ShaderNodeCombineColor");
	const maxon::Char* const inputs[3] = { color ? "Red" : "X", color ? "Green" : "Y", color ? "Blue" : "Z" };
	for (maxon::Int i = 0; i < 3; ++i)
	{
		parts[i] = Input(node, inputs[i], depth) iferr_return;
	}
	return maxon::OK;
}

// The colour nodes: Invert, Hue/Saturation/Value, Gamma, Brightness/Contrast, Separate and Combine (Color, XYZ), Map Range, Clamp,
// RGB to BW.
maxon::Result<Value> OctaneWriter::ColorNode(const NodeOutput& from, maxon::Int depth, maxon::Bool& handled)
{
	iferr_scope;
	const maxon::Int node = from.node;
	handled = true;
	if (_view.Is(node, "ShaderNodeInvert"))
	{
		const Value color = Input(node, "Color", depth) iferr_return;
		const Value fac = Input(node, "Fac", depth) iferr_return;
		if (fac.IsConstant() && fac.value.x == 1.0)
			return Inverted(color, node);
		const Value inverse = Inverted(color) iferr_return;
		return Lerp(fac, color, inverse, node);
	}
	if (_view.Is(node, "ShaderNodeHueSaturation"))
	{
		// Color Correction (forward: ColorCorrection, measured): its hue turns the HSV hue by hue x 180 degrees (Blender's Hue 0.5 is no
		// turn, one turn is 1), its brightness multiplies (Blender's Value multiplies the HSV value: the same), its mask mixes the input
		// with the result (Blender's Fac); its saturation moves towards the Rec.709 luminance where Blender scales the HSV saturation.
		const Value color = Input(node, "Color", depth) iferr_return;
		cinema::BaseShader* const shader = Make(OCTANE_COLOR_CORRECTION, node) iferr_return;
		Link(shader, CC_TEXTURE, color) iferr_return;
		for (const maxon::Char* input : { "Hue", "Saturation", "Fac" })
		{
			if (_view.GetWire(node, input).IsValid())
			{
				_notes.Say(FormatString("what is wired into the @ of @ is left out; its value is used.", maxon::String(input), Words(node))) iferr_return;
			}
		}
		maxon::Float64 hue = 2.0 * (_view.GetFloat(node, "Hue") - 0.5);
		hue -= 2.0 * maxon::Floor((hue + 1.0) / 2.0);
		Set(shader, CC_HUE, cinema::GeData(cinema::Float(hue)));
		const maxon::Float64 saturation = _view.GetFloat(node, "Saturation");
		Set(shader, CC_SATURATION, cinema::GeData(cinema::Float(saturation)));
		if (maxon::Abs(saturation - 1.0) > 1e-6)
		{
			_notes.Say(FormatString("@ changes the saturation, which Octane's Color Correction does as a look-alike (towards the luminance, where Blender scales the "
				"HSV saturation).", Words(node))) iferr_return;
		}
		const Value value = Input(node, "Value", depth) iferr_return;
		Pair(shader, CC_BRIGHTNESS, CC_BRIGHTNESS_LINK, value) iferr_return;
		Set(shader, CC_MASK, cinema::GeData(cinema::Float(maxon::Clamp01(_view.GetFloat(node, "Fac")))));
		if (hue != 0.0)
			PerChannel(color);
		return Value::Of(shader, color.grey, color.data);
	}
	if (_view.Is(node, "ShaderNodeGamma"))
	{
		const Value color = Input(node, "Color", depth) iferr_return;
		if (_view.GetWire(node, "Gamma").IsValid())
		{
			_notes.Say(FormatString("what is wired into the Gamma of @ is left out; its value is used.", Words(node))) iferr_return;
		}
		const maxon::Float64 gamma = _view.GetFloat(node, "Gamma");
		if (color.IsConstant())
			return Constant(PowerOf(Numbers(color), gamma), color.grey);
		return Power(color, gamma, node);
	}
	if (_view.Is(node, "ShaderNodeBrightContrast"))
	{
		// Blender's: max((1 + c) x + (b - c / 2), 0).
		const Value color = Input(node, "Color", depth) iferr_return;
		if (_view.GetWire(node, "Bright").IsValid() || _view.GetWire(node, "Contrast").IsValid())
		{
			_notes.Say(FormatString("the brightness and contrast wired into @ are left out; their values are used.", Words(node))) iferr_return;
		}
		const maxon::Float64 bright = _view.GetFloat(node, "Bright");
		const maxon::Float64 contrast = _view.GetFloat(node, "Contrast");
		const Value scaled = Arith(OCTANE_MULTIPLY, color, Value::Number(1.0 + contrast)) iferr_return;
		const maxon::Float64 shift = bright - 0.5 * contrast;
		const Value moved = Arith(shift >= 0.0 ? OCTANE_ADD : OCTANE_SUBTRACT, scaled, Value::Number(maxon::Abs(shift))) iferr_return;
		return Clamped(moved, Value::Number(0.0), Value::Number(UNBOUNDED), node);
	}
	if (_view.Is(node, "ShaderNodeSeparateColor") || _view.Is(node, "ShaderNodeSeparateXYZ"))
	{
		const maxon::Bool color = _view.Is(node, "ShaderNodeSeparateColor");
		const maxon::String mode = color ? _view.GetOption(node, "mode") : "RGB"_s;
		const maxon::String& socket = from.socket;
		const maxon::Int index = socket == "Red"_s || socket == "X"_s ? 0 : (socket == "Green"_s || socket == "Y"_s ? 1 : 2);
		const Value input = Input(node, color ? "Color" : "Vector", depth) iferr_return;
		if (mode == "RGB"_s)
			return Channel(input, index, node);
		// HSV, HSL: the Channel picker's conversions (1 RGB to HSV, 3 RGB to HSL; hue in turns, measured), on Rec.709's numbers.
		PerChannel(input);
		cinema::BaseShader* const shader = Make(OCTANE_CHANNEL_PICKER, node) iferr_return;
		Link(shader, PICKER_INPUT, input) iferr_return;
		Set(shader, PICKER_CONVERSION, cinema::GeData(cinema::Int32(mode == "HSL"_s ? 3 : 1)));
		Set(shader, PICKER_CHANNEL, cinema::GeData(cinema::Int32(index)));
		return Value::Of(shader, true);
	}
	if (_view.Is(node, "ShaderNodeCombineColor") || _view.Is(node, "ShaderNodeCombineXYZ"))
	{
		// The render space's numbers as a colour (Combined); HSV and HSL through the Channel merger's conversions (forward: ChannelMerger:
		// each input gives its own channel, a grey gives it).
		const maxon::Bool color = _view.Is(node, "ShaderNodeCombineColor");
		const maxon::String mode = color ? _view.GetOption(node, "mode") : "RGB"_s;
		Value parts[3];
		CombineInputs(node, depth, parts) iferr_return;
		if (mode == "RGB"_s)
			return Combined(parts, node);
		// HSV, HSL: the Channel merger's conversions (2 HSV to RGB, 4 HSL to RGB), which give Rec.709's numbers.
		if (!_colors.IsRec709())
		{
			_notes.Say(FormatString("@ makes a colour of @ numbers, which Octane takes in linear Rec.709 and this document in its render space: the colour "
				"differs (a look-alike).", Words(node), mode)) iferr_return;
		}
		cinema::BaseShader* const shader = Make(OCTANE_CHANNEL_MERGER, node) iferr_return;
		const maxon::Int32 ids[3] = { MERGER_RED, MERGER_GREEN, MERGER_BLUE };
		for (maxon::Int i = 0; i < 3; ++i)
		{
			Link(shader, ids[i], parts[i]) iferr_return;
		}
		Set(shader, MERGER_CONVERSION, cinema::GeData(cinema::Int32(mode == "HSL"_s ? 4 : 2)));
		return Value::Of(shader, false);
	}
	if (_view.Is(node, "ShaderNodeMapRange"))
	{
		if (_view.GetOption(node, "data_type") != "FLOAT"_s || _view.GetOption(node, "interpolation_type") != "LINEAR"_s)
		{
			_problem = FormatString("@ (@, @) has no Octane counterpart; only a linear one of numbers has", Words(node), _view.GetOption(node, "data_type"),
				_view.GetOption(node, "interpolation_type"));
			return Value::Failed();
		}
		for (const maxon::Char* input : { "From Min", "From Max", "To Min", "To Max" })
		{
			if (_view.GetWire(node, input).IsValid())
			{
				_notes.Say(FormatString("what is wired into the @ of @ is left out; its value is used.", maxon::String(input), Words(node))) iferr_return;
			}
		}
		const Value value = Input(node, "Value", depth) iferr_return;
		const maxon::Float64 a = _view.GetFloat(node, "From Min");
		const maxon::Float64 b = _view.GetFloat(node, "From Max");
		const maxon::Float64 c = _view.GetFloat(node, "To Min");
		const maxon::Float64 d = _view.GetFloat(node, "To Max");
		const maxon::Float64 k = b != a ? (d - c) / (b - a) : 0.0;
		const maxon::Float64 shift = c - a * k;
		const Value scaled = Arith(OCTANE_MULTIPLY, value, Value::Number(k)) iferr_return;
		Value result = Arith(shift >= 0.0 ? OCTANE_ADD : OCTANE_SUBTRACT, scaled, Value::Number(maxon::Abs(shift)), node) iferr_return;
		if (_view.GetSwitch(node, "clamp"))
		{
			result = Clamped(result, Value::Number(maxon::Min(c, d)), Value::Number(maxon::Max(c, d))) iferr_return;
		}
		return result;
	}
	if (_view.Is(node, "ShaderNodeClamp"))
	{
		const Value value = Input(node, "Value", depth) iferr_return;
		Value low = Input(node, "Min", depth) iferr_return;
		Value high = Input(node, "Max", depth) iferr_return;
		if (_view.GetOption(node, "clamp_type") == "RANGE"_s && low.IsConstant() && high.IsConstant() && low.value.x > high.value.x)
			std::swap(low, high);
		return Clamped(value, low, high, node);
	}
	if (_view.Is(node, "ShaderNodeRGBToBW"))
	{
		const Value color = Input(node, "Color", depth) iferr_return;
		return Luminance(color, node);
	}
	handled = false;
	return Value::Failed();
}

// ---- The walk: surfaces -------------------------------------------------------------------------------------------------------

// True when @p from becomes an OpenPBR made for it alone whose opacity is 1 and unlinked, so that a Mix Shader with a Transparent BSDF can
// set its opacity: a Principled BSDF without alpha, or one of the plain BSDFs.
maxon::Bool OctaneWriter::OwnOpenPbr(const NodeOutput& from) const
{
	if (!from.IsValid())
		return false;
	if (_view.Is(from.node, "ShaderNodeBsdfPrincipled"))
		return !_view.GetWire(from.node, "Alpha").IsValid() && _view.GetFloat(from.node, "Alpha") >= 1.0;
	for (const maxon::Char* lobe : { "ShaderNodeBsdfDiffuse", "ShaderNodeBsdfAnisotropic", "ShaderNodeBsdfMetallic", "ShaderNodeBsdfGlass", "ShaderNodeBsdfRefraction",
		"ShaderNodeBsdfTranslucent", "ShaderNodeBsdfSheen", "ShaderNodeEmission" })
	{
		if (_view.Is(from.node, lobe))
			return true;
	}
	return false;
}

maxon::Result<Surface> OctaneWriter::SurfaceOf(const NodeOutput& from, maxon::Int depth)
{
	iferr_scope;
	_problem = maxon::String();
	if (!from.IsValid())
		return Surface();
	if (_surfacePath.Contains(from.node))
	{
		_problem = FormatString("the shaders are wired in a loop at @", Words(from.node));
		return Surface();
	}
	if (depth > MAX_DEPTH)
	{
		_problem = "the shaders are nested too deeply"_s;
		return Surface();
	}
	if (++_surfaces > MAX_SURFACES)
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, FormatString("more than @ shaders to convert: the graph branches too often to be copied per use", MAX_SURFACES));
	_surfacePath.Append(from.node) iferr_return;
	const Surface surface = MakeSurface(from, depth) iferr_return;
	_surfacePath.Pop();
	return surface;
}

maxon::Result<Surface> OctaneWriter::MakeSurface(const NodeOutput& from, maxon::Int depth)
{
	iferr_scope;
	const maxon::Int node = from.node;
	if (_view.Is(node, "ShaderNodeBsdfPrincipled"))
		return OpenPbr(node, depth);
	if (_view.Is(node, "ShaderNodeMixShader"))
		return MixShader(node, depth);
	if (_view.Is(node, "ShaderNodeAddShader"))
		return AddShader(node, depth);
	for (const maxon::Char* lobe : { "ShaderNodeBsdfDiffuse", "ShaderNodeBsdfAnisotropic", "ShaderNodeBsdfMetallic", "ShaderNodeBsdfGlass", "ShaderNodeBsdfRefraction",
		"ShaderNodeBsdfTranslucent", "ShaderNodeBsdfSheen", "ShaderNodeBsdfTransparent", "ShaderNodeEmission" })
	{
		if (_view.Is(node, lobe))
			return Lobe(node, depth);
	}
	_problem = FormatString("@ has no counterpart in an Octane material", Words(node));
	return Surface();
}

// What is wired into a BSDF's Normal (or the Principled BSDF's Coat Normal) as OpenPBR's normal map and bump (forward:
// PinBumpAndNormal): a Normal Map's picture into the normal pin (TANGENT, Strength 1), a Bump's height into the bump pin with its height
// in metres = Distance x Strength (exact at Strength 1), a Normal Map wired into the Bump's Normal into the normal pin beside it.
maxon::Result<void> OctaneWriter::NormalOf(cinema::BaseMaterial* material, maxon::Int node, const maxon::Char* input, maxon::Bool coat, maxon::Int depth)
{
	iferr_scope;
	const NodeOutput wire = _view.GetWire(node, input);
	if (!wire.IsValid())
		return maxon::OK;
	auto normalMap = [&](maxon::Int map) -> maxon::Result<void>
	{
		iferr_scope;
		const maxon::String space = _view.GetOption(map, "space");
		if (space != "TANGENT"_s)
		{
			_notes.Say(FormatString("@ is in the space \"@\", which Octane's normal map is not (tangent space); it is left out.", Words(map), space)) iferr_return;
			return maxon::OK;
		}
		// The normal pin takes the picture's numbers as they stand, so a colour put together of three numbers (a picture whose green is
		// turned over) goes in as those three, not as the colour of Rec.709 they are elsewhere.
		const NodeOutput picture = _view.GetWire(map, "Color");
		const maxon::Bool combined = _view.Is(picture.node, "ShaderNodeCombineXYZ")
			|| (_view.Is(picture.node, "ShaderNodeCombineColor") && _view.GetOption(picture.node, "mode") == "RGB"_s);
		Value color;
		if (combined)
		{
			Value parts[3];
			CombineInputs(picture.node, depth + 2, parts) iferr_return;
			if (!parts[0].IsConstant() || !parts[1].IsConstant() || !parts[2].IsConstant())
			{
				color = Merged(parts, picture.node) iferr_return;
			}
		}
		else
		{
			color = Input(map, "Color", depth + 1) iferr_return;
		}
		if (color.IsConstant())
		{
			_notes.Say(FormatString("@ has no picture wired into its Color; it is left out.", Words(map))) iferr_return;
			return maxon::OK;
		}
		if (maxon::Abs(_view.GetFloat(map, "Strength") - 1.0) > 1e-6 || _view.GetWire(map, "Strength").IsValid())
		{
			_notes.Say(FormatString("the Strength of @ is left out (Octane's normal map has none: 1).", Words(map))) iferr_return;
		}
		if (_view.GetOption(map, "convention") == "DIRECTX"_s)
		{
			_notes.Say(FormatString("@ reads a DirectX normal map; Octane reads it as OpenGL (green up).", Words(map))) iferr_return;
		}
		if (_view.GetOption(map, "uv_map").IsPopulated())
		{
			_notes.Say(FormatString("@ uses the UV map \"@\"; Octane uses the object's first.", Words(map), _view.GetOption(map, "uv_map"))) iferr_return;
		}
		PinLink(material, coat ? PBR_COAT_NORMAL : PBR_NORMAL, color.shader) iferr_return;
		return maxon::OK;
	};
	if (_view.Is(wire.node, "ShaderNodeNormalMap"))
		return normalMap(wire.node);
	if (_view.Is(wire.node, "ShaderNodeBump") && !coat)
	{
		const maxon::Int bump = wire.node;
		const Value height = Input(bump, "Height", depth + 1) iferr_return;
		if (height.IsConstant())
		{
			_notes.Say(FormatString("@ has no height wired into it that varies, so it bumps nothing; it is left out.", Words(bump))) iferr_return;
			return maxon::OK;
		}
		if (_view.GetWire(bump, "Distance").IsValid() || _view.GetWire(bump, "Strength").IsValid())
		{
			_notes.Say(FormatString("the Distance and Strength wired into @ are left out; their values are used.", Words(bump))) iferr_return;
		}
		PinLink(material, PBR_BUMP, height.shader) iferr_return;
		const maxon::Float64 metres = _view.GetFloat(bump, "Distance") * _view.GetFloat(bump, "Strength") * (_view.GetSwitch(bump, "invert") ? -1.0 : 1.0);
		SetPin(material, PBR_BUMP_HEIGHT, cinema::GeData(cinema::Float(metres)), cinema::DTYPE_REAL) iferr_return;
		const NodeOutput under = _view.GetWire(bump, "Normal");
		if (under.IsValid())
		{
			if (_view.Is(under.node, "ShaderNodeNormalMap"))
			{
				normalMap(under.node) iferr_return;
			}
			else
			{
				_notes.Say(FormatString("the normal wired into @ is left out (Octane's bump bumps the surface's own).", Words(bump))) iferr_return;
			}
		}
		return maxon::OK;
	}
	_notes.Say(FormatString("@ wired into the @ of @ has no counterpart in an Octane material; it is left out.", Words(wire.node), maxon::String(input),
		Words(node))) iferr_return;
	return maxon::OK;
}

// Emission: OpenPBR's weight 1, its luminance the strength, its colour (forward: luminance x colour is the radiance seen, whatever the
// weight; from the front only).
maxon::Result<void> OctaneWriter::Emission(cinema::BaseMaterial* material, const Value& strength, const Value& color)
{
	iferr_scope;
	const maxon::Bool emits = !strength.IsConstant() || strength.value.x != 0.0;
	SetPin(material, PBR_EMISSION_WEIGHT, cinema::GeData(cinema::Float(emits ? 1.0 : 0.0)), cinema::DTYPE_REAL) iferr_return;
	Pin(material, PBR_EMISSION_LUMINANCE, strength, false) iferr_return;
	Pin(material, PBR_EMISSION_COLOR, color, true) iferr_return;
	return maxon::OK;
}

// The Principled BSDF as OpenPBR: the inverse of octane_surfaces.cpp, BuildOctaneOpenPbr (and of the table in docs/reference/c4d-sdk.md,
// "Converting to an Octane material"). Every input is written, OpenPBR's defaults being others than Blender's.
maxon::Result<Surface> OctaneWriter::OpenPbr(maxon::Int node, maxon::Int depth)
{
	iferr_scope;
	cinema::BaseMaterial* const material = NewMaterial(OCTANE_OPENPBR_MATERIAL, node) iferr_return;
	const Target target(*this, material);
	auto in = [&](const maxon::Char* input) -> maxon::Result<Value> { return Input(node, input, depth); };
	auto number = [&](maxon::Int32 pin, maxon::Float64 x) -> maxon::Result<void> { return SetPin(material, pin, cinema::GeData(cinema::Float(x)), cinema::DTYPE_REAL); };

	const Value base = in("Base Color") iferr_return;
	Pin(material, PBR_BASE_COLOR, base, true) iferr_return;
	number(PBR_BASE_WEIGHT, 1.0) iferr_return;
	// "EON" (Oren-Nayar, energy preserving, OpenPBR's default) is Blender's Diffuse Roughness (forward: taken 1:1).
	SetPin(material, PBR_DIFFUSE_MODEL, cinema::GeData(cinema::Int32(3)), cinema::DTYPE_LONG) iferr_return;
	const Value diffuseRoughness = in("Diffuse Roughness") iferr_return;
	Pin(material, PBR_DIFFUSE_ROUGHNESS, diffuseRoughness, false) iferr_return;
	const Value metallic = in("Metallic") iferr_return;
	Pin(material, PBR_METALNESS, metallic, false) iferr_return;
	// A specular weight of 1 is the level 0.5 (forward: x 0.5, measured); above 1 written as it is (Octane takes it; not run above 1).
	const Value level = in("Specular IOR Level") iferr_return;
	const Value weight = Arith(OCTANE_MULTIPLY, level, Value::Number(2.0)) iferr_return;
	Pin(material, PBR_SPECULAR_WEIGHT, weight, false) iferr_return;
	const Value tint = in("Specular Tint") iferr_return;
	Pin(material, PBR_SPECULAR_COLOR, tint, true) iferr_return;
	const Value roughness = in("Roughness") iferr_return;
	Pin(material, PBR_SPECULAR_ROUGHNESS, roughness, false) iferr_return;
	number(PBR_SPECULAR_IOR, _view.GetFloat(node, "IOR")) iferr_return;
	number(PBR_SPECULAR_ANISOTROPY, _view.GetFloat(node, "Anisotropic")) iferr_return;

	// One colour for diffuse, subsurface and transmission in Blender; in OpenPBR the transmission's is its own: the base colour to the
	// power of 1 / 1.8 in Rec.709 (forward: the transmission colour to the power of 1.8, a fit on balls).
	const Value transmission = in("Transmission Weight") iferr_return;
	Pin(material, PBR_TRANSMISSION_WEIGHT, transmission, false) iferr_return;
	if (!transmission.IsConstant() || transmission.value.x > 0.0)
	{
		const Value baseAgain = in("Base Color") iferr_return;
		const Value glassColor = Power(baseAgain, 1.0 / 1.8) iferr_return;
		Pin(material, PBR_TRANSMISSION_COLOR, glassColor, true) iferr_return;
	}
	// Subsurface: OpenPBR's colour the base colour (forward: the base mixed towards it), its radius Blender's Scale, its radius scale
	// (a colour, not converted) Blender's Radius (forward: Radius = OpenPBR's scale, Scale = its radius).
	const Value subsurface = in("Subsurface Weight") iferr_return;
	Pin(material, PBR_SUBSURFACE_WEIGHT, subsurface, false) iferr_return;
	if (!subsurface.IsConstant() || subsurface.value.x > 0.0)
	{
		const Value baseAgain = in("Base Color") iferr_return;
		Pin(material, PBR_SUBSURFACE_COLOR, baseAgain, true) iferr_return;
		SetPin(material, PBR_SUBSURFACE_SCALE, cinema::GeData(_view.GetVector(node, "Subsurface Radius")), cinema::DTYPE_VECTOR) iferr_return;
		number(PBR_SUBSURFACE_RADIUS, _view.GetFloat(node, "Subsurface Scale")) iferr_return;
		number(PBR_SUBSURFACE_ANISOTROPY, _view.GetFloat(node, "Subsurface Anisotropy")) iferr_return;
	}
	// The coat, without OpenPBR's darkening of the base (Blender's coat does not darken; forward names a darkening above 0).
	const Value coat = in("Coat Weight") iferr_return;
	Pin(material, PBR_COAT_WEIGHT, coat, false) iferr_return;
	const Value coatTint = in("Coat Tint") iferr_return;
	Pin(material, PBR_COAT_COLOR, coatTint, true) iferr_return;
	const Value coatRoughness = in("Coat Roughness") iferr_return;
	Pin(material, PBR_COAT_ROUGHNESS, coatRoughness, false) iferr_return;
	number(PBR_COAT_IOR, _view.GetFloat(node, "Coat IOR")) iferr_return;
	number(PBR_COAT_DARKENING, 0.0) iferr_return;
	// Sheen as OpenPBR's fuzz (a look-alike both ways).
	const Value sheen = in("Sheen Weight") iferr_return;
	Pin(material, PBR_FUZZ_WEIGHT, sheen, false) iferr_return;
	const Value sheenTint = in("Sheen Tint") iferr_return;
	Pin(material, PBR_FUZZ_COLOR, sheenTint, true) iferr_return;
	const Value sheenRoughness = in("Sheen Roughness") iferr_return;
	Pin(material, PBR_FUZZ_ROUGHNESS, sheenRoughness, false) iferr_return;
	const Value strength = in("Emission Strength") iferr_return;
	const Value emissionColor = in("Emission Color") iferr_return;
	Emission(material, strength, emissionColor) iferr_return;
	// The thin film: weight 1 where it has a thickness, in micrometres (Blender's in nanometres).
	const maxon::Float64 film = _view.GetFloat(node, "Thin Film Thickness");
	if (film > 0.0)
	{
		number(PBR_FILM_WEIGHT, 1.0) iferr_return;
		number(PBR_FILM_THICKNESS, film / 1000.0) iferr_return;
		number(PBR_FILM_IOR, _view.GetFloat(node, "Thin Film IOR")) iferr_return;
	}
	const Value alpha = in("Alpha") iferr_return;
	Pin(material, PBR_OPACITY, alpha, false) iferr_return;
	if (_view.GetFloat(node, "Thin Wall") != 0.0 || _view.GetWire(node, "Thin Wall").IsValid())
	{
		SetPin(material, PBR_THIN_WALL, cinema::GeData(cinema::Int32(1)), cinema::DTYPE_LONG) iferr_return;
	}
	NormalOf(material, node, "Normal", false, depth) iferr_return;
	NormalOf(material, node, "Coat Normal", true, depth) iferr_return;

	// What OpenPBR has no word for, or the forward translation reads only as a value.
	maxon::String left;
	auto leftOut = [&left](const maxon::Char* what) { left += (left.IsPopulated() ? ", "_s : maxon::String()) + maxon::String(what); };
	for (const maxon::Char* input : { "IOR", "Anisotropic", "Subsurface Radius", "Subsurface Scale", "Coat IOR", "Thin Film Thickness", "Thin Film IOR" })
	{
		if (_view.GetWire(node, input).IsValid())
			leftOut(input);
	}
	if (left.IsPopulated())
	{
		_notes.Say(FormatString("what is wired into the Principled BSDF's @ is left out (OpenPBR takes a value there); the values are used.", left)) iferr_return;
		left = maxon::String();
	}
	if (_view.GetWire(node, "Tangent").IsValid())
		leftOut("Tangent");
	if (_view.GetFloat(node, "Anisotropic Rotation") != 0.0 || _view.GetWire(node, "Anisotropic Rotation").IsValid())
		leftOut("Anisotropic Rotation");
	if (maxon::Abs(_view.GetFloat(node, "Subsurface IOR") - 1.4) > 1e-4 || _view.GetWire(node, "Subsurface IOR").IsValid())
		leftOut("Subsurface IOR");
	if (_view.GetFloat(node, "Transmission Dispersion Scale") != 0.0 || _view.GetWire(node, "Transmission Dispersion Scale").IsValid())
		leftOut("Transmission Dispersion");
	if (left.IsPopulated())
	{
		_notes.Say(FormatString("the Principled BSDF's @ @ no counterpart in Octane's OpenPBR; left out.", left, left.Find(", "_s, nullptr) ? "have"_s : "has"_s)) iferr_return;
	}
	Surface surface;
	surface.material = material;
	surface.emissionFree = strength.IsConstant() && strength.value.x == 0.0;
	return surface;
}

// The plain BSDFs, Emission and Transparent: OpenPBR with that lobe alone; Transparent as the Null material.
maxon::Result<Surface> OctaneWriter::Lobe(maxon::Int node, maxon::Int depth)
{
	iferr_scope;
	auto in = [&](const maxon::Char* input) -> maxon::Result<Value> { return Input(node, input, depth); };
	if (_view.Is(node, "ShaderNodeBsdfTransparent"))
	{
		// The Null material: what lies behind shows (forward: BuildNull, measured whatever its opacity).
		cinema::BaseMaterial* const material = NewMaterial(OCTANE_NULL_MATERIAL, node) iferr_return;
		if (!IsClearTransparent(_view, NodeOutput { node, "BSDF"_s }))
		{
			_notes.Say(FormatString("@ has a colour, which Octane's Null material has not: it lets everything through.", Words(node))) iferr_return;
		}
		Surface surface;
		surface.material = material;
		return surface;
	}
	cinema::BaseMaterial* const material = NewMaterial(OCTANE_OPENPBR_MATERIAL, node) iferr_return;
	const Target target(*this, material);
	auto number = [&](maxon::Int32 pin, maxon::Float64 x) -> maxon::Result<void> { return SetPin(material, pin, cinema::GeData(cinema::Float(x)), cinema::DTYPE_REAL); };
	const Value black;
	maxon::Bool emissionFree = true;
	SetPin(material, PBR_DIFFUSE_MODEL, cinema::GeData(cinema::Int32(3)), cinema::DTYPE_LONG) iferr_return;
	number(PBR_BASE_WEIGHT, 1.0) iferr_return;
	number(PBR_COAT_DARKENING, 0.0) iferr_return;
	if (_view.Is(node, "ShaderNodeBsdfDiffuse") || _view.Is(node, "ShaderNodeBsdfTranslucent"))
	{
		const Value color = in("Color") iferr_return;
		Pin(material, PBR_BASE_COLOR, color, true) iferr_return;
		number(PBR_SPECULAR_WEIGHT, 0.0) iferr_return;
		if (_view.Is(node, "ShaderNodeBsdfDiffuse"))
		{
			const Value roughness = in("Roughness") iferr_return;
			Pin(material, PBR_DIFFUSE_ROUGHNESS, roughness, false) iferr_return;
		}
		else
		{
			number(PBR_DIFFUSE_ROUGHNESS, 0.0) iferr_return;
			_notes.Say(FormatString("@ is converted as a diffuse surface: OpenPBR lets no diffuse light through.", Words(node))) iferr_return;
		}
	}
	else if (_view.Is(node, "ShaderNodeBsdfAnisotropic") || _view.Is(node, "ShaderNodeBsdfMetallic"))
	{
		// A reflection of that colour: a metal of it; the Metallic BSDF's edge tint as OpenPBR's specular colour (its F82 tint).
		const maxon::Bool metallicNode = _view.Is(node, "ShaderNodeBsdfMetallic");
		const Value color = in(metallicNode ? "Base Color" : "Color") iferr_return;
		Pin(material, PBR_BASE_COLOR, color, true) iferr_return;
		number(PBR_METALNESS, 1.0) iferr_return;
		number(PBR_SPECULAR_WEIGHT, 1.0) iferr_return;
		const Value roughness = in("Roughness") iferr_return;
		Pin(material, PBR_SPECULAR_ROUGHNESS, roughness, false) iferr_return;
		number(PBR_SPECULAR_ANISOTROPY, _view.GetFloat(node, "Anisotropy")) iferr_return;
		if (metallicNode)
		{
			const Value edge = in("Edge Tint") iferr_return;
			Pin(material, PBR_SPECULAR_COLOR, edge, true) iferr_return;
			if (_view.GetOption(node, "fresnel_type") != "F82"_s && _view.GetOption(node, "fresnel_type").IsPopulated())
			{
				_notes.Say(FormatString("@ is converted with its colours (F82); its physical conductor's IOR and extinction are left out.", Words(node))) iferr_return;
			}
		}
		else
		{
			_notes.Say(FormatString("@ is converted as a metal of its colour, a look-alike: a metal's reflection changes towards the edges, the Glossy BSDF's does not.",
				Words(node))) iferr_return;
		}
	}
	else if (_view.Is(node, "ShaderNodeBsdfGlass") || _view.Is(node, "ShaderNodeBsdfRefraction"))
	{
		// The Glass BSDF tints at every crossing of its surface, the Principled BSDF by the square root of its base colour at each (a ball
		// crossed twice: once): the Principled base colour of the same glass is the colour squared, OpenPBR's transmission colour that to
		// the power of 1 / 1.8 (as the Principled BSDF's).
		const Value color = in("Color") iferr_return;
		Pin(material, PBR_BASE_COLOR, color, true) iferr_return;
		number(PBR_TRANSMISSION_WEIGHT, 1.0) iferr_return;
		const Value glassColor = Power(color, 2.0 / 1.8) iferr_return;
		Pin(material, PBR_TRANSMISSION_COLOR, glassColor, true) iferr_return;
		// The Glass BSDF's colour tints its reflection too.
		const Value tint = in("Color") iferr_return;
		Pin(material, PBR_SPECULAR_COLOR, tint, true) iferr_return;
		number(PBR_SPECULAR_WEIGHT, 1.0) iferr_return;
		const Value roughness = in("Roughness") iferr_return;
		Pin(material, PBR_SPECULAR_ROUGHNESS, roughness, false) iferr_return;
		number(PBR_SPECULAR_IOR, _view.GetFloat(node, "IOR")) iferr_return;
		if (_view.Is(node, "ShaderNodeBsdfRefraction"))
		{
			_notes.Say(FormatString("@ is converted as glass: OpenPBR reflects where it refracts.", Words(node))) iferr_return;
		}
	}
	else if (_view.Is(node, "ShaderNodeBsdfSheen"))
	{
		Pin(material, PBR_BASE_COLOR, black, true) iferr_return;
		number(PBR_SPECULAR_WEIGHT, 0.0) iferr_return;
		number(PBR_FUZZ_WEIGHT, 1.0) iferr_return;
		const Value color = in("Color") iferr_return;
		Pin(material, PBR_FUZZ_COLOR, color, true) iferr_return;
		const Value roughness = in("Roughness") iferr_return;
		Pin(material, PBR_FUZZ_ROUGHNESS, roughness, false) iferr_return;
	}
	else
	{
		// Emission: no surface of its own.
		Pin(material, PBR_BASE_COLOR, black, true) iferr_return;
		number(PBR_SPECULAR_WEIGHT, 0.0) iferr_return;
		const Value strength = in("Strength") iferr_return;
		const Value color = in("Color") iferr_return;
		Emission(material, strength, color) iferr_return;
		emissionFree = false;
	}
	NormalOf(material, node, "Normal", false, depth) iferr_return;

	// What is wired where only a value is written, and what is not written at all.
	const maxon::Bool glass = _view.Is(node, "ShaderNodeBsdfGlass") || _view.Is(node, "ShaderNodeBsdfRefraction");
	const maxon::Bool metal = _view.Is(node, "ShaderNodeBsdfAnisotropic") || _view.Is(node, "ShaderNodeBsdfMetallic");
	const maxon::Char* const valueInput = glass ? "IOR" : "Anisotropy";
	if ((glass || metal) && _view.GetWire(node, valueInput).IsValid())
	{
		_notes.Say(FormatString("what is wired into the @ of @ is left out (OpenPBR takes a value there); its value is used.", maxon::String(valueInput),
			Words(node))) iferr_return;
	}
	maxon::String left;
	auto leftOut = [&left](const maxon::Char* what) { left += (left.IsPopulated() ? ", "_s : maxon::String()) + maxon::String(what); };
	if (glass && (_view.GetFloat(node, "Anisotropy") != 0.0 || _view.GetWire(node, "Anisotropy").IsValid()))
		leftOut("Anisotropy");
	if (_view.GetFloat(node, "Rotation") != 0.0 || _view.GetWire(node, "Rotation").IsValid())
		leftOut("Rotation");
	if (_view.GetWire(node, "Tangent").IsValid())
		leftOut("Tangent");
	if (_view.GetFloat(node, "Thin Film Thickness") > 0.0 || _view.GetWire(node, "Thin Film Thickness").IsValid())
		leftOut("Thin Film");
	if (left.IsPopulated())
	{
		_notes.Say(FormatString("the @ of @ @ not converted to Octane; left out.", left, Words(node), left.Find(", "_s, nullptr) ? "are"_s : "is"_s)) iferr_return;
	}
	Surface surface;
	surface.material = material;
	surface.emissionFree = emissionFree;
	return surface;
}

// A Mix Shader as Octane's Mix material (forward: BuildMix, amount 1 shows Material1, measured): Material1 the first shader, Material2
// the second, amount 1 - f; a wired factor through an Invert into the amount's link. Its two materials are materials of their own. Read
// first: the forward translations' glass shadow (the glass alone), and a clear Transparent BSDF with a surface (that surface's opacity).
maxon::Result<Surface> OctaneWriter::MixShader(maxon::Int node, maxon::Int depth)
{
	iferr_scope;
	const NodeOutput first = _view.GetWireAt(node, 1);
	const NodeOutput second = _view.GetWireAt(node, 2);
	if (IsGlassShadowMix(_view, node))
		return SurfaceOf(first, depth + 1);

	const maxon::Bool clearFirst = IsClearTransparent(_view, first);
	const maxon::Bool clearSecond = IsClearTransparent(_view, second);
	const NodeOutput other = clearFirst ? second : first;
	if (clearFirst != clearSecond && OwnOpenPbr(other))
	{
		const Surface surface = SurfaceOf(other, depth + 1) iferr_return;
		if (!surface.IsValid())
			return surface;
		// Opacity f where the transparent side is the first, 1 - f where it is the second.
		const Target target(*this, surface.material);
		Value factor = Input(node, "Fac", depth) iferr_return;
		if (factor.IsConstant())
			factor = Value::Number(maxon::Clamp01(factor.value.x));
		if (clearSecond)
		{
			factor = Inverted(factor) iferr_return;
		}
		Pin(surface.material, PBR_OPACITY, factor, false) iferr_return;
		return surface;
	}

	Surface a = SurfaceOf(first, depth + 1) iferr_return;
	if (!a.IsValid() && first.IsValid() && _problem.IsPopulated())
	{
		_notes.Say(FormatString("@; the Mix Shader's first shader is left out.", _problem)) iferr_return;
		_problem = maxon::String();
	}
	Surface b = SurfaceOf(second, depth + 1) iferr_return;
	if (!b.IsValid() && second.IsValid() && _problem.IsPopulated())
	{
		_notes.Say(FormatString("@; the Mix Shader's second shader is left out.", _problem)) iferr_return;
		_problem = maxon::String();
	}
	if (!a.IsValid() && !b.IsValid())
	{
		_problem = FormatString("@ mixes nothing Octane can hold", Words(node));
		return Surface();
	}
	if (!a.IsValid() || !b.IsValid())
	{
		// An empty slot is Octane's default grey (measured): the one shader alone instead, said.
		_notes.Say(FormatString("@ mixes one shader with nothing Octane can hold; the material is that shader alone.", Words(node))) iferr_return;
		return a.IsValid() ? a : b;
	}
	cinema::BaseMaterial* const material = NewMaterial(OCTANE_MIX_MATERIAL, node) iferr_return;
	const Target target(*this, material);
	SetLink(material, MIXMAT_MATERIAL1, a.material);
	SetLink(material, MIXMAT_MATERIAL2, b.material);
	const Value factor = Input(node, "Fac", depth) iferr_return;
	if (factor.IsConstant())
	{
		Set(material, MIXMAT_AMOUNT, cinema::GeData(cinema::Float(1.0 - maxon::Clamp01(factor.value.x))));
	}
	else
	{
		// A texture counts by its red channel (forward: ReadFactor); the factor is a grey (Input makes a number of a colour).
		const Value amount = Inverted(factor) iferr_return;
		Link(material, MIXMAT_AMOUNT_LINK, amount) iferr_return;
	}
	Surface surface;
	surface.material = material;
	return surface;
}

// Add Shader: Octane has no sum of two materials. An Emission added to a BSDF made for it alone is that BSDF's emission (OpenPBR's
// emission adds to its surface); otherwise the first shader is taken and the second named.
maxon::Result<Surface> OctaneWriter::AddShader(maxon::Int node, maxon::Int depth)
{
	iferr_scope;
	const NodeOutput first = _view.GetWireAt(node, 0);
	const NodeOutput second = _view.GetWireAt(node, 1);
	const maxon::Bool emissionFirst = first.IsValid() && _view.Is(first.node, "ShaderNodeEmission");
	const maxon::Bool emissionSecond = second.IsValid() && _view.Is(second.node, "ShaderNodeEmission");
	if (emissionFirst != emissionSecond)
	{
		const NodeOutput emission = emissionFirst ? first : second;
		const NodeOutput other = emissionFirst ? second : first;
		const Surface surface = SurfaceOf(other, depth + 1) iferr_return;
		if (surface.IsValid() && surface.emissionFree)
		{
			const Target target(*this, surface.material);
			const Value strength = Input(emission.node, "Strength", depth + 1) iferr_return;
			const Value color = Input(emission.node, "Color", depth + 1) iferr_return;
			Emission(surface.material, strength, color) iferr_return;
			Surface result = surface;
			result.emissionFree = false;
			return result;
		}
		if (surface.IsValid())
		{
			_notes.Say(FormatString("@ adds an emission to a surface that has one or is no OpenPBR of its own; Octane has no sum of two materials: the emission is "
				"left out.", Words(node))) iferr_return;
			return surface;
		}
		// The emission alone; the other is not walked a second time (nested Add Shaders would double the walk at each).
		if (_problem.IsPopulated())
		{
			_notes.Say(FormatString("@; the Add Shader's @ shader is left out.", _problem, emissionFirst ? "second"_s : "first"_s)) iferr_return;
		}
		return SurfaceOf(emission, depth + 1);
	}
	const Surface a = SurfaceOf(first, depth + 1) iferr_return;
	if (a.IsValid())
	{
		if (second.IsValid())
		{
			_notes.Say(FormatString("@: Octane has no sum of two materials; its first shader is taken, the second left out.", Words(node))) iferr_return;
		}
		return a;
	}
	if (first.IsValid() && _problem.IsPopulated())
	{
		_notes.Say(FormatString("@; the Add Shader's first shader is left out.", _problem)) iferr_return;
		_problem = maxon::String();
	}
	const Surface b = SurfaceOf(second, depth + 1) iferr_return;
	if (!b.IsValid())
		_problem = FormatString("@ adds nothing Octane can hold", Words(node));
	return b;
}

// The Displacement node into the Material Output's Displacement as Octane's Displacement node (forward: OctaneShaders::Displacement, the
// mesh lifted by height x (red channel - mid level) in document units along the normal): an Image Texture's picture only (Octane's
// texture displacement takes no other), its height Blender's Scale in document units, its mid level Blender's.
maxon::Result<void> OctaneWriter::Displacement(cinema::BaseMaterial* material, const NodeOutput& from)
{
	iferr_scope;
	if (!_view.Is(from.node, "ShaderNodeDisplacement"))
	{
		_notes.Say(FormatString("@ wired into the Material Output's Displacement has no Octane counterpart; the surface is not displaced.", Words(from.node))) iferr_return;
		return maxon::OK;
	}
	const maxon::Int node = from.node;
	NodeOutput height = _view.GetWire(node, "Height");
	if (!height.IsValid())
	{
		_notes.Say(FormatString("nothing is wired into the Height of @, and Octane displaces by a picture only; the surface is not displaced.", Words(node))) iferr_return;
		return maxon::OK;
	}
	// The picture itself, or its red channel (what the forward translation writes: Octane takes the red channel).
	if (_view.Is(height.node, "ShaderNodeSeparateColor") && height.socket == "Red"_s && _view.GetOption(height.node, "mode") == "RGB"_s)
	{
		const NodeOutput separated = _view.GetWire(height.node, "Color");
		if (_view.Is(separated.node, "ShaderNodeTexImage"))
			height = separated;
	}
	if (!_view.Is(height.node, "ShaderNodeTexImage") || height.socket != "Color"_s)
	{
		_notes.Say(FormatString("the height of @ is not a picture of an Image Texture, from which alone Octane displaces; the surface is not displaced.", Words(node))) iferr_return;
		return maxon::OK;
	}
	maxon::Int32 pin = NOTOK;
	if (material->GetType() == OCTANE_MIX_MATERIAL)
		pin = MIXMAT_DISPLACEMENT;
	else if (material->GetType() == OCTANE_NULL_MATERIAL)
		pin = NULLMAT_DISPLACEMENT;
	const Target target(*this, material);
	const Value picture = Texture(height) iferr_return;
	if (picture.failed)
	{
		_notes.Say(FormatString("@; the surface is not displaced.", _problem)) iferr_return;
		_problem = maxon::String();
		return maxon::OK;
	}
	const ImageInfo* const image = _view.GetImage(height.node);
	if (image && image->colorspace == "sRGB"_s)
	{
		_notes.Say(FormatString("Octane displaces by the numbers stored in the picture of @, Blender by the colours it reads from them: the heights differ "
			"(set the picture's colour space to Non-Color for the same in both).", Words(height.node))) iferr_return;
	}
	for (const maxon::Char* input : { "Midlevel", "Scale" })
	{
		if (_view.GetWire(node, input).IsValid())
		{
			_notes.Say(FormatString("what is wired into the @ of @ is left out; its value is used.", maxon::String(input), Words(node))) iferr_return;
		}
	}
	if (_view.GetWire(node, "Normal").IsValid())
	{
		_notes.Say(FormatString("the normal wired into @ is left out (Octane displaces along the surface's own).", Words(node))) iferr_return;
	}
	cinema::BaseShader* const shader = Make(OCTANE_DISPLACEMENT, node) iferr_return;
	SetLink(shader, DISPLACEMENT_TEXTURE, picture.shader);
	const maxon::Float64 metresPerUnit = Coords::FromDocument(_exporter.GetDocument()).Length(1.0);
	Set(shader, DISPLACEMENT_AMOUNT, cinema::GeData(cinema::Float(_view.GetFloat(node, "Scale") / (metresPerUnit > 0.0 ? metresPerUnit : 0.01))));
	Set(shader, DISPLACEMENT_MID, cinema::GeData(cinema::Float(_view.GetFloat(node, "Midlevel"))));
	if (pin == NOTOK)
	{
		PinLink(material, PBR_DISPLACEMENT, shader) iferr_return;
	}
	else
	{
		SetLink(material, pin, shader);
	}
	if (_view.GetOption(node, "space") == "WORLD"_s)
	{
		_notes.Say(FormatString("@ displaces in world space; Octane displaces in the object's.", Words(node))) iferr_return;
	}
	_notes.Say("its displacement is Octane's Displacement node (the picture's red channel): Octane displaces finely over each polygon, Blender moves the points the "
		"mesh has as the material's Displacement Method says."_s) iferr_return;
	SayDisplacementMethod(_view, "Octane"_s, _notes) iferr_return;
	return maxon::OK;
}

// ---- The materials ------------------------------------------------------------------------------------------------------------

maxon::Result<void> OctaneWriter::Write(maxon::BaseArray<cinema::BaseMaterial*>& made)
{
	iferr_scope;
	const Surface surface = SurfaceOf(_view.surface, 0) iferr_return;
	if (!surface.IsValid())
	{
		_report.empty = true;
		const maxon::String why = _problem.IsPopulated() ? _problem + "; "_s : maxon::String();
		_notes.Say(FormatString("@nothing that can be converted to an Octane material reaches the Material Output's Surface; no material was made.", why)) iferr_return;
		_report.nodes = 0;
		_report.wires = 0;
		return maxon::OK;
	}
	if (_view.displacement.IsValid())
	{
		Displacement(surface.material, _view.displacement) iferr_return;
	}
	// The main material first, its parts after it, named A, B, ... and the Cycles node's name (the caller puts the main material's
	// name in front).
	maxon::BaseArray<cinema::BaseMaterial*> order;
	order.Append(surface.material) iferr_return;
	maxon::Int letter = 0;
	for (maxon::Int i = 0; i < _materials.GetCount(); ++i)
	{
		cinema::BaseMaterial* const material = _materials[i];
		if (material == surface.material)
			continue;
		const maxon::Char text[2] = { maxon::Char('A' + letter % 26), 0 };
		maxon::String name(text);
		if (letter >= 26)
			name += FormatString("@", letter / 26);
		++letter;
		material->SetName(_labels[i].IsPopulated() ? name + " "_s + _labels[i] : name);
		order.Append(material) iferr_return;
	}
	// Nothing else is needed for Octane to render them (no Update(), no MSG_UPDATE: measured, rendered in c4dpy after insertion).
	// Handed over: the caller owns them now.
	made = std::move(order);
	_materials.Reset();
	return maxon::OK;
}

} // namespace

maxon::Result<void> WriteOctaneMaterial(MaterialExporter& exporter, const CyclesGraphView& view, const ConvertFromCyclesOptions& options,
	maxon::BaseArray<cinema::BaseMaterial*>& made, ConvertReport& report)
{
	iferr_scope;
	OctaneWriter writer(exporter, view, options, report);
	maxon::BaseArray<cinema::BaseMaterial*> mine;
	writer.Write(mine) iferr_return;   // on an error the writer still owns (and frees) what it made
	for (maxon::Int i = 0; i < mine.GetCount(); ++i)
	{
		iferr (made.Append(mine[i]))
		{
			for (maxon::Int j = i; j < mine.GetCount(); ++j)
				cinema::BaseMaterial::Free(mine[j]);
			return err;
		}
	}
	return maxon::OK;
}

} // namespace cyclesrender
