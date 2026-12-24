// SPDX-License-Identifier: Apache-2.0
// The Cycles Camera tag (camera_tag.h). Reading order: Init (the defaults), then what the
// Attribute Manager shows (GetDDescription hides, GetDEnabling greys out), then the Imager tab's
// menu and buttons (tags/imager_tab.h has what they do).

#include "c4d.h"
#include "c4d_resource.h"
#include "c4d_symbols.h"
#include "c4d_tagdata.h"
#include "ocamera.h"

#include "tcyclescamera.h"

#include "../ids.h"
#include "../nodespace/path_commands.h"
#include "../scene/camera_export.h"
#include "camera_tag.h"
#include "focus_picker.h"
#include "imager_tab.h"
#include "lens_tab.h"

// MSG_ITEMTREE_CALLBACK of customgui_itemtree.h, the message a list of the Attribute Manager sends
// its owner (the same number in the four SDKs; only the 2027 SDK declares what comes with it).
static const maxon::Int32 IMAGER_LIST_MESSAGE = 1024875;

namespace cyclesrender
{

// Which settings of the Panorama group each panorama type uses, as on Blender's Lens panel
// (scripts/startup/bl_ui/properties_data_camera.py, DATA_PT_lens).
struct PanoramaSetting
{
	maxon::Int32 id;
	maxon::Int32 types[3];	///< panorama types that show it; NOTOK fills the rest
};

static const PanoramaSetting PANORAMA_SETTINGS[] =
{
	{ CYCLESCAMERA_LENS_FISHEYE_LENS, { CYCLESCAMERA_PANORAMA_FISHEYE_EQUISOLID, NOTOK, NOTOK } },
	{ CYCLESCAMERA_LENS_FISHEYE_FOV, { CYCLESCAMERA_PANORAMA_FISHEYE_EQUIDISTANT, CYCLESCAMERA_PANORAMA_FISHEYE_EQUISOLID,
		CYCLESCAMERA_PANORAMA_FISHEYE_LENS_POLYNOMIAL } },
	{ CYCLESCAMERA_LENS_LATITUDE_MIN, { CYCLESCAMERA_PANORAMA_EQUIRECTANGULAR, NOTOK, NOTOK } },
	{ CYCLESCAMERA_LENS_LATITUDE_MAX, { CYCLESCAMERA_PANORAMA_EQUIRECTANGULAR, NOTOK, NOTOK } },
	{ CYCLESCAMERA_LENS_LONGITUDE_MIN, { CYCLESCAMERA_PANORAMA_EQUIRECTANGULAR, NOTOK, NOTOK } },
	{ CYCLESCAMERA_LENS_LONGITUDE_MAX, { CYCLESCAMERA_PANORAMA_EQUIRECTANGULAR, NOTOK, NOTOK } },
	{ CYCLESCAMERA_LENS_POLYNOMIAL_K0, { CYCLESCAMERA_PANORAMA_FISHEYE_LENS_POLYNOMIAL, NOTOK, NOTOK } },
	{ CYCLESCAMERA_LENS_POLYNOMIAL_K1, { CYCLESCAMERA_PANORAMA_FISHEYE_LENS_POLYNOMIAL, NOTOK, NOTOK } },
	{ CYCLESCAMERA_LENS_POLYNOMIAL_K2, { CYCLESCAMERA_PANORAMA_FISHEYE_LENS_POLYNOMIAL, NOTOK, NOTOK } },
	{ CYCLESCAMERA_LENS_POLYNOMIAL_K3, { CYCLESCAMERA_PANORAMA_FISHEYE_LENS_POLYNOMIAL, NOTOK, NOTOK } },
	{ CYCLESCAMERA_LENS_POLYNOMIAL_K4, { CYCLESCAMERA_PANORAMA_FISHEYE_LENS_POLYNOMIAL, NOTOK, NOTOK } },
	{ CYCLESCAMERA_LENS_CYLINDER_V_MIN, { CYCLESCAMERA_PANORAMA_CENTRAL_CYLINDRICAL, NOTOK, NOTOK } },
	{ CYCLESCAMERA_LENS_CYLINDER_V_MAX, { CYCLESCAMERA_PANORAMA_CENTRAL_CYLINDRICAL, NOTOK, NOTOK } },
	{ CYCLESCAMERA_LENS_CYLINDER_U_MIN, { CYCLESCAMERA_PANORAMA_CENTRAL_CYLINDRICAL, NOTOK, NOTOK } },
	{ CYCLESCAMERA_LENS_CYLINDER_U_MAX, { CYCLESCAMERA_PANORAMA_CENTRAL_CYLINDRICAL, NOTOK, NOTOK } },
	{ CYCLESCAMERA_LENS_CYLINDER_RADIUS, { CYCLESCAMERA_PANORAMA_CENTRAL_CYLINDRICAL, NOTOK, NOTOK } },
};

// The settings under "Override" and the lens types whose picture they change in Blender (measured with 5.3.1:
// docs/reference/blender.md, "Cameras").
static const maxon::UInt32 LENS_PERSPECTIVE = 1, LENS_ORTHOGRAPHIC = 2, LENS_PANORAMA = 4, LENS_FISHEYE_SENSOR = 8, LENS_CUSTOM = 16;

struct OverrideSetting
{
	maxon::Int32 id;
	maxon::UInt32 lenses;
	maxon::Float64 value;	///< its default
};

static const OverrideSetting OVERRIDE_SETTINGS[] =
{
	{ CYCLESCAMERA_LENS_UNIT, LENS_PERSPECTIVE, 0.0 },
	{ CYCLESCAMERA_LENS_FOCAL_LENGTH, LENS_PERSPECTIVE, CAMERATAG_DEFAULT::FOCAL_LENGTH },
	{ CYCLESCAMERA_LENS_FIELD_OF_VIEW, LENS_PERSPECTIVE, CAMERATAG_DEFAULT::FIELD_OF_VIEW },
	{ CYCLESCAMERA_LENS_SENSOR_FIT, LENS_PERSPECTIVE | LENS_ORTHOGRAPHIC | LENS_FISHEYE_SENSOR | LENS_CUSTOM, maxon::Float64(CAMERATAG_DEFAULT::SENSOR_FIT) },
	{ CYCLESCAMERA_LENS_SENSOR_WIDTH, LENS_PERSPECTIVE | LENS_FISHEYE_SENSOR | LENS_CUSTOM, CAMERATAG_DEFAULT::SENSOR_WIDTH },
	{ CYCLESCAMERA_LENS_SENSOR_HEIGHT, LENS_PERSPECTIVE | LENS_FISHEYE_SENSOR | LENS_CUSTOM, CAMERATAG_DEFAULT::SENSOR_HEIGHT },
	{ CYCLESCAMERA_LENS_SHIFT_X, LENS_PERSPECTIVE | LENS_ORTHOGRAPHIC | LENS_PANORAMA | LENS_CUSTOM, 0.0 },
	{ CYCLESCAMERA_LENS_SHIFT_Y, LENS_PERSPECTIVE | LENS_ORTHOGRAPHIC | LENS_PANORAMA | LENS_CUSTOM, 0.0 },
	{ CYCLESCAMERA_LENS_CLIP_START, LENS_PERSPECTIVE | LENS_ORTHOGRAPHIC | LENS_PANORAMA | LENS_CUSTOM, CAMERATAG_DEFAULT::CLIP_START },
	{ CYCLESCAMERA_LENS_CLIP_END, LENS_PERSPECTIVE | LENS_ORTHOGRAPHIC | LENS_PANORAMA | LENS_CUSTOM, CAMERATAG_DEFAULT::CLIP_END },
};

static maxon::Bool IsWholeSetting(maxon::Int32 id)
{
	return id == CYCLESCAMERA_LENS_UNIT || id == CYCLESCAMERA_LENS_SENSOR_FIT;
}

static const OverrideSetting* FindOverrideSetting(maxon::Int32 id)
{
	for (const OverrideSetting& setting : OVERRIDE_SETTINGS)
	{
		if (setting.id == id)
			return &setting;
	}
	return nullptr;
}

static cinema::GeData DefaultOf(const OverrideSetting& setting)
{
	return IsWholeSetting(setting.id) ? cinema::GeData(cinema::Int32(setting.value)) : cinema::GeData(setting.value);
}

// The length of the sensor's side the field of view spans, in millimetres.
static maxon::Float64 FieldOfViewSensor(const cinema::BaseContainer& data)
{
	const maxon::Bool upright = data.GetInt32(CYCLESCAMERA_LENS_SENSOR_FIT, CAMERATAG_DEFAULT::SENSOR_FIT) == CYCLESCAMERA_SENSOR_FIT_VERTICAL;
	return upright ? data.GetFloat(CYCLESCAMERA_LENS_SENSOR_HEIGHT, CAMERATAG_DEFAULT::SENSOR_HEIGHT) :
		data.GetFloat(CYCLESCAMERA_LENS_SENSOR_WIDTH, CAMERATAG_DEFAULT::SENSOR_WIDTH);
}

maxon::Float64 TagFocalLength(const cinema::BaseContainer& data)
{
	if (data.GetInt32(CYCLESCAMERA_LENS_UNIT, CYCLESCAMERA_LENS_UNIT_MILLIMETERS) != CYCLESCAMERA_LENS_UNIT_FOV)
		return data.GetFloat(CYCLESCAMERA_LENS_FOCAL_LENGTH, CAMERATAG_DEFAULT::FOCAL_LENGTH);
	const maxon::Float64 angle = maxon::ClampValue(data.GetFloat(CYCLESCAMERA_LENS_FIELD_OF_VIEW, CAMERATAG_DEFAULT::FIELD_OF_VIEW), 1e-3, 3.1);
	return FieldOfViewSensor(data) * 0.5 / maxon::Tan(angle * 0.5);
}

static void SetHidden(cinema::Description* description, maxon::Int32 id, maxon::Bool hidden)
{
	if (cinema::BaseContainer* const parameter = description->GetParameterI(CreateDescID(cinema::DescLevel(id)), nullptr))
		parameter->SetBool(cinema::DESC_HIDE, hidden);
}

class CameraTag : public cinema::TagData
{
	INSTANCEOF(CameraTag, cinema::TagData)

public:
	static cinema::NodeData* Alloc() { return NewObjClear(CameraTag); }

