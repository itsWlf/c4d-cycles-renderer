// SPDX-License-Identifier: Apache-2.0
// The Cycles Object tag (object_tag.h).

#include "c4d.h"
#include "c4d_resource.h"
#include "c4d_symbols.h"
#include "c4d_tagdata.h"
#include "lib_iconcollection.h"

#include "tcyclesobject.h"

#include "../ids.h"
#include "object_tag.h"

namespace cyclesrender
{

class ObjectTag : public cinema::TagData
{
	INSTANCEOF(ObjectTag, cinema::TagData)

public:
	static cinema::NodeData* Alloc() { return NewObjClear(ObjectTag); }

	virtual cinema::Bool Init(cinema::GeListNode* node, cinema::Bool isCloneInit) override
	{
		cinema::BaseList2D* const item = static_cast<cinema::BaseList2D*>(node);
		if (!item)
			return false;
		if (isCloneInit)
			return true;

		// The defaults of Blender's Principled Volume, except that a temperature grid glows
		// (blackbody intensity 1); volume_export.cpp uses the same when an object has no tag.
		cinema::BaseContainer& data = item->GetDataInstanceRef();
		data.SetFloat(CYCLESOBJECT_VOLUME_DENSITY, 1.0);
		data.SetVector(CYCLESOBJECT_VOLUME_COLOR, cinema::Vector(0.5));
		data.SetFloat(CYCLESOBJECT_VOLUME_ANISOTROPY, 0.0);
		data.SetFloat(CYCLESOBJECT_VOLUME_EMISSION_STRENGTH, 0.0);
		data.SetVector(CYCLESOBJECT_VOLUME_EMISSION_COLOR, cinema::Vector(1.0));
		data.SetFloat(CYCLESOBJECT_VOLUME_BLACKBODY, 1.0);
		data.SetFloat(CYCLESOBJECT_VOLUME_TEMPERATURE, 1000.0);

		// Every tab starts switched off, with the values of an object without a tag.
		data.SetBool(CYCLESOBJECT_VOLUME_ENABLE, false);
		data.SetBool(CYCLESOBJECT_VISIBILITY_ENABLE, false);
		for (maxon::Int32 id : { CYCLESOBJECT_VISIBILITY_CAMERA, CYCLESOBJECT_VISIBILITY_DIFFUSE, CYCLESOBJECT_VISIBILITY_GLOSSY,
			CYCLESOBJECT_VISIBILITY_TRANSMISSION, CYCLESOBJECT_VISIBILITY_VOLUME_SCATTER, CYCLESOBJECT_VISIBILITY_SHADOW })
			data.SetBool(id, true);
		data.SetBool(CYCLESOBJECT_VISIBILITY_HOLDOUT, false);
		data.SetBool(CYCLESOBJECT_VISIBILITY_SHADOW_CATCHER, false);
		data.SetBool(CYCLESOBJECT_LINKING_ENABLE, false);
		data.SetInt32(CYCLESOBJECT_LINKING_MODE, CYCLESOBJECT_LINKING_MODE_EXCLUDE);
		data.SetBool(CYCLESOBJECT_SHADOW_LINKING_ENABLE, false);
		data.SetInt32(CYCLESOBJECT_SHADOW_LINKING_MODE, CYCLESOBJECT_SHADOW_LINKING_MODE_EXCLUDE);
		data.SetBool(CYCLESOBJECT_INSTANCES_ENABLE, false);
		data.SetFloat(CYCLESOBJECT_INSTANCES_SCALE, 1.0);
		data.SetBool(CYCLESOBJECT_INSTANCES_USE_RADIUS, false);
		InitLineArt(data);
		// The Particles tab (0.4.0) has no switch of its own: its values are what a tag without them means.
		data.SetBool(CYCLESOBJECT_PARTICLES_SPHERES, true);
		data.SetFloat(CYCLESOBJECT_PARTICLES_SIZE, 1.0);
		data.SetBool(CYCLESOBJECT_TRACE_ENABLE, false);
		data.SetInt32(CYCLESOBJECT_TRACE_MODE, CYCLESOBJECT_TRACE_MODE_EXCLUDE);
		return true;
	}

