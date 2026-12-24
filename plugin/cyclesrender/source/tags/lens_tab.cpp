// SPDX-License-Identifier: Apache-2.0
// The lens simulation on the Cycles Camera tag's Lens tab (lens_tab.h). Reading order: the presets, then what the tab shows
// and greys out, then the parameters the tag does not store.

#include "c4d.h"
#include "tcyclescamera.h"

#include "../scene/camera_export.h"
#include "../scene/lens_simulation.h"
#include "camera_tag.h"
#include "lens_tab.h"

namespace cyclesrender
{

// A value a preset gives: a setting of the model "Adjustable", or the Depth of Field tab's Ratio.
struct LensPresetValue
{
	maxon::Int32 id;
	maxon::Float64 value;		///< as the tag stores it
};

// A preset of the menu CYCLESCAMERA_LENSSIM_PRESET: the settings it moves away from their defaults. Every other setting
// that makes the lens what it is (not how its colours are rendered, not the split diopter's own) gets its default, and the
// Depth of Field tab's Ratio 1: a preset is a whole lens, so choosing one after another leaves nothing of the first.
struct LensPreset
{
	maxon::Int32 number;
	const LensPresetValue* values;
	maxon::Int count;
};

// The presets' values are this project's own, found by rendering (docs/reference/blender.md, "Lens simulation"): each is a
// look that the settings make together, named by what it is. None is taken from a product.
// Discs with a bright rim behind the focus (spherical aberration corrected too far), cut to cat's eyes towards the corners.
static const LensPresetValue PRESET_SOAP_BUBBLE[] = { { CYCLESCAMERA_LENSSIM_SPHERICAL, 0.7 }, { CYCLESCAMERA_LENSSIM_VIGNETTING, 0.8 },
	{ CYCLESCAMERA_LENSSIM_VIGNETTING_SCALE, 1.05 } };
// The blur drawn round the picture's middle.
static const LensPresetValue PRESET_SWIRL[] = { { CYCLESCAMERA_LENSSIM_SWIRL, 0.7 }, { CYCLESCAMERA_LENSSIM_VIGNETTING, 1.0 },
	{ CYCLESCAMERA_LENSSIM_FIELD_CURVATURE, 0.6 }, { CYCLESCAMERA_LENSSIM_SPHERICAL, 0.25 } };
// A sharp core in a glow (spherical aberration left in), which stopping down takes away.
static const LensPresetValue PRESET_SOFT_FOCUS[] = { { CYCLESCAMERA_LENSSIM_SPHERICAL, -2.0 } };
// A fast lens of old: soft discs, a little swirl and colour, darker corners.
static const LensPresetValue PRESET_VINTAGE[] = { { CYCLESCAMERA_LENSSIM_SPHERICAL, -0.4 }, { CYCLESCAMERA_LENSSIM_VIGNETTING, 0.9 },
	{ CYCLESCAMERA_LENSSIM_VIGNETTING_SCALE, 1.05 }, { CYCLESCAMERA_LENSSIM_SWIRL, 0.25 }, { CYCLESCAMERA_LENSSIM_CHROMATIC_LONGITUDINAL, 0.1 },
	{ CYCLESCAMERA_LENSSIM_BARREL, 0.02 } };
// Upright ovals (the Depth of Field tab's Ratio), barrel distortion, colour fringes towards the sides.
static const LensPresetValue PRESET_ANAMORPHIC[] = { { CYCLESCAMERA_DOF_RATIO, 2.0 }, { CYCLESCAMERA_LENSSIM_BARREL, 0.05 },
	{ CYCLESCAMERA_LENSSIM_VIGNETTING, 0.4 }, { CYCLESCAMERA_LENSSIM_CHROMATIC_LATERAL, 0.1 } };
// Rings: the second mirror stands in the light's way.
static const LensPresetValue PRESET_MIRROR_LENS[] = { { CYCLESCAMERA_LENSSIM_OBSTRUCTION, 0.45 } };
// Strong optical vignetting and nothing else.
static const LensPresetValue PRESET_CATS_EYE[] = { { CYCLESCAMERA_LENSSIM_VIGNETTING, 1.2 } };
// One plastic lens: sharp in the middle only, dark and coloured corners, bent lines.
static const LensPresetValue PRESET_TOY_CAMERA[] = { { CYCLESCAMERA_LENSSIM_FIELD_CURVATURE, 1.5 }, { CYCLESCAMERA_LENSSIM_ASTIGMATISM, 0.8 },
	{ CYCLESCAMERA_LENSSIM_SPHERICAL, -0.8 }, { CYCLESCAMERA_LENSSIM_BARREL, 0.08 }, { CYCLESCAMERA_LENSSIM_VIGNETTING, 0.6 },
	{ CYCLESCAMERA_LENSSIM_NATURAL_VIGNETTING, 1.0 }, { CYCLESCAMERA_LENSSIM_CHROMATIC_LATERAL, 0.5 } };

// In the menu's order; the first whose values the tag has is the one shown.
static const LensPreset LENS_PRESETS[] =
{
	{ CYCLESCAMERA_LENSSIM_PRESET_NEUTRAL, nullptr, 0 },
	{ CYCLESCAMERA_LENSSIM_PRESET_SOAP_BUBBLE, PRESET_SOAP_BUBBLE, SIZEOF(PRESET_SOAP_BUBBLE) / SIZEOF(LensPresetValue) },
	{ CYCLESCAMERA_LENSSIM_PRESET_SWIRL, PRESET_SWIRL, SIZEOF(PRESET_SWIRL) / SIZEOF(LensPresetValue) },
	{ CYCLESCAMERA_LENSSIM_PRESET_SOFT_FOCUS, PRESET_SOFT_FOCUS, SIZEOF(PRESET_SOFT_FOCUS) / SIZEOF(LensPresetValue) },
	{ CYCLESCAMERA_LENSSIM_PRESET_VINTAGE, PRESET_VINTAGE, SIZEOF(PRESET_VINTAGE) / SIZEOF(LensPresetValue) },
	{ CYCLESCAMERA_LENSSIM_PRESET_ANAMORPHIC, PRESET_ANAMORPHIC, SIZEOF(PRESET_ANAMORPHIC) / SIZEOF(LensPresetValue) },
	{ CYCLESCAMERA_LENSSIM_PRESET_MIRROR_LENS, PRESET_MIRROR_LENS, SIZEOF(PRESET_MIRROR_LENS) / SIZEOF(LensPresetValue) },
	{ CYCLESCAMERA_LENSSIM_PRESET_CATS_EYE, PRESET_CATS_EYE, SIZEOF(PRESET_CATS_EYE) / SIZEOF(LensPresetValue) },
	{ CYCLESCAMERA_LENSSIM_PRESET_TOY_CAMERA, PRESET_TOY_CAMERA, SIZEOF(PRESET_TOY_CAMERA) / SIZEOF(LensPresetValue) },
};

// What a preset leaves alone: how the colours are rendered, and the split diopter's own settings (a preset switches it off).
static const maxon::UInt32 NOT_OF_PRESET = LENSFLAG::NO_PRESET | LENSFLAG::OF_SPLIT;

// The value a preset gives the parameter @p id; @p fallback where it does not name it.
static maxon::Float64 ValueIn(const LensPreset& preset, maxon::Int32 id, maxon::Float64 fallback)
{
	for (maxon::Int i = 0; i < preset.count; ++i)
	{
		if (preset.values[i].id == id)
			return preset.values[i].value;
	}
	return fallback;
}

// A setting's value as the tag's container has it, its default where the container lacks it.
static maxon::Float64 StoredValue(const cinema::BaseContainer& data, const LensSetting& setting)
{
	if (setting.kind == 'b')
		return data.GetBool(setting.id, setting.value != 0.0) ? 1.0 : 0.0;
	if (setting.kind == 'e')
		return maxon::Float64(data.GetInt32(setting.id, maxon::Int32(setting.value)));
	return data.GetFloat(setting.id, setting.value);
}

static void StoreValue(cinema::BaseContainer& data, const LensSetting& setting, maxon::Float64 value)
{
	if (setting.kind == 'b')
		data.SetBool(setting.id, value != 0.0);
	else if (setting.kind == 'e')
		data.SetInt32(setting.id, maxon::Int32(value));
	else
		data.SetFloat(setting.id, value);
}

// Whether a stored number is a preset's: within a millionth of its size, so that one typed or read from a file counts.
static maxon::Bool IsValue(maxon::Float64 stored, maxon::Float64 preset)
{
	return maxon::Abs(stored - preset) <= 1e-6 * maxon::Max(1.0, maxon::Abs(preset));
}

// The preset whose values the tag has, else CYCLESCAMERA_LENSSIM_PRESET_CUSTOM. Derived each time, never stored: a slider moved
// after a preset was chosen shows "Custom" by itself, as Cinema 4D's own preset menus do (a camera's Sensor Size).
static maxon::Int32 GetMatchingLensPreset(const cinema::BaseContainer& data)
{
	for (const LensPreset& preset : LENS_PRESETS)
	{
		maxon::Bool matches = IsValue(data.GetFloat(CYCLESCAMERA_DOF_RATIO, CAMERATAG_DEFAULT::RATIO), ValueIn(preset, CYCLESCAMERA_DOF_RATIO, CAMERATAG_DEFAULT::RATIO));
		for (const LensSetting& setting : GetLensSettings())
		{
			if (!matches)
				break;
			if ((setting.flags & NOT_OF_PRESET) == 0)
				matches = IsValue(StoredValue(data, setting), ValueIn(preset, setting.id, setting.value));
		}
		if (matches)
			return preset.number;
	}
	return CYCLESCAMERA_LENSSIM_PRESET_CUSTOM;
}

// Writes the values of the preset @p number. False for "Custom" and a number no preset has: nothing changed.
static maxon::Bool ApplyLensPreset(cinema::BaseContainer& data, maxon::Int32 number)
{
	for (const LensPreset& preset : LENS_PRESETS)
	{
		if (preset.number != number)
			continue;
		data.SetFloat(CYCLESCAMERA_DOF_RATIO, ValueIn(preset, CYCLESCAMERA_DOF_RATIO, CAMERATAG_DEFAULT::RATIO));
		for (const LensSetting& setting : GetLensSettings())
		{
			if ((setting.flags & NOT_OF_PRESET) == 0)
				StoreValue(data, setting, ValueIn(preset, setting.id, setting.value));
		}
		return true;
	}
	return false;
}

void InitLensTab(cinema::BaseContainer& data)
{
	data.SetInt32(CYCLESCAMERA_LENSSIM_MODEL, CYCLESCAMERA_LENSSIM_MODEL_ADJUSTABLE);
	for (const LensSetting& setting : GetLensSettings())
		StoreValue(data, setting, setting.value);
	data.SetInt32(CYCLESCAMERA_LENSSIM_DESIGN, GetLensDesignNumber(0));
	data.SetFloat(CYCLESCAMERA_LENSSIM_DESIGN_VIGNETTING, 1.0);
	data.SetFloat(CYCLESCAMERA_LENSSIM_DESIGN_CHROMATIC, 1.0);
	data.SetInt32(CYCLESCAMERA_LENSSIM_DESIGN_FRINGES, CYCLESCAMERA_LENSSIM_FRINGES_CLEAN);
}

static void SetHidden(cinema::Description* description, maxon::Int32 id, maxon::Bool hidden)
{
	if (cinema::BaseContainer* const parameter = description->GetParameterI(CreateDescID(cinema::DescLevel(id)), nullptr))
		parameter->SetBool(cinema::DESC_HIDE, hidden);
}

static maxon::Bool IsSimulated(const cinema::BaseContainer& data)
{
	return data.GetInt32(CYCLESCAMERA_LENS_TYPE, CYCLESCAMERA_LENS_TYPE_CAMERA) == CYCLESCAMERA_LENS_TYPE_SIMULATION;
}

static maxon::Bool IsDesignModel(const cinema::BaseContainer& data)
{
	return data.GetInt32(CYCLESCAMERA_LENSSIM_MODEL, CYCLESCAMERA_LENSSIM_MODEL_ADJUSTABLE) == CYCLESCAMERA_LENSSIM_MODEL_DESIGN;
}

// What of the camera the tag sits on decides which settings can do anything: whether it has an aperture (depth of field: the
// tag's own, or where its box is unchecked Redshift's or Octane's of the camera, as the exporter reads it) and its blades.
struct LensAperture
{
	maxon::Bool open = false;
	maxon::Int32 blades = 0;

