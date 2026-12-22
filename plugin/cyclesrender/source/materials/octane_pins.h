// SPDX-License-Identifier: Apache-2.0
// The pin reader of Octane's "dynamic" nodes (scene/octane_ids.h): OpenPBR, Physical Optics, the MaterialX Surface material and the
// generic Octane Shader that is a MaterialX BSDF or texture node keep each input's value in the sub-container 1001 and what is linked
// into it in 1002, both by Octane's pin id, and their attributes (the input and output type of a MaterialX texture node) in 1003.
// Shared by octane_surfaces.cpp (OpenPBR, Physical Optics), octane_materialx.cpp (the MaterialX BSDF graph) and
// octane_materialx_nodes.cpp (the MaterialX texture nodes). Header only; the small node helpers those files share are at its end.
// How the containers were read: docs/reference/c4d-sdk.md, "Octane".

#ifndef CYCLESRENDER_OCTANE_PINS_H__
#define CYCLESRENDER_OCTANE_PINS_H__

#include "c4d.h"

#include "../scene/octane_ids.h"
#include "material_export.h"
#include "node_graph.h"
#include "octane_nodes.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
/// What an input gives: a constant (a colour in the render space, or numbers; a number is its grey), or a texture's output, with the
/// constant beside it as Blender's fallback.
//----------------------------------------------------------------------------------------
struct PinInput
{
	cinema::Vector value;
	NodeOutput texture;

	maxon::Bool IsTextured() const { return texture.IsValid(); }
	maxon::Float64 Mean() const { return (value.x + value.y + value.z) / 3.0; }
	maxon::Float64 Largest() const { return maxon::Max(value.x, maxon::Max(value.y, value.z)); }
};

//----------------------------------------------------------------------------------------
/// The inputs of a dynamic node: values in OCTANE_NODE_PIN_VALUES, links in OCTANE_NODE_PIN_LINKS, both by pin id (measured in
/// c4dpy: a value set through the DescID (1001, pin) is the container's entry; a shader linked through (1002, pin) a BaseLink there,
/// and Octane renders the shader in place of the value). A value is a float, an int (a switch 0 or 1), a Vector, a string (a menu's
/// word, a file) or, on the MaterialX texture nodes, a Vector4d (GeData type 1040682, which the C++ SDK has no class for: its four
/// numbers are read with GetParameter through a DescID of three levels, measured in Python).
//----------------------------------------------------------------------------------------
class Pins
{
public:
	Pins(OctaneShaders& shaders, const cinema::BaseList2D* node) : _shaders(shaders), _doc(shaders.GetExporter().GetDocument()), _node(node)
	{
		const cinema::BaseContainer& data = node->GetDataInstanceRef();
		_values = data.GetContainerInstance(OCTANE_NODE_PIN_VALUES);
		_links = data.GetContainerInstance(OCTANE_NODE_PIN_LINKS);
		_attributes = data.GetContainerInstance(OCTANE_NODE_ATTRIBUTES);
	}

	/// The node type of @p node (OCTANE_NODE_TYPE: Octane's raw NodeType), or 0.
	static maxon::Int32 NodeType(const cinema::BaseList2D* node)
	{
		return node ? node->GetDataInstanceRef().GetInt32(OCTANE_NODE_TYPE, 0) : 0;
	}

	/// The MaterialX node type of @p shader when it is a generic Octane Shader, else 0.
	static maxon::Int32 GenericType(const cinema::BaseList2D* shader)
	{
		return shader && shader->GetType() == OCTANE_GENERIC_SHADER ? NodeType(shader) : 0;
	}

	/// True when the pin holds a value of any kind.
	maxon::Bool Has(maxon::Int32 pin) const { return _values && _values->GetDataPointer(pin) != nullptr; }

