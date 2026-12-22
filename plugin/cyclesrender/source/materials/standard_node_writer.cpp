// SPDX-License-Identifier: Apache-2.0
// A material of Cycles nodes written as a node material of the Standard node space (standard_node_writer.h). Reading order: the
// node and port ids, the terms (a constant or an output of a node made) and the stacks of layers a shader becomes, making nodes and
// feeding their ports, the walk over the Cycles graph from the Material Output's Surface (Shader: the BSDFs and the shader mixes;
// Value: everything that gives a colour or a number), then Write. Every rule names its measurement (docs/reference/c4d-sdk.md,
// "Converting to a Standard node material").

#include "c4d.h"
#include "c4d_basematerial.h"
#include "maxon/datadescription_nodes.h"
#include "maxon/derived_nodeattributes.h"
#include "maxon/graph.h"
#include "maxon/graph_helper.h"
#include "maxon/hashmap.h"
#include "maxon/nodesgraph.h"
#include "maxon/url.h"

#include "../nodespace/node_place.h"
#include "../scene/coords.h"
#include "../sdk_compat.h"
#include "standard_node_writer.h"

namespace cyclesrender
{

// The Standard node space and its nodes (the Python SDK's node pages, net_maxon_nodespace_standard/*.md; the ports read from the
// nodes themselves in c4dpy 2027).
static const maxon::Char* const STD_SPACE = "net.maxon.nodespace.standard";
static const maxon::Char* const STD_MATERIAL = "net.maxon.render.node.material";
static const maxon::Char* const STD_BSDF = "net.maxon.render.node.bsdf";
static const maxon::Char* const STD_PLACEMENT = "net.maxon.render.node.placement2d";
static const maxon::Char* const STD_BUMP = "net.maxon.render.node.bump";
static const maxon::Char* const STD_NORMAL = "net.maxon.render.node.normal";
static const maxon::Char* const STD_DISPLACEMENT = "net.maxon.render.node.displacement";
static const maxon::Char* const STD_IMAGE = "net.maxon.pattern.node.generator.image";
static const maxon::Char* const STD_GRADIENT = "net.maxon.pattern.node.generator.gradient";
static const maxon::Char* const STD_NOISE = "net.maxon.pattern.node.generator.noise";
static const maxon::Char* const STD_CHECKERBOARD = "net.maxon.pattern.node.generator.checkerboard";
static const maxon::Char* const STD_BLEND = "net.maxon.pattern.node.effect.blend";
static const maxon::Char* const STD_INVERT = "net.maxon.pattern.node.effect.invertcolor";
static const maxon::Char* const STD_HSL = "net.maxon.pattern.node.effect.colorhsl";
static const maxon::Char* const STD_CONTRAST = "net.maxon.pattern.node.effect.contrast";
static const maxon::Char* const STD_EXPOSURE = "net.maxon.pattern.node.effect.exposure";
static const maxon::Char* const STD_SPLIT = "net.maxon.pattern.node.conversion.splitcolorcomponents";
static const maxon::Char* const STD_COMPOSE = "net.maxon.pattern.node.conversion.composecolor";
static const maxon::Char* const STD_TO_FLOAT = "net.maxon.pattern.node.conversion.colortofloat";
static const maxon::Char* const STD_ARITHMETIC = "net.maxon.node.arithmetic";
static const maxon::Char* const STD_POW = "net.maxon.node.pow";
static const maxon::Char* const STD_CLAMP = "net.maxon.node.clamp";
static const maxon::Char* const STD_MAPRANGE = "net.maxon.node.maprange";
static const maxon::Char* const STD_DOT = "net.maxon.node.dot";
static const maxon::Char* const BLEND_MODE = "net.maxon.render.blendmode.";
// The generic nodes' data type (Arithmetic, Dot, Pow, Clamp, Map Range): "float" by default.
static const maxon::Char* const DATATYPE_COLOR = "net.maxon.parametrictype.col<3,float>";
static const maxon::Char* const DATATYPE_VECTOR = "net.maxon.parametrictype.vec<3,float>";
// How deep the walk follows wires before it calls the graph nested too deeply (or looped).
static const maxon::Int MAX_DEPTH = 64;

// The writer's enumerations carry names of their own (a MAXON_ENUM_LIST cannot stand in an unnamed namespace: warning C5046).
/// The type a port holds.
enum class STANDARD_PORT
{
	FLOAT,
	INT,
	BOOL,
	COLOR,
	COLORA,
	VECTOR,
	VECTOR2D
} MAXON_ENUM_LIST(STANDARD_PORT);

/// What a term carries: a number, a colour, a vector (a normal).
enum class STANDARD_KIND
{
	FLOAT,
	COLOR,
	VECTOR
} MAXON_ENUM_LIST(STANDARD_KIND);

// The writer's own types, in an unnamed namespace: redshift_writer.cpp and octane_writer.cpp have types of these names (two
// classes of one name in one namespace break the one-definition rule without a warning, docs/reference/c4d-sdk.md).
namespace
{

// A value for a port: a constant, or an output of a node made.
struct Term
{
	maxon::GraphNode out;
	maxon::Int made = NOTOK;
	cinema::Vector value;
	STANDARD_KIND kind = STANDARD_KIND::FLOAT;
	maxon::Bool given = false;    ///< a value (a constant of an RGB or Value node too); false: nothing (what gave it has no counterpart)

	maxon::Bool IsConstant() const { return !out.IsValid(); }
	static Term Number(maxon::Float64 x) { Term term; term.value = cinema::Vector(x); term.given = true; return term; }
	static Term Of(const cinema::Vector& v) { Term term; term.value = v; term.kind = STANDARD_KIND::COLOR; term.given = true; return term; }
};

// One BSDF layer of the Material's Surface: the BSDF node made and how much of what lies below it covers.
struct Layer
{
	maxon::Int bsdf = NOTOK;
	Term strength;
	maxon::Bool covers = false;    ///< hides what lies below it at full strength (a diffuse or a metal layer); a dielectric only reflects
};

// A closure as the Material node's inputs: its layers (the top first), emission, alpha, normal and transparency.
struct Stack
{
	maxon::Bool valid = false;
	maxon::BaseArray<Layer> layers;
	Term emission;                 ///< a colour; black: none
	Term alpha;                    ///< 1: opaque
	Term normal;                   ///< a wired normal, else constant (none)
	maxon::Bool transparent = false;
	Term transparency;             ///< the colour let through (per crossing of the surface, measured)
	maxon::Float64 ior = 1.0;
	Term roughness;                ///< the transparency's roughness

	Stack()
	{
		emission = Term::Of(cinema::Vector(0.0));
		alpha = Term::Number(1.0);
		transparency = Term::Of(cinema::Vector(0.0));
		roughness = Term::Number(0.0);
	}
	/// Takes over all of @p source (a stack is not copied by assignment, as its layers are not).
	maxon::Result<void> CopyFrom(const Stack& source)
	{
		iferr_scope;
		valid = source.valid;
		layers.Reset();
		for (const Layer& layer : source.layers)
		{
			layers.Append(layer) iferr_return;
		}
		emission = source.emission;
		alpha = source.alpha;
		normal = source.normal;
		transparent = source.transparent;
		transparency = source.transparency;
		ior = source.ior;
		roughness = source.roughness;
		return maxon::OK;
	}
	maxon::Bool IsEmissionOnly() const { return valid && layers.IsEmpty() && !transparent && alpha.IsConstant() && alpha.value.x >= 1.0 && !normal.out.IsValid(); }
};

static maxon::Result<maxon::Id> MakeId(const maxon::String& text)
{
	iferr_scope;
	maxon::Id id;
	id.Init(text) iferr_return;
	return id;
}

static maxon::Result<maxon::InternedId> MakeInterned(const maxon::String& text)
{
	iferr_scope;
	maxon::InternedId id;
	id.Init(text) iferr_return;
	return id;
}

// The writer of one material: walks the Cycles graph from the Material Output and makes the Standard node graph.
class StandardWriter
{
public:
	StandardWriter(MaterialExporter& exporter, const CyclesGraphView& view, const ConvertFromCyclesOptions& options, ConvertReport& report)
		: _exporter(exporter), _view(view), _options(options), _report(report), _notes(view.GetName(), report) { }

	/// The new material, owned by the caller and in no document; nullptr (ConvertReport::empty, with the reason) when nothing
	/// that can be converted reaches the Surface.
	maxon::Result<cinema::BaseMaterial*> Write();

private:
	/// A node of the new graph, by its index in _made.
	struct Made
	{
		maxon::GraphNode node;
		maxon::String asset;
		maxon::Int ports = 0;     ///< values set
		maxon::Int wired = 0;     ///< wires in
	};

	maxon::String Words(maxon::Int node) const { return _view.Words(node); }
	/// A length of the Cycles graph (metres) in the document's units.
	maxon::Float64 ToDocumentUnits(maxon::Float64 metres) const { return metres / Coords::FromDocument(_exporter.GetDocument()).GetScale(); }
	maxon::Result<maxon::Int> Add(const maxon::Char* asset, maxon::Int cyclesNode, const maxon::String& comment = maxon::String());
	maxon::Result<maxon::GraphNode> InPort(maxon::Int made, const maxon::String& port);
	maxon::Result<Term> Out(maxon::Int made, const maxon::Char* port, STANDARD_KIND kind);
	maxon::Result<void> SetConstant(maxon::Int made, const maxon::String& port, STANDARD_PORT type, const cinema::Vector& value);
	maxon::Result<void> SetId(maxon::Int made, const maxon::String& port, const maxon::String& id, maxon::Bool interned);
	maxon::Result<void> Connect(const Term& from, maxon::Int made, const maxon::String& port);
	maxon::Result<void> Feed(maxon::Int made, const maxon::String& port, STANDARD_PORT type, const Term& term);
	maxon::Result<Term> Coerce(const Term& term, STANDARD_KIND kind);

	maxon::Result<Term> Input(maxon::Int node, const maxon::Char* input, maxon::Int depth, STANDARD_KIND kind);
	maxon::Result<Term> Value(const NodeOutput& from, maxon::Int depth);
	maxon::Result<Term> MakeValue(const NodeOutput& from, maxon::Int depth);
	maxon::Result<Stack> Shader(const NodeOutput& from, maxon::Int depth);
	maxon::Result<Stack> MakeShader(const NodeOutput& from, maxon::Int depth);

	maxon::Result<Term> Arithmetic(const maxon::Char* operation, const Term& a, const Term& b, STANDARD_KIND kind, maxon::Int cyclesNode = NOTOK);
	maxon::Result<Term> Scaled(const Term& x, maxon::Float64 a, maxon::Float64 b);
	maxon::Result<Term> Times(const Term& x, const Term& y);
	maxon::Result<Term> Lerp(const Term& a, const Term& b, const Term& factor, STANDARD_KIND kind);
	maxon::Result<Term> ClampTerm(const Term& x, maxon::Float64 low, maxon::Float64 high, maxon::Int cyclesNode = NOTOK);
	maxon::Result<Term> Blend(const maxon::Char* mode, const Term& background, const Term& foreground, const Term& factor, maxon::Int cyclesNode);
	maxon::Result<Layer> MakeLayer(maxon::Int cyclesNode, const maxon::Char* type, const Term& color, const Term& roughness, const maxon::Char* fresnel,
		const Term& ior, const Term& strength);

	maxon::Result<Stack> Principled(maxon::Int node, maxon::Int depth);
	maxon::Result<Stack> Lobe(maxon::Int node, maxon::Int depth);
	maxon::Result<Stack> MixShader(maxon::Int node, maxon::Int depth);
	maxon::Result<Stack> AddShader(maxon::Int node, maxon::Int depth);
	maxon::Result<void> NormalOf(maxon::Int node, maxon::Int depth, Stack& stack);

	maxon::Result<Term> Image(const NodeOutput& from);
	maxon::Result<Term> Placement(maxon::Int node, const maxon::String& what, maxon::Bool forPicture, maxon::Int target, const maxon::Char* contextPort,
		maxon::Float64 scale);
	maxon::Result<Term> Ramp(const NodeOutput& from, maxon::Int depth);
	maxon::Result<Term> Mix(const NodeOutput& from, maxon::Int depth);
	maxon::Result<Term> MathNode(const NodeOutput& from, maxon::Int depth);
	maxon::Result<Term> ColorNode(const NodeOutput& from, maxon::Int depth, maxon::Bool& handled);
	maxon::Result<Term> BumpNode(const NodeOutput& from, maxon::Int depth, maxon::Bool& handled);
	maxon::Result<Term> Noise(const NodeOutput& from);
	maxon::Result<Term> Checker(const NodeOutput& from, maxon::Int depth);
	maxon::Result<void> Displacement(const NodeOutput& from);
	maxon::Result<void> WriteStack(const Stack& stack);

