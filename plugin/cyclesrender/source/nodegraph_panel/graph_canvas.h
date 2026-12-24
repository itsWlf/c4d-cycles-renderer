// SPDX-License-Identifier: Apache-2.0
// The canvas of the node graph panel: one user area that draws a graph (graph_model.h) and turns the mouse into edits of
// it. Four files: the graph, the view, the selection and the hit test in graph_canvas.cpp, what the mouse does with a button down in
// graph_gestures.cpp, menus, keys, typed values and the commands on the selection in graph_commands.cpp, the drawing in
// graph_paint.cpp. Which wires a gesture changes is worked out in graph_plan.h.
//
// The rule every gesture follows: while the button is down only what is drawn changes; the graph is edited once, when it
// is released, as one undo step. Escape ends a drag without an edit. The one exception is a value: it is stored at every step of its
// drag, so that the live render follows, still as one undo step.

#ifndef CYCLESRENDER_GRAPH_CANVAS_H__
#define CYCLESRENDER_GRAPH_CANVAS_H__

#include "c4d.h"

#include "../gui/widget_area.h"
#include "graph_layout.h"
#include "graph_model.h"
#include "graph_plan.h"
#include "option_list.h"
#include "text_cache.h"
#include "typing_field.h"

namespace cyclesrender
{

/// The limits of the zoom.
static const maxon::Float ZOOM_MINIMUM = 0.15;
static const maxon::Float ZOOM_MAXIMUM = 2.5;

/// How the drawing is done, for measuring what each part costs (panel_measurement.h). As it stands: the panel's way.
struct PaintOptions
{
	maxon::Bool texts = true;					///< false: no text at all
	maxon::Bool nativeTexts = false;	///< Cinema 4D's own font, whatever the zoom, instead of the pictures
	maxon::Bool wires = true;
	maxon::Bool straightWires = false;	///< wires of straight pieces instead of a Bezier curve
	maxon::Bool cull = true;					///< leave out what lies outside the window
	maxon::Bool detail = true;				///< draw less of a node where it is small
};

/// What a picture took and held.
struct PaintStatistics
{
	maxon::Float64 milliseconds = 0.0;	///< the time in DrawMsg()
	maxon::Int nodes = 0;								///< nodes drawn
	maxon::Int wires = 0;								///< wires drawn
	maxon::Int texts = 0;								///< pictures of texts made for it: those not in the cache yet
	maxon::Int pictures = 0;						///< how many were drawn since the area was made
};

/// A mouse button pressed on the canvas.
struct CanvasPress
{
	cinema::Int32 channel = cinema::BFM_INPUT_MOUSELEFT;
	cinema::Int32 x = 0;
	cinema::Int32 y = 0;
	cinema::Int32 qualifier = 0;
	maxon::Bool twice = false;	///< the second press of a double click
};

/// The outline of a folder around @p middle, 14 by 10 pixels, in the pen's colour: the toolbar's button "Folder" and the button above a
/// folder that opens it.
void DrawFolderIcon(cinema::GeUserArea& area, const maxon::Vector2d& middle);

//----------------------------------------------------------------------------------------
/// The canvas.
//----------------------------------------------------------------------------------------
class GraphCanvas : public WidgetArea
{
	MAXON_DISALLOW_COPY_AND_ASSIGN(GraphCanvas);

public:
	GraphCanvas() { }
	virtual ~GraphCanvas();

	/// Shows another graph and takes it over; nullptr: none, with @p message in the middle. The view is framed when the size is known.
	void SetSource(GraphSource* source, const maxon::String& message);

	const GraphSource* GetSource() const { return _source; }

	/// Reads the graph again when it has changed; keeps the selection and the folded sections.
	void Refresh(maxon::Bool always);

	/// The small picture beside the graph's name, copied; nullptr for none.
	void SetPreview(const cinema::BaseBitmap* picture);

	/// Shows all nodes, or the selected ones when there are several, at most at 100 %.
	void Frame();
	void SetMinimap(maxon::Bool shown);
	maxon::Bool HasMinimap() const { return _minimap; }
	/// Opens the menu of nodes that can be added, and adds the chosen one in the middle of the view.
	void OpenAddMenu();
	/// Adds the kind of node @p id (AddableNode::id) in the middle of the view.
	void AddInMiddle(const maxon::String& id);

