// SPDX-License-Identifier: Apache-2.0
// The IPR window: its controls, menu and timer, and the command that opens it (ipr_dialog.h).
//
// The window owns no render state. Every control calls the IprController, and a timer calls
// IprController::Tick() and refreshes what the window shows.

#include "c4d.h"
#include "c4d_colors.h"
#include "c4d_commanddata.h"
#include "c4d_gui.h"
#include "c4d_resource.h"
#include "c4d_symbols.h"
#include "customgui_bitmapbutton.h"
#include "lib_prefs.h"
#include "maxon/atomictypes.h"

#include "vpcyclesrender.h"

#include "../ids.h"
#include "../materials/convert_command.h"
#include "../prefs/settings.h"
#include "../videopost/render_settings_map.h"
#include "ipr_add.h"
#include "../sdk_compat.h"
#include "ipr_controller.h"
#include "ipr_dialog.h"
#include "ipr_follow.h"
#include "ipr_image_area.h"
#include "ipr_looks.h"
#include "ipr_navigation.h"
#include "ipr_trace.h"
#include "viewport_ipr.h"

namespace cyclesrender
{

// Cinema 4D's own "Edit Render Settings..." command.
static const cinema::Int32 COMMAND_EDIT_RENDER_SETTINGS = 12161;

// The window's timer runs every IPR_TIMER_MILLISECONDS, and it shows at most one frame per IPR_FRAME_SECONDS
// (ipr_follow.h). Every path that shows frames in the window goes through ShowNewFrame().

enum
{
	ID_BUTTON_START = 1000,
	ID_BUTTON_PAUSE,
	ID_BUTTON_RELOAD,
	ID_COMBO_CAMERA,
	ID_BUTTON_LOCK,
	ID_BUTTON_SNAPSHOT,
	ID_EDIT_ZOOM,
	ID_BUTTON_FRAME,
	ID_COMBO_PASS,
	ID_COMBO_ENGINE,
	ID_BUTTON_SETTINGS,
	ID_AREA_IMAGE,
	ID_TEXT_TIME,
	ID_TEXT_RAM,
	ID_TEXT_VRAM,
	ID_AREA_PROGRESS,
	ID_TEXT_DEVICE,
	ID_GROUP_TOOLBAR,
	ID_GROUP_STATUS,
	ID_AREA_STATUS,						// the status line's texts (IprStatusArea); the ID_TEXT_ numbers above are no longer shown

	ID_MENU_SNAPSHOT = 2000,
	ID_MENU_SAVE,
	ID_MENU_CLOSE,
	ID_MENU_SCALE_25,
	ID_MENU_SCALE_50,
	ID_MENU_SCALE_100,
	ID_MENU_SCALE_200,
	ID_MENU_SHOW_BLENDER,
	ID_MENU_RESTART_BLENDER,
	ID_MENU_FIT_WINDOW,
	ID_MENU_ADD_MATERIAL,
	ID_MENU_ADD_CAMERA,
	ID_MENU_ADD_CAMERA_TAG,
	ID_MENU_ADD_OBJECT_TAG,
	ID_MENU_ADD_LIGHT,
	ID_MENU_ADD_LIGHT_TAG,
	ID_MENU_ADD_FOG,
	ID_MENU_ADD_ENVIRONMENT,
	ID_MENU_ADD_WORLD_MATERIAL,
	ID_MENU_ADD_SCATTER,
	ID_MENU_ADD_PROXY,
	ID_MENU_ADD_SPLAT,
	ID_MENU_EXPORT_BLEND,
	ID_MENU_IN_WINDOW,			// the menu "Viewport" (0.4.0; viewport_ipr.h), beside the command "Viewport IPR"
	ID_MENU_VIEW_SCALE_25,
	ID_MENU_VIEW_SCALE_50,
	ID_MENU_VIEW_SCALE_100,
	ID_MENU_VIEW_SCALE_200,

	CAMERA_RENDER_VIEW = 0,
	CAMERA_AUTO = 1,
	CAMERA_FIRST_OBJECT = 2
};

enum class ICON
{
	PLAY,
	STOP,
	PAUSE,
	PAUSE_ACTIVE,
	RELOAD,
	LOCK_OPEN,
	LOCK_CLOSED,
	SNAPSHOT,
	FRAME,
	SETTINGS,
	COUNT
} MAXON_ENUM_LIST(ICON);

static const maxon::Char* const ICON_FILES[] = { "play.png", "stop.png", "pause.png", "pause_active.png", "reload.png", "lock_open.png", "lock_closed.png",
	"snapshot.png", "frame.png", "settings.png" };

static cinema::BaseBitmap* g_icons[maxon::Int(ICON::COUNT)] = {};

static cinema::BaseBitmap* GetIconBitmap(ICON icon)
{
	cinema::BaseBitmap*& bitmap = g_icons[maxon::Int(icon)];
	if (!bitmap)
	{
		bitmap = cinema::BaseBitmap::Alloc();
		const cinema::Filename file = cinema::GeGetPluginResourcePath() + cinema::Filename("icons"_s) + cinema::Filename(maxon::String(ICON_FILES[maxon::Int(icon)]));
		if (bitmap && bitmap->Init(file) != cinema::IMAGERESULT::OK)
			cinema::BaseBitmap::Free(bitmap);
	}
	return bitmap;
}

static maxon::String TwoDigits(maxon::Int value)
{
	return (value < 10 ? "0"_s : ""_s) + maxon::String::IntToString(value);
}

// "2.5/16 GB": the part in use with one decimal, the total rounded to whole gigabytes.
static maxon::String MemoryText(maxon::Int64 used, maxon::Int64 total)
{
	const maxon::Float64 gigabyte = 1024.0 * 1024.0 * 1024.0;
	const maxon::String usedText = maxon::String::FloatToString(maxon::Float64(used) / gigabyte, 1, 1);
	if (total <= 0)
		return usedText + " GB"_s;
	return usedText + "/"_s + maxon::String::IntToString(maxon::Int64(maxon::Float64(total) / gigabyte + 0.5)) + " GB"_s;
}

static void CollectCameras(cinema::BaseObject* first, maxon::BaseArray<cinema::BaseObject*>& cameras)
{
	for (cinema::BaseObject* op = first; op; op = op->GetNext())
	{
		// Orscamera is the camera Cinema 4D creates by default; it is no instance of Ocamera.
		if (op->IsInstanceOf(Ocamera) || op->GetType() == Orscamera)
			cameras.Append(op) iferr_ignore("A camera missing from the list can still be chosen after the next change.");
		CollectCameras(op->GetDown(), cameras);
	}
}

//----------------------------------------------------------------------------------------
/// The texts at the left of the status line (the time, the memory, the graphics memory, that Open Shading Language is on,
/// and what renders as Blender reports it), drawn in columns. A static text would not let the window get
/// narrower than its text; this area can shrink to nothing: a text that does not fit is cut off
/// with "..." and shown whole in a bubble while the pointer rests on it.
//----------------------------------------------------------------------------------------
class IprStatusArea : public cinema::GeUserArea
{
public:
	enum { TIME, RAM, VRAM, OSL, DEVICE, COUNT };

	virtual cinema::Bool GetMinSize(cinema::Int32& w, cinema::Int32& h) override
	{
		w = 0;
		h = 22;
		return true;
	}

	virtual void DrawMsg(cinema::Int32 x1, cinema::Int32 y1, cinema::Int32 x2, cinema::Int32 y2, const cinema::BaseContainer& msg) override
	{
		OffScreenOn();
		const cinema::Int32 width = GetWidth();
		const cinema::Int32 height = GetHeight();
		DrawSetPen(COLOR_BG);
		DrawRectangle(0, 0, width, height);
		// Where there is room, each text has its column, so that nothing moves when a number changes. In a
		// narrow window the columns close up to their texts, and what still does not fit is cut off.
		cinema::Int32 needed = 0;
		for (maxon::Int i = 0; i < COUNT; ++i)
			needed += COLUMN_WIDTHS[i] == 0 ? DrawGetTextWidth(_texts[i]) + (i != DEVICE && _texts[i].IsPopulated() ? COLUMN_GAP : 0) : COLUMN_WIDTHS[i] + COLUMN_GAP;
		const maxon::Bool packed = needed > width;
		cinema::Int32 x = 0;
		for (maxon::Int i = 0; i < COUNT; ++i)
		{
			const cinema::Int32 column = packed || COLUMN_WIDTHS[i] == 0 ? DrawGetTextWidth(_texts[i]) : COLUMN_WIDTHS[i];
			const cinema::Int32 room = maxon::Max(cinema::Int32(0), maxon::Min(column, width - x));
			_left[i] = x;
			_right[i] = x + room;
			const maxon::String shown = Fit(_texts[i], room);
			_cut[i] = shown != _texts[i];
			// (Open Shading Language makes the whole scene slower: meant to be noticed.)
			if (i == OSL)
				DrawSetTextCol(cinema::Vector(1.0, 0.72, 0.25), COLOR_BG);
			else
				DrawSetTextCol(COLOR_TEXT, COLOR_BG);
			if (shown.IsPopulated())
				DrawText(shown, x, height / 2, DRAWTEXT_HALIGN_LEFT | DRAWTEXT_VALIGN_CENTER);
			if (_texts[i].IsPopulated())
				x += column + (packed ? PACKED_GAP : COLUMN_GAP);
		}
	}