	MaterialExporter& _exporter;
	const CyclesGraphView& _view;
	const ConvertFromCyclesOptions& _options;
	ConvertReport& _report;
	ConvertNotes _notes;
	maxon::nodes::NodesGraphModelRef _model;
	maxon::BaseArray<Made> _made;
	maxon::BaseArray<ColumnWire> _wires;                 ///< the wires made, for placing the nodes in columns
	maxon::Int _material = NOTOK;                        ///< the Material node, in _made
	maxon::HashMap<maxon::String, Term> _values;         ///< what was made for an output of a Cycles node, so that it is made once
	maxon::BaseArray<Stack> _stacks;                     ///< what was made for a shader's output, so that it is made once
	maxon::HashMap<maxon::String, maxon::Int> _stackOf;  ///< a shader's output -> its stack in _stacks
	maxon::HashMap<maxon::String, maxon::String> _reasons;   ///< why an output kept in _values or _stacks gave nothing
	maxon::HashMap<maxon::Int, maxon::Int> _splitters;   ///< a Separate Color node -> the Split Color made for it
	maxon::String _problem;                              ///< why the last Value or Shader gave nothing; empty: already said
};

// ---- Nodes, ports and terms ------------------------------------------------------------------------------------------

// A new node of the asset, named after the Cycles node it stands for (where that has a label and names are kept) and with a
// comment shown on it; returns its index in _made.
maxon::Result<maxon::Int> StandardWriter::Add(const maxon::Char* asset, maxon::Int cyclesNode, const maxon::String& comment)
{
	iferr_scope;
	Made made;
	made.asset = maxon::String(asset);
	const maxon::Id assetId = MakeId(made.asset) iferr_return;
	const maxon::Id id = MakeId(FormatString("c@", _made.GetCount())) iferr_return;
	made.node = _model.AddChild(id, assetId) iferr_return;
	if (!made.node.IsValid())
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, FormatString("the Standard node space has no node @", made.asset));
	if (_options.names && cyclesNode != NOTOK && _view.GetLabel(cyclesNode).IsPopulated())
	{
		made.node.SetValue(maxon::NODE::BASE::NAME, _view.GetLabel(cyclesNode)) iferr_return;
	}
	if (_options.names && comment.IsPopulated())
	{
		made.node.SetValue(maxon::NODE::BASE::COMMENT, comment) iferr_return;
		made.node.SetValue(maxon::NODE::BASE::DISPLAYCOMMENT, true) iferr_return;
	}
	_made.Append(std::move(made)) iferr_return;
	++_report.nodes;
	return _made.GetCount() - 1;
}

// A port by its id ("color"), or a bundle's child ("bsdflayers/_0/strength"). Invalid (and said) when the node has none.
maxon::Result<maxon::GraphNode> StandardWriter::InPort(maxon::Int made, const maxon::String& port)
{
	iferr_scope;
	maxon::GraphNode found = _made[made].node.GetInputs() iferr_return;
	maxon::String rest = port;
	while (found.IsValid() && rest.IsPopulated())
	{
		maxon::Int slash = NOTOK;
		maxon::String part = rest;
		if (rest.Find("/"_s, &slash))
		{
			part = rest.GetPart(0, slash);
			rest = rest.GetPart(slash + 1, rest.GetLength() - slash - 1);
		}
		else
		{
			rest = maxon::String();
		}
		const maxon::Id id = MakeId(part) iferr_return;
		found = found.FindChild(id) iferr_return;
	}
	if (!found.IsValid())
	{
		_notes.Say(FormatString("the Standard node space's node @ has no port \"@\" in this version; that value is left out.", _made[made].asset, port)) iferr_return;
	}
	return found;
}

maxon::Result<Term> StandardWriter::Out(maxon::Int made, const maxon::Char* port, STANDARD_KIND kind)
{
	iferr_scope;
	const maxon::GraphNode outputs = _made[made].node.GetOutputs() iferr_return;
	const maxon::Id id = MakeId(maxon::String(port)) iferr_return;
	Term term;
	term.out = outputs.FindChild(id) iferr_return;
	term.made = made;
	term.kind = kind;
	term.given = true;
	if (!term.out.IsValid())
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, FormatString("no output @ on @", maxon::String(port), _made[made].asset));
	return term;
}

maxon::Result<void> StandardWriter::SetConstant(maxon::Int made, const maxon::String& port, STANDARD_PORT type, const cinema::Vector& value)
{
	iferr_scope;
	const maxon::GraphNode found = InPort(made, port) iferr_return;
	if (!found.IsValid())
		return maxon::OK;
	switch (type)
	{
		case STANDARD_PORT::FLOAT: found.SetPortValue(maxon::Float(value.x)) iferr_return; break;
		case STANDARD_PORT::INT: found.SetPortValue(maxon::Int(maxon::Floor(value.x + 0.5))) iferr_return; break;
		case STANDARD_PORT::BOOL: found.SetPortValue(maxon::Bool(value.x != 0.0)) iferr_return; break;
		case STANDARD_PORT::COLOR: found.SetPortValue(maxon::Color(value.x, value.y, value.z)) iferr_return; break;
		case STANDARD_PORT::COLORA: found.SetPortValue(maxon::ColorA(value.x, value.y, value.z, 1.0)) iferr_return; break;
		case STANDARD_PORT::VECTOR: found.SetPortValue(maxon::Vector(value.x, value.y, value.z)) iferr_return; break;
		case STANDARD_PORT::VECTOR2D: found.SetPortValue(maxon::Vector2d(value.x, value.y)) iferr_return; break;
	}
	++_made[made].ports;
	return maxon::OK;
}

// A menu (an InternedId: a BSDF's type, a Fresnel) or an Id (a Blend's mode, a generic node's data type).
maxon::Result<void> StandardWriter::SetId(maxon::Int made, const maxon::String& port, const maxon::String& id, maxon::Bool interned)
{
	iferr_scope;
	const maxon::GraphNode found = InPort(made, port) iferr_return;
	if (!found.IsValid())
		return maxon::OK;
	if (interned)
	{
		const maxon::InternedId value = MakeInterned(id) iferr_return;
		found.SetPortValue(value) iferr_return;
	}
	else
	{
		const maxon::Id value = MakeId(id) iferr_return;
		found.SetPortValue(value) iferr_return;
	}
	++_made[made].ports;
	return maxon::OK;
}

maxon::Result<void> StandardWriter::Connect(const Term& from, maxon::Int made, const maxon::String& port)
{
	iferr_scope;
	const maxon::GraphNode to = InPort(made, port) iferr_return;
	if (!to.IsValid() || !from.out.IsValid())
		return maxon::OK;
	from.out.Connect(to) iferr_return;
	ColumnWire wire;
	wire.from = from.made;
	wire.to = made;
	wire.toRow = _made[made].wired++;
	_wires.Append(wire) iferr_return;
	++_report.wires;
	return maxon::OK;
}

// A term into a port: a constant set on it, an output wired into it (converted to what the port holds, Coerce).
maxon::Result<void> StandardWriter::Feed(maxon::Int made, const maxon::String& port, STANDARD_PORT type, const Term& term)
{
	iferr_scope;
	if (term.IsConstant())
	{
		cinema::Vector value = term.value;
		if (term.kind == STANDARD_KIND::FLOAT && (type == STANDARD_PORT::COLOR || type == STANDARD_PORT::COLORA || type == STANDARD_PORT::VECTOR))
			value = cinema::Vector(term.value.x);
		return SetConstant(made, port, type, value);
	}
	const STANDARD_KIND want = type == STANDARD_PORT::COLOR || type == STANDARD_PORT::COLORA ? STANDARD_KIND::COLOR : type == STANDARD_PORT::VECTOR ? STANDARD_KIND::VECTOR : STANDARD_KIND::FLOAT;
	const Term coerced = Coerce(term, want) iferr_return;
	return Connect(coerced, made, port);
}

// A number where a colour is wanted becomes a grey (Compose Color), a colour where a number is wanted its luminance (Color to Float,
// Rec.709's weights: Blender takes the render space's; equal for a grey); a normal and a colour pass as they are.
maxon::Result<Term> StandardWriter::Coerce(const Term& term, STANDARD_KIND kind)
{
	iferr_scope;
	if (term.kind == kind || (term.kind != STANDARD_KIND::FLOAT && kind != STANDARD_KIND::FLOAT))
		return term;
	if (term.IsConstant())
	{
		Term constant = term;
		constant.kind = kind;
		if (kind == STANDARD_KIND::FLOAT)
		{
			const cinema::Vector weights = _exporter.GetColors().LuminanceWeights();
			constant.value = cinema::Vector(term.value.x * weights.x + term.value.y * weights.y + term.value.z * weights.z);
		}
		else
		{
			constant.value = cinema::Vector(term.value.x);
		}
		return constant;
	}
	const maxon::String key = FormatString("coerce @ @ @", term.made, term.out.GetId().ToString(), maxon::Int(kind));
	if (const Term* const known = _values.FindValue(key))
		return *known;
	Term result;
	if (kind == STANDARD_KIND::FLOAT)
	{
		const maxon::Int made = Add(STD_TO_FLOAT, NOTOK) iferr_return;
		SetId(made, "mode"_s, "luminance"_s, true) iferr_return;
		Connect(term, made, "color"_s) iferr_return;
		result = Out(made, "result", STANDARD_KIND::FLOAT) iferr_return;
	}
	else
	{
		const maxon::Int made = Add(STD_COMPOSE, NOTOK) iferr_return;
		for (const maxon::Char* channel : { "red", "green", "blue" })
		{
			Connect(term, made, maxon::String(channel)) iferr_return;
		}
		result = Out(made, "result", STANDARD_KIND::COLOR) iferr_return;
	}
	_values.Insert(key, result) iferr_return;
	return result;
}

// An input of a Cycles node as @p kind: what is wired into it, converted; else (or when that has no counterpart) its own value.
maxon::Result<Term> StandardWriter::Input(maxon::Int node, const maxon::Char* input, maxon::Int depth, STANDARD_KIND kind)
{
	iferr_scope;
	const NodeOutput wire = _view.GetWire(node, input);
	const CyclesNode* const definition = _view.GetDefinition(node);
	maxon::Char socket = 'f';
	const maxon::Char* label = input;
	for (maxon::Int i = 0; definition && i < definition->inputCount; ++i)
	{
		if (maxon::String(definition->inputs[i].identifier) == maxon::String(input))
		{
			socket = definition->inputs[i].kind;
			label = definition->inputs[i].label;
		}
	}
	Term constant = socket == 'c' || socket == 'v' ? Term::Of(_view.GetVector(node, input)) : Term::Number(_view.GetFloat(node, input));
	if (socket == 'v')
		constant.kind = STANDARD_KIND::VECTOR;
	if (wire.IsValid())
	{
		const Term wired = Value(wire, depth + 1) iferr_return;
		if (wired.given)
			return Coerce(wired, kind);
		if (_problem.IsPopulated())
		{
			_notes.Say(FormatString("@; the @ input of @ keeps its own value.", _problem, maxon::String(label), Words(node))) iferr_return;
			_problem = maxon::String();
		}
	}
	return Coerce(constant, kind);
}

// What an output of a Cycles node gives, as a term: made once per output. Not given (and _problem says why) when the node has
// no counterpart.
maxon::Result<Term> StandardWriter::Value(const NodeOutput& from, maxon::Int depth)
{
	iferr_scope;
	const maxon::String key = FormatString("@|", from.node) + from.socket;
	_problem = maxon::String();
	if (const Term* const known = _values.FindValue(key))
	{
		if (!known->given)
		{
			if (const maxon::String* const why = _reasons.FindValue(key))
				_problem = *why;
		}
		return *known;
	}
	if (depth > MAX_DEPTH)
	{
		_problem = "the nodes are nested too deeply (or in a loop)"_s;
		return Term();
	}
	const Term term = MakeValue(from, depth) iferr_return;
	// What gave nothing is kept too, with its reason: the nodes in front of it are not walked again for every input it feeds.
	if (!term.given)
	{
		_reasons.Insert(key, _problem) iferr_return;
	}
	_values.Insert(key, term) iferr_return;
	return term;
}

// a op b with the Arithmetic node (add, sub, mul, div) on numbers or colours (its data type; measured: a Math node's Multiply and a
// colour times the luminance weights).
maxon::Result<Term> StandardWriter::Arithmetic(const maxon::Char* operation, const Term& a, const Term& b, STANDARD_KIND kind, maxon::Int cyclesNode)
{
	iferr_scope;
	const maxon::Int made = Add(STD_ARITHMETIC, cyclesNode) iferr_return;
	if (kind != STANDARD_KIND::FLOAT)
	{
		SetId(made, "datatype"_s, maxon::String(DATATYPE_COLOR), false) iferr_return;
	}
	SetId(made, "operation"_s, maxon::String(operation), false) iferr_return;
	const STANDARD_PORT type = kind == STANDARD_KIND::FLOAT ? STANDARD_PORT::FLOAT : STANDARD_PORT::COLOR;
	Feed(made, "in1"_s, type, a) iferr_return;
	Feed(made, "in2"_s, type, b) iferr_return;
	return Out(made, "out", kind);
}

// a x + b of a number: folded for a constant, else Arithmetic nodes where they change something.
maxon::Result<Term> StandardWriter::Scaled(const Term& x, maxon::Float64 a, maxon::Float64 b)
{
	iferr_scope;
	if (x.IsConstant())
		return Term::Number(a * x.value.x + b);
	Term result = x;
	if (a != 1.0)
	{
		result = Arithmetic("mul", result, Term::Number(a), STANDARD_KIND::FLOAT) iferr_return;
	}
	if (b != 0.0)
	{
		result = Arithmetic("add", result, Term::Number(b), STANDARD_KIND::FLOAT) iferr_return;
	}
	return result;
}