	// The settings of a tab that is not enabled are greyed out.
	virtual cinema::Bool GetDEnabling(const cinema::GeListNode* node, const cinema::DescID& id, const cinema::GeData& data,
		cinema::DESCFLAGS_ENABLE flags, const cinema::BaseContainer* itemdesc) const override
	{
		const cinema::BaseList2D* const item = static_cast<const cinema::BaseList2D*>(node);
		const maxon::Int32 parameter = id.GetDepth() > 0 ? id[0].id : 0;
		maxon::Int32 enable = 0;
		// The Volume tab's settings lie on both sides of its switch (1010): 1000 to 1009, 1011 and 1012.
		if ((parameter >= CYCLESOBJECT_VOLUME_DENSITY && parameter < CYCLESOBJECT_VOLUME_ENABLE) || parameter == CYCLESOBJECT_VOLUME_TEMPERATURE
			|| parameter == CYCLESOBJECT_VOLUME_FIRE_MODE)
			enable = CYCLESOBJECT_VOLUME_ENABLE;
		else if (parameter > CYCLESOBJECT_VISIBILITY_ENABLE && parameter < CYCLESOBJECT_LINKING_ENABLE)
			enable = CYCLESOBJECT_VISIBILITY_ENABLE;
		else if (parameter > CYCLESOBJECT_LINKING_ENABLE && parameter < CYCLESOBJECT_SHADOW_LINKING_ENABLE)
			enable = CYCLESOBJECT_LINKING_ENABLE;
		else if (parameter > CYCLESOBJECT_SHADOW_LINKING_ENABLE && parameter < CYCLESOBJECT_INSTANCES_ENABLE)
			enable = CYCLESOBJECT_SHADOW_LINKING_ENABLE;
		else if (parameter > CYCLESOBJECT_INSTANCES_ENABLE && parameter < CYCLESOBJECT_LINEART_ENABLE)
			enable = CYCLESOBJECT_INSTANCES_ENABLE;
		else if (parameter > CYCLESOBJECT_LINEART_ENABLE && parameter < CYCLESOBJECT_PARTICLES_SPHERES)
			enable = CYCLESOBJECT_LINEART_ENABLE;
		else if (parameter > CYCLESOBJECT_TRACE_ENABLE && parameter <= CYCLESOBJECT_TRACE_OSL)
			enable = CYCLESOBJECT_TRACE_ENABLE;
		if (item && enable && !item->GetDataInstanceRef().GetBool(enable))
			return false;
		// The Particles tab: the multiplier counts while the particles render as spheres.
		if (item && parameter == CYCLESOBJECT_PARTICLES_SIZE)
			return ParticlesAsSpheres(static_cast<const cinema::BaseTag*>(node));
		// Within the Line Art tab (a value the tag does not hold counts as the exporter counts it): the one width that counts, the angle of creases, the custom camera.
		if (item && enable == CYCLESOBJECT_LINEART_ENABLE)
		{
			const cinema::BaseContainer& values = item->GetDataInstanceRef();
			if (parameter == CYCLESOBJECT_LINEART_PIXELS)
				return values.GetBool(CYCLESOBJECT_LINEART_USE_PIXELS, true);
			if (parameter == CYCLESOBJECT_LINEART_WIDTH)
				return !values.GetBool(CYCLESOBJECT_LINEART_USE_PIXELS, true);
			if (parameter == CYCLESOBJECT_LINEART_CREASE_ANGLE)
				return values.GetBool(CYCLESOBJECT_LINEART_CREASE, true);
			if (parameter == CYCLESOBJECT_LINEART_CAMERA)
				return values.GetInt32(CYCLESOBJECT_LINEART_CAMERA_MODE) == CYCLESOBJECT_LINEART_CAMERA_CUSTOM;
		}
		return SUPER::GetDEnabling(node, id, data, flags, itemdesc);
	}
};

void InitLineArt(cinema::BaseContainer& data)
{
	// Ticked alone, a black outline two pixels wide with the creases and intersections of the objects
	// (0.3.0): visible at any scale of the scene. The crease angle is Blender's default.
	data.SetBool(CYCLESOBJECT_LINEART_ENABLE, false);
	data.SetVector(CYCLESOBJECT_LINEART_COLOR, cinema::Vector(0.0));
	data.SetFloat(CYCLESOBJECT_LINEART_OPACITY, 1.0);
	data.SetBool(CYCLESOBJECT_LINEART_USE_PIXELS, true);
	data.SetFloat(CYCLESOBJECT_LINEART_PIXELS, 2.0);
	data.SetFloat(CYCLESOBJECT_LINEART_WIDTH, 1.0);
	data.SetBool(CYCLESOBJECT_LINEART_CONTOUR, true);
	data.SetBool(CYCLESOBJECT_LINEART_CREASE, true);
	data.SetFloat(CYCLESOBJECT_LINEART_CREASE_ANGLE, LINEART_CREASE_ANGLE_DEFAULT);
	data.SetBool(CYCLESOBJECT_LINEART_INTERSECTION, true);
	data.SetBool(CYCLESOBJECT_LINEART_MATERIAL, false);
	data.SetInt32(CYCLESOBJECT_LINEART_HIDDEN, 0);
	data.SetInt32(CYCLESOBJECT_LINEART_CAMERA_MODE, CYCLESOBJECT_LINEART_CAMERA_ACTIVE);
}

const cinema::BaseTag* FindObjectTag(const cinema::BaseObject* op, maxon::Int32 enableId)
{
	for (; op; op = op->GetUp())
	{
		// An object may carry several of these tags; the first with the tab enabled counts.
		for (const cinema::BaseTag* tag = op->GetFirstTag(); tag; tag = tag->GetNext())
		{
			if (tag->GetType() == ID_OBJECT_TAG && tag->GetDataInstanceRef().GetBool(enableId))
				return tag;
		}
	}
	return nullptr;
}

const cinema::BaseTag* FindParticlesTag(const cinema::BaseObject* op)
{
	return op ? op->GetTag(ID_OBJECT_TAG) : nullptr;
}

maxon::Bool ParticlesAsSpheres(const cinema::BaseTag* tag)
{
	return !tag || tag->GetDataInstanceRef().GetBool(CYCLESOBJECT_PARTICLES_SPHERES, true);
}

maxon::Float64 ParticleSizeMultiplier(const cinema::BaseTag* tag)
{
	return tag ? maxon::Max(0.0, tag->GetDataInstanceRef().GetFloat(CYCLESOBJECT_PARTICLES_SIZE, 1.0)) : 1.0;
}

// The two pictures of the trace sets' switch "Environment Shadow", which its list asks for by number (tcyclesobject.res).
static void RegisterTraceIcons()
{
	const struct
	{
		cinema::Int32 id;
		maxon::String file;
	} icons[] = { { ICON_TRACE_FAR_SHADOW_ON, "trace_far_shadow_on.png"_s }, { ICON_TRACE_FAR_SHADOW_OFF, "trace_far_shadow_off.png"_s } };
	for (const auto& icon : icons)
	{
		// (A list without the picture still works: the switch is then blank.)
		if (!cinema::RegisterIcon(icon.id, cinema::GeGetPluginResourcePath() + cinema::Filename("icons"_s) + cinema::Filename(icon.file)))
			ApplicationOutput("Cycles Render: the icon @ could not be loaded.", icon.file);
	}
}

cinema::Bool RegisterObjectTag()
{
	RegisterTraceIcons();
	// The tag shows the plugin's icon, as the IPR command does; it has none of its own.
	cinema::BaseBitmap* icon = cinema::BaseBitmap::Alloc();
	if (icon && icon->Init(cinema::GeGetPluginResourcePath() + cinema::Filename("icons"_s) + cinema::Filename("cyclesrender.png"_s)) != cinema::IMAGERESULT::OK)
		cinema::BaseBitmap::Free(icon);
	const cinema::Bool registered = cinema::RegisterTagPlugin(ID_OBJECT_TAG, cinema::GeLoadString(IDS_OBJECT_TAG_NAME), TAG_VISIBLE, ObjectTag::Alloc,
		"Tcyclesobject"_s, icon, 0);
	cinema::BaseBitmap::Free(icon);
	return registered;
}

} // namespace cyclesrender
