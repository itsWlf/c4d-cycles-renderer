// SPDX-License-Identifier: Apache-2.0
// Making the ports of a node of the "Cycles" node space (node_ports.h).

#include "c4d.h"
#include "maxon/datadescription_nodes.h"
#include "maxon/nodetemplate.h"
#include "maxon/splinemapper.h"
#include "maxon/uuid.h"

#include "node_ports.h"

namespace cyclesrender
{

static maxon::Result<maxon::Id> MakeId(const maxon::Char* text)
{
	iferr_scope;
	maxon::Id id;
	id.Init(maxon::String(text)) iferr_return;
	return id;
}

maxon::Color GetCyclesTagColor(const maxon::Char* tag)
{
	const maxon::CString name(tag);
	if (name == "SHADER"_cs)
		return maxon::Color(0.17, 0.52, 0.27);
	if (name == "TEXTURE"_cs)
		return maxon::Color(0.75, 0.38, 0.12);
	if (name == "INPUT"_cs)
		return maxon::Color(0.55, 0.18, 0.26);
	if (name == "OUTPUT"_cs)
		return maxon::Color(0.42, 0.10, 0.13);
	if (name == "COLOR"_cs)
		return maxon::Color(0.50, 0.48, 0.12);
	if (name == "VECTOR"_cs)
		return maxon::Color(0.28, 0.27, 0.58);
	if (name == "CONVERTER"_cs)
		return maxon::Color(0.15, 0.42, 0.55);
	return maxon::Color(0.35);
}

maxon::Result<void> SetCyclesSocketType(const maxon::nodes::MutablePort& port, maxon::Char kind)
{
	switch (kind)
	{
		case 'f': return port.SetType<maxon::Float>();
		case 'v': return port.SetType<maxon::Vector>();
		case 'b': return port.SetType<maxon::Bool>();
		case 'i': return port.SetType<maxon::Int>();
		case 't': return port.SetType<maxon::String>();
		case 'p': return port.SetType<maxon::Url>();
		default: return port.SetType<maxon::Color>();   // colours, and shaders (closures)
	}
}

maxon::Result<void> AddCyclesOutputs(const maxon::nodes::MutableRoot& root, const CyclesNode& node, maxon::BaseArray<maxon::nodes::MutablePort>& outputs)
{
	iferr_scope;
	for (maxon::Int i = 0; i < node.outputCount; ++i)
	{
		const CyclesSocket& socket = node.outputs[i];
		const maxon::Id id = MakeId(socket.port) iferr_return;
		maxon::nodes::MutablePort port = root.GetOutputs().AddPort(id) iferr_return;
		SetCyclesSocketType(port, socket.kind) iferr_return;
		port.SetValue(maxon::NODE::BASE::NAME, maxon::String(socket.label)) iferr_return;
		// Its value would be computed by the renderer, not by Cinema 4D.
		port.SetValue(maxon::nodes::Dynamic, true) iferr_return;
		outputs.Append(port) iferr_return;
	}
	return maxon::OK;
}

maxon::Result<void> AddCyclesInputs(const maxon::nodes::MutableRoot& root, const CyclesNode& node, const maxon::BaseArray<maxon::nodes::MutablePort>& outputs,
	maxon::Int& order, maxon::BaseArray<maxon::nodes::MutablePort>* inputs)
{
	iferr_scope;
	for (maxon::Int i = 0; i < node.inputCount; ++i)
	{
		const CyclesSocket& socket = node.inputs[i];
		const maxon::Id id = MakeId(socket.port) iferr_return;
		maxon::nodes::MutablePort port = root.GetInputs().AddPort(id) iferr_return;
		SetCyclesSocketType(port, socket.kind) iferr_return;
		port.SetValue(maxon::NODE::BASE::NAME, maxon::String(socket.label)) iferr_return;
		switch (socket.kind)
		{
			case 'f': port.SetPortValue(maxon::Float(socket.value[0])) iferr_return; break;
			case 'c': port.SetPortValue(maxon::Color(socket.value[0], socket.value[1], socket.value[2])) iferr_return; break;
			case 'v': port.SetPortValue(maxon::Vector(socket.value[0], socket.value[1], socket.value[2])) iferr_return; break;
			case 'b': port.SetPortValue(socket.value[0] != 0.0) iferr_return; break;
			case 'i': port.SetPortValue(maxon::Int(socket.value[0])) iferr_return; break;
			case 't': port.SetPortValue(maxon::String(socket.text)) iferr_return; break;
			case 'p': port.SetPortValue(maxon::Url(maxon::String(socket.text))) iferr_return; break;
			default: break;   // a shader input has no value of its own
		}
		for (const maxon::nodes::MutablePort& output : outputs)
		{
			port.Connect(output, maxon::Wires(maxon::Wires::DEPENDENCY)) iferr_return;
		}
		port.SetValue(maxon::nodes::ReqOrderIndex, ++order) iferr_return;
		if (inputs)
		{
			inputs->Append(port) iferr_return;
		}
	}
	return maxon::OK;
}

maxon::Result<void> AddCyclesSettings(const maxon::nodes::MutableRoot& root, const CyclesNode& node, maxon::Int& order)
{
	iferr_scope;
	// The settings on the node itself: values only, nothing can be wired into them.
	for (maxon::Int i = 0; i < node.propertyCount; ++i)
	{
		const CyclesProperty& property = node.properties[i];
		const maxon::Id id = MakeId(property.port) iferr_return;
		maxon::nodes::MutablePort port = root.GetInputs().AddPort(id) iferr_return;
		port.SetValue(maxon::NODE::BASE::NAME, maxon::String(property.label)) iferr_return;
		switch (property.kind)
		{
			case 'e':
			{
				// The options are in the description of the node; the port itself holds an id.
				port.SetType<maxon::Id>() iferr_return;
				const maxon::Id chosen = MakeId(property.text) iferr_return;
				port.SetPortValue(chosen) iferr_return;
				break;
			}
			case 'b': port.SetType<maxon::Bool>() iferr_return; port.SetPortValue(property.number != 0.0) iferr_return; break;
			case 'i': port.SetType<maxon::Int>() iferr_return; port.SetPortValue(maxon::Int(property.number)) iferr_return; break;
			case 'f': port.SetType<maxon::Float>() iferr_return; port.SetPortValue(maxon::Float(property.number)) iferr_return; break;
			case 'c':
			{
				const maxon::Vector value = GetCyclesPropertyVector(property);
				SetCyclesSocketType(port, 'c') iferr_return;
				port.SetPortValue(maxon::Color(value.x, value.y, value.z)) iferr_return;
				break;
			}
			case 'v':
			{
				SetCyclesSocketType(port, 'v') iferr_return;
				port.SetPortValue(GetCyclesPropertyVector(property)) iferr_return;
				break;
			}
			case 'u': port.SetType<maxon::Url>() iferr_return; break;
			// A link to an object of the scene (object_link.h): empty at first.
			case 'o': port.SetType<maxon::Uuid>() iferr_return; break;
			case 'k':
			{
				port.SetType<maxon::SplineMapper>() iferr_return;
				const maxon::SplineMapper curve = CreateCyclesCurve() iferr_return;
				port.SetPortValue(curve) iferr_return;
				break;
			}
			default: port.SetType<maxon::String>() iferr_return; port.SetPortValue(maxon::String(property.text)) iferr_return; break;
		}
		port.SetValue(maxon::nodes::ConstantParameter, true) iferr_return;
		port.SetValue(maxon::nodes::ReqOrderIndex, ++order) iferr_return;
	}
	return maxon::OK;
}

} // namespace cyclesrender