	// The commands on the selection, as the window's menu and the context menu have them. One that cannot be done says why in the
	// status bar.
	void DeleteSelected();
	void DuplicateSelected();
	/// Puts the selected nodes into a new folder.
	void FolderSelected();
	void DissolveSelected();
	void EnterSelected();
	void LeaveFolder();
	/// Goes out of all but the outermost @p depth of the open folders.
	void GoToFolder(maxon::Int depth);
	/// Inside a folder: makes an input or output of the folder for each of @p rows, in their order, and wires it. One that cannot is
	/// named in the console.
	void ExposeRows(const maxon::BaseArray<RowRef>& rows);
	/// Wires the selected values with each other.
	void ConnectSelected();
	void ResizeSelected(NODESIZE size);
	/// Shows the first selected node alone, or all again when it is.
	void SoloSelected();
	/// Moves the other ends of the selected values' wires one row up (-1) or down (1).
	void StepWires(maxon::Int direction);
	/// Makes nodes for what was dropped at a pixel.
	void DropThings(const cinema::AtomArray& things, cinema::Int32 x, cinema::Int32 y);
	void DropFiles(const maxon::BaseArray<maxon::Url>& files, cinema::Int32 x, cinema::Int32 y);
	/// Shows where a picture that is dragged over the pixel would go; without @p dragged nothing any more.
	void ShowDrop(maxon::Bool dragged, cinema::Int32 x = 0, cinema::Int32 y = 0);

	/// Puts the unit point (@p x, @p y) into the middle of the window.
	void SetView(maxon::Float zoom, maxon::Float x, maxon::Float y);
	maxon::Float GetZoom() const { return _zoom; }
	const PanelGraph& GetGraph() const { return _graph; }
	/// The rectangle all nodes lie in.
	UnitRect GetExtent() const;

	/// For measurements and tests: how to draw, what the last picture took, and a drag made of @p steps instead of the
	/// mouse's (without a step: a click). Goes the way of a real press from the hit test on.
	void SetPaintOptions(const PaintOptions& options) { _options = options; }
	const PaintStatistics& GetStatistics() const { return _statistics; }
	void Play(const CanvasPress& press, const maxon::BaseArray<DragStep>& steps, maxon::Bool escape);
	/// What the next menus and typed fields that Play() opens are answered with: the name of a menu's entry, or the text typed. Empty: nothing
	/// is chosen.
	void SetAnswer(const maxon::String& answer) { _answer = answer; }
	/// Whether the field for typing a value is open and has the focus.
	maxon::Bool IsFieldReady() const { return _field.IsReady(); }
	/// Run once at the end of the next drag Play() makes, before the button is let go: for a picture of it.
	void SetPause(maxon::Delegate<void()>&& pause) { _pause = std::move(pause); }
	/// Opens the field over a value as a double click does; for a vector over its component @p component.
	void OpenField(const RowRef& row, maxon::Int component);
	void ChooseColor(const RowRef& row);
	/// Opens the list of a drop-down under it, as a click does.
	void OpenOptions(const RowRef& row);
	void PressButton(const RowRef& row);
	maxon::Bool HasOptionsOpen() const { return _list.IsShown(); }
	/// What the slider drags since the last call took, for measurements.
	struct SliderTimes
	{
		maxon::Int steps = 0;					///< of the mouse that changed the number
		maxon::Int stored = 0;				///< times it was stored in the material
		maxon::Float64 step = 0.0;		///< milliseconds in all: from the mouse to the picture's being asked for, and with a storing in between that too
		maxon::Float64 worst = 0.0;		///< of one step
		maxon::Float64 store = 0.0;		///< of the storing alone, in all
	};
	SliderTimes TakeSliderTimes() { const SliderTimes times = _sliderTimes; _sliderTimes = SliderTimes(); return times; }
	/// For measurements: each step of a slider drag is stored, as it was until the third build.
	void SetStoreEachStep(maxon::Bool each) { _storeEach = each; }
	/// For measurements: a pause after each of Play()'s steps, in milliseconds.
	void SetPace(cinema::Int32 milliseconds) { _pace = milliseconds; }
	/// The part of the bar at the top that stands for the material (0) or an open folder (1, ...), in pixels.
	WidgetRect GetCrumb(maxon::Int index) const;
	/// Where a part is drawn, in the area's pixels: the middle of a node's title, a row, a row's tab, a row's control, the buttons above a node.
	enum class PLACE { TITLE, ROW, TAB, CONTROL, SOLO, SIZE, ENTER } MAXON_ENUM_LIST_CLASS(PLACE);
	void GetPlace(PLACE place, const RowRef& row, cinema::Int32& x, cinema::Int32& y) const;
	/// The middle of one of a row's several numbers.
	void GetComponentPlace(const RowRef& row, maxon::Int component, cinema::Int32& x, cinema::Int32& y) const;
	/// The title of a section, in pixels.
	UnitRect GetSection(maxon::Int node, maxon::Int section) const
	{
		const WidgetRect rect = ToPixels(GetSectionRect(_graph.nodes[node], _layouts[node], section));
		return { maxon::Float(rect.x1), maxon::Float(rect.y1), maxon::Float(rect.x2), maxon::Float(rect.y2) };
	}
	/// The mouse is over the pixel (@p x, @p y), without a button.
	void Hover(cinema::Int32 x, cinema::Int32 y);
	/// Whether the two buttons show above the node: the one under the mouse, the selected ones, the soloed one.
	maxon::Bool HasButtons(maxon::Int node) const;
	const maxon::BaseArray<maxon::Int>& GetSelectedNodes() const { return _selected; }
	const maxon::BaseArray<RowRef>& GetSelectedRows() const { return _selectedRows; }