	virtual cinema::Bool Init(cinema::GeListNode* node, cinema::Bool isCloneInit) override
	{
		cinema::BaseList2D* const item = static_cast<cinema::BaseList2D*>(node);
		if (!item)
			return false;
		if (isCloneInit)
			return true;

		// Blender's defaults: depth of field unchecked, which means none for this camera (the camera's
		// own depth of field then no longer counts); the lens "as the camera".
		cinema::BaseContainer& data = item->GetDataInstanceRef();
		data.SetBool(CYCLESCAMERA_DOF_ENABLE, false);
		data.SetFloat(CYCLESCAMERA_DOF_FOCUS_DISTANCE, CAMERATAG_DEFAULT::FOCUS_DISTANCE);
		data.SetFloat(CYCLESCAMERA_DOF_FSTOP, CAMERATAG_DEFAULT::FSTOP);
		data.SetInt32(CYCLESCAMERA_DOF_BLADES, CAMERATAG_DEFAULT::BLADES);
		data.SetFloat(CYCLESCAMERA_DOF_ROTATION, CAMERATAG_DEFAULT::ROTATION);
		data.SetFloat(CYCLESCAMERA_DOF_RATIO, CAMERATAG_DEFAULT::RATIO);

		data.SetInt32(CYCLESCAMERA_LENS_TYPE, CYCLESCAMERA_LENS_TYPE_CAMERA);
		data.SetFloat(CYCLESCAMERA_LENS_ORTHO_SCALE, CAMERATAG_DEFAULT::ORTHO_SCALE);
		// Blender's default panorama type.
		data.SetInt32(CYCLESCAMERA_LENS_PANORAMA_TYPE, CYCLESCAMERA_PANORAMA_FISHEYE_EQUISOLID);
		data.SetFloat(CYCLESCAMERA_LENS_FISHEYE_FOV, CAMERATAG_DEFAULT::FISHEYE_FOV);
		data.SetFloat(CYCLESCAMERA_LENS_FISHEYE_LENS, CAMERATAG_DEFAULT::FISHEYE_LENS);
		data.SetFloat(CYCLESCAMERA_LENS_LATITUDE_MIN, -CAMERATAG_DEFAULT::LATITUDE);
		data.SetFloat(CYCLESCAMERA_LENS_LATITUDE_MAX, CAMERATAG_DEFAULT::LATITUDE);
		data.SetFloat(CYCLESCAMERA_LENS_LONGITUDE_MIN, -CAMERATAG_DEFAULT::LONGITUDE);
		data.SetFloat(CYCLESCAMERA_LENS_LONGITUDE_MAX, CAMERATAG_DEFAULT::LONGITUDE);
		for (maxon::Int32 i = 0; i < 5; ++i)
			data.SetFloat(CYCLESCAMERA_LENS_POLYNOMIAL_K0 + i, CAMERATAG_DEFAULT::POLYNOMIAL[i]);
		data.SetFloat(CYCLESCAMERA_LENS_CYLINDER_U_MIN, -CAMERATAG_DEFAULT::CYLINDER_U);
		data.SetFloat(CYCLESCAMERA_LENS_CYLINDER_U_MAX, CAMERATAG_DEFAULT::CYLINDER_U);
		data.SetFloat(CYCLESCAMERA_LENS_CYLINDER_V_MIN, -CAMERATAG_DEFAULT::CYLINDER_V);
		data.SetFloat(CYCLESCAMERA_LENS_CYLINDER_V_MAX, CAMERATAG_DEFAULT::CYLINDER_V);
		data.SetFloat(CYCLESCAMERA_LENS_CYLINDER_RADIUS, CAMERATAG_DEFAULT::CYLINDER_RADIUS);
		// The custom lens (0.5.0): a script typed in, as Blender's "Internal", until a file is chosen.
		data.SetInt32(CYCLESCAMERA_LENS_CUSTOM_SOURCE, CYCLESCAMERA_CUSTOM_SOURCE_TEXT);
		// The lens simulation (0.5.0): every setting where it does nothing.
		InitLensTab(data);
		// What the camera supplies (0.5.0): from the camera, until "Override" is ticked.
		data.SetBool(CYCLESCAMERA_LENS_OVERRIDE, false);
		for (const OverrideSetting& setting : OVERRIDE_SETTINGS)
			data.SetData(setting.id, DefaultOf(setting));
		data.SetFloat(CYCLESCAMERA_COLOR_EXPOSURE, CAMERATAG_DEFAULT::EXPOSURE);
		data.SetFloat(CYCLESCAMERA_COLOR_HIGHLIGHT_COMPRESSION, CAMERATAG_DEFAULT::HIGHLIGHT_COMPRESSION);
		data.SetFloat(CYCLESCAMERA_COLOR_GAMMA, CAMERATAG_DEFAULT::GAMMA);
		data.SetFloat(CYCLESCAMERA_COLOR_SATURATION, CAMERATAG_DEFAULT::SATURATION);
		data.SetFloat(CYCLESCAMERA_COLOR_SATURATE_TO_WHITE, CAMERATAG_DEFAULT::SATURATE_TO_WHITE);
		InitImagerTab(data);
		return true;
	}

