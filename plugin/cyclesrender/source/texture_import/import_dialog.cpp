// SPDX-License-Identifier: Apache-2.0
// The window "Import Texture Folders" (import_dialog.h). Reading order: the list's area, what a drop brings, the window, the command.
//
// The list is drawn on the plugin's own widget base (gui/widget_area.h) and not Cinema 4D's tree view: a row is a path cut at its start, a line below it
// and a cross, which a tree view would need columns, a set of callbacks and drawing of its own for; and the whole window takes the drop.

#include "c4d.h"
#include "c4d_colors.h"
#include "c4d_commanddata.h"
#include "c4d_file.h"
#include "c4d_gui.h"
#include "c4d_resource.h"
#include "c4d_symbols.h"
#include "maxon/asset_draganddrop.h"
#include "maxon/configuration.h"

#include "../gui/widget_area.h"
#include "../ids.h"
#include "../prefs/settings.h"
#include "import_dialog.h"
#include "import_list.h"

MAXON_CONFIGURATION_BOOL(g_cyclesRenderLogDrops, false, maxon::CONFIGURATION_CATEGORY::DEVELOPMENT,
	"Cycles Render: write to the console what a drop on the window \"Import Texture Folders\" brings: its type, its data and what was read from it.");

namespace cyclesrender
{

enum
{
	ID_AREA_LIST = 1000,
	ID_BUTTON_ADD,
	ID_BUTTON_CLEAR,
	ID_COMBO_HEIGHT,
	ID_CHECK_OCCLUSION,
	ID_COMBO_NORMAL,
	ID_COMBO_SIZE,
	ID_TEXT_STATUS,
	ID_BUTTON_CREATE
};

// How often the window looks whether the words in the Preferences have changed.
static const cinema::Int32 TIMER_MILLISECONDS = 500;

// The widths offered as "Preferred Size", besides the largest.
struct SizeEntry
{
	cinema::Int32 size;
	const maxon::Char* name;
};
static const SizeEntry SIZE_ENTRIES[] = { { 512, "512" }, { 1024, "1K" }, { 2048, "2K" }, { 4096, "4K" }, { 8192, "8K" }, { 16384, "16K" } };

// ---- The list --------------------------------------------------------------------------------------------------------

/// The rows: a folder's path, below it what was found, and a cross that takes the row away.
class FolderListArea : public WidgetArea
{
public:
	/// Called with a drag message.
	void SetDrop(maxon::Delegate<maxon::Bool(const cinema::BaseContainer&)>&& drop) { _drop = std::move(drop); }

	/// Whether something that can be dropped is held over the window.
	void SetHeld(maxon::Bool held)
	{
		if (held == _held)
			return;
		_held = held;
		Redraw();
	}

	virtual maxon::Bool SetValue(const maxon::String& text, maxon::Bool several) override { return false; }

	virtual cinema::Bool GetMinSize(cinema::Int32& w, cinema::Int32& h) override
	{
		w = 420;
		h = 3 * GetRowHeight() + 2;
		return true;
	}