	/// The four numbers of a Vector4d pin; false when the pin holds no Vector4d.
	maxon::Bool Vector4(maxon::Int32 pin, maxon::Float64 numbers[4]) const
	{
		const cinema::GeData* const data = _values ? _values->GetDataPointer(pin) : nullptr;
		if (!data || data->GetType() != cinema::DTYPE_VECTOR4D)
			return false;
		for (maxon::Int32 i = 0; i < 4; ++i)
		{
			cinema::GeData component;
			const cinema::DescID id = CreateDescID(cinema::DescLevel(OCTANE_NODE_PIN_VALUES, cinema::DTYPE_SUBCONTAINER, 0), cinema::DescLevel(pin, cinema::DTYPE_VECTOR4D, 0),
				cinema::DescLevel(cinema::VECTOR4D_X + i, cinema::DTYPE_REAL, 0));
			if (!_node->GetParameter(id, component, cinema::DESCFLAGS_GET::NONE) || component.GetType() != cinema::DA_REAL)
				return false;
			numbers[i] = component.GetFloat();
		}
		return true;
	}

	/// A number (a colour's mean; a switch's 0 or 1; a Vector4d's first number), or @p fallback where the pin holds none.
	maxon::Float64 Number(maxon::Int32 pin, maxon::Float64 fallback) const
	{
		const cinema::GeData* const data = _values ? _values->GetDataPointer(pin) : nullptr;
		if (!data)
			return fallback;
		switch (data->GetType())
		{
			case cinema::DA_REAL: return data->GetFloat();
			case cinema::DA_LONG: return maxon::Float64(data->GetInt32());
			case cinema::DA_VECTOR: { const cinema::Vector v = data->GetVector(); return (v.x + v.y + v.z) / 3.0; }
			default: break;
		}
		maxon::Float64 numbers[4];
		return Vector4(pin, numbers) ? numbers[0] : fallback;
	}

	maxon::Int32 Integer(maxon::Int32 pin, maxon::Int32 fallback) const { return maxon::Int32(Number(pin, maxon::Float64(fallback))); }
	maxon::Bool Switch(maxon::Int32 pin, maxon::Bool fallback) const { return Number(pin, fallback ? 1.0 : 0.0) != 0.0; }

	/// A colour (a Vector, or a Vector4d's first three numbers), or a number as its grey; @p fallback where the pin holds none of these.
	cinema::Vector VectorValue(maxon::Int32 pin, const cinema::Vector& fallback) const
	{
		const cinema::GeData* const data = _values ? _values->GetDataPointer(pin) : nullptr;
		if (data && data->GetType() == cinema::DA_VECTOR)
			return data->GetVector();
		maxon::Float64 numbers[4];
		if (Vector4(pin, numbers))
			return cinema::Vector(numbers[0], numbers[1], numbers[2]);
		if (!data || (data->GetType() != cinema::DA_REAL && data->GetType() != cinema::DA_LONG))
			return fallback;
		return cinema::Vector(Number(pin, 0.0));
	}

	/// A string pin (a menu's word: "R", "zeltner", "periodic", "object"; a file), or @p fallback. A file may be a Filename.
	maxon::String Text(maxon::Int32 pin, const maxon::String& fallback = maxon::String()) const
	{
		const cinema::GeData* const data = _values ? _values->GetDataPointer(pin) : nullptr;
		if (data && data->GetType() == cinema::DA_STRING)
			return maxon::String(data->GetString());
		if (data && data->GetType() == cinema::DA_FILENAME)
			return data->GetFilename().GetString();
		return fallback;
	}

	/// The colour space of a MaterialX constant or image (the sub-container of pin @p pin: OCTANE_SPACE_ID the space as the Image
	/// Texture's IMAGETEX_SPACE_*, OCTANE_SPACE_OCIO an OCIO name), or @p fallback.
	maxon::Int32 Space(maxon::Int32 pin, maxon::Int32 fallback, maxon::String* ocio = nullptr) const
	{
		const cinema::BaseContainer* const space = _values ? _values->GetContainerInstance(pin) : nullptr;
		if (!space)
			return fallback;
		if (ocio)
			*ocio = space->GetString(OCTANE_SPACE_OCIO);
		const cinema::GeData* const id = space->GetDataPointer(OCTANE_SPACE_ID);
		return id && id->GetType() == cinema::DA_LONG ? id->GetInt32() : fallback;
	}

	/// An attribute of the node (OCTANE_NODE_ATTRIBUTES: OCTANE_ATTRIBUTE_INPUT_TYPE, _TOGGLE, _OUTPUT_TYPE), or @p fallback.
	maxon::Int32 Attribute(maxon::Int32 id, maxon::Int32 fallback) const
	{
		const cinema::GeData* const data = _attributes ? _attributes->GetDataPointer(id) : nullptr;
		return data && data->GetType() == cinema::DA_LONG ? data->GetInt32() : fallback;
	}

