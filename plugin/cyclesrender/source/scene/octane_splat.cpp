// SPDX-License-Identifier: Apache-2.0
// OctaneRender's Gaussian Splat object as a `splats` item (octane_splat.h).

#include "c4d.h"

#include "ocyclessplat.h"

#include "octane_ids.h"
#include "octane_splat.h"
#include "parameters.h"

namespace cyclesrender
{

// One unit of the file in document units, as Octane places it (measured in a centimetre document; other document
// units untested).
static const maxon::Float64 OCTANE_SPLAT_UNIT = 100.0;

maxon::Bool IsOctaneSplat(const cinema::BaseObject* op)
{
	return op && op->GetType() == OCTANE_GAUSSIAN_SPLAT;
}

// A pin's number, or @p fallback where the node holds none.
static maxon::Float64 PinNumber(const cinema::BaseContainer* values, maxon::Int32 pin, maxon::Float64 fallback)
{
	const cinema::GeData* const data = values ? values->GetDataPointer(pin) : nullptr;
	if (data && data->GetType() == cinema::DA_REAL)
		return data->GetFloat();
	if (data && data->GetType() == cinema::DA_LONG)
		return maxon::Float64(data->GetInt32());
	return fallback;
}

maxon::Result<maxon::Bool> ReadOctaneSplatSource(const cinema::BaseObject* splat, const cinema::BaseDocument* doc, const DocumentColors& colors, SplatSource& source,
	maxon::BaseArray<maxon::String>& notes, maxon::String& problem)
{
	iferr_scope;
	problem = maxon::String();
	if (!splat)
		return false;
	const maxon::String name = splat->GetName();
	const cinema::Filename named = GetFilenameParameter(splat, OCTSPLAT_FILE);
	cinema::Filename found;
	if (!named.IsPopulated())
	{
		problem = FormatString("Splat \"@\": Octane's Gaussian Splat has no file; it shows nothing.", name);
		return false;
	}
	if (!cinema::GenerateTexturePath(doc ? doc->GetDocumentPath() : cinema::Filename(), named, cinema::Filename(), &found) || !found.IsPopulated())
	{
		problem = FormatString("Splat \"@\": the splat file \"@\" of Octane's Gaussian Splat was not found; it shows nothing.", name, named.GetString());
		return false;
	}
	source.path = found.GetString();
	const maxon::Int32 conversion = GetIntParameter(splat, OCTSPLAT_CONVERSION, OCTSPLAT_CONVERSION_ROTATE_Z_180);
	source.turn = GetSplatTurn(conversion == OCTSPLAT_CONVERSION_ROTATE_X_180 ? CYCLESSPLAT_CONVERSION_ROTATE_X_180
		: conversion == OCTSPLAT_CONVERSION_ROTATE_Z_180 ? CYCLESSPLAT_CONVERSION_ROTATE_Z_180 : CYCLESSPLAT_CONVERSION_NONE);
	source.unit = OCTANE_SPLAT_UNIT;
	source.shDegree = 3;
	source.lit = false;
	source.label = name;

	const cinema::BaseContainer& data = splat->GetDataInstanceRef();
	const cinema::BaseContainer* const values = data.GetContainerInstance(OCTANE_NODE_PIN_VALUES);
	const cinema::BaseContainer* const links = data.GetContainerInstance(OCTANE_NODE_PIN_LINKS);
	cinema::Vector tint(1.0);
	if (const cinema::GeData* const stored = values ? values->GetDataPointer(OCTSPLAT_P_TINT) : nullptr)
	{
		if (stored->GetType() == cinema::DA_VECTOR)
			tint = stored->GetVector();
	}
	// (White stays white in every space; left as it is, so that the item's field stays at its default to the last bit.)
	const maxon::Float64 intensity = maxon::Max(PinNumber(values, OCTSPLAT_P_INTENSITY, 1.0), 0.0);
	source.tint = tint == cinema::Vector(1.0) ? cinema::Vector(intensity) : colors.FromRec709(tint) * intensity;
	source.alphaMin = maxon::Clamp01(PinNumber(values, OCTSPLAT_P_ALPHA_MIN, 0.01));

	// What has no counterpart, where it is set away from a new object's value.
	maxon::BaseArray<maxon::String> items;
	if (links && links->GetLink(OCTSPLAT_P_TINT, doc))
	{
		items.Append("the texture in its tint colour (the colour beside it is used)"_s) iferr_return;
	}
	if (PinNumber(values, OCTSPLAT_P_COVARIANCE_BIAS, 0.0) != 0.0 || PinNumber(values, OCTSPLAT_P_COVARIANCE_SCALE, 1.0) != 1.0)
	{
		items.Append("covariance bias and scale"_s) iferr_return;
	}
	if (PinNumber(values, OCTSPLAT_P_COLOR_SPACE, 1.0) != 1.0)
	{
		items.Append("colour space"_s) iferr_return;
	}
	if (PinNumber(values, OCTSPLAT_P_SHADOW_STRENGTH, 0.0) != 0.0)
	{
		items.Append("shadow strength"_s) iferr_return;
	}
	if (PinNumber(values, OCTSPLAT_P_LIGHTING_MODE, 0.0) != 0.0)
	{
		items.Append("lighting mode (the splats are shown as captured)"_s) iferr_return;
	}
	if (PinNumber(values, OCTSPLAT_P_CLIPPING_MODE, 0.0) != 0.0)
	{
		items.Append("clipping"_s) iferr_return;
	}
	if (GetBoolParameter(splat, OCTSPLAT_ANIMATION, false))
	{
		items.Append("numbered file sequence (the file named is shown at every frame)"_s) iferr_return;
	}
	if (items.IsPopulated())
	{
		maxon::String list;
		for (maxon::Int i = 0; i < items.GetCount(); ++i)
			list += (i == 0 ? ""_s : i + 1 == items.GetCount() ? " and "_s : ", "_s) + items[i];
		notes.Append(FormatString("Splat \"@\": not translated of Octane's Gaussian Splat: its @.", name, list)) iferr_return;
	}
	return true;
}

} // namespace cyclesrender
