// SPDX-License-Identifier: Apache-2.0
// Development only: how fast the node graph panel draws, what it looks like, and whether its gestures do what they should,
// tried without a hand on the mouse. Started by the setting g_cyclesRenderNodeGraphMeasure (node_graph_dialog.h).

#ifndef CYCLESRENDER_PANEL_MEASUREMENT_H__
#define CYCLESRENDER_PANEL_MEASUREMENT_H__

#include "c4d.h"
#include "maxon/delegate.h"

namespace cyclesrender
{

class GraphCanvas;

/// Measures @p canvas, which has to be open, tries it out, and writes node_graph_measurement.json and pictures of it into @p folder. To be
/// called at every tick of the window's timer: the first call does most, the further ones what needs time in between, and the last quits Cinema 4D. Changes the graph shown and the active document.
/// @param[in] follow  Has the panel show the active material, as its timer does.
void MeasurePanel(GraphCanvas& canvas, const maxon::String& folder, const maxon::Delegate<void()>& follow);

/// Whether the measurement has come to the session of mixed edits (SessionCheck), in which the window follows the material as it always does.
maxon::Bool IsSessionPlayed();

} // namespace cyclesrender

#endif // CYCLESRENDER_PANEL_MEASUREMENT_H__
