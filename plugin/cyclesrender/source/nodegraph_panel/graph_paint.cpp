// SPDX-License-Identifier: Apache-2.0
// What the canvas draws (graph_canvas.h), from the back: grid, wires, nodes, the selected nodes, the wire in hand, the
// rubber band, then what does not zoom: the graph's name, the minimap. The colours and measures are the mockup's.

#include "c4d.h"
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
static const maxon::Vector NODE = Gray(58.0);
static const maxon::Vector FIELD = Gray(28.0);
static const maxon::Vector FIELD_EDGE = Gray(75.0);
static const maxon::Vector SELECTED = Rgb(48.0, 196.0, 98.0);
static const maxon::Vector WHITE = Gray(235.0);

// Below these zooms a node is drawn without texts and controls, and as a plain box with its bar.
static const maxon::Float ZOOM_ROWS = 0.22;
// The smallest text that is still drawn, in pixels, and the size of the texts at 100 %.
static const maxon::Float TEXT_SMALLEST = 6.0;
static const maxon::Float TEXT_ROW = 15.0;
static const maxon::Float TEXT_TITLE = 16.0;
static const maxon::Float WIRE_WIDTH = 6.0;

// A socket's colour (tab and wire). A row's tint is this mixed into the node's grey.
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

// The bar's colour. The mockup has red for inputs and outputs and green for shaders; the others are Blender's.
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
		default: return Rgb(217.0, 88.0, 88.0);
	}
}

// A linear value as a screen shows it: the sRGB curve, for the swatches.
static maxon::Vector Shown(const maxon::Vector& linear)
{
	maxon::Vector shown;
	for (maxon::Int i = 0; i < 3; ++i)
	{
		const maxon::Float value = maxon::Clamp01(linear[i]);
		shown[i] = value <= 0.0031308 ? value * 12.92 : 1.055 * maxon::Pow(value, 1.0 / 2.4) - 0.055;
	}
	return shown;
}

static maxon::String ValueText(const PanelRow& row)
{
	if (row.control == CONTROL::NUMBER)
		return row.whole ? maxon::String::IntToString(maxon::Int(row.number)) : maxon::String::FloatToString(row.number, -1, 3);
	if (row.control == CONTROL::VECTOR)
		return FormatString("@  @  @", maxon::String::FloatToString(row.vector.x, -1, 2), maxon::String::FloatToString(row.vector.y, -1, 2),
			maxon::String::FloatToString(row.vector.z, -1, 2));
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
	const maxon::Vector2d moved(_moveX, _moveY);
	for (maxon::Int i = 0; i < _graph.wires.GetCount(); ++i)
	{
		if (_pull.active && _pull.taken == i)
			continue;
		const PanelWire& wire = _graph.wires[i];
		maxon::Vector2d a = GetSocketPoint(_graph.nodes[wire.from.node], _layouts[wire.from.node], wire.from.row);
		maxon::Vector2d b = GetSocketPoint(_graph.nodes[wire.to.node], _layouts[wire.to.node], wire.to.row);
		if (_moving)
		{
			if (IsSelected(wire.from.node))
				a += moved;
			if (IsSelected(wire.to.node))
				b += moved;
		}
		const WireCurve curve(a, b);
		if (_options.cull && !curve.GetBounds().Touches(view))
			continue;
		const maxon::Bool under = _hover.part == PART::WIRE && _hover.wire == i;
		const maxon::Vector color = Mix(SocketColor(_graph.GetRow(wire.from).socket), WHITE, under ? 0.5 : 0.12);
		PaintWire(curve, color, width);
		++_statistics.wires;
	}
}

// ---- A node ----------------------------------------------------------------------------------------------------------