// x y of two numbers, folded where one is a constant 1 or both are constants.
maxon::Result<Term> StandardWriter::Times(const Term& x, const Term& y)
{
	if (x.IsConstant() && y.IsConstant())
		return Term::Number(x.value.x * y.value.x);
	if (x.IsConstant() && x.value.x == 1.0)
		return y;
	if (y.IsConstant() && y.value.x == 1.0)
		return x;
	return Arithmetic("mul", x, y, STANDARD_KIND::FLOAT);
}

// (1 - f) a + f b: folded for constants; colours through the Blend node (Over: measured exact), numbers a + f (b - a).
maxon::Result<Term> StandardWriter::Lerp(const Term& a, const Term& b, const Term& factor, STANDARD_KIND kind)
{
	iferr_scope;
	if (factor.IsConstant() && factor.value.x <= 0.0)
		return a;
	if (factor.IsConstant() && factor.value.x >= 1.0)
		return b;
	if (a.IsConstant() && b.IsConstant() && factor.IsConstant())
	{
		Term mixed = a;
		mixed.value = a.value + (b.value - a.value) * factor.value.x;
		return mixed;
	}
	if (kind != STANDARD_KIND::FLOAT)
		return Blend("over", a, b, factor, NOTOK);
	const Term difference = Arithmetic("sub", b, a, STANDARD_KIND::FLOAT) iferr_return;
	const Term scaled = Times(difference, factor) iferr_return;
	if (a.IsConstant() && a.value.x == 0.0)
		return scaled;
	return Arithmetic("add", scaled, a, STANDARD_KIND::FLOAT);
}

// x held between two constants: folded for a constant, else a Clamp node.
maxon::Result<Term> StandardWriter::ClampTerm(const Term& x, maxon::Float64 low, maxon::Float64 high, maxon::Int cyclesNode)
{
	iferr_scope;
	if (x.IsConstant())
		return Term::Number(maxon::ClampValue(x.value.x, low, high));
	const maxon::Int made = Add(STD_CLAMP, cyclesNode) iferr_return;
	Feed(made, "in1"_s, STANDARD_PORT::FLOAT, x) iferr_return;
	SetConstant(made, "in2"_s, STANDARD_PORT::FLOAT, cinema::Vector(low)) iferr_return;
	SetConstant(made, "in3"_s, STANDARD_PORT::FLOAT, cinema::Vector(high)) iferr_return;
	return Out(made, "out", STANDARD_KIND::FLOAT);
}

// The Blend node: the background is Blender's A, the foreground its B, the mask's blend its factor (measured for every mode
// translated: exact with the picture as the background).
maxon::Result<Term> StandardWriter::Blend(const maxon::Char* mode, const Term& background, const Term& foreground, const Term& factor, maxon::Int cyclesNode)
{
	iferr_scope;
	const maxon::Int made = Add(STD_BLEND, cyclesNode) iferr_return;
	SetId(made, "blendmode"_s, maxon::String(BLEND_MODE) + maxon::String(mode), false) iferr_return;
	Feed(made, "background"_s, STANDARD_PORT::COLORA, background) iferr_return;
	Feed(made, "foreground"_s, STANDARD_PORT::COLORA, foreground) iferr_return;
	Feed(made, "maskblend"_s, STANDARD_PORT::FLOAT, factor) iferr_return;
	return Out(made, "result", STANDARD_KIND::COLOR);
}

// A BSDF node: its type (orennayerbrdf, ggxbrdf, beckmannbrdf), colour, roughness and Fresnel; with the layer's strength.
maxon::Result<Layer> StandardWriter::MakeLayer(maxon::Int cyclesNode, const maxon::Char* type, const Term& color, const Term& roughness, const maxon::Char* fresnel,
	const Term& ior, const Term& strength)
{
	iferr_scope;
	Layer layer;
	layer.bsdf = Add(STD_BSDF, cyclesNode) iferr_return;
	SetId(layer.bsdf, "bsdftype"_s, maxon::String(type), true) iferr_return;
	Feed(layer.bsdf, "color"_s, STANDARD_PORT::COLORA, color) iferr_return;
	Feed(layer.bsdf, "roughness"_s, STANDARD_PORT::FLOAT, roughness) iferr_return;
	if (fresnel)
	{
		SetId(layer.bsdf, "fresneltype"_s, maxon::String(fresnel), true) iferr_return;
		if (maxon::String(fresnel) == "dielectric"_s)
		{
			if (ior.IsConstant())
			{
				SetConstant(layer.bsdf, "dielectricior"_s, STANDARD_PORT::FLOAT, cinema::Vector(maxon::ClampValue(ior.value.x, 1.0, 5.0))) iferr_return;
			}
			else
			{
				Connect(ior, layer.bsdf, "dielectricior"_s) iferr_return;
			}
		}
	}
	layer.strength = strength;
	layer.covers = !fresnel || maxon::String(fresnel) != "dielectric"_s;
	return layer;
}

// ---- Shaders ---------------------------------------------------------------------------------------------------------

// The shader an output of a Cycles node gives, as a stack; not valid (and _problem says why) when it has no counterpart.
maxon::Result<Stack> StandardWriter::Shader(const NodeOutput& from, maxon::Int depth)
{
	iferr_scope;
	_problem = maxon::String();
	if (!from.IsValid())
		return Stack();
	if (depth > MAX_DEPTH)
	{
		_problem = "the shaders are nested too deeply (or in a loop)"_s;
		return Stack();
	}
	const maxon::String key = FormatString("@|", from.node) + from.socket;
	if (const maxon::Int* const known = _stackOf.FindValue(key))
	{
		Stack shared;
		shared.CopyFrom(_stacks[*known]) iferr_return;
		if (!shared.valid)
		{
			if (const maxon::String* const why = _reasons.FindValue(key))
				_problem = *why;
		}
		return shared;
	}
	Stack stack = MakeShader(from, depth) iferr_return;
	if (!stack.valid)
	{
		_reasons.Insert(key, _problem) iferr_return;
	}
	Stack kept;
	kept.CopyFrom(stack) iferr_return;
	_stacks.Append(std::move(kept)) iferr_return;
	const maxon::Int index = _stacks.GetCount() - 1;
	_stackOf.Insert(key, index) iferr_return;
	return stack;
}

maxon::Result<Stack> StandardWriter::MakeShader(const NodeOutput& from, maxon::Int depth)
{
	iferr_scope;
	const maxon::Int node = from.node;
	if (_view.Is(node, "ShaderNodeBsdfPrincipled"))
		return Principled(node, depth);
	if (_view.Is(node, "ShaderNodeMixShader"))
		return MixShader(node, depth);
	if (_view.Is(node, "ShaderNodeAddShader"))
		return AddShader(node, depth);
	for (const maxon::Char* lobe : { "ShaderNodeBsdfDiffuse", "ShaderNodeBsdfAnisotropic", "ShaderNodeBsdfMetallic", "ShaderNodeBsdfGlass", "ShaderNodeBsdfRefraction",
		"ShaderNodeBsdfTransparent", "ShaderNodeEmission" })
	{
		if (_view.Is(node, lobe))
			return Lobe(node, depth);
	}
	_problem = FormatString("@ has no counterpart in a Standard node material", Words(node));
	return Stack();
}

// What is wired into a shader's Normal: the Normal or Bump node made for it, into the Material's normal.
maxon::Result<void> StandardWriter::NormalOf(maxon::Int node, maxon::Int depth, Stack& stack)
{
	iferr_scope;
	if (!_view.GetWire(node, "Normal").IsValid())
		return maxon::OK;
	const Term normal = Input(node, "Normal", depth, STANDARD_KIND::VECTOR) iferr_return;
	if (!normal.IsConstant())
		stack.normal = normal;
	return maxon::OK;
}

// The Principled BSDF as layers (docs/architecture.md, decision 58; measured against the Standard renderer): from
// the top a coat (GGX, dielectric Fresnel at the Coat IOR, strength the Coat Weight), a metal (Beckmann without Fresnel in the base
// colour, strength the Metallic: covering the layers below as Blender's Metallic mixes its metal over the dielectric), a dielectric
// reflection (GGX at the IOR in the Specular Tint, strength 2 x Specular IOR Level as a classic material's), a diffuse layer in the
// base colour (less by the Transmission Weight); the Material's emission, alpha, normal, and for a transmitting surface its
// transparency in the square root of the base colour (the Standard renderer tints at each crossing, measured).
maxon::Result<Stack> StandardWriter::Principled(maxon::Int node, maxon::Int depth)
{
	iferr_scope;
	Stack stack;
	stack.valid = true;
	auto in = [&](const maxon::Char* input, STANDARD_KIND kind) -> maxon::Result<Term> { return Input(node, input, depth, kind); };
	const Term base = in("Base Color", STANDARD_KIND::COLOR) iferr_return;
	const Term roughness = in("Roughness", STANDARD_KIND::FLOAT) iferr_return;
	const Term ior = in("IOR", STANDARD_KIND::FLOAT) iferr_return;
	const Term metallic = in("Metallic", STANDARD_KIND::FLOAT) iferr_return;
	const Term transmission = in("Transmission Weight", STANDARD_KIND::FLOAT) iferr_return;
	auto present = [](const Term& term) { return !term.IsConstant() || term.value.x > 0.0; };

	const Term coat = in("Coat Weight", STANDARD_KIND::FLOAT) iferr_return;
	if (present(coat))
	{
		const Term coatRoughness = in("Coat Roughness", STANDARD_KIND::FLOAT) iferr_return;
		const Term coatIor = in("Coat IOR", STANDARD_KIND::FLOAT) iferr_return;
		const Term coatTint = in("Coat Tint", STANDARD_KIND::COLOR) iferr_return;
		const Layer layer = MakeLayer(node, "ggxbrdf", coatTint, coatRoughness, "dielectric", coatIor, coat) iferr_return;
		stack.layers.Append(layer) iferr_return;
	}
	if (present(metallic))
	{
		const Layer layer = MakeLayer(node, "beckmannbrdf", base, roughness, "none", ior, metallic) iferr_return;
		stack.layers.Append(layer) iferr_return;
	}
	const Term level = in("Specular IOR Level", STANDARD_KIND::FLOAT) iferr_return;
	if (present(level))
	{
		Term strength = level;
		if (level.IsConstant())
		{
			strength = Term::Number(maxon::Min(1.0, 2.0 * level.value.x));
		}
		else
		{
			const Term doubled = Scaled(level, 2.0, 0.0) iferr_return;
			strength = ClampTerm(doubled, 0.0, 1.0) iferr_return;
		}
		const Term tint = in("Specular Tint", STANDARD_KIND::COLOR) iferr_return;
		const Layer layer = MakeLayer(node, "ggxbrdf", tint, roughness, "dielectric", ior, strength) iferr_return;
		// Above a level of 0.5 Blender's reflection grows past the dielectric's: the layer's intensity (its strength stops at 1).
		if (level.IsConstant() && level.value.x > 0.5)
		{
			SetConstant(layer.bsdf, "reflectionstrength"_s, STANDARD_PORT::FLOAT, cinema::Vector(2.0 * level.value.x)) iferr_return;
		}
		stack.layers.Append(layer) iferr_return;
	}
	// The diffuse layer, less by what is transmitted.
	Term diffuseStrength = Term::Number(1.0);
	if (present(transmission))
	{
		diffuseStrength = Scaled(transmission, -1.0, 1.0) iferr_return;
	}
	if (!diffuseStrength.IsConstant() || diffuseStrength.value.x > 0.0)
	{
		const Term diffuseRoughness = in("Diffuse Roughness", STANDARD_KIND::FLOAT) iferr_return;
		const Layer layer = MakeLayer(node, "orennayerbrdf", base, diffuseRoughness, nullptr, ior, diffuseStrength) iferr_return;
		stack.layers.Append(layer) iferr_return;
	}
	if (present(transmission))
	{
		stack.transparent = true;
		// The square root of the base colour (the Standard renderer tints at each crossing; Blender's Principled BSDF by the square
		// root at each); an Exposure of gamma 2 for a wired colour (x^(1/g), measured).
		Term color = base;
		if (base.IsConstant())
		{
			color.value = cinema::Vector(maxon::Sqrt(maxon::Max(0.0, base.value.x)), maxon::Sqrt(maxon::Max(0.0, base.value.y)), maxon::Sqrt(maxon::Max(0.0, base.value.z)));
		}
		else
		{
			const maxon::Int made = Add(STD_EXPOSURE, NOTOK) iferr_return;
			Feed(made, "color"_s, STANDARD_PORT::COLORA, base) iferr_return;
			SetConstant(made, "gamma"_s, STANDARD_PORT::FLOAT, cinema::Vector(2.0)) iferr_return;
			color = Out(made, "result", STANDARD_KIND::COLOR) iferr_return;
		}
		if (!transmission.IsConstant() || transmission.value.x < 1.0)
		{
			if (color.IsConstant() && transmission.IsConstant())
			{
				color.value *= transmission.value.x;
			}
			else
			{
				const Term weight = Coerce(transmission, STANDARD_KIND::COLOR) iferr_return;
				color = Arithmetic("mul", color, weight, STANDARD_KIND::COLOR) iferr_return;
			}
		}
		stack.transparency = color;
		stack.ior = ior.IsConstant() ? ior.value.x : _view.GetFloat(node, "IOR");
		stack.roughness = roughness;
		if (!ior.IsConstant())
		{
			_notes.Say(FormatString("the IOR wired into @ is left out of the transparency (its value is used).", Words(node))) iferr_return;
		}
	}

	// Emission: the colour times the strength.
	const Term strength = in("Emission Strength", STANDARD_KIND::FLOAT) iferr_return;
	if (present(strength))
	{
		const Term color = in("Emission Color", STANDARD_KIND::COLOR) iferr_return;
		if (color.IsConstant() && strength.IsConstant())
		{
			stack.emission = Term::Of(color.value * strength.value.x);
		}
		else if (strength.IsConstant() && strength.value.x == 1.0)
		{
			stack.emission = color;
		}
		else
		{
			const Term factor = Coerce(strength, STANDARD_KIND::COLOR) iferr_return;
			stack.emission = Arithmetic("mul", color, factor, STANDARD_KIND::COLOR) iferr_return;
		}
	}
	stack.alpha = in("Alpha", STANDARD_KIND::FLOAT) iferr_return;
	NormalOf(node, depth, stack) iferr_return;

	// What a Standard node material has no word for.
	maxon::String left;
	auto leftOut = [&left](const maxon::Char* what) { left += (left.IsPopulated() ? ", "_s : maxon::String()) + maxon::String(what); };
	auto used = [&](const maxon::Char* input, maxon::Float64 standard) { return _view.GetWire(node, input).IsValid() || maxon::Abs(_view.GetFloat(node, input) - standard) > 1e-6; };
	if (used("Subsurface Weight", 0.0))
		leftOut("Subsurface");
	if (used("Sheen Weight", 0.0))
		leftOut("Sheen");
	if (used("Thin Film Thickness", 0.0))
		leftOut("Thin Film");
	if (used("Anisotropic", 0.0))
		leftOut("Anisotropic");
	if (_view.GetWire(node, "Coat Normal").IsValid())
		leftOut("Coat Normal");
	if (_view.GetWire(node, "Tangent").IsValid())
		leftOut("Tangent");
	if (used("Transmission Dispersion Scale", 0.0))
		leftOut("Transmission Dispersion");
	if (_view.GetFloat(node, "Thin Wall") != 0.0 || _view.GetWire(node, "Thin Wall").IsValid())
		leftOut("Thin Wall");
	if (left.IsPopulated())
	{
		_notes.Say(FormatString("the Principled BSDF's @ @ no counterpart in a Standard node material; left out.", left, left.Find(", "_s, nullptr) ? "have"_s : "has"_s)) iferr_return;
	}
	if (present(metallic))
	{
		_notes.Say("its metal is a look-alike: a Beckmann layer without Fresnel in the base colour (the Standard renderer's metal is brighter face on)."_s) iferr_return;
	}
	return stack;
}

