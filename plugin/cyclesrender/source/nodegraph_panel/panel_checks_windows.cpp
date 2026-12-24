// SPDX-License-Identifier: Apache-2.0
// The checks of the node graph panel that need Windows' messages (panel_checks.h, WindowCheck).

#include "c4d.h"
#include "c4d_basematerial.h"
#include "maxon/file_utilities.h"
#include "maxon/nimbusbase.h"
#include "maxon/nodesgraph.h"

#include "../ids.h"
#include "../nodespace/cycles_nodes.h"
#include "../sdk_compat.h"
#include "panel_checks.h"

namespace cyclesrender
{

// Ticks (of 250 ms) after something was done until it is looked at.
static const maxon::Int WAIT_TICKS = 4;
// Ticks after which a request nobody answers is given up.
static const maxon::Int PATIENCE_TICKS = 40;

void WindowCheck::Ask(const maxon::String& what)
{
	iferr (maxon::FileUtilities::WriteString(maxon::Url(_check.folder + "/do"_s), what))
		_check.Expect("a request to the script is written", false, err.GetMessage());
	_wait = -PATIENCE_TICKS;
}

maxon::Bool WindowCheck::IsFieldReady()
{
	if (!_check.canvas.IsFieldReady() && ++_patience <= PATIENCE_TICKS)
	{
		--_step;
		return false;
	}
	if (!_check.canvas.IsFieldReady())
		_check.Expect("the typing field takes keys", false, "the field did not open, or never got the focus"_s);
	_patience = 0;
	return true;
}

maxon::Bool WindowCheck::HasSettled(maxon::Bool done)
{
	if (!done && ++_patience <= PATIENCE_TICKS)
	{
		--_step;
		return false;
	}
	_patience = 0;
	return true;
}

// By a right drag, by moving the wire's end, back by undo and by moving it again; between them the window's timer runs on.
maxon::Bool WindowCheck::WireVolume(maxon::Int round)
{
	static const maxon::Int ROUNDS = 4;
	static const maxon::Char* const SHADER = "Principled BSDF";
	static const maxon::Char* const OUTPUT = "Material Output";
	if (round >= ROUNDS)
		return false;
	const RowRef surface = _check.Find(OUTPUT, "in.surface");
	const RowRef volume = _check.Find(OUTPUT, "in.volume");
	const RowRef bsdf = _check.Find(SHADER, "out.bsdf");
	if (!bsdf.IsValid() || !surface.IsValid() || !volume.IsValid())
	{
		_check.Expect("the output has a Surface and a Volume", false);
		return false;
	}
	const maxon::Bool toVolume = round % 2 == 0;
	const maxon::Bool moves = round >= 2;
	if (!toVolume && !moves)
	{
		_check.Step(cinema::GetActiveDocument(), true);
	}
	else
	{
		cinema::Int32 x = 0;
		cinema::Int32 y = 0;
		cinema::Int32 toX = 0;
		cinema::Int32 toY = 0;
		_check.Place(moves ? GraphCanvas::PLACE::TAB : GraphCanvas::PLACE::ROW, !moves ? bsdf : toVolume ? surface : volume, x, y);
		_check.Place(GraphCanvas::PLACE::ROW, toVolume ? volume : surface, toX, toY);
		_check.Drag(moves ? cinema::BFM_INPUT_MOUSELEFT : cinema::BFM_INPUT_MOUSERIGHT, moves ? x - 5 : x, y, toX, toY);
	}
	const maxon::Bool inVolume = _check.IsWired(SHADER, "out.bsdf", OUTPUT, "in.volume");
	const maxon::Bool inSurface = _check.IsWired(SHADER, "out.bsdf", OUTPUT, "in.surface");
	_check.Expect(toVolume ? "the shader is wired into Volume" : "the shader is back in Surface alone", inVolume == toVolume && inSurface == !(toVolume && moves), FormatString("Surface @, Volume @", inSurface, inVolume));
	_wait = 2 * WAIT_TICKS;
	return true;
}

maxon::Bool WindowCheck::Next()
{
	const maxon::Url request(_check.folder + "/do"_s);
	if (_wait < 0)
	{
		if (request.IoDetect() == maxon::IODETECT::FILE)
		{
			if (++_wait < 0)
				return true;
			_check.Expect("somebody answers the requests (the rest is left out)", false);
			return false;
		}
		_wait = WAIT_TICKS;
	}
	if (_wait > 0 && --_wait > 0)
		return true;

	GraphCanvas& canvas = _check.canvas;
	const PanelGraph& graph = canvas.GetGraph();
	const RowRef ior = _check.Find("Principled BSDF", "in.ior");
	const RowRef alpha = _check.Find("Principled BSDF", "in.alpha");
	const RowRef weight = _check.Find("Principled BSDF", "in.subsurface_weight");
	if (!ior.IsValid() || !alpha.IsValid() || !weight.IsValid())
	{
		_check.Expect("the material for the windows' checks is shown", false);
		return false;
	}
	auto number = [&graph](const RowRef& row) { return graph.GetRow(row).number; };
	auto text = [&]() { return FormatString("IOR @, Alpha @, Subsurface @", number(ior), number(alpha), number(weight)); };
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	switch (_step++)
	{
		case 0:
			canvas.Frame();
			canvas.OpenField(ior, 0);
			return true;
		case 1:
			if (IsFieldReady())
				Ask("screen typing_field\nkeys 1.25{ENTER}"_s);
			return true;
		case 2:
			if (!HasSettled(number(ior) == 1.25))
				return true;
			_check.Expect("a number typed into the field, Enter", number(ior) == 1.25, text());
			canvas.OpenField(ior, 0);
			return true;
		case 3:
			if (IsFieldReady())
				Ask("keys 9{ESC}"_s);
			return true;
		case 4:
			if (!HasSettled(!canvas.IsFieldReady()))
				return true;
			_check.Expect("Escape leaves the value", number(ior) == 1.25, text());
			canvas.OpenField(ior, 0);
			return true;
		case 5:
			if (IsFieldReady())
				Ask("keys 1.75{TAB}"_s);
			return true;
		case 6:
			// The next value's field.
			if (IsFieldReady())
				Ask("screen typing_after_tab\nkeys 0.5{ENTER}"_s);
			return true;
		case 7:
			if (!HasSettled(number(ior) == 1.75 && number(alpha) == 0.5))
				return true;
			_check.Expect("Tab stores the value and opens the next one's field", number(ior) == 1.75 && number(alpha) == 0.5, text());
			_check.Step(doc, true);
			_check.Expect("each typed value is a step of its own", number(ior) == 1.75 && number(alpha) == 1.0, text());
			_wait = WAIT_TICKS;
			return true;
		case 8:
		{
			// A press and a release posted to the window: from Windows' message to the hit test. (A drag cannot be tried so: Cinema 4D asks
			// for the button's state itself, and a posted message does not change that.)
			cinema::Int32 x = 0;
			cinema::Int32 y = 0;
			_check.Place(GraphCanvas::PLACE::ROW, weight, x, y);
			canvas.Local2Screen(&x, &y);
			Ask(FormatString("drag @ @ @ @", x, y, x, y));
			return true;
		}
		case 9:
			_check.Expect("a posted click selects the value it is on", canvas.GetSelectedRows().GetCount() == 1 && canvas.GetSelectedRows()[0] == weight, text());
			// The colour dialog waits inside this call until the script closes it.
			Ask("wait 2500\nscreen color_dialog\nkeys {ESC}"_s);
			canvas.ChooseColor(_check.Find("Principled BSDF", "in.base_color"));
			return true;
		case 10:
			// The material's own page in the Attribute Manager, with the button.
			doc->GetActiveRenderData()->SetParameter(ConstDescIDLevel(RDATA_RENDERENGINE), ID_CYCLES_VIDEOPOST, cinema::DESCFLAGS_SET::NONE);
			doc->SetActiveMaterial(nullptr);
			doc->SetActiveMaterial(doc->SearchMaterial("Checks"_s));
			cinema::EventAdd();
			_wait = 3 * WAIT_TICKS;
			return true;
		case 11:
			Ask("picture material_page - Main"_s);
			return true;
		case 12:
		{
			iferr (MakeMaterial(_check, "Beside"_s))
				_check.Expect("a material for the picture of both editors", false, err.GetMessage());
			// A wide and a narrow node: the editor has the same widths.
			for (const cinema::Int32 way : { cinema::Int32(80), cinema::Int32(-500) })
			{
				const RowRef row = _check.Find(way > 0 ? "Noise Texture" : "Mapping", "in.vector");
				cinema::Int32 x = 0;
				cinema::Int32 y = 0;
				_check.Place(GraphCanvas::PLACE::ROW, row, x, y);
				x += cinema::Int32(NODE_WIDTH * canvas.GetZoom() * 0.5 - 1.5);
				_check.Drag(cinema::BFM_INPUT_MOUSELEFT, x, y, x + way, y);
			}
			_check.Expect("a wide and a narrow node for both editors", graph.nodes[_check.Find("Noise Texture", "").node].width > NODE_WIDTH && graph.nodes[_check.Find("Mapping", "").node].width == NODE_NARROWEST);
			_before = _check.GetFingerprint();
			const maxon::NimbusBaseRef nimbus = doc->SearchMaterial("Beside"_s)->GetNimbusRef(maxon::Id(CYCLES_NODESPACE_ID));
			iferr (nimbus.OpenInEditor())
				_check.Expect("the Node Editor opens", false, err.GetMessage());
			_wait = 4 * WAIT_TICKS;
			return true;
		}
		case 13:
			Ask("screen both_editors\npicture node_editor Node Editor"_s);
			return true;
		case 14:
		{
			canvas.Refresh(true);
			const maxon::String after = _check.GetFingerprint();
			_check.Expect("the Node Editor leaves the nodes where the panel put them, and as wide", after == _before, after == _before ? maxon::String() : after);
			canvas.Frame();
			_wait = WAIT_TICKS;
			return true;
		}
		case 15:
			Ask("picture panel_beside Node Graph"_s);
			return true;
		case 16:
		{
			// A double click on a wire, as messages.
			cinema::Int32 x = 0;
			cinema::Int32 y = 0;
			cinema::Int32 toX = 0;
			cinema::Int32 toY = 0;
			_check.Place(GraphCanvas::PLACE::TAB, _check.Find("Principled BSDF", "out.bsdf"), x, y);
			_check.Place(GraphCanvas::PLACE::TAB, _check.Find("Material Output", "in.surface"), toX, toY);
			x = (x + toX) / 2;
			y = (y + toY) / 2;
			canvas.Local2Screen(&x, &y);
			Ask(FormatString("double @ @", x, y));
			return true;
		}
		case 17:
		{
			const maxon::Bool gone = !_check.IsWired("Principled BSDF", "out.bsdf", "Material Output", "in.surface");
			if (!HasSettled(gone))
				return true;
			_check.Expect("a posted double click removes the wire it is on", gone);
			if (gone)
				_check.Step(doc, true);
			// What ends a drag Cinema 4D does not end: nobody holds the button now. (That Cinema 4D itself goes on taking it for held was seen
			// after real clicks only and cannot be brought about here.)
			ReleaseWatch watch(cinema::BFM_INPUT_MOUSELEFT);
			const maxon::Float64 started = cinema::GeGetMilliSeconds();
			maxon::Bool released = watch.IsReleased(false);
			const maxon::Bool atOnce = released;
			while (!released && cinema::GeGetMilliSeconds() - started < 3000.0)
			{
				cinema::GeSleep(5);
				released = watch.IsReleased(false);
			}
			_check.Expect("a button that is up is noticed after a moment", released && !atOnce, FormatString("@ ms", cinema::GeGetMilliSeconds() - started));
			// A press on the board without a release.
			cinema::Int32 x = 20;
			cinema::Int32 y = canvas.GetHeight() - 20;
			canvas.Local2Screen(&x, &y);
			_since = cinema::GeGetMilliSeconds();
			Ask(FormatString("down @ @\nwait 2000", x, y));
			return true;
		}
		case 18:
		{
			const maxon::Float64 took = cinema::GeGetMilliSeconds() - _since;
			_check.Expect("a press without a release does not hold up the panel", took < 8000.0, FormatString("@ ms", took));
			cinema::Int32 x = 20;
			cinema::Int32 y = canvas.GetHeight() - 20;
			canvas.Local2Screen(&x, &y);
			Ask(FormatString("up @ @", x, y));
			return true;
		}
		// The list of a drop-down: opened as a click does, then keys and a click beside it as messages.
		case 19:
		case 21:
		case 23:
			_before = graph.GetRow(_check.Find("Principled BSDF", "prop.distribution")).text;
			canvas.OpenOptions(_check.Find("Principled BSDF", "prop.distribution"));
			_wait = WAIT_TICKS;
			return true;
		case 20:
			// ("&" and "(" have the numbers of the keys Up and Down.)
			_check.Expect("a drop-down's list opens", canvas.HasOptionsOpen());
			Ask(_before == "GGX"_s ? "screen option_list\nkeys ({ENTER}"_s : "screen option_list\nkeys &{ENTER}"_s);
			return true;
		case 22:
			_check.Expect("the arrow keys and Enter choose the next option", !canvas.HasOptionsOpen() || graph.GetRow(_check.Find("Principled BSDF", "prop.distribution")).text == _before);
			Ask("keys ({ESC}"_s);
			return true;
		case 24:
		{
			_check.Expect("Escape leaves the option", graph.GetRow(_check.Find("Principled BSDF", "prop.distribution")).text == _before && canvas.HasOptionsOpen(), graph.GetRow(_check.Find("Principled BSDF", "prop.distribution")).text);
			cinema::Int32 x = 20;
			cinema::Int32 y = canvas.GetHeight() - 20;
			canvas.Local2Screen(&x, &y);
			Ask(FormatString("click @ @", x, y));
			return true;
		}
		case 25:
			_check.Expect("a click beside the list closes it without a choice", !canvas.HasOptionsOpen() && graph.GetRow(_check.Find("Principled BSDF", "prop.distribution")).text == _before);
			return true;
		case 26:
			// The entry that opens the panel, with its icon: only when a file "menu" asks for it, since the open menu ends the run.
			if (maxon::Url(_check.folder + "/menu"_s).IoDetect() == maxon::IODETECT::FILE)
				Ask("menu\nwait 1200\nscreen icon_in_menu\nkeys {ESC}"_s);
			return true;
		default:
			return WireVolume(_step - 27);
	}
}

} // namespace cyclesrender