	static LensAperture Of(const cinema::BaseList2D* tag)
	{
		LensAperture aperture;
		const cinema::BaseObject* const camera = static_cast<const cinema::BaseTag*>(tag)->GetObject();
		if (!camera)
			return aperture;
		const CameraValues values = CameraValues::Read(camera);
		aperture.open = values.dof == CAMERADOF::ON;
		aperture.blades = aperture.open ? values.blades : 0;
		return aperture;
	}
};

void BuildLensDescription(const cinema::BaseList2D* tag, cinema::Description* description)
{
	const cinema::BaseContainer& data = tag->GetDataInstanceRef();
	// The designs, from the generated table; a number this version does not know (a newer one's) is shown as what it is.
	// Whatever the lens type: a script that sets the design is refused a number the menu does not list (measured).
	if (cinema::BaseContainer* const parameter = description->GetParameterI(CreateDescID(cinema::DescLevel(CYCLESCAMERA_LENSSIM_DESIGN)), nullptr))
	{
		cinema::BaseContainer cycle;
		const maxon::Int32 chosen = data.GetType(CYCLESCAMERA_LENSSIM_DESIGN) == cinema::DA_NIL ? GetLensDesignNumber(0) : data.GetInt32(CYCLESCAMERA_LENSSIM_DESIGN);
		maxon::Bool known = false;
		for (maxon::Int i = 0; i < GetLensDesignCount(); ++i)
		{
			cycle.SetString(GetLensDesignNumber(i), GetLensDesignLabel(i));
			known = known || GetLensDesignNumber(i) == chosen;
		}
		if (!known)
			cycle.SetString(chosen, FormatString("Design @ (not in this version)", chosen));
		parameter->SetContainer(cinema::DESC_CYCLE, cycle);
	}
	const maxon::Bool simulated = IsSimulated(data);
	SetHidden(description, CYCLESCAMERA_GROUP_LENSSIM, !simulated);
	if (!simulated)
		return;
	const maxon::Bool design = IsDesignModel(data);
	static const maxon::Int32 OF_ADJUSTABLE[] = { CYCLESCAMERA_LENSSIM_PRESET, CYCLESCAMERA_GROUP_LENSSIM_APERTURE, CYCLESCAMERA_GROUP_LENSSIM_ABERRATIONS,
		CYCLESCAMERA_GROUP_LENSSIM_DISTORTION, CYCLESCAMERA_GROUP_LENSSIM_VIGNETTING, CYCLESCAMERA_GROUP_LENSSIM_COLOR, CYCLESCAMERA_GROUP_LENSSIM_FOCUS };
	for (maxon::Int32 id : OF_ADJUSTABLE)
		SetHidden(description, id, design);
	SetHidden(description, CYCLESCAMERA_GROUP_LENSSIM_DESIGN, !design);
	SetHidden(description, CYCLESCAMERA_LENSSIM_NOTE, LensAperture::Of(tag).open);
}

// The setting of "Adjustable" with the tag's parameter @p id, or nullptr.
static const LensSetting* FindLensSetting(maxon::Int32 id)
{
	for (const LensSetting& setting : GetLensSettings())
	{
		if (setting.id == id)
			return &setting;
	}
	return nullptr;
}

maxon::Bool IsLensParameterEnabled(const cinema::BaseList2D* tag, maxon::Int32 id)
{
	if (id < CYCLESCAMERA_LENSSIM_MODEL || id > CYCLESCAMERA_LENSSIM_DESIGN_FRINGES)
		return true;
	const cinema::BaseContainer& data = tag->GetDataInstanceRef();
	// The colours' menus do nothing without colours to part.
	if (id == CYCLESCAMERA_LENSSIM_DESIGN_FRINGES)
		return data.GetFloat(CYCLESCAMERA_LENSSIM_DESIGN_CHROMATIC, 1.0) > 0.0;
	if (id == CYCLESCAMERA_LENSSIM_FRINGES)
		return data.GetFloat(CYCLESCAMERA_LENSSIM_CHROMATIC_LATERAL, 0.0) != 0.0 || data.GetFloat(CYCLESCAMERA_LENSSIM_CHROMATIC_LONGITUDINAL, 0.0) != 0.0;
	const LensSetting* const setting = FindLensSetting(id);
	if (!setting)
		return true;
	if ((setting->flags & LENSFLAG::OF_SPLIT) != 0 && !data.GetBool(CYCLESCAMERA_LENSSIM_SPLIT, false))
		return false;
	if (id == CYCLESCAMERA_LENSSIM_VIGNETTING_SCALE && data.GetFloat(CYCLESCAMERA_LENSSIM_VIGNETTING, 0.0) <= 0.0)
		return false;
	if ((setting->flags & LENSFLAG::NEEDS_APERTURE) != 0)
	{
		const LensAperture aperture = LensAperture::Of(tag);
		if (!aperture.open || (id == CYCLESCAMERA_LENSSIM_ROUNDNESS && aperture.blades < 3))
			return false;
	}
	return true;
}

maxon::Bool GetLensParameter(const cinema::BaseList2D* tag, maxon::Int32 id, cinema::GeData& data)
{
	if (id < CYCLESCAMERA_LENSSIM_MODEL || id > CYCLESCAMERA_LENSSIM_DESIGN_FRINGES)
		return false;
	const cinema::BaseContainer& values = tag->GetDataInstanceRef();
	if (id == CYCLESCAMERA_LENSSIM_PRESET)
	{
		data = cinema::GeData(GetMatchingLensPreset(values));
		return true;
	}
	if (id == CYCLESCAMERA_LENSSIM_NOTE)
	{
		data = cinema::GeData(IsDesignModel(values) ?
			"Without Depth of Field (the tab of that name) the lens is a pinhole: only the design's distortion shows."_s :
			"Without Depth of Field (the tab of that name) the lens is a pinhole: the greyed settings need an aperture."_s);
		return true;
	}
	// A tag saved before the lens simulation existed has none of its values: their defaults.
	if (values.GetType(id) != cinema::DA_NIL)
		return false;
	if (const LensSetting* const setting = FindLensSetting(id))
	{
		if (setting->kind == 'b')
			data = cinema::GeData(cinema::Int32(setting->value != 0.0 ? 1 : 0));
		else if (setting->kind == 'e')
			data = cinema::GeData(cinema::Int32(setting->value));
		else
			data = cinema::GeData(setting->value);
		return true;
	}
	switch (id)
	{
		case CYCLESCAMERA_LENSSIM_DESIGN: data = cinema::GeData(cinema::Int32(GetLensDesignNumber(0))); return true;
		case CYCLESCAMERA_LENSSIM_DESIGN_VIGNETTING:
		case CYCLESCAMERA_LENSSIM_DESIGN_CHROMATIC: data = cinema::GeData(1.0); return true;
		default: return false;	// the model and the design's fringes read 0, which is their default
	}
}

maxon::Bool SetLensParameter(cinema::BaseList2D* tag, maxon::Int32 id, const cinema::GeData& data)
{
	if (id == CYCLESCAMERA_LENSSIM_NOTE)
		return true;
	if (id != CYCLESCAMERA_LENSSIM_PRESET)
		return false;
	if (ApplyLensPreset(tag->GetDataInstanceRef(), data.GetInt32()))
		tag->SetDirty(cinema::DIRTYFLAGS::DATA);
	return true;
}

} // namespace cyclesrender