	virtual maxon::Bool SetValue(const maxon::String& text, maxon::Bool several) override { return false; }
	virtual cinema::Bool GetMinSize(cinema::Int32& w, cinema::Int32& h) override;
	virtual void Sized(cinema::Int32 w, cinema::Int32 h) override;
	virtual void DrawMsg(cinema::Int32 x1, cinema::Int32 y1, cinema::Int32 x2, cinema::Int32 y2, const cinema::BaseContainer& msg) override;
	virtual cinema::Bool InputEvent(const cinema::BaseContainer& msg) override;
	virtual cinema::Int32 Message(const cinema::BaseContainer& msg, cinema::BaseContainer& result) override;

private:
	/// The parts of the canvas, in the order they are asked for.
	enum class PART
	{
		BOARD = 0,
		MINIMAP,
		HEADER,					///< inside a folder a part of the bar with the names of the material and the folders; Hit::section says which
		SOLO,						///< the first button above a node
		SIZE,						///< the second one
		ENTER,					///< the third one, of a folder
		TAB,						///< a socket's tab
		CONTROL,				///< a row's checkbox, swatch or drop-down
		ROW,
		SECTION,				///< a section's title
		EDGE,						///< the left or the right edge where no tab is, to change the width; Hit::edge says which
		NODE,						///< the title strip, the bar, the space between the rows
		WIRE
	} MAXON_ENUM_LIST_CLASS(PART);

	struct Hit
	{
		PART part = PART::BOARD;
		RowRef at;									///< the node, and the row where there is one
		maxon::Int section = NOTOK;
		maxon::Int wire = NOTOK;
		maxon::Int component = NOTOK;	///< of a row with several numbers, the one it is on
		maxon::Int edge = 0;					///< -1 the left edge, 1 the right one

		maxon::Bool operator ==(const Hit& other) const { return part == other.part && at == other.at && section == other.section && component == other.component && edge == other.edge; }
	};

	/// What became of a press that may start a drag.
	enum class OUTCOME
	{
		CLICK = 0,			///< released where it was pressed
		DRAGGED,				///< the drag did its work, or was cancelled
		GONE						///< the area is gone: touch no member
	} MAXON_ENUM_LIST_CLASS(OUTCOME);

	/// A node a pulled wire runs through (Shift).
	struct Link
	{
		RowRef in;											///< the row the wire comes in by, seen from where it was pulled
		RowRef out;											///< the row it goes on from; invalid: the first that fits
	};

