// SPDX-License-Identifier: Apache-2.0
// The canvas of the node graph panel: one user area that draws a graph (graph_model.h) and turns the mouse into edits of
// it. The drawing is in graph_paint.cpp, everything the mouse does in graph_canvas.cpp.
//
// The rule every gesture follows: while the button is down only what is drawn changes; the graph is edited once, when it
// is released, as one undo step. Escape ends a drag without an edit.

#ifndef CYCLESRENDER_GRAPH_CANVAS_H__
#define CYCLESRENDER_GRAPH_CANVAS_H__

#include "c4d.h"

#include "../gui/widget_area.h"
#include "graph_layout.h"
#include "graph_model.h"
#include "text_cache.h"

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
	/// Where a part is drawn, in the area's pixels: the middle of a node's title, a row, a row's tab, a row's control.
	enum class PLACE { TITLE, ROW, TAB, CONTROL } MAXON_ENUM_LIST_CLASS(PLACE);
	void GetPlace(PLACE place, const RowRef& row, cinema::Int32& x, cinema::Int32& y) const;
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
		SOLO,						///< the first button above a node
		SIZE,						///< the second one
		TAB,						///< a socket's tab
		CONTROL,				///< a row's checkbox, swatch or drop-down
		ROW,
		SECTION,				///< a section's title
		NODE,						///< the title strip, the bar, the space between the rows
		WIRE
	} MAXON_ENUM_LIST_CLASS(PART);

	struct Hit
	{
		PART part = PART::BOARD;
		RowRef at;									///< the node, and the row where there is one
		maxon::Int section = NOTOK;
		maxon::Int wire = NOTOK;

		maxon::Bool operator ==(const Hit& other) const { return part == other.part && at == other.at && section == other.section; }
	};

	/// What became of a press that may start a drag.
	enum class OUTCOME
	{
		CLICK = 0,			///< released where it was pressed
		DRAGGED,				///< the drag did its work, or was cancelled
		GONE						///< the area is gone: touch no member
	} MAXON_ENUM_LIST_CLASS(OUTCOME);

	/// A wire being pulled.
	struct Pull
	{
		maxon::BaseArray<RowRef> from;	///< the rows it starts at, in the order they were selected
		maxon::Int taken = NOTOK;				///< the wire whose end was taken off an input
		RowRef target;									///< the row it would go into now
		maxon::Vector2d end;						///< its loose end, in units
		maxon::Bool active = false;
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
	void Edited(const maxon::Result<void>& result, const maxon::Char* what);
	maxon::Bool IsSelected(maxon::Int node) const;
	maxon::Bool IsRowSelected(const RowRef& row) const;
	void SelectNode(maxon::Int node, cinema::Int32 qualifier);
	void SelectRow(const RowRef& row, cinema::Int32 qualifier);
	void SelectBand(const UnitRect& band, cinema::Int32 qualifier);

	// The mouse (graph_canvas.cpp).
	Hit FindHit(maxon::Float x, maxon::Float y) const;
	Hit FindNodeHit(maxon::Int node, maxon::Float x, maxon::Float y) const;
	maxon::Int FindWire(maxon::Float x, maxon::Float y) const;
	RowRef FindTarget(maxon::Float x, maxon::Float y) const;
	WidgetRect GetButtonRect(maxon::Int node, maxon::Int button) const;
	void SetHover(const Hit& hit);
	void HandlePress(const CanvasPress& press);
	void HandleLeft(const CanvasPress& press, const Hit& hit);
	void HandleRight(const CanvasPress& press, const Hit& hit);
	/// Runs a drag, by the mouse or by Play()'s steps.
	template <typename STEP> DRAGEND Follow(const CanvasPress& press, STEP&& step);
	OUTCOME PanView(const CanvasPress& press);
	void ZoomView(const CanvasPress& press);
	void DragMinimap(const CanvasPress& press);
	OUTCOME DragNodes(const CanvasPress& press, maxon::Int node);
	void ToggleSection(maxon::Int node, maxon::Int section);
	void DragBand(const CanvasPress& press);
	OUTCOME DragSlider(const CanvasPress& press, const RowRef& row);
	OUTCOME DragWire(const CanvasPress& press, const RowRef& row, maxon::Bool takeOff);
	void DropWire();
	maxon::Result<void> PlanDrop(maxon::BaseArray<PanelWire>& remove, maxon::BaseArray<PanelWire>& add) const;
	void ChooseOption(const RowRef& row);
	void ChooseColor(const RowRef& row);
	void StoreValue(const RowRef& row, const PanelRow& before);
	void ShowContextMenu(const Hit& hit);
	void AddFromMenu(maxon::Float x, maxon::Float y, const RowRef& wireFrom, const maxon::BaseArray<PanelWire>& remove);
	void RemoveWire(maxon::Int wire);

	// The drawing (graph_paint.cpp).
	void PaintGrid();
	void PaintWires(const UnitRect& view);
	void PaintWire(const WireCurve& curve, const maxon::Vector& color, maxon::Float width);
	void PaintNode(maxon::Int node);
	void PaintRow(maxon::Int node, maxon::Int row, maxon::Bool texts);
	void PaintControl(const PanelNode& node, const NodeLayout& layout, maxon::Int row, maxon::Bool texts);
	void PaintSection(maxon::Int node, maxon::Int section, maxon::Bool texts);
	void PaintButtons(maxon::Int node);
	void PaintPull();
	void PaintMinimap();
	void PaintHeader();
	void Fill(const UnitRect& rect, const maxon::Vector& color);
	void FillPixels(const WidgetRect& rect, const maxon::Vector& color);
	void Outline(const WidgetRect& rect, const maxon::Vector& color, cinema::Int32 width);
	/// Writes @p text into @p rect, in the middle of its height, at @p size units; a text too long is cut off with "...".
	void Write(const WidgetRect& rect, const maxon::String& text, maxon::Float pixels, TEXTCOLOR color, cinema::Int32 align);
	WidgetRect GetMinimapRect() const;
	UnitRect GetMinimapUnits() const;

	GraphSource* _source = nullptr;						///< owned
	maxon::String _message;										///< shown while there is no graph
	PanelGraph _graph;
	maxon::BaseArray<NodeLayout> _layouts;		///< one per node
	maxon::BaseArray<maxon::String> _toggled;	///< "node/section" of every section opened or closed by hand
	maxon::BaseArray<maxon::Int> _selected;		///< nodes, in the order they were selected
	maxon::BaseArray<RowRef> _selectedRows;		///< rows, in the order they were selected

	maxon::Float _zoom = 1.0;
	maxon::Float _panX = 0.0;
	maxon::Float _panY = 0.0;
	maxon::Bool _frameNext = true;						///< frame the graph as soon as the area has a size
	maxon::Bool _minimap = true;

	Hit _hover;
	maxon::Bool _dragging = false;						///< a gesture goes on: the graph is not read again
	maxon::Bool _moving = false;							///< the selected nodes are drawn moved by _moveX, _moveY
	maxon::Float _moveX = 0.0;
	maxon::Float _moveY = 0.0;
	maxon::Bool _banding = false;
	UnitRect _band;
	Pull _pull;

	TextCache _texts;
	cinema::BaseBitmap* _preview = nullptr;		///< owned
	PaintOptions _options;
	PaintStatistics _statistics;
	const maxon::BaseArray<DragStep>* _script = nullptr;	///< Play()'s steps
	maxon::Bool _scriptEscapes = false;
};

} // namespace cyclesrender

#endif // CYCLESRENDER_GRAPH_CANVAS_H__
