// SPDX-License-Identifier: Apache-2.0
// The Attribute Manager half of a custom widget (text_widget.h). Reading order: the GUI the Attribute
// Manager makes one of per place a parameter is shown, the plugin that makes them, the registration.

#include "c4d.h"
#include "c4d_customguidata.h"
#include "c4d_gui.h"
#include "customgui_base.h"

#include "../sdk_compat.h"
#include "text_widget.h"

namespace cyclesrender
{

// The gadgets inside the GUI, a dialog of its own: its group and the area.
static const cinema::Int32 GADGET_GROUP = 1000;
static const cinema::Int32 GADGET_AREA = 1001;

// How many widgets the plugin can register: raise it when RegisterTextWidget() says no.
static const maxon::Int32 WIDGET_MAXIMUM = 16;

//----------------------------------------------------------------------------------------
/// One widget as the Attribute Manager shows it.
//----------------------------------------------------------------------------------------
class TextWidgetGui : public cinema::iCustomGui
{
	INSTANCEOF(TextWidgetGui, cinema::iCustomGui)

public:
	/// Takes over @p area.
	TextWidgetGui(const cinema::BaseContainer& settings, cinema::CUSTOMGUIPLUGIN* plugin, WidgetArea* area) : cinema::iCustomGui(settings, plugin), _area(area)
	{
		_area->ReadSettings(settings);
		const cinema::BaseContainer* const state = settings.GetContainerInstance(CUSTOMGUI_SAVEDLAYOUTDATA);
		if (state)
			_area->LoadState(*state);
	}

	virtual ~TextWidgetGui()
	{
		DeleteObj(_area);
	}

	virtual cinema::Bool CreateLayout() override
	{
		GroupBegin(GADGET_GROUP, cinema::BFH_SCALEFIT | cinema::BFV_FIT, 1, 1, cinema::String(), 0);
		cinema::C4DGadget* const gadget = AddUserArea(GADGET_AREA, cinema::BFH_SCALEFIT | cinema::BFV_FIT, 0, 0);
		if (gadget)
			AttachUserArea(*_area, gadget, cinema::USERAREAFLAGS::TABSTOP | AREA_HANDLES_FOCUS);
		GroupEnd();
		return SUPER::CreateLayout();
	}

	// The value from outside: when the page is built, and after every change of the document.
	virtual cinema::Bool SetData(const cinema::TriState<cinema::GeData>& tristate) override
	{
		const cinema::GeData& value = tristate.GetValue();
		if (value.GetType() != cinema::DA_STRING)
			return true;
		const maxon::String text = value.GetString();
		if (_area->SetValue(text, tristate.GetTri()))
		{
			_text = text;
			_several = tristate.GetTri();
			_area->ClearCommand();
		}
		return true;
	}

	// The value for outside. After the user did something it is the command: the SDK does not say whether
	// the Attribute Manager takes the value from the message or asks here, so both say the same. (A command
	// applied twice changes nothing the second time, and a description set as a value is passed over by the
	// parameter's owner.)
	virtual cinema::TriState<cinema::GeData> GetData() override
	{
		const maxon::String& command = _area->GetCommand();
		cinema::TriState<cinema::GeData> tristate;
		tristate.Add(cinema::GeData(command.IsPopulated() ? command : _text));
		if (_several && command.IsEmpty())
			tristate.SetTri(true);
		return tristate;
	}

	// The area did something: on to the Attribute Manager, as an action of this GUI, with the command and
	// whether a drag goes on.
	virtual cinema::Bool Command(cinema::Int32 id, const cinema::BaseContainer& msg) override
	{
		if (id != GADGET_AREA)
			return SUPER::Command(id, msg);
		cinema::BaseContainer action(msg);
		action.SetInt32(cinema::BFM_ACTION_ID, GetId());
		// Last: this GUI may be gone when the call comes back.
		SendParentMessage(action);
		return true;
	}