	// The Lens tab shows what the chosen lens and panorama type use, as Blender's panel does.
	virtual cinema::Bool GetDDescription(const cinema::GeListNode* node, cinema::Description* description, cinema::DESCFLAGS_DESC& flags) const override
	{
		if (!node || !description || !description->LoadDescription(node->GetType()))
			return false;
		flags |= cinema::DESCFLAGS_DESC::LOADED;

		const cinema::BaseContainer& data = static_cast<const cinema::BaseList2D*>(node)->GetDataInstanceRef();
		const maxon::Int32 lens = data.GetInt32(CYCLESCAMERA_LENS_TYPE, CYCLESCAMERA_LENS_TYPE_CAMERA);
		const maxon::Int32 panorama = data.GetInt32(CYCLESCAMERA_LENS_PANORAMA_TYPE, CYCLESCAMERA_PANORAMA_FISHEYE_EQUISOLID);
		// With the camera's own projection the settings of the kind of lens that is (0.5.0).
		CAMERAKIND own = CAMERAKIND::PERSPECTIVE;
		if (lens == CYCLESCAMERA_LENS_TYPE_CAMERA)
		{
			const cinema::BaseObject* const camera = static_cast<const cinema::BaseTag*>(node)->GetObject();
			if (camera)
				own = CameraValues::Read(camera).kind;
		}
		const maxon::Bool parallel = lens == CYCLESCAMERA_LENS_TYPE_ORTHOGRAPHIC || own == CAMERAKIND::ORTHOGRAPHIC;
		SetHidden(description, CYCLESCAMERA_LENS_ORTHO_SCALE, !parallel);
		SetHidden(description, CYCLESCAMERA_GROUP_PANORAMA, lens != CYCLESCAMERA_LENS_TYPE_PANORAMIC);
		// The custom lens (0.5.0): its file or its code, as the source says.
		const maxon::Int32 source = data.GetInt32(CYCLESCAMERA_LENS_CUSTOM_SOURCE, CYCLESCAMERA_CUSTOM_SOURCE_TEXT);
		SetHidden(description, CYCLESCAMERA_GROUP_CUSTOM, lens != CYCLESCAMERA_LENS_TYPE_CUSTOM);
		SetHidden(description, CYCLESCAMERA_LENS_CUSTOM_FILE, source != CYCLESCAMERA_CUSTOM_SOURCE_FILE);
		SetHidden(description, CYCLESCAMERA_LENS_CUSTOM_CODE, source != CYCLESCAMERA_CUSTOM_SOURCE_TEXT);
		for (const PanoramaSetting& setting : PANORAMA_SETTINGS)
		{
			const maxon::Bool used = setting.types[0] == panorama || setting.types[1] == panorama || setting.types[2] == panorama;
			SetHidden(description, setting.id, !used);
		}
		// What the camera supplies: the settings the type reads; focal length or field of view, as the unit says.
		const maxon::Bool ofSensor = panorama == CYCLESCAMERA_PANORAMA_FISHEYE_EQUISOLID || panorama == CYCLESCAMERA_PANORAMA_FISHEYE_LENS_POLYNOMIAL;
		const maxon::UInt32 now = parallel ? LENS_ORTHOGRAPHIC : own == CAMERAKIND::PANORAMIC ? LENS_PANORAMA : lens == CYCLESCAMERA_LENS_TYPE_CUSTOM ? LENS_CUSTOM :
			lens == CYCLESCAMERA_LENS_TYPE_PANORAMIC ? (ofSensor ? LENS_PANORAMA | LENS_FISHEYE_SENSOR : LENS_PANORAMA) : LENS_PERSPECTIVE;
		const maxon::Bool byAngle = data.GetInt32(CYCLESCAMERA_LENS_UNIT, CYCLESCAMERA_LENS_UNIT_MILLIMETERS) == CYCLESCAMERA_LENS_UNIT_FOV;
		for (const OverrideSetting& setting : OVERRIDE_SETTINGS)
		{
			const maxon::Bool other = setting.id == (byAngle ? CYCLESCAMERA_LENS_FOCAL_LENGTH : CYCLESCAMERA_LENS_FIELD_OF_VIEW);
			SetHidden(description, setting.id, other || (setting.lenses & now) == 0);
		}
		// The lens simulation (0.5.0): what its model has, and the designs' menu.
		BuildLensDescription(static_cast<const cinema::BaseList2D*>(node), description);
		// The Imager tab: its menus and every layer's settings come from the table of Blender's effects.
		if (!BuildImagerDescription(static_cast<const cinema::BaseList2D*>(node), description))
			return false;
		return SUPER::GetDDescription(node, description, flags);
	}

