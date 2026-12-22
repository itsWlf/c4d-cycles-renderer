// SPDX-License-Identifier: Apache-2.0
// A material of Cycles nodes written as a Redshift node material (redshift_writer.h). Reading order: the terms (a constant or
// an output of a Redshift node made), making nodes and feeding their ports, the walk over the Cycles graph from the Material
// Output's Surface (Shader: the BSDFs and the shader mixes; Value: everything that gives a colour, a number or a vector), then
// Write. Each rule is the forward translation's read backwards; where it sits there is named (redshift_material.cpp,
// redshift_nodes.cpp), and docs/reference/c4d-sdk.md, "Converting to a Redshift material", has what was measured.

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
#include "redshift_writer.h"

#define RS_NODE "com.redshift3d.redshift4c4d.nodes.core."

namespace cyclesrender
{

static const maxon::Char* const RS_SPACE = "com.redshift3d.redshift4c4d.class.nodespace";
static const maxon::Char* const RS_OUTPUT = "com.redshift3d.redshift4c4d.node.output";
static const maxon::Int MAX_DEPTH = 64;

/// The type a port of a Redshift node holds (the node pages of the Python SDK name them: Float, Int, Bool, Color64,
/// ColorA64, Vector64, Vector2d64).
enum class PORT
{
	FLOAT,
	INT,
	BOOL,
	COLOR,
	COLORA,
	VECTOR,
	VECTOR2D
} MAXON_ENUM_LIST(PORT);

// The writer's own types, in an unnamed namespace: octane_writer.cpp has a Surface of its own, and two classes of one name in one
// namespace break the one-definition rule without a warning (measured there: the linker took one copy constructor for both).
namespace
{

// A value for a port: a constant, or the output of a Redshift node made.
struct Term
{
	maxon::GraphNode out;
	maxon::Int made = NOTOK;
	cinema::Vector value;
	maxon::Bool given = false;    ///< a value, constant or not; false: nothing (what should have given it has no Redshift node)

	maxon::Bool IsConstant() const { return !out.IsValid(); }
	static Term Number(maxon::Float64 x) { Term term; term.value = cinema::Vector(x); term.given = true; return term; }
	static Term Of(const cinema::Vector& v) { Term term; term.value = v; term.given = true; return term; }
};

// A closure as a Redshift material node's output.
struct Surface
{
	maxon::GraphNode out;
	maxon::Int made = NOTOK;
	/// A Standard Material made for this closure alone, its opacity 1 and unwired: a Mix Shader with a Transparent BSDF can
	/// set its opacity instead of blending it (Blender's Mix of Transparent and a BSDF by f is that BSDF with alpha f).
	maxon::Bool opacityFree = false;

	maxon::Bool IsValid() const { return out.IsValid(); }
};

static maxon::Result<maxon::Id> MakeId(const maxon::String& text)
{
	iferr_scope;
	maxon::Id id;
	id.Init(text) iferr_return;
	return id;
}

class RedshiftWriter
{
public:
	RedshiftWriter(MaterialExporter& exporter, const CyclesGraphView& view, const ConvertFromCyclesOptions& options, ConvertReport& report)
		: _exporter(exporter), _view(view), _options(options), _report(report), _notes(view.GetName(), report) { }

	maxon::Result<cinema::BaseMaterial*> Write();

private:
	struct Made
	{
		maxon::GraphNode node;
		maxon::String asset;      ///< the node's asset id; its ports are "<asset>.<port>"
		maxon::Int ports = 0;     ///< values set
		maxon::Int wired = 0;     ///< wires in
	};

	maxon::String Words(maxon::Int node) const { return _view.Words(node); }
	/// A length of the Cycles graph (metres) in the document's units, which Redshift's lengths are in (forward: Coords::Length).
	maxon::Float64 ToDocumentUnits(maxon::Float64 metres) const { return metres / Coords::FromDocument(_exporter.GetDocument()).GetScale(); }
	maxon::Result<maxon::Int> Add(const maxon::Char* name, maxon::Int cyclesNode, const maxon::String& comment = maxon::String());
	maxon::Result<maxon::GraphNode> InPort(maxon::Int made, const maxon::Char* port);
	maxon::Result<Term> Out(maxon::Int made, const maxon::Char* port);
	maxon::Result<void> SetConstant(maxon::Int made, const maxon::Char* port, PORT type, const cinema::Vector& value);
	maxon::Result<void> SetText(maxon::Int made, const maxon::Char* port, const maxon::String& text);
	maxon::Result<void> Connect(const Term& from, maxon::Int made, const maxon::Char* port);
	maxon::Result<void> Feed(maxon::Int made, const maxon::Char* port, PORT type, const Term& term);

	maxon::Result<Term> Input(maxon::Int node, const maxon::Char* input, maxon::Int depth);
	maxon::Result<Term> Value(const NodeOutput& from, maxon::Int depth);
	maxon::Result<Term> MakeValue(const NodeOutput& from, maxon::Int depth);
	maxon::Result<Surface> Shader(const NodeOutput& from, maxon::Int depth);
	maxon::Result<Surface> MakeShader(const NodeOutput& from, maxon::Int depth);

	maxon::Result<Term> Unary(const maxon::Char* name, const Term& x, PORT type, const maxon::Char* out = "out", maxon::Int cyclesNode = NOTOK);
	maxon::Result<Term> Binary(const maxon::Char* name, const Term& a, const Term& b, PORT type, maxon::Int cyclesNode = NOTOK,
		const maxon::Char* first = "input1", const maxon::Char* second = "input2");
	maxon::Result<Term> Scaled(const Term& x, maxon::Float64 a, maxon::Float64 b);
	maxon::Result<Term> ColorMix(const Term& a, const Term& b, const Term& factor, maxon::Int cyclesNode);

	maxon::Result<Surface> Standard(maxon::Int node, maxon::Int depth);
	maxon::Result<Surface> Lobe(maxon::Int node, maxon::Int depth);
	maxon::Result<Surface> MixShader(maxon::Int node, maxon::Int depth);
	maxon::Result<Surface> AddShader(maxon::Int node, maxon::Int depth);

	maxon::Result<Term> Texture(const NodeOutput& from);
	maxon::Result<Term> Ramp(const NodeOutput& from, maxon::Int depth);
	maxon::Result<Term> Mix(const NodeOutput& from, maxon::Int depth);
	maxon::Result<Term> BlendColors(const maxon::String& blend, const Term& a, const Term& b, const Term& factor, maxon::Int node, maxon::Bool& done);
	maxon::Result<Term> MathNode(const NodeOutput& from, maxon::Int depth);
	maxon::Result<Term> VectorMathNode(const NodeOutput& from, maxon::Int depth);
	maxon::Result<Term> ColorNode(const NodeOutput& from, maxon::Int depth, maxon::Bool& handled);
	maxon::Result<Term> BumpNode(const NodeOutput& from, maxon::Int depth, maxon::Bool& handled);
	maxon::Result<Term> Noise(const NodeOutput& from);
	maxon::Result<void> Displacement(const NodeOutput& from);

	MaterialExporter& _exporter;
	const CyclesGraphView& _view;
	const ConvertFromCyclesOptions& _options;
	ConvertReport& _report;
	ConvertNotes _notes;
	maxon::nodes::NodesGraphModelRef _model;
	maxon::BaseArray<Made> _made;
	maxon::BaseArray<ColumnWire> _wires;
	maxon::Int _output = NOTOK;
	maxon::HashMap<maxon::String, Term> _values;
	maxon::HashMap<maxon::String, Surface> _surfaces;
	maxon::HashMap<maxon::String, maxon::String> _reasons;   ///< why an output kept in _values or _surfaces gave nothing
	maxon::HashMap<maxon::Int, maxon::Int> _splitters;   ///< a Separate node -> the splitter made for it
	maxon::String _problem;                              ///< why the last Value or Shader gave nothing; empty: already said
};

// ---- Nodes, ports and terms ------------------------------------------------------------------------------------------

maxon::Result<maxon::Int> RedshiftWriter::Add(const maxon::Char* name, maxon::Int cyclesNode, const maxon::String& comment)
{
	iferr_scope;
	Made made;
	made.asset = maxon::String(RS_NODE) + maxon::String(name);
	const maxon::Id asset = MakeId(made.asset) iferr_return;
	const maxon::Id id = MakeId(FormatString("c@", _made.GetCount())) iferr_return;
	made.node = _model.AddChild(id, asset) iferr_return;
	if (!made.node.IsValid())
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, FormatString("Redshift's node space has no node @", made.asset));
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

// A port by its short name ("base_color"), or a bundle's child ("tex0/path"). Invalid (and said) when the node has none: a
// Redshift of another version may lack it (2024 lacks a few, docs/reference/c4d-sdk.md, "Per Cinema 4D version").
maxon::Result<maxon::GraphNode> RedshiftWriter::InPort(maxon::Int made, const maxon::Char* port)
{
	iferr_scope;
	const maxon::String path(port);
	maxon::String first = path;
	maxon::String rest;
	maxon::Int slash = NOTOK;
	if (path.Find("/"_s, &slash))
	{
		first = path.GetPart(0, slash);
		rest = path.GetPart(slash + 1, path.GetLength() - slash - 1);
	}
	const maxon::GraphNode inputs = _made[made].node.GetInputs() iferr_return;
	const maxon::Id id = MakeId(_made[made].asset + "."_s + first) iferr_return;
	maxon::GraphNode found = inputs.FindChild(id) iferr_return;
	if (found.IsValid() && rest.IsPopulated())
	{
		const maxon::Id child = MakeId(rest) iferr_return;
		found = found.FindChild(child) iferr_return;
	}
	if (!found.IsValid())
	{
		_notes.Say(FormatString("Redshift's @ node has no port \"@\" in this version; that value is left out.", _made[made].asset.GetPart(
			maxon::String(RS_NODE).GetLength(), _made[made].asset.GetLength() - maxon::String(RS_NODE).GetLength()), path)) iferr_return;
	}
	return found;
}

maxon::Result<Term> RedshiftWriter::Out(maxon::Int made, const maxon::Char* port)
{
	iferr_scope;
	const maxon::GraphNode outputs = _made[made].node.GetOutputs() iferr_return;
	const maxon::Id id = MakeId(_made[made].asset + "."_s + maxon::String(port)) iferr_return;
	Term term;
	term.out = outputs.FindChild(id) iferr_return;
	term.made = made;
	term.given = true;
	if (!term.out.IsValid())
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, FormatString("no output @ on @", maxon::String(port), _made[made].asset));
	return term;
}

maxon::Result<void> RedshiftWriter::SetConstant(maxon::Int made, const maxon::Char* port, PORT type, const cinema::Vector& value)
{
	iferr_scope;
	const maxon::GraphNode found = InPort(made, port) iferr_return;
	if (!found.IsValid())
		return maxon::OK;
	switch (type)
	{
		case PORT::FLOAT: found.SetPortValue(maxon::Float(value.x)) iferr_return; break;
		case PORT::INT: found.SetPortValue(maxon::Int(maxon::Floor(value.x + 0.5))) iferr_return; break;
		case PORT::BOOL: found.SetPortValue(maxon::Bool(value.x != 0.0)) iferr_return; break;
		case PORT::COLOR: found.SetPortValue(maxon::Color(value.x, value.y, value.z)) iferr_return; break;
		case PORT::COLORA: found.SetPortValue(maxon::ColorA(value.x, value.y, value.z, 1.0)) iferr_return; break;
		case PORT::VECTOR: found.SetPortValue(maxon::Vector(value.x, value.y, value.z)) iferr_return; break;
		case PORT::VECTOR2D: found.SetPortValue(maxon::Vector2d(value.x, value.y)) iferr_return; break;
	}
	++_made[made].ports;
	return maxon::OK;
}

maxon::Result<void> RedshiftWriter::SetText(maxon::Int made, const maxon::Char* port, const maxon::String& text)
{
	iferr_scope;
	const maxon::GraphNode found = InPort(made, port) iferr_return;
	if (!found.IsValid())
		return maxon::OK;
	found.SetPortValue(text) iferr_return;
	++_made[made].ports;
	return maxon::OK;
}

maxon::Result<void> RedshiftWriter::Connect(const Term& from, maxon::Int made, const maxon::Char* port)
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

maxon::Result<void> RedshiftWriter::Feed(maxon::Int made, const maxon::Char* port, PORT type, const Term& term)
{
	if (term.IsConstant())
		return SetConstant(made, port, type, term.value);
	return Connect(term, made, port);
}

// An input of a Cycles node: what is wired into it, converted; else (or when that has no Redshift node) its own value.
maxon::Result<Term> RedshiftWriter::Input(maxon::Int node, const maxon::Char* input, maxon::Int depth)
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
	const Term constant = kind == 'c' || kind == 'v' ? Term::Of(_view.GetVector(node, input)) : Term::Number(_view.GetFloat(node, input));
	if (!wire.IsValid())
		return constant;
	const Term wired = Value(wire, depth + 1) iferr_return;
	if (wired.given)
		return wired;
	if (_problem.IsPopulated())
	{
		_notes.Say(FormatString("@; the @ input of @ keeps its own value.", _problem, maxon::String(label), Words(node))) iferr_return;
		_problem = maxon::String();
	}
	return constant;
}