	virtual cinema::Int32 Message(const cinema::BaseContainer& msg, cinema::BaseContainer& result) override
	{
		switch (msg.GetId())
		{
			// The page is about to be built anew: what the next GUI in this place gets in its settings.
			case cinema::BFM_GETCUSTOMGUILAYOUTDATA:
			{
				result = cinema::BaseContainer(1);
				_area->SaveState(result);
				return true;
			}
			// The keyboard focus over the same.
			case cinema::BFM_GETFOCUSBEFOREUPDATE:
			{
				result.SetInt32(0, IsActive(GADGET_AREA) ? GADGET_AREA : cinema::Int32(NOTOK));
				return true;
			}
			case cinema::BFM_SETFOCUSAFTERUPDATE:
			{
				if (msg.GetInt32(0, NOTOK) == GADGET_AREA)
					Activate(GADGET_AREA);
				return true;
			}
			default:
				break;
		}
		return SUPER::Message(msg, result);
	}

private:
	WidgetArea* _area = nullptr;		///< owned; never nullptr
	maxon::String _text;						///< the value shown
	maxon::Bool _several = false;		///< several objects are selected and their values differ
};

// The type of parameter the widgets are for.
static cinema::Int32 g_textTypes[] = { cinema::DTYPE_STRING };

//----------------------------------------------------------------------------------------
/// The plugin that makes the GUIs of one widget.
//----------------------------------------------------------------------------------------
class TextWidgetData : public cinema::CustomGuiData
{
public:
	explicit TextWidgetData(const TextWidget& widget) : _widget(widget) { }

	virtual cinema::Int32 GetId() override { return _widget.id; }

	virtual cinema::CDialog* Alloc(const cinema::BaseContainer& settings) override
	{
		WidgetArea* area = _widget.alloc();
		if (!area)
			return nullptr;
		iferr (TextWidgetGui* gui = NewObj(TextWidgetGui, settings, GetPlugin(), area))
		{
			DeleteObj(area);
			return nullptr;
		}
		cinema::CDialog* const dialog = gui->Get();
		if (!dialog)
			DeleteObj(gui);
		return dialog;
	}

	virtual void Free(cinema::CDialog* dlg, void* userdata) override
	{
		if (!dlg || !userdata)
			return;
		TextWidgetGui* gui = static_cast<TextWidgetGui*>(userdata);
		DeleteObj(gui);
	}

	virtual const cinema::Char* GetResourceSym() override { return _widget.symbol; }

	virtual cinema::CustomProperty* GetProperties() override { return _widget.properties; }

	virtual cinema::Int32 GetResourceDataType(cinema::Int32*& table) override
	{
		table = g_textTypes;
		return cinema::Int32(sizeof(g_textTypes) / sizeof(g_textTypes[0]));
	}

private:
	TextWidget _widget;	///< what was registered
};

maxon::Bool RegisterTextWidget(const TextWidget& widget)
{
	// A custom GUI comes with a "library" of the same id, through which Cinema 4D calls it; it must stay
	// where it is as long as Cinema 4D runs, one per widget.
	static cinema::BaseCustomGuiLib libraries[WIDGET_MAXIMUM];
	static maxon::Int32 used = 0;
	if (!widget.alloc || used >= WIDGET_MAXIMUM)
		return false;
	cinema::BaseCustomGuiLib& library = libraries[used++];
	cinema::FillBaseCustomGui(library);
	if (!cinema::InstallLibrary(widget.id, &library, 1000, cinema::Int32(sizeof(library))))
		return false;
	// Layout data: SaveState() and LoadState(). No Takes override: the GUI holds no value of its own.
	return cinema::RegisterCustomGuiPlugin(maxon::String(widget.name), CUSTOMGUI_SUPPORT_LAYOUTDATA | CUSTOMGUI_DISALLOW_TAKESOVERRIDE,
		NewObjClear(TextWidgetData, widget));
}

} // namespace cyclesrender