	// The depth of field settings count only while "Depth of Field" is checked; the focus distance
	// not while a focus object is set, whose distance counts instead.
	virtual cinema::Bool GetDEnabling(const cinema::GeListNode* node, const cinema::DescID& id, const cinema::GeData& data,
		cinema::DESCFLAGS_ENABLE flags, const cinema::BaseContainer* itemdesc) const override
	{
		const cinema::BaseList2D* const item = static_cast<const cinema::BaseList2D*>(node);
		const maxon::Int32 parameter = id.GetDepth() > 0 ? id[0].id : 0;
		if (item && parameter > CYCLESCAMERA_DOF_ENABLE && parameter <= CYCLESCAMERA_DOF_PICK_FOCUS)
		{
			const cinema::BaseContainer& values = item->GetDataInstanceRef();
			if (!values.GetBool(CYCLESCAMERA_DOF_ENABLE, false))
				return false;
			// The buttons write the distance, so they are greyed out where the distance is.
			if ((parameter == CYCLESCAMERA_DOF_FOCUS_DISTANCE || parameter == CYCLESCAMERA_DOF_TAKE_FOCUS || parameter == CYCLESCAMERA_DOF_PICK_FOCUS)
				&& values.GetObjectLink(CYCLESCAMERA_DOF_FOCUS_OBJECT, item->GetDocument()))
				return false;
		}
		// What the camera supplies: the tag's own values with "Override" only, and of the sensor the side its fit names.
		if (item && parameter == CYCLESCAMERA_LENS_ORTHO_SCALE)
		{
			// The camera's zoom gives the width of its own parallel projection.
			const cinema::BaseContainer& values = item->GetDataInstanceRef();
			if (values.GetInt32(CYCLESCAMERA_LENS_TYPE, CYCLESCAMERA_LENS_TYPE_CAMERA) == CYCLESCAMERA_LENS_TYPE_CAMERA && !values.GetBool(CYCLESCAMERA_LENS_OVERRIDE, false))
				return false;
		}
		if (item && FindOverrideSetting(parameter))
		{
			const cinema::BaseContainer& values = item->GetDataInstanceRef();
			const maxon::Bool upright = values.GetInt32(CYCLESCAMERA_LENS_SENSOR_FIT, CAMERATAG_DEFAULT::SENSOR_FIT) == CYCLESCAMERA_SENSOR_FIT_VERTICAL;
			if (!values.GetBool(CYCLESCAMERA_LENS_OVERRIDE, false) || (parameter == CYCLESCAMERA_LENS_SENSOR_WIDTH && upright) ||
				(parameter == CYCLESCAMERA_LENS_SENSOR_HEIGHT && !upright))
				return false;
		}
		// The lens simulation's settings that do nothing as the tag stands (no aperture, the split diopter off).
		if (item && !IsLensParameterEnabled(item, parameter))
			return false;
		if (item && !IsImagerParameterEnabled(item->GetDataInstanceRef(), parameter))
			return false;
		return SUPER::GetDEnabling(node, id, data, flags, itemdesc);
	}

