// SPDX-License-Identifier: Apache-2.0
// The Attribute Manager half of a custom widget: a custom GUI of this plugin's for a text parameter, which
// holds one user area (gui/widget_area.h), hands it the parameter's value and sends its commands on.
// One RegisterTextWidget() per widget; nothing in here is particular to one.
//
// A text parameter, because a custom GUI on a type Cinema 4D has needs one plugin id and stores nothing of
// its own in scenes; a data type would need a second id and be written into every scene. The parameter's
// owner makes the text in GetDParameter() and takes commands in SetDParameter().
// (docs/reference/c4d-sdk.md, "Custom widgets".)

#ifndef CYCLESRENDER_TEXT_WIDGET_H__
#define CYCLESRENDER_TEXT_WIDGET_H__

#include "c4d.h"
#include "c4d_customguidata.h"

#include "widget_area.h"

namespace cyclesrender
{

/// What a widget is to Cinema 4D.
struct TextWidget
{
	cinema::Int32 id = 0;												///< the plugin id, issued for this widget (ids.h); the value of DESC_CUSTOMGUI
	const maxon::Char* name = nullptr;					///< the name Cinema 4D lists the plugin by
	const maxon::Char* symbol = nullptr;				///< the word after CUSTOMGUI in a .res file
	cinema::CustomProperty* properties = nullptr;	///< the widget's own settings in a .res file, ended by CUSTOMTYPE::END; nullptr for none
	WidgetArea* (*alloc)() = nullptr;						///< makes the widget's area: return NewObjClear(MyArea)
};

/// Registers a widget. Called once per widget from PluginStart(); Cinema 4D owns what it registers and frees
/// it, so nothing is to be done when the plugin ends.
/// @return  False when Cinema 4D refused it.
maxon::Bool RegisterTextWidget(const TextWidget& widget);

} // namespace cyclesrender

#endif // CYCLESRENDER_TEXT_WIDGET_H__