	/// The shader linked into @p pin, or nullptr.
	cinema::BaseShader* Link(maxon::Int32 pin) const
	{
		if (!_links)
			return nullptr;
		cinema::BaseList2D* const link = const_cast<cinema::BaseList2D*>(_links->GetLink(pin, _doc));
		return link && link->IsInstanceOf(Xbase) ? static_cast<cinema::BaseShader*>(link) : nullptr;
	}

	/// The pin's value, replaced by what is linked into it (measured: an RGB Spectrum in the base colour replaces the colour).
	/// @p colorData: a colour, brought into the render space (Octane's are linear Rec.709); else numbers.
	maxon::Result<PinInput> Input(maxon::Int32 pin, maxon::Bool colorData, const maxon::Char* name, const cinema::Vector& fallback)
	{
		iferr_scope;
		PinInput input;
		const cinema::Vector plain = VectorValue(pin, fallback);
		input.value = colorData ? _shaders.Color(plain) : plain;
		if (cinema::BaseShader* const shader = Link(pin))
		{
			input.texture = _shaders.Translate(shader, colorData, name) iferr_return;
		}
		return input;
	}

	/// Names @p text when something is linked into @p pin.
	void NameLink(maxon::Int32 pin, const maxon::String& text) const
	{
		if (Link(pin))
			_shaders.NotTranslated(text);
	}

	const cinema::BaseList2D* GetNode() const { return _node; }

private:
	OctaneShaders& _shaders;
	const cinema::BaseDocument* _doc;
	const cinema::BaseList2D* _node;
	const cinema::BaseContainer* _values = nullptr;
	const cinema::BaseContainer* _links = nullptr;
	const cinema::BaseContainer* _attributes = nullptr;
};

//----------------------------------------------------------------------------------------
// Small node helpers the readers of dynamic nodes share
//----------------------------------------------------------------------------------------

/// A colour socket: the constant, and the texture linked over it.
inline maxon::Result<void> SetColor(NodeGraph& graph, maxon::Int node, const maxon::Char* socket, const PinInput& input)
{
	iferr_scope;
	graph.SetInput(node, socket, input.value);
	if (input.IsTextured())
	{
		graph.Link(input.texture, node, socket) iferr_return;
	}
	return maxon::OK;
}

/// A number socket: the constant's mean, or the texture (Blender takes a colour's luminance), times @p factor.
inline maxon::Result<void> SetNumber(OctaneShaders& shaders, maxon::Int node, const maxon::Char* socket, const PinInput& input, maxon::Float64 factor = 1.0)
{
	iferr_scope;
	shaders.GetGraph().SetInput(node, socket, input.Mean() * factor);
	if (!input.IsTextured())
		return maxon::OK;
	NodeOutput value = input.texture;
	if (factor != 1.0)
	{
		value = shaders.Math("MULTIPLY", value, factor) iferr_return;
	}
	shaders.GetGraph().Link(value, node, socket) iferr_return;
	return maxon::OK;
}

/// A colour times a constant colour (component by component).
inline maxon::Result<PinInput> Tinted(OctaneShaders& shaders, const PinInput& color, const cinema::Vector& factor)
{
	iferr_scope;
	if (factor == cinema::Vector(1.0))
		return color;
	PinInput result;
	result.value = cinema::Vector(color.value.x * factor.x, color.value.y * factor.y, color.value.z * factor.z);
	if (color.IsTextured())
	{
		NodeGraph& graph = shaders.GetGraph();
		const maxon::Int multiply = graph.Add("ShaderNodeVectorMath") iferr_return;
		graph.SetProperty(multiply, "operation", "MULTIPLY"_s);
		graph.Link(color.texture, multiply, "Vector") iferr_return;
		graph.SetInput(multiply, "Vector_001", factor);
		result.texture = NodeOutput { multiply, "Vector"_s };
	}
	return result;
}

