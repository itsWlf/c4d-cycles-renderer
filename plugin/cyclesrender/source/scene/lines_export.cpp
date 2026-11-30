// SPDX-License-Identifier: Apache-2.0
// The Line Art tab as a `lines` item (lines_export.h).
//
// The bridge does the work (bridge/c4d_bridge/scene/lines.py): Blender's Grease Pencil Line Art computes
// the lines of the named objects as the camera sees them, the whole scene hiding what is behind it. What
// is decided here: which objects, which edges, the colour in the space Blender calculates in, the width
// in metres (or the pixels, which the bridge turns into metres at the objects' distance from the camera
// the render looks through), and a custom camera's place and lens as a `camera` item's fields.

#include "c4d.h"

#include "tcyclesobject.h"

#include "../ids.h"
#include "../tags/object_tag.h"
#include "lines_export.h"
#include "parameters.h"
#include "scene_writer.h"

namespace cyclesrender
{

static maxon::Bool IsCamera(const cinema::BaseList2D* object)
{
	// Orscamera is the camera Cinema 4D creates by default; it is no instance of Ocamera.
	return object && (object->IsInstanceOf(Ocamera) || object->GetType() == Orscamera);
}

maxon::Bool IsLineArtOn(const cinema::BaseTag* tag)
{
	return tag && tag->GetType() == ID_OBJECT_TAG && GetBoolParameter(tag, CYCLESOBJECT_LINEART_ENABLE, false);
}

LineArtValues LineArtValues::Read(const cinema::BaseTag* tag, const cinema::BaseDocument* doc)
{
	LineArtValues values;
	values.color = GetVectorParameter(tag, CYCLESOBJECT_LINEART_COLOR, cinema::Vector(0.0));
	values.opacity = maxon::ClampValue(GetFloatParameter(tag, CYCLESOBJECT_LINEART_OPACITY, 1.0), 0.0, 1.0);
	values.usePixels = GetBoolParameter(tag, CYCLESOBJECT_LINEART_USE_PIXELS, true);
	values.pixels = GetFloatParameter(tag, CYCLESOBJECT_LINEART_PIXELS, 2.0);
	values.width = GetFloatParameter(tag, CYCLESOBJECT_LINEART_WIDTH, 1.0);
	values.contour = GetBoolParameter(tag, CYCLESOBJECT_LINEART_CONTOUR, true);
	values.crease = GetBoolParameter(tag, CYCLESOBJECT_LINEART_CREASE, true);
	values.creaseAngle = GetFloatParameter(tag, CYCLESOBJECT_LINEART_CREASE_ANGLE, LINEART_CREASE_ANGLE_DEFAULT);
	values.intersection = GetBoolParameter(tag, CYCLESOBJECT_LINEART_INTERSECTION, true);
	values.material = GetBoolParameter(tag, CYCLESOBJECT_LINEART_MATERIAL, false);
	values.hidden = maxon::ClampValue(GetIntParameter(tag, CYCLESOBJECT_LINEART_HIDDEN, 0), maxon::Int32(0), maxon::Int32(128));
	values.custom = GetIntParameter(tag, CYCLESOBJECT_LINEART_CAMERA_MODE, CYCLESOBJECT_LINEART_CAMERA_ACTIVE) == CYCLESOBJECT_LINEART_CAMERA_CUSTOM;
	if (values.custom)
	{
		const cinema::BaseList2D* const link = GetParameterData(tag, CYCLESOBJECT_LINEART_CAMERA).GetLink(doc);
		if (IsCamera(link))
			values.camera = static_cast<const cinema::BaseObject*>(link);
	}
	return values;
}

maxon::UInt64 LineArtValues::Hash() const
{
	const maxon::Float64 numbers[] = { color.x, color.y, color.z, opacity, usePixels ? pixels : -width, creaseAngle,
		maxon::Float64(contour) + 2.0 * crease + 4.0 * intersection + 8.0 * material + 16.0 * custom, maxon::Float64(hidden) };
	maxon::UInt64 hash = HashBytes(reinterpret_cast<const maxon::Char*>(numbers), sizeof(numbers), 0x6C696E6573ull);
	const maxon::UInt64 cameraKey = camera ? camera->GetGUID() : 0;
	return HashBytes(reinterpret_cast<const maxon::Char*>(&cameraKey), sizeof(cameraKey), hash);
}

maxon::Result<void> ExportLines(SceneWriter& writer, const Coords& coords, const DocumentColors& colors, const maxon::String& id,
	const LineArtValues& values, const maxon::BaseArray<maxon::String>& objects, const maxon::BaseArray<maxon::String>& ignore,
	const CameraFraming& framing)
{
	JsonWriter& json = writer.BeginItem("lines", id);
	json.BeginArray("objects");
	for (const maxon::String& object : objects)
		json.String(nullptr, object);
	json.EndArray();
	if (!ignore.IsEmpty())
	{
		json.BeginArray("ignore");
		for (const maxon::String& object : ignore)
			json.String(nullptr, object);
		json.EndArray();
	}
	const cinema::Vector color = colors.Input(values.color);
	const maxon::Float64 rgb[3] = { color.x, color.y, color.z };
	json.Floats("color", rgb, 3);
	json.Float("opacity", values.opacity);
	// The whole width of a line, in pixels of the picture or in metres.
	if (values.usePixels)
		json.Float("pixels", maxon::Max(values.pixels, 0.01));
	else
		json.Float("width", maxon::Max(coords.Length(values.width), 1e-6));
	json.BeginObject("edges");
	json.Bool("contour", values.contour);
	json.Bool("crease", values.crease);
	json.Bool("intersection", values.intersection);
	json.Bool("material", values.material);
	json.EndObject();
	json.Float("crease_angle", values.creaseAngle);
	if (values.hidden > 0)
	{
		json.BeginArray("occlusion");
		json.Int(nullptr, 0);
		json.Int(nullptr, values.hidden);
		json.EndArray();
	}
	if (values.camera)
	{
		// The custom camera, as the render would look through it; its id is the camera's, so that the items
		// of several tags that name it look through one camera object.
		json.BeginObject("camera");
		json.String("id", "linecam_"_s + maxon::String::HexToString(values.camera->GetGUID(), false));
		WriteCameraFields(json, coords, CameraValues::Read(values.camera), framing);
		json.EndObject();
	}
	writer.EndItem();
	return maxon::OK;
}

} // namespace cyclesrender