maxon::Result<Term> RedshiftWriter::Value(const NodeOutput& from, maxon::Int depth)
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

maxon::Result<Term> RedshiftWriter::Unary(const maxon::Char* name, const Term& x, PORT type, const maxon::Char* out, maxon::Int cyclesNode)
{
	iferr_scope;
	const maxon::Int made = Add(name, cyclesNode) iferr_return;
	Feed(made, "input", type, x) iferr_return;
	return Out(made, out);
}

maxon::Result<Term> RedshiftWriter::Binary(const maxon::Char* name, const Term& a, const Term& b, PORT type, maxon::Int cyclesNode, const maxon::Char* first,
	const maxon::Char* second)
{
	iferr_scope;
	const maxon::Int made = Add(name, cyclesNode) iferr_return;
	Feed(made, first, type, a) iferr_return;
	Feed(made, second, type, b) iferr_return;
	return Out(made, "out");
}

// a x + b of a number: folded for a constant, else Multiply and Add nodes where they change something.
maxon::Result<Term> RedshiftWriter::Scaled(const Term& x, maxon::Float64 a, maxon::Float64 b)
{
	iferr_scope;
	if (x.IsConstant())
		return Term::Number(a * x.value.x + b);
	Term result = x;
	if (a != 1.0)
	{
		result = Binary("rsmathmul", result, Term::Number(a), PORT::FLOAT) iferr_return;
	}
	if (b != 0.0)
	{
		result = Binary("rsmathadd", result, Term::Number(b), PORT::FLOAT) iferr_return;
	}
	return result;
}

// (1 - f) a + f b of colours: Redshift's Color Mix (redshift_nodes.cpp: rscolormix is Blender's Mix of the factor unclamped).
maxon::Result<Term> RedshiftWriter::ColorMix(const Term& a, const Term& b, const Term& factor, maxon::Int cyclesNode)
{
	iferr_scope;
	const maxon::Int made = Add("rscolormix", cyclesNode) iferr_return;
	Feed(made, "input1", PORT::COLORA, a) iferr_return;
	Feed(made, "input2", PORT::COLORA, b) iferr_return;
	Feed(made, "mixamount", PORT::FLOAT, factor) iferr_return;
	return Out(made, "outcolor");
}

// ---- Shaders ---------------------------------------------------------------------------------------------------------

maxon::Result<Surface> RedshiftWriter::Shader(const NodeOutput& from, maxon::Int depth)
{
	iferr_scope;
	_problem = maxon::String();
	if (!from.IsValid())
		return Surface();
	const maxon::String key = FormatString("@|", from.node) + from.socket;
	if (const Surface* const known = _surfaces.FindValue(key))
	{
		if (!known->IsValid())
		{
			if (const maxon::String* const why = _reasons.FindValue(key))
				_problem = *why;
		}
		Surface shared = *known;
		shared.opacityFree = false;   // used twice: not changed for one of its uses
		return shared;
	}
	if (depth > MAX_DEPTH)
	{
		_problem = "the shaders are nested too deeply (or in a loop)"_s;
		return Surface();
	}
	const Surface surface = MakeShader(from, depth) iferr_return;
	if (!surface.IsValid())
	{
		_reasons.Insert(key, _problem) iferr_return;
	}
	_surfaces.Insert(key, surface) iferr_return;
	return surface;
}

maxon::Result<Surface> RedshiftWriter::MakeShader(const NodeOutput& from, maxon::Int depth)
{
	iferr_scope;
	const maxon::Int node = from.node;
	if (_view.Is(node, "ShaderNodeBsdfPrincipled"))
		return Standard(node, depth);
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
	_problem = FormatString("@ has no counterpart in a Redshift material", Words(node));
	return Surface();
}

// The Principled BSDF as the Standard Material: the inverse of redshift_material.cpp, BuildStandardSurface (and of the table in
// docs/reference/c4d-sdk.md, "Redshift Standard Material"). Every input is written, Redshift's defaults being others than Blender's.
maxon::Result<Surface> RedshiftWriter::Standard(maxon::Int node, maxon::Int depth)
{
	iferr_scope;
	const maxon::Int made = Add("standardmaterial", node) iferr_return;
	auto in = [&](const maxon::Char* input) -> maxon::Result<Term> { return Input(node, input, depth); };
	const Term base = in("Base Color") iferr_return;
	Feed(made, "base_color", PORT::COLOR, base) iferr_return;
	SetConstant(made, "base_color_weight", PORT::FLOAT, cinema::Vector(1.0)) iferr_return;
	const Term diffuseRoughness = in("Diffuse Roughness") iferr_return;
	Feed(made, "diffuse_roughness", PORT::FLOAT, diffuseRoughness) iferr_return;
	const Term metallic = in("Metallic") iferr_return;
	Feed(made, "metalness", PORT::FLOAT, metallic) iferr_return;
	// A reflection weight of 1 is the Specular IOR Level 0.5 (forward: x 0.5); above 1 Redshift takes it as it is.
	const Term level = in("Specular IOR Level") iferr_return;
	const Term weight = Scaled(level, 2.0, 0.0) iferr_return;
	Feed(made, "refl_weight", PORT::FLOAT, weight) iferr_return;
	const Term tint = in("Specular Tint") iferr_return;
	Feed(made, "refl_color", PORT::COLOR, tint) iferr_return;
	const Term roughness = in("Roughness") iferr_return;
	Feed(made, "refl_roughness", PORT::FLOAT, roughness) iferr_return;
	SetConstant(made, "refl_isglossiness", PORT::BOOL, cinema::Vector(0.0)) iferr_return;
	const Term ior = in("IOR") iferr_return;
	Feed(made, "refl_ior", PORT::FLOAT, ior) iferr_return;
	const Term anisotropy = in("Anisotropic") iferr_return;
	Feed(made, "refl_aniso", PORT::FLOAT, anisotropy) iferr_return;
	const Term rotation = in("Anisotropic Rotation") iferr_return;
	Feed(made, "refl_aniso_rotation", PORT::FLOAT, rotation) iferr_return;
	// One colour for diffuse, subsurface and transmission in Blender; three in Redshift, each given the base colour.
	const Term transmission = in("Transmission Weight") iferr_return;
	Feed(made, "refr_weight", PORT::FLOAT, transmission) iferr_return;
	Feed(made, "refr_color", PORT::COLOR, base) iferr_return;
	const Term subsurface = in("Subsurface Weight") iferr_return;
	Feed(made, "ms_amount", PORT::FLOAT, subsurface) iferr_return;
	Feed(made, "ms_color", PORT::COLOR, base) iferr_return;
	const Term radius = in("Subsurface Radius") iferr_return;
	Feed(made, "ms_radius", PORT::COLOR, radius) iferr_return;
	// Blender's Scale in metres, Redshift's in the document's units.
	const Term scale = in("Subsurface Scale") iferr_return;
	const Term scaleUnits = Scaled(scale, ToDocumentUnits(1.0), 0.0) iferr_return;
	Feed(made, "ms_radius_scale", PORT::FLOAT, scaleUnits) iferr_return;
	const Term phase = in("Subsurface Anisotropy") iferr_return;
	Feed(made, "ms_phase", PORT::FLOAT, phase) iferr_return;
	const Term sheen = in("Sheen Weight") iferr_return;
	Feed(made, "sheen_weight", PORT::FLOAT, sheen) iferr_return;
	const Term sheenTint = in("Sheen Tint") iferr_return;
	Feed(made, "sheen_color", PORT::COLOR, sheenTint) iferr_return;
	const Term sheenRoughness = in("Sheen Roughness") iferr_return;
	Feed(made, "sheen_roughness", PORT::FLOAT, sheenRoughness) iferr_return;
	const Term film = in("Thin Film Thickness") iferr_return;
	Feed(made, "thinfilm_thickness", PORT::FLOAT, film) iferr_return;
	const Term filmIor = in("Thin Film IOR") iferr_return;
	Feed(made, "thinfilm_ior", PORT::FLOAT, filmIor) iferr_return;
	const Term coat = in("Coat Weight") iferr_return;
	Feed(made, "coat_weight", PORT::FLOAT, coat) iferr_return;
	const Term coatTint = in("Coat Tint") iferr_return;
	Feed(made, "coat_color", PORT::COLOR, coatTint) iferr_return;
	const Term coatRoughness = in("Coat Roughness") iferr_return;
	Feed(made, "coat_roughness", PORT::FLOAT, coatRoughness) iferr_return;
	const Term coatIor = in("Coat IOR") iferr_return;
	Feed(made, "coat_ior", PORT::FLOAT, coatIor) iferr_return;
	const Term emission = in("Emission Strength") iferr_return;
	Feed(made, "emission_weight", PORT::FLOAT, emission) iferr_return;
	const Term emissionColor = in("Emission Color") iferr_return;
	Feed(made, "emission_color", PORT::COLOR, emissionColor) iferr_return;
	// Alpha: Redshift's opacity colour (forward: its mean).
	const Term alpha = in("Alpha") iferr_return;
	Feed(made, "opacity_color", PORT::COLOR, alpha) iferr_return;
	// Normal and Coat Normal through a Bump Map (the forward translation's Bump and Normal Map nodes).
	const NodeOutput normalWire = _view.GetWire(node, "Normal");
	if (normalWire.IsValid())
	{
		const Term normal = Input(node, "Normal", depth) iferr_return;
		if (!normal.IsConstant())
		{
			Connect(normal, made, "bump_input") iferr_return;
		}
	}
	const NodeOutput coatNormalWire = _view.GetWire(node, "Coat Normal");
	if (coatNormalWire.IsValid())
	{
		const Term coatNormal = Input(node, "Coat Normal", depth) iferr_return;
		if (!coatNormal.IsConstant())
		{
			Connect(coatNormal, made, "coat_bump_input") iferr_return;
		}
	}
	if (_view.GetFloat(node, "Thin Wall") != 0.0 || _view.GetWire(node, "Thin Wall").IsValid())
	{
		SetConstant(made, "refr_thin_walled", PORT::BOOL, cinema::Vector(1.0)) iferr_return;
	}
	// Single scattering GGX: Redshift's multiple scattering compensation off.
	if (_view.GetOption(node, "distribution") == "GGX"_s)
	{
		SetConstant(made, "refl_enablemultiscattercomp", PORT::BOOL, cinema::Vector(0.0)) iferr_return;
	}

	// What the Standard Material has no word for.
	maxon::String left;
	auto leftOut = [&left](const maxon::Char* what) { left += (left.IsPopulated() ? ", "_s : maxon::String()) + maxon::String(what); };
	if (_view.GetWire(node, "Tangent").IsValid())
		leftOut("Tangent");
	if (maxon::Abs(_view.GetFloat(node, "Subsurface IOR") - 1.4) > 1e-4 || _view.GetWire(node, "Subsurface IOR").IsValid())
		leftOut("Subsurface IOR");
	if (_view.GetFloat(node, "Transmission Dispersion Scale") != 0.0 || _view.GetWire(node, "Transmission Dispersion Scale").IsValid())
		leftOut("Transmission Dispersion");
	const maxon::String method = _view.GetOption(node, "subsurface_method");
	if (method != "RANDOM_WALK"_s && (subsurface.value.x > 0.0 || !subsurface.IsConstant()))
		leftOut("the subsurface method (Redshift's is Random Walk)");
	if (left.IsPopulated())
	{
		_notes.Say(FormatString("the Principled BSDF's @ @ no counterpart in Redshift's Standard Material; left out.", left, left.Find(", "_s, nullptr) ? "have"_s : "has"_s)) iferr_return;
	}
	Surface surface;
	const Term out = Out(made, "outcolor") iferr_return;
	surface.out = out.out;
	surface.made = made;
	surface.opacityFree = alpha.IsConstant() && alpha.value.x >= 1.0;
	return surface;
}

