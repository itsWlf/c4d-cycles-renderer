// SPDX-License-Identifier: Apache-2.0
// The Imager tab's list of layers, drawn by the plugin itself: a custom widget (gui/widget_area.h,
// gui/text_widget.h) on the Cycles Camera tag's text parameter CYCLESCAMERA_IMAGER_WIDGET.
//
// One row per layer, the top one first: a checkbox (the layer's switch), its name, and its opacity as a
// slider with the number. A click on a row selects it; a drag moves it, with a line where it will land; a
// double click on the name asks for another one (Cinema 4D's own rename dialog); Delete or Backspace removes
// the selected layer, the arrow keys select the one above or below; a right click opens a menu. With more
// rows than fit the mouse wheel scrolls.
//
// The widget reads the layers' description and sends commands, both as in tags/imager_commands.h; the tag
// applies them (tags/imager_tab.cpp). Where the list is shown instead of Cinema 4D's own item tree is
// decided in sdk_compat.h, OWN_LAYER_LIST.

#ifndef CYCLESRENDER_IMAGER_LIST_H__
#define CYCLESRENDER_IMAGER_LIST_H__

#include "c4d.h"

namespace cyclesrender
{

/// The widget's own property of the description entry ("ROWS" in a .res file): how many rows it will have.
/// With it the list has its height at once, before the first value arrives.
static const cinema::Int32 IMAGERLIST_ROWS = 2000;

/// Registers the widget (ID_IMAGER_LIST_GUI). Called once from PluginStart().
maxon::Bool RegisterImagerList();

/// Whether the widget is registered. Without it the tab shows another list (tags/imager_tab.cpp).
maxon::Bool IsImagerListRegistered();

} // namespace cyclesrender

#endif // CYCLESRENDER_IMAGER_LIST_H__