	// "Take from Camera": the focus distance of the camera the tag sits on, as the camera has it, into
	// the tag's focus distance, in one undo step (camera_tag.h, CameraFocusDistance).
	static void TakeFocusFromCamera(cinema::BaseTag* tag)
	{
		cinema::BaseObject* const camera = tag->GetObject();
		maxon::Float64 distance = 0.0;
		if (!CameraFocusDistance(camera, distance))
		{
			const maxon::String message = FormatString("Cycles Render: \"@\" is not a camera, so the Cycles Camera tag on it has no focus distance to take.",
				camera ? camera->GetName() : maxon::String());
			cinema::StatusSetText(message);
			// (As a value, not as the format: an object's name may hold an "@".)
			ApplicationOutput("@", message);
			return;
		}
		cinema::BaseDocument* const doc = tag->GetDocument();
		if (doc)
		{
			doc->StartUndo();
			doc->AddUndo(cinema::UNDOTYPE::CHANGE_SMALL, tag);
		}
		tag->SetParameter(CreateDescID(cinema::DescLevel(CYCLESCAMERA_DOF_FOCUS_DISTANCE)), cinema::GeData(distance), cinema::DESCFLAGS_SET::NONE);
		if (doc)
			doc->EndUndo();
		cinema::EventAdd();
	}