// The plain BSDFs, Emission and Transparent as a Standard Material with that lobe alone.
maxon::Result<Surface> RedshiftWriter::Lobe(maxon::Int node, maxon::Int depth)
{
	iferr_scope;
	const maxon::Int made = Add("standardmaterial", node) iferr_return;
	auto in = [&](const maxon::Char* input) -> maxon::Result<Term> { return Input(node, input, depth); };
	const Term black = Term::Of(cinema::Vector(0.0));
	const Term zero = Term::Number(0.0);
	const Term one = Term::Number(1.0);
	maxon::Bool opacityFree = true;
	// Every lobe off first, then the one wanted.
	SetConstant(made, "base_color_weight", PORT::FLOAT, cinema::Vector(1.0)) iferr_return;
	Feed(made, "base_color", PORT::COLOR, black) iferr_return;
	Feed(made, "refl_weight", PORT::FLOAT, zero) iferr_return;
	Feed(made, "refl_roughness", PORT::FLOAT, zero) iferr_return;
	if (_view.Is(node, "ShaderNodeBsdfDiffuse") || _view.Is(node, "ShaderNodeBsdfTranslucent"))
	{
		const Term color = in("Color") iferr_return;
		Feed(made, "base_color", PORT::COLOR, color) iferr_return;
		if (_view.Is(node, "ShaderNodeBsdfDiffuse"))
		{
			const Term roughness = in("Roughness") iferr_return;
			Feed(made, "diffuse_roughness", PORT::FLOAT, roughness) iferr_return;
		}
		else
		{
			_notes.Say(FormatString("@ is converted as a diffuse surface: Redshift's Standard Material lets no diffuse light through.", Words(node))) iferr_return;
		}
	}
	else if (_view.Is(node, "ShaderNodeBsdfAnisotropic") || _view.Is(node, "ShaderNodeBsdfMetallic"))
	{
		// A reflection of that colour at every angle: a metal of it.
		const maxon::Bool metallic = _view.Is(node, "ShaderNodeBsdfMetallic");
		const Term color = in(metallic ? "Base Color" : "Color") iferr_return;
		Feed(made, "base_color", PORT::COLOR, color) iferr_return;
		Feed(made, "metalness", PORT::FLOAT, one) iferr_return;
		Feed(made, "refl_weight", PORT::FLOAT, one) iferr_return;
		const Term roughness = in("Roughness") iferr_return;
		Feed(made, "refl_roughness", PORT::FLOAT, roughness) iferr_return;
		const Term anisotropy = in("Anisotropy") iferr_return;
		Feed(made, "refl_aniso", PORT::FLOAT, anisotropy) iferr_return;
		const Term rotation = in("Rotation") iferr_return;
		Feed(made, "refl_aniso_rotation", PORT::FLOAT, rotation) iferr_return;
		if (metallic)
		{
			const Term edge = in("Edge Tint") iferr_return;
			Feed(made, "refl_color", PORT::COLOR, edge) iferr_return;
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
		// The Glass BSDF tints by its colour at every crossing of its surface, the Principled BSDF by the square root of its base colour
		// (docs/reference/c4d-sdk.md, "Converting to an Octane material"); the transmission colour is a Principled base colour (forward:
		// BuildStandardSurface), so it is the colour squared.
		const Term color = in("Color") iferr_return;
		Feed(made, "base_color", PORT::COLOR, color) iferr_return;
		Term squared = color;
		if (color.IsConstant())
		{
			squared.value = cinema::Vector(color.value.x * color.value.x, color.value.y * color.value.y, color.value.z * color.value.z);
		}
		else
		{
			squared = Binary("rsmathmulvector", color, color, PORT::VECTOR) iferr_return;
		}
		Feed(made, "refr_color", PORT::COLOR, squared) iferr_return;
		Feed(made, "refr_weight", PORT::FLOAT, one) iferr_return;
		Feed(made, "refl_weight", PORT::FLOAT, one) iferr_return;
		const Term roughness = in("Roughness") iferr_return;
		Feed(made, "refl_roughness", PORT::FLOAT, roughness) iferr_return;
		const Term ior = in("IOR") iferr_return;
		Feed(made, "refl_ior", PORT::FLOAT, ior) iferr_return;
		// The Glass BSDF's colour tints its reflection too (the Standard Material's stays white otherwise).
		Feed(made, "refl_color", PORT::COLOR, color) iferr_return;
		if (_view.Is(node, "ShaderNodeBsdfRefraction"))
		{
			_notes.Say(FormatString("@ is converted as glass: Redshift's Standard Material reflects where it refracts.", Words(node))) iferr_return;
		}
	}
	else if (_view.Is(node, "ShaderNodeBsdfSheen"))
	{
		const Term color = in("Color") iferr_return;
		Feed(made, "sheen_weight", PORT::FLOAT, one) iferr_return;
		Feed(made, "sheen_color", PORT::COLOR, color) iferr_return;
		const Term roughness = in("Roughness") iferr_return;
		Feed(made, "sheen_roughness", PORT::FLOAT, roughness) iferr_return;
	}
	else if (_view.Is(node, "ShaderNodeEmission"))
	{
		const Term color = in("Color") iferr_return;
		Feed(made, "emission_color", PORT::COLOR, color) iferr_return;
		const Term strength = in("Strength") iferr_return;
		Feed(made, "emission_weight", PORT::FLOAT, strength) iferr_return;
	}
	else
	{
		// Transparent: as much opacity as the colour lets nothing through (Redshift's opacity is a colour).
		const Term color = in("Color") iferr_return;
		if (color.IsConstant())
		{
			Feed(made, "opacity_color", PORT::COLOR, Term::Of(cinema::Vector(1.0) - color.value)) iferr_return;
		}
		else
		{
			const Term inverse = Unary("rsmathinvcolor", color, PORT::COLORA, "outcolor") iferr_return;
			Connect(inverse, made, "opacity_color") iferr_return;
		}
		opacityFree = false;
	}

	// The thin film and single scattering GGX as the Principled BSDF's (Standard); what is left has no port.
	auto used = [&](const maxon::Char* input) { return _view.GetWire(node, input).IsValid() || maxon::Abs(_view.GetFloat(node, input)) > 1e-6; };
	if (used("Thin Film Thickness"))
	{
		const Term film = in("Thin Film Thickness") iferr_return;
		Feed(made, "thinfilm_thickness", PORT::FLOAT, film) iferr_return;
		const Term filmIor = in("Thin Film IOR") iferr_return;
		Feed(made, "thinfilm_ior", PORT::FLOAT, filmIor) iferr_return;
	}
	maxon::String left;
	auto leftOut = [&left](const maxon::Char* what) { left += (left.IsPopulated() ? ", "_s : maxon::String()) + maxon::String(what); };
	const maxon::Bool glass = _view.Is(node, "ShaderNodeBsdfGlass");
	const maxon::String distribution = _view.GetOption(node, "distribution");
	if (glass || _view.Is(node, "ShaderNodeBsdfAnisotropic") || _view.Is(node, "ShaderNodeBsdfMetallic"))
	{
		if (distribution == "GGX"_s)
		{
			SetConstant(made, "refl_enablemultiscattercomp", PORT::BOOL, cinema::Vector(0.0)) iferr_return;
		}
		else if (distribution != "MULTI_GGX"_s)
		{
			leftOut("Distribution");
		}
	}
	else if (_view.Is(node, "ShaderNodeBsdfSheen") && distribution == "ASHIKHMIN"_s)
	{
		leftOut("Distribution");
	}
	if (glass && used("Anisotropy"))
		leftOut("Anisotropy");
	if (_view.GetWire(node, "Tangent").IsValid())
		leftOut("Tangent");
	if (left.IsPopulated())
	{
		_notes.Say(FormatString("the @ of @ @ no counterpart in Redshift's Standard Material; left out.", left, Words(node), left.Find(", "_s, nullptr) ? "have"_s : "has"_s)) iferr_return;
	}
	if (_view.GetWire(node, "Normal").IsValid())
	{
		const Term normal = Input(node, "Normal", depth) iferr_return;
		if (!normal.IsConstant())
		{
			Connect(normal, made, "bump_input") iferr_return;
		}
	}
	Surface surface;
	const Term out = Out(made, "outcolor") iferr_return;
	surface.out = out.out;
	surface.made = made;
	surface.opacityFree = opacityFree;
	return surface;
}

maxon::Result<Surface> RedshiftWriter::MixShader(maxon::Int node, maxon::Int depth)
{
	iferr_scope;
	const NodeOutput first = _view.GetWireAt(node, 1);
	const NodeOutput second = _view.GetWireAt(node, 2);
	if (IsGlassShadowMix(_view, node))
		return Shader(first, depth + 1);
	const Term factor = Input(node, "Fac", depth) iferr_return;

	// Transparent and a surface: the surface's own opacity (a material converted from one with alpha), where the surface is a
	// Standard Material made for this alone.
	const maxon::Bool clearFirst = IsClearTransparent(_view, first);
	const maxon::Bool clearSecond = IsClearTransparent(_view, second);
	if (clearFirst != clearSecond)
	{
		const NodeOutput other = clearFirst ? second : first;
		if (other.IsValid() && _view.CountConsumers(other) == 1)
		{
			const Surface surface = Shader(other, depth + 1) iferr_return;
			if (surface.IsValid() && surface.opacityFree)
			{
				// Opacity f where the transparent side is the first, 1 - f where it is the second.
				Term opacity = factor;
				if (clearSecond)
				{
					if (factor.IsConstant())
					{
						opacity = Term::Number(1.0 - maxon::Clamp01(factor.value.x));
					}
					else
					{
						opacity = Unary("rsmathinv", factor, PORT::FLOAT) iferr_return;
					}
				}
				else if (factor.IsConstant())
				{
					opacity = Term::Number(maxon::Clamp01(factor.value.x));
				}
				Feed(surface.made, "opacity_color", PORT::COLOR, opacity) iferr_return;
				Surface result = surface;
				result.opacityFree = false;
				return result;
			}
		}
	}

	// A Material Blender: the first shader at the base, the second over it by the factor (forward: BuildMaterialBlender, the blend
	// colour's mean as the Mix Shader's factor).
	const Surface a = Shader(first, depth + 1) iferr_return;
	if (!a.IsValid() && first.IsValid() && _problem.IsPopulated())
	{
		_notes.Say(FormatString("@; the Mix Shader's first shader is left empty.", _problem)) iferr_return;
		_problem = maxon::String();
	}
	const Surface b = Shader(second, depth + 1) iferr_return;
	if (!b.IsValid() && second.IsValid() && _problem.IsPopulated())
	{
		_notes.Say(FormatString("@; the Mix Shader's second shader is left empty.", _problem)) iferr_return;
		_problem = maxon::String();
	}
	if (!a.IsValid() && !b.IsValid())
	{
		_problem = FormatString("@ mixes nothing Redshift can hold", Words(node));
		return Surface();
	}
	const maxon::Int made = Add("materialblender", node) iferr_return;
	if (a.IsValid())
	{
		Term term;
		term.out = a.out;
		term.made = a.made;
		Connect(term, made, "basecolor") iferr_return;
	}
	if (b.IsValid())
	{
		Term term;
		term.out = b.out;
		term.made = b.made;
		Connect(term, made, "layercolor1") iferr_return;
	}
	Term blend = factor;
	if (factor.IsConstant())
		blend = Term::Of(cinema::Vector(maxon::Clamp01(factor.value.x)));
	Feed(made, "blendcolor1", PORT::COLOR, blend) iferr_return;
	SetConstant(made, "additivemode1", PORT::BOOL, cinema::Vector(0.0)) iferr_return;
	Surface surface;
	const Term out = Out(made, "out") iferr_return;
	surface.out = out.out;
	surface.made = made;
	return surface;
}

// Add Shader: a Material Blender's additive layer of white (forward: "blender_additive", measured).
maxon::Result<Surface> RedshiftWriter::AddShader(maxon::Int node, maxon::Int depth)
{
	iferr_scope;
	const NodeOutput first = _view.GetWireAt(node, 0);
	const NodeOutput second = _view.GetWireAt(node, 1);
	const Surface a = Shader(first, depth + 1) iferr_return;
	if (!a.IsValid() && first.IsValid() && _problem.IsPopulated())
	{
		_notes.Say(FormatString("@; the Add Shader's first shader is left empty.", _problem)) iferr_return;
		_problem = maxon::String();
	}
	const Surface b = Shader(second, depth + 1) iferr_return;
	if (!b.IsValid() && second.IsValid() && _problem.IsPopulated())
	{
		_notes.Say(FormatString("@; the Add Shader's second shader is left empty.", _problem)) iferr_return;
		_problem = maxon::String();
	}
	if (!a.IsValid() || !b.IsValid())
	{
		// One shader added to nothing is that shader.
		if (a.IsValid() || b.IsValid())
			return a.IsValid() ? a : b;
		_problem = FormatString("@ adds nothing Redshift can hold", Words(node));
		return Surface();
	}
	const maxon::Int made = Add("materialblender", node) iferr_return;
	Term base;
	base.out = a.out;
	base.made = a.made;
	Connect(base, made, "basecolor") iferr_return;
	Term layer;
	layer.out = b.out;
	layer.made = b.made;
	Connect(layer, made, "layercolor1") iferr_return;
	SetConstant(made, "blendcolor1", PORT::COLOR, cinema::Vector(1.0)) iferr_return;
	SetConstant(made, "additivemode1", PORT::BOOL, cinema::Vector(1.0)) iferr_return;
	Surface surface;
	const Term out = Out(made, "out") iferr_return;
	surface.out = out.out;
	surface.made = made;
	return surface;
}

// ---- Values ----------------------------------------------------------------------------------------------------------

maxon::Result<Term> RedshiftWriter::MakeValue(const NodeOutput& from, maxon::Int depth)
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
		const maxon::Int made = Add("rscolorconstant", node) iferr_return;
		SetConstant(made, "color", PORT::COLORA, _view.GetOutputValue(node, "Color")) iferr_return;
		return Out(made, "outcolor");
	}
	if (_view.Is(node, "ShaderNodeValue"))
	{
		const maxon::Int made = Add("rsscalarconstant", node) iferr_return;
		SetConstant(made, "val", PORT::FLOAT, _view.GetOutputValue(node, "Value")) iferr_return;
		return Out(made, "out");
	}
	maxon::Bool handled = false;
	Term term = ColorNode(from, depth, handled) iferr_return;
	if (handled)
		return term;
	term = BumpNode(from, depth, handled) iferr_return;
	if (handled)
		return term;
	_problem = FormatString("@ has no Redshift node", Words(node));
	return Term();
}