void GraphCanvas::PaintControl(const PanelNode& node, const NodeLayout& layout, maxon::Int index, maxon::Bool texts)
{
	const PanelRow& row = node.rows[index];
	const WidgetRect box = ToPixels(GetRowRect(node, layout, index));
	const WidgetRect field = ToPixels(GetControlRect(node, layout, index));
	const maxon::Float size = TEXT_ROW * _zoom;
	const cinema::Int32 line = cinema::Int32(maxon::Max(1.0, _zoom));
	const cinema::Int32 margin = cinema::Int32(14.0 * _zoom);
	switch (row.control)
	{
		case CONTROL::NUMBER:
		case CONTROL::VECTOR:
		{
			if (texts)
			{
				WidgetRect right = box;
				right.x2 -= margin;
				right.x1 += cinema::Int32(NODE_WIDTH * 0.45 * _zoom);
				Write(right, ValueText(row), size, TEXTCOLOR::NORMAL, DRAWTEXT_HALIGN_RIGHT);
			}
			break;
		}
		case CONTROL::SWITCH:
		{
			const maxon::Vector color = row.socket == SOCKET::NONE ? Gray(190.0) : SocketColor(SOCKET::SWITCH);
			Outline(field, color, 2 * line);
			if (row.number != 0.0)
			{
				const maxon::Float w = field.GetWidth();
				const maxon::Float h = field.GetHeight();
				const maxon::Vector2d points[3] = { maxon::Vector2d(field.x1 + w * 0.22, field.y1 + h * 0.52), maxon::Vector2d(field.x1 + w * 0.42, field.y1 + h * 0.74),
					maxon::Vector2d(field.x1 + w * 0.78, field.y1 + h * 0.28) };
				DrawSetPen(WHITE);
				DrawPolyLine(maxon::Block<const maxon::Vector2d>(points, 3), false, 2.0 * _zoom);
			}
			break;
		}
		case CONTROL::COLOR:
		{
			FillPixels(field, Shown(row.vector));
			Outline(field, FIELD, line);
			break;
		}
		case CONTROL::OPTION:
		{
			FillPixels(field, FIELD);
			Outline(field, FIELD_EDGE, 1);
			// The arrow at the right.
			const maxon::Float x = maxon::Float(field.x2) - 14.0 * _zoom;
			const maxon::Float y = maxon::Float(field.y1 + field.y2) * 0.5;
			const maxon::Vector2d arrow[3] = { maxon::Vector2d(x - 6.0 * _zoom, y - 3.0 * _zoom), maxon::Vector2d(x + 6.0 * _zoom, y - 3.0 * _zoom), maxon::Vector2d(x, y + 4.0 * _zoom) };
			DrawSetPen(Gray(200.0));
			DrawPolyFill(maxon::Block<const maxon::Vector2d>(arrow, 3), true);
			if (texts)
			{
				WidgetRect left = field;
				left.x1 += cinema::Int32(6.0 * _zoom);
				left.x2 -= cinema::Int32(24.0 * _zoom);
				Write(left, OptionLabel(row), size, TEXTCOLOR::NORMAL, DRAWTEXT_HALIGN_LEFT);
			}
			break;
		}
		case CONTROL::TEXT:
		{
			// A field beside its name, or over the whole width while it is empty.
			const WidgetRect whole = { box.x1 + margin, box.y1, box.x2 - margin / 2, box.y2 };
			FillPixels(whole, FIELD);
			Outline(whole, FIELD_EDGE, 1);
			if (texts)
			{
				WidgetRect inner = whole;
				inner.x1 += cinema::Int32(6.0 * _zoom);
				inner.x2 -= cinema::Int32(6.0 * _zoom);
				Write(inner, row.text.IsPopulated() ? row.text : row.label, size, row.text.IsPopulated() ? TEXTCOLOR::NORMAL : TEXTCOLOR::DIM, DRAWTEXT_HALIGN_LEFT);
			}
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
	const maxon::Bool target = _pull.active && _pull.target == ref;
	const maxon::Bool under = _hover.at == ref && (_hover.part == PART::ROW || _hover.part == PART::TAB || _hover.part == PART::CONTROL);
	// A value applies only while nothing is wired in.
	const maxon::Bool value = row.side != ROWSIDE::OUTPUT && !(row.side == ROWSIDE::INPUT && row.wired);
	const maxon::Bool fielded = row.side == ROWSIDE::SETTING && (row.control == CONTROL::OPTION || row.control == CONTROL::TEXT);

	if (!fielded)
	{
		const maxon::Vector base = row.socket == SOCKET::NONE ? Gray(72.0) : Mix(NODE, color, row.socket == SOCKET::NUMBER ? 0.2 : 0.26);
		const maxon::Vector tint = Mix(base, row.socket == SOCKET::NONE ? WHITE : color, target ? 0.55 : chosen ? 0.4 : under ? 0.16 : 0.0);
		FillPixels(box, tint);
		if (value && row.control == CONTROL::NUMBER && row.slider && row.high > row.low)
		{
			WidgetRect bar = box;
			bar.x2 = box.x1 + cinema::Int32(maxon::Float(box.GetWidth()) * maxon::Clamp01((row.number - row.low) / (row.high - row.low)) + 0.5);
			FillPixels(bar, Mix(tint, Gray(200.0), 0.24));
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
			name.x2 = box.x1 + cinema::Int32(NODE_WIDTH * (row.control == CONTROL::VECTOR ? 0.44 : 0.68) * _zoom);
		Write(name, row.label, TEXT_ROW * _zoom, TEXTCOLOR::NORMAL, row.side == ROWSIDE::OUTPUT ? DRAWTEXT_HALIGN_RIGHT : DRAWTEXT_HALIGN_LEFT);
	}
	// (Where no text shows, a control would be a few pixels.)
	if (value && (texts || !_options.detail || !_options.texts))
		PaintControl(node, layout, index, texts);
	if (chosen || target)
		Outline(box, Mix(row.socket == SOCKET::NONE ? WHITE : color, WHITE, target ? 0.5 : 0.1), cinema::Int32(maxon::Max(1.0, 2.0 * _zoom)));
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
	FillPixels(box, NODE);
	Fill({ node.x, node.y, node.x + NODE_WIDTH, node.y + NODE_BAR }, TagColor(node.tag));

	const maxon::Bool texts = !_options.detail || TEXT_ROW * _zoom >= TEXT_SMALLEST;
	if (!_options.detail || _zoom >= ZOOM_ROWS)
	{
		for (maxon::Int row = 0; row < node.rows.GetCount(); ++row)
		{
			if (layout.shown[row])
				PaintRow(index, row, texts);
		}
		for (maxon::Int section = 0; section < node.sections.GetCount(); ++section)
			PaintSection(index, section, texts);
	}
	if (texts)
	{
		WidgetRect title = ToPixels({ node.x, node.y - NODE_TITLE, node.x + NODE_WIDTH, node.y - 4.0 });
		Write(title, node.title, TEXT_TITLE * _zoom, TEXTCOLOR::TITLE, DRAWTEXT_HALIGN_LEFT);
	}
	if (selected)
		Outline(box, SELECTED, 2);
	else if (_hover.part != PART::BOARD && _hover.part != PART::WIRE && _hover.at.node == index)
		Outline(box, Gray(110.0), 1);
	++_statistics.nodes;
}

void GraphCanvas::PaintButtons(maxon::Int node)
{
	for (maxon::Int button = 0; button < 2; ++button)
	{
		const WidgetRect box = GetButtonRect(node, button);
		const maxon::Bool under = _hover.at.node == node && _hover.part == (button ? PART::SIZE : PART::SOLO);
		FillPixels(box, under ? Gray(70.0) : Gray(38.0));
		Outline(box, Gray(95.0), 1);
		const maxon::Vector2d middle(maxon::Float(box.x1 + box.x2) * 0.5, maxon::Float(box.y1 + box.y2) * 0.5);
		if (button)
		{
			for (cinema::Int32 line = -1; line <= 1; ++line)
				FillPixels({ box.x1 + 7, cinema::Int32(middle.y) + line * 4 - 1, box.x2 - 7, cinema::Int32(middle.y) + line * 4 + 1 }, WHITE);
		}
		else
		{
			DrawSetPen(Gray(170.0));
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
	const maxon::Vector2d end = landed ? GetSocketPoint(_graph.nodes[_pull.target.node], _layouts[_pull.target.node], _pull.target.row) : _pull.end;
	for (const RowRef& from : _pull.from)
	{
		const PanelRow& row = _graph.GetRow(from);
		const maxon::Vector2d start = GetSocketPoint(_graph.nodes[from.node], _layouts[from.node], from.row);
		const maxon::Vector color = Mix(SocketColor(row.socket), WHITE, landed ? 0.4 : 0.12);
		PaintWire(row.side == ROWSIDE::OUTPUT ? WireCurve(start, end) : WireCurve(end, start), color, maxon::Max(WIRE_WIDTH * _zoom, 1.5));
	}
	if (!landed)
		return;
	// The target's name beside it, at one size whatever the zoom, kept inside the window.
	const PanelRow& target = _graph.GetRow(_pull.target);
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
		if (_moving && IsSelected(i))
			rect = { rect.x1 + _moveX, rect.y1 + _moveY, rect.x2 + _moveX, rect.y2 + _moveY };
		FillPixels(place(rect), IsSelected(i) ? SELECTED : Mix(TagColor(_graph.nodes[i].tag), Gray(60.0), 0.45));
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
	DrawEllipseLine(middle, maxon::Vector2d(11.0, 11.0), 1.5);
	Write({ 42, 10, GetWidth(), 38 }, _graph.name, 17.0, TEXTCOLOR::NORMAL, DRAWTEXT_HALIGN_LEFT);
}

void GraphCanvas::DrawMsg(cinema::Int32 x1, cinema::Int32 y1, cinema::Int32 x2, cinema::Int32 y2, const cinema::BaseContainer& msg)
{
	const maxon::TimeValue started = maxon::TimeValue::GetTime();
	const maxon::Int pictures = _statistics.pictures + 1;
	_statistics = PaintStatistics();
	_statistics.pictures = pictures;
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
			const maxon::Bool moved = _moving && pass == 1;
			if (moved)
				rect = { rect.x1 + _moveX, rect.y1 + _moveY, rect.x2 + _moveX, rect.y2 + _moveY };
			rect.y1 -= NODE_TITLE;
			if (_options.cull && !rect.Touches(view))
				continue;
			// A node in a drag is drawn where it is, with the view moved for it.
			_panX = panX + (moved ? _moveX * _zoom : 0.0);
			_panY = panY + (moved ? _moveY * _zoom : 0.0);
			PaintNode(i);
			_panX = panX;
			_panY = panY;
		}
	}
	if (!_dragging)
	{
		for (const maxon::Int node : _selected)
			PaintButtons(node);
		if (_hover.part != PART::BOARD && _hover.part != PART::WIRE && _hover.at.node != NOTOK && !IsSelected(_hover.at.node))
			PaintButtons(_hover.at.node);
	}
	PaintPull();
	if (_banding)
		Outline(ToPixels(_band), Gray(200.0), 1);
	PaintHeader();
	PaintMinimap();
	_statistics.milliseconds = (maxon::TimeValue::GetTime() - started).GetMilliseconds();
}

} // namespace cyclesrender