	virtual cinema::Int32 Message(const cinema::BaseContainer& msg, cinema::BaseContainer& result) override
	{
		if (msg.GetId() == cinema::BFM_GETCURSORINFO)
		{
			// What there is to say of the column under the pointer, or its whole text when it is cut off there.
			cinema::Int32 x = msg.GetInt32(cinema::BFM_DRAG_SCREENX);
			cinema::Int32 y = msg.GetInt32(cinema::BFM_DRAG_SCREENY);
			Screen2Local(&x, &y);
			for (maxon::Int i = 0; i < COUNT; ++i)
			{
				const maxon::String& help = _helps[i].IsPopulated() ? _helps[i] : _texts[i];
				if ((_cut[i] || _helps[i].IsPopulated()) && x >= _left[i] && x < maxon::Max(_right[i], _left[i] + COLUMN_GAP))
				{
					result.SetId(cinema::BFM_GETCURSORINFO);
					result.SetString(cinema::RESULT_BUBBLEHELP, help);
					return true;
				}
			}
		}
		return cinema::GeUserArea::Message(msg, result);
	}

	/// @param[in] help  What the bubble over the text says; empty: the text itself where it is cut off.
	void Set(maxon::Int which, const maxon::String& text, const maxon::String& help = maxon::String())
	{
		if (which < 0 || which >= COUNT)
			return;
		_helps[which] = help;
		if (_texts[which] == text)
			return;
		_texts[which] = text;
		Redraw();
	}

	/// Whether the text of @p which was cut off when the area was drawn last; for tests.
	maxon::Bool IsCut(maxon::Int which) const { return which >= 0 && which < COUNT && _cut[which]; }

private:
	// @p text as it fits into @p room pixels: whole, or its start with "..." (nothing where not even that fits).
	maxon::String Fit(const maxon::String& text, cinema::Int32 room)
	{
		if (text.IsEmpty() || DrawGetTextWidth(text) <= room)
			return text;
		const maxon::String dots = "..."_s;
		maxon::Int low = 0;
		maxon::Int high = text.GetLength();
		while (low < high)
		{
			const maxon::Int middle = (low + high + 1) / 2;
			if (DrawGetTextWidth(text.GetLeftPart(middle) + dots) <= room)
				low = middle;
			else
				high = middle - 1;
		}
		return low > 0 ? text.GetLeftPart(low) + dots : maxon::String();
	}

	static constexpr cinema::Int32 COLUMN_WIDTHS[COUNT] = { 170, 190, 190, 0, 0 };	// 0: as wide as its text
	static constexpr cinema::Int32 COLUMN_GAP = 12;
	static constexpr cinema::Int32 PACKED_GAP = 16;

	maxon::String _texts[COUNT] = { "Time:  00:00:00"_s, "RAM:  0.0 GB"_s, "VRAM:  0.0 GB"_s, maxon::String(), maxon::String() };
	maxon::String _helps[COUNT];
	cinema::Int32 _left[COUNT] = {};
	cinema::Int32 _right[COUNT] = {};
	maxon::Bool _cut[COUNT] = {};
};

//----------------------------------------------------------------------------------------
/// The bar at the right of the status line: "512 / 1024 Samples" over a bar filled to match.
//----------------------------------------------------------------------------------------
class IprProgressArea : public cinema::GeUserArea
{
public:
	virtual cinema::Bool GetMinSize(cinema::Int32& w, cinema::Int32& h) override
	{
		w = 290;
		h = 22;
		return true;
	}

	virtual void DrawMsg(cinema::Int32 x1, cinema::Int32 y1, cinema::Int32 x2, cinema::Int32 y2, const cinema::BaseContainer& msg) override
	{
		OffScreenOn();
		const cinema::Int32 width = GetWidth();
		const cinema::Int32 height = GetHeight();
		const cinema::Vector background(0.11);
		const cinema::Vector bar(0.17, 0.30, 0.56);
		DrawSetPen(background);
		DrawRectangle(0, 0, width, height);
		const cinema::Int32 filled = cinema::Int32(maxon::Float64(width) * maxon::Clamp01(_fraction) + 0.5);
		if (filled > 0)
		{
			DrawSetPen(bar);
			DrawRectangle(0, 0, filled, height);
		}
		// The text sits on the bar where the bar is, and on the background beyond it. Drawn with
		// an opaque background, the text would paint its whole box in one of the two colours:
		// wherever the bar ended inside the text, its rows showed the bar ending somewhere else
		// than the rows above them (seen: the bar reached to the end of the text there).
		DrawSetTextCol(cinema::Vector(0.9), COLOR_TRANS);
		DrawText(_text, 8, height / 2, DRAWTEXT_HALIGN_LEFT | DRAWTEXT_VALIGN_CENTER);
	}

	void Set(maxon::Int32 sample, maxon::Int32 samples)
	{
		const maxon::String text = samples > 0 ? FormatString("@ / @ Samples", sample, samples) : FormatString("@ Samples", sample);
		const maxon::Float64 fraction = samples > 0 ? maxon::Float64(sample) / maxon::Float64(samples) : 0.0;
		if (text == _text && fraction == _fraction)
			return;
		_text = text;
		_fraction = fraction;
		Redraw();
	}

private:
	maxon::String _text = "0 Samples"_s;
	maxon::Float64 _fraction = 0.0;
};

//----------------------------------------------------------------------------------------
/// The window. It owns no render state: every control calls the IprController, and a timer
/// shows what the controller reports.
//----------------------------------------------------------------------------------------
class IprDialog : public cinema::GeDialog, public IprNavigationHandler
{
public:
	virtual cinema::Bool CreateLayout() override;
	virtual cinema::Bool InitValues() override;
	virtual cinema::Bool Command(cinema::Int32 id, const cinema::BaseContainer& msg) override;
	virtual cinema::Bool CoreMessage(cinema::Int32 id, const cinema::BaseContainer& msg) override;
	virtual void Timer(const cinema::BaseContainer& msg) override;
	virtual cinema::Bool AskClose() override;
	virtual void DestroyWindow() override;

	// Navigating from the picture (ipr_navigation.h).
	virtual maxon::Bool BeginNavigation(IPRNAV mode, maxon::Float64 imageX, maxon::Float64 imageY, maxon::Float64 zoom, maxon::Int32 qualifier) override;
	virtual void Navigate(maxon::Float64 dx, maxon::Float64 dy) override;
	virtual void NavigationIdle() override;
	virtual void EndNavigation(maxon::Bool cancelled) override;

	IprImageArea& GetImage() { return _image; }
	/// The device text the status line shows (RefreshStatus).
	maxon::String GetShownDevice() const { return _shownDevice; }
	maxon::String GetShownOsl() const { return _shownOsl; }
	void SendSnapshot();
	maxon::Bool SaveImage(const cinema::Filename& file);
	/// File > "Export Blender File..." once the file is chosen: the export is asked for, and how it goes is said in
	/// the status line (IprController::ExportBlendFile, GetExportText). @p file gets the suffix "blend".
	void ExportBlend(cinema::Filename file);
	void SetZoomPercent(maxon::Float64 percent);
	/// For tests: puts @p percent into the zoom field and reacts as to a value the user typed.
	void TypeZoomPercent(maxon::Float64 percent);
	/// The value the zoom field holds (1 = 100 %).
	maxon::Float64 GetZoomField() const;
	/// For tests: the number of cameras the dropdown lists, and what choosing one of them does.
	maxon::Int GetCameraCount() const { return _cameraIds.GetCount(); }
	void PickCamera(maxon::Int index)
	{
		RefreshCameras(true);
		SetInt32(ID_COMBO_CAMERA, CAMERA_FIRST_OBJECT + cinema::Int32(index));
		Command(ID_COMBO_CAMERA, cinema::BaseContainer());
	}
	void ShowNewFrame();
	/// The document was evaluated, or a frame arrived (FollowIprEvaluation).
	void FollowEvaluation(maxon::Bool evaluated);
	/// ShowNewFrame() of the window there is, for the follower (ipr_follow.h).
	static void ShowWindowFrame();

private:
	cinema::BitmapButtonCustomGui* AddIconButton(cinema::Int32 id, ICON icon, const maxon::String& tooltip, maxon::Bool toggle = false);
	void SetButtonIcon(cinema::BitmapButtonCustomGui* button, ICON icon);
	void RefreshCameras(maxon::Bool force);
	void RefreshPasses(maxon::Bool force);
	void RefreshControls(maxon::Bool force);
	void RefreshStatus();
	void RefreshMenu();
	void ShowZoom();
	/// During a navigating drag: redraws the view that shows the camera, at most half of the time.
	void RedrawNavigatedView();