// The plain shaders: Diffuse a diffuse layer; Glossy and Metallic a metal layer (as the Principled BSDF's); Glass a dielectric
// layer over a transparency of its colour; Refraction the transparency alone; Transparent the alpha (white) or a transparency of
// its colour; Emission the emission alone.
maxon::Result<Stack> StandardWriter::Lobe(maxon::Int node, maxon::Int depth)
{
	iferr_scope;
	Stack stack;
	stack.valid = true;
	auto in = [&](const maxon::Char* input, STANDARD_KIND kind) -> maxon::Result<Term> { return Input(node, input, depth, kind); };
	if (_view.Is(node, "ShaderNodeBsdfDiffuse"))
	{
		const Term color = in("Color", STANDARD_KIND::COLOR) iferr_return;
		const Term roughness = in("Roughness", STANDARD_KIND::FLOAT) iferr_return;
		const Layer layer = MakeLayer(node, "orennayerbrdf", color, roughness, nullptr, Term::Number(1.5), Term::Number(1.0)) iferr_return;
		stack.layers.Append(layer) iferr_return;
	}
	else if (_view.Is(node, "ShaderNodeBsdfAnisotropic") || _view.Is(node, "ShaderNodeBsdfMetallic"))
	{
		const Term color = in(_view.Is(node, "ShaderNodeBsdfMetallic") ? "Base Color" : "Color", STANDARD_KIND::COLOR) iferr_return;
		const Term roughness = in("Roughness", STANDARD_KIND::FLOAT) iferr_return;
		const Layer layer = MakeLayer(node, "beckmannbrdf", color, roughness, "none", Term::Number(1.5), Term::Number(1.0)) iferr_return;
		stack.layers.Append(layer) iferr_return;
		_notes.Say(FormatString("@ is converted as a metal of its colour, a look-alike: a Beckmann layer without Fresnel.", Words(node))) iferr_return;
	}
	else if (_view.Is(node, "ShaderNodeBsdfGlass") || _view.Is(node, "ShaderNodeBsdfRefraction"))
	{
		const Term color = in("Color", STANDARD_KIND::COLOR) iferr_return;
		const Term roughness = in("Roughness", STANDARD_KIND::FLOAT) iferr_return;
		const Term ior = in("IOR", STANDARD_KIND::FLOAT) iferr_return;
		if (_view.Is(node, "ShaderNodeBsdfGlass"))
		{
			// The Glass BSDF's colour tints its reflection too.
			const Layer layer = MakeLayer(node, "ggxbrdf", color, roughness, "dielectric", ior, Term::Number(1.0)) iferr_return;
			stack.layers.Append(layer) iferr_return;
		}
		stack.transparent = true;
		stack.transparency = color;   // Blender's Glass BSDF tints at each crossing, as the Standard renderer does
		stack.ior = ior.IsConstant() ? ior.value.x : _view.GetFloat(node, "IOR");
		stack.roughness = roughness;
		if (!ior.IsConstant())
		{
			_notes.Say(FormatString("the IOR wired into @ is left out of the transparency (its value is used).", Words(node))) iferr_return;
		}
	}
	else if (_view.Is(node, "ShaderNodeBsdfTransparent"))
	{
		const Term color = in("Color", STANDARD_KIND::COLOR) iferr_return;
		if (color.IsConstant() && color.value.x >= 1.0 && color.value.y >= 1.0 && color.value.z >= 1.0)
		{
			stack.alpha = Term::Number(0.0);   // measured: the scene behind, as Blender's
		}
		else
		{
			stack.transparent = true;
			stack.transparency = color;
			stack.ior = 1.0;
		}
	}
	else
	{
		const Term color = in("Color", STANDARD_KIND::COLOR) iferr_return;
		const Term strength = in("Strength", STANDARD_KIND::FLOAT) iferr_return;
		if (color.IsConstant() && strength.IsConstant())
		{
			stack.emission = Term::Of(color.value * strength.value.x);
		}
		else if (strength.IsConstant() && strength.value.x == 1.0)
		{
			stack.emission = color;
		}
		else
		{
			const Term factor = Coerce(strength, STANDARD_KIND::COLOR) iferr_return;
			stack.emission = Arithmetic("mul", color, factor, STANDARD_KIND::COLOR) iferr_return;
		}
	}

	// What the layers have no word for (inputs a shader does not have count as unused).
	maxon::String left;
	auto leftOut = [&left](const maxon::Char* what) { left += (left.IsPopulated() ? ", "_s : maxon::String()) + maxon::String(what); };
	auto used = [&](const maxon::Char* input) { return _view.GetWire(node, input).IsValid() || maxon::Abs(_view.GetFloat(node, input)) > 1e-6; };
	if (used("Anisotropy"))
		leftOut("Anisotropy");
	if (_view.GetWire(node, "Tangent").IsValid())
		leftOut("Tangent");
	if (used("Thin Film Thickness"))
		leftOut("Thin Film");
	if (left.IsPopulated())
	{
		_notes.Say(FormatString("the @ of @ @ no counterpart in a Standard node material; left out.", left, Words(node), left.Find(", "_s, nullptr) ? "have"_s : "has"_s)) iferr_return;
	}
	NormalOf(node, depth, stack) iferr_return;
	return stack;
}

// Mix Shader: the second shader's layers laid over the first's, each covering by the factor (measured: two dielectrics 0.069 on
// the ball); emission and alpha mixed; a Transparent BSDF of white and a surface: that surface's alpha.
maxon::Result<Stack> StandardWriter::MixShader(maxon::Int node, maxon::Int depth)
{
	iferr_scope;
	const NodeOutput first = _view.GetWireAt(node, 1);
	const NodeOutput second = _view.GetWireAt(node, 2);
	if (IsGlassShadowMix(_view, node))
		return Shader(first, depth + 1);
	Term factor = Input(node, "Fac", depth, STANDARD_KIND::FLOAT) iferr_return;
	if (factor.IsConstant())
		factor = Term::Number(maxon::Clamp01(factor.value.x));

	const maxon::Bool clearFirst = IsClearTransparent(_view, first);
	const maxon::Bool clearSecond = IsClearTransparent(_view, second);
	if (clearFirst != clearSecond)
	{
		const NodeOutput other = clearFirst ? second : first;
		Stack stack = Shader(other, depth + 1) iferr_return;
		if (stack.valid)
		{
			// The surface's share: f where the transparent side is the first, 1 - f where it is the second.
			Term share = factor;
			if (!clearFirst)
			{
				share = Scaled(factor, -1.0, 1.0) iferr_return;
			}
			stack.alpha = Times(stack.alpha, share) iferr_return;
			return stack;
		}
	}

	Stack a = Shader(first, depth + 1) iferr_return;
	if (!a.valid && first.IsValid() && _problem.IsPopulated())
	{
		_notes.Say(FormatString("@; the Mix Shader's first shader is left empty.", _problem)) iferr_return;
		_problem = maxon::String();
	}
	Stack b = Shader(second, depth + 1) iferr_return;
	if (!b.valid && second.IsValid() && _problem.IsPopulated())
	{
		_notes.Say(FormatString("@; the Mix Shader's second shader is left empty.", _problem)) iferr_return;
		_problem = maxon::String();
	}
	if (!a.valid && !b.valid)
	{
		_problem = FormatString("@ mixes nothing a Standard node material can hold", Words(node));
		return Stack();
	}
	if (!a.valid)
	{
		a = Stack();
		a.valid = true;
	}
	if (!b.valid)
	{
		b = Stack();
		b.valid = true;
	}
	Stack result;
	result.valid = true;
	for (const Layer& layer : b.layers)
	{
		Layer over = layer;
		over.strength = Times(layer.strength, factor) iferr_return;
		result.layers.Append(over) iferr_return;
	}
	// Where nothing of the second shader covers (an emission, a transparency, a glass: no layers, or reflections alone, which show what
	// lies below them), the first's layers would keep their full strength: a black layer of the factor over them leaves them 1 - f.
	maxon::Bool covers = false;
	for (const Layer& layer : b.layers)
		covers = covers || layer.covers;
	if (!covers && !a.layers.IsEmpty() && (!factor.IsConstant() || factor.value.x > 0.0))
	{
		const Layer black = MakeLayer(NOTOK, "orennayerbrdf", Term::Of(cinema::Vector(0.0)), Term::Number(0.0), nullptr, Term::Number(1.5), factor) iferr_return;
		result.layers.Append(black) iferr_return;
	}
	for (const Layer& layer : a.layers)
	{
		result.layers.Append(layer) iferr_return;
	}
	result.emission = Lerp(a.emission, b.emission, factor, STANDARD_KIND::COLOR) iferr_return;
	result.alpha = Lerp(a.alpha, b.alpha, factor, STANDARD_KIND::FLOAT) iferr_return;
	result.normal = a.normal.out.IsValid() ? a.normal : b.normal;
	if (a.normal.out.IsValid() && b.normal.out.IsValid())
	{
		_notes.Say(FormatString("@ mixes two shaders of their own normals; the Standard node material has one, the first shader's.", Words(node))) iferr_return;
	}
	const Stack& clear = a.transparent ? a : b;
	if (a.transparent || b.transparent)
	{
		result.transparent = true;
		result.transparency = clear.transparency;
		result.ior = clear.ior;
		result.roughness = clear.roughness;
		if (a.transparent != b.transparent)
		{
			Term share = factor;
			if (a.transparent)
			{
				share = Scaled(factor, -1.0, 1.0) iferr_return;
			}
			if (result.transparency.IsConstant() && share.IsConstant())
			{
				result.transparency.value *= share.value.x;
			}
			else
			{
				const Term weight = Coerce(share, STANDARD_KIND::COLOR) iferr_return;
				result.transparency = Arithmetic("mul", result.transparency, weight, STANDARD_KIND::COLOR) iferr_return;
			}
		}
	}
	return result;
}

