// SPDX-License-Identifier: Apache-2.0
// Redshift's view in a document with Basic colour management (redshift_view.h). The measurements behind it are in
// docs/reference/c4d-sdk.md, "Redshift's view in a document with Basic colour management".

#include "c4d.h"
#include "ddoc.h"
#include "maxon/parallelfor.h"
#include "vpcyclesrender.h"

#include "../platform/environment.h"
#include "../sdk_compat.h"
#include "document_colors.h"
#include "environment_export.h"
#include "light_export.h"
#include "parameters.h"
#include "redshift_ids.h"
#include "redshift_view.h"

namespace cyclesrender
{

// A parameter that is a string or a file name, as text.
static maxon::String GetTextParameter(const cinema::BaseList2D* node, maxon::Int32 id)
{
	const cinema::GeData data = GetParameterData(node, id);
	if (data.GetType() == cinema::DA_STRING)
		return data.GetString();
	if (data.GetType() == cinema::DA_FILENAME)
		return data.GetFilename().GetString();
	return maxon::String();
}

// Whether @p path names a file that is there.
static maxon::Bool FileExists(const maxon::String& path)
{
	return path.IsPopulated() && cinema::GeFExist(cinema::Filename(path));
}

// The OCIO configuration Redshift reads. Its setting "$OCIO" (the default) is the environment variable OCIO, and
// without one Redshift's own configuration, res/core/Data/OCIO/config.ocio beside Redshift's module (measured: every
// scene looked at says "$OCIO", no OCIO variable was set, and the view Redshift bakes is that file's). Any other setting
// is the file it names. Empty, with @p problem said, when the file is not found.
static maxon::String RedshiftConfigPath(const cinema::BaseVideoPost* post, maxon::String& problem)
{
	const maxon::String setting = GetTextParameter(post, REDSHIFT_RENDERER_OCIO_CONFIG);
	if (setting.IsPopulated() && setting != "$OCIO"_s)
	{
		if (FileExists(setting))
			return setting;
		problem = FormatString("Redshift's OCIO configuration \"@\" (its Render Settings, Color Management) was not found.", setting);
		return maxon::String();
	}
	char variable[2048];
	if (platform::GetEnvironmentText("OCIO", variable, sizeof(variable)))
	{
		const maxon::String path(variable);
		if (FileExists(path))
			return path;
		problem = FormatString("The OCIO configuration \"@\" that the environment variable OCIO names, which Redshift reads, was not found.", path);
		return maxon::String();
	}
	if (cinema::BasePlugin* const plugin = cinema::FindPlugin(REDSHIFT_RENDERER, cinema::PLUGINTYPE::VIDEOPOST))
	{
		const cinema::Filename own = plugin->GetFilename().GetDirectory() + cinema::Filename("res"_s) + cinema::Filename("core"_s) +
			cinema::Filename("Data"_s) + cinema::Filename("OCIO"_s) + cinema::Filename("config.ocio"_s);
		if (cinema::GeFExist(own))
			return own.GetString();
	}
	const maxon::String resolved = GetTextParameter(post, REDSHIFT_RENDERER_OCIO_CONFIG_RESOLVED);
	if (FileExists(resolved))
		return resolved;
	problem = "Redshift's own OCIO configuration (res\\core\\Data\\OCIO\\config.ocio beside Redshift's module) was not found."_s;
	return maxon::String();
}

maxon::String RedshiftViewChoice::Key() const
{
	if (!acts)
		return maxon::String();
	return FormatString("@|@|@|@|@|@", config, space, display, view, compensate, problem);
}

maxon::Bool CanApplyRedshiftView(const cinema::BaseDocument* doc)
{
	if (!doc)
		return false;
	const DocumentColors colors(doc);
	// Basic with Linear Workflow: Blender's picture holds linear Rec.709. (Without Linear Workflow it holds the sRGB
	// numbers Cinema 4D calculates with; Redshift applies its view there too, to colours it does not decode, measured,
	// but how the Picture Viewer and the IPR should show that was not, so it is not built.)
	return !colors.IsOcio() && colors.IsLinear() && IsSetUpForRedshift(doc);
}

RedshiftViewChoice GetRedshiftView(const cinema::BaseDocument* doc, const cinema::BaseContainer& settings)
{
	RedshiftViewChoice choice;
	// A scene saved before the switch existed has no value for it: the default, on.
	if (!settings.GetBool(CYCLES_REDSHIFT_VIEW, true) || !CanApplyRedshiftView(doc))
		return choice;
	const cinema::BaseVideoPost* const post = FindRedshiftRenderer(doc);
	choice.acts = true;
	choice.space = GetTextParameter(post, REDSHIFT_RENDERER_OCIO_RENDER_SPACE);
	choice.display = GetTextParameter(post, REDSHIFT_RENDERER_OCIO_DISPLAY);
	choice.view = GetTextParameter(post, REDSHIFT_RENDERER_OCIO_VIEW);
	if (choice.space.IsEmpty())
		choice.space = "ACEScg"_s;
	if (choice.display.IsEmpty())
		choice.display = "sRGB"_s;
	if (choice.view.IsEmpty())
		choice.view = "ACES 1.0 SDR-video"_s;
	// Measured: on, Redshift writes the display value sRGB-decoded, so that the Picture Viewer's sRGB curve shows it;
	// off, as it is (the Picture Viewer then shows it through the curve once more). (Multi-Pass on with the switch on
	// and Multi-Pass off with it off give the same numbers: all four combinations show its effect.)
	choice.compensate = GetBoolParameter(post, REDSHIFT_RENDERER_OCIO_COMPENSATE, true);
	choice.config = RedshiftConfigPath(post, choice.problem);
	return choice;
}

RedshiftView::~RedshiftView()
{
	Release();
}

void RedshiftView::Release()
{
	if (_converter)
		DeleteObj(_converter);
	_converter = nullptr;
	cinema::BaseDocument::Free(_doc);
}

maxon::Result<void> RedshiftView::Prepare(const RedshiftViewChoice& choice)
{
	iferr_scope;

	const maxon::String key = choice.Key();
	if (key == _key && (_converter || _problem.IsPopulated()))
	{
		if (_converter)
			return maxon::OK;
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, _problem);
	}
	Release();
	_key = key;
	_problem = maxon::String();
	_decode = choice.compensate;
	if (!choice.acts)
	{
		_problem = "Redshift's view does not apply to this document."_s;
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, _problem);
	}
	if (choice.problem.IsPopulated() || !FileExists(choice.config))
	{
		_problem = FormatString("@ Redshift's view is not applied to the picture.",
			choice.problem.IsPopulated() ? choice.problem : FormatString("Redshift's OCIO configuration \"@\" was not found.", choice.config));
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, _problem);
	}

	// A document of its own with OCIO colour management and Redshift's configuration (measured: Cinema 4D's converter
	// of such a document gives the view of PyOpenColorIO with the same file, and a file it cannot read leaves the
	// document on Cinema 4D's default configuration, which the names below then do not match).
	_doc = cinema::BaseDocument::Alloc();
	if (!_doc)
		return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
	_doc->SetParameter(ConstDescIDLevel(cinema::DOCUMENT_COLOR_MANAGEMENT), cinema::DOCUMENT_COLOR_MANAGEMENT_OCIO, cinema::DESCFLAGS_SET::NONE);
	_doc->SetParameter(ConstDescIDLevel(cinema::DOCUMENT_OCIO_CONFIG), cinema::Filename(choice.config), cinema::DESCFLAGS_SET::NONE);
	_doc->UpdateOcioColorSpaces();
	SetOcioColorSpaceNames(_doc, choice.space, choice.display, choice.view);

	maxon::CString render;
	maxon::CString display;
	maxon::CString view;
	maxon::CString thumbnails;
	_doc->GetActiveOcioColorSpacesNames(render, display, view, thumbnails);
	if (maxon::String(render) != choice.space || maxon::String(display) != choice.display || maxon::String(view) != choice.view)
	{
		_problem = FormatString("Redshift's view \"@\" of the display \"@\" with the rendering space \"@\" is not in its OCIO configuration \"@\" "
			"(Cinema 4D chose \"@\", \"@\", \"@\"): it is not applied.", choice.view, choice.display, choice.space, choice.config,
			maxon::String(view), maxon::String(display), maxon::String(render));
		Release();
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, _problem);
	}
	// Linear Rec.709 into the rendering space: for ACEScg (Redshift's default) by the matrix
	// OCIO's configurations use (the plugin's own, document_colors.h), measured equal to Cinema 4D 2027's
	// OCIO_LINEAR_TO_RENDERING ((0.8, 0.3, 0.1) to (0.5971, 0.3324, 0.1363)); Cinema 4D 2024's OCIO_LINEAR_TO_RENDERING
	// sRGB-decodes and clips instead (measured: 0.214 became 0.0377, 2 became 1), so it serves only for another space.
	_acescg = choice.space == "ACEScg"_s;
	iferr (_converter = InitOcioConverter(_doc, nullptr))
		_converter = nullptr;
	if (!_converter || !_converter->IsOcioConverter())
	{
		_problem = FormatString("Redshift's view \"@\" could not be set up from its OCIO configuration \"@\": it is not applied.", choice.view, choice.config);
		Release();
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, _problem);
	}
	return maxon::OK;
}