// The Image Texture as the Texture node: its file (an Asset Browser file by its URL, a file of the session through the keeper),
// its colour space, and its placement in the node's own scale, offset and rotation (forward: RedshiftNodes::TextureSampler).
maxon::Result<Term> RedshiftWriter::Texture(const NodeOutput& from)
{
	iferr_scope;
	const maxon::Int node = from.node;
	if (from.socket == "Alpha"_s)
	{
		_problem = FormatString("the Alpha output of @ has no Redshift counterpart (the Texture node has a colour output only)", Words(node));
		return Term();
	}
	const ImageInfo* const image = _view.GetImage(node);
	if (!image)
	{
		_problem = FormatString("@ names no file", Words(node));
		return Term();
	}
	const maxon::Int made = Add("texturesampler", node) iferr_return;
	const maxon::String file = cinema::Filename(image->path).GetFileString();

	// The file.
	maxon::Url url;
	if (image->origin == ImageInfo::ORIGIN::ASSET)
	{
		url = image->source;   // Redshift reads an Asset Browser file by its URL (docs/reference/c4d-sdk.md, "A file of the Asset Browser")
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
				_notes.Say(FormatString("the picture \"@\" is a file of this session, deleted when the document is closed; the Redshift material names it all the same.",
					file)) iferr_return;
			}
		}
		url = MakeImageUrl(_exporter.GetDocument(), path) iferr_return;
	}
	const maxon::GraphNode pathPort = InPort(made, "tex0/path") iferr_return;
	if (pathPort.IsValid())
	{
		pathPort.SetPortValue(url) iferr_return;
		++_made[made].ports;
	}

	// The colour space: Non-Color as RAW; what "Color" gives for the file as sRGB or Redshift's own choice
	// (it reads a float file as linear); a named space Redshift's forward reading knows nothing of is said.
	const maxon::Char* const asColor = _exporter.GetFileColorSpace(image->path);
	maxon::String space;
	if (image->colorspace == "Non-Color"_s)
	{
		space = "RS_INPUT_COLORSPACE_RAW"_s;
	}
	else if (image->colorspace == "sRGB"_s)
	{
		space = "RS_INPUT_COLORSPACE_SRGB"_s;
	}
	else if (!asColor || image->colorspace != maxon::String(asColor))
	{
		_notes.Say(FormatString("@ reads \"@\" in the colour space \"@\", which Redshift's Texture node is not given here; Redshift reads the file in the space it "
			"chooses for it.", Words(node), file, image->colorspace)) iferr_return;
	}
	if (space.IsPopulated())
	{
		SetText(made, "tex0/colorspace", space) iferr_return;
	}

	// Where it is looked up: Redshift turns about the middle, adds the offset and multiplies by the scale (c4d-sdk.md, "A texture tag on
	// a Redshift material"): (R (uv - c) + c + o) s. From Blender's M uv + t: s and R from M = diag(s) R, o = t / s - (c - R c).
	const UvPlacement placement = ReadUvPlacement(_view, _view.GetWire(node, "Vector")) iferr_return;
	if (!placement.known)
	{
		_notes.Say(FormatString("@: @, which a Redshift Texture node cannot do; it is looked up on the UV map.", Words(node), placement.problem)) iferr_return;
	}
	else if (!placement.IsIdentity())
	{
		const maxon::Float64 sy = maxon::Sqrt(placement.m[1][0] * placement.m[1][0] + placement.m[1][1] * placement.m[1][1]);
		const maxon::Float64 angle = maxon::ATan2(placement.m[1][0], placement.m[1][1]);
		const maxon::Float64 c = maxon::Cos(angle);
		const maxon::Float64 s = maxon::Sin(angle);
		const maxon::Float64 sx = placement.m[0][0] * c - placement.m[0][1] * s;
		const maxon::Float64 residual = maxon::Abs(placement.m[0][0] - sx * c) + maxon::Abs(placement.m[0][1] + sx * s);
		if (sy == 0.0 || sx == 0.0 || residual > 1e-6)
		{
			_notes.Say(FormatString("@ is turned and scaled unequally, which a Redshift Texture node cannot do; it is looked up on the UV map.", Words(node))) iferr_return;
		}
		else
		{
			const maxon::Float64 cx = 0.5 - (0.5 * c - 0.5 * s);
			const maxon::Float64 cy = 0.5 - (0.5 * s + 0.5 * c);
			const cinema::Vector offset(placement.t[0] / sx - cx, placement.t[1] / sy - cy, 0.0);
			SetConstant(made, "scale", PORT::VECTOR2D, cinema::Vector(sx, sy, 0.0)) iferr_return;
			SetConstant(made, "offset", PORT::VECTOR2D, offset) iferr_return;
			if (angle != 0.0)
			{
				// Degrees in 0..360, the port's range.
				maxon::Float64 degrees = angle * 180.0 / maxon::PI;
				degrees -= 360.0 * maxon::Floor(degrees / 360.0);
				SetConstant(made, "rotate", PORT::FLOAT, cinema::Vector(degrees)) iferr_return;
			}
		}
	}
	if (placement.uvMap.IsPopulated())
	{
		_notes.Say(FormatString("@ is looked up on the UV map \"@\"; the Redshift material uses the object's first UV map.", Words(node), placement.uvMap)) iferr_return;
	}
	const maxon::String extension = _view.GetOption(node, "extension");
	if (extension != "REPEAT"_s)
	{
		_notes.Say(FormatString("@ extends its picture by \"@\"; the Redshift Texture node repeats it (its wrap settings are not converted).", Words(node), extension)) iferr_return;
	}
	if (_view.GetOption(node, "projection") != "FLAT"_s)
	{
		_notes.Say(FormatString("@ projects its picture \"@\"; the Redshift Texture node looks it up on the UV map.", Words(node), _view.GetOption(node, "projection"))) iferr_return;
	}
	if (_view.GetOption(node, "interpolation") == "Closest"_s)
	{
		_notes.Say(FormatString("@ shows its pixels unfiltered (Closest); the Redshift Texture node filters them.", Words(node))) iferr_return;
	}
	return Out(made, "outcolor");
}