	/// A wire being pulled.
	struct Pull
	{
		maxon::BaseArray<RowRef> from;	///< the rows it starts at, in the order they were selected
		maxon::Int taken = NOTOK;				///< the wire whose end was taken off an input
		maxon::BaseArray<Link> links;		///< the nodes it runs through already
		maxon::Bool away = false;				///< the mouse has left the last of them
		RowRef target;									///< the row it would go into now
		maxon::Vector2d end;						///< its loose end, in units
		maxon::Bool active = false;
	};

	/// Nodes being dragged.
	struct Move
	{
		maxon::BaseArray<maxon::Int> nodes;
		maxon::Bool active = false;
		maxon::Float x = 0.0;						///< how far, in units
		maxon::Float y = 0.0;
		maxon::Bool copying = false;		///< Ctrl: copies follow the mouse, the nodes stay
		maxon::Bool pulling = false;		///< Alt: out of the line they are in, and into the one under them
		WirePlan out;										///< PlanTakeOut() of the nodes
		maxon::BaseArray<PanelWire> wires;	///< the wires after it
		maxon::Int target = NOTOK;			///< the one of them the node would go into
	};

	/// A value typed into a field, by what outlives a new load of the graph.
	struct Typing
	{
		maxon::String node;
		maxon::String row;
		maxon::Int component = NOTOK;
	};

	// The view.
	maxon::Float ToX(maxon::Float x) const { return x * _zoom + _panX; }
	maxon::Float ToY(maxon::Float y) const { return y * _zoom + _panY; }
	maxon::Float FromX(maxon::Float x) const { return (x - _panX) / _zoom; }
	maxon::Float FromY(maxon::Float y) const { return (y - _panY) / _zoom; }
	WidgetRect ToPixels(const UnitRect& rect) const;
	void ZoomAbout(maxon::Float factor, maxon::Float x, maxon::Float y);

	// The graph (graph_canvas.cpp).
	maxon::Result<void> LoadGraph();
	maxon::Result<void> LayoutAll();
	/// After an edit: reads the graph again, and selects the nodes it @p made.
	void Edited(const maxon::Result<void>& result, const maxon::Char* what, const NodeKeys* made = nullptr);
	maxon::Bool IsSelected(maxon::Int node) const;
	/// Whether the node is drawn beside its place: it is being moved, not copied.
	maxon::Bool IsDragged(maxon::Int node) const;
	maxon::Bool IsRowSelected(const RowRef& row) const;
	void ClearSelection();
	void SelectNode(maxon::Int node, cinema::Int32 qualifier);
	void SelectRow(const RowRef& row, cinema::Int32 qualifier);
	void SelectBand(const UnitRect& band, cinema::Int32 qualifier);
	RowRef FindRow(const maxon::String& node, const maxon::String& row) const;

	Hit FindHit(maxon::Float x, maxon::Float y) const;
	Hit FindNodeHit(maxon::Int node, maxon::Float x, maxon::Float y) const;
	maxon::Int FindWire(maxon::Float x, maxon::Float y) const;
	/// The row all wires of a node's side start at when it shows none: the first wired one, else the first.
	RowRef FindHiddenRow(maxon::Int node, ROWSIDE side) const;
	WireCurve GetCurve(const PanelWire& wire) const;
	static maxon::Bool IsButton(PART part) { return part == PART::SOLO || part == PART::SIZE || part == PART::ENTER; }
	maxon::Int GetButtonCount(maxon::Int node) const { return _graph.nodes[node].folder ? 3 : 2; }
	WidgetRect GetButtonRect(maxon::Int node, maxon::Int button) const;
	/// Where the mouse may be for a node under it to go on counting as such: its title and its buttons, with what lies between and a margin.
	WidgetRect GetHoverRect(maxon::Int node) const;
	void SetHover(const Hit& hit);