/// A colour times a number input (a constant or a texture's grey).
inline maxon::Result<PinInput> Weighted(OctaneShaders& shaders, const PinInput& color, const PinInput& weight)
{
	iferr_scope;
	if (!weight.IsTextured())
		return Tinted(shaders, color, cinema::Vector(weight.Mean()));
	NodeGraph& graph = shaders.GetGraph();
	const maxon::Int multiply = graph.Add("ShaderNodeMix") iferr_return;
	graph.SetProperty(multiply, "data_type", "RGBA"_s);
	graph.SetProperty(multiply, "blend_type", "MULTIPLY"_s);
	graph.SetInput(multiply, "Factor_Float", 1.0);
	SetColor(graph, multiply, "A_Color", color) iferr_return;
	graph.Link(weight.texture, multiply, "B_Color") iferr_return;
	PinInput result;
	result.value = color.value * weight.Mean();
	result.texture = NodeOutput { multiply, "Result_Color"_s };
	return result;
}

/// What the base colour keeps where a diffuse model that keeps @p kept of the light darkens the part that is no metal, @p metalness a
/// texture: 1 - (1 - kept) (1 - metalness), in nodes.
inline maxon::Result<NodeOutput> KeptWithMetal(OctaneShaders& shaders, const NodeOutput& metalness, maxon::Float64 kept)
{
	iferr_scope;
	const NodeOutput scaled = shaders.Math("MULTIPLY", metalness, 1.0 - kept) iferr_return;
	return shaders.Math("ADD", scaled, kept);
}

/// A colour (the output @p color, or the constant @p value where that is invalid) times the output @p factor.
inline maxon::Result<NodeOutput> TimesOutput(NodeGraph& graph, const NodeOutput& color, const cinema::Vector& value, const NodeOutput& factor)
{
	iferr_scope;
	const maxon::Int multiply = graph.Add("ShaderNodeVectorMath") iferr_return;
	graph.SetProperty(multiply, "operation", "MULTIPLY"_s);
	graph.SetInput(multiply, "Vector", value);
	if (color.IsValid())
	{
		graph.Link(color, multiply, "Vector") iferr_return;
	}
	graph.Link(factor, multiply, "Vector_001") iferr_return;
	return NodeOutput { multiply, "Vector"_s };
}

/// (1 - f) @p a + f @p b, Blender's Mix Shader; f a constant or a texture's grey. An invalid @p a or @p b is nothing (no light
/// comes from that part).
inline maxon::Result<NodeOutput> MixShaders(OctaneShaders& shaders, const NodeOutput& a, const NodeOutput& b, const PinInput& factor)
{
	iferr_scope;
	if (!factor.IsTextured() && factor.Largest() <= 0.0 && a.IsValid())
		return a;
	if (!factor.IsTextured() && factor.Mean() >= 1.0 && b.IsValid())
		return b;
	NodeGraph& graph = shaders.GetGraph();
	const maxon::Int mix = graph.Add("ShaderNodeMixShader") iferr_return;
	graph.SetInput(mix, "Fac", maxon::Clamp01(factor.Mean()));
	if (factor.IsTextured())
	{
		const NodeOutput gray = shaders.Gray(factor.texture) iferr_return;
		graph.Link(gray, mix, "Fac") iferr_return;
	}
	if (a.IsValid())
	{
		graph.Link(a, mix, 1) iferr_return;
	}
	if (b.IsValid())
	{
		graph.Link(b, mix, 2) iferr_return;
	}
	return NodeOutput { mix, "Shader"_s };
}

/// 1 on an object's front, 0 on its back (Octane's emission of these materials is one-sided: measured, a plane seen from behind
/// renders no emission).
inline maxon::Result<NodeOutput> FrontOnly(NodeGraph& graph)
{
	iferr_scope;
	const maxon::Int geometry = graph.Add("ShaderNodeNewGeometry") iferr_return;
	const maxon::Int front = graph.Add("ShaderNodeMath") iferr_return;
	graph.SetProperty(front, "operation", "SUBTRACT"_s);
	graph.SetInput(front, "Value", 1.0);
	graph.Link(NodeOutput { geometry, "Backfacing"_s }, front, "Value_001") iferr_return;
	return NodeOutput { front, "Value"_s };
}

} // namespace cyclesrender

#endif // CYCLESRENDER_OCTANE_PINS_H__