// The Color Ramp as Redshift's Ramp on its alternative input (forward: RampPosition, Gradient).
maxon::Result<Term> RedshiftWriter::Ramp(const NodeOutput& from, maxon::Int depth)
{
	iferr_scope;
	const maxon::Int node = from.node;
	if (from.socket == "Alpha"_s)
	{
		_problem = FormatString("the Alpha output of @ has no Redshift counterpart (the Ramp has a colour output only)", Words(node));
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
	const maxon::Int made = Add("rsramp", node) iferr_return;
	const Term fac = Input(node, "Fac", depth) iferr_return;
	SetConstant(made, "inputsource", PORT::INT, cinema::Vector(1.0)) iferr_return;
	Feed(made, "input", PORT::FLOAT, fac) iferr_return;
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
		_notes.Say(FormatString("@ interpolates as \"@\"; the Redshift Ramp's cubic knots are a look-alike of it.", Words(node), interpolation)) iferr_return;
	}
	maxon::Bool alpha = false;
	for (const CyclesGraphView::Stop& stop : stops)
		alpha = alpha || stop.alpha != 1.0;
	if (alpha)
	{
		_notes.Say(FormatString("the alpha of the stops of @ is left out (the Redshift Ramp's knots are colours).", Words(node))) iferr_return;
	}
	// The knots: the ramp holds two; more are added (a variadic port, AddPorts).
	const maxon::GraphNode ramp = InPort(made, "ramp") iferr_return;
	if (!ramp.IsValid())
		return Out(made, "outcolor");
	maxon::BaseArray<maxon::GraphNode> knots;
	for (const maxon::Char* id : { "_0", "_1" })
	{
		const maxon::GraphNode child = ramp.FindChild(maxon::Id(id)) iferr_return;
		if (child.IsValid())
		{
			knots.Append(child) iferr_return;
		}
	}
	if (stops.GetCount() > knots.GetCount())
	{
		const maxon::BaseArray<maxon::GraphNode> added = ramp.AddPorts(knots.GetCount(), stops.GetCount() - knots.GetCount()) iferr_return;
		for (const maxon::GraphNode& child : added)
		{
			knots.Append(child) iferr_return;
		}
	}
	maxon::InternedId kind;
	kind.Init(knot) iferr_return;
	for (maxon::Int i = 0; i < knots.GetCount(); ++i)
	{
		// More knots than stops (one stop): the last stop again.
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
			color.SetPortValue(maxon::Color(stop.color.x, stop.color.y, stop.color.z)) iferr_return;
		}
		if (interp.IsValid())
		{
			interp.SetPortValue(kind) iferr_return;
		}
		_made[made].ports += 3;
	}
	return Out(made, "outcolor");
}

// The colour of blend mode @p blend of a over b by the factor, as Blender's ramp_blend computes it, where Redshift's maths say it
// exactly; @p done false for a mode that is not (the caller mixes then).
maxon::Result<Term> RedshiftWriter::BlendColors(const maxon::String& blend, const Term& a, const Term& b, const Term& factor, maxon::Int node, maxon::Bool& done)
{
	iferr_scope;
	done = true;
	Term op;
	if (blend == "MULTIPLY"_s)
	{
		op = Binary("rsmathmulvector", a, b, PORT::VECTOR) iferr_return;
	}
	else if (blend == "ADD"_s)
	{
		op = Binary("rsmathaddvector", a, b, PORT::VECTOR) iferr_return;
	}
	else if (blend == "SUBTRACT"_s)
	{
		op = Binary("rsmathsubvector", a, b, PORT::VECTOR) iferr_return;
	}
	else if (blend == "DIVIDE"_s)
	{
		op = Binary("rsmathdivvector", a, b, PORT::VECTOR) iferr_return;
	}
	else if (blend == "DARKEN"_s)
	{
		op = Binary("rsmathminvector", a, b, PORT::VECTOR) iferr_return;
	}
	else if (blend == "DIFFERENCE"_s)
	{
		const Term difference = Binary("rsmathsubvector", a, b, PORT::VECTOR) iferr_return;
		op = Unary("rsmathabsvector", difference, PORT::VECTOR) iferr_return;
	}
	else if (blend == "SCREEN"_s)
	{
		// 1 - (1 - a)(1 - b)
		const Term ia = Binary("rsmathsubvector", Term::Of(cinema::Vector(1.0)), a, PORT::VECTOR) iferr_return;
		const Term ib = Binary("rsmathsubvector", Term::Of(cinema::Vector(1.0)), b, PORT::VECTOR) iferr_return;
		const Term product = Binary("rsmathmulvector", ia, ib, PORT::VECTOR) iferr_return;
		op = Binary("rsmathsubvector", Term::Of(cinema::Vector(1.0)), product, PORT::VECTOR) iferr_return;
	}
	else if (blend == "LIGHTEN"_s)
	{
		op = Binary("rsmathmaxvector", a, b, PORT::VECTOR) iferr_return;
	}
	else
	{
		done = false;
		return Term();
	}
	if (factor.IsConstant() && factor.value.x == 1.0)
		return op;
	return ColorMix(a, op, factor, node);
}

// The Mix node (forward: rsmathmix, rsmathmixvector, rscolormix are Blender's Mix of an unclamped factor; Color Layer's modes).
maxon::Result<Term> RedshiftWriter::Mix(const NodeOutput& from, maxon::Int depth)
{
	iferr_scope;
	const maxon::Int node = from.node;
	const maxon::String type = _view.GetOption(node, "data_type");
	if (type == "ROTATION"_s)
	{
		_problem = FormatString("@ mixes rotations, which Redshift has no node for", Words(node));
		return Term();
	}
	if (type == "VECTOR"_s && _view.GetOption(node, "factor_mode") == "NON_UNIFORM"_s)
	{
		_notes.Say(FormatString("@ mixes by a factor per axis; the Redshift Mix takes the first axis's.", Words(node))) iferr_return;
	}
	Term factor = Input(node, type == "VECTOR"_s && _view.GetOption(node, "factor_mode") == "NON_UNIFORM"_s ? "Factor_Vector" : "Factor_Float", depth) iferr_return;
	if (_view.GetSwitch(node, "clamp_factor"))
	{
		// Redshift does not clamp the factor (measured): held here.
		if (factor.IsConstant())
		{
			factor = Term::Number(maxon::Clamp01(factor.value.x));
		}
		else
		{
			factor = Unary("rsmathsaturate", factor, PORT::FLOAT) iferr_return;
		}
	}
	const maxon::Bool clampResult = _view.GetSwitch(node, "clamp_result");
	if (type == "FLOAT"_s)
	{
		const Term a = Input(node, "A_Float", depth) iferr_return;
		const Term b = Input(node, "B_Float", depth) iferr_return;
		const maxon::Int made = Add("rsmathmix", node) iferr_return;
		Feed(made, "input1", PORT::FLOAT, a) iferr_return;
		Feed(made, "input2", PORT::FLOAT, b) iferr_return;
		Feed(made, "mixamount", PORT::FLOAT, factor) iferr_return;
		Term result = Out(made, "out") iferr_return;
		if (clampResult)
		{
			result = Unary("rsmathsaturate", result, PORT::FLOAT) iferr_return;
		}
		return result;
	}
	if (type == "VECTOR"_s)
	{
		const Term a = Input(node, "A_Vector", depth) iferr_return;
		const Term b = Input(node, "B_Vector", depth) iferr_return;
		const maxon::Int made = Add("rsmathmixvector", node) iferr_return;
		Feed(made, "input1", PORT::VECTOR, a) iferr_return;
		Feed(made, "input2", PORT::VECTOR, b) iferr_return;
		Feed(made, "mixamount", PORT::VECTOR, factor.IsConstant() ? Term::Of(cinema::Vector(factor.value.x)) : factor) iferr_return;
		Term result = Out(made, "out") iferr_return;
		if (clampResult)
		{
			result = Unary("rsmathsaturatevector", result, PORT::VECTOR) iferr_return;
		}
		return result;
	}
	const Term a = Input(node, "A_Color", depth) iferr_return;
	const Term b = Input(node, "B_Color", depth) iferr_return;
	const maxon::String blend = _view.GetOption(node, "blend_type");
	Term result;
	if (blend == "MIX"_s)
	{
		result = ColorMix(a, b, factor, node) iferr_return;
	}
	else
	{
		maxon::Bool done = false;
		result = BlendColors(blend, a, b, factor, node, done) iferr_return;
		if (!done)
		{
			_notes.Say(FormatString("@ blends by \"@\", which Redshift has no node for here; it mixes the two instead.", Words(node), blend)) iferr_return;
			result = ColorMix(a, b, factor, node) iferr_return;
		}
	}
	if (clampResult)
	{
		result = Unary("rsmathsaturatecolor", result, PORT::COLORA, "outcolor") iferr_return;
	}
	return result;
}