	// Writes what the camera supplies to the tag's lens into the settings under "Override". False when the tag is on no camera.
	static maxon::Bool StoreCameraLens(cinema::BaseTag* tag)
	{
		cinema::BaseObject* const camera = tag->GetObject();
		maxon::Float64 distance = 0.0;
		if (!CameraFocusDistance(camera, distance))
			return false;
		const CameraLens lens = CameraLens::Of(camera);
		cinema::BaseContainer& data = tag->GetDataInstanceRef();
		data.SetInt32(CYCLESCAMERA_LENS_SENSOR_FIT, CYCLESCAMERA_SENSOR_FIT_HORIZONTAL);
		data.SetFloat(CYCLESCAMERA_LENS_SENSOR_WIDTH, lens.sensorWidth);
		data.SetFloat(CYCLESCAMERA_LENS_SENSOR_HEIGHT, lens.sensorHeight);
		data.SetFloat(CYCLESCAMERA_LENS_FOCAL_LENGTH, lens.focalLength);
		data.SetFloat(CYCLESCAMERA_LENS_FIELD_OF_VIEW, 2.0 * maxon::ATan(lens.sensorWidth * 0.5 / maxon::Max(lens.focalLength, 1e-3)));
		data.SetFloat(CYCLESCAMERA_LENS_SHIFT_X, lens.shiftX);
		data.SetFloat(CYCLESCAMERA_LENS_SHIFT_Y, lens.shiftY);
		data.SetFloat(CYCLESCAMERA_LENS_CLIP_START, lens.clipStart);
		data.SetFloat(CYCLESCAMERA_LENS_CLIP_END, lens.clipEnd);
		// The width of a parallel view is the tag's own with the lens type Orthographic, the camera's with its own projection.
		if (data.GetInt32(CYCLESCAMERA_LENS_TYPE, CYCLESCAMERA_LENS_TYPE_CAMERA) == CYCLESCAMERA_LENS_TYPE_CAMERA && CameraValues::Read(camera, true, false).kind == CAMERAKIND::ORTHOGRAPHIC)
			data.SetFloat(CYCLESCAMERA_LENS_ORTHO_SCALE, lens.parallelWidth);
		tag->SetDirty(cinema::DIRTYFLAGS::DATA);
		return true;
	}

	// The Lens tab's "Take from Camera", in one undo step.
	static void TakeLensFromCamera(cinema::BaseTag* tag)
	{
		cinema::BaseDocument* const doc = tag->GetDocument();
		if (doc)
		{
			doc->StartUndo();
			doc->AddUndo(cinema::UNDOTYPE::CHANGE_SMALL, tag);
		}
		const maxon::Bool taken = StoreCameraLens(tag);
		if (doc)
			doc->EndUndo();
		if (!taken)
			ApplicationOutput("Cycles Render: the Cycles Camera tag is on no camera, so there is no lens to take.");
		cinema::EventAdd();
	}

	// After "Override" was ticked: while none of its values was ever changed they become the camera's, so that the picture stays
	// as it is until one is. After the unit was changed: the other of focal length and field of view says the same lens.
	static void LensParameterWasSet(cinema::BaseTag* tag, maxon::Int32 id)
	{
		cinema::BaseContainer& data = tag->GetDataInstanceRef();
		if (id == CYCLESCAMERA_LENS_OVERRIDE && data.GetBool(CYCLESCAMERA_LENS_OVERRIDE, false))
		{
			for (const OverrideSetting& setting : OVERRIDE_SETTINGS)
			{
				const maxon::Float64 value = IsWholeSetting(setting.id) ? maxon::Float64(data.GetInt32(setting.id, cinema::Int32(setting.value))) : data.GetFloat(setting.id, setting.value);
				if (maxon::Abs(value - setting.value) > 1e-9)
					return;
			}
			StoreCameraLens(tag);
		}
		else if (id == CYCLESCAMERA_LENS_UNIT)
		{
			if (data.GetInt32(CYCLESCAMERA_LENS_UNIT) == CYCLESCAMERA_LENS_UNIT_FOV)
			{
				const maxon::Float64 focal = maxon::Max(data.GetFloat(CYCLESCAMERA_LENS_FOCAL_LENGTH, CAMERATAG_DEFAULT::FOCAL_LENGTH), 1e-3);
				data.SetFloat(CYCLESCAMERA_LENS_FIELD_OF_VIEW, 2.0 * maxon::ATan(FieldOfViewSensor(data) * 0.5 / focal));
			}
			else
			{
				const maxon::Float64 angle = maxon::ClampValue(data.GetFloat(CYCLESCAMERA_LENS_FIELD_OF_VIEW, CAMERATAG_DEFAULT::FIELD_OF_VIEW), 1e-3, 3.1);
				data.SetFloat(CYCLESCAMERA_LENS_FOCAL_LENGTH, FieldOfViewSensor(data) * 0.5 / maxon::Tan(angle * 0.5));
			}
		}
	}

