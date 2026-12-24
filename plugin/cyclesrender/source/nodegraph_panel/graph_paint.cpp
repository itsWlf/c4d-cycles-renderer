// SPDX-License-Identifier: Apache-2.0
// What the canvas draws (graph_canvas.h), from the back: grid, wires, nodes, the selected nodes, the wire in hand, the
// rubber band, then what does not zoom: the graph's name, the minimap. The colours and measures are the mockup's.

#include "c4d.h"
#include "c4d_colors.h"
#include "c4d_gui.h"

#include "graph_canvas.h"

namespace cyclesrender
{

static maxon::Vector Gray(maxon::Float value)
{
	return maxon::Vector(value / 255.0);
}

static maxon::Vector Rgb(maxon::Float r, maxon::Float g, maxon::Float b)
{
	return maxon::Vector(r / 255.0, g / 255.0, b / 255.0);
}

static maxon::Vector Mix(const maxon::Vector& a, const maxon::Vector& b, maxon::Float t)
{
	return a * (1.0 - t) + b * t;
}

static const maxon::Vector BOARD = Gray(26.0);
static const maxon::Vector GRID = Gray(33.0);
static const maxon::Vector GRID_STRONG = Gray(39.0);
// A node's body, and a selected one's.
static const maxon::Vector NODE = Gray(43.0);
static const maxon::Vector NODE_SELECTED = Gray(56.0);
static const maxon::Vector FIELD = Gray(28.0);
static const maxon::Vector FIELD_UNDER = Gray(64.0);
static const maxon::Vector FIELD_EDGE = Gray(75.0);
static const maxon::Vector WHITE = Gray(235.0);
static const maxon::Vector LINE_TARGET = Rgb(255.0, 200.0, 40.0);
static const maxon::Vector SOLO_ON = Rgb(255.0, 170.0, 40.0);

// How much of its colour a row's box has over the node's body: of a socket, of a number's grey, of a selected setting (of white), which has no box else, since no wire goes there;
// and how much brighter a slider's bar is.
static const maxon::Float ROW_TINT = 0.15;
static const maxon::Float ROW_TINT_NUMBER = 0.11;
static const maxon::Float ROW_TINT_SETTING = 0.1;
static const maxon::Float ROW_BAR = 0.15;
// The same of a drop-down's bar (of white), and of the one under the mouse.
static const maxon::Float OPTION_BAR = 0.09;
static const maxon::Float OPTION_BAR_UNDER = 0.16;
// Cinema 4D's colours of a checkbox that is on (a control that is active) and of the edge of one that is off.
static const cinema::Int32 CHECKBOX_ON = COLOR_QUICKTAB_BG_ACTIVE;
static const cinema::Int32 CHECKBOX_EDGE = COLOR_TEXT_DISABLED;
// The ring around the material's small picture, in pixels.
static const maxon::Float RING_WIDTH = 3.0;
// The names beside it: the size of the text, the space beside a name in its box, and between two boxes, where the ">" is.
static const maxon::Float CRUMB_TEXT = 17.0;
static const cinema::Int32 CRUMB_SPACE = 5;
static const cinema::Int32 CRUMB_GAP = 16;

// Below these zooms a node is drawn without texts and controls, and as a plain box with its bar.
static const maxon::Float ZOOM_ROWS = 0.22;
// The smallest text that is still drawn, in pixels, and the size of the texts at 100 %.
static const maxon::Float TEXT_SMALLEST = 6.0;
static const maxon::Float TEXT_ROW = 15.0;
static const maxon::Float TEXT_TITLE = 16.0;
static const maxon::Float WIRE_WIDTH = 6.0;

// A socket's colour (tab and wire). A row's box has a little of it (ROW_TINT).
static maxon::Vector SocketColor(SOCKET socket)
{
	switch (socket)
	{
		case SOCKET::SHADER: return Rgb(46.0, 178.0, 92.0);
		case SOCKET::COLOR: return Rgb(217.0, 184.0, 62.0);
		case SOCKET::VECTOR: return Rgb(106.0, 53.0, 217.0);
		case SOCKET::NUMBER: return Rgb(200.0, 200.0, 200.0);
		case SOCKET::INTEGER: return Rgb(92.0, 150.0, 110.0);
		case SOCKET::SWITCH: return Rgb(219.0, 160.0, 166.0);
		case SOCKET::TEXT: return Rgb(112.0, 178.0, 255.0);
		default: return Rgb(140.0, 140.0, 140.0);
	}
}

// A category's colour, full as in the mockup: the stripe at a node's top and the outline of a selected one.
static maxon::Vector TagColor(NODETAG tag)
{
	switch (tag)
	{
		case NODETAG::SHADER: return Rgb(46.0, 178.0, 92.0);
		case NODETAG::TEXTURE: return Rgb(201.0, 124.0, 54.0);
		case NODETAG::COLOR: return Rgb(196.0, 176.0, 62.0);
		case NODETAG::VECTOR: return Rgb(106.0, 53.0, 217.0);
		case NODETAG::CONVERTER: return Rgb(62.0, 130.0, 190.0);
		case NODETAG::GROUP: return Rgb(60.0, 150.0, 140.0);
		default: return Rgb(217.0, 88.0, 88.0);   // inputs and outputs
	}
}

static maxon::String ValueText(const PanelRow& row)
{
	if (row.control == CONTROL::NUMBER)
		return row.whole ? maxon::String::IntToString(maxon::Int(row.number)) : maxon::String::FloatToString(row.number, -1, 3);
	return row.text;
}

static maxon::String OptionLabel(const PanelRow& row)
{
	maxon::BaseArray<maxon::Tuple<maxon::String, maxon::String>> pairs;
	iferr (SplitOptions(row.options, pairs))
		return row.text;
	for (const maxon::Tuple<maxon::String, maxon::String>& pair : pairs)
	{
		if (pair.first == row.text)
			return pair.second;
	}
	return row.text;
}

// ---- Boxes and texts -------------------------------------------------------------------------------------------------

WidgetRect GraphCanvas::ToPixels(const UnitRect& rect) const
{
	// Each edge rounded by itself: what touches in units touches on the screen.
	return { cinema::Int32(maxon::Floor(ToX(rect.x1) + 0.5)), cinema::Int32(maxon::Floor(ToY(rect.y1) + 0.5)),
		cinema::Int32(maxon::Floor(ToX(rect.x2) + 0.5)), cinema::Int32(maxon::Floor(ToY(rect.y2) + 0.5)) };
}

void GraphCanvas::FillPixels(const WidgetRect& rect, const maxon::Vector& color)
{
	if (rect.GetWidth() <= 0 || rect.GetHeight() <= 0)
		return;
	DrawSetPen(color);
	DrawRectangle(rect.x1, rect.y1, rect.x2 - 1, rect.y2 - 1);
}

void GraphCanvas::FillRounded(const WidgetRect& rect, const maxon::Vector& color, maxon::Float radius)
{
	if (rect.GetWidth() <= 0 || rect.GetHeight() <= 0)
		return;
	const maxon::Float r = maxon::Min(radius, maxon::Float(rect.GetHeight()) * 0.5);
	const maxon::Vector2d corners[4] = { maxon::Vector2d(rect.x2 - r, rect.y1 + r), maxon::Vector2d(rect.x2 - r, rect.y2 - r), maxon::Vector2d(rect.x1 + r, rect.y2 - r), maxon::Vector2d(rect.x1 + r, rect.y1 + r) };
	static const maxon::Int PIECES = 3;
	maxon::Vector2d outline[4 * (PIECES + 1)];
	for (maxon::Int i = 0; i < 4 * (PIECES + 1); ++i)
	{
		const maxon::Float angle = (maxon::Float(i / (PIECES + 1)) - 1.0 + maxon::Float(i % (PIECES + 1)) / maxon::Float(PIECES)) * maxon::PI05;
		outline[i] = corners[i / (PIECES + 1)] + maxon::Vector2d(maxon::Cos(angle), maxon::Sin(angle)) * r;
	}
	DrawSetPen(color);
	DrawPolyFill(maxon::Block<const maxon::Vector2d>(outline, 4 * (PIECES + 1)), true);
}

void GraphCanvas::Fill(const UnitRect& rect, const maxon::Vector& color)
{
	FillPixels(ToPixels(rect), color);
}

void GraphCanvas::Outline(const WidgetRect& rect, const maxon::Vector& color, cinema::Int32 width)
{
	FillPixels({ rect.x1, rect.y1, rect.x2, rect.y1 + width }, color);
	FillPixels({ rect.x1, rect.y2 - width, rect.x2, rect.y2 }, color);
	FillPixels({ rect.x1, rect.y1 + width, rect.x1 + width, rect.y2 - width }, color);
	FillPixels({ rect.x2 - width, rect.y1 + width, rect.x2, rect.y2 - width }, color);
}

void GraphCanvas::Write(const WidgetRect& rect, const maxon::String& text, maxon::Float pixels, TEXTCOLOR color, cinema::Int32 align)
{
	const cinema::Int32 space = rect.GetWidth();
	if (!_options.texts || text.IsEmpty() || space <= 0)
		return;
	if (_options.nativeTexts)
	{
		DrawSetTextCol(color == TEXTCOLOR::TITLE ? Gray(255.0) : Gray(208.0), cinema::Int32(COLOR_TRANS));
		const cinema::Int32 width = align == DRAWTEXT_HALIGN_LEFT ? 0 : DrawGetTextWidth(text);
		const cinema::Int32 x = align == DRAWTEXT_HALIGN_RIGHT ? rect.x2 - width : align == DRAWTEXT_HALIGN_CENTER ? rect.x1 + (space - width) / 2 : rect.x1;
		DrawText(text, x, (rect.y1 + rect.y2) / 2, DRAWTEXT_HALIGN_LEFT | DRAWTEXT_VALIGN_CENTER);
		return;
	}
	// In whole pixels: one set of pictures per size, and letters as sharp as they get.
	const cinema::Int32 size = cinema::Int32(pixels + 0.5);
	CachedText shown = _texts.Get(text, size, color);
	if (shown.width > space)
	{
		// The longest start that fits with "...", from a guess by the width.
		maxon::Int length = maxon::Min(text.GetLength() - 1, text.GetLength() * space / shown.width);
		for (; length > 0; --length)
		{
			shown = _texts.Get(text.GetPart(0, length) + "..."_s, size, color);
			if (shown.width <= space)
				break;
		}
		if (length <= 0)
			return;
	}
	if (!shown.bitmap)
		return;
	cinema::Int32 x = rect.x1;
	if (align == DRAWTEXT_HALIGN_RIGHT)
		x = rect.x2 - shown.width;
	else if (align == DRAWTEXT_HALIGN_CENTER)
		x += (space - shown.width) / 2;
	DrawBitmap(shown.bitmap, x, rect.y1 + (rect.GetHeight() - shown.height) / 2, shown.width, shown.height, 0, 0, shown.width * TEXT_OVERSIZE, shown.height * TEXT_OVERSIZE,
		cinema::BMP_NORMAL | cinema::BMP_ALLOWALPHA | cinema::BMP_TRANSPARENTALPHA);
}

// ---- The board and the wires -----------------------------------------------------------------------------------------

void GraphCanvas::PaintGrid()
{
	FillPixels({ 0, 0, GetWidth(), GetHeight() }, BOARD);
	// A line every 50 units and a stronger one every 200; the fine ones go when they come too close.
	for (maxon::Int pass = 0; pass < 2; ++pass)
	{
		const maxon::Float step = (pass ? 200.0 : 50.0) * _zoom;
		if (step < 14.0)
			continue;
		const maxon::Vector& color = pass ? GRID_STRONG : GRID;
		for (maxon::Float x = _panX - maxon::Floor(_panX / step) * step; x < maxon::Float(GetWidth()); x += step)
			FillPixels({ cinema::Int32(x), 0, cinema::Int32(x) + 1, GetHeight() }, color);
		for (maxon::Float y = _panY - maxon::Floor(_panY / step) * step; y < maxon::Float(GetHeight()); y += step)
			FillPixels({ 0, cinema::Int32(y), GetWidth(), cinema::Int32(y) + 1 }, color);
	}
}

void GraphCanvas::PaintWire(const WireCurve& curve, const maxon::Vector& color, maxon::Float width)
{
	DrawSetPen(color);
	if (_options.straightWires)
	{
		static const maxon::Int PIECES = 12;
		maxon::Vector2d points[PIECES + 1];
		for (maxon::Int i = 0; i <= PIECES; ++i)
		{
			const maxon::Vector2d at = curve.Get(maxon::Float(i) / maxon::Float(PIECES));
			points[i] = maxon::Vector2d(ToX(at.x), ToY(at.y));
		}
		DrawPolyLine(maxon::Block<const maxon::Vector2d>(points, PIECES + 1), false, width);
		return;
	}
	const cinema::BezierPoint point(maxon::Vector2d(ToX(curve.c1.x), ToY(curve.c1.y)), maxon::Vector2d(ToX(curve.c2.x), ToY(curve.c2.y)),
		maxon::Vector2d(ToX(curve.b.x), ToY(curve.b.y)));
	DrawBezierLine(maxon::Vector2d(ToX(curve.a.x), ToY(curve.a.y)), maxon::Block<const cinema::BezierPoint>(&point, 1), false, width);
}

void GraphCanvas::PaintWires(const UnitRect& view)
{
	if (!_options.wires)
		return;
	const maxon::Float width = maxon::Max(WIRE_WIDTH * _zoom, 1.5);
	const maxon::Vector2d moved(_move.x, _move.y);
	maxon::BaseArray<maxon::Bool> dragged;
	if (_move.active && !_move.copying)
	{
		iferr (dragged.Resize(_graph.nodes.GetCount()))
			return;
		for (const maxon::Int node : _move.nodes)
			dragged[node] = true;
	}
	// (With Alt as they would be without the dragged nodes.)
	const maxon::BaseArray<PanelWire>& wires = _move.pulling ? _move.wires : _graph.wires;
	for (maxon::Int i = 0; i < wires.GetCount(); ++i)
	{
		if (_pull.active && _pull.taken == i)
			continue;
		const PanelWire& wire = wires[i];
		WireCurve curve = GetCurve(wire);
		if (dragged.IsPopulated() && (dragged[wire.from.node] || dragged[wire.to.node]))
			curve = WireCurve(dragged[wire.from.node] ? curve.a + moved : curve.a, dragged[wire.to.node] ? curve.b + moved : curve.b);
		if (_options.cull && !curve.GetBounds().Touches(view))
			continue;
		const maxon::Bool under = _hover.part == PART::WIRE && _hover.wire == i && !_move.active;
		const maxon::Vector color = Mix(SocketColor(_graph.GetRow(wire.from).socket), WHITE, under ? 0.5 : 0.12);
		PaintWire(curve, color, width);
		++_statistics.wires;
	}
}

// The wire the dragged node would go into, above everything.
void GraphCanvas::PaintLine()
{
	if (_move.pulling && _move.target != NOTOK)
		PaintWire(GetCurve(_move.wires[_move.target]), LINE_TARGET, maxon::Max(WIRE_WIDTH * 1.5 * _zoom, 3.0));
}

// With Ctrl: the copies, as boxes with their names.
void GraphCanvas::PaintGhosts()
{
	if (!_move.active || !_move.copying)
		return;
	for (const maxon::Int index : _move.nodes)
	{
		const PanelNode& node = _graph.nodes[index];
		UnitRect rect = GetNodeRect(node, _layouts[index]);
		rect = { rect.x1 + _move.x, rect.y1 + _move.y, rect.x2 + _move.x, rect.y2 + _move.y };
		Fill({ rect.x1, rect.y1, rect.x2, rect.y1 + NODE_BAR }, TagColor(node.tag));
		Outline(ToPixels(rect), TagColor(node.tag), 2);
		if (TEXT_ROW * _zoom >= TEXT_SMALLEST)
			Write(ToPixels({ rect.x1, rect.y1 - NODE_TITLE, rect.x2, rect.y1 - 4.0 }), "+ "_s + node.title, TEXT_TITLE * _zoom, TEXTCOLOR::TITLE, DRAWTEXT_HALIGN_LEFT);
	}
}

// ---- A node ----------------------------------------------------------------------------------------------------------

// As Cinema 4D's own, in its colours: a rounded box, empty with a grey edge, or filled with the colour of what is on with a white tick.
void GraphCanvas::PaintCheckbox(const WidgetRect& box, maxon::Bool checked, maxon::Bool under)
{
	const maxon::Float width = box.GetWidth();
	const maxon::Float height = box.GetHeight();
	const maxon::Float radius = width * 0.17;
	const cinema::Int32 edge = cinema::Int32(maxon::Max(1.0, width * 0.14 + 0.5));
	const maxon::Vector light = under ? Gray(22.0) : maxon::Vector();
	if (!checked)
	{
		FillRounded(box, cinema::GetGuiWorldColor(CHECKBOX_EDGE) + light, radius);
		FillRounded({ box.x1 + edge, box.y1 + edge, box.x2 - edge, box.y2 - edge }, cinema::GetGuiWorldColor(COLOR_BG), radius * 0.6);
		return;
	}
	// (Cinema 4D draws it a little lighter than the scheme has it: 91, 97, 166 for 84, 90, 153, measured.)
	FillRounded(box, cinema::GetGuiWorldColor(CHECKBOX_ON) * 1.08 + light, radius);
	const maxon::Vector2d tick[3] = { maxon::Vector2d(box.x1 + width * 0.24, box.y1 + height * 0.51), maxon::Vector2d(box.x1 + width * 0.43, box.y1 + height * 0.69), maxon::Vector2d(box.x1 + width * 0.78, box.y1 + height * 0.32) };
	DrawSetPen(Gray(255.0));
	DrawPolyLine(maxon::Block<const maxon::Vector2d>(tick, 3), false, maxon::Max(1.0, width * 0.12));
}

void GraphCanvas::PaintNumber(const WidgetRect& box, maxon::Float number, maxon::Bool whole, maxon::Int digits, maxon::Bool under, maxon::Bool text)
{
	FillRounded(box, under ? FIELD_UNDER : FIELD, 3.0 * _zoom);
	if (!text)
		return;
	const maxon::Float size = TEXT_ROW * (whole || digits > 2 ? 1.0 : 0.85) * _zoom;
	const cinema::Int32 margin = cinema::Int32(3.0 * _zoom);
	const WidgetRect inner = { box.x1 + margin, box.y1, box.x2 - margin, box.y2 };
	maxon::String shown = whole ? maxon::String::IntToString(maxon::Int(number)) : maxon::String::FloatToString(number, -1, cinema::Int32(digits));
	auto fits = [&]() { return _texts.Get(shown, cinema::Int32(size + 0.5), TEXTCOLOR::NORMAL).width <= inner.GetWidth(); };
	// Fewer digits before it is cut, and at last the power of ten.
	for (maxon::Int left = digits - 1; !whole && left >= 0 && !fits(); --left)
		shown = maxon::String::FloatToString(number, -1, cinema::Int32(left));
	if (!fits() && number != 0.0)
	{
		const maxon::Float power = maxon::Floor(maxon::Log10(maxon::Abs(number)));
		shown = maxon::String::FloatToString(number / maxon::Pow(10.0, power), -1, 0) + "e"_s + maxon::String::IntToString(maxon::Int(power));
	}
	Write(inner, shown, size, TEXTCOLOR::NORMAL, DRAWTEXT_HALIGN_RIGHT);
}

void GraphCanvas::PaintControl(const PanelNode& node, const NodeLayout& layout, maxon::Int index, const maxon::Vector& body, maxon::Bool texts)
{
	const PanelRow& row = node.rows[index];
	const WidgetRect box = ToPixels(GetRowRect(node, layout, index));
	const WidgetRect field = ToPixels(GetControlRect(node, layout, index));
	const maxon::Float size = TEXT_ROW * _zoom;
	const cinema::Int32 line = cinema::Int32(maxon::Max(1.0, _zoom));
	const cinema::Int32 margin = cinema::Int32(14.0 * _zoom);
	switch (row.control)
	{
		case CONTROL::VECTOR:
		{
			const maxon::Bool here = _hover.at.IsValid() && &_graph.GetRow(_hover.at) == &row;
			for (maxon::Int i = 0; i < 3; ++i)
			{
				const UnitRect cell = GetComponentRect(node, layout, index, i);
				PaintNumber(ToPixels({ cell.x1 + 1.0, cell.y1 + 3.0, cell.x2 - 1.0, cell.y2 - 3.0 }), row.vector[i], false, 2, here && _hover.component == i, texts);
			}
			break;
		}
		case CONTROL::NUMBER:
		{
			if (row.socket == SOCKET::NONE)
			{
				// On the node's body itself: in a field, as in the Attribute Manager.
				const maxon::Bool here = _hover.at.IsValid() && &_graph.GetRow(_hover.at) == &row;
				const UnitRect cell = GetRowRect(node, layout, index);
				PaintNumber(ToPixels({ cell.x1 + node.width * 0.69, cell.y1 + 2.0, cell.x2 - NODE_MARGIN, cell.y2 - 2.0 }), row.number, row.whole, 3, here, texts);
			}
			else if (texts)
			{
				WidgetRect right = box;
				right.x2 -= margin;
				right.x1 += cinema::Int32(node.width * 0.45 * _zoom);
				Write(right, ValueText(row), size, TEXTCOLOR::NORMAL, DRAWTEXT_HALIGN_RIGHT);
			}
			break;
		}
		case CONTROL::SWITCH:
		{
			PaintCheckbox(field, row.number != 0.0, _hover.part == PART::CONTROL && _hover.at.IsValid() && &_graph.GetRow(_hover.at) == &row);
			break;
		}
		case CONTROL::COLOR:
		{
			FillPixels(field, LinearToShown(row.vector));
			Outline(field, FIELD, line);
			break;
		}
		case CONTROL::OPTION:
		{
			// As Cinema 4D's: a bar a little lighter than what it lies on, its corners rounded, a small arrow at the right.
			const maxon::Bool under = _hover.part == PART::CONTROL && _hover.at.IsValid() && &_graph.GetRow(_hover.at) == &row;
			FillRounded(field, Mix(body, WHITE, under ? OPTION_BAR_UNDER : OPTION_BAR), 3.0 * _zoom);
			const maxon::Float x = maxon::Float(field.x2) - 11.0 * _zoom;
			const maxon::Float y = maxon::Float(field.y1 + field.y2) * 0.5;
			const maxon::Vector2d arrow[3] = { maxon::Vector2d(x - 4.0 * _zoom, y - 2.0 * _zoom), maxon::Vector2d(x + 4.0 * _zoom, y - 2.0 * _zoom), maxon::Vector2d(x, y + 2.5 * _zoom) };
			DrawSetPen(Gray(200.0));
			DrawPolyFill(maxon::Block<const maxon::Vector2d>(arrow, 3), true);
			if (texts)
			{
				WidgetRect left = field;
				left.x1 += cinema::Int32(8.0 * _zoom);
				left.x2 -= cinema::Int32(20.0 * _zoom);
				Write(left, OptionLabel(row), size, TEXTCOLOR::NORMAL, DRAWTEXT_HALIGN_LEFT);
			}
			break;
		}
		case CONTROL::TEXT:
		{
			// A field beside its name, or over the whole width while it is empty.
			WidgetRect whole = { box.x1 + margin, box.y1, box.x2 - margin / 2, box.y2 };
			const maxon::Bool input = row.side == ROWSIDE::INPUT;
			if (input)
				whole = { box.x1 + cinema::Int32(node.width * INPUT_FIELD * _zoom), box.y1 + 2 * line, box.x2 - margin / 2, box.y2 - 2 * line };
			FillPixels(whole, FIELD);
			Outline(whole, FIELD_EDGE, 1);
			if (texts)
			{
				WidgetRect inner = whole;
				inner.x1 += cinema::Int32(6.0 * _zoom);
				inner.x2 -= cinema::Int32(6.0 * _zoom);
				Write(inner, row.text.IsPopulated() ? row.text : input ? maxon::String() : row.label, size, row.text.IsPopulated() ? TEXTCOLOR::NORMAL : TEXTCOLOR::DIM, DRAWTEXT_HALIGN_LEFT);
			}
			break;
		}
		case CONTROL::BUTTON:
		{
			const maxon::Bool under = _hover.part == PART::CONTROL && _hover.at.IsValid() && &_graph.GetRow(_hover.at) == &row;
			FillRounded(field, Mix(body, WHITE, under ? OPTION_BAR_UNDER : OPTION_BAR), 3.0 * _zoom);
			if (texts)
				Write(field, row.label, size, TEXTCOLOR::NORMAL, DRAWTEXT_HALIGN_CENTER);
			break;
		}
		case CONTROL::NONE:
			break;
	}
}

void GraphCanvas::PaintRow(maxon::Int nodeIndex, maxon::Int index, maxon::Bool texts)
{
	const PanelNode& node = _graph.nodes[nodeIndex];
	const NodeLayout& layout = _layouts[nodeIndex];
	const PanelRow& row = node.rows[index];
	const RowRef ref = { nodeIndex, index };
	const WidgetRect box = ToPixels(GetRowRect(node, layout, index));
	const maxon::Vector color = SocketColor(row.socket);
	const maxon::Bool chosen = IsRowSelected(ref);
	const maxon::Bool target = IsPullTarget(ref);
	const maxon::Bool under = _hover.at == ref && (_hover.part == PART::ROW || _hover.part == PART::TAB || _hover.part == PART::CONTROL);
	// A value applies only while nothing is wired in.
	const maxon::Bool value = ShowsValue(row);
	const maxon::Bool fielded = row.side == ROWSIDE::SETTING && (row.control == CONTROL::OPTION || row.control == CONTROL::TEXT || row.control == CONTROL::BUTTON);
	const maxon::Bool beside = row.control == CONTROL::OPTION || row.control == CONTROL::TEXT;

	// (A row without a box is one no wire goes to.)
	if (!fielded && (row.socket != SOCKET::NONE || chosen))
	{
		const maxon::Vector body = IsSelected(nodeIndex) ? NODE_SELECTED : NODE;
		const maxon::Vector base = row.socket == SOCKET::NONE ? Mix(body, WHITE, ROW_TINT_SETTING) : Mix(body, color, row.socket == SOCKET::NUMBER ? ROW_TINT_NUMBER : ROW_TINT);
		const maxon::Vector tint = Mix(base, row.socket == SOCKET::NONE ? WHITE : color, target ? 0.55 : chosen ? (row.socket == SOCKET::NONE ? 0.1 : 0.4) : under ? 0.16 : 0.0);
		FillPixels(box, tint);
		if (value && row.control == CONTROL::NUMBER && row.socket != SOCKET::NONE && row.slider && row.high > row.low)
		{
			WidgetRect bar = box;
			bar.x2 = box.x1 + cinema::Int32(maxon::Float(box.GetWidth()) * maxon::Clamp01((row.number - row.low) / (row.high - row.low)) + 0.5);
			FillPixels(bar, Mix(tint, Gray(200.0), ROW_BAR));
		}
	}
	if (row.socket != SOCKET::NONE)
	{
		const cinema::Int32 tab = cinema::Int32(maxon::Max(NODE_TAB * _zoom, 2.0));
		WidgetRect socket = box;
		if (row.side == ROWSIDE::OUTPUT)
			socket.x1 = box.x2 - tab;
		else
			socket.x2 = box.x1 + tab;
		FillPixels(socket, under && _hover.part == PART::TAB ? Mix(color, WHITE, 0.5) : color);
	}
	if (texts && !fielded)
	{
		WidgetRect name = box;
		name.x1 += cinema::Int32(NODE_FIELD_LEFT * _zoom);
		name.x2 -= cinema::Int32(14.0 * _zoom);
		// The name gives way to the value beside it.
		if (value && row.control != CONTROL::NONE)
			name.x2 = box.x1 + cinema::Int32(node.width * (row.control == CONTROL::VECTOR ? VECTOR_FIELDS : beside ? INPUT_FIELD - 0.02 : 0.68) * _zoom);
		Write(name, row.fresh ? "+ "_s + row.label : row.label, TEXT_ROW * _zoom, row.fresh ? TEXTCOLOR::DIM : TEXTCOLOR::NORMAL, row.side == ROWSIDE::OUTPUT ? DRAWTEXT_HALIGN_RIGHT : DRAWTEXT_HALIGN_LEFT);
	}
	// (Where no text shows, a control would be a few pixels.)
	if (value && (texts || !_options.detail || !_options.texts))
		PaintControl(node, layout, index, IsSelected(nodeIndex) ? NODE_SELECTED : NODE, texts);
	if (chosen || target)
		Outline(box, Mix(row.socket == SOCKET::NONE ? WHITE : color, WHITE, target ? 0.5 : 0.1), cinema::Int32(maxon::Max(1.0, 2.0 * _zoom)));
}

// A small node's two spots: all inputs at the left, all outputs at the right, in the colour of the first or of the wired one.
void GraphCanvas::PaintTabs(maxon::Int index)
{
	const PanelNode& node = _graph.nodes[index];
	for (const ROWSIDE side : { ROWSIDE::INPUT, ROWSIDE::OUTPUT })
	{
		const RowRef ref = FindHiddenRow(index, side);
		if (!ref.IsValid())
			continue;
		const maxon::Float y = GetSocketPoint(node, _layouts[index], ref.row).y;
		const maxon::Float x = side == ROWSIDE::INPUT ? node.x : node.x + node.width - NODE_TAB;
		const maxon::Bool under = _hover.part == PART::TAB && _hover.at == ref;
		Fill({ x, y - 9.0, x + NODE_TAB, y + 9.0 }, Mix(SocketColor(_graph.GetRow(ref).socket), WHITE, under ? 0.5 : 0.0));
	}
	if (_pull.active && _pull.target.node == index)
		Outline(ToPixels(GetNodeRect(node, _layouts[index])), WHITE, 2);
}

void GraphCanvas::PaintSection(maxon::Int nodeIndex, maxon::Int index, maxon::Bool texts)
{
	const PanelNode& node = _graph.nodes[nodeIndex];
	const PanelSection& section = node.sections[index];
	const UnitRect rect = GetSectionRect(node, _layouts[nodeIndex], index);
	const WidgetRect box = ToPixels(rect);
	if (_hover.part == PART::SECTION && _hover.at.node == nodeIndex && _hover.section == index)
		FillPixels(box, Gray(72.0));
	if (!texts && _options.detail)
		return;
	const maxon::Float x = ToX(rect.x1 + 17.0);
	const maxon::Float y = ToY((rect.y1 + rect.y2) * 0.5);
	const maxon::Float r = 5.0 * _zoom;
	const maxon::Vector2d closed[3] = { maxon::Vector2d(x - r * 0.6, y - r), maxon::Vector2d(x + r * 0.6, y), maxon::Vector2d(x - r * 0.6, y + r) };
	const maxon::Vector2d open[3] = { maxon::Vector2d(x - r, y - r * 0.6), maxon::Vector2d(x + r, y - r * 0.6), maxon::Vector2d(x, y + r * 0.6) };
	DrawSetPen(WHITE);
	DrawPolyFill(maxon::Block<const maxon::Vector2d>(section.open ? open : closed, 3), true);
	if (texts)
		Write(box, section.title, TEXT_ROW * _zoom, TEXTCOLOR::NORMAL, DRAWTEXT_HALIGN_CENTER);
}

void GraphCanvas::PaintNode(maxon::Int index)
{
	const PanelNode& node = _graph.nodes[index];
	const NodeLayout& layout = _layouts[index];
	const maxon::Bool selected = IsSelected(index);
	const WidgetRect box = ToPixels(GetNodeRect(node, layout));
	FillPixels(box, selected ? NODE_SELECTED : NODE);
	Fill({ node.x, node.y, node.x + node.width, node.y + NODE_BAR }, TagColor(node.tag));

	const maxon::Bool texts = !_options.detail || TEXT_ROW * _zoom >= TEXT_SMALLEST;
	if (!_options.detail || _zoom >= ZOOM_ROWS)
	{
		for (maxon::Int row = 0; row < node.rows.GetCount(); ++row)
		{
			if (layout.shown[row])
				PaintRow(index, row, texts);
		}
		for (maxon::Int section = 0; section < node.sections.GetCount(); ++section)
		{
			if (layout.sections[section] >= 0.0)
				PaintSection(index, section, texts);
		}
		if (node.size == NODESIZE::SMALL)
			PaintTabs(index);
	}
	if (texts)
	{
		WidgetRect title = ToPixels({ node.x, node.y - NODE_TITLE, node.x + node.width, node.y - 4.0 });
		Write(title, node.title, TEXT_TITLE * _zoom, TEXTCOLOR::TITLE, DRAWTEXT_HALIGN_LEFT);
	}
	if (_move.pulling && IsDragged(index))
		Outline(box, LINE_TARGET, 2);
	else if (selected)
		Outline(box, TagColor(node.tag), 2);
	else if (_hover.part != PART::BOARD && _hover.part != PART::WIRE && _hover.at.node == index)
		Outline(box, Gray(110.0), 1);
	if (_hover.part == PART::EDGE && _hover.at.node == index)
	{
		// The edge that a press takes hold of.
		const cinema::Int32 x = _hover.edge < 0 ? box.x1 : box.x2 - 2;
		FillPixels({ x, cinema::Int32(ToY(node.y - NODE_TITLE)), x + 2, box.y2 }, WHITE);
	}
	++_statistics.nodes;
}

void DrawFolderIcon(cinema::GeUserArea& area, const maxon::Vector2d& middle)
{
	const maxon::Float x = middle.x;
	const maxon::Float y = middle.y;
	const maxon::Vector2d outline[6] = { maxon::Vector2d(x - 7.0, y + 5.0), maxon::Vector2d(x - 7.0, y - 5.0), maxon::Vector2d(x - 2.0, y - 5.0), maxon::Vector2d(x + 0.0, y - 3.0), maxon::Vector2d(x + 7.0, y - 3.0), maxon::Vector2d(x + 7.0, y + 5.0) };
	area.DrawPolyLine(maxon::Block<const maxon::Vector2d>(outline, 6), true, 1.3);
}

void GraphCanvas::PaintButtons(maxon::Int node)
{
	const maxon::Int size = maxon::Int(_graph.nodes[node].size);
	const maxon::Vector solo = _graph.nodes[node].solo ? SOLO_ON : Gray(170.0);
	for (maxon::Int button = 0; button < GetButtonCount(node); ++button)
	{
		const WidgetRect box = GetButtonRect(node, button);
		const maxon::Bool under = _hover.at.node == node && _hover.part == (button == 0 ? PART::SOLO : button == 1 ? PART::SIZE : PART::ENTER);
		FillPixels(box, under ? Gray(70.0) : Gray(38.0));
		Outline(box, Gray(95.0), 1);
		const maxon::Vector2d middle(maxon::Float(box.x1 + box.x2) * 0.5, maxon::Float(box.y1 + box.y2) * 0.5);
		if (button == 2)
		{
			DrawSetPen(WHITE);
			DrawFolderIcon(*this, middle);
		}
		else if (button)
		{
			// As many lines as the size: 3, 2, 1.
			for (cinema::Int32 line = 0; line < size; ++line)
			{
				const cinema::Int32 y = cinema::Int32(middle.y) + line * 4 - (cinema::Int32(size) - 1) * 2;
				FillPixels({ box.x1 + 7, y - 1, box.x2 - 7, y + 1 }, WHITE);
			}
		}
		else
		{
			DrawSetPen(solo);
			DrawEllipseLine(middle, maxon::Vector2d(6.0, 6.0), 1.5);
			DrawEllipseFill(middle, maxon::Vector2d(2.0, 2.0));
		}
	}
}

// ---- What a gesture shows ----------------------------------------------------------------------------------------------

void GraphCanvas::PaintPull()
{
	if (!_pull.active)
		return;
	const maxon::Bool landed = _pull.target.IsValid();
	auto place = [this](const RowRef& row) { return GetSocketPoint(_graph.nodes[row.node], _layouts[row.node], row.row); };
	const maxon::Vector2d end = landed ? place(_pull.target) : _pull.end;
	const maxon::Float thick = maxon::Max(WIRE_WIDTH * _zoom, 1.5);
	const maxon::Bool forward = _graph.GetRow(_pull.from[0]).side == ROWSIDE::OUTPUT;
	auto draw = [&](const RowRef& from, const maxon::Vector2d& to, maxon::Bool made)
	{
		const maxon::Vector color = Mix(SocketColor(_graph.GetRow(from).socket), WHITE, made ? 0.4 : 0.12);
		PaintWire(forward ? WireCurve(place(from), to) : WireCurve(to, place(from)), color, thick);
	};
	// From each value to the first node it runs through, from node to node, and on to the mouse.
	const maxon::Int links = _pull.links.GetCount();
	for (const RowRef& from : _pull.from)
		draw(from, links ? place(_pull.links[0].in) : end, landed || links);
	for (maxon::Int i = 0; i < links; ++i)
	{
		const maxon::Bool last = i + 1 == links;
		const RowRef out = FindLinkOut(_pull.links[i], last ? _pull.target : _pull.links[i + 1].in);
		if (out.IsValid() && (!last || _pull.away))
			draw(out, last ? end : place(_pull.links[i + 1].in), !last || landed);
	}
	if (landed)
		PaintTargetName(_pull.target);
}

void GraphCanvas::PaintDrop()
{
	if (_drop.input.IsValid())
		PaintTargetName(_drop.input);
	if (_drop.node == NOTOK)
		return;
	const PanelNode& node = _graph.nodes[_drop.node];
	const WidgetRect box = ToPixels(GetNodeRect(node, _layouts[_drop.node]));
	Outline(box, LINE_TARGET, 3);
	const WidgetRect said = { box.x1, (box.y1 + box.y2) / 2 - 13, box.x2, (box.y1 + box.y2) / 2 + 13 };
	FillPixels(said, Gray(20.0));
	Write(said, "Replace the picture"_s, 14.0, TEXTCOLOR::TITLE, DRAWTEXT_HALIGN_CENTER);
}

// At one size whatever the zoom, kept inside the window.
void GraphCanvas::PaintTargetName(const RowRef& row)
{
	const maxon::Vector2d end = GetSocketPoint(_graph.nodes[row.node], _layouts[row.node], row.row);
	const PanelRow& target = _graph.GetRow(row);
	const CachedText name = _texts.Get(target.label, 14, TEXTCOLOR::TITLE);
	const cinema::Int32 width = name.width + 16;
	const cinema::Int32 height = name.height + 8;
	const maxon::Bool left = target.side == ROWSIDE::INPUT;
	cinema::Int32 x = cinema::Int32(ToX(end.x)) + (left ? -width - 10 : 10);
	cinema::Int32 y = cinema::Int32(ToY(end.y)) - height - 8;
	x = maxon::ClampValue(x, cinema::Int32(0), maxon::Max(cinema::Int32(0), GetWidth() - width));
	y = maxon::ClampValue(y, cinema::Int32(0), maxon::Max(cinema::Int32(0), GetHeight() - height));
	const WidgetRect box = { x, y, x + width, y + height };
	FillPixels(box, Gray(20.0));
	Outline(box, SocketColor(target.socket), 1);
	Write(box, target.label, 14.0, TEXTCOLOR::TITLE, DRAWTEXT_HALIGN_CENTER);
}

// ---- What does not zoom ----------------------------------------------------------------------------------------------

WidgetRect GraphCanvas::GetMinimapRect() const
{
	const cinema::Int32 width = maxon::Min(cinema::Int32(300), GetWidth() / 3);
	const cinema::Int32 height = width * 152 / 300;
	return { GetWidth() - width - 17, GetHeight() - height - 17, GetWidth() - 17, GetHeight() - 17 };
}

// The units the minimap shows: the nodes with a margin, widened to the map's shape.
UnitRect GraphCanvas::GetMinimapUnits() const
{
	UnitRect units = GetExtent();
	units = { units.x1 - 60.0, units.y1 - 60.0, units.x2 + 60.0, units.y2 + 60.0 };
	const WidgetRect map = GetMinimapRect();
	const maxon::Float scale = maxon::Max((units.x2 - units.x1) / maxon::Float(maxon::Max(map.GetWidth(), cinema::Int32(1))),
		(units.y2 - units.y1) / maxon::Float(maxon::Max(map.GetHeight(), cinema::Int32(1))));
	const maxon::Float x = (units.x1 + units.x2) * 0.5;
	const maxon::Float y = (units.y1 + units.y2) * 0.5;
	return { x - scale * map.GetWidth() * 0.5, y - scale * map.GetHeight() * 0.5, x + scale * map.GetWidth() * 0.5, y + scale * map.GetHeight() * 0.5 };
}

void GraphCanvas::PaintMinimap()
{
	if (!_minimap || _graph.nodes.IsEmpty())
		return;
	const WidgetRect map = GetMinimapRect();
	if (map.GetWidth() < 60)
		return;
	const UnitRect units = GetMinimapUnits();
	const maxon::Float scale = maxon::Float(map.GetWidth()) / (units.x2 - units.x1);
	auto place = [&](const UnitRect& rect) -> WidgetRect
	{
		return { maxon::ClampValue(map.x1 + cinema::Int32((rect.x1 - units.x1) * scale), map.x1, map.x2), maxon::ClampValue(map.y1 + cinema::Int32((rect.y1 - units.y1) * scale), map.y1, map.y2),
			maxon::ClampValue(map.x1 + cinema::Int32((rect.x2 - units.x1) * scale) + 1, map.x1, map.x2), maxon::ClampValue(map.y1 + cinema::Int32((rect.y2 - units.y1) * scale) + 1, map.y1, map.y2) };
	};
	FillPixels(map, Gray(16.0));
	for (maxon::Int i = 0; i < _graph.nodes.GetCount(); ++i)
	{
		UnitRect rect = GetNodeRect(_graph.nodes[i], _layouts[i]);
		if (IsDragged(i))
			rect = { rect.x1 + _move.x, rect.y1 + _move.y, rect.x2 + _move.x, rect.y2 + _move.y };
		FillPixels(place(rect), IsSelected(i) ? Mix(TagColor(_graph.nodes[i].tag), WHITE, 0.35) : Mix(TagColor(_graph.nodes[i].tag), Gray(60.0), 0.45));
	}
	Outline(place({ FromX(0.0), FromY(0.0), FromX(maxon::Float(GetWidth())), FromY(maxon::Float(GetHeight())) }), Gray(150.0), 1);
	Outline(map, Gray(60.0), 1);
}

void GraphCanvas::PaintHeader()
{
	const maxon::Vector2d middle(21.0, 24.0);
	if (_preview)
		DrawBitmap(_preview, 10, 13, 22, 22, 0, 0, _preview->GetBw(), _preview->GetBh(), cinema::BMP_NORMALSCALED | cinema::BMP_ALLOWALPHA | cinema::BMP_TRANSPARENTALPHA);
	DrawSetPen(Gray(200.0));
	DrawEllipseLine(middle, maxon::Vector2d(11.0, 11.0), RING_WIDTH);
	// The material and the open folders; inside a folder a click on one goes there.
	for (maxon::Int i = 0; i <= _graph.folders.GetCount(); ++i)
	{
		const WidgetRect box = GetCrumb(i);
		const maxon::Bool under = _hover.part == PART::HEADER && _hover.section == i;
		if (under)
			FillRounded(box, Gray(58.0), 4.0);
		Write({ box.x1 + CRUMB_SPACE, box.y1, GetWidth(), box.y2 }, i ? _graph.folders[i - 1] : _graph.name, CRUMB_TEXT, under ? TEXTCOLOR::TITLE : TEXTCOLOR::NORMAL, DRAWTEXT_HALIGN_LEFT);
		if (i < _graph.folders.GetCount())
			Write({ box.x2, box.y1, box.x2 + CRUMB_GAP, box.y2 }, ">"_s, CRUMB_TEXT, TEXTCOLOR::DIM, DRAWTEXT_HALIGN_CENTER);
	}
}

WidgetRect GraphCanvas::GetCrumb(maxon::Int index) const
{
	cinema::Int32 x = 42 - CRUMB_SPACE;
	for (maxon::Int i = 0; ; ++i)
	{
		const cinema::Int32 width = _texts.Get(i ? _graph.folders[i - 1] : _graph.name, cinema::Int32(CRUMB_TEXT), TEXTCOLOR::NORMAL).width + 2 * CRUMB_SPACE;
		if (i == index)
			return { x, 10, x + width, 38 };
		x += width + CRUMB_GAP;
	}
}

void GraphCanvas::DrawMsg(cinema::Int32 x1, cinema::Int32 y1, cinema::Int32 x2, cinema::Int32 y2, const cinema::BaseContainer& msg)
{
	const maxon::TimeValue started = maxon::TimeValue::GetTime();
	const maxon::Int pictures = _statistics.pictures + 1;
	_statistics = PaintStatistics();
	_statistics.pictures = pictures;
	const maxon::Int texts = _texts.GetCount();
	OffScreenOn();
	if (_frameNext && GetWidth() > 1 && GetHeight() > 1 && _graph.nodes.IsPopulated())
	{
		_frameNext = false;
		Frame();
	}
	PaintGrid();
	if (!_source)
	{
		Write({ 0, 0, GetWidth(), GetHeight() }, _message, 15.0, TEXTCOLOR::DIM, DRAWTEXT_HALIGN_CENTER);
		return;
	}
	const UnitRect view = { FromX(0.0), FromY(0.0), FromX(maxon::Float(GetWidth())), FromY(maxon::Float(GetHeight())) };
	PaintWires(view);
	// The selected nodes last, so that they lie on top.
	const maxon::Float panX = _panX;
	const maxon::Float panY = _panY;
	for (maxon::Int pass = 0; pass < 2; ++pass)
	{
		for (maxon::Int i = 0; i < _graph.nodes.GetCount(); ++i)
		{
			if (IsSelected(i) != (pass == 1))
				continue;
			UnitRect rect = GetNodeRect(_graph.nodes[i], _layouts[i]);
			const maxon::Bool moved = pass == 1 && IsDragged(i);
			if (moved)
				rect = { rect.x1 + _move.x, rect.y1 + _move.y, rect.x2 + _move.x, rect.y2 + _move.y };
			rect.y1 -= NODE_TITLE;
			if (_options.cull && !rect.Touches(view))
				continue;
			// A node in a drag is drawn where it is, with the view moved for it.
			_panX = panX + (moved ? _move.x * _zoom : 0.0);
			_panY = panY + (moved ? _move.y * _zoom : 0.0);
			PaintNode(i);
			_panX = panX;
			_panY = panY;
		}
	}
	if (!_dragging)
	{
		for (maxon::Int node = 0; node < _graph.nodes.GetCount(); ++node)
		{
			if (HasButtons(node))
				PaintButtons(node);
		}
	}
	PaintLine();
	PaintGhosts();
	PaintPull();
	PaintDrop();
	if (_banding)
		Outline(ToPixels(_band), Gray(200.0), 1);
	PaintHeader();
	PaintMinimap();
	_statistics.texts = _texts.GetCount() - texts;
	_statistics.milliseconds = (maxon::TimeValue::GetTime() - started).GetMilliseconds();
}

} // namespace cyclesrender