	virtual void DrawMsg(cinema::Int32 x1, cinema::Int32 y1, cinema::Int32 x2, cinema::Int32 y2, const cinema::BaseContainer& msg) override
	{
		OffScreenOn();
		const maxon::BaseArray<ImportRow>& rows = ImportList::Get().GetRows();
		UpdateScroll();
		const WidgetRect all = { 0, 0, GetWidth(), GetHeight() };
		DrawBox(all, COLOR_MANAGER_BG_TREEVIEW);
		if (rows.IsEmpty())
			DrawLabel(all, "Drop folders with textures here"_s, COLOR_TEXT_DISABLED, DRAWTEXT_HALIGN_CENTER);
		const WidgetRect view = GetView();
		BeginClip(view);
		for (maxon::Int i = 0; i < rows.GetCount(); ++i)
		{
			const WidgetRect row = GetRow(i);
			if (row.y2 <= view.y1 || row.y1 >= view.y2)
				continue;
			const WidgetRect cross = GetCross(row);
			const cinema::Int32 middle = (row.y1 + row.y2) / 2;
			DrawPath({ row.x1 + MARGIN, row.y1 + PADDING, cross.x1 - MARGIN, middle }, rows[i].folder.GetString());
			DrawLabel({ row.x1 + MARGIN, middle, cross.x1 - MARGIN, row.y2 - PADDING }, rows[i].note, rows[i].sets > 0 ? COLOR_TEXT : COLOR_TEXT_SELECTED);
			DrawSetPen(COLOR_TEXT);
			const cinema::Int32 x = (cross.x1 + cross.x2) / 2;
			DrawLine(x - 4, middle - 4, x + 4, middle + 4, 1.5);
			DrawLine(x - 4, middle + 4, x + 4, middle - 4, 1.5);
			DrawBox({ row.x1, row.y2 - 1, row.x2, row.y2 }, COLOR_BG);
		}
		EndClip();
		if (_scroll.IsNeeded())
			DrawScrollbar(GetBar(), _scroll);
		DrawOutline(all, _held ? COLOR_TEXT_SELECTED : COLOR_EDGEDK);
	}

	virtual cinema::Bool InputEvent(const cinema::BaseContainer& msg) override
	{
		if (msg.GetInt32(cinema::BFM_INPUT_DEVICE) != cinema::BFM_INPUT_MOUSE)
			return false;
		UpdateScroll();
		if (msg.GetInt32(cinema::BFM_INPUT_CHANNEL) == cinema::BFM_INPUT_MOUSEWHEEL)
			return ScrollByWheel(msg, _scroll);
		if (msg.GetInt32(cinema::BFM_INPUT_CHANNEL) != cinema::BFM_INPUT_MOUSELEFT)
			return false;
		cinema::Int32 x = 0;
		cinema::Int32 y = 0;
		GetMouse(msg, x, y);
		if (_scroll.IsNeeded() && GetBar().Contains(x, y))
		{
			PressScrollbar(GetBar(), _scroll, GetView().GetHeight() - GetRowHeight(), x, y);
			return true;
		}
		const maxon::Int row = FindRow(y);
		if (row != NOTOK && GetCross(GetRow(row)).Contains(x, y))
			SendCommand(FormatString("remove @", row));
		return true;
	}

	virtual cinema::Int32 Message(const cinema::BaseContainer& msg, cinema::BaseContainer& result) override
	{
		if (msg.GetId() == cinema::BFM_DRAGRECEIVE && _drop)
			return _drop(msg);
		if (msg.GetId() == cinema::BFM_GETCURSORINFO)
		{
			cinema::Int32 x = msg.GetInt32(cinema::BFM_DRAG_SCREENX);
			cinema::Int32 y = msg.GetInt32(cinema::BFM_DRAG_SCREENY);
			Screen2Local(&x, &y);
			const maxon::Int row = FindRow(y);
			if (row != NOTOK)
			{
				const ImportRow& entry = ImportList::Get().GetRows()[row];
				result.SetId(cinema::BFM_GETCURSORINFO);
				result.SetString(cinema::RESULT_BUBBLEHELP, GetCross(GetRow(row)).Contains(x, y) ? "Takes this folder off the list"_s : maxon::String(entry.folder.GetString()) + "\n"_s + entry.details);
				return true;
			}
		}
		return WidgetArea::Message(msg, result);
	}

	/// The lower edge of the list is shown: where a new row is.
	void ShowLast()
	{
		UpdateScroll();
		_scroll.Show(0, cinema::Int32(ImportList::Get().GetRows().GetCount()) * GetRowHeight());
		Redraw();
	}

private:
	static const cinema::Int32 MARGIN = 8;
	static const cinema::Int32 PADDING = 4;
	static const cinema::Int32 CROSS = 24;		// the width of the cross's place