// Add Shader: an emission added to a surface is that surface's emission; other sums have no counterpart (the first is taken).
maxon::Result<Stack> StandardWriter::AddShader(maxon::Int node, maxon::Int depth)
{
	iferr_scope;
	const NodeOutput first = _view.GetWireAt(node, 0);
	const NodeOutput second = _view.GetWireAt(node, 1);
	Stack a = Shader(first, depth + 1) iferr_return;
	if (!a.valid && first.IsValid() && _problem.IsPopulated())
	{
		_notes.Say(FormatString("@; the Add Shader's first shader is left empty.", _problem)) iferr_return;
		_problem = maxon::String();
	}
	Stack b = Shader(second, depth + 1) iferr_return;
	if (!b.valid && second.IsValid() && _problem.IsPopulated())
	{
		_notes.Say(FormatString("@; the Add Shader's second shader is left empty.", _problem)) iferr_return;
		_problem = maxon::String();
	}
	if (!a.valid || !b.valid)
	{
		if (a.valid)
			return a;
		if (b.valid)
			return b;
		_problem = FormatString("@ adds nothing a Standard node material can hold", Words(node));
		return Stack();
	}
	if (a.IsEmissionOnly() || b.IsEmissionOnly())
	{
		Stack& surface = a.IsEmissionOnly() ? b : a;
		const Stack& light = a.IsEmissionOnly() ? a : b;
		if (surface.emission.IsConstant() && light.emission.IsConstant())
		{
			surface.emission.value += light.emission.value;
		}
		else if (surface.emission.IsConstant() && surface.emission.value == cinema::Vector(0.0))
		{
			surface.emission = light.emission;
		}
		else
		{
			surface.emission = Blend("add", surface.emission, light.emission, Term::Number(1.0), NOTOK) iferr_return;
		}
		return std::move(surface);
	}
	_notes.Say(FormatString("@ adds two surfaces, which a Standard node material cannot; its first shader is taken.", Words(node))) iferr_return;
	return a;
}

// ---- Values ----------------------------------------------------------------------------------------------------------

maxon::Result<Term> StandardWriter::MakeValue(const NodeOutput& from, maxon::Int depth)
{
	iferr_scope;
	const maxon::Int node = from.node;
	if (_view.Is(node, "ShaderNodeTexImage"))
		return Image(from);
	if (_view.Is(node, "ShaderNodeValToRGB"))
		return Ramp(from, depth);
	if (_view.Is(node, "ShaderNodeTexNoise"))
		return Noise(from);
	if (_view.Is(node, "ShaderNodeTexChecker"))
		return Checker(from, depth);
	if (_view.Is(node, "ShaderNodeMix"))
		return Mix(from, depth);
	if (_view.Is(node, "ShaderNodeMath"))
		return MathNode(from, depth);
	if (_view.Is(node, "ShaderNodeRGB"))
	{
		// A constant on the port it feeds (the space's Color node shows its colour in sRGB).
		return Term::Of(_view.GetOutputValue(node, "Color"));
	}
	if (_view.Is(node, "ShaderNodeValue"))
		return Term::Number(_view.GetOutputValue(node, "Value").x);
	maxon::Bool handled = false;
	Term term = ColorNode(from, depth, handled) iferr_return;
	if (handled)
		return term;
	term = BumpNode(from, depth, handled) iferr_return;
	if (handled)
		return term;
	_problem = FormatString("@ has no counterpart in the Standard node space", Words(node));
	return Term();
}

// A UV Transform (placement2d) for a placement M uv + t read from what is wired into @p node's Vector (measured: repetitions S and
// offset -t/S for M = diag(S); a turn by -angle in radians about (0, 0) alone), wired into @p target's @p contextPort; @p scale
// multiplies the repetitions (a Checker's two squares per tile). Returns a constant when no placement is needed and the modes stay.
maxon::Result<Term> StandardWriter::Placement(maxon::Int node, const maxon::String& what, maxon::Bool forPicture, maxon::Int target, const maxon::Char* contextPort,
	maxon::Float64 scale)
{
	iferr_scope;
	const UvPlacement placement = ReadUvPlacement(_view, _view.GetWire(node, "Vector")) iferr_return;
	maxon::String extension = forPicture ? _view.GetOption(node, "extension") : "REPEAT"_s;
	if (!placement.known)
	{
		_notes.Say(FormatString("@: @, which a Standard node material's UV Transform cannot do; @ is looked up on the UV map.", Words(node), placement.problem, what)) iferr_return;
	}
	if (placement.uvMap.IsPopulated())
	{
		_notes.Say(FormatString("@ is looked up on the UV map \"@\"; the Standard node material uses the object's first.", Words(node), placement.uvMap)) iferr_return;
	}
	const maxon::Bool identity = !placement.known || placement.IsIdentity();
	if (identity && extension == "REPEAT"_s && scale == 1.0)
		return Term();
	cinema::Vector repetitions(scale, scale, 0.0);
	cinema::Vector offset;
	maxon::Float64 rotation = 0.0;
	if (!identity)
	{
		const maxon::Float64 (&m)[2][2] = placement.m;
		const maxon::Bool turned = maxon::Abs(m[0][1]) > 1e-9 || maxon::Abs(m[1][0]) > 1e-9;
		if (!turned)
		{
			if (m[0][0] == 0.0 || m[1][1] == 0.0)
			{
				_notes.Say(FormatString("@ is scaled by 0; the scale is left out.", Words(node))) iferr_return;
			}
			else
			{
				repetitions = cinema::Vector(m[0][0] * scale, m[1][1] * scale, 0.0);
				offset = cinema::Vector(-placement.t[0] / m[0][0], -placement.t[1] / m[1][1], 0.0);
			}
		}
		else
		{
			const maxon::Float64 angle = maxon::ATan2(m[1][0], m[0][0]);
			const maxon::Float64 sx = maxon::Sqrt(m[0][0] * m[0][0] + m[1][0] * m[1][0]);
			const maxon::Float64 sy = maxon::Sqrt(m[0][1] * m[0][1] + m[1][1] * m[1][1]);
			// A plain turn has the columns (c, s) and (-s, c); a mirrored or skewed one has another second column.
			const maxon::Float64 residual = maxon::Abs(m[0][1] + sy * maxon::Sin(angle)) + maxon::Abs(m[1][1] - sy * maxon::Cos(angle));
			if (residual > 1e-6 || maxon::Abs(sx - 1.0) > 1e-6 || maxon::Abs(sy - 1.0) > 1e-6 || maxon::Abs(placement.t[0]) > 1e-9 || maxon::Abs(placement.t[1]) > 1e-9)
			{
				_notes.Say(FormatString("@ is turned and also scaled, moved or mirrored, which the conversion does not combine; @ is not turned.", Words(node), what)) iferr_return;
				repetitions = cinema::Vector(sx * scale, sy * scale, 0.0);
			}
			else
			{
				rotation = -angle;
			}
		}
	}
	const maxon::Int made = Add(STD_PLACEMENT, NOTOK) iferr_return;
	SetConstant(made, "localrepetitions"_s, STANDARD_PORT::VECTOR2D, repetitions) iferr_return;
	if (offset != cinema::Vector())
	{
		SetConstant(made, "localoffset"_s, STANDARD_PORT::VECTOR2D, offset) iferr_return;
	}
	if (rotation != 0.0)
	{
		SetConstant(made, "localrotation"_s, STANDARD_PORT::FLOAT, cinema::Vector(rotation)) iferr_return;
		SetConstant(made, "localpivot"_s, STANDARD_PORT::VECTOR2D, cinema::Vector()) iferr_return;
	}
	// Blender's extension as the UV Transform's mode (its default is Extend).
	maxon::String mode = "repeat"_s;
	if (extension == "EXTEND"_s)
	{
		mode = "extend"_s;
	}
	else if (extension == "MIRROR"_s)
	{
		mode = "mirror"_s;
	}
	else if (extension != "REPEAT"_s)
	{
		_notes.Say(FormatString("@ extends its picture by \"@\", which the conversion does not hold; it is repeated.", Words(node), extension)) iferr_return;
	}
	SetId(made, "localmodeu"_s, mode, true) iferr_return;
	SetId(made, "localmodev"_s, mode, true) iferr_return;
	const Term context = Out(made, "result", STANDARD_KIND::VECTOR) iferr_return;
	Connect(context, target, maxon::String(contextPort)) iferr_return;
	return context;
}

// The Image Texture as the Image node: its file (an Asset Browser file by its URL, a file of the session through the keeper), its
// mode (Non-Color: raw), the picture brought from linear Rec.709 into the render space (the Image node does not, measured: a matrix
// of three Dot nodes into a Compose Color, exact), its placement (a UV Transform into its context).
maxon::Result<Term> StandardWriter::Image(const NodeOutput& from)
{
	iferr_scope;
	const maxon::Int node = from.node;
	const ImageInfo* const image = _view.GetImage(node);
	if (!image)
	{
		_problem = FormatString("@ names no file", Words(node));
		return Term();
	}
	const maxon::String key = FormatString("image @", node);
	maxon::Int made = NOTOK;
	Term picture;
	if (const Term* const known = _values.FindValue(key))
	{
		picture = *known;
		made = picture.made;
	}
	else
	{
		made = Add(STD_IMAGE, node) iferr_return;
		const maxon::String file = cinema::Filename(image->path).GetFileString();
		maxon::Url url;
		if (image->origin == ImageInfo::ORIGIN::ASSET)
		{
			url = image->source;   // the space reads an Asset Browser file by its URL (docs/reference/c4d-sdk.md, "A file of the Asset Browser")
		}
		else
		{
			maxon::String path = image->path;
			if (image->origin == ImageInfo::ORIGIN::BAKED || image->origin == ImageInfo::ORIGIN::PIXELS)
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
					_notes.Say(FormatString("the picture \"@\" is a file of this session, deleted when the document is closed; the Standard node material names it all the "
						"same.", file)) iferr_return;
				}
			}
			url = MakeImageUrl(_exporter.GetDocument(), path) iferr_return;
		}
		const maxon::GraphNode urlPort = InPort(made, "url"_s) iferr_return;
		if (urlPort.IsValid())
		{
			urlPort.SetPortValue(url) iferr_return;
			++_made[made].ports;
		}
		const maxon::Bool data = image->colorspace == "Non-Color"_s;
		if (data)
		{
			SetId(made, "mode"_s, "raw"_s, true) iferr_return;
		}
		else
		{
			const maxon::Char* const asColor = _exporter.GetFileColorSpace(image->path);
			const maxon::Bool readable = image->colorspace == "sRGB"_s || image->colorspace == "Linear Rec.709"_s || (asColor && image->colorspace == maxon::String(asColor));
			if (!readable)
			{
				_notes.Say(FormatString("@ reads \"@\" in the colour space \"@\", which the Standard node space's Image node is not given; it reads the file in its own.",
					Words(node), file, image->colorspace)) iferr_return;
			}
		}
		if (_view.GetOption(node, "interpolation") == "Closest"_s)
		{
			SetId(made, "interpolation"_s, "none"_s, true) iferr_return;
		}
		if (_view.GetOption(node, "projection") != "FLAT"_s)
		{
			_notes.Say(FormatString("@ projects its picture \"@\"; the Image node looks it up on the UV map.", Words(node), _view.GetOption(node, "projection"))) iferr_return;
		}
		Placement(node, "the picture"_s, true, made, "context", 1.0) iferr_return;
		picture = Out(made, "result", STANDARD_KIND::COLOR) iferr_return;
		// The render space: the Image node gives a picture's colours in linear Rec.709 (as Cinema 4D's "Basic" documents calculate).
		if (!data && !_exporter.GetColors().IsRec709())
		{
			const DocumentColors& colors = _exporter.GetColors();
			const cinema::Vector columns[3] = { colors.FromRec709(cinema::Vector(1.0, 0.0, 0.0)), colors.FromRec709(cinema::Vector(0.0, 1.0, 0.0)),
				colors.FromRec709(cinema::Vector(0.0, 0.0, 1.0)) };
			const maxon::Int compose = Add(STD_COMPOSE, NOTOK, "Linear Rec.709 to the render space"_s) iferr_return;
			const maxon::Char* const channels[3] = { "red", "green", "blue" };
			for (maxon::Int row = 0; row < 3; ++row)
			{
				const maxon::Int dot = Add(STD_DOT, NOTOK) iferr_return;
				SetId(dot, "datatype"_s, maxon::String(DATATYPE_VECTOR), false) iferr_return;
				Connect(picture, dot, "in1"_s) iferr_return;
				const cinema::Vector weights(row == 0 ? columns[0].x : row == 1 ? columns[0].y : columns[0].z, row == 0 ? columns[1].x : row == 1 ? columns[1].y : columns[1].z,
					row == 0 ? columns[2].x : row == 1 ? columns[2].y : columns[2].z);
				SetConstant(dot, "in2"_s, STANDARD_PORT::VECTOR, weights) iferr_return;
				const Term part = Out(dot, "out", STANDARD_KIND::FLOAT) iferr_return;
				Connect(part, compose, maxon::String(channels[row])) iferr_return;
			}
			Term converted = Out(compose, "result", STANDARD_KIND::COLOR) iferr_return;
			converted.made = compose;
			// The Alpha output reads the Image node itself.
			_values.Insert(FormatString("image rgb @", node), converted) iferr_return;
		}
		_values.Insert(key, picture) iferr_return;
	}
	if (from.socket == "Alpha"_s)
	{
		const maxon::Int split = Add(STD_SPLIT, NOTOK) iferr_return;
		Connect(picture, split, "color"_s) iferr_return;
		return Out(split, "a", STANDARD_KIND::FLOAT);
	}
	if (const Term* const converted = _values.FindValue(FormatString("image rgb @", node)))
		return *converted;
	return picture;
}