// The Math node as Redshift's scalar maths nodes (forward: the table MATH of redshift_nodes.cpp, and MoreMath).
maxon::Result<Term> RedshiftWriter::MathNode(const NodeOutput& from, maxon::Int depth)
{
	iferr_scope;
	const maxon::Int node = from.node;
	const maxon::String op = _view.GetOption(node, "operation");
	struct Pair
	{
		const maxon::Char* operation;
		const maxon::Char* name;
		const maxon::Char* first;
		const maxon::Char* second;
	};
	static const Pair PAIRS[] = {
		{ "ADD", "rsmathadd", "input1", "input2" }, { "SUBTRACT", "rsmathsub", "input1", "input2" }, { "MULTIPLY", "rsmathmul", "input1", "input2" },
		{ "DIVIDE", "rsmathdiv", "input1", "input2" }, { "MINIMUM", "rsmathmin", "input1", "input2" }, { "MAXIMUM", "rsmathmax", "input1", "input2" },
		{ "POWER", "rsmathpow", "base", "exponent" }, { "MODULO", "rsmathmod", "input", "divisor" }, { "LOGARITHM", "rsmathlog", "input", "base" },
		{ "ARCTAN2", "rsmathatan2", "x", "y" } };
	static const Pair SINGLES[] = {
		{ "ABSOLUTE", "rsmathabs", nullptr, nullptr }, { "FLOOR", "rsmathfloor", nullptr, nullptr }, { "FRACT", "rsmathfrac", nullptr, nullptr },
		{ "SQRT", "rsmathsqrt", nullptr, nullptr }, { "EXPONENT", "rsmathexp", nullptr, nullptr }, { "SIGN", "rsmathsign", nullptr, nullptr },
		{ "SINE", "rsmathsin", nullptr, nullptr }, { "COSINE", "rsmathcos", nullptr, nullptr }, { "TANGENT", "rsmathtan", nullptr, nullptr },
		{ "ARCSINE", "rsmathasin", nullptr, nullptr }, { "ARCCOSINE", "rsmathacos", nullptr, nullptr }, { "ARCTANGENT", "rsmathatan", nullptr, nullptr } };
	// Refused before its inputs are converted, whose nodes would stand in the material unconnected.
	maxon::Bool known = false;
	for (const Pair& pair : PAIRS)
		known = known || op == maxon::String(pair.operation);
	for (const Pair& single : SINGLES)
		known = known || op == maxon::String(single.operation);
	for (const maxon::Char* composed : { "MULTIPLY_ADD", "RADIANS", "DEGREES", "INVERSE_SQRT", "LESS_THAN", "GREATER_THAN", "CEIL", "ROUND" })
		known = known || op == maxon::String(composed);
	if (!known)
	{
		_problem = FormatString("@ (@) has no Redshift node", Words(node), op);
		return Term();
	}
	const Term a = Input(node, "Value", depth) iferr_return;
	const Term b = Input(node, "Value_001", depth) iferr_return;
	Term result;
	maxon::Bool done = false;
	for (const Pair& pair : PAIRS)
	{
		if (op != maxon::String(pair.operation))
			continue;
		result = Binary(pair.name, a, b, PORT::FLOAT, node, pair.first, pair.second) iferr_return;
		done = true;
	}
	for (const Pair& single : SINGLES)
	{
		if (done || op != maxon::String(single.operation))
			continue;
		const maxon::Int made = Add(single.name, node) iferr_return;
		Feed(made, "input", PORT::FLOAT, a) iferr_return;
		if (op == "SINE"_s || op == "COSINE"_s || op == "TANGENT"_s || op.StartsWith("ARC"_s))
		{
			SetConstant(made, "isradians", PORT::BOOL, cinema::Vector(1.0)) iferr_return;
		}
		result = Out(made, "out") iferr_return;
		done = true;
	}
	if (!done)
	{
		if (op == "MULTIPLY_ADD"_s)
		{
			const Term c = Input(node, "Value_002", depth) iferr_return;
			const Term product = Binary("rsmathmul", a, b, PORT::FLOAT) iferr_return;
			result = Binary("rsmathadd", product, c, PORT::FLOAT, node) iferr_return;
		}
		else if (op == "RADIANS"_s || op == "DEGREES"_s)
		{
			result = Binary("rsmathmul", a, Term::Number(op == "RADIANS"_s ? maxon::PI / 180.0 : 180.0 / maxon::PI), PORT::FLOAT, node) iferr_return;
		}
		else if (op == "INVERSE_SQRT"_s)
		{
			const Term root = Unary("rsmathsqrt", a, PORT::FLOAT) iferr_return;
			result = Unary("rsmathrcp", root, PORT::FLOAT, "out", node) iferr_return;
		}
		else if (op == "LESS_THAN"_s || op == "GREATER_THAN"_s)
		{
			// max(sign(b - a), 0) and max(sign(a - b), 0): 1 where it holds, 0 where not or equal, as Blender's.
			const Term difference = Binary("rsmathsub", op == "LESS_THAN"_s ? b : a, op == "LESS_THAN"_s ? a : b, PORT::FLOAT) iferr_return;
			const Term sign = Unary("rsmathsign", difference, PORT::FLOAT) iferr_return;
			result = Binary("rsmathmax", sign, Term::Number(0.0), PORT::FLOAT, node) iferr_return;
		}
		else if (op == "CEIL"_s)
		{
			// -floor(-x)
			const Term negative = Unary("rsmathneg", a, PORT::FLOAT) iferr_return;
			const Term floor = Unary("rsmathfloor", negative, PORT::FLOAT) iferr_return;
			result = Unary("rsmathneg", floor, PORT::FLOAT, "out", node) iferr_return;
		}
		else
		{
			// ROUND: floor(x + 0.5)
			const Term half = Binary("rsmathadd", a, Term::Number(0.5), PORT::FLOAT) iferr_return;
			result = Unary("rsmathfloor", half, PORT::FLOAT, "out", node) iferr_return;
		}
	}
	if (_view.GetSwitch(node, "use_clamp"))
	{
		result = Unary("rsmathsaturate", result, PORT::FLOAT) iferr_return;
	}
	return result;
}

// The Vector Math node as Redshift's vector maths nodes (forward: the table VECTOR_MATH).
maxon::Result<Term> RedshiftWriter::VectorMathNode(const NodeOutput& from, maxon::Int depth)
{
	iferr_scope;
	const maxon::Int node = from.node;
	const maxon::String op = _view.GetOption(node, "operation");
	struct Pair
	{
		const maxon::Char* operation;
		const maxon::Char* name;
		maxon::Bool binary;
	};
	static const Pair PAIRS[] = {
		{ "ADD", "rsmathaddvector", true }, { "SUBTRACT", "rsmathsubvector", true }, { "MULTIPLY", "rsmathmulvector", true },
		{ "DIVIDE", "rsmathdivvector", true }, { "MINIMUM", "rsmathminvector", true }, { "MAXIMUM", "rsmathmaxvector", true },
		{ "CROSS_PRODUCT", "rsmathcrossvector", true }, { "DOT_PRODUCT", "rsmathdotvector", true }, { "ABSOLUTE", "rsmathabsvector", false },
		{ "LENGTH", "rsmathlengthvector", false }, { "NORMALIZE", "rsmathnormalizevector", false } };
	// Refused before its inputs are converted (as MathNode does).
	maxon::Bool known = op == "SCALE"_s || op == "MULTIPLY_ADD"_s || op == "DISTANCE"_s;
	for (const Pair& pair : PAIRS)
		known = known || op == maxon::String(pair.operation);
	if (!known)
	{
		_problem = FormatString("@ (@) has no Redshift node", Words(node), op);
		return Term();
	}
	const Term a = Input(node, "Vector", depth) iferr_return;
	const Term b = Input(node, "Vector_001", depth) iferr_return;
	for (const Pair& pair : PAIRS)
	{
		if (op != maxon::String(pair.operation))
			continue;
		if (pair.binary)
			return Binary(pair.name, a, b, PORT::VECTOR, node);
		return Unary(pair.name, a, PORT::VECTOR, "out", node);
	}
	if (op == "SCALE"_s)
	{
		const Term scale = Input(node, "Scale", depth) iferr_return;
		return Binary("rsmathmulvector", a, scale.IsConstant() ? Term::Of(cinema::Vector(scale.value.x)) : scale, PORT::VECTOR, node);
	}
	if (op == "MULTIPLY_ADD"_s)
	{
		const Term c = Input(node, "Vector_002", depth) iferr_return;
		const Term product = Binary("rsmathmulvector", a, b, PORT::VECTOR) iferr_return;
		return Binary("rsmathaddvector", product, c, PORT::VECTOR, node);
	}
	// DISTANCE: the length of the difference.
	const Term difference = Binary("rsmathsubvector", a, b, PORT::VECTOR) iferr_return;
	return Unary("rsmathlengthvector", difference, PORT::VECTOR, "out", node);
}