	IprImageArea _image;
	IprNavigation _navigation;
	maxon::Float64 _nextViewRedraw = 0.0;	///< GeGetMilliSeconds() before which the view is not drawn again
	maxon::Bool _viewBehind = false;			///< the camera moved since the view was last drawn
	IprStatusArea _status;
	IprProgressArea _progress;
	cinema::BitmapButtonCustomGui* _startButton = nullptr;
	cinema::BitmapButtonCustomGui* _pauseButton = nullptr;
	cinema::BitmapButtonCustomGui* _lockButton = nullptr;

	/// Takes up a look that was switched on, off or changed in the Render Settings (ipr_looks.h).
	void FollowLooks();

	Frame _incoming;
	IprLooks _looks;						///< Magic Bullet Looks on the frames, while the Render Settings have it
	maxon::BaseArray<maxon::UInt64> _cameraIds;	///< GUIDs of the cameras in the dropdown, in its order
	maxon::String _cameraNames;									///< their names joined, to notice a changed list
	maxon::Int32 _shownEngine = NOTOK;
	maxon::Int32 _shownPassCount = NOTOK;
	IPRSTATE _shownState = IPRSTATE::FAILED;
	maxon::Bool _shownLock = false;
	maxon::Bool _controlsShown = false;
	maxon::String _shownTime;
	maxon::String _shownRam;
	maxon::String _shownVram;
	maxon::String _shownDevice;
	maxon::String _shownOsl;
	maxon::Float64 _shownZoom = 0.0;	///< the zoom last written into the zoom field
	maxon::Int _ticks = 0;
};

static IprDialog* g_dialog = nullptr;

void IprDialog::ShowWindowFrame()
{
	if (g_dialog)
		g_dialog->ShowNewFrame();
}

cinema::BitmapButtonCustomGui* IprDialog::AddIconButton(cinema::Int32 id, ICON icon, const maxon::String& tooltip, maxon::Bool toggle)
{
	cinema::BaseContainer settings;
	settings.SetBool(BITMAPBUTTON_BUTTON, true);
	settings.SetBool(BITMAPBUTTON_TOGGLE, toggle);
	settings.SetInt32(BITMAPBUTTON_BORDER, cinema::BORDER_NONE);
	settings.SetBool(BITMAPBUTTON_NOBORDERDRAW, true);
	settings.SetString(BITMAPBUTTON_TOOLTIP, tooltip);
	settings.SetInt32(BITMAPBUTTON_FORCE_SIZE, 24);
	cinema::BitmapButtonCustomGui* const button = static_cast<cinema::BitmapButtonCustomGui*>(
		AddCustomGui(id, CUSTOMGUI_BITMAPBUTTON, maxon::String(), cinema::BFH_LEFT | cinema::BFV_CENTER, 0, 0, settings));
	SetButtonIcon(button, icon);
	return button;
}

void IprDialog::SetButtonIcon(cinema::BitmapButtonCustomGui* button, ICON icon)
{
	cinema::BaseBitmap* const bitmap = GetIconBitmap(icon);
	if (!button || !bitmap)
		return;
	button->SetImage(bitmap, true);
	button->Redraw();
}

// A menu entry's text with the icon registered under @p iconId in front of it.
static maxon::String WithIcon(cinema::Int32 iconId, cinema::Int32 nameId)
{
	return FormatString("&i@&@", iconId, cinema::GeLoadString(nameId));
}

cinema::Bool IprDialog::CreateLayout()
{
	SetTitle("Cycles Render - IPR"_s);

	MenuFlushAll();
	MenuSubBegin("File"_s);
	MenuAddString(ID_MENU_SNAPSHOT, "Send Snapshot to Picture Viewer"_s);
	MenuAddString(ID_MENU_SAVE, "Save Image As..."_s);
	// The scene the IPR's Blender holds, as a .blend file (0.4.0; IprController::ExportBlendFile).
	MenuAddString(ID_MENU_EXPORT_BLEND, "Export Blender File..."_s);
	// The selection as a Blender file and a Cycles Proxy of it (0.4.0): the command itself, run on the active document,
	// greyed while nothing is selected, with its cog (objects/proxy_command.h).
	MenuAddCommand(ID_CREATE_PROXY_COMMAND);
	MenuAddSeparator();
	MenuAddString(ID_MENU_CLOSE, "Close"_s);
	MenuSubEnd();
	// What the plugin offers, added to the active document (ipr_add.h), each with the icon its command or
	// object type is registered with: a menu entry's text may start with "&i<icon id>&". The objects in
	// the order of the plugin's submenu of the Extensions menu (plugin_menu.cpp). The tags on the selected
	// objects are no entries since 0.3.0; their ids stay for the test hook.
	MenuSubBegin("Objects"_s);
	MenuAddString(ID_MENU_ADD_CAMERA, WithIcon(ID_CAMERA_COMMAND, IDS_CAMERA_COMMAND_NAME));
	MenuAddString(ID_MENU_ADD_LIGHT, WithIcon(ID_LIGHT_OBJECT, IDS_LIGHT_OBJECT_NAME));
	MenuAddString(ID_MENU_ADD_ENVIRONMENT, WithIcon(ID_ENVIRONMENT_OBJECT, IDS_ENVIRONMENT_OBJECT_NAME));
	MenuAddString(ID_MENU_ADD_FOG, WithIcon(ID_FOG_OBJECT, IDS_FOG_OBJECT_NAME));
	MenuAddString(ID_MENU_ADD_SCATTER, WithIcon(ID_SCATTER_OBJECT, IDS_SCATTER_OBJECT_NAME));
	MenuAddString(ID_MENU_ADD_PROXY, WithIcon(ID_PROXY_OBJECT, IDS_PROXY_OBJECT_NAME));
	MenuAddString(ID_MENU_ADD_SPLAT, WithIcon(ID_SPLAT_OBJECT, IDS_SPLAT_OBJECT_NAME));
	MenuSubEnd();
	// The material types; presets of a type will be listed below its entry.
	MenuSubBegin("Materials"_s);
	MenuAddString(ID_MENU_ADD_MATERIAL, WithIcon(ID_CYCLES_MATERIAL, IDS_CYCLES_MATERIAL_NAME));
	MenuAddCommand(ID_PRESET_MATERIAL);
	MenuAddString(ID_MENU_ADD_WORLD_MATERIAL, WithIcon(ID_CYCLES_WORLD_MATERIAL, IDS_CYCLES_WORLD_MATERIAL_NAME));
	MenuAddCommand(ID_IMPORT_TEXTURE_FOLDERS);
	// The convert commands (0.4.0) below a line, those registered (materials/convert_command.h), as commands: Cinema 4D
	// shows each with its name and icon, greys it by its state (no material selected) and runs it on the active document.
	maxon::Bool line = false;
	for (const cinema::Int32 command : GetConvertCommandIds())
	{
		if (!cinema::FindPlugin(command, cinema::PLUGINTYPE::COMMAND))
			continue;
		if (!line)
			MenuAddSeparator();
		line = true;
		MenuAddCommand(command);
	}
	MenuSubEnd();
	MenuSubBegin("Options"_s);
	MenuSubBegin("IPR Resolution"_s);
	MenuAddString(ID_MENU_FIT_WINDOW, "Fit Window"_s);
	MenuAddSeparator();
	MenuAddString(ID_MENU_SCALE_25, "25 % of the Render Settings"_s);
	MenuAddString(ID_MENU_SCALE_50, "50 % of the Render Settings"_s);
	MenuAddString(ID_MENU_SCALE_100, "100 % of the Render Settings"_s);
	MenuAddString(ID_MENU_SCALE_200, "200 % of the Render Settings"_s);
	MenuSubEnd();
	MenuAddSeparator();
	MenuAddString(ID_MENU_SHOW_BLENDER, "Show Blender Window"_s);
	MenuAddString(ID_MENU_RESTART_BLENDER, "Restart Blender"_s);
	MenuSubEnd();
	// The IPR in one of Cinema 4D's views (viewport_ipr.h), only while that is available (not in a released build:
	// prefs/settings.h, IsViewportIprAvailable): the command "Viewport IPR" (the active view), the way back into this
	// window without a restart, and the resolution in a view, a part of the view's size.
	if (IsViewportIprAvailable())
	{
		MenuSubBegin("Viewport"_s);
		MenuAddCommand(ID_VIEWPORT_IPR_COMMAND);
		MenuAddString(ID_MENU_IN_WINDOW, "Show in Window"_s);
		MenuAddSeparator();
		MenuAddString(ID_MENU_VIEW_SCALE_25, "25 % of the View"_s);
		MenuAddString(ID_MENU_VIEW_SCALE_50, "50 % of the View"_s);
		MenuAddString(ID_MENU_VIEW_SCALE_100, "100 % of the View"_s);
		MenuAddString(ID_MENU_VIEW_SCALE_200, "200 % of the View"_s);
		MenuSubEnd();
	}
	MenuFinished();

	GroupBegin(ID_GROUP_TOOLBAR, cinema::BFH_SCALEFIT, 0, 1, maxon::String(), 0);
	{
		GroupBorderSpace(6, 3, 6, 3);
		GroupSpace(6, 0);
		_startButton = AddIconButton(ID_BUTTON_START, ICON::PLAY, "Start or stop the render"_s);
		_pauseButton = AddIconButton(ID_BUTTON_PAUSE, ICON::PAUSE, "Pause the render and keep the scene; click again to resume"_s, true);
		AddIconButton(ID_BUTTON_RELOAD, ICON::RELOAD, "Reload the scene and restart the render"_s);
		AddStaticText(0, cinema::BFH_LEFT, 8, 0, maxon::String(), 0);
		// allowFiltering: with the list open, typing narrows it, for scenes with many cameras.
		AddComboBox(ID_COMBO_CAMERA, cinema::BFH_LEFT, 170, 0, false, true);
		_lockButton = AddIconButton(ID_BUTTON_LOCK, ICON::LOCK_OPEN, "Lock the camera: the render keeps the view it has now"_s);
		AddStaticText(0, cinema::BFH_LEFT, 8, 0, maxon::String(), 0);
		AddIconButton(ID_BUTTON_SNAPSHOT, ICON::SNAPSHOT, "Send the picture as it is now to the Picture Viewer"_s);
		AddStaticText(0, cinema::BFH_LEFT, 8, 0, maxon::String(), 0);
		AddEditNumberArrows(ID_EDIT_ZOOM, cinema::BFH_LEFT, 70, 0);
		AddIconButton(ID_BUTTON_FRAME, ICON::FRAME, "Show the whole picture, centred"_s);
		AddStaticText(0, cinema::BFH_SCALEFIT, 0, 0, maxon::String(), 0);
		AddComboBox(ID_COMBO_PASS, cinema::BFH_RIGHT, 170, 0);
		AddComboBox(ID_COMBO_ENGINE, cinema::BFH_RIGHT, 90, 0);
		AddIconButton(ID_BUTTON_SETTINGS, ICON::SETTINGS, "Open the Render Settings"_s);
	}
	GroupEnd();

	AddUserArea(ID_AREA_IMAGE, cinema::BFH_SCALEFIT | cinema::BFV_SCALEFIT, 0, 0);
	AttachUserArea(_image, ID_AREA_IMAGE);
	_image.SetNavigationHandler(this);

	GroupBegin(ID_GROUP_STATUS, cinema::BFH_SCALEFIT, 0, 1, maxon::String(), 0);
	{
		GroupBorderSpace(6, 2, 6, 3);
		GroupSpace(12, 0);
		// The time, the memory and what renders, as Blender reports it: one area that takes the room up to
		// the samples bar and gives way when the window gets narrow (IprStatusArea).
		AddUserArea(ID_AREA_STATUS, cinema::BFH_SCALEFIT, 0, 0);
		AttachUserArea(_status, ID_AREA_STATUS);
		AddUserArea(ID_AREA_PROGRESS, cinema::BFH_RIGHT, 290, 0);
		AttachUserArea(_progress, ID_AREA_PROGRESS);
	}
	GroupEnd();
	return true;
}

cinema::Bool IprDialog::InitValues()
{
	AddChild(ID_COMBO_ENGINE, CYCLES_ENGINE_CYCLES, "Cycles"_s);
	AddChild(ID_COMBO_ENGINE, CYCLES_ENGINE_EEVEE, "Eevee"_s);
	ShowZoom();

	// Before the first start: show the engine and passes the Render Settings ask for.
	IprController& ipr = IprController::Get();
	ipr.SetEngineOverride(ipr.GetEngineOverride());

	_controlsShown = false;
	RefreshCameras(true);
	RefreshPasses(true);
	RefreshControls(true);
	RefreshMenu();
	SetTimer(IPR_TIMER_MILLISECONDS);
	return true;
}

void IprDialog::RefreshMenu()
{
	IprController& ipr = IprController::Get();
	const maxon::Bool fit = ipr.IsFitWindow();
	const maxon::Float64 scale = ipr.GetResolutionScale();
	MenuInitString(ID_MENU_FIT_WINDOW, true, fit);
	MenuInitString(ID_MENU_SCALE_25, true, !fit && maxon::Abs(scale - 0.25) < 0.001);
	MenuInitString(ID_MENU_SCALE_50, true, !fit && maxon::Abs(scale - 0.5) < 0.001);
	MenuInitString(ID_MENU_SCALE_100, true, !fit && maxon::Abs(scale - 1.0) < 0.001);
	MenuInitString(ID_MENU_SCALE_200, true, !fit && maxon::Abs(scale - 2.0) < 0.001);
	MenuInitString(ID_MENU_SHOW_BLENDER, true, ipr.IsBlenderWindowShown());
	// Greyed while the IPR holds no scene (stopped, starting, failed).
	MenuInitString(ID_MENU_EXPORT_BLEND, ipr.CanExportBlendFile(), false);
	// The menu "Viewport" is only there while the viewport IPR is available (CreateLayout).
	if (!IsViewportIprAvailable())
		return;
	const maxon::Float64 viewScale = ipr.GetViewScale();
	MenuInitString(ID_MENU_IN_WINDOW, IsIprInView(), false);
	MenuInitString(ID_MENU_VIEW_SCALE_25, true, maxon::Abs(viewScale - 0.25) < 0.001);
	MenuInitString(ID_MENU_VIEW_SCALE_50, true, maxon::Abs(viewScale - 0.5) < 0.001);
	MenuInitString(ID_MENU_VIEW_SCALE_100, true, maxon::Abs(viewScale - 1.0) < 0.001);
	MenuInitString(ID_MENU_VIEW_SCALE_200, true, maxon::Abs(viewScale - 2.0) < 0.001);
}

void IprDialog::RefreshCameras(maxon::Bool force)
{
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	maxon::BaseArray<cinema::BaseObject*> cameras;
	if (doc)
		CollectCameras(doc->GetFirstObject(), cameras);

	maxon::String names;
	for (cinema::BaseObject* camera : cameras)
		names += FormatString("@\n@\n", camera->GetName(), camera->GetGUID());

	IprController& ipr = IprController::Get();
	if (force || names != _cameraNames)
	{
		_cameraNames = names;
		_cameraIds.Reset();
		FreeChildren(ID_COMBO_CAMERA);
		AddChild(ID_COMBO_CAMERA, CAMERA_RENDER_VIEW, "< Render View >"_s);
		AddChild(ID_COMBO_CAMERA, CAMERA_AUTO, "< Auto >"_s);
		for (cinema::BaseObject* camera : cameras)
		{
			AddChild(ID_COMBO_CAMERA, CAMERA_FIRST_OBJECT + cinema::Int32(_cameraIds.GetCount()), camera->GetName());
			_cameraIds.Append(camera->GetGUID()) iferr_ignore("The entry then selects nothing.");
		}
	}

	// Show what the controller uses. A chosen camera that is not there (deleted, or another document is active) shows as
	// the render view, which the controller renders meanwhile; the choice stays, for an undo or the way back.
	cinema::Int32 selected = CAMERA_RENDER_VIEW;
	if (ipr.GetCameraMode() == IPRCAMERA::AUTO)
	{
		selected = CAMERA_AUTO;
	}
	else if (ipr.GetCameraMode() == IPRCAMERA::OBJECT)
	{
		const cinema::BaseObject* const camera = ipr.GetCameraObject(doc);
		maxon::Int index = NOTOK;
		for (maxon::Int i = 0; camera && i < _cameraIds.GetCount(); ++i)
		{
			if (_cameraIds[i] == camera->GetGUID())
				index = i;
		}
		if (index != NOTOK)
			selected = CAMERA_FIRST_OBJECT + cinema::Int32(index);
	}
	SetInt32(ID_COMBO_CAMERA, selected);
}

void IprDialog::RefreshPasses(maxon::Bool force)
{
	IprController& ipr = IprController::Get();
	const maxon::Block<const IprPass> passes = ipr.GetPasses();
	if (force || ipr.GetEngine() != _shownEngine || maxon::Int32(passes.GetCount()) != _shownPassCount)
	{
		_shownEngine = ipr.GetEngine();
		_shownPassCount = maxon::Int32(passes.GetCount());
		FreeChildren(ID_COMBO_PASS);
		for (maxon::Int i = 0; i < passes.GetCount(); ++i)
			AddChild(ID_COMBO_PASS, cinema::Int32(i), maxon::String(passes[i].label));
		SetInt32(ID_COMBO_ENGINE, _shownEngine);
	}
	SetInt32(ID_COMBO_PASS, ipr.GetPass());
}

void IprDialog::RefreshControls(maxon::Bool force)
{
	IprController& ipr = IprController::Get();
	const IPRSTATE state = ipr.GetState();
	if (force || !_controlsShown || state != _shownState)
	{
		const maxon::Bool stopped = state == IPRSTATE::STOPPED || state == IPRSTATE::FAILED;
		SetButtonIcon(_startButton, stopped ? ICON::PLAY : ICON::STOP);
		// A paused render shows on the button: white bars on blue.
		if (_pauseButton)
			_pauseButton->SetToggleState(state == IPRSTATE::PAUSED);
		SetButtonIcon(_pauseButton, state == IPRSTATE::PAUSED ? ICON::PAUSE_ACTIVE : ICON::PAUSE);
		Enable(ID_BUTTON_PAUSE, state == IPRSTATE::RUNNING || state == IPRSTATE::PAUSED);
		_shownState = state;
		RefreshMenu();	// File > "Export Blender File..." follows the state
	}
	// Every time, not only when the state changes: a second failure can have another reason
	// (SetMessage redraws only when the text differs).
	if (IsIprInView())
	{
		// The session shows in a view (0.4.0): its frames go there, and this window keeps its controls and menus.
		_image.SetMessage("The IPR renders in a view of Cinema 4D.\nViewport > Show in Window brings it back here."_s);
	}
	else
	{
		switch (state)
		{
			case IPRSTATE::STARTING:
			{
				const maxon::String waiting = ipr.GetWaitingText();
				_image.SetMessage(waiting.IsPopulated() ? waiting : "Starting Blender..."_s);
				break;
			}
			case IPRSTATE::FAILED:
				// No usable Blender: the click opens the page where one is chosen.
				_image.SetMessage(ipr.GetMessage() + (ipr.IsBlenderMissing() ? "\nClick here to open the Preferences, or press Start to try again."_s
					: "  Click here or press Start to start again."_s));
				break;
			case IPRSTATE::STOPPED: _image.SetMessage(_image.GetFrame().frameId == 0 ? "Press Start to render the scene."_s : maxon::String()); break;
			default: _image.SetMessage(maxon::String()); break;
		}
	}
	if (force || !_controlsShown || ipr.IsCameraLocked() != _shownLock)
	{
		_shownLock = ipr.IsCameraLocked();
		SetButtonIcon(_lockButton, _shownLock ? ICON::LOCK_CLOSED : ICON::LOCK_OPEN);
	}
	_controlsShown = true;
}

void IprDialog::RefreshStatus()
{
	IprController& ipr = IprController::Get();
	const FrameStatus status = ipr.GetStatus();

	const maxon::Int seconds = maxon::Int(ipr.GetElapsedSeconds());
	const maxon::String time = "Time:  "_s + TwoDigits(seconds / 3600) + ":"_s + TwoDigits((seconds / 60) % 60) + ":"_s + TwoDigits(seconds % 60);
	if (time != _shownTime)
	{
		_shownTime = time;
		_status.Set(IprStatusArea::TIME, time);
	}

	const IprMemory memory = ipr.GetMemory();
	const maxon::String ram = "RAM:  "_s + MemoryText(memory.ram, memory.ramTotal);
	if (ram != _shownRam)
	{
		_shownRam = ram;
		_status.Set(IprStatusArea::RAM, ram);
	}
	const maxon::String vram = "VRAM:  "_s + MemoryText(memory.vram, memory.vramTotal);
	if (vram != _shownVram)
	{
		_shownVram = vram;
		_status.Set(IprStatusArea::VRAM, vram);
	}

	const maxon::String osl = ipr.GetOslNotice();
	if (osl != _shownOsl)
	{
		_shownOsl = osl;
		_status.Set(IprStatusArea::OSL, osl.IsPopulated() ? "OSL on (slower)"_s : maxon::String(), osl);
	}

	// (The manual mode: a change that was not sent is said where the device is named, until Reload. An export of a
	// Blender file is said there while it runs and for a while after it ended, and so is a Blender that has not
	// answered for long.)
	const maxon::String exported = ipr.GetExportText();
	const maxon::String waiting = ipr.GetWaitingText();
	const maxon::String device = exported.IsPopulated() ? exported : waiting.IsPopulated() ? waiting : ipr.IsRefreshWaiting() ? "Scene changed: Reload to update"_s : ipr.GetDeviceText();
	if (device != _shownDevice)
	{
		_shownDevice = device;
		_status.Set(IprStatusArea::DEVICE, device);
	}

	_progress.Set(status.state == VIEWSTATE::STOPPED ? 0 : status.sample, status.state == VIEWSTATE::STOPPED ? 0 : status.samples);
}

// The field shows the picture's zoom, which the image area keeps in steps of 0.1 %
// (IprImageArea::SetZoom), so the two always agree and the field shows at most one decimal.
void IprDialog::ShowZoom()
{
	_shownZoom = _image.GetZoom();
	SetPercent(ID_EDIT_ZOOM, _shownZoom, 2.0, 6400.0, 5.0);
}

// Milliseconds since @p start, for the durations in the trace (ipr_trace.h): what each entry point of
// the window costs Cinema 4D's main thread.
static maxon::Float64 MillisecondsSince(const maxon::TimeValue& start)
{
	return (maxon::TimeValue::GetTime() - start).GetMilliseconds();
}

void IprDialog::ShowNewFrame()
{
	// While the IPR shows in a view its frames are the view's (viewport_ipr.h).
	if (IsIprInView())
		return;
	const maxon::TimeValue started = maxon::TimeValue::GetTime();
	IprController& ipr = IprController::Get();
	FollowLooks();
	// A frame that has its look now (submitted below).
	maxon::Float64 gradedAspect = 0.0;
	if (_looks.Take(_incoming, gradedAspect) && ipr.GetState() != IPRSTATE::STOPPED)
	{
		_image.SetFrame(_incoming, cinema::GetActiveDocument(), gradedAspect);
		ipr.NoteFrame(_image.GetFrame());
		TraceIpr("shown_look", maxon::Float64(_image.GetFrame().frameId));
	}
	if (!ipr.ReadFrame(_incoming, IPR_FRAME_SECONDS))
		return;
	finally { TraceIpr("show_ms", MillisecondsSince(started)); };
	// A frame that was still under way when the render was stopped is not shown.
	if (ipr.GetState() == IPRSTATE::STOPPED)
		return;
	// A frame equal to the one on screen (Blender drew again without anything new) is not converted and
	// drawn again.
	const Frame& onScreen = _image.GetFrame();
	if (_looks.IsOn() ? _looks.HasContent(_incoming) : _incoming.contentHash != 0 && _incoming.contentHash == onScreen.contentHash &&
		_incoming.width == onScreen.width && _incoming.height == onScreen.height)
	{
		TraceIpr("same", maxon::Float64(_incoming.frameId));
		return;
	}
	// With "Fit Window" the frame shows more than the camera's picture.
	const CameraFraming& framing = ipr.GetFraming();
	const maxon::Bool wider = framing.frameWidth < maxon::Float64(framing.width) - 0.5 || framing.frameHeight < maxon::Float64(framing.height) - 0.5;
	const maxon::Float64 cameraAspect = wider ? ipr.GetFrameAspect() : 0.0;
	if (_looks.IsOn())
	{
		// Shown when it has its look: Take() above, on the thread's core message.
		maxon::Int32 x0, y0, x1, y1;
		GetCameraRect(_incoming.width, _incoming.height, cameraAspect, x0, y0, x1, y1);
		_looks.Submit(_incoming, x0, y0, x1, y1, cameraAspect);
		return;
	}
	_image.SetFrame(_incoming, cinema::GetActiveDocument(), cameraAspect);
	ipr.NoteFrame(_image.GetFrame());
	TraceIpr("shown", maxon::Float64(_image.GetFrame().frameId));
}

void IprDialog::FollowLooks()
{
	IprController& ipr = IprController::Get();
	const maxon::Bool wasOn = _looks.IsOn();
	// Pass 0 is the picture itself.
	if (!_looks.Follow(cinema::GetActiveDocument(), ipr.GetPass() == 0))
		return;
	// The frame on screen again, with the look as it is now. Blender is not asked for anything.
	if (!wasOn)
	{
		const Frame& shown = _image.GetFrame();
		if (_looks.IsOn() && shown.width > 0 && !shown.pixels.IsEmpty())
		{
			Frame frame;
			iferr (frame.pixels.CopyFrom(shown.pixels))
				return;
			frame.width = shown.width;
			frame.height = shown.height;
			frame.frameId = shown.frameId;
			frame.contentHash = shown.contentHash;
			maxon::Int32 x0, y0, x1, y1;
			_image.GetCameraRect(x0, y0, x1, y1);
			_looks.Submit(frame, x0, y0, x1, y1, _image.GetCameraAspect());
		}
	}
	else if (_looks.IsOn())
	{
		_looks.SubmitAgain();
	}
	else
	{
		maxon::Float64 cameraAspect = 0.0;
		if (_looks.TakeUngraded(_incoming, cameraAspect))
			_image.SetFrame(_incoming, cinema::GetActiveDocument(), cameraAspect);
	}
}

void IprDialog::Timer(const cinema::BaseContainer& msg)
{
	TraceIpr("timer");
	const maxon::TimeValue started = maxon::TimeValue::GetTime();
	finally { TraceIpr("timer_ms", MillisecondsSince(started)); };
	IprController& ipr = IprController::Get();
	// While the IPR shows in a view the plugin's message plugin drives it (viewport_ipr.h); the window only shows its state.
	if (!IsIprInView())
	{
		// The render follows the size of the picture area ("Fit Window").
		ipr.SetWindowSize(_image.GetWidth(), _image.GetHeight());
		_image.SetFill(ipr.IsFitWindow());
		IprFollowTimer(&ShowWindowFrame);
	}

	RefreshControls(false);
	RefreshPasses(false);
	RefreshStatus();
	// The area frames the picture anew by itself when the window or the frame changes size.
	if (_image.GetZoom() != _shownZoom)
		ShowZoom();
	// The camera list follows the document, and the picture on screen its view transform (a finished or paused render
	// sends no new frame to convert); a few times a second is often enough.
	if (++_ticks % 20 == 0)
	{
		RefreshCameras(false);
		if (!IsIprInView())
		{
			_image.FollowColours(cinema::GetActiveDocument());
			FollowLooks();
		}
	}
}

void IprDialog::FollowEvaluation(maxon::Bool evaluated)
{
	// (ipr_follow.h: only in a modal loop, and only with live updates.)
	IprFollowEvaluated(evaluated, &ShowWindowFrame);
}

// --- navigating from the picture --------------------------------------------------------------
// The picture's drag is a modal loop (ipr_image_area.cpp, NavigationDrag): the timer does not run
// and messages wait, so each step here does what the timer would: the camera is moved, sent while
// Blender is idle (IprController::FollowCamera), and the newest frame shown; Cinema 4D's view that
// shows the camera is redrawn too, but never for more than half of the time, so that a slow view
// (a heavy scene) does not hold the IPR back.

maxon::Bool IprDialog::BeginNavigation(IPRNAV mode, maxon::Float64 imageX, maxon::Float64 imageY, maxon::Float64 zoom, maxon::Int32 qualifier)
{
	const Frame& shown = _image.GetFrame();
	const maxon::String refused = BeginIprNavigation(_navigation, mode, imageX, imageY, shown.width, shown.height, zoom, (qualifier & cinema::QCTRL) != 0);
	if (refused.IsPopulated())
	{
		TraceIpr("nav_refused");
		cinema::StatusSetText("Cycles Render IPR: "_s + refused);
		return false;
	}
	const maxon::Bool parallel = _navigation.GetCamera() && CameraValues::Read(_navigation.GetCamera()).kind == CAMERAKIND::ORTHOGRAPHIC;
	cinema::StatusSetText(FormatString("Cycles Render IPR: @ \"@\"", NavigationVerb(mode, parallel), _navigation.GetCamera()->GetName()));
	_nextViewRedraw = 0.0;
	_viewBehind = false;
	return true;
}

void IprDialog::RedrawNavigatedView()
{
	const maxon::Float64 started = cinema::GeGetMilliSeconds();
	if (started < _nextViewRedraw)
		return;
	cinema::BaseDraw* const view = _navigation.GetView();
	cinema::DRAWFLAGS flags = cinema::DRAWFLAGS::NO_THREAD | cinema::DRAWFLAGS::NO_ANIMATION | cinema::DRAWFLAGS::INDRAG;
	flags |= view ? cinema::DRAWFLAGS::ONLY_BASEDRAW : cinema::DRAWFLAGS::ONLY_ACTIVE_VIEW;
	cinema::DrawViews(flags, view);
	const maxon::Float64 ended = cinema::GeGetMilliSeconds();
	_nextViewRedraw = ended + (ended - started);
	_viewBehind = false;
	TraceIpr("nav_view_ms", ended - started);
}

void IprDialog::Navigate(maxon::Float64 dx, maxon::Float64 dy)
{
	TraceIpr("nav_step");
	_navigation.Step(dx, dy);
	IprController::Get().FollowCamera();
	_viewBehind = true;
	RedrawNavigatedView();
	ShowNewFrame();
	RefreshStatus();
}

void IprDialog::NavigationIdle()
{
	// The camera as it is after the evaluation (an expression may have turned it), and Blender idle again.
	IprController::Get().FollowCamera();
	if (_viewBehind)
		RedrawNavigatedView();
	ShowNewFrame();
	// The status line (time, samples) is the timer's, which does not run during the drag.
	RefreshStatus();
}

void IprDialog::EndNavigation(maxon::Bool cancelled)
{
	if (cancelled)
		_navigation.Cancel();
	else
		_navigation.End();
	IprController::Get().FollowCamera();
	cinema::StatusClear();
}

cinema::Bool IprDialog::CoreMessage(cinema::Int32 id, const cinema::BaseContainer& msg)
{
	// What the controller does with the message is the follower's (ipr_follow.h), while the window drives: the IPR shows in
	// the window. In a view the plugin's message plugin drives (viewport_ipr.h).
	const maxon::TimeValue started = maxon::TimeValue::GetTime();
	finally { TraceIpr("core_ms", MillisecondsSince(started)); };
	if (id == ID_CORE_MESSAGE)
	{
		if (!IsIprInView())
			IprFollowCoreMessage(id, msg, &ShowWindowFrame);
		return true;
	}
	if (!IsIprInView())
		IprFollowCoreMessage(id, msg, &ShowWindowFrame);
	if (id == EVMSG_CHANGE)
		RefreshCameras(false);
	return cinema::GeDialog::CoreMessage(id, msg);
}

void IprDialog::SendSnapshot()
{
	// (In a view, the view's newest frame: viewport_ipr.h.)
	cinema::BaseBitmap* bitmap = IsIprInView() ? CreateViewportIprBitmap(cinema::GetActiveDocument()) : _image.CreateFloatBitmap(cinema::GetActiveDocument());
	if (!bitmap)
		return;
	ShowInPictureViewer(bitmap, "Cycles Render IPR"_s);
	cinema::BaseBitmap::Free(bitmap);
}

maxon::Bool IprDialog::SaveImage(const cinema::Filename& file)
{
	cinema::BaseBitmap* bitmap = IsIprInView() ? CreateViewportIprBitmap(cinema::GetActiveDocument()) : _image.CreateFloatBitmap(cinema::GetActiveDocument());
	if (!bitmap)
		return false;
	const maxon::Bool saved = bitmap->Save(file, FILTER_EXR, nullptr, cinema::SAVEBIT::USE32BITCHANNELS) == cinema::IMAGERESULT::OK;
	cinema::BaseBitmap::Free(bitmap);
	return saved;
}

void IprDialog::ExportBlend(cinema::Filename file)
{
	if (file.IsPopulated() && !file.CheckSuffix("blend"_s))
		file.SetSuffix("blend"_s);
	// A refusal (no scene, an export still running) is said in the status line like the result.
	IprController::Get().ExportBlendFile(file.GetString());
	RefreshStatus();
}

void IprDialog::SetZoomPercent(maxon::Float64 percent)
{
	_image.SetZoom(percent / 100.0);
	ShowZoom();
}

void IprDialog::TypeZoomPercent(maxon::Float64 percent)
{
	// What the field holds after typing, unrounded; then the message the field sends.
	SetPercent(ID_EDIT_ZOOM, percent / 100.0, 2.0, 6400.0, 5.0);
	Command(ID_EDIT_ZOOM, cinema::BaseContainer(cinema::BFM_ACTION));
}

maxon::Float64 IprDialog::GetZoomField() const
{
	maxon::Float value = 0.0;
	return GetFloat(ID_EDIT_ZOOM, value) ? maxon::Float64(value) : 0.0;
}

cinema::Bool IprDialog::Command(cinema::Int32 id, const cinema::BaseContainer& msg)
{
	IprController& ipr = IprController::Get();
	switch (id)
	{
		case ID_BUTTON_START:
		{
			if (ipr.GetState() == IPRSTATE::STOPPED || ipr.GetState() == IPRSTATE::FAILED)
				ipr.Start();
			else
				ipr.Stop();
			break;
		}
		case ID_BUTTON_PAUSE: ipr.TogglePause(); break;
		case ID_BUTTON_RELOAD: ipr.Reload(); break;
		case ID_BUTTON_LOCK: ipr.SetCameraLock(!ipr.IsCameraLocked()); break;
		case ID_BUTTON_SNAPSHOT:
		case ID_MENU_SNAPSHOT: SendSnapshot(); break;
		case ID_BUTTON_FRAME:
		{
			_image.FrameImage();
			ShowZoom();
			break;
		}
		case ID_BUTTON_SETTINGS: cinema::CallCommand(COMMAND_EDIT_RENDER_SETTINGS); break;

		case ID_EDIT_ZOOM:
		{
			// A typed 47.25 % becomes 47.3 % in the picture, and the field is set to what the picture
			// uses. While the arrows are dragged the field is left alone, so that the drag goes on
			// from its own value; the last message of a drag has BFM_ACTION_INDRAG false.
			maxon::Float zoom = 1.0;
			if (GetFloat(ID_EDIT_ZOOM, zoom))
				_image.SetZoom(zoom);
			if (msg.GetBool(cinema::BFM_ACTION_INDRAG))
				_shownZoom = _image.GetZoom();	// keeps Timer() from setting the field meanwhile
			else
				ShowZoom();
			break;
		}
		case ID_AREA_IMAGE:
		{
			const cinema::Int32 what = msg.GetInt32(cinema::BFM_ACTION_VALUE);
			if (what == IPR_IMAGE_ZOOM_CHANGED)
				ShowZoom();
			else if (what == IPR_IMAGE_CLICKED && ipr.IsBlenderMissing())
				cinema::PrefsLib_OpenDialog(ID_PREFERENCES);	// Preferences > Renderer > Cycles Render
			else if (what == IPR_IMAGE_CLICKED && ipr.GetState() == IPRSTATE::FAILED)
				ipr.Start();
			break;
		}
		case ID_COMBO_CAMERA:
		{
			cinema::Int32 selected = CAMERA_RENDER_VIEW;
			GetInt32(ID_COMBO_CAMERA, selected);
			if (selected == CAMERA_AUTO)
			{
				ipr.SetCamera(IPRCAMERA::AUTO);
			}
			else if (selected >= CAMERA_FIRST_OBJECT && selected - CAMERA_FIRST_OBJECT < _cameraIds.GetCount())
			{
				maxon::BaseArray<cinema::BaseObject*> cameras;
				cinema::BaseDocument* const doc = cinema::GetActiveDocument();
				if (doc)
					CollectCameras(doc->GetFirstObject(), cameras);
				cinema::BaseObject* chosen = nullptr;
				for (cinema::BaseObject* camera : cameras)
				{
					if (camera->GetGUID() == _cameraIds[selected - CAMERA_FIRST_OBJECT])
						chosen = camera;
				}
				ipr.SetCamera(IPRCAMERA::OBJECT, chosen);
			}
			else
			{
				ipr.SetCamera(IPRCAMERA::RENDER_VIEW);
			}
			break;
		}
		case ID_COMBO_PASS:
		{
			cinema::Int32 pass = 0;
			if (GetInt32(ID_COMBO_PASS, pass))
				ipr.SetPass(pass);
			break;
		}
		case ID_COMBO_ENGINE:
		{
			cinema::Int32 engine = CYCLES_ENGINE_CYCLES;
			if (GetInt32(ID_COMBO_ENGINE, engine))
			{
				// Choosing the engine of the Render Settings means "follow the Render Settings" again. A
				// document without Cycles Render's settings has those of the Preferences' Default Engine
				// (GetDocumentRenderSettings).
				cinema::BaseDocument* const doc = cinema::GetActiveDocument();
				const cinema::Int32 fromSettings = GetDocumentRenderSettings(doc).GetInt32(CYCLES_ENGINE, CYCLES_ENGINE_CYCLES);
				ipr.SetEngineOverride(engine == fromSettings ? NOTOK : engine);
				RefreshPasses(false);
			}
			break;
		}

		case ID_MENU_SAVE:
		{
			cinema::Filename file;
			const Frame* const shown = IsIprInView() ? GetViewportIprFrame() : &_image.GetFrame();
			if (shown && shown->frameId != 0 && file.FileSelect(cinema::FILESELECTTYPE::IMAGES, cinema::FILESELECT::SAVE, "Save IPR Image"_s, "exr"_s))
			{
				if (!SaveImage(file))
					cinema::MessageDialog("The image could not be saved."_s);
			}
			break;
		}
		case ID_MENU_EXPORT_BLEND:
		{
			// Without a scene (the entry is greyed then) the refusal is said in the status line, without a dialog.
			if (!ipr.CanExportBlendFile())
			{
				ExportBlend(cinema::Filename());
				break;
			}
			// The document's name and folder as the default: "Scene.c4d" becomes "Scene.blend".
			cinema::Filename file;
			if (cinema::BaseDocument* const doc = cinema::GetActiveDocument())
			{
				file = doc->GetDocumentName();
				file.SetSuffix("blend"_s);
				if (doc->GetDocumentPath().IsPopulated())
					file = doc->GetDocumentPath() + file;
			}
			if (file.FileSelect(cinema::FILESELECTTYPE::ANYTHING, cinema::FILESELECT::SAVE, "Export Blender File"_s, "blend"_s))
				ExportBlend(file);
			break;
		}
		case ID_MENU_CLOSE:
		{
			// (While the IPR shows in a view, the window goes and the view goes on: AskClose().)
			if (!IsIprInView())
			{
				IprFollowEnd();
				ipr.Stop();
			}
			Close();
			// The window is gone and its controls with it: nothing of it is refreshed any more.
			return true;
		}
		case ID_MENU_IN_WINDOW: ShowIprInWindow(); break;
		case ID_MENU_VIEW_SCALE_25:
		case ID_MENU_VIEW_SCALE_50:
		case ID_MENU_VIEW_SCALE_100:
		case ID_MENU_VIEW_SCALE_200:
		{
			ipr.SetViewScale(id == ID_MENU_VIEW_SCALE_25 ? 0.25 : id == ID_MENU_VIEW_SCALE_50 ? 0.5 : id == ID_MENU_VIEW_SCALE_100 ? 1.0 : 2.0);
			RefreshMenu();
			break;
		}
		case ID_MENU_FIT_WINDOW: ipr.SetFitWindow(true); RefreshMenu(); break;
		case ID_MENU_ADD_MATERIAL:
		case ID_MENU_ADD_CAMERA:
		case ID_MENU_ADD_CAMERA_TAG:
		case ID_MENU_ADD_OBJECT_TAG:
		case ID_MENU_ADD_LIGHT:
		case ID_MENU_ADD_LIGHT_TAG:
		case ID_MENU_ADD_FOG:
		case ID_MENU_ADD_ENVIRONMENT:
		case ID_MENU_ADD_WORLD_MATERIAL:
		case ID_MENU_ADD_SCATTER:
		case ID_MENU_ADD_PROXY:
		case ID_MENU_ADD_SPLAT:
		{
			const IPRADD what = id == ID_MENU_ADD_MATERIAL ? IPRADD::CYCLES_MATERIAL : id == ID_MENU_ADD_CAMERA ? IPRADD::CAMERA_WITH_TAG
				: id == ID_MENU_ADD_CAMERA_TAG ? IPRADD::CAMERA_TAG : id == ID_MENU_ADD_LIGHT ? IPRADD::CYCLES_LIGHT
				: id == ID_MENU_ADD_LIGHT_TAG ? IPRADD::LIGHT_TAG : id == ID_MENU_ADD_FOG ? IPRADD::CYCLES_FOG
				: id == ID_MENU_ADD_ENVIRONMENT ? IPRADD::CYCLES_ENVIRONMENT : id == ID_MENU_ADD_WORLD_MATERIAL ? IPRADD::CYCLES_WORLD_MATERIAL
				: id == ID_MENU_ADD_SCATTER ? IPRADD::CYCLES_SCATTER : id == ID_MENU_ADD_PROXY ? IPRADD::CYCLES_PROXY
				: id == ID_MENU_ADD_SPLAT ? IPRADD::CYCLES_SPLAT : IPRADD::OBJECT_TAG;
			maxon::String message;
			AddToDocument(cinema::GetActiveDocument(), what, message);
			cinema::StatusSetText("Cycles Render: "_s + message);
			break;
		}
		case ID_MENU_SCALE_25:
		case ID_MENU_SCALE_50:
		case ID_MENU_SCALE_100:
		case ID_MENU_SCALE_200:
		{
			ipr.SetFitWindow(false);
			ipr.SetResolutionScale(id == ID_MENU_SCALE_25 ? 0.25 : id == ID_MENU_SCALE_50 ? 0.5 : id == ID_MENU_SCALE_100 ? 1.0 : 2.0);
			RefreshMenu();
			break;
		}
		case ID_MENU_SHOW_BLENDER: ipr.ShowBlenderWindow(!ipr.IsBlenderWindowShown()); RefreshMenu(); break;
		case ID_MENU_RESTART_BLENDER:
		{
			const maxon::Bool wasRunning = ipr.GetState() != IPRSTATE::STOPPED && ipr.GetState() != IPRSTATE::FAILED;
			ipr.RestartBlender();
			if (wasRunning)
				ipr.Start();
			break;
		}
	}
	RefreshControls(false);
	return true;
}

cinema::Bool IprDialog::AskClose()
{
	// Closing the window ends the render; Blender stays for the next time the window opens. While the IPR shows in a view
	// (0.4.0) the window only goes: the view keeps rendering, driven by the plugin's message plugin.
	if (!IsIprInView())
	{
		IprFollowEnd();
		IprController::Get().Stop();
	}
	return false;
}

void IprDialog::DestroyWindow()
{
	// The window goes, whether or not AskClose() was asked first: its timer stops, and a timer that
	// stands still must not read as a modal loop to the scene hook and the frame thread
	// (IsIprInModalLoop). If the window is made again, its timer says so at its first tick. (In a view the view's timer
	// drives and says it.)
	if (!IsIprInView())
		IprFollowEnd();
	// Cinema 4D frees the window's controls with it (GeDialog::DestroyWindow: every stored pointer to a custom GUI is
	// invalid from here on); CreateLayout() sets them again when the window is made anew.
	_startButton = nullptr;
	_pauseButton = nullptr;
	_lockButton = nullptr;
}

// --- the command ----------------------------------------------------------------------------

class IprCommand : public cinema::CommandData
{
public:
	virtual cinema::Bool Execute(cinema::BaseDocument* doc, cinema::GeDialog* parentManager) override
	{
		OpenIprDialog();
		return true;
	}