	// The list of the Imager tab reads the layers' description, a Custom layer's menu what the layer is; everything else
	// is read from the container.
	virtual cinema::Bool GetDParameter(const cinema::GeListNode* node, const cinema::DescID& id, cinema::GeData& data, cinema::DESCFLAGS_GET& flags) const override
	{
		const cinema::BaseList2D* const item = static_cast<const cinema::BaseList2D*>(node);
		if (item && id.GetDepth() > 0 && (GetImagerWidget(item, id[0].id, data) || GetImagerMenu(item, id[0].id, data)))
		{
			flags |= cinema::DESCFLAGS_GET::PARAM_GET;
			return true;
		}
		// The lens simulation's preset menu and note, which are not stored, and the defaults of a tag saved before it existed.
		if (item && id.GetDepth() > 0 && GetLensParameter(item, id[0].id, data))
		{
			flags |= cinema::DESCFLAGS_GET::PARAM_GET;
			return true;
		}
		// A tag saved before the settings under "Override" existed: their defaults.
		const OverrideSetting* const setting = item && id.GetDepth() > 0 ? FindOverrideSetting(id[0].id) : nullptr;
		if (setting && item->GetDataInstanceRef().GetType(setting->id) == cinema::DA_NIL)
		{
			data = DefaultOf(*setting);
			flags |= cinema::DESCFLAGS_GET::PARAM_GET;
			return true;
		}
		return SUPER::GetDParameter(node, id, data, flags);
	}

	// The menus of the Imager tab add a layer or change one, its list runs a command; none stores anything.
	virtual cinema::Bool SetDParameter(cinema::GeListNode* node, const cinema::DescID& id, const cinema::GeData& data, cinema::DESCFLAGS_SET& flags) override
	{
		cinema::BaseList2D* const item = static_cast<cinema::BaseList2D*>(node);
		if (item && id.GetDepth() > 0 && (SetImagerMenu(item, id[0].id, data) || SetImagerWidget(item, id[0].id, data, flags, _imagerUndo)))
		{
			flags |= cinema::DESCFLAGS_SET::PARAM_SET;
			return true;
		}
		// A preset of the lens simulation writes the settings it names; the menu itself stores nothing.
		if (item && id.GetDepth() > 0 && SetLensParameter(item, id[0].id, data))
		{
			flags |= cinema::DESCFLAGS_SET::PARAM_SET;
			return true;
		}
		const cinema::Bool set = SUPER::SetDParameter(node, id, data, flags);
		// The list of layers written back by the Attribute Manager: the layers follow it.
		if (set && item && id.GetDepth() > 0)
			SetImagerList(item, id[0].id);
		return set;
	}