// The Color Ramp as the Gradient node, its position the Fac (measured: linear exact; knots in the render space).
maxon::Result<Term> StandardWriter::Ramp(const NodeOutput& from, maxon::Int depth)
{
	iferr_scope;
	const maxon::Int node = from.node;
	if (from.socket == "Alpha"_s)
	{
		_problem = FormatString("the Alpha output of @ has no counterpart (the Gradient node gives a colour)", Words(node));
		return Term();
	}
	maxon::BaseArray<CyclesGraphView::Stop> stops;
	maxon::String interpolation;
	_view.GetRamp(node, stops, interpolation) iferr_return;
	if (stops.IsEmpty())
	{
		_problem = FormatString("@ has no stops", Words(node));
		return Term();
	}
	const maxon::Int made = Add(STD_GRADIENT, node) iferr_return;
	const Term fac = Input(node, "Fac", depth, STANDARD_KIND::FLOAT) iferr_return;
	Feed(made, "input"_s, STANDARD_PORT::FLOAT, fac) iferr_return;
	maxon::String knot = "linearknot"_s;
	if (interpolation == "EASE"_s)
	{
		knot = "smoothknot"_s;
	}
	else if (interpolation == "CONSTANT"_s)
	{
		knot = "none"_s;
	}
	else if (interpolation == "B_SPLINE"_s || interpolation == "CARDINAL"_s)
	{
		knot = "cubicknot"_s;
		_notes.Say(FormatString("@ interpolates as \"@\"; the Gradient node's cubic knots are a look-alike of it.", Words(node), interpolation)) iferr_return;
	}
	maxon::Bool alpha = false;
	for (const CyclesGraphView::Stop& stop : stops)
		alpha = alpha || stop.alpha != 1.0;
	if (alpha)
	{
		_notes.Say(FormatString("the alpha of the stops of @ is left out (the Gradient node's knots are colours).", Words(node))) iferr_return;
	}
	const maxon::GraphNode gradient = InPort(made, "gradient"_s) iferr_return;
	if (!gradient.IsValid())
		return Out(made, "result", STANDARD_KIND::COLOR);
	maxon::BaseArray<maxon::GraphNode> knots;
	for (const maxon::Char* id : { "_0", "_1" })
	{
		const maxon::GraphNode child = gradient.FindChild(maxon::Id(id)) iferr_return;
		if (child.IsValid())
		{
			knots.Append(child) iferr_return;
		}
	}
	if (stops.GetCount() > knots.GetCount())
	{
		const maxon::BaseArray<maxon::GraphNode> added = gradient.AddPorts(knots.GetCount(), stops.GetCount() - knots.GetCount()) iferr_return;
		for (const maxon::GraphNode& child : added)
		{
			knots.Append(child) iferr_return;
		}
	}
	const maxon::InternedId kind = MakeInterned(knot) iferr_return;
	for (maxon::Int i = 0; i < knots.GetCount(); ++i)
	{
		const CyclesGraphView::Stop& stop = stops[maxon::Min(i, stops.GetCount() - 1)];
		const maxon::GraphNode position = knots[i].FindChild(maxon::Id("position")) iferr_return;
		const maxon::GraphNode color = knots[i].FindChild(maxon::Id("color")) iferr_return;
		const maxon::GraphNode interp = knots[i].FindChild(maxon::Id("interpolation")) iferr_return;
		if (position.IsValid())
		{
			position.SetPortValue(maxon::Float(stop.position)) iferr_return;
		}
		if (color.IsValid())
		{
			color.SetPortValue(maxon::ColorA(stop.color.x, stop.color.y, stop.color.z, 1.0)) iferr_return;
		}
		if (interp.IsValid())
		{
			interp.SetPortValue(kind) iferr_return;
		}
		_made[made].ports += 3;
	}
	return Out(made, "result", STANDARD_KIND::COLOR);
}

// The Mix node: colours through the Blend node in the mode of the same name (measured exact: Mix, Multiply, Add, Subtract above 0,
// Screen, Darken, Lighten, Difference, Divide, Overlay, Hue, Color, Exclusion; a look-alike: Soft Light, Dodge, Burn, Saturation,
// Value); numbers a + f (b - a).
maxon::Result<Term> StandardWriter::Mix(const NodeOutput& from, maxon::Int depth)
{
	iferr_scope;
	const maxon::Int node = from.node;
	const maxon::String type = _view.GetOption(node, "data_type");
	if (type != "FLOAT"_s && type != "RGBA"_s)
	{
		_problem = FormatString("@ mixes @, which the conversion does not hold", Words(node), type == "VECTOR"_s ? "vectors"_s : "rotations"_s);
		return Term();
	}
	Term factor = Input(node, "Factor_Float", depth, STANDARD_KIND::FLOAT) iferr_return;
	if (_view.GetSwitch(node, "clamp_factor") && factor.IsConstant())
		factor = Term::Number(maxon::Clamp01(factor.value.x));
	if (_view.GetSwitch(node, "clamp_result"))
	{
		_notes.Say(FormatString("@ holds its result between 0 and 1, which the conversion leaves out.", Words(node))) iferr_return;
	}
	if (type == "FLOAT"_s)
	{
		const Term a = Input(node, "A_Float", depth, STANDARD_KIND::FLOAT) iferr_return;
		const Term b = Input(node, "B_Float", depth, STANDARD_KIND::FLOAT) iferr_return;
		return Lerp(a, b, factor, STANDARD_KIND::FLOAT);
	}
	const Term a = Input(node, "A_Color", depth, STANDARD_KIND::COLOR) iferr_return;
	const Term b = Input(node, "B_Color", depth, STANDARD_KIND::COLOR) iferr_return;
	struct Mode
	{
		const maxon::Char* blender;
		const maxon::Char* standard;
		maxon::Bool exact;
	};
	static const Mode MODES[] = { { "MIX", "over", true }, { "MULTIPLY", "multiply", true }, { "ADD", "add", true }, { "SUBTRACT", "subtract", true },
		{ "SCREEN", "screen", true }, { "DARKEN", "darken", true }, { "LIGHTEN", "lighten", true }, { "DIFFERENCE", "difference", true },
		{ "DIVIDE", "divide", true }, { "OVERLAY", "overlay", true }, { "HUE", "hue", true }, { "COLOR", "color", true }, { "EXCLUSION", "exclusion", true },
		{ "SOFT_LIGHT", "softlight", false }, { "DODGE", "colordodge", false }, { "BURN", "colorburn", false }, { "SATURATION", "saturation", false },
		{ "VALUE", "luminance", false } };
	const maxon::String blend = _view.GetOption(node, "blend_type");
	for (const Mode& mode : MODES)
	{
		if (blend != maxon::String(mode.blender))
			continue;
		if (!mode.exact)
		{
			_notes.Say(FormatString("@ blends by \"@\"; the Blend node's mode of that name is a look-alike of Blender's.", Words(node), blend)) iferr_return;
		}
		if (blend == "SUBTRACT"_s)
		{
			_notes.Say(FormatString("@ subtracts; the Blend node holds a result below 0 at 0.", Words(node))) iferr_return;
		}
		return Blend(mode.standard, a, b, factor, node);
	}
	_notes.Say(FormatString("@ blends by \"@\", which the Standard node space has no mode for; it mixes the two instead.", Words(node), blend)) iferr_return;
	return Blend("over", a, b, factor, node);
}

// The Math node: Add, Subtract, Multiply, Divide as the Arithmetic node, Power as Pow, Multiply Add as two, Minimum and Maximum as a
// Clamp to the other value (measured exact); Clamp on: a Clamp to 0..1. Every other operation is left out and named.
maxon::Result<Term> StandardWriter::MathNode(const NodeOutput& from, maxon::Int depth)
{
	iferr_scope;
	const maxon::Int node = from.node;
	const maxon::String op = _view.GetOption(node, "operation");
	// Refused before its inputs are converted, whose nodes would stand in the material unconnected.
	maxon::Bool known = false;
	for (const maxon::Char* operation : { "ADD", "SUBTRACT", "MULTIPLY", "DIVIDE", "MULTIPLY_ADD", "POWER", "MINIMUM", "MAXIMUM" })
		known = known || op == maxon::String(operation);
	if (!known)
	{
		_problem = FormatString("@ (@) has no counterpart in the Standard node space here", Words(node), op);
		return Term();
	}
	const Term a = Input(node, "Value", depth, STANDARD_KIND::FLOAT) iferr_return;
	const Term b = Input(node, "Value_001", depth, STANDARD_KIND::FLOAT) iferr_return;
	Term result;
	if (op == "ADD"_s || op == "SUBTRACT"_s || op == "MULTIPLY"_s || op == "DIVIDE"_s)
	{
		const maxon::Char* const operation = op == "ADD"_s ? "add" : op == "SUBTRACT"_s ? "sub" : op == "MULTIPLY"_s ? "mul" : "div";
		result = Arithmetic(operation, a, b, STANDARD_KIND::FLOAT, node) iferr_return;
	}
	else if (op == "MULTIPLY_ADD"_s)
	{
		const Term c = Input(node, "Value_002", depth, STANDARD_KIND::FLOAT) iferr_return;
		const Term product = Arithmetic("mul", a, b, STANDARD_KIND::FLOAT) iferr_return;
		result = Arithmetic("add", product, c, STANDARD_KIND::FLOAT, node) iferr_return;
	}
	else if (op == "POWER"_s)
	{
		const maxon::Int made = Add(STD_POW, node) iferr_return;
		Feed(made, "in1"_s, STANDARD_PORT::FLOAT, a) iferr_return;
		Feed(made, "in2"_s, STANDARD_PORT::FLOAT, b) iferr_return;
		result = Out(made, "out", STANDARD_KIND::FLOAT) iferr_return;
	}
	else
	{
		// Minimum and Maximum.
		const maxon::Int made = Add(STD_CLAMP, node) iferr_return;
		Feed(made, "in1"_s, STANDARD_PORT::FLOAT, a) iferr_return;
		if (op == "MINIMUM"_s)
		{
			SetConstant(made, "in2"_s, STANDARD_PORT::FLOAT, cinema::Vector(-1e30)) iferr_return;
			Feed(made, "in3"_s, STANDARD_PORT::FLOAT, b) iferr_return;
		}
		else
		{
			Feed(made, "in2"_s, STANDARD_PORT::FLOAT, b) iferr_return;
			SetConstant(made, "in3"_s, STANDARD_PORT::FLOAT, cinema::Vector(1e30)) iferr_return;
		}
		result = Out(made, "out", STANDARD_KIND::FLOAT) iferr_return;
	}
	if (_view.GetSwitch(node, "use_clamp"))
	{
		result = ClampTerm(result, 0.0, 1.0) iferr_return;
	}
	return result;
}