// The colour nodes: Invert, Hue/Saturation/Value, Brightness/Contrast, Gamma, Separate and Combine (Color, XYZ), Map Range,
// Clamp, RGB to BW.
maxon::Result<Term> RedshiftWriter::ColorNode(const NodeOutput& from, maxon::Int depth, maxon::Bool& handled)
{
	iferr_scope;
	const maxon::Int node = from.node;
	handled = true;
	if (_view.Is(node, "ShaderNodeInvert"))
	{
		const Term color = Input(node, "Color", depth) iferr_return;
		const Term fac = Input(node, "Fac", depth) iferr_return;
		if (fac.IsConstant() && fac.value.x == 1.0)
			return Unary("rsmathinvcolor", color, PORT::COLORA, "outcolor", node);
		const Term inverse = Unary("rsmathinvcolor", color, PORT::COLORA, "outcolor") iferr_return;
		return ColorMix(color, inverse, fac, node);
	}
	if (_view.Is(node, "ShaderNodeHueSaturation") || _view.Is(node, "ShaderNodeGamma"))
	{
		// Redshift's Color Correct (measured, forward: ColorCorrection): gamma g gives x^(1/g); hue a turn in degrees; saturation
		// multiplies; level multiplies the colour.
		const maxon::Bool gammaNode = _view.Is(node, "ShaderNodeGamma");
		const Term color = Input(node, "Color", depth) iferr_return;
		const maxon::Int made = Add("rscolorcorrection", node) iferr_return;
		Feed(made, "input", PORT::COLORA, color) iferr_return;
		if (gammaNode)
		{
			const Term gamma = Input(node, "Gamma", depth) iferr_return;
			if (gamma.IsConstant())
			{
				SetConstant(made, "gamma", PORT::FLOAT, cinema::Vector(gamma.value.x != 0.0 ? 1.0 / gamma.value.x : 1.0)) iferr_return;
			}
			else
			{
				const Term inverse = Unary("rsmathrcp", gamma, PORT::FLOAT) iferr_return;
				Connect(inverse, made, "gamma") iferr_return;
			}
			return Out(made, "outcolor");
		}
		const Term hue = Input(node, "Hue", depth) iferr_return;
		if (hue.IsConstant())
		{
			maxon::Float64 degrees = (hue.value.x - 0.5) * 360.0;
			degrees -= 360.0 * maxon::Floor(degrees / 360.0);
			SetConstant(made, "hue", PORT::FLOAT, cinema::Vector(degrees)) iferr_return;
		}
		else
		{
			const Term degrees = Scaled(hue, 360.0, -180.0) iferr_return;
			Connect(degrees, made, "hue") iferr_return;
		}
		const Term saturation = Input(node, "Saturation", depth) iferr_return;
		Feed(made, "saturation", PORT::FLOAT, saturation) iferr_return;
		const Term value = Input(node, "Value", depth) iferr_return;
		Feed(made, "level", PORT::FLOAT, value) iferr_return;
		if (!saturation.IsConstant() || saturation.value.x > 1.0)
		{
			_notes.Say(FormatString("@: Blender holds the saturation at 1, Redshift's Color Correct does not; above 1 the colours differ.", Words(node))) iferr_return;
		}
		const Term corrected = Out(made, "outcolor") iferr_return;
		const Term fac = Input(node, "Fac", depth) iferr_return;
		if (fac.IsConstant() && fac.value.x == 1.0)
			return corrected;
		return ColorMix(color, corrected, fac, NOTOK);
	}
	if (_view.Is(node, "ShaderNodeBrightContrast"))
	{
		// Blender's: max((1 + c) x + (b - c / 2), 0).
		const Term color = Input(node, "Color", depth) iferr_return;
		if (_view.GetWire(node, "Bright").IsValid() || _view.GetWire(node, "Contrast").IsValid())
		{
			_notes.Say(FormatString("the brightness and contrast wired into @ are left out; their values are used.", Words(node))) iferr_return;
		}
		const maxon::Float64 bright = _view.GetFloat(node, "Bright");
		const maxon::Float64 contrast = _view.GetFloat(node, "Contrast");
		const Term scaled = Binary("rsmathmulvector", color, Term::Of(cinema::Vector(1.0 + contrast)), PORT::VECTOR) iferr_return;
		const Term moved = Binary("rsmathaddvector", scaled, Term::Of(cinema::Vector(bright - 0.5 * contrast)), PORT::VECTOR) iferr_return;
		return Binary("rsmathmaxvector", moved, Term::Of(cinema::Vector(0.0)), PORT::VECTOR, node);
	}
	if (_view.Is(node, "ShaderNodeSeparateColor") || _view.Is(node, "ShaderNodeSeparateXYZ"))
	{
		const maxon::Bool color = _view.Is(node, "ShaderNodeSeparateColor");
		const maxon::String mode = color ? _view.GetOption(node, "mode") : "RGB"_s;
		if (mode == "HSL"_s)
		{
			_problem = FormatString("@ separates HSL, which Redshift has no node for", Words(node));
			return Term();
		}
		maxon::Int made = NOTOK;
		if (const maxon::Int* const known = _splitters.FindValue(node))
		{
			made = *known;
		}
		else
		{
			Term input = Input(node, color ? "Color" : "Vector", depth) iferr_return;
			if (mode == "HSV"_s)
			{
				input = Unary("rscolor2hsv", input, PORT::COLORA, "outcolor") iferr_return;
			}
			made = Add(color ? "rscolorsplitter" : "rsvectortoscalars", node) iferr_return;
			Feed(made, "input", color ? PORT::COLORA : PORT::VECTOR, input) iferr_return;
			_splitters.Insert(node, made) iferr_return;
		}
		const maxon::String& socket = from.socket;
		const maxon::Char* const out = color ? (socket == "Red"_s ? "outr" : socket == "Green"_s ? "outg" : "outb")
			: (socket == "X"_s ? "outx" : socket == "Y"_s ? "outy" : "outz");
		return Out(made, out);
	}
	if (_view.Is(node, "ShaderNodeCombineColor") || _view.Is(node, "ShaderNodeCombineXYZ"))
	{
		const maxon::Bool color = _view.Is(node, "ShaderNodeCombineColor");
		const maxon::String mode = color ? _view.GetOption(node, "mode") : "RGB"_s;
		if (mode == "HSL"_s)
		{
			_problem = FormatString("@ combines HSL, which Redshift has no node for", Words(node));
			return Term();
		}
		const maxon::Int made = Add(color ? "rscolormaker" : "rsvectormaker", mode == "HSV"_s ? NOTOK : node) iferr_return;
		const maxon::Char* const inputs[3][2] = { { "Red", "red" }, { "Green", "green" }, { "Blue", "blue" } };
		const maxon::Char* const axes[3][2] = { { "X", "x" }, { "Y", "y" }, { "Z", "z" } };
		for (maxon::Int i = 0; i < 3; ++i)
		{
			const Term part = Input(node, color ? inputs[i][0] : axes[i][0], depth) iferr_return;
			Feed(made, color ? inputs[i][1] : axes[i][1], PORT::FLOAT, part) iferr_return;
		}
		Term result = Out(made, color ? "outcolor" : "out") iferr_return;
		if (mode == "HSV"_s)
		{
			result = Unary("rshsv2color", result, PORT::COLORA, "outcolor", node) iferr_return;
		}
		return result;
	}
	if (_view.Is(node, "ShaderNodeMapRange"))
	{
		if (_view.GetOption(node, "data_type") != "FLOAT"_s || _view.GetOption(node, "interpolation_type") != "LINEAR"_s)
		{
			_problem = FormatString("@ (@, @) has no Redshift node; only a linear one of numbers has", Words(node), _view.GetOption(node, "data_type"),
				_view.GetOption(node, "interpolation_type"));
			return Term();
		}
		const maxon::Int made = Add("rsmathrange", node) iferr_return;
		const maxon::Char* const ports[5][2] = { { "Value", "input" }, { "From Min", "old_min" }, { "From Max", "old_max" }, { "To Min", "new_min" }, { "To Max", "new_max" } };
		for (const auto& port : ports)
		{
			const Term part = Input(node, port[0], depth) iferr_return;
			Feed(made, port[1], PORT::FLOAT, part) iferr_return;
		}
		SetConstant(made, "clamp", PORT::BOOL, cinema::Vector(_view.GetSwitch(node, "clamp") ? 1.0 : 0.0)) iferr_return;
		return Out(made, "out");
	}
	if (_view.Is(node, "ShaderNodeClamp"))
	{
		const Term value = Input(node, "Value", depth) iferr_return;
		Term low = Input(node, "Min", depth) iferr_return;
		Term high = Input(node, "Max", depth) iferr_return;
		if (_view.GetOption(node, "clamp_type") == "RANGE"_s && low.IsConstant() && high.IsConstant() && low.value.x > high.value.x)
			std::swap(low, high);
		const Term above = Binary("rsmathmax", value, low, PORT::FLOAT) iferr_return;
		return Binary("rsmathmin", above, high, PORT::FLOAT, node);
	}
	if (_view.Is(node, "ShaderNodeRGBToBW"))
	{
		// The luminance of the render space, as Blender takes it (DocumentColors::LuminanceWeights).
		const Term color = Input(node, "Color", depth) iferr_return;
		return Binary("rsmathdotvector", color, Term::Of(_exporter.GetColors().LuminanceWeights()), PORT::VECTOR, node);
	}
	handled = false;
	return Term();
}

// Normal Map and Bump as Redshift's Bump Map (forward: RedshiftReader::BumpOf): a tangent-space (or object-space) normal map at
// its strength; a height field whose scale is Blender's Distance in the document's units times the strength.
maxon::Result<Term> RedshiftWriter::BumpNode(const NodeOutput& from, maxon::Int depth, maxon::Bool& handled)
{
	iferr_scope;
	const maxon::Int node = from.node;
	handled = true;
	if (_view.Is(node, "ShaderNodeNormalMap"))
	{
		const maxon::String space = _view.GetOption(node, "space");
		if (space != "TANGENT"_s && space != "OBJECT"_s)
		{
			_problem = FormatString("@ is in the space \"@\", which Redshift's Bump Map has not", Words(node), space);
			return Term();
		}
		const Term color = Input(node, "Color", depth) iferr_return;
		if (color.IsConstant())
		{
			_problem = FormatString("@ has no picture wired into its Color", Words(node));
			return Term();
		}
		const maxon::Int made = Add("bumpmap", node) iferr_return;
		SetConstant(made, "inputtype", PORT::INT, cinema::Vector(space == "TANGENT"_s ? 1.0 : 2.0)) iferr_return;
		Connect(color, made, "input") iferr_return;
		const Term strength = Input(node, "Strength", depth) iferr_return;
		Feed(made, "scale", PORT::FLOAT, strength) iferr_return;
		if (_view.GetOption(node, "convention") == "DIRECTX"_s)
		{
			SetConstant(made, "flipy", PORT::BOOL, cinema::Vector(1.0)) iferr_return;
		}
		if (_view.GetOption(node, "uv_map").IsPopulated())
		{
			_notes.Say(FormatString("@ uses the UV map \"@\"; the Redshift Bump Map uses the object's first.", Words(node), _view.GetOption(node, "uv_map"))) iferr_return;
		}
		return Out(made, "out");
	}
	if (_view.Is(node, "ShaderNodeBump"))
	{
		const Term height = Input(node, "Height", depth) iferr_return;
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
			_notes.Say(FormatString("the normal wired into @ is left out (Redshift's Bump Map bumps the surface's own).", Words(node))) iferr_return;
		}
		const maxon::Float64 scale = ToDocumentUnits(_view.GetFloat(node, "Distance")) * _view.GetFloat(node, "Strength") * (_view.GetSwitch(node, "invert") ? -1.0 : 1.0);
		const maxon::Int made = Add("bumpmap", node) iferr_return;
		SetConstant(made, "inputtype", PORT::INT, cinema::Vector(0.0)) iferr_return;
		Connect(height, made, "input") iferr_return;
		SetConstant(made, "scale", PORT::FLOAT, cinema::Vector(scale)) iferr_return;
		return Out(made, "out");
	}
	handled = false;
	return Term();
}