void RedshiftView::Apply(cinema::Vector32* colors, maxon::Int count) const
{
	if (!_converter || !colors || count <= 0)
		return;
	// In pieces over the cores: the converter is const (OCIO's processors are made for that), and a whole
	// picture through it takes long enough to be worth it.
	static const maxon::Int PIECE = 8192;
	const cinema::OcioConverter* const converter = _converter;
	const maxon::Bool decode = _decode;
	const maxon::Bool acescg = _acescg;
	auto piece = [colors, count, converter, decode, acescg](maxon::Int index)
	{
		cinema::Vector32* const first = colors + index * PIECE;
		const maxon::Int length = maxon::Min(PIECE, count - index * PIECE);
		// Linear Rec.709 into the rendering space (Prepare), then through the view to the display's encoded values.
		if (acescg)
		{
			for (maxon::Int i = 0; i < length; ++i)
			{
				const cinema::Vector converted = Rec709ToAcescg(cinema::Vector(first[i]));
				first[i] = cinema::Vector32(maxon::Float32(converted.x), maxon::Float32(converted.y), maxon::Float32(converted.z));
			}
		}
		else
		{
			converter->TransformColors(first, length, cinema::COLORSPACETRANSFORMATION::OCIO_LINEAR_TO_RENDERING);
		}
		converter->TransformColors(first, length, cinema::COLORSPACETRANSFORMATION::OCIO_RENDERING_TO_VIEW);
		for (maxon::Int i = 0; decode && i < length; ++i)
		{
			cinema::Vector32& color = first[i];
			color.x = maxon::Float32(SrgbToLinear(maxon::Max(color.x, 0.0f)));
			color.y = maxon::Float32(SrgbToLinear(maxon::Max(color.y, 0.0f)));
			color.z = maxon::Float32(SrgbToLinear(maxon::Max(color.z, 0.0f)));
		}
	};
	maxon::ParallelFor::Dynamic(0, (count + PIECE - 1) / PIECE, piece);
}

maxon::String RedshiftView::Announcement(const RedshiftViewChoice& choice)
{
	return FormatString("Redshift's view \"@\" (display \"@\", OCIO configuration \"@\") is applied to the picture, as Redshift shows a "
		"document with Basic colour management; the render passes and the file Blender writes stay scene-linear (Render Settings, Scene "
		"Translation, Redshift, \"View in Basic Color Management\").", choice.view, choice.display, choice.config);
}

} // namespace cyclesrender