	// The mouse (graph_gestures.cpp).
	void HandlePress(const CanvasPress& press);
	void HandleLeft(const CanvasPress& press, const Hit& hit);
	void HandleRight(const CanvasPress& press, const Hit& hit);
	void HandleRow(const CanvasPress& press, const Hit& hit);
	/// Runs a drag, by the mouse or by Play()'s steps.
	template <typename STEP> DRAGEND Follow(const CanvasPress& press, STEP&& step);
	OUTCOME PanView(const CanvasPress& press);
	void ZoomView(const CanvasPress& press);
	void DragMinimap(const CanvasPress& press);
	OUTCOME DragNodes(const CanvasPress& press, maxon::Int node);
	/// Drags the left (@p edge -1) or the right edge (1) of @p node; with several selected and it one of them, of each by as much.
	OUTCOME DragWidth(const CanvasPress& press, maxon::Int node, maxon::Int edge);
	/// Gives the nodes DragWidth() would drag the width of a new node again, the other edge where it is.
	void ResetWidth(maxon::Int node, maxon::Int edge);
	maxon::Result<void> GetResized(maxon::Int node, maxon::BaseArray<maxon::Int>& nodes) const;
	void StartMove(maxon::Int node, cinema::Int32 qualifier);
	maxon::Result<void> FindLine(maxon::Int node);
	void DropNodes();
	void ToggleSection(maxon::Int node, maxon::Int section);
	void DragBand(const CanvasPress& press);
	virtual void DragRests() override;
	/// @p component: of a row with several numbers the one that is dragged, else NOTOK.
	OUTCOME DragSlider(const CanvasPress& press, const RowRef& row, maxon::Int component);
	OUTCOME DragWire(const CanvasPress& press, const RowRef& row, maxon::Bool takeOff);
	void StartPull(const RowRef& row, maxon::Bool takeOff);
	void UpdatePull(const DragStep& at);
	/// The end the pulled wire has now, where it fits @p row; invalid when it does not go there.
	RowRef FindPullEnd(const RowRef& row) const;
	/// The row of @p node the pulled wire goes into when it is dropped beside the node's rows.
	RowRef FindPullRow(maxon::Int node) const;
	RowRef FindTarget(maxon::Float x, maxon::Float y) const;
	/// The row @p link goes on from to @p next, or when that is invalid the first it could go on from.
	RowRef FindLinkOut(const Link& link, const RowRef& next) const;
	maxon::Bool IsPullTarget(const RowRef& row) const;
	maxon::Result<void> PlanPull(WirePlan& plan) const;
	void DropWire();
	void StoreValue(const RowRef& row, const PanelRow& before);
	void RemoveWire(maxon::Int wire);

	// Menus, keys, values (graph_commands.cpp).
	void ChooseOption(const RowRef& row, maxon::Int chosen);
	void ShowContextMenu(const Hit& hit, cinema::Int32 x, cinema::Int32 y);
	void AddFromMenu(maxon::Float x, maxon::Float y, const RowRef& wireFrom, const maxon::BaseArray<PanelWire>& remove);
	/// ShowMenu(), or SetAnswer()'s entry while a script plays.
	cinema::Int32 AskMenu(const cinema::BaseContainer& menu, maxon::Bool filter);
	/// The selected nodes but for those that are no nodes of their own.
	maxon::Result<void> GetMovable(maxon::BaseArray<maxon::Int>& nodes) const;
	/// The selected values when @p row is one of several, else it alone.
	maxon::Result<void> GetRows(const RowRef& row, maxon::BaseArray<RowRef>& rows) const;
	void ToggleSolo(maxon::Int node);
	void Resize(maxon::Int node, NODESIZE size);
	void EnterFolder(maxon::Int node);
	/// The component of the vector @p row under pixel @p x, 0 for another value.
	maxon::Int FindComponent(const RowRef& row, maxon::Float x) const;
	/// Whether the row shows a value: a setting, or an input nothing is wired into.
	static maxon::Bool ShowsValue(const PanelRow& row) { return row.side != ROWSIDE::OUTPUT && !(row.side == ROWSIDE::INPUT && row.wired); }
	static maxon::Bool CanType(const PanelRow& row);
	void CloseField(const maxon::String& text);
	void OpenNextField(maxon::Int direction);
	maxon::Bool HandleKey(const cinema::BaseContainer& msg);
	maxon::Bool HandleDrop(const cinema::BaseContainer& msg);
	/// Where pictures dropped on the pixel go.
	PictureTarget FindPictureTarget(cinema::Int32 x, cinema::Int32 y) const;
	/// A place at (@p x, @p y) or below it for a new node (and with @p columns 2 one right of it) that touches no node and none of @p taken.
	maxon::Vector2d FindRoom(maxon::Float x, maxon::Float y, maxon::Int columns, const maxon::BaseArray<maxon::Vector2d>& taken) const;