	cinema::Int32 GetRowHeight() const { return 2 * GetLineHeight() + 2 * PADDING + 4; }
	void UpdateScroll() { _scroll.SetExtent(cinema::Int32(ImportList::Get().GetRows().GetCount()) * GetRowHeight(), GetHeight() - 2); }
	WidgetRect GetView() const { return { 1, 1, GetWidth() - 1 - (_scroll.IsNeeded() ? SCROLLBAR_WIDTH : 0), GetHeight() - 1 }; }
	WidgetRect GetBar() const { return { GetWidth() - 1 - SCROLLBAR_WIDTH, 1, GetWidth() - 1, GetHeight() - 1 }; }

	WidgetRect GetRow(maxon::Int row) const
	{
		const WidgetRect view = GetView();
		const cinema::Int32 top = view.y1 + cinema::Int32(row) * GetRowHeight() - _scroll.GetOffset();
		return { view.x1, top, view.x2, top + GetRowHeight() };
	}

	static WidgetRect GetCross(const WidgetRect& row) { return { row.x2 - CROSS, row.y1, row.x2, row.y2 }; }

	maxon::Int FindRow(cinema::Int32 y) const
	{
		const WidgetRect view = GetView();
		const maxon::Int row = (y - view.y1 + _scroll.GetOffset()) / GetRowHeight();
		return y >= view.y1 && y < view.y2 && row < ImportList::Get().GetRows().GetCount() ? row : maxon::Int(NOTOK);
	}

	// A path too long loses its start: its end says which folder it is.
	void DrawPath(const WidgetRect& rect, const maxon::String& path)
	{
		maxon::String shown = path;
		for (maxon::Int start = 1; start < path.GetLength() && DrawGetTextWidth(shown) > rect.GetWidth(); ++start)
			shown = "..."_s + path.GetPart(start, path.GetLength() - start);
		DrawLabel(rect, shown, COLOR_TEXT_EDIT);
	}

