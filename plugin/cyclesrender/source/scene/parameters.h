// SPDX-License-Identifier: Apache-2.0
// Reading parameters of objects, tags, materials and shaders.
//
// Use these instead of reading the node's BaseContainer: several parameters are not stored
// there under their id (a light's type, a material's channel switches), and reading the
// container then silently returns 0. GetParameter() always answers what the Attribute Manager
// shows.

#ifndef CYCLESRENDER_PARAMETERS_H__
#define CYCLESRENDER_PARAMETERS_H__

#include "c4d.h"

namespace cyclesrender
{

/// The parameter @p id of @p node as the Attribute Manager shows it; an empty GeData (DA_NIL) for nullptr and for a
/// parameter the node does not have.
inline cinema::GeData GetParameterData(const cinema::BaseList2D* node, maxon::Int32 id)
{
	cinema::GeData data;
	if (node)
		node->GetParameter(CreateDescID(cinema::DescLevel(id)), data, cinema::DESCFLAGS_GET::NONE);
	return data;
}

/// The typed readers below: the parameter's value, or @p fallback when @p node is nullptr, lacks the parameter or holds
/// a value of another type. Angles are radians, as Cinema 4D stores them.
inline maxon::Float64 GetFloatParameter(const cinema::BaseList2D* node, maxon::Int32 id, maxon::Float64 fallback)
{
	const cinema::GeData data = GetParameterData(node, id);
	return data.GetType() == cinema::DA_REAL ? data.GetFloat() : fallback;
}

inline maxon::Int32 GetIntParameter(const cinema::BaseList2D* node, maxon::Int32 id, maxon::Int32 fallback)
{
	const cinema::GeData data = GetParameterData(node, id);
	return data.GetType() == cinema::DA_LONG ? data.GetInt32() : fallback;
}

/// Booleans are stored as integers.
inline maxon::Bool GetBoolParameter(const cinema::BaseList2D* node, maxon::Int32 id, maxon::Bool fallback)
{
	const cinema::GeData data = GetParameterData(node, id);
	return data.GetType() == cinema::DA_LONG ? data.GetInt32() != 0 : fallback;
}

inline cinema::Vector GetVectorParameter(const cinema::BaseList2D* node, maxon::Int32 id, const cinema::Vector& fallback)
{
	const cinema::GeData data = GetParameterData(node, id);
	return data.GetType() == cinema::DA_VECTOR ? data.GetVector() : fallback;
}

/// The parameter's text; empty when it is missing or no string.
inline maxon::String GetStringParameter(const cinema::BaseList2D* node, maxon::Int32 id)
{
	const cinema::GeData data = GetParameterData(node, id);
	return data.GetType() == cinema::DA_STRING ? maxon::String(data.GetString()) : maxon::String();
}

/// The parameter's file name; empty when it is missing or no Filename.
inline cinema::Filename GetFilenameParameter(const cinema::BaseList2D* node, maxon::Int32 id)
{
	const cinema::GeData data = GetParameterData(node, id);
	return data.GetType() == cinema::DA_FILENAME ? data.GetFilename() : cinema::Filename();
}

/// The shader linked in a parameter, or nullptr.
inline cinema::BaseShader* GetShaderParameter(const cinema::BaseList2D* node, maxon::Int32 id, const cinema::BaseDocument* doc)
{
	const cinema::GeData data = GetParameterData(node, id);
	// The link is handed out const because the document is; the exporters only read the shader,
	// but the SDK's shader calls they need are not const.
	cinema::BaseList2D* const link = data.GetType() == cinema::DA_ALIASLINK ? const_cast<cinema::BaseList2D*>(data.GetLink(doc)) : nullptr;
	return link && link->IsInstanceOf(Xbase) ? static_cast<cinema::BaseShader*>(link) : nullptr;
}

} // namespace cyclesrender

#endif // CYCLESRENDER_PARAMETERS_H__