	// The drawing (graph_paint.cpp).
	void PaintGrid();
	void PaintWires(const UnitRect& view);
	void PaintLine();
	void PaintGhosts();
	void PaintWire(const WireCurve& curve, const maxon::Vector& color, maxon::Float width);
	void PaintNode(maxon::Int node);
	void PaintRow(maxon::Int node, maxon::Int row, maxon::Bool texts);
	/// @p body: the colour of the node's body, on which the control lies.
	void PaintControl(const PanelNode& node, const NodeLayout& layout, maxon::Int row, const maxon::Vector& body, maxon::Bool texts);
	void PaintTabs(maxon::Int node);
	void PaintSection(maxon::Int node, maxon::Int section, maxon::Bool texts);
	void PaintButtons(maxon::Int node);
	void PaintPull();
	/// Where a dragged picture would go.
	void PaintDrop();
	/// The name of the row a wire would go to, beside its socket.
	void PaintTargetName(const RowRef& row);
	void PaintMinimap();
	void PaintHeader();
	void Fill(const UnitRect& rect, const maxon::Vector& color);
	void FillPixels(const WidgetRect& rect, const maxon::Vector& color);
	void FillRounded(const WidgetRect& rect, const maxon::Vector& color, maxon::Float radius);
	void PaintCheckbox(const WidgetRect& box, maxon::Bool checked, maxon::Bool under);
	/// A number in a field of its own, with as many digits as fit into it.
	void PaintNumber(const WidgetRect& box, maxon::Float number, maxon::Bool whole, maxon::Int digits, maxon::Bool under, maxon::Bool text);
	void Outline(const WidgetRect& rect, const maxon::Vector& color, cinema::Int32 width);
	/// Writes @p text into @p rect, in the middle of its height, at @p size units; a text too long is cut off with "...".
	void Write(const WidgetRect& rect, const maxon::String& text, maxon::Float pixels, TEXTCOLOR color, cinema::Int32 align);
	WidgetRect GetMinimapRect() const;
	UnitRect GetMinimapUnits() const;

	GraphSource* _source = nullptr;						///< owned
	maxon::String _message;										///< shown while there is no graph
	PanelGraph _graph;
	maxon::BaseArray<NodeLayout> _layouts;		///< one per node
	maxon::BaseArray<maxon::Int> _selected;		///< nodes, in the order they were selected
	maxon::BaseArray<RowRef> _selectedRows;		///< rows, in the order they were selected

	maxon::Float _zoom = 1.0;
	maxon::Float _panX = 0.0;
	maxon::Float _panY = 0.0;
	maxon::Bool _frameNext = true;						///< frame the graph as soon as the area has a size
	maxon::Bool _minimap = true;

	Hit _hover;
	maxon::Bool _dragging = false;						///< a gesture goes on: the graph is not read again
	Move _move;
	maxon::Bool _banding = false;
	UnitRect _band;
	Pull _pull;
	PictureTarget _drop;											///< of the picture that is dragged over the canvas
	Typing _typing;														///< the value whose field is open
	TypingField _field;
	Typing _choosing;													///< the drop-down whose list is open
	OptionList _list;
	maxon::Delegate<void()> _rest;						///< run while the mouse rests in a drag
	SliderTimes _sliderTimes;
	maxon::Bool _storeEach = false;
	cinema::Int32 _pace = 0;

	mutable TextCache _texts;									///< (measuring a text makes it)
	cinema::BaseBitmap* _preview = nullptr;		///< owned
	PaintOptions _options;
	PaintStatistics _statistics;
	const maxon::BaseArray<DragStep>* _script = nullptr;	///< Play()'s steps
	maxon::Bool _scriptEscapes = false;
	maxon::String _answer;
	maxon::Delegate<void()> _pause;
};

} // namespace cyclesrender

#endif // CYCLESRENDER_GRAPH_CANVAS_H__