	maxon::Delegate<maxon::Bool(const cinema::BaseContainer&)> _drop;
	ScrollState _scroll;
	maxon::Bool _held = false;
};

// ---- What a drop brings ----------------------------------------------------------------------------------------------

// Every text and file name in @p data and the containers in it. (Where a drag's data is no pointer it is in the message itself.)
static maxon::Result<void> CollectTexts(const cinema::BaseContainer& data, maxon::BaseArray<maxon::String>& texts)
{
	iferr_scope;
	for (cinema::Int32 i = 0; data.GetIndexId(i) != NOTOK; ++i)
	{
		const cinema::GeData* const value = data.GetIndexData(i);
		if (!value)
			continue;
		if (value->GetType() == cinema::DA_STRING)
		{
			SplitDroppedText(value->GetString(), texts) iferr_return;
		}
		else if (value->GetType() == cinema::DA_FILENAME)
		{
			SplitDroppedText(value->GetFilename().GetString(), texts) iferr_return;
		}
		else if (value->GetType() == cinema::DA_CONTAINER && value->GetContainer())
		{
			CollectTexts(*value->GetContainer(), texts) iferr_return;
		}
	}
	return maxon::OK;
}

// The drag types that can bring a folder. (Which one Cinema 4D sends for a folder of the Explorer is not documented; "other file" is likely, since a folder
// is neither a picture nor a scene. How several come is not documented either.)
static maxon::Bool CanBringFolders(cinema::Int32 type)
{
	return type == cinema::DRAGTYPE_FILES || type == cinema::DRAGTYPE_FILENAME_OTHER || type == cinema::DRAGTYPE_FILENAME_IMAGE || type == cinema::DRAGTYPE_FILENAME_SCENE ||
		type == DRAGTYPE_ASSET;
}

// The paths a finished drop brings, each once.
static maxon::Result<void> ReadDrop(const cinema::BaseContainer& msg, cinema::Int32 type, const void* object, maxon::BaseArray<maxon::String>& names)
{
	iferr_scope;
	maxon::BaseArray<maxon::String> texts;
	if (type == DRAGTYPE_ASSET && object)
	{
		for (const maxon::DndAsset& asset : static_cast<const maxon::DragAndDropDataAssetArray*>(object)->GetAssetDescriptions())
		{
			if (asset.second.IsPopulated())
			{
				texts.Append(cinema::MaxonConvert(asset.second).GetString()) iferr_return;
			}
		}
	}
	else
	{
		SplitDroppedText(cinema::GetDnDFilename(msg, type, object, false, true, true).GetString(), texts) iferr_return;
	}
	CollectTexts(msg, texts) iferr_return;
	for (const maxon::String& text : texts)
	{
		maxon::Bool known = false;
		for (const maxon::String& name : names)
			known = known || name == text;
		if (!known)
		{
			names.Append(text) iferr_return;
		}
	}
	return maxon::OK;
}

// Every entry of a drag message with its number and type, for g_cyclesRenderLogDrops.
static maxon::String DescribeContainer(const cinema::BaseContainer& data)
{
	maxon::String text;
	for (cinema::Int32 i = 0; data.GetIndexId(i) != NOTOK; ++i)
	{
		const cinema::GeData* const value = data.GetIndexData(i);
		if (!value)
			continue;
		const cinema::Int32 type = value->GetType();
		maxon::String shown = "?"_s;
		if (type == cinema::DA_LONG)
			shown = maxon::String::IntToString(value->GetInt32());
		else if (type == cinema::DA_STRING)
			shown = "\""_s + maxon::String(value->GetString()) + "\""_s;
		else if (type == cinema::DA_FILENAME)
			shown = "file \""_s + maxon::String(value->GetFilename().GetString()) + "\""_s;
		else if (type == cinema::DA_CONTAINER && value->GetContainer())
			shown = "["_s + DescribeContainer(*value->GetContainer()) + "]"_s;
		text += (i > 0 ? ", "_s : maxon::String()) + FormatString("@: @ (type @)", data.GetIndexId(i), shown, type);
	}
	return text;
}

// ---- The window ------------------------------------------------------------------------------------------------------

class ImportDialog : public cinema::GeDialog
{
public:
	virtual cinema::Bool CreateLayout() override;
	virtual cinema::Bool InitValues() override;
	virtual cinema::Bool Command(cinema::Int32 id, const cinema::BaseContainer& msg) override;
	virtual cinema::Int32 Message(const cinema::BaseContainer& msg, cinema::BaseContainer& result) override;
	virtual void Timer(const cinema::BaseContainer& msg) override;

	/// Shows the list and the options as they are.
	void Update();

private:
	void AddFolder();
	void StoreOptions();
	void Create();
	void Say(const maxon::String& text);
	maxon::Bool ReceiveDrop(const cinema::BaseContainer& msg);