// The colour nodes: Invert, Hue/Saturation/Value, Gamma, Brightness/Contrast, Separate and Combine Color (RGB), RGB to BW, Map
// Range, Clamp.
maxon::Result<Term> StandardWriter::ColorNode(const NodeOutput& from, maxon::Int depth, maxon::Bool& handled)
{
	iferr_scope;
	const maxon::Int node = from.node;
	handled = true;
	if (_view.Is(node, "ShaderNodeInvert"))
	{
		// Invert Color, its mask's blend the Fac (measured exact).
		const Term color = Input(node, "Color", depth, STANDARD_KIND::COLOR) iferr_return;
		const Term fac = Input(node, "Fac", depth, STANDARD_KIND::FLOAT) iferr_return;
		const maxon::Int made = Add(STD_INVERT, node) iferr_return;
		Feed(made, "color"_s, STANDARD_PORT::COLORA, color) iferr_return;
		Feed(made, "maskblend"_s, STANDARD_PORT::FLOAT, fac) iferr_return;
		return Out(made, "result", STANDARD_KIND::COLOR);
	}
	if (_view.Is(node, "ShaderNodeHueSaturation"))
	{
		// Color HSL (measured): its hue a turn in radians, exact; its value an offset, Value - 1, exact; its saturation an offset,
		// Saturation - 1, a look-alike of Blender's product (0.058 on the ball at 0.7); the Fac its mask's blend.
		const Term color = Input(node, "Color", depth, STANDARD_KIND::COLOR) iferr_return;
		const Term hue = Input(node, "Hue", depth, STANDARD_KIND::FLOAT) iferr_return;
		const Term saturation = Input(node, "Saturation", depth, STANDARD_KIND::FLOAT) iferr_return;
		const Term value = Input(node, "Value", depth, STANDARD_KIND::FLOAT) iferr_return;
		const Term fac = Input(node, "Fac", depth, STANDARD_KIND::FLOAT) iferr_return;
		const maxon::Int made = Add(STD_HSL, node) iferr_return;
		Feed(made, "color"_s, STANDARD_PORT::COLORA, color) iferr_return;
		const Term turn = Scaled(hue, 2.0 * maxon::PI, -maxon::PI) iferr_return;
		Feed(made, "hue"_s, STANDARD_PORT::FLOAT, turn) iferr_return;
		const Term saturationOffset = Scaled(saturation, 1.0, -1.0) iferr_return;
		Feed(made, "saturation"_s, STANDARD_PORT::FLOAT, saturationOffset) iferr_return;
		const Term valueOffset = Scaled(value, 1.0, -1.0) iferr_return;
		Feed(made, "value"_s, STANDARD_PORT::FLOAT, valueOffset) iferr_return;
		Feed(made, "maskblend"_s, STANDARD_PORT::FLOAT, fac) iferr_return;
		if (!saturation.IsConstant() || saturation.value.x != 1.0)
		{
			_notes.Say(FormatString("@: the Color HSL node's saturation is a look-alike of Blender's.", Words(node))) iferr_return;
		}
		return Out(made, "result", STANDARD_KIND::COLOR);
	}
	if (_view.Is(node, "ShaderNodeGamma"))
	{
		// Exposure's gamma g gives x^(1/g) (measured): 1 / Gamma.
		const Term color = Input(node, "Color", depth, STANDARD_KIND::COLOR) iferr_return;
		const Term gamma = Input(node, "Gamma", depth, STANDARD_KIND::FLOAT) iferr_return;
		const maxon::Int made = Add(STD_EXPOSURE, node) iferr_return;
		Feed(made, "color"_s, STANDARD_PORT::COLORA, color) iferr_return;
		if (gamma.IsConstant())
		{
			SetConstant(made, "gamma"_s, STANDARD_PORT::FLOAT, cinema::Vector(gamma.value.x != 0.0 ? 1.0 / gamma.value.x : 1.0)) iferr_return;
		}
		else
		{
			const Term inverse = Arithmetic("div", Term::Number(1.0), gamma, STANDARD_KIND::FLOAT) iferr_return;
			Connect(inverse, made, "gamma"_s) iferr_return;
		}
		return Out(made, "result", STANDARD_KIND::COLOR);
	}
	if (_view.Is(node, "ShaderNodeBrightContrast"))
	{
		// Blender's (1 + c) x + b - c / 2: the Contrast node of c (measured exact) and a Blend of Add of the brightness.
		const Term color = Input(node, "Color", depth, STANDARD_KIND::COLOR) iferr_return;
		if (_view.GetWire(node, "Bright").IsValid() || _view.GetWire(node, "Contrast").IsValid())
		{
			_notes.Say(FormatString("the brightness and contrast wired into @ are left out; their values are used.", Words(node))) iferr_return;
		}
		const maxon::Float64 bright = _view.GetFloat(node, "Bright");
		const maxon::Float64 contrast = _view.GetFloat(node, "Contrast");
		const maxon::Int made = Add(STD_CONTRAST, node) iferr_return;
		Feed(made, "color"_s, STANDARD_PORT::COLORA, color) iferr_return;
		SetConstant(made, "contrast"_s, STANDARD_PORT::FLOAT, cinema::Vector(contrast)) iferr_return;
		const Term contrasted = Out(made, "result", STANDARD_KIND::COLOR) iferr_return;
		if (bright == 0.0)
			return contrasted;
		return Blend("add", contrasted, Term::Of(cinema::Vector(bright)), Term::Number(1.0), NOTOK);
	}
	if (_view.Is(node, "ShaderNodeSeparateColor"))
	{
		if (_view.GetOption(node, "mode") != "RGB"_s)
		{
			_problem = FormatString("@ separates @, which the conversion does not hold", Words(node), _view.GetOption(node, "mode"));
			return Term();
		}
		maxon::Int made = NOTOK;
		if (const maxon::Int* const known = _splitters.FindValue(node))
		{
			made = *known;
		}
		else
		{
			const Term input = Input(node, "Color", depth, STANDARD_KIND::COLOR) iferr_return;
			made = Add(STD_SPLIT, node) iferr_return;
			Feed(made, "color"_s, STANDARD_PORT::COLORA, input) iferr_return;
			_splitters.Insert(node, made) iferr_return;
		}
		const maxon::String& socket = from.socket;
		return Out(made, socket == "Red"_s ? "r" : socket == "Green"_s ? "g" : "b", STANDARD_KIND::FLOAT);
	}
	if (_view.Is(node, "ShaderNodeCombineColor"))
	{
		if (_view.GetOption(node, "mode") != "RGB"_s)
		{
			_problem = FormatString("@ combines @, which the conversion does not hold", Words(node), _view.GetOption(node, "mode"));
			return Term();
		}
		const maxon::Int made = Add(STD_COMPOSE, node) iferr_return;
		const maxon::Char* const inputs[3][2] = { { "Red", "red" }, { "Green", "green" }, { "Blue", "blue" } };
		for (const auto& input : inputs)
		{
			const Term part = Input(node, input[0], depth, STANDARD_KIND::FLOAT) iferr_return;
			Feed(made, maxon::String(input[1]), STANDARD_PORT::FLOAT, part) iferr_return;
		}
		return Out(made, "result", STANDARD_KIND::COLOR);
	}
	if (_view.Is(node, "ShaderNodeRGBToBW"))
	{
		// The luminance of the render space as Blender takes it: a Dot node with its weights (the Color to Float node's Luminance has
		// Rec.709's, measured).
		const Term color = Input(node, "Color", depth, STANDARD_KIND::COLOR) iferr_return;
		const maxon::Int made = Add(STD_DOT, node) iferr_return;
		SetId(made, "datatype"_s, maxon::String(DATATYPE_VECTOR), false) iferr_return;
		Feed(made, "in1"_s, STANDARD_PORT::VECTOR, color) iferr_return;
		SetConstant(made, "in2"_s, STANDARD_PORT::VECTOR, _exporter.GetColors().LuminanceWeights()) iferr_return;
		return Out(made, "out", STANDARD_KIND::FLOAT);
	}
	if (_view.Is(node, "ShaderNodeMapRange"))
	{
		if (_view.GetOption(node, "data_type") != "FLOAT"_s || _view.GetOption(node, "interpolation_type") != "LINEAR"_s)
		{
			_problem = FormatString("@ (@, @) has no counterpart; only a linear one of numbers has", Words(node), _view.GetOption(node, "data_type"),
				_view.GetOption(node, "interpolation_type"));
			return Term();
		}
		const maxon::Char* const ports[5][2] = { { "Value", "in1" }, { "From Min", "in2" }, { "From Max", "in3" }, { "To Min", "in4" }, { "To Max", "in5" } };
		Term parts[5];
		for (maxon::Int i = 0; i < 5; ++i)
		{
			parts[i] = Input(node, ports[i][0], depth, STANDARD_KIND::FLOAT) iferr_return;
		}
		// Clamp holds the result between To Min and To Max. Where one of them is wired, the value is held between From Min and From Max
		// instead, which is the same of a linear range.
		const maxon::Bool clamp = _view.GetSwitch(node, "clamp");
		const maxon::Bool toConstant = parts[3].IsConstant() && parts[4].IsConstant();
		if (clamp && !toConstant)
		{
			if (parts[1].IsConstant() && parts[2].IsConstant())
			{
				parts[0] = ClampTerm(parts[0], maxon::Min(parts[1].value.x, parts[2].value.x), maxon::Max(parts[1].value.x, parts[2].value.x)) iferr_return;
			}
			else
			{
				_notes.Say(FormatString("the Clamp of @ is left out, as both its From and its To range are wired.", Words(node))) iferr_return;
			}
		}
		const maxon::Int made = Add(STD_MAPRANGE, node) iferr_return;
		for (maxon::Int i = 0; i < 5; ++i)
		{
			Feed(made, maxon::String(ports[i][1]), STANDARD_PORT::FLOAT, parts[i]) iferr_return;
		}
		Term result = Out(made, "out", STANDARD_KIND::FLOAT) iferr_return;
		if (clamp && toConstant)
		{
			result = ClampTerm(result, maxon::Min(parts[3].value.x, parts[4].value.x), maxon::Max(parts[3].value.x, parts[4].value.x)) iferr_return;
		}
		return result;
	}
	if (_view.Is(node, "ShaderNodeClamp"))
	{
		const Term value = Input(node, "Value", depth, STANDARD_KIND::FLOAT) iferr_return;
		Term low = Input(node, "Min", depth, STANDARD_KIND::FLOAT) iferr_return;
		Term high = Input(node, "Max", depth, STANDARD_KIND::FLOAT) iferr_return;
		if (_view.GetOption(node, "clamp_type") == "RANGE"_s && low.IsConstant() && high.IsConstant() && low.value.x > high.value.x)
			std::swap(low, high);
		const maxon::Int made = Add(STD_CLAMP, node) iferr_return;
		Feed(made, "in1"_s, STANDARD_PORT::FLOAT, value) iferr_return;
		Feed(made, "in2"_s, STANDARD_PORT::FLOAT, low) iferr_return;
		Feed(made, "in3"_s, STANDARD_PORT::FLOAT, high) iferr_return;
		return Out(made, "out", STANDARD_KIND::FLOAT);
	}
	handled = false;
	return Term();
}

// Normal Map and Bump as the Normal and Bump nodes into the Material's normal: a tangent-space normal map at its strength (Y up as
// OpenGL's: the node's Flip Y on, measured); a height field whose strength (no unit) is 10 x Blender's Distance in metres x its
// Strength (fitted at 1, 2 and 5 cm on a ball of 60 cm radius: a look-alike).
maxon::Result<Term> StandardWriter::BumpNode(const NodeOutput& from, maxon::Int depth, maxon::Bool& handled)
{
	iferr_scope;
	const maxon::Int node = from.node;
	handled = true;
	if (_view.Is(node, "ShaderNodeNormalMap"))
	{
		const maxon::String space = _view.GetOption(node, "space");
		if (space != "TANGENT"_s && space != "OBJECT"_s && space != "WORLD"_s)
		{
			_problem = FormatString("@ is in the space \"@\", which the Normal node has not", Words(node), space);
			return Term();
		}
		const Term color = Input(node, "Color", depth, STANDARD_KIND::COLOR) iferr_return;
		if (color.IsConstant())
		{
			_problem = FormatString("@ has no picture wired into its Color", Words(node));
			return Term();
		}
		const maxon::Int made = Add(STD_NORMAL, node) iferr_return;
		Connect(color, made, "color"_s) iferr_return;
		SetId(made, "space"_s, space == "TANGENT"_s ? "tangent"_s : space == "OBJECT"_s ? "object"_s : "world"_s, true) iferr_return;
		const Term strength = Input(node, "Strength", depth, STANDARD_KIND::FLOAT) iferr_return;
		Feed(made, "strength"_s, STANDARD_PORT::FLOAT, strength) iferr_return;
		SetConstant(made, "flipy"_s, STANDARD_PORT::BOOL, cinema::Vector(_view.GetOption(node, "convention") == "DIRECTX"_s ? 0.0 : 1.0)) iferr_return;
		if (_view.GetOption(node, "uv_map").IsPopulated())
		{
			_notes.Say(FormatString("@ uses the UV map \"@\"; the Normal node uses the object's first.", Words(node), _view.GetOption(node, "uv_map"))) iferr_return;
		}
		return Out(made, "result", STANDARD_KIND::VECTOR);
	}
	if (_view.Is(node, "ShaderNodeBump"))
	{
		const Term height = Input(node, "Height", depth, STANDARD_KIND::COLOR) iferr_return;
		if (height.IsConstant())
		{
			_problem = FormatString("@ has no height wired into it, so it bumps nothing", Words(node));
			return Term();
		}
		if (_view.GetWire(node, "Distance").IsValid() || _view.GetWire(node, "Strength").IsValid())
		{
			_notes.Say(FormatString("the Distance and Strength wired into @ are left out; their values are used.", Words(node))) iferr_return;
		}
		if (_view.GetWire(node, "Normal").IsValid())
		{
			_notes.Say(FormatString("the normal wired into @ is left out (the Bump node bumps the surface's own).", Words(node))) iferr_return;
		}
		const maxon::Float64 wanted = 10.0 * _view.GetFloat(node, "Distance") * _view.GetFloat(node, "Strength") * (_view.GetSwitch(node, "invert") ? -1.0 : 1.0);
		const maxon::Float64 strength = maxon::ClampValue(wanted, -1.0, 1.0);
		const maxon::Int made = Add(STD_BUMP, node, "Look-alike of Blender's Bump: strength 10 x Distance"_s) iferr_return;
		Connect(height, made, "color"_s) iferr_return;
		SetConstant(made, "strength"_s, STANDARD_PORT::FLOAT, cinema::Vector(strength)) iferr_return;
		_notes.Say(FormatString("@ became a Bump node, a look-alike: its strength has no unit (10 x the Distance in metres x the Strength@).", Words(node),
			wanted != strength ? "; more than its limit of 1 here, so 1 is used"_s : maxon::String())) iferr_return;
		return Out(made, "result", STANDARD_KIND::VECTOR);
	}
	handled = false;
	return Term();
}

