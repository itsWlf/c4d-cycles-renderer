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

// Whether a digit stands in the file name @p name before its extension.
static maxon::Bool HasDigitBeforeExtension(const maxon::String& name)
{
	maxon::Int end = NOTOK;
	if (!name.FindLast('.', &end))
		end = name.GetLength();
	for (maxon::Int i = 0; i < end; ++i)
	{
		if (name[i] >= '0' && name[i] <= '9')
			return true;
	}
	return false;
}

maxon::Result<maxon::Bool> ReadOctaneSplatSource(const cinema::BaseObject* splat, const cinema::BaseDocument* doc, const DocumentColors& colors, SplatSource& source,
	maxon::BaseArray<maxon::String>& notes, maxon::String& problem)
{
	iferr_scope;
	problem = maxon::String();
	if (!splat)
		return false;
	const maxon::String name = splat->GetName();
	// The file: the one named, or with "Enable Animation" the file of the document's frame (octane_ids.h: what Octane does
	// with its start and end frame, playback and offset, measured). Octane shows nothing for a file that is missing.
	SplatSequence sequence;
	sequence.on = GetBoolParameter(splat, OCTSPLAT_ANIMATION, false);
	sequence.first = GetIntParameter(splat, OCTSPLAT_ANIM_START, 0);
	sequence.last = GetIntParameter(splat, OCTSPLAT_ANIM_END, 0);
	sequence.offset = GetIntParameter(splat, OCTSPLAT_ANIM_OFFSET, 0);
	const maxon::Int32 playback = GetIntParameter(splat, OCTSPLAT_ANIM_PLAYBACK, OCTSPLAT_PLAYBACK_LOOP);
	sequence.outside = playback == OCTSPLAT_PLAYBACK_LOOP ? CYCLESSPLAT_SEQUENCE_OUTSIDE_LOOP
		: playback == OCTSPLAT_PLAYBACK_PINGPONG ? CYCLESSPLAT_SEQUENCE_OUTSIDE_PINGPONG : CYCLESSPLAT_SEQUENCE_OUTSIDE_HOLD;
	sequence.holdMissing = false;
	SplatFrameFile file;
	const maxon::Bool shown = FindSplatFrameFile(GetFilenameParameter(splat, OCTSPLAT_FILE), sequence, doc, file);
	// (No line for a sequence whose file has no number in its name: Octane shows that file at every frame too, measured. A name
	// with a number that was not taken for the frame's has one too long to read: that is said.)
	maxon::String aside;
	DescribeSplatFrameFile(name, " of Octane's Gaussian Splat"_s, file, problem, aside);
	if (shown && file.unnumbered && HasDigitBeforeExtension(file.named.GetFileString()))
	{
		notes.Append(FormatString("Splat \"@\": the number in the file name \"@\" has more digits than a frame number is read with (nine); the file itself is shown at every frame.",
			name, file.named.GetFileString())) iferr_return;
	}
	if (!shown)
		return false;
	const cinema::Filename found = file.found;
	source.path = found.GetString();
	const maxon::Int32 conversion = GetIntParameter(splat, OCTSPLAT_CONVERSION, OCTSPLAT_CONVERSION_ROTATE_Z_180);
	source.turn = GetSplatTurn(conversion == OCTSPLAT_CONVERSION_ROTATE_X_180 ? CYCLESSPLAT_CONVERSION_ROTATE_X_180
		: conversion == OCTSPLAT_CONVERSION_ROTATE_Z_180 ? CYCLESSPLAT_CONVERSION_ROTATE_Z_180 : CYCLESSPLAT_CONVERSION_NONE);
	source.unit = OCTANE_SPLAT_UNIT;
	// Degree 3 is the most a splat file holds: every degree of the file is shown (octane_splat.h).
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