// The Noise Texture as a Maxon Noise of the type FBM on the UV map, a look-alike (the inverse of the look-alike
// recipe of redshift_noise.cpp for that one type): octaves Detail + 1, gain the Roughness, the lacunarity; Overall Scale so that the
// forward translation's frequency (30 x 1.59 per unit of the UV map at Overall Scale 1) is Blender's Scale. The same kind of
// pattern, mean and feature size, not the same picture.
static const maxon::Float64 NOISE_FBM_FREQUENCY = 30.0 * 1.59;

maxon::Result<Term> RedshiftWriter::Noise(const NodeOutput& from)
{
	iferr_scope;
	const maxon::Int node = from.node;
	if (_view.GetOption(node, "noise_dimensions") != "3D"_s && _view.GetOption(node, "noise_dimensions") != "2D"_s)
	{
		_problem = FormatString("@ is a noise of @, which the Maxon Noise has not", Words(node), _view.GetOption(node, "noise_dimensions"));
		return Term();
	}
	maxon::String left;
	auto leftOut = [&left](const maxon::String& what) { left += (left.IsPopulated() ? ", "_s : maxon::String()) + what; };
	if (_view.GetOption(node, "noise_type") != "FBM"_s)
		leftOut(FormatString("its type @ (an fBM is made)", _view.GetOption(node, "noise_type")));
	if (_view.GetFloat(node, "Distortion") != 0.0 || _view.GetWire(node, "Distortion").IsValid())
		leftOut("its distortion"_s);
	for (const maxon::Char* input : { "Scale", "Detail", "Roughness", "Lacunarity" })
	{
		if (_view.GetWire(node, input).IsValid())
			leftOut(FormatString("what is wired into its @ (its value is used)", maxon::String(input)));
	}
	if (from.socket == "Color"_s)
		leftOut("its colour output's three noises (one grey noise is made)"_s);
	const NodeOutput vector = _view.GetWire(node, "Vector");
	cinema::Vector axes(1.0);
	if (!vector.IsValid())
	{
		leftOut("its Generated coordinates (the Maxon Noise is laid on the UV map)"_s);
	}
	else
	{
		const UvPlacement placement = ReadUvPlacement(_view, vector) iferr_return;
		if (!placement.known || placement.m[0][1] != 0.0 || placement.m[1][0] != 0.0 || placement.m[0][0] == 0.0 || placement.m[1][1] == 0.0)
			leftOut(FormatString("its coordinates (@; the Maxon Noise is laid on the UV map)", placement.known ? "turned"_s : placement.problem));
		else
			axes = cinema::Vector(1.0 / placement.m[0][0], 1.0 / placement.m[1][1], 1.0);
	}
	const maxon::Float64 scale = maxon::Max(1e-6, _view.GetFloat(node, "Scale"));
	const maxon::Int made = Add("maxonnoise", node, "Look-alike of Blender's Noise Texture"_s) iferr_return;
	SetConstant(made, "noise_type", PORT::INT, cinema::Vector(8.0)) iferr_return;
	SetConstant(made, "coord_source", PORT::INT, cinema::Vector(0.0)) iferr_return;
	SetConstant(made, "coord_scale_global", PORT::FLOAT, cinema::Vector(NOISE_FBM_FREQUENCY / scale)) iferr_return;
	SetConstant(made, "coord_scale", PORT::VECTOR, axes) iferr_return;
	SetConstant(made, "octaves", PORT::FLOAT, cinema::Vector(_view.GetFloat(node, "Detail") + 1.0)) iferr_return;
	SetConstant(made, "gain", PORT::FLOAT, cinema::Vector(_view.GetFloat(node, "Roughness"))) iferr_return;
	SetConstant(made, "lacunarity", PORT::FLOAT, cinema::Vector(_view.GetFloat(node, "Lacunarity"))) iferr_return;
	SetConstant(made, "color1", PORT::COLOR, cinema::Vector(0.0)) iferr_return;
	SetConstant(made, "color2", PORT::COLOR, cinema::Vector(1.0)) iferr_return;
	_notes.Say(FormatString("@ became a Maxon Noise (FBM), a look-alike: the same kind of pattern, not the same picture@.", Words(node),
		left.IsPopulated() ? "; left out: "_s + left : maxon::String())) iferr_return;
	return Out(made, "outcolor");
}

// The Displacement node into the Output's Displacement: Redshift's Displacement node, its height range moved so that the
// midlevel is 0, its scale in the document's units (forward: RedshiftNodes::Displacement, redshift_displacement.cpp, which has what
// was measured of Redshift's; the two were not compared there and back).
maxon::Result<void> RedshiftWriter::Displacement(const NodeOutput& from)
{
	iferr_scope;
	if (!_view.Is(from.node, "ShaderNodeDisplacement"))
	{
		_notes.Say(FormatString("@ wired into the Material Output's Displacement has no Redshift counterpart; the surface is not displaced.", Words(from.node))) iferr_return;
		return maxon::OK;
	}
	const maxon::Int node = from.node;
	const Term height = Input(node, "Height", 0) iferr_return;
	const maxon::Float64 midlevel = _view.GetFloat(node, "Midlevel");
	const maxon::Float64 scale = _view.GetFloat(node, "Scale");
	if (height.IsConstant())
	{
		if ((height.value.x - midlevel) * scale != 0.0 && !IsBumpOnlyDisplacement(_view))
		{
			_notes.Say(FormatString("the height of @ is the same everywhere; Redshift displaces by a texture only, so the surface is not moved.", Words(node))) iferr_return;
		}
		return maxon::OK;
	}
	const maxon::Int made = Add("displacement", node) iferr_return;
	Connect(height, made, "texmap") iferr_return;
	SetConstant(made, "newrange_min", PORT::FLOAT, cinema::Vector(-midlevel)) iferr_return;
	SetConstant(made, "newrange_max", PORT::FLOAT, cinema::Vector(1.0 - midlevel)) iferr_return;
	SetConstant(made, "scale", PORT::FLOAT, cinema::Vector(ToDocumentUnits(scale))) iferr_return;
	const Term out = Out(made, "out") iferr_return;
	Connect(out, _output, "displacement") iferr_return;
	if (_view.GetWire(node, "Midlevel").IsValid() || _view.GetWire(node, "Scale").IsValid())
	{
		_notes.Say(FormatString("the Midlevel and Scale wired into @ are left out; their values are used.", Words(node))) iferr_return;
	}
	if (_view.GetWire(node, "Normal").IsValid())
	{
		_notes.Say(FormatString("the normal wired into @ is left out (Redshift displaces along the surface's own).", Words(node))) iferr_return;
	}
	if (_view.GetOption(node, "space") == "WORLD"_s)
	{
		_notes.Say(FormatString("@ displaces in world space; Redshift displaces in the object's.", Words(node))) iferr_return;
	}
	_notes.Say("its displacement is a Redshift Displacement node at the Output: Redshift moves the points the mesh has, and displaces finer where a Redshift Object tag "
		"tessellates the object."_s) iferr_return;
	SayDisplacementMethod(_view, "Redshift"_s, _notes) iferr_return;
	return maxon::OK;
}

// ---- The material ----------------------------------------------------------------------------------------------------

maxon::Result<cinema::BaseMaterial*> RedshiftWriter::Write()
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
	const maxon::Id space(RS_SPACE);
	// From Redshift's default graph (its Output and a Standard Material): the default Standard Material is taken out with its wire,
	// as an input holds one wire and a second makes Redshift render plain red (docs/reference/c4d-sdk.md,
	// "Converting to a Redshift material").
	nodes->CreateDefaultGraph(space) iferr_return;
	_model = nodes->GetGraph(space) iferr_return;
	if (!_model)
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, "the material has no Redshift graph"_s);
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
		if (asset.Get<0>() == maxon::Id(RS_OUTPUT) && _output == NOTOK)
		{
			Made output;
			output.node = node;
			output.asset = maxon::String(RS_OUTPUT);
			_made.Append(std::move(output)) iferr_return;
			_output = _made.GetCount() - 1;
		}
		else
		{
			node.Remove() iferr_return;
		}
	}
	if (_output == NOTOK)
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, "Redshift's default graph has no Output"_s);

	const Surface surface = Shader(_view.surface, 0) iferr_return;
	if (!surface.IsValid())
	{
		_report.empty = true;
		const maxon::String why = _problem.IsPopulated() ? _problem + "; "_s : maxon::String();
		_notes.Say(FormatString("@nothing that can be converted to a Redshift material reaches the Material Output's Surface; no material was made.", why)) iferr_return;
		_report.nodes = 0;
		_report.wires = 0;
		return nullptr;
	}
	Term surfaceTerm;
	surfaceTerm.out = surface.out;
	surfaceTerm.made = surface.made;
	Connect(surfaceTerm, _output, "surface") iferr_return;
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
		PlaceNodesInColumns(columns, _wires, _output) iferr_return;
	}
	transaction.Commit() iferr_return;
	cinema::BaseMaterial* const result = material;
	material = nullptr;
	return result;
}

} // namespace

maxon::Result<void> WriteRedshiftMaterial(MaterialExporter& exporter, const CyclesGraphView& view, const ConvertFromCyclesOptions& options,
	maxon::BaseArray<cinema::BaseMaterial*>& made, ConvertReport& report)
{
	iferr_scope;
	RedshiftWriter writer(exporter, view, options, report);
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