// The Noise Texture as the Noise node of the type fBm on the UV map, a look-alike (measured: mean 0.504 against 0.499, spread 0.089
// against 0.077 at Scale 5, Detail 3, Roughness 0.5): octaves Detail + 1, gain the Roughness, lacunarity, repetitions the Scale.
maxon::Result<Term> StandardWriter::Noise(const NodeOutput& from)
{
	iferr_scope;
	const maxon::Int node = from.node;
	maxon::String left;
	auto leftOut = [&left](const maxon::String& what) { left += (left.IsPopulated() ? ", "_s : maxon::String()) + what; };
	if (_view.GetOption(node, "noise_type") != "FBM"_s)
		leftOut(FormatString("its type @ (an fBm is made)", _view.GetOption(node, "noise_type")));
	if (_view.GetFloat(node, "Distortion") != 0.0 || _view.GetWire(node, "Distortion").IsValid())
		leftOut("its distortion"_s);
	for (const maxon::Char* input : { "Scale", "Detail", "Roughness", "Lacunarity" })
	{
		if (_view.GetWire(node, input).IsValid())
			leftOut(FormatString("what is wired into its @ (its value is used)", maxon::String(input)));
	}
	if (from.socket == "Color"_s)
		leftOut("its colour output's three noises (one grey noise is made)"_s);
	if (!_view.GetWire(node, "Vector").IsValid())
		leftOut("its Generated coordinates (the Noise node is laid on the UV map)"_s);
	const maxon::Int made = Add(STD_NOISE, node, "Look-alike of Blender's Noise Texture"_s) iferr_return;
	SetId(made, "noisetype"_s, "net.maxon.render.rendernoiseclass.fbm"_s, false) iferr_return;
	SetConstant(made, "octaves"_s, STANDARD_PORT::FLOAT, cinema::Vector(_view.GetFloat(node, "Detail") + 1.0)) iferr_return;
	SetConstant(made, "gain"_s, STANDARD_PORT::FLOAT, cinema::Vector(_view.GetFloat(node, "Roughness"))) iferr_return;
	SetConstant(made, "lacunarity"_s, STANDARD_PORT::FLOAT, cinema::Vector(_view.GetFloat(node, "Lacunarity"))) iferr_return;
	Placement(node, "the noise"_s, false, made, "contextlocal", maxon::Max(1e-6, _view.GetFloat(node, "Scale"))) iferr_return;
	_notes.Say(FormatString("@ became a Noise node (fBm), a look-alike: the same kind of pattern, not the same picture@.", Words(node),
		left.IsPopulated() ? "; left out: "_s + left : maxon::String())) iferr_return;
	Term result = Out(made, "result", STANDARD_KIND::FLOAT) iferr_return;
	return result;
}

// The Checker Texture as the Checkerboard node: two squares a side per tile, so repetitions Scale / 2, and its colours the other way
// round (measured).
maxon::Result<Term> StandardWriter::Checker(const NodeOutput& from, maxon::Int depth)
{
	iferr_scope;
	const maxon::Int node = from.node;
	if (from.socket == "Fac"_s)
	{
		_problem = FormatString("the Fac output of @ has no counterpart (the Checkerboard gives a colour)", Words(node));
		return Term();
	}
	const Term one = Input(node, "Color1", depth, STANDARD_KIND::COLOR) iferr_return;
	const Term two = Input(node, "Color2", depth, STANDARD_KIND::COLOR) iferr_return;
	const maxon::Int made = Add(STD_CHECKERBOARD, node) iferr_return;
	Feed(made, "color1"_s, STANDARD_PORT::COLORA, two) iferr_return;
	Feed(made, "color2"_s, STANDARD_PORT::COLORA, one) iferr_return;
	if (_view.GetWire(node, "Scale").IsValid())
	{
		_notes.Say(FormatString("what is wired into the Scale of @ is left out (its value is used).", Words(node))) iferr_return;
	}
	if (!_view.GetWire(node, "Vector").IsValid())
	{
		_notes.Say(FormatString("@ is laid on the UV map, not on its Generated coordinates.", Words(node))) iferr_return;
	}
	Placement(node, "the checker"_s, false, made, "contextlocal", _view.GetFloat(node, "Scale") / 2.0) iferr_return;
	return Out(made, "result", STANDARD_KIND::COLOR);
}

// The Displacement node into the Material's displacement: the Displacement node of the type Intensity (Centered) for a midlevel
// of 0.5, Intensity for 0, its height Blender's Scale in the document's units on the Material. Untested in effect: the Standard
// renderer in c4dpy displaced nothing for every setting tried, not even a classic material's Displacement channel.
maxon::Result<void> StandardWriter::Displacement(const NodeOutput& from)
{
	iferr_scope;
	if (!_view.Is(from.node, "ShaderNodeDisplacement"))
	{
		_notes.Say(FormatString("@ wired into the Material Output's Displacement has no counterpart; the surface is not displaced.", Words(from.node))) iferr_return;
		return maxon::OK;
	}
	const maxon::Int node = from.node;
	const Term height = Input(node, "Height", 0, STANDARD_KIND::COLOR) iferr_return;
	const maxon::Float64 midlevel = _view.GetFloat(node, "Midlevel");
	const maxon::Float64 scale = _view.GetFloat(node, "Scale");
	if (height.IsConstant())
	{
		if ((height.value.x - midlevel) * scale != 0.0 && !IsBumpOnlyDisplacement(_view))
		{
			_notes.Say(FormatString("the height of @ is the same everywhere; only a texture is converted to a displacement, so the surface is not moved.", Words(node))) iferr_return;
		}
		return maxon::OK;
	}
	if (midlevel != 0.5 && midlevel != 0.0)
	{
		_notes.Say(FormatString("@ has a midlevel of @; the Displacement node centres at 0.5 or 0 (0.5 is taken).", Words(node), midlevel)) iferr_return;
	}
	const maxon::Int made = Add(STD_DISPLACEMENT, node) iferr_return;
	Connect(height, made, "color"_s) iferr_return;
	SetId(made, "dtype"_s, midlevel == 0.0 ? "intensity"_s : "intensitycentered"_s, true) iferr_return;
	const Term out = Out(made, "result", STANDARD_KIND::VECTOR) iferr_return;
	Connect(out, _material, "displacement"_s) iferr_return;
	SetConstant(_material, "displacementheight"_s, STANDARD_PORT::FLOAT, cinema::Vector(ToDocumentUnits(scale))) iferr_return;
	if (_view.GetWire(node, "Midlevel").IsValid() || _view.GetWire(node, "Scale").IsValid())
	{
		_notes.Say(FormatString("the Midlevel and Scale wired into @ are left out; their values are used.", Words(node))) iferr_return;
	}
	if (_view.GetWire(node, "Normal").IsValid() || _view.GetOption(node, "space") != "OBJECT"_s)
	{
		_notes.Say(FormatString("@: only a height in object space is converted.", Words(node))) iferr_return;
	}
	SayDisplacementMethod(_view, "Standard node"_s, _notes) iferr_return;
	return maxon::OK;
}

// The Material node's inputs from a stack: the layers into the Surface (the first on top; the default graph's layer "1" the
// bottom, the others added before it), emission, alpha, normal, transparency.
maxon::Result<void> StandardWriter::WriteStack(const Stack& stack)
{
	iferr_scope;
	const maxon::GraphNode surface = InPort(_material, "bsdflayers"_s) iferr_return;
	if (!surface.IsValid())
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, "the Material node has no Surface"_s);
	maxon::BaseArray<maxon::String> ports;
	const maxon::GraphNode bottom = surface.FindChild(maxon::Id("1")) iferr_return;
	if (stack.layers.GetCount() > 1)
	{
		const maxon::BaseArray<maxon::GraphNode> added = surface.AddPorts(0, stack.layers.GetCount() - (bottom.IsValid() ? 1 : 0)) iferr_return;
		for (const maxon::GraphNode& port : added)
		{
			ports.Append(port.GetId().ToString()) iferr_return;
		}
	}
	if (bottom.IsValid() && !stack.layers.IsEmpty())
	{
		ports.Append(bottom.GetId().ToString()) iferr_return;
	}
	for (maxon::Int i = 0; i < stack.layers.GetCount() && i < ports.GetCount(); ++i)
	{
		const maxon::String port = "bsdflayers/"_s + ports[i];
		const Layer& layer = stack.layers[i];
		const Term out = Out(layer.bsdf, "result", STANDARD_KIND::COLOR) iferr_return;
		Connect(out, _material, port + "/bsdflayer"_s) iferr_return;
		if (!layer.strength.IsConstant() || layer.strength.value.x != 1.0)
		{
			Feed(_material, port + "/strength"_s, STANDARD_PORT::FLOAT, layer.strength) iferr_return;
		}
	}
	if (!stack.emission.IsConstant() || stack.emission.value != cinema::Vector(0.0))
	{
		Feed(_material, "emission"_s, STANDARD_PORT::COLOR, stack.emission) iferr_return;
	}
	if (!stack.alpha.IsConstant() || stack.alpha.value.x < 1.0)
	{
		Feed(_material, "alpha"_s, STANDARD_PORT::FLOAT, stack.alpha) iferr_return;
	}
	if (stack.normal.out.IsValid())
	{
		Connect(stack.normal, _material, "normal"_s) iferr_return;
	}
	if (stack.transparent)
	{
		SetConstant(_material, "enabletransparency"_s, STANDARD_PORT::BOOL, cinema::Vector(1.0)) iferr_return;
		Feed(_material, "transparency"_s, STANDARD_PORT::COLOR, stack.transparency) iferr_return;
		SetConstant(_material, "ior"_s, STANDARD_PORT::FLOAT, cinema::Vector(stack.ior)) iferr_return;
		Feed(_material, "roughness"_s, STANDARD_PORT::FLOAT, stack.roughness) iferr_return;
	}
	return maxon::OK;
}

// ---- The material ----------------------------------------------------------------------------------------------------

maxon::Result<cinema::BaseMaterial*> StandardWriter::Write()
{
	iferr_scope;
	cinema::BaseMaterial* material = cinema::BaseMaterial::Alloc(Mmaterial);
	if (!material)
		return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
	finally
	{
		cinema::BaseMaterial::Free(material);   // on an error or a refusal: nothing half-made reaches a document
	};
	material->SetName(_view.GetName());
	cinema::NodeMaterial* const nodes = static_cast<cinema::NodeMaterial*>(material);
	const maxon::Id space(STD_SPACE);
	// From the space's default graph (its Material node and a diffuse BSDF in the layer "1"): a graph made from nothing renders, but
	// Cinema 4D's material exchange (the viewport, FBX and USD, Cycles Render) reads it as black (measured). The
	// default BSDF is taken out; the layers go into the Material's Surface.
	nodes->CreateDefaultGraph(space) iferr_return;
	_model = nodes->GetGraph(space) iferr_return;
	if (!_model)
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, "the material has no Standard node graph"_s);
	maxon::GraphTransaction transaction = _model.BeginTransaction() iferr_return;
	maxon::BaseArray<maxon::GraphNode> defaults;
	_model.GetViewRoot().GetInnerNodes(maxon::NODE_KIND::NODE, false, [&defaults](const maxon::GraphNode& node) -> maxon::Result<maxon::Bool>
		{
			iferr_scope;
			defaults.Append(node) iferr_return;
			return true;
		}) iferr_return;
	for (const maxon::GraphNode& node : defaults)
	{
		const maxon::IdAndVersion asset = OptOrDefault(node.GetValue<decltype(maxon::nodes::AssetId)>()) iferr_return;
		if (asset.Get<0>() == maxon::Id(STD_MATERIAL) && _material == NOTOK)
		{
			Made output;
			output.node = node;
			output.asset = maxon::String(STD_MATERIAL);
			_made.Append(std::move(output)) iferr_return;
			_material = _made.GetCount() - 1;
		}
		else
		{
			node.Remove() iferr_return;
		}
	}
	if (_material == NOTOK)
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, "the Standard node space's default graph has no Material node"_s);

	const maxon::Int firstLine = _report.lines.GetCount();
	const Stack stack = Shader(_view.surface, 0) iferr_return;
	if (!stack.valid)
	{
		_report.empty = true;
		const maxon::String why = _problem.IsPopulated() ? _problem + "; "_s : maxon::String();
		_notes.Say(FormatString("@nothing that can be converted to a Standard node material reaches the Material Output's Surface; no material was made.", why)) iferr_return;
		_report.nodes = 0;
		_report.wires = 0;
		return nullptr;
	}
	// Every conversion to this space says first that it is a look-alike.
	const maxon::String first = FormatString("Material \"@\": it is converted to a look-alike: the Standard node space has no Principled BSDF; its material is a "
		"stack of BSDF layers.", _view.GetName());
	_report.lines.Insert(firstLine, first) iferr_return;
	WriteStack(stack) iferr_return;
	if (_view.displacement.IsValid())
	{
		Displacement(_view.displacement) iferr_return;
	}

	if (_options.places)
	{
		maxon::BaseArray<ColumnNode> columns;
		for (const Made& made : _made)
		{
			ColumnNode column;
			column.node = made.node;
			column.height = NODE_PLACE_HEADER + NODE_PLACE_PORT * maxon::Float(maxon::ClampValue(made.wired + made.ports / 2 + 1, maxon::Int(2), maxon::Int(14)));
			columns.Append(column) iferr_return;
		}
		PlaceNodesInColumns(columns, _wires, _material) iferr_return;
	}
	transaction.Commit() iferr_return;
	cinema::BaseMaterial* const result = material;
	material = nullptr;
	return result;
}

} // namespace

maxon::Result<void> WriteStandardNodeMaterial(MaterialExporter& exporter, const CyclesGraphView& view, const ConvertFromCyclesOptions& options,
	maxon::BaseArray<cinema::BaseMaterial*>& made, ConvertReport& report)
{
	iferr_scope;
	StandardWriter writer(exporter, view, options, report);
	cinema::BaseMaterial* material = writer.Write() iferr_return;
	if (material)
	{
		iferr (made.Append(material))
		{
			cinema::BaseMaterial::Free(material);
			return err;
		}
	}
	return maxon::OK;
}

} // namespace cyclesrender
