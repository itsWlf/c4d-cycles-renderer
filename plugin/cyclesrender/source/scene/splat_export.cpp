// SPDX-License-Identifier: Apache-2.0
// What a Cycles Splat object shows, and the `splats` item's matrix and fields (splat_export.h).

#include "c4d.h"

#include "ocyclessplat.h"

#include "parameters.h"
#include "splat_export.h"

namespace cyclesrender
{

maxon::Bool IsSplatSwitchedOn(const cinema::BaseObject* splat)
{
	return splat && splat->GetDeformMode();
}

cinema::Matrix GetSplatTurn(maxon::Int32 conversion)
{
	cinema::Matrix turn;
	if (conversion == CYCLESSPLAT_CONVERSION_ROTATE_X_180)
	{
		turn.sqmat.v2 = cinema::Vector(0.0, -1.0, 0.0);
		turn.sqmat.v3 = cinema::Vector(0.0, 0.0, -1.0);
	}
	else if (conversion == CYCLESSPLAT_CONVERSION_ROTATE_Z_180)
	{
		turn.sqmat.v1 = cinema::Vector(-1.0, 0.0, 0.0);
		turn.sqmat.v2 = cinema::Vector(0.0, -1.0, 0.0);
	}
	return turn;
}

maxon::Float64 GetSplatUnit(const cinema::BaseDocument* doc)
{
	return 1.0 / maxon::Max(Coords::FromDocument(doc).GetScale(), 1e-12);
}

maxon::Bool FindSplatFile(const cinema::BaseObject* splat, const cinema::BaseDocument* doc, cinema::Filename& named, cinema::Filename& found)
{
	named = splat->GetDataInstanceRef().GetFilename(CYCLESSPLAT_FILE);
	if (!named.IsPopulated())
		return false;
	const cinema::Filename folder = doc ? doc->GetDocumentPath() : cinema::Filename();
	return cinema::GenerateTexturePath(folder, named, cinema::Filename(), &found) && found.IsPopulated();
}

maxon::Bool ReadSplatSource(const cinema::BaseObject* splat, const cinema::BaseDocument* doc, const DocumentColors& colors, SplatSource& source, maxon::String& problem)
{
	problem = maxon::String();
	if (!splat)
		return false;
	cinema::Filename named;
	cinema::Filename found;
	if (!FindSplatFile(splat, doc, named, found))
	{
		problem = named.IsPopulated() ? FormatString("Splat \"@\": the splat file \"@\" was not found; it shows nothing.", splat->GetName(), named.GetString())
			: FormatString("Splat \"@\": no splat file is chosen; it shows nothing.", splat->GetName());
		return false;
	}
	const cinema::BaseContainer& data = splat->GetDataInstanceRef();
	source.path = found.GetString();
	source.turn = GetSplatTurn(data.GetInt32(CYCLESSPLAT_CONVERSION, CYCLESSPLAT_CONVERSION_NONE));
	source.unit = GetSplatUnit(doc);
	source.shDegree = maxon::ClampValue(data.GetInt32(CYCLESSPLAT_SH_DEGREE, SPLAT_DEFAULT_SH_DEGREE), maxon::Int32(0), maxon::Int32(3));
	// An animated tint or intensity counts as it is at the document's time (GetParameter), like every animated value.
	const cinema::Vector tint = GetVectorParameter(splat, CYCLESSPLAT_TINT, cinema::Vector(1.0));
	source.tint = colors.Input(tint) * maxon::Max(GetFloatParameter(splat, CYCLESSPLAT_INTENSITY, 1.0), 0.0);
	source.lit = GetBoolParameter(splat, CYCLESSPLAT_LIT, false);
	source.alphaMin = maxon::Clamp01(data.GetFloat(CYCLESSPLAT_ALPHA_MIN, 0.0));
	source.label = splat->GetName();
	return true;
}

cinema::Vector GetSplatLocalPoint(const cinema::Matrix& turn, maxon::Float64 unit, const cinema::Vector& filePoint)
{
	return turn * (cinema::Vector(filePoint.x, filePoint.y, -filePoint.z) * unit);
}

void GetSplatMatrix(const Coords& coords, const cinema::Matrix& mg, const SplatSource& source, maxon::Float64* out)
{
	// Coords::RawMatrix is the rule itself: a point q of the file at m * ((q.x, q.y, -q.z) * unit).
	coords.RawMatrix(mg * source.turn, source.unit, out);
}

void WriteSplatFields(JsonWriter& json, const SplatSource& source)
{
	json.String("path", source.path);
	if (source.shDegree != 3)
		json.Int("sh_degree", source.shDegree);
	if (source.alphaMin > 0.0)
		json.Float("alpha_min", source.alphaMin);
	if (source.materialId.IsPopulated())
	{
		// A material replaces the tint and the switch (protocol): neither is sent.
		json.BeginArray("materials");
		json.String(nullptr, source.materialId);
		json.EndArray();
	}
	else
	{
		if (!(source.tint == cinema::Vector(1.0)))
		{
			const maxon::Float64 tint[3] = { source.tint.x, source.tint.y, source.tint.z };
			json.Floats("tint", tint, 3);
		}
		if (source.lit)
			json.Bool("lit", true);
	}
	json.String("name", source.label);
}

} // namespace cyclesrender
