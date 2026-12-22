// SPDX-License-Identifier: Apache-2.0
// X-Particles' trails as curves, whether an emitter's particles render, and the names of what of X-Particles is not
// translated (xparticles_export.h). Reading order: the trail's width, the curves made from its line objects, the emitter, then
// the notes.

#include "c4d.h"
#include "customgui_inexclude.h"
#include "customgui_splinecontrol.h"
#include "ttexture.h"

#include "../tags/object_tag.h"
#include "curves_export.h"
#include "parameters.h"
#include "redshift_ids.h"
#include "xparticles_export.h"
#include "xparticles_ids.h"

namespace cyclesrender
{

namespace
{

// X-Particles' thickness where its trail records none (mode "None", a new trail's), and with its switch "None" on (measured
// with Redshift 2027.0: Redshift draws such a trail as wide as half, and as the whole, of its own Thickness).
const maxon::Float64 THICKNESS_UNSET = 0.5;
const maxon::Float64 THICKNESS_SWITCHED_OFF = 1.0;

maxon::Bool IsAmong(maxon::Int32 type, const maxon::Int32* types, maxon::Int count)
{
	for (maxon::Int i = 0; i < count; ++i)
	{
		if (types[i] == type)
			return true;
	}
	return false;
}

// A spline parameter's value at @p x (0 to 1), or @p fallback without one.
maxon::Float64 SplineAt(const cinema::SplineData* spline, maxon::Float64 x, maxon::Float64 fallback)
{
	return spline && spline->GetKnotCount() > 0 ? spline->GetPoint(maxon::Clamp01(x)).y : fallback;
}

// A number in 0..1 from a curve's index, the same in every export.
maxon::Float64 Hash01(maxon::UInt64 value)
{
	value = (value ^ (value >> 33)) * 0xFF51AFD7ED558CCDull;
	value = (value ^ (value >> 33)) * 0xC4CEB9FE1A85EC53ull;
	value ^= value >> 33;
	return maxon::Float64(value >> 11) / maxon::Float64(1ull << 53);
}

// How wide an X-Particles trail is drawn (ExportTrail): its settings and its Redshift Object tag's, read once.
class TrailWidth
{
public:
	TrailWidth(SceneWriter& writer, const cinema::BaseDocument* doc, const cinema::BaseObject* trail)
	{
		const maxon::String name = trail->GetName();
		_mode = GetIntParameter(trail, XP_TRAIL_THICKNESS_MODE, XP_TRAIL_THICKNESS_MODE_NONE);
		_value = GetFloatParameter(trail, XP_TRAIL_THICKNESS_VALUE, 5.0);
		_variation = maxon::Max(0.0, GetFloatParameter(trail, XP_TRAIL_THICKNESS_VALUE_VAR, 0.0));
		_switchedOff = GetBoolParameter(trail, XP_TRAIL_THICKNESS_NONE, false);
		_splineData = GetParameterData(trail, XP_TRAIL_THICKNESS_SPLINE);
		_spline = _splineData.GetCustomDataType<cinema::SplineData>();
		if (!_switchedOff && (_mode == XP_TRAIL_THICKNESS_MODE_RADIUS || _mode == XP_TRAIL_THICKNESS_MODE_RADIUS_VARIABLE))
		{
			// The particles' radius: the emitter's (each particle's own is read from X-Particles' Python module only).
			const cinema::BaseList2D* const emitter = GetParameterData(trail, XP_TRAIL_EMITTER_LINK).GetLink(doc);
			_value = GetFloatParameter(emitter, XP_EMITTER_RADIUS, _value);
			if (!emitter || GetFloatParameter(emitter, XP_EMITTER_RADIUS_VAR, 0.0) > 0.0 || _mode == XP_TRAIL_THICKNESS_MODE_RADIUS_VARIABLE)
			{
				writer.Warn(FormatString("Trail \"@\": its thickness follows each particle's radius, which is not read yet; every trail is as wide as the "
					"emitter's particle radius, @.", name, _value));
			}
		}
		if (!_switchedOff && _mode == XP_TRAIL_THICKNESS_MODE_SHADER)
		{
			writer.Warn(FormatString("Trail \"@\": its thickness shader is not evaluated; the trail is as wide as its Thickness value, @.", name, _value));
		}
		if (GetIntParameter(trail, XP_TRAIL_COLOUR_MODE, XP_TRAIL_COLOUR_MODE_MONO) != XP_TRAIL_COLOUR_MODE_MONO)
		{
			writer.Warn(FormatString("Trail \"@\": its colours per point are not translated; the trail renders in its material.", name));
		}
		if (!_switchedOff && _mode == XP_TRAIL_THICKNESS_MODE_SET && _variation > 0.0)
		{
			writer.Warn(FormatString("Trail \"@\": the Variation of its Thickness gives each trail a random width of its own, not X-Particles'; in an animation the "
				"widths can change places when particles are born or die.", name));
		}
		// Redshift's Object tag on the trail: its curve thickness and its scale along the curve count as Redshift counts them.
		if (const cinema::BaseTag* const tag = trail->GetTag(REDSHIFT_OBJECT_TAG))
		{
			_redshift = GetIntParameter(tag, REDSHIFT_OBJECT_CURVE_MODE, REDSHIFT_OBJECT_CURVE_MODE_NONE);
			if (_redshift != REDSHIFT_OBJECT_CURVE_MODE_NONE)
			{
				_thickness = maxon::Max(0.0, GetFloatParameter(tag, REDSHIFT_OBJECT_CURVE_THICKNESS, 1.0));
				_scaleData = GetParameterData(tag, REDSHIFT_OBJECT_CURVE_SCALE);
				_scale = _scaleData.GetCustomDataType<cinema::SplineData>();
			}
			if (_redshift == REDSHIFT_OBJECT_CURVE_MODE_MESH_BOX || _redshift == REDSHIFT_OBJECT_CURVE_MODE_MESH_STRIP)
			{
				writer.Warn(FormatString("Trail \"@\": its Redshift Object tag makes boxes or strips of it; it renders as round curves of the same width.", name));
			}
		}
	}

