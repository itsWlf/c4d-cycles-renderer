// SPDX-License-Identifier: Apache-2.0
// Redshift's view in a document with Basic colour management (0.3.0): when it is applied (RedshiftViewChoice,
// GetRedshiftView), and applying it to a picture (RedshiftView). The final render and the IPR's window use it on the
// pictures Blender returns.

#ifndef CYCLESRENDER_REDSHIFT_VIEW_H__
#define CYCLESRENDER_REDSHIFT_VIEW_H__

#include "c4d.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
/// Whether a document's picture gets Redshift's view, and which one.
///
/// Redshift bakes its own OCIO view (its render settings Display 1503 and View 1504, from its OCIO configuration
/// 1501) into the picture of a document with Basic colour management and writes the display value sRGB-decoded (with
/// its "Compensate for View Transform" 1505 on, the default), so that Cinema 4D's Picture Viewer, which shows such a
/// picture through the sRGB curve, shows the view; the passes stay scene-linear (measured:
/// docs/reference/c4d-sdk.md, "Redshift's view in a document with Basic colour management"). Cycles Render does the
/// same when the Render Settings' switch "View in Basic Color Management" (Scene Translation > Redshift) is on, the
/// document's colour management is Basic with Linear Workflow on, and the document is set up for Redshift: Redshift's
/// renderer in its render data and a Redshift light switched on (IsSetUpForRedshift; the renderer alone does not
/// tell, every new document of Cinema 4D 2027 holds it). In an OCIO document Cinema 4D applies the document's view to
/// both renderers' pictures alike, so nothing is done there.
//----------------------------------------------------------------------------------------
struct RedshiftViewChoice
{
	maxon::Bool acts = false;		///< the switch is on and the document is one it acts on
	maxon::String config;				///< the OCIO configuration file Redshift reads (RedshiftConfigPath); empty when none was found
	maxon::String space;				///< Redshift's Rendering Color Space (1502), "ACEScg" by default: the colours pass through it to the view
	maxon::String display;			///< Redshift's Display (1503), "sRGB" by default
	maxon::String view;					///< Redshift's View (1504), "ACES 1.0 SDR-video" by default
	maxon::Bool compensate = true;	///< Redshift's "Compensate for View Transform" (1505, on by default): the display value goes into the picture sRGB-decoded; off, as it is
	maxon::String problem;			///< why the view cannot be applied although the switch acts (no configuration found)

	/// What the view depends on, to rebuild a converter only when it changed. Empty when it does not act.
	maxon::String Key() const;
};

/// The choice for @p doc and the Render Settings of Cycles Render @p settings (the video post's container, or
/// GetDocumentRenderSettings for the IPR). Reads the document's settings, walks its objects for a Redshift light and tests
/// for the configuration file on disk: ask it once per picture at most.
RedshiftViewChoice GetRedshiftView(const cinema::BaseDocument* doc, const cinema::BaseContainer& settings);

/// Whether the switch can act in @p doc at all (Basic with Linear Workflow, set up for Redshift): the Render Settings
/// grey it out otherwise.
maxon::Bool CanApplyRedshiftView(const cinema::BaseDocument* doc);

//----------------------------------------------------------------------------------------
/// Redshift's view, applied through Cinema 4D's own OCIO: a document of its own with OCIO colour management,
/// Redshift's configuration, its rendering space and Redshift's display and view, and that document's OcioConverter.
/// Colours go in as linear Rec.709 (the working space of a Basic document) and come out as the view's display value
/// sRGB-decoded (with Redshift's "Compensate for View Transform" off: as it is): what Redshift writes into a Basic
/// document's picture with Multi-Pass on, and, through the sRGB curve the caller applies as for any Basic picture,
/// with it off (measured in all four combinations).
//----------------------------------------------------------------------------------------
class RedshiftView
{
	MAXON_DISALLOW_COPY_AND_ASSIGN(RedshiftView);

public:
	RedshiftView() = default;
	~RedshiftView();

	/// Prepares the view of @p choice, unless it is prepared already. An error names what is missing (the
	/// configuration, a display or view it does not have); the view is then not ready.
	maxon::Result<void> Prepare(const RedshiftViewChoice& choice);
	/// True after a Prepare that succeeded.
	maxon::Bool IsReady() const { return _converter != nullptr; }
	/// The key of the choice prepared last (also after a failure, so that it is not tried again and again).
	const maxon::String& GetKey() const { return _key; }

	/// In place: linear Rec.709 to the view's display value, sRGB-decoded unless the choice does not compensate.
	/// Prepare() first: without a converter nothing is changed. Spreads the work over the cores itself; not to be
	/// called while Prepare() runs on another thread.
	void Apply(cinema::Vector32* colors, maxon::Int count) const;

	/// The line the console gets when the view is applied (names the view, the configuration and the switch).
	static maxon::String Announcement(const RedshiftViewChoice& choice);

private:
	/// Frees the converter and its document; the key and the problem stay.
	void Release();

	cinema::BaseDocument* _doc = nullptr;						///< owned: the OCIO document the converter is made from, kept while the converter lives
	cinema::OcioConverter* _converter = nullptr;		///< owned; nullptr until a Prepare succeeds
	maxon::String _key;															///< RedshiftViewChoice::Key() of the choice Prepare saw last
	maxon::String _problem;		///< why the choice of _key cannot be prepared
	maxon::Bool _decode = true;	///< RedshiftViewChoice::compensate of the choice prepared
	maxon::Bool _acescg = true;	///< the rendering space is ACEScg: the colours go into it by the plugin's matrix
};

} // namespace cyclesrender

#endif // CYCLESRENDER_REDSHIFT_VIEW_H__