	// The Imager tab's buttons, and the values that change what the tab shows.
	virtual cinema::Bool Message(cinema::GeListNode* node, cinema::Int32 type, void* data) override
	{
		cinema::BaseList2D* const item = static_cast<cinema::BaseList2D*>(node);
		if (item && data && type == MSG_DESCRIPTION_COMMAND)
		{
			const cinema::DescriptionCommand* const command = static_cast<const cinema::DescriptionCommand*>(data);
			if (command->_descId.GetDepth() > 0 && command->_descId[0].id == CYCLESCAMERA_DOF_TAKE_FOCUS)
			{
				TakeFocusFromCamera(static_cast<cinema::BaseTag*>(item));
				return true;
			}
			if (command->_descId.GetDepth() > 0 && command->_descId[0].id == CYCLESCAMERA_DOF_PICK_FOCUS)
			{
				StartFocusPick(static_cast<cinema::BaseTag*>(item));
				return true;
			}
			if (command->_descId.GetDepth() > 0 && command->_descId[0].id == CYCLESCAMERA_LENS_TAKE_CAMERA)
			{
				TakeLensFromCamera(static_cast<cinema::BaseTag*>(item));
				return true;
			}
			if (command->_descId.GetDepth() > 0 && RunImagerCommand(item, command->_descId[0].id))
				return true;
		}
		else if (item && data && type == IMAGER_LIST_MESSAGE)
		{
			if (HandleImagerList(item, data))
				return true;
		}
		else if (data && type == MSG_DESCRIPTION_INITUNDO)
		{
			// (Passed on below: Cinema 4D fills the step it has begun.)
			const cinema::DescriptionInitUndo* const begun = static_cast<const cinema::DescriptionInitUndo*>(data);
			if (begun->descid && begun->descid->GetDepth() > 0)
				ImagerUndoWasMade((*begun->descid)[0].id, _imagerUndo);
		}
		else if (item && data && type == MSG_DESCRIPTION_POSTSETPARAMETER)
		{
			const cinema::DescriptionPostSetValue* const set = static_cast<const cinema::DescriptionPostSetValue*>(data);
			if (set->descid && set->descid->GetDepth() > 0)
			{
				ImagerParameterWasSet(item, (*set->descid)[0].id);
				LensParameterWasSet(static_cast<cinema::BaseTag*>(item), (*set->descid)[0].id);
			}
		}
		else if (item && (type == MSG_GETALLASSETS || type == MSG_MULTI_CLEARSUGGESTEDFOLDER))
		{
			// The script of a custom lens is an asset of the scene while the lens reads it: "Save Project with Assets" and
			// Team Render take it along, and after the save only its name is kept, which is then found next to the document
			// or in its "tex" folder.
			cinema::BaseContainer& values = item->GetDataInstanceRef();
			const cinema::Filename file = values.GetFilename(CYCLESCAMERA_LENS_CUSTOM_FILE);
			if (values.GetInt32(CYCLESCAMERA_LENS_TYPE, CYCLESCAMERA_LENS_TYPE_CAMERA) == CYCLESCAMERA_LENS_TYPE_CUSTOM &&
				values.GetInt32(CYCLESCAMERA_LENS_CUSTOM_SOURCE, CYCLESCAMERA_CUSTOM_SOURCE_TEXT) == CYCLESCAMERA_CUSTOM_SOURCE_FILE &&
				file.IsPopulated() && !HasUrlScheme(file))
			{
				if (type == MSG_MULTI_CLEARSUGGESTEDFOLDER)
					values.SetFilename(CYCLESCAMERA_LENS_CUSTOM_FILE, file.GetFile());
				else if (data)
					static_cast<cinema::AssetData*>(data)->Add(file, item, CYCLESCAMERA_LENS_CUSTOM_FILE);
			}
			// So are the files the Imager's layers read.
			if (type == MSG_MULTI_CLEARSUGGESTEDFOLDER || data)
				HandleImagerFiles(item, type == MSG_GETALLASSETS ? static_cast<cinema::AssetData*>(data) : nullptr);
		}
		return SUPER::Message(node, type, data);
	}

private:
	ImagerUndo _imagerUndo;	///< the undo steps of the Imager's list
};

maxon::Bool CameraFocusDistance(const cinema::BaseObject* camera, maxon::Float64& distance)
{
	// Orscamera is the camera Cinema 4D 2027 creates by default; it is no instance of Ocamera.
	if (!camera || !(camera->IsInstanceOf(Ocamera) || camera->GetType() == Orscamera))
		return false;
	// Both keep the focus object under the same id (CAMERAOBJECT_TARGETOBJECT, RSCAMERAOBJECT_TARGETOBJECT).
	cinema::GeData link;
	const cinema::BaseObject* focus = nullptr;
	if (camera->GetParameter(CreateDescID(cinema::DescLevel(CAMERAOBJECT_TARGETOBJECT)), link, cinema::DESCFLAGS_GET::NONE))
		focus = static_cast<const cinema::BaseObject*>(link.GetLinkAtom(camera->GetDocument(), Obase));
	if (focus)
	{
		// Along the view axis, as both cameras measure it (and as the exporter measures the tag's own
		// focus object). Computed here: the Redshift camera's stored distance stayed where it was when
		// only the camera moved (measured, 2027.0.0).
		const cinema::Matrix mg = camera->GetMg();
		distance = maxon::Abs(Dot(mg.sqmat.v3.GetNormalized(), focus->GetMg().off - mg.off));
		return true;
	}
	// The distance the camera keeps (CAMERAOBJECT_TARGETDISTANCE, RSCAMERAOBJECT_FOCUS_DISTANCE: the same
	// id, in document units). The Redshift camera's "Auto Focus Distance" writes the distance to what lies
	// ahead into it when the document is evaluated (measured: 700 for a face 700 ahead).
	cinema::GeData value;
	if (!camera->GetParameter(CreateDescID(cinema::DescLevel(CAMERAOBJECT_TARGETDISTANCE)), value, cinema::DESCFLAGS_GET::NONE) || value.GetType() != cinema::DA_REAL)
		return false;
	distance = value.GetFloat();
	return true;
}

const cinema::BaseTag* FindCameraTag(const cinema::BaseObject* camera)
{
	for (const cinema::BaseTag* tag = camera ? camera->GetFirstTag() : nullptr; tag; tag = tag->GetNext())
	{
		if (tag->GetType() == ID_CAMERA_TAG)
			return tag;
	}
	return nullptr;
}

cinema::Bool RegisterCameraTag()
{
	// A grey icon of its own (tools/make_icons.py, camera_tag): the plugin's hexagon, dark, with a
	// lighter circle.
	cinema::BaseBitmap* icon = cinema::BaseBitmap::Alloc();
	if (icon && icon->Init(cinema::GeGetPluginResourcePath() + cinema::Filename("icons"_s) + cinema::Filename("camera_tag.png"_s)) != cinema::IMAGERESULT::OK)
		cinema::BaseBitmap::Free(icon);
	const cinema::Bool registered = cinema::RegisterTagPlugin(ID_CAMERA_TAG, cinema::GeLoadString(IDS_CAMERA_TAG_NAME), TAG_VISIBLE, CameraTag::Alloc,
		"Tcyclescamera"_s, icon, 0);
	cinema::BaseBitmap::Free(icon);
	return registered;
}

} // namespace cyclesrender