	// The whole width at @p along (0 at the trail's oldest point, 1 at the particle, by length) of the curve @p curve (its place
	// among the cache's segments: the cache names no particle, so a variation cannot stay with one).
	maxon::Float64 At(maxon::Float64 along, maxon::Int curve) const
	{
		maxon::Float64 own = THICKNESS_UNSET;
		if (_switchedOff)
			own = THICKNESS_SWITCHED_OFF;
		else if (_mode == XP_TRAIL_THICKNESS_MODE_SET)
			own = maxon::Max(0.0, _value + _variation * (2.0 * Hash01(maxon::UInt64(curve) + 1) - 1.0));
		else if (_mode == XP_TRAIL_THICKNESS_MODE_SPLINE)
			own = maxon::Max(0.0, SplineAt(_spline, along, 1.0));
		else if (_mode != XP_TRAIL_THICKNESS_MODE_NONE)
			own = _value;
		maxon::Float64 redshift = _thickness * maxon::Max(0.0, SplineAt(_scale, along, 1.0));
		if (_redshift == REDSHIFT_OBJECT_CURVE_MODE_MESH_CONE)
			redshift *= 1.0 - maxon::Clamp01(along);
		return own * redshift;
	}

private:
	maxon::Int32 _mode = XP_TRAIL_THICKNESS_MODE_NONE;
	maxon::Float64 _value = 5.0;
	maxon::Float64 _variation = 0.0;
	maxon::Bool _switchedOff = false;
	cinema::GeData _splineData;                     // holds what _spline points into
	const cinema::SplineData* _spline = nullptr;
	maxon::Int32 _redshift = REDSHIFT_OBJECT_CURVE_MODE_NONE;
	maxon::Float64 _thickness = 1.0;
	cinema::GeData _scaleData;
	const cinema::SplineData* _scale = nullptr;
};

// One segment of a line object: its points, where they are, which line it belongs to.
struct TrailSegment
{
	const cinema::Vector* points = nullptr;
	maxon::Int count = 0;
	cinema::Matrix mg;       // of its line object
};

// Every line object in @p op and below it (a trail's cache: the cache itself, measured), each one's deformed copy if it has one.
maxon::Result<void> CollectSegments(cinema::BaseObject* op, const cinema::Matrix& parent, maxon::BaseArray<TrailSegment>& segments)
{
	iferr_scope;
	for (; op; op = op->GetNext())
	{
		const cinema::Matrix mg = parent * op->GetMl();
		cinema::BaseObject* const deformed = op->GetDeformCache();
		const cinema::BaseObject* const line = deformed && deformed->GetType() == Oline ? deformed : op;
		if (line->GetType() == Oline)
		{
			const cinema::LineObject* const object = static_cast<const cinema::LineObject*>(line);
			const cinema::Vector* const points = object->GetPointR();
			const cinema::Segment* const parts = object->GetSegmentR();
			const maxon::Int pointCount = object->GetPointCount();
			const maxon::Int partCount = object->GetSegmentCount();
			maxon::Int first = 0;
			for (maxon::Int i = 0; points && parts && i < partCount; ++i)
			{
				const maxon::Int count = parts[i].cnt;
				if (count < 0 || first + count > pointCount)
					break;
				if (count >= 2)
				{
					segments.Append(TrailSegment { points + first, count, mg }) iferr_return;
				}
				first += count;
			}
			// A line object without segments is one.
			if (points && partCount == 0 && pointCount >= 2)
			{
				segments.Append(TrailSegment { points, pointCount, mg }) iferr_return;
			}
		}
		CollectSegments(op->GetDown(), mg, segments) iferr_return;
	}
	return maxon::OK;
}

} // namespace

maxon::Int32 GetEmitterParticleMode(const cinema::BaseObject* emitter)
{
	const cinema::BaseTag* const tag = emitter ? emitter->GetTag(REDSHIFT_OBJECT_TAG) : nullptr;
	return tag ? GetIntParameter(tag, REDSHIFT_OBJECT_PARTICLE_MODE, REDSHIFT_OBJECT_PARTICLE_MODE_NONE) : REDSHIFT_OBJECT_PARTICLE_MODE_NONE;
}

const cinema::BaseTag* GetCycles4DInstanceTag(const cinema::BaseObject* emitter)
{
	return emitter ? emitter->GetTag(XP_CYCLES4D_INSTANCE_TAG) : nullptr;
}

EMITTER_SPHERES GetEmitterSpheres(const cinema::BaseObject* emitter)
{
	if (const cinema::BaseTag* const cycles = FindParticlesTag(emitter))
		return ParticlesAsSpheres(cycles) ? EMITTER_SPHERES::CYCLES_TAG : EMITTER_SPHERES::OFF_CYCLES_TAG;
	if (GetEmitterParticleMode(emitter) != REDSHIFT_OBJECT_PARTICLE_MODE_NONE)
		return EMITTER_SPHERES::REDSHIFT;
	if (GetCycles4DInstanceTag(emitter))
		return EMITTER_SPHERES::CYCLES4D;
	if (emitter && emitter->GetTag(REDSHIFT_OBJECT_TAG))
		return EMITTER_SPHERES::OFF_REDSHIFT;
	return EMITTER_SPHERES::BARE;
}

maxon::Bool EmitterParticlesRender(const cinema::BaseObject* emitter)
{
	const EMITTER_SPHERES spheres = GetEmitterSpheres(emitter);
	return spheres != EMITTER_SPHERES::OFF_CYCLES_TAG && spheres != EMITTER_SPHERES::OFF_REDSHIFT;
}

maxon::Float64 GetEmitterParticleScale(const cinema::BaseObject* emitter)
{
	switch (GetEmitterSpheres(emitter))
	{
		case EMITTER_SPHERES::CYCLES_TAG:
			return ParticleSizeMultiplier(FindParticlesTag(emitter));
		case EMITTER_SPHERES::REDSHIFT:
			return maxon::Max(0.0, GetFloatParameter(emitter->GetTag(REDSHIFT_OBJECT_TAG), REDSHIFT_OBJECT_PARTICLE_SCALE, 1.0));
		case EMITTER_SPHERES::CYCLES4D:
			return maxon::Max(0.0, GetFloatParameter(GetCycles4DInstanceTag(emitter), XP_CYCLES4D_INSTANCE_SIZE, 1.0));
		default:
			return 1.0;
	}
}

maxon::Float64 GetCycles4DSizeVariation(const cinema::BaseObject* emitter, maxon::Int32& seed)
{
	const cinema::BaseTag* const tag = GetCycles4DInstanceTag(emitter);
	if (!tag || GetEmitterSpheres(emitter) != EMITTER_SPHERES::CYCLES4D)
		return 0.0;
	seed = GetIntParameter(tag, XP_CYCLES4D_INSTANCE_SEED, 1234);
	return maxon::Max(GetFloatParameter(tag, XP_CYCLES4D_INSTANCE_SIZE_VAR, 0.0), 0.0);
}

void VaryCycles4DSizes(maxon::Float32* radii, const maxon::Float32* ids, maxon::Int count, maxon::Float64 variation, maxon::Int32 seed)
{
	// A number in [0, 1) from a hash of the id, the seed and a stream (SplitMix64's finaliser, its top 53 bits).
	const auto draw = [seed](maxon::Float32 id, maxon::UInt64 stream) -> maxon::Float64
	{
		maxon::UInt64 x = (maxon::UInt64(maxon::Int64(id)) * 0x9E3779B97F4A7C15ULL) ^ (maxon::UInt64(maxon::UInt32(seed)) << 32) ^ (stream * 0xD1B54A32D192ED03ULL);
		x ^= x >> 30;
		x *= 0xBF58476D1CE4E5B9ULL;
		x ^= x >> 27;
		x *= 0x94D049BB133111EBULL;
		x ^= x >> 31;
		return maxon::Float64(x >> 11) / 9007199254740992.0;
	};
	for (maxon::Int i = 0; i < count; ++i)
	{
		// u is the mean of two uniform numbers: Cycles 4D's spread (measured: standard deviation 0.19 and 0.21, a triangle's 0.204).
		const maxon::Float32 id = ids ? ids[i] : maxon::Float32(i);
		const maxon::Float64 u = 0.5 * (draw(id, 1) + draw(id, 2));
		radii[i] = maxon::Float32(maxon::Float64(radii[i]) * maxon::Max(0.0, 1.0 + variation * (u - 0.5)));
	}
}

void NoteCycles4DInstance(SceneWriter& writer, const cinema::BaseObject* emitter, maxon::Bool variation)
{
	const cinema::BaseTag* const tag = GetCycles4DInstanceTag(emitter);
	if (!tag || GetEmitterSpheres(emitter) != EMITTER_SPHERES::CYCLES4D)
		return;
	const maxon::String name = emitter->GetName();
	const cinema::GeData objects = GetParameterData(tag, XP_CYCLES4D_INSTANCE_OBJECTS);
	const cinema::InExcludeData* const list = objects.GetCustomDataType<cinema::InExcludeData>();
	if (list && list->GetObjectCount() > 0)
	{
		writer.Warn(FormatString("Emitter \"@\": its Cycles 4D Instance tag places objects on the particles; they render as spheres of their radius "
			"times its Size Multiplier.", name));
	}
	if (GetFloatParameter(tag, XP_CYCLES4D_INSTANCE_SIZE_VAR, 0.0) > 0.0 && variation)
	{
		writer.Warn(FormatString("Emitter \"@\": its Cycles 4D Instance tag's Size Variation is a look-alike: each sphere is the radius times the Size "
			"Multiplier times 1 + variation x (u - 1/2), u a random number of its own, as in Cycles 4D, but not Cycles 4D's number.", name));
	}
	else if (GetFloatParameter(tag, XP_CYCLES4D_INSTANCE_SIZE_VAR, 0.0) > 0.0)
	{
		writer.Warn(FormatString("Emitter \"@\": its Cycles 4D Instance tag's Size Variation is not translated; every sphere is the particle's radius "
			"times the Size Multiplier.", name));
	}
}

maxon::Bool IsTrailInputOfParent(const cinema::BaseObject* trail)
{
	const cinema::BaseObject* const up = trail ? trail->GetUp() : nullptr;
	if (!up || !up->GetDeformMode())
		return false;
	const maxon::Int32 info = up->GetInfo();
	return (info & OBJECT_GENERATOR) != 0 && (info & OBJECT_INPUT) != 0;
}

maxon::Result<maxon::Bool> ExportTrail(SceneWriter& writer, const Coords& coords, cinema::BaseDocument* doc, cinema::BaseObject* trail,
	const cinema::Matrix& mg, const maxon::String& id, const maxon::String& materialId)
{
	iferr_scope;
	cinema::BaseObject* const cache = trail ? trail->GetCache() : nullptr;
	if (!cache)
		return false;
	maxon::BaseArray<TrailSegment> segments;
	CollectSegments(cache, mg, segments) iferr_return;
	maxon::Int perCurve = 0;
	for (const TrailSegment& segment : segments)
		perCurve = maxon::Max(perCurve, segment.count);
	if (segments.IsEmpty() || perCurve < 2)
		return false;

	const TrailWidth width(writer, doc, trail);
	maxon::BaseArray<cinema::Vector> points;
	maxon::BaseArray<maxon::Float64> widths;
	points.EnsureCapacity(segments.GetCount() * perCurve) iferr_return;
	widths.EnsureCapacity(segments.GetCount() * perCurve) iferr_return;
	maxon::BaseArray<maxon::Float64> lengths;   // from the oldest point to each point
	for (maxon::Int curve = 0; curve < segments.GetCount(); ++curve)
	{
		const TrailSegment& segment = segments[curve];
		const maxon::Int n = segment.count;
		lengths.Resize(n) iferr_return;
		lengths[0] = 0.0;
		for (maxon::Int i = 1; i < n; ++i)
			lengths[i] = lengths[i - 1] + (segment.points[i] - segment.points[i - 1]).GetLength();
		const maxon::Float64 total = lengths[n - 1];
		const auto add = [&](maxon::Int i, maxon::Float64 fraction) -> maxon::Result<void>
		{
			iferr_scope;
			const cinema::Vector local = i + 1 < n ? segment.points[i] + (segment.points[i + 1] - segment.points[i]) * fraction : segment.points[i];
			const maxon::Float64 length = i + 1 < n ? lengths[i] + (lengths[i + 1] - lengths[i]) * fraction : lengths[i];
			const maxon::Float64 along = total > 0.0 ? length / total : (maxon::Float64(i) + fraction) / maxon::Float64(n - 1);
			points.Append(segment.mg * local) iferr_return;
			widths.Append(width.At(along, curve)) iferr_return;
			return maxon::OK;
		};
		// The points a shorter segment lacks, spread over its pieces by count: piece i gets floor((i + 1) * extra / pieces) -
		// floor(i * extra / pieces) of them, evenly between its two ends.
		const maxon::Int extra = perCurve - n;
		const maxon::Int pieces = n - 1;
		for (maxon::Int i = 0; i < pieces; ++i)
		{
			add(i, 0.0) iferr_return;
			const maxon::Int inside = (i + 1) * extra / pieces - i * extra / pieces;
			for (maxon::Int k = 1; k <= inside; ++k)
			{
				add(i, maxon::Float64(k) / maxon::Float64(inside + 1)) iferr_return;
			}
		}
		add(n - 1, 0.0) iferr_return;
	}
	return ExportCurves(writer, coords, id, perCurve, points, widths, materialId);
}

// --- What is not translated --------------------------------------------------------------------------------------------

namespace
{

maxon::Result<void> AddName(maxon::BaseArray<maxon::String>& names, const maxon::String& name)
{
	iferr_scope;
	if (!names.Contains(name))
	{
		names.Append(name) iferr_return;
	}
	return maxon::OK;
}

// "\"a\"", "\"a\" and \"b\"", "\"a\", \"b\", \"c\" and 4 more".
maxon::String Quoted(const maxon::BaseArray<maxon::String>& names)
{
	const maxon::Int shown = maxon::Min(names.GetCount(), maxon::Int(3));
	maxon::String text;
	for (maxon::Int i = 0; i < shown; ++i)
	{
		if (i > 0)
			text += (i == shown - 1 && names.GetCount() == shown) ? " and "_s : ", "_s;
		text += "\""_s + names[i] + "\""_s;
	}
	if (names.GetCount() > shown)
		text += FormatString(" and @ more", names.GetCount() - shown);
	return text;
}

} // namespace

maxon::Result<void> XParticlesNotes::Note(const cinema::BaseObject* op, const cinema::BaseDocument* doc)
{
	iferr_scope;
	const maxon::Int32 type = op->GetType();
	// Switched off (its green check): it makes nothing and moves nothing, so nothing of it is missing. An emitter keeps being
	// asked for its particles, though: what X-Particles leaves it holding then was not looked at.
	if (!op->GetDeformMode())
	{
		if (type == XP_EMITTER && !_emittersOff.Contains(op))
		{
			_emittersOff.Append(op) iferr_return;
		}
		return maxon::OK;
	}
	// The parameter that links the emitter whose particles the object makes geometry of.
	const maxon::Int32 link = type == XP_GENERATOR ? XP_GENERATOR_EMITTER_LINK : type == XP_SPRITE ? XP_SPRITE_EMITTER_LINK
		: type == XP_TRAIL ? XP_TRAIL_EMITTER_LINK : type == XP_PLANAR_MESHER ? XP_PLANAR_MESHER_EMITTER_LINK : NOTOK;
	if (type == XP_EMITTER)
	{
		if (!_emitters.Contains(op))
		{
			_emitters.Append(op) iferr_return;
		}
	}
	else if (IsAmong(type, XP_MESHERS, SIZEOF(XP_MESHERS) / SIZEOF(XP_MESHERS[0])))
	{
		AddName(_meshers, op->GetName()) iferr_return;
	}
	else if (IsAmong(type, XP_FLUIDS, SIZEOF(XP_FLUIDS) / SIZEOF(XP_FLUIDS[0])))
	{
		AddName(_fluids, op->GetName()) iferr_return;
	}
	else if (IsAmong(type, XP_SMOKE, SIZEOF(XP_SMOKE) / SIZEOF(XP_SMOKE[0])))
	{
		AddName(_smoke, op->GetName()) iferr_return;
	}
	if (link != NOTOK)
	{
		const cinema::BaseList2D* const emitter = GetParameterData(op, link).GetLink(doc);
		if (emitter && emitter->IsInstanceOf(Obase) && !_linked.Contains(static_cast<const cinema::BaseObject*>(emitter)))
		{
			_linked.Append(static_cast<const cinema::BaseObject*>(emitter)) iferr_return;
		}
	}
	for (const cinema::BaseTag* tag = op->GetFirstTag(); tag; tag = tag->GetNext())
	{
		if (tag->GetType() == XP_CLOTH_TAG)
		{
			AddName(_cloth, op->GetName()) iferr_return;
		}
		const cinema::BaseMaterial* const material = tag->IsInstanceOf(Ttexture) ? static_cast<const cinema::TextureTag*>(tag)->GetMaterial() : nullptr;
		if (material && IsAmong(material->GetType(), XP_MATERIALS, SIZEOF(XP_MATERIALS) / SIZEOF(XP_MATERIALS[0])))
		{
			AddName(_materials, material->GetName()) iferr_return;
		}
	}
	return maxon::OK;
}

maxon::Bool XParticlesNotes::IsLinked(const cinema::BaseObject* emitter) const
{
	return _linked.Contains(emitter);
}

maxon::Result<void> XParticlesNotes::Append(maxon::BaseArray<maxon::String>& notes) const
{
	iferr_scope;
	// Emitters whose own particles a tag switches off (0.4.0). A Redshift Object tag in "Disabled" on an emitter that
	// something links is not named: what is made of its particles renders, as before.
	maxon::BaseArray<maxon::String> offByCycles;
	maxon::BaseArray<maxon::String> offByRedshift;
	for (const cinema::BaseObject* const emitter : _emitters)
	{
		const EMITTER_SPHERES spheres = GetEmitterSpheres(emitter);
		if (spheres == EMITTER_SPHERES::OFF_CYCLES_TAG)
		{
			AddName(offByCycles, emitter->GetName()) iferr_return;
		}
		else if (spheres == EMITTER_SPHERES::OFF_REDSHIFT && !_linked.Contains(emitter))
		{
			AddName(offByRedshift, emitter->GetName()) iferr_return;
		}
	}
	const auto one = [](const maxon::BaseArray<maxon::String>& names, const maxon::Char* single, const maxon::Char* plural) -> maxon::String
	{
		return maxon::String(names.GetCount() == 1 ? single : plural);
	};
	// Emitters switched off by their green check that render what they hold all the same (a bare one that something links does not).
	maxon::BaseArray<maxon::String> offButRendered;
	for (const cinema::BaseObject* const emitter : _emittersOff)
	{
		if (EmitterParticlesRender(emitter) && !(GetEmitterSpheres(emitter) == EMITTER_SPHERES::BARE && _linked.Contains(emitter)))
		{
			AddName(offButRendered, emitter->GetName()) iferr_return;
		}
	}
	if (offButRendered.IsPopulated())
	{
		notes.Append(FormatString("X-Particles: the @ @ @ switched off (the green check); particles @ still @ are rendered (switch @ render dot off to hide them).",
			one(offButRendered, "emitter", "emitters"), Quoted(offButRendered), one(offButRendered, "is", "are"), one(offButRendered, "it", "they"),
			one(offButRendered, "holds", "hold"), one(offButRendered, "its", "their"))) iferr_return;
	}
	if (offByCycles.IsPopulated())
	{
		notes.Append(FormatString("X-Particles: the particles of the @ @ are not rendered: \"Render Particles as Spheres\" is off on @ Cycles Object "
			"@.", one(offByCycles, "emitter", "emitters"), Quoted(offByCycles), one(offByCycles, "its", "their"), one(offByCycles, "tag", "tags"))) iferr_return;
	}
	if (offByRedshift.IsPopulated())
	{
		notes.Append(FormatString("X-Particles: the particles of the @ @ are not rendered: @ Redshift Object @ particle mode \"Disabled\", "
			"as in Redshift (a Cycles Object tag on the emitter with \"Render Particles as Spheres\" renders them).", one(offByRedshift, "emitter", "emitters"),
			Quoted(offByRedshift), one(offByRedshift, "its", "their"), one(offByRedshift, "tag is in", "tags are in"))) iferr_return;
	}
	if (_meshers.IsPopulated())
	{
		notes.Append(FormatString("X-Particles: the @ @ @ not translated as such; what @ renders as ordinary geometry (not tested with a mesh "
			"made).", one(_meshers, "mesher", "meshers"), Quoted(_meshers), one(_meshers, "is", "are"), one(_meshers, "its cache holds", "their caches hold"))) iferr_return;
	}
	if (_fluids.IsPopulated())
	{
		notes.Append(FormatString("X-Particles: the @ @ @ not translated as such; the particles @ @ or @ belong to emitters and render as theirs do, "
			"a surface or volume of @ own is not rendered.", one(_fluids, "fluid", "fluids"), Quoted(_fluids), one(_fluids, "is", "are"),
			one(_fluids, "it", "they"), one(_fluids, "moves", "move"), one(_fluids, "makes", "make"), one(_fluids, "its", "their"))) iferr_return;
	}
	if (_smoke.IsPopulated())
	{
		notes.Append(FormatString("X-Particles: ExplosiaFX @ @ not translated; @ smoke and fire are not rendered.", Quoted(_smoke), one(_smoke, "is", "are"),
			one(_smoke, "its", "their"))) iferr_return;
	}
	if (_cloth.IsPopulated())
	{
		notes.Append(FormatString("X-Particles: the cloth @ on @ @ not translated; @ as Cinema 4D holds @ (not tested with a cloth "
			"simulation).", one(_cloth, "tag", "tags"), Quoted(_cloth), one(_cloth, "is", "are"), one(_cloth, "the object renders", "the objects render"),
			one(_cloth, "it", "them"))) iferr_return;
	}
	if (_materials.IsPopulated())
	{
		notes.Append(FormatString("X-Particles: the @ @ @ not translated; where @ worn, the console's line for that material says what stands in.",
			one(_materials, "material", "materials"), Quoted(_materials), one(_materials, "is", "are"), one(_materials, "it is", "one is"))) iferr_return;
	}
	return maxon::OK;
}

} // namespace cyclesrender