	virtual cinema::Bool RestoreLayout(void* secret) override
	{
		if (!g_dialog)
		{
			iferr (g_dialog = NewObj(IprDialog))
				return false;
		}
		return g_dialog->RestoreLayout(ID_IPR_COMMAND, 0, secret);
	}
};

void OpenIprDialog()
{
	if (!g_dialog)
	{
		iferr (g_dialog = NewObj(IprDialog))
			return;
	}
	g_dialog->Open(cinema::DLG_TYPE::ASYNC, ID_IPR_COMMAND, -1, -1, 960, 600);
}

void FreeIprDialog()
{
	IprFollowEnd();
	DeleteObj(g_dialog);
	for (cinema::BaseBitmap*& icon : g_icons)
		cinema::BaseBitmap::Free(icon);
}

void FollowIprEvaluationInWindow(maxon::Bool evaluated)
{
	if (g_dialog && g_dialog->IsOpen())
		g_dialog->FollowEvaluation(evaluated);
}

maxon::Bool IsIprDialogOpen()
{
	return g_dialog && g_dialog->IsOpen();
}

maxon::Int GetIprDialogCameraCount()
{
	return g_dialog && g_dialog->IsOpen() ? g_dialog->GetCameraCount() : NOTOK;
}

const Frame* GetIprDialogFrame()
{
	return g_dialog && g_dialog->IsOpen() ? &g_dialog->GetImage().GetFrame() : nullptr;
}

maxon::String GetIprDialogMessage()
{
	return g_dialog && g_dialog->IsOpen() ? g_dialog->GetImage().GetMessage() : maxon::String();
}

maxon::String GetIprDialogDeviceText()
{
	return g_dialog && g_dialog->IsOpen() ? g_dialog->GetShownDevice() : maxon::String();
}

maxon::String GetIprDialogOslNotice()
{
	return g_dialog && g_dialog->IsOpen() ? g_dialog->GetShownOsl() : maxon::String();
}

void GetIprDialogInfo(maxon::Float64& zoom, maxon::Float64& zoomField, maxon::Float64& convertMilliseconds, maxon::Bool& open)
{
	open = g_dialog && g_dialog->IsOpen();
	zoom = g_dialog ? g_dialog->GetImage().GetZoom() : 0.0;
	zoomField = open ? g_dialog->GetZoomField() : 0.0;
	convertMilliseconds = g_dialog ? g_dialog->GetImage().GetLastConvertMilliseconds() : 0.0;
}

maxon::Bool GetIprImageScreenRect(maxon::Int32& left, maxon::Int32& top, maxon::Int32& width, maxon::Int32& height, maxon::Float64& centerX, maxon::Float64& centerY)
{
	if (!g_dialog || !g_dialog->IsOpen())
		return false;
	IprImageArea& image = g_dialog->GetImage();
	cinema::Int32 x = 0;
	cinema::Int32 y = 0;
	if (!image.Local2Screen(&x, &y))
		return false;
	left = x;
	top = y;
	width = image.GetWidth();
	height = image.GetHeight();
	image.GetCenter(centerX, centerY);
	return true;
}

maxon::Bool RunIprDialogCommand(const maxon::String& command, const maxon::String& argument, maxon::String& problem)
{
	if (command == "open"_s)
	{
		OpenIprDialog();
		return true;
	}
	if (command != "zoom"_s && command != "type_zoom"_s && command != "fit"_s && command != "snapshot"_s && command != "save"_s && command != "click"_s &&
			command != "pick_camera"_s && command != "export_blend"_s)
		return false;
	if (!g_dialog || !g_dialog->IsOpen())
	{
		problem = "the IPR window is not open"_s;
		return true;
	}

	if (command == "click"_s && argument == "image"_s)
	{
		// A plain click on the picture, as the area reports it.
		cinema::BaseContainer action(cinema::BFM_ACTION);
		action.SetInt32(cinema::BFM_ACTION_VALUE, IPR_IMAGE_CLICKED);
		g_dialog->Command(ID_AREA_IMAGE, action);
	}
	else if (command == "export_blend"_s)
	{
		// What File > "Export Blender File..." does once the file is chosen.
		g_dialog->ExportBlend(cinema::Filename(argument));
	}
	else if (command == "click"_s && argument == "export_blend"_s && IprController::Get().CanExportBlendFile())
	{
		// With a scene the entry opens a file dialog, which would wait for a hand.
		problem = "the entry opens a file dialog while the IPR holds a scene; use export_blend <file>"_s;
	}
	else if (command == "click"_s)
	{
		// The same call a click on the control makes.
		static const struct { const maxon::Char* name; cinema::Int32 id; } CONTROLS[] = {
			{ "start", ID_BUTTON_START }, { "pause", ID_BUTTON_PAUSE }, { "reload", ID_BUTTON_RELOAD }, { "lock", ID_BUTTON_LOCK },
			{ "snapshot", ID_BUTTON_SNAPSHOT }, { "frame", ID_BUTTON_FRAME }, { "settings", ID_BUTTON_SETTINGS },
			{ "close", ID_MENU_CLOSE }, { "restart_blender", ID_MENU_RESTART_BLENDER }, { "show_blender", ID_MENU_SHOW_BLENDER }, { "scale_50", ID_MENU_SCALE_50 }, { "fit_window", ID_MENU_FIT_WINDOW },
			{ "scale_100", ID_MENU_SCALE_100 }, { "add_material", ID_MENU_ADD_MATERIAL }, { "add_camera", ID_MENU_ADD_CAMERA },
			{ "add_camera_tag", ID_MENU_ADD_CAMERA_TAG }, { "add_object_tag", ID_MENU_ADD_OBJECT_TAG }, { "add_light", ID_MENU_ADD_LIGHT },
			{ "add_light_tag", ID_MENU_ADD_LIGHT_TAG }, { "add_fog", ID_MENU_ADD_FOG },
			{ "add_environment", ID_MENU_ADD_ENVIRONMENT }, { "add_world_material", ID_MENU_ADD_WORLD_MATERIAL },
			{ "add_scatter", ID_MENU_ADD_SCATTER }, { "add_proxy", ID_MENU_ADD_PROXY }, { "add_splat", ID_MENU_ADD_SPLAT },
			{ "export_blend", ID_MENU_EXPORT_BLEND },
			{ "in_window", ID_MENU_IN_WINDOW }, { "view_scale_25", ID_MENU_VIEW_SCALE_25 }, { "view_scale_50", ID_MENU_VIEW_SCALE_50 },
			{ "view_scale_100", ID_MENU_VIEW_SCALE_100 }, { "view_scale_200", ID_MENU_VIEW_SCALE_200 } };
		for (const auto& control : CONTROLS)
		{
			if (argument == maxon::String(control.name))
			{
				g_dialog->Command(control.id, cinema::BaseContainer());
				return true;
			}
		}
		problem = "the window has no control of that name"_s;
	}
	else if (command == "zoom"_s || command == "type_zoom"_s)
	{
		maxon::Float64 percent = 100.0;
		iferr (percent = argument.ToFloat())
			percent = 100.0;
		if (command == "zoom"_s)
			g_dialog->SetZoomPercent(percent);
		else
			g_dialog->TypeZoomPercent(percent);
	}
	else if (command == "pick_camera"_s)
	{
		maxon::Int index = 0;
		iferr (index = argument.ToInt())
			index = 0;
		if (index < 0 || index >= g_dialog->GetCameraCount())
			problem = "the camera list has no such entry"_s;
		else
			g_dialog->PickCamera(index);
	}
	else if (command == "fit"_s)
	{
		g_dialog->Command(ID_BUTTON_FRAME, cinema::BaseContainer());
	}
	else if (command == "snapshot"_s)
	{
		g_dialog->SendSnapshot();
	}
	else if (!g_dialog->SaveImage(cinema::Filename(argument)))
	{
		problem = "the image could not be saved"_s;
	}
	return true;
}

cinema::Bool RegisterIprCommand()
{
	cinema::BaseBitmap* icon = cinema::BaseBitmap::Alloc();
	if (icon && icon->Init(cinema::GeGetPluginResourcePath() + cinema::Filename("icons"_s) + cinema::Filename("cyclesrender.png"_s)) != cinema::IMAGERESULT::OK)
		cinema::BaseBitmap::Free(icon);

	// The command shares the renderer's plugin id, which Cinema 4D allows because ids are kept
	// per plugin type (ids.h). Cinema 4D owns the command object once it is registered.
	IprCommand* command = nullptr;
	iferr (command = NewObj(IprCommand))
	{
		cinema::BaseBitmap::Free(icon);
		return false;
	}
	const maxon::Bool registered = cinema::RegisterCommandPlugin(ID_IPR_COMMAND, cinema::GeLoadString(IDS_IPR_COMMAND_NAME), PLUGINFLAG_HIDEPLUGINMENU, icon,
		"Opens the live render window of Cycles Render."_s, command);
	cinema::BaseBitmap::Free(icon);
	return registered;
}

} // namespace cyclesrender