	FolderListArea _list;
	maxon::String _dropped;							///< the last drop's paths, and when it was dealt with: the window and the list may both be told of one
	maxon::Float64 _droppedAt = 0.0;
};

cinema::Bool ImportDialog::CreateLayout()
{
	SetTitle("Cycles Render - Import Texture Folders"_s);
	_list.SetDrop([this](const cinema::BaseContainer& msg) { return ReceiveDrop(msg); });
	GroupBegin(0, cinema::BFH_SCALEFIT | cinema::BFV_SCALEFIT, 1, 0, maxon::String(), 0);
	GroupBorderSpace(8, 8, 8, 8);
	GroupSpace(4, 8);
	cinema::C4DGadget* const list = AddUserArea(ID_AREA_LIST, cinema::BFH_SCALEFIT | cinema::BFV_SCALEFIT, 0, 0);
	if (list)
		AttachUserArea(_list, list);

	GroupBegin(0, cinema::BFH_LEFT, 2, 1, maxon::String(), 0);
	AddButton(ID_BUTTON_ADD, cinema::BFH_LEFT, 0, 0, "Add Folder..."_s);
	AddButton(ID_BUTTON_CLEAR, cinema::BFH_LEFT, 0, 0, "Clear List"_s);
	GroupEnd();

	GroupBegin(0, cinema::BFH_SCALEFIT, 2, 0, maxon::String(), 0);
	GroupSpace(8, 4);
	AddStaticText(0, cinema::BFH_LEFT, 0, 0, "Height Maps"_s, 0);
	AddComboBox(ID_COMBO_HEIGHT, cinema::BFH_SCALEFIT, 200, 0);
	AddChild(ID_COMBO_HEIGHT, cinema::Int32(HEIGHTUSE::BOTH), "Displacement and Bump"_s);
	AddChild(ID_COMBO_HEIGHT, cinema::Int32(HEIGHTUSE::DISPLACEMENT), "Displacement Only"_s);
	AddChild(ID_COMBO_HEIGHT, cinema::Int32(HEIGHTUSE::BUMP), "Bump Only"_s);
	AddChild(ID_COMBO_HEIGHT, cinema::Int32(HEIGHTUSE::UNWIRED), "Not Wired"_s);
	AddStaticText(0, cinema::BFH_LEFT, 0, 0, "Ambient Occlusion"_s, 0);
	AddCheckbox(ID_CHECK_OCCLUSION, cinema::BFH_LEFT, 0, 0, "Multiply into Base Color"_s);
	AddStaticText(0, cinema::BFH_LEFT, 0, 0, "Normal Maps without a Mark"_s, 0);
	AddComboBox(ID_COMBO_NORMAL, cinema::BFH_SCALEFIT, 200, 0);
	AddChild(ID_COMBO_NORMAL, 0, "OpenGL"_s);
	AddChild(ID_COMBO_NORMAL, 1, "DirectX"_s);
	AddStaticText(0, cinema::BFH_LEFT, 0, 0, "Preferred Size"_s, 0);
	AddComboBox(ID_COMBO_SIZE, cinema::BFH_SCALEFIT, 200, 0);
	AddChild(ID_COMBO_SIZE, 0, "Largest"_s);
	for (const SizeEntry& entry : SIZE_ENTRIES)
		AddChild(ID_COMBO_SIZE, entry.size, maxon::String(entry.name));
	GroupEnd();

	GroupBegin(0, cinema::BFH_SCALEFIT, 2, 1, maxon::String(), 0);
	AddStaticText(ID_TEXT_STATUS, cinema::BFH_SCALEFIT, 0, 0, maxon::String(), 0);
	AddButton(ID_BUTTON_CREATE, cinema::BFH_RIGHT, 0, 0, "Create Materials"_s);
	GroupEnd();
	GroupEnd();
	return true;
}

cinema::Bool ImportDialog::InitValues()
{
	Update();
	SetTimer(TIMER_MILLISECONDS);
	return true;
}

void ImportDialog::Update()
{
	const ImportOptions options = GetImportOptions();
	SetInt32(ID_COMBO_HEIGHT, cinema::Int32(options.materials.height));
	SetBool(ID_CHECK_OCCLUSION, options.materials.multiplyOcclusion);
	SetInt32(ID_COMBO_NORMAL, options.sets.directX ? 1 : 0);
	SetInt32(ID_COMBO_SIZE, options.sets.size);
	Enable(ID_BUTTON_CLEAR, ImportList::Get().GetRows().IsPopulated());
	Enable(ID_BUTTON_CREATE, ImportList::Get().CountSets() > 0);
	_list.Redraw();
}

void ImportDialog::Say(const maxon::String& text)
{
	SetString(ID_TEXT_STATUS, text);
}

void ImportDialog::StoreOptions()
{
	ImportOptions options;
	cinema::Int32 height = 0;
	cinema::Int32 normal = 0;
	cinema::Bool multiply = true;
	GetInt32(ID_COMBO_HEIGHT, height);
	GetBool(ID_CHECK_OCCLUSION, multiply);
	GetInt32(ID_COMBO_NORMAL, normal);
	GetInt32(ID_COMBO_SIZE, options.sets.size);
	options.materials.height = HEIGHTUSE(height);
	options.materials.multiplyOcclusion = multiply;
	options.sets.directX = normal == 1;
	SetImportOptions(options);
}

void ImportDialog::AddFolder()
{
	// It opens at the last folder used.
	cinema::Filename folder;
	const maxon::BaseArray<ImportRow>& rows = ImportList::Get().GetRows();
	if (rows.IsPopulated())
		folder = rows[rows.GetCount() - 1].folder;
	if (!folder.FileSelect(cinema::FILESELECTTYPE::ANYTHING, cinema::FILESELECT::DIRECTORY, "A folder with textures, or a folder of such folders"_s))
		return;
	maxon::String problem;
	ImportList::Get().Add(folder, problem);
	Say(problem);
	_list.ShowLast();
	Update();
}

void ImportDialog::Create()
{
	Say("Making the materials..."_s);
	Say(ImportList::Get().Create().status);
	Update();
}

cinema::Bool ImportDialog::Command(cinema::Int32 id, const cinema::BaseContainer& msg)
{
	switch (id)
	{
		case ID_AREA_LIST:
		{
			// (The list's only command.)
			const maxon::String command = msg.GetString(cinema::BFM_ACTION_VALUE);
			if (command.StartsWith("remove "_s))
			{
				iferr (const maxon::Int row = command.GetPart(7, command.GetLength() - 7).ToInt())
					return true;
				ImportList::Get().Remove(row);
				Say(maxon::String());
				Update();
			}
			break;
		}
		case ID_BUTTON_ADD: AddFolder(); break;
		case ID_BUTTON_CLEAR:
			ImportList::Get().Clear();
			Say(maxon::String());
			Update();
			break;
		case ID_COMBO_NORMAL:
		case ID_COMBO_SIZE:
			// (What is found hangs on these two.)
			StoreOptions();
			ImportList::Get().Refresh();
			Update();
			break;
		case ID_COMBO_HEIGHT:
		case ID_CHECK_OCCLUSION: StoreOptions(); break;
		case ID_BUTTON_CREATE: Create(); break;
		default: break;
	}
	return true;
}

void ImportDialog::Timer(const cinema::BaseContainer& msg)
{
	if (ImportList::Get().FollowWords())
		Update();
}

cinema::Int32 ImportDialog::Message(const cinema::BaseContainer& msg, cinema::BaseContainer& result)
{
	if (msg.GetId() == cinema::BFM_DRAGRECEIVE && ReceiveDrop(msg))
		return true;
	return cinema::GeDialog::Message(msg, result);
}

maxon::Bool ImportDialog::ReceiveDrop(const cinema::BaseContainer& msg)
{
	if (msg.GetInt32(cinema::BFM_DRAG_LOST) || msg.GetInt32(cinema::BFM_DRAG_ESC))
	{
		_list.SetHeld(false);
		return false;
	}
	cinema::Int32 type = 0;
	void* object = nullptr;
	if (!GetDragObject(msg, &type, &object))
		type = msg.GetInt32(cinema::BFM_DRAG_TYPE_NEW);
	const maxon::Bool finished = msg.GetInt32(cinema::BFM_DRAG_FINISHED) != 0;
	const maxon::Bool wanted = CanBringFolders(type);
	_list.SetHeld(wanted && !finished);
	if (!finished)
		return wanted && SetDragDestination(cinema::MOUSE_INSERTCOPY);

	maxon::BaseArray<maxon::String> names;
	if (wanted)
	{
		iferr (ReadDrop(msg, type, object, names))
			ApplicationOutput("Cycles Render: what was dropped could not be read: @", err);
	}
	maxon::String all;
	for (const maxon::String& name : names)
		all += (all.IsPopulated() ? " | "_s : maxon::String()) + name;
	if (g_cyclesRenderLogDrops)
		ApplicationOutput("Cycles Render: a drop on the import window: type @, @ data, message [@], read as: @", type, object ? "with"_s : "without"_s, DescribeContainer(msg), all.IsPopulated() ? all : "nothing"_s);
	if (!wanted)
		return false;
	if (all == _dropped && cinema::GeGetMilliSeconds() - _droppedAt < 500.0)
		return true;
	_dropped = all;
	finally
	{
		// (Counted from the end: a large folder takes its time to look through, and the second notice waits meanwhile.)
		_droppedAt = cinema::GeGetMilliSeconds();
	};
	if (names.IsEmpty())
	{
		// (Said without the setting too: a drop that does nothing is worth a line.)
		ApplicationOutput("Cycles Render: a drop on the import window (drag type @) named no folder.", type);
		Say("No folder came with that drop: use Add Folder."_s);
		return true;
	}
	Say(ImportList::Get().AddDropped(names));
	_list.ShowLast();
	Update();
	return true;
}

// ---- The command -----------------------------------------------------------------------------------------------------

static ImportDialog* g_importDialog = nullptr;

static ImportDialog* GetImportDialog()
{
	if (!g_importDialog)
	{
		iferr (g_importDialog = NewObj(ImportDialog))
			g_importDialog = nullptr;
	}
	return g_importDialog;
}

maxon::Bool OpenImportDialog()
{
	ImportDialog* const dialog = GetImportDialog();
	return dialog && dialog->Open(cinema::DLG_TYPE::ASYNC, ID_IMPORT_TEXTURE_FOLDERS, -1, -1, 560, 420);
}

void CloseImportDialog()
{
	if (g_importDialog)
		g_importDialog->Close();
}

void FreeImportDialog()
{
	DeleteObj(g_importDialog);
	ImportList::Get().Free();
}

void UpdateImportDialog()
{
	if (g_importDialog && g_importDialog->IsOpen())
		g_importDialog->Update();
}

maxon::Bool SendDropToImportDialog(cinema::Int32 type, const maxon::String& path)
{
	if (!g_importDialog || !g_importDialog->IsOpen())
		return false;
	cinema::BaseContainer msg(cinema::BFM_DRAGRECEIVE);
	msg.SetInt32(cinema::BFM_DRAG_FINISHED, 1);
	msg.SetInt32(cinema::BFM_DRAG_TYPE_NEW, type);
	msg.SetString(cinema::BFM_DRAG_DATA_NEW, path);
	cinema::BaseContainer result;
	return g_importDialog->Message(msg, result) != 0;
}

class ImportCommand : public cinema::CommandData
{
public:
	virtual cinema::Bool Execute(cinema::BaseDocument* doc, cinema::GeDialog* parentManager) override
	{
		return OpenImportDialog();
	}

	virtual cinema::Bool RestoreLayout(void* secret) override
	{
		ImportDialog* const dialog = GetImportDialog();
		return dialog && dialog->RestoreLayout(ID_IMPORT_TEXTURE_FOLDERS, 0, secret);
	}
};

cinema::Bool RegisterImportCommand()
{
	// The plugin's icon without colour, as on the other commands that make materials.
	cinema::BaseBitmap* icon = cinema::BaseBitmap::Alloc();
	if (icon && icon->Init(cinema::GeGetPluginResourcePath() + cinema::Filename("icons"_s) + cinema::Filename("cyclesrender_grey.png"_s)) != cinema::IMAGERESULT::OK)
		cinema::BaseBitmap::Free(icon);
	const cinema::Bool registered = cinema::RegisterCommandPlugin(ID_IMPORT_TEXTURE_FOLDERS, cinema::GeLoadString(IDS_IMPORT_TEXTURE_FOLDERS_NAME), PLUGINFLAG_HIDEPLUGINMENU, icon,
		"Make materials of Cycles nodes from folders of texture pictures"_s, NewObjClear(ImportCommand));
	cinema::BaseBitmap::Free(icon);
	return registered;
}

} // namespace cyclesrender