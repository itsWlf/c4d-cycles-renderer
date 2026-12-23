// SPDX-License-Identifier: Apache-2.0
// The Imager's effects the plugin builds of several of Blender's compositor nodes (imager_built.h).

#include "c4d.h"

#include "../materials/node_graph.h"
#include "imager_built.h"

namespace cyclesrender
{

// The value of the setting @p identifier of @p effect, or nullptr when the table has no such setting.
static const ImagerChain::Value* Find(const ImagerEffect& effect, const ImagerChain::Value* values, const maxon::Char* identifier,
	const ImagerSetting** setting = nullptr)
{
	for (maxon::Int32 i = 0; i < effect.settingCount; ++i)
	{
		if (maxon::String(effect.settings[i].identifier) == maxon::String(identifier))
		{
			if (setting)
				*setting = &effect.settings[i];
			return &values[i];
		}
	}
	return nullptr;
}

static maxon::Float64 Number(const ImagerEffect& effect, const ImagerChain::Value* values, const maxon::Char* identifier, maxon::Float64 fallback)
{
	const ImagerChain::Value* const value = Find(effect, values, identifier);
	return value ? value->number[0] : fallback;
}

static cinema::Vector Colour(const ImagerEffect& effect, const ImagerChain::Value* values, const maxon::Char* identifier, const cinema::Vector& fallback)
{
	const ImagerChain::Value* const value = Find(effect, values, identifier);
	return value ? cinema::Vector(value->number[0], value->number[1], value->number[2]) : fallback;
}

// Blender's name of the option chosen for a menu setting, or @p fallback.
static maxon::String Option(const ImagerEffect& effect, const ImagerChain::Value* values, const maxon::Char* identifier, const maxon::String& fallback)
{
	const ImagerSetting* setting = nullptr;
	const ImagerChain::Value* const value = Find(effect, values, identifier, &setting);
	return value ? GetImagerOption(*setting, value->option) : fallback;
}

// A Math node of @p operation fed by @p a (and @p b, or the number @p second).
static maxon::Result<NodeOutput> Math(NodeGraph& graph, const maxon::Char* operation, const NodeOutput& a, maxon::Float64 second,
	const NodeOutput& b = NodeOutput())
{
	iferr_scope;
	const maxon::Int node = graph.Add("ShaderNodeMath") iferr_return;
	graph.SetProperty(node, "operation", maxon::String(operation));
	graph.Link(a, node, "Value") iferr_return;
	if (b.IsValid())
	{
		graph.Link(b, node, "Value_001") iferr_return;
	}
	else
	{
		graph.SetInput(node, "Value_001", second);
	}
	return NodeOutput{ node, "Value"_s };
}

// The Filter node of @p type on @p input: per channel the size of the change across a pixel.
static maxon::Result<NodeOutput> Filter(NodeGraph& graph, const maxon::String& type, const NodeOutput& input)
{
	iferr_scope;
	const maxon::Int node = graph.Add("CompositorNodeFilter") iferr_return;
	graph.SetInputJson(node, "Type", JsonQuoted(type));
	graph.SetInput(node, "Fac", 1.0);
	graph.Link(input, node, "Image") iferr_return;
	return NodeOutput{ node, "Image"_s };
}

//----------------------------------------------------------------------------------------
// "Edges": lines where the depth, the normals or the picture change, in a colour over the picture.
//
// Each source becomes a number that is 1 at a change of a known size: an edge filter (Sobel and its kin
// give 4 s across a step of s) of the depth's logarithm (a step of 10 % in distance, whatever the
// distance: so a far edge counts as a near one), of the normals (a crease of 30 degrees: the normals
// differ by 2 sin 15 degrees), or of the logarithm of the picture's brightness (a step of 25 %). The
// largest of them, through a ramp from 0.75 to 1.25 times the threshold (the lines' edges anti-aliased),
// widened by Width pixels, mixed in by Strength. Measured: docs/reference/blender.md, "Edges". The units
// below are Sobel's; the other filters weigh a step otherwise, so the same threshold draws more lines or
// fewer with them (their weights were not measured).
//----------------------------------------------------------------------------------------
static const maxon::Float64 EDGE_DEPTH_UNIT = 4.0 * 0.0953;		// 4 ln(1.1)
static const maxon::Float64 EDGE_NORMAL_UNIT = 4.0 * 0.5176;	// 4 * 2 sin(15 degrees)
static const maxon::Float64 EDGE_PICTURE_UNIT = 4.0 * 0.2231;	// 4 ln(1.25)
static const maxon::Float64 EDGE_DARKEST = 0.01;							// added to the brightness before its logarithm (black has none)
static const maxon::Float64 EULER = 2.718281828459045;

static maxon::Result<NodeOutput> BuildEdges(ImagerBuildContext& context, const ImagerEffect& effect, const ImagerChain::Value* values,
	const maxon::String& layerName, const NodeOutput& picture)
{
	iferr_scope;
	NodeGraph& graph = context.graph;
	maxon::String source = Option(effect, values, "Source", "Depth and Normal"_s);
	const maxon::String filter = Option(effect, values, "Filter", "Sobel"_s);
	if (source != "Picture"_s && context.target.viewport && !context.target.eevee)
	{
		// Measured (docs/reference/blender.md, "Edges"): Blender's viewport hands its compositor no passes of Cycles,
		// only the picture. So the IPR with Cycles draws the picture's edges; final frames and Eevee use the passes.
		context.writer.Warn(FormatString("Imager: the layer \"@\" draws the edges of the picture in the IPR with Cycles, not of the @ (Blender's "
			"viewport gives Cycles' compositor no passes); final frames and Eevee use them.", layerName, source == "Depth"_s ? "depth"_s :
			source == "Normal"_s ? "normals"_s : "depth and normals"_s));
		source = "Picture"_s;
	}
	const maxon::Bool depth = source == "Depth"_s || source == "Depth and Normal"_s;
	const maxon::Bool normal = source == "Normal"_s || source == "Depth and Normal"_s;

	NodeOutput edge;
	if (depth)
	{
		if (!context.passes.Contains("use_pass_z"_s))
		{
			context.passes.Append("use_pass_z"_s) iferr_return;
		}
		const NodeOutput logarithm = Math(graph, "LOGARITHM", { context.render, "Depth"_s }, EULER) iferr_return;
		const NodeOutput filtered = Filter(graph, filter, logarithm) iferr_return;
		edge = Math(graph, "MULTIPLY", filtered, 1.0 / EDGE_DEPTH_UNIT) iferr_return;
	}
	if (normal)
	{
		if (!context.passes.Contains("use_pass_normal"_s))
		{
			context.passes.Append("use_pass_normal"_s) iferr_return;
		}
		const NodeOutput filtered = Filter(graph, filter, { context.render, "Normal"_s }) iferr_return;
		const maxon::Int length = graph.Add("ShaderNodeVectorMath") iferr_return;
		graph.SetProperty(length, "operation", "LENGTH"_s);
		graph.Link(filtered, length, "Vector") iferr_return;
		const NodeOutput scaled = Math(graph, "MULTIPLY", { length, "Value"_s }, 1.0 / EDGE_NORMAL_UNIT) iferr_return;
		if (edge.IsValid())
		{
			edge = Math(graph, "MAXIMUM", edge, 0.0, scaled) iferr_return;
		}
		else
		{
			edge = scaled;
		}
	}
	if (!depth && !normal)
	{
		const maxon::Int bw = graph.Add("CompositorNodeRGBToBW") iferr_return;
		graph.Link(picture, bw, "Image") iferr_return;
		const NodeOutput lifted = Math(graph, "ADD", { bw, "Val"_s }, EDGE_DARKEST) iferr_return;
		const NodeOutput logarithm = Math(graph, "LOGARITHM", lifted, EULER) iferr_return;
		const NodeOutput filtered = Filter(graph, filter, logarithm) iferr_return;
		edge = Math(graph, "MULTIPLY", filtered, 1.0 / EDGE_PICTURE_UNIT) iferr_return;
	}

	const maxon::Float64 threshold = maxon::Max(Number(effect, values, "Threshold", 1.0), 1e-4);
	const maxon::Int ramp = graph.Add("ShaderNodeMapRange") iferr_return;
	graph.Link(edge, ramp, "Value") iferr_return;
	graph.SetInput(ramp, "From Min", threshold * 0.75);
	graph.SetInput(ramp, "From Max", threshold * 1.25);
	graph.SetInput(ramp, "To Min", 0.0);
	graph.SetInput(ramp, "To Max", 1.0);
	graph.SetProperty(ramp, "clamp", true);

	const maxon::Int widen = graph.Add("CompositorNodeDilateErode") iferr_return;
	graph.SetInputJson(widen, "Type", "\"Steps\""_s);
	graph.SetInputJson(widen, "Size", maxon::String::IntToString(maxon::Int64(maxon::Max(Number(effect, values, "Width", 0.0), 0.0) + 0.5)));
	graph.Link({ ramp, "Result"_s }, widen, "Mask") iferr_return;
	const NodeOutput factor = Math(graph, "MULTIPLY", { widen, "Mask"_s }, maxon::Clamp01(Number(effect, values, "Strength", 1.0))) iferr_return;

	const maxon::Int mix = graph.Add("ShaderNodeMix") iferr_return;
	graph.SetProperty(mix, "data_type", "RGBA"_s);
	graph.SetProperty(mix, "blend_type", "MIX"_s);
	graph.Link(factor, mix, "Factor_Float") iferr_return;
	graph.Link(picture, mix, "A_Color") iferr_return;
	graph.SetInput(mix, "B_Color", context.colors.Input(Colour(effect, values, "Color", cinema::Vector(0.0))));
	return NodeOutput{ mix, "Result_Color"_s };
}

// A Mix node of colours with @p blend: @p a, and @p b (or the colour @p colour), by @p factor.
static maxon::Result<maxon::Int> MixColours(NodeGraph& graph, const maxon::Char* blend, const NodeOutput& a, const NodeOutput& b, const cinema::Vector& colour,
	maxon::Float64 factor)
{
	iferr_scope;
	const maxon::Int mix = graph.Add("ShaderNodeMix") iferr_return;
	graph.SetProperty(mix, "data_type", "RGBA"_s);
	graph.SetProperty(mix, "blend_type", maxon::String(blend));
	graph.SetInput(mix, "Factor_Float", factor);
	graph.Link(a, mix, "A_Color") iferr_return;
	if (b.IsValid())
	{
		graph.Link(b, mix, "B_Color") iferr_return;
	}
	else
	{
		graph.SetInput(mix, "B_Color", colour);
	}
	return mix;
}

// Redshift's weights for a luminance (measured: Rec.709's, on the render-space values; docs/reference/c4d-sdk.md).
static const maxon::Float64 LUMINANCE[3] = { 0.2126, 0.7152, 0.0722 };

// The luminance of the channels of @p separated (a Separate Color node in RGB) with the weights @p weights (LUMINANCE, or
// the working space's).
static maxon::Result<NodeOutput> Luminance(NodeGraph& graph, maxon::Int separated, const maxon::Float64 (&weights)[3] = LUMINANCE)
{
	iferr_scope;
	const maxon::Char* const channels[3] = { "Red", "Green", "Blue" };
	NodeOutput sum = Math(graph, "MULTIPLY", { separated, "Red"_s }, weights[0]) iferr_return;
	for (maxon::Int i = 1; i < 3; ++i)
	{
		const maxon::Int node = graph.Add("ShaderNodeMath") iferr_return;
		graph.SetProperty(node, "operation", "MULTIPLY_ADD"_s);
		graph.Link({ separated, maxon::String(channels[i]) }, node, "Value") iferr_return;
		graph.SetInput(node, "Value_001", weights[i]);
		graph.Link(sum, node, "Value_002") iferr_return;
		sum = { node, "Value"_s };
	}
	return sum;
}

// The saturation of @p picture by @p gain around its luminance L (with @p weights): every channel L + (c - L) gain, at
// least 0. Made whatever the gain (at 1 it changes nothing but negative channels), so another gain is a value.
static maxon::Result<NodeOutput> Saturate(NodeGraph& graph, const NodeOutput& picture, maxon::Float64 gain, const maxon::Float64 (&weights)[3] = LUMINANCE)
{
	iferr_scope;
	const maxon::Int separate = graph.Add("CompositorNodeSeparateColor") iferr_return;
	graph.Link(picture, separate, "Image") iferr_return;
	const NodeOutput luminance = Luminance(graph, separate, weights) iferr_return;
	const NodeOutput grey = Math(graph, "MULTIPLY", luminance, 1.0 - gain) iferr_return;
	const maxon::Int combine = graph.Add("CompositorNodeCombineColor") iferr_return;
	const maxon::Char* const channels[3] = { "Red", "Green", "Blue" };
	for (maxon::Int i = 0; i < 3; ++i)
	{
		const maxon::Int channel = graph.Add("ShaderNodeMath") iferr_return;
		graph.SetProperty(channel, "operation", "MULTIPLY_ADD"_s);
		graph.Link({ separate, maxon::String(channels[i]) }, channel, "Value") iferr_return;
		graph.SetInput(channel, "Value_001", gain);
		graph.Link(grey, channel, "Value_002") iferr_return;
		const NodeOutput positive = Math(graph, "MAXIMUM", { channel, "Value"_s }, 0.0) iferr_return;
		graph.Link(positive, combine, channels[i]) iferr_return;
	}
	graph.Link({ separate, "Alpha"_s }, combine, "Alpha") iferr_return;
	return NodeOutput{ combine, "Image"_s };
}

//----------------------------------------------------------------------------------------
// "Tone Mapping": Redshift's camera tone mapping, measured exact in Redshift 2027.0 (an OCIO document, 17 grey values
// from 0.01 to 16 at four Highlights, coloured with and without Desaturate Highlights): y = H x + (1 - H) x / (1 + x),
// per channel with Desaturate Highlights, else the colour times y(L) / L of its luminance L. Then the saturation s:
// every channel L' + (c - L') (1 + s), at least 0, L' the luminance after the compression. Below 0 (a layer that sharpens
// makes such pixels) the curve goes on as its tangent: 1 + x is held at 1, or it would turn bright below x = -1.
//----------------------------------------------------------------------------------------
static maxon::Result<NodeOutput> BuildToneMapping(ImagerBuildContext& context, const ImagerEffect& effect, const ImagerChain::Value* values,
	const NodeOutput& picture)
{
	iferr_scope;
	NodeGraph& graph = context.graph;
	const maxon::Float64 highlights = maxon::Clamp01(Number(effect, values, "Highlights", 0.2));
	const maxon::Bool perChannel = Number(effect, values, "Desaturate Highlights", 1.0) != 0.0;
	const maxon::Float64 saturation = maxon::ClampValue(Number(effect, values, "Saturation", 0.0), -1.0, 1.0);

	NodeOutput compressed;
	if (perChannel)
	{
		// ("Lighten" with black: the larger of each channel and 0.)
		const maxon::Int positive = MixColours(graph, "LIGHTEN", picture, NodeOutput(), cinema::Vector(0.0), 1.0) iferr_return;
		const maxon::Int plusOne = MixColours(graph, "ADD", { positive, "Result_Color"_s }, NodeOutput(), cinema::Vector(1.0), 1.0) iferr_return;
		const maxon::Int ratio = MixColours(graph, "DIVIDE", picture, { plusOne, "Result_Color"_s }, cinema::Vector(), 1.0) iferr_return;
		const maxon::Int kept = MixColours(graph, "MIX", { ratio, "Result_Color"_s }, picture, cinema::Vector(), highlights) iferr_return;
		compressed = { kept, "Result_Color"_s };
	}
	else
	{
		// The factor y(L) / L = H + (1 - H) / (1 + L), on the whole colour.
		const maxon::Int separate = graph.Add("CompositorNodeSeparateColor") iferr_return;
		graph.Link(picture, separate, "Image") iferr_return;
		const NodeOutput luminance = Luminance(graph, separate) iferr_return;
		const NodeOutput positive = Math(graph, "MAXIMUM", luminance, 0.0) iferr_return;
		const NodeOutput onePlus = Math(graph, "ADD", positive, 1.0) iferr_return;
		const maxon::Int share = graph.Add("ShaderNodeMath") iferr_return;
		graph.SetProperty(share, "operation", "DIVIDE"_s);
		graph.SetInput(share, "Value", 1.0 - highlights);
		graph.Link(onePlus, share, "Value_001") iferr_return;
		const NodeOutput factor = Math(graph, "ADD", { share, "Value"_s }, highlights) iferr_return;
		const maxon::Int scaled = MixColours(graph, "MULTIPLY", picture, factor, cinema::Vector(), 1.0) iferr_return;
		compressed = { scaled, "Result_Color"_s };
	}

	// The saturation, around the luminance of the compressed colour (there at 0 too: another value is never another tree).
	return Saturate(graph, compressed, 1.0 + saturation);
}

//----------------------------------------------------------------------------------------
// "White Balance": Redshift's camera White Point, measured exact: every channel divided by the white point's, the
// result scaled so that grey keeps its brightness (the Rec.709 luminance of 1 / white point becomes 1).
//----------------------------------------------------------------------------------------
static maxon::Result<NodeOutput> BuildWhiteBalance(ImagerBuildContext& context, const ImagerEffect& effect, const ImagerChain::Value* values,
	const NodeOutput& picture)
{
	iferr_scope;
	// A colour as Cinema 4D's renderers take it (decoded in a Basic document, as Redshift decodes its white point there,
	// measured), in the space the picture is in here.
	cinema::Vector white = context.colors.Input(Colour(effect, values, "White Point", cinema::Vector(1.0)));
	if (context.acescg)
		white = Rec709ToAcescg(white);
	cinema::Vector inverse(1.0 / maxon::Max(white.x, 1e-4), 1.0 / maxon::Max(white.y, 1e-4), 1.0 / maxon::Max(white.z, 1e-4));
	const maxon::Float64 luminance = LUMINANCE[0] * inverse.x + LUMINANCE[1] * inverse.y + LUMINANCE[2] * inverse.z;
	inverse /= luminance;
	const maxon::Int mix = MixColours(context.graph, "MULTIPLY", picture, NodeOutput(), inverse, 1.0) iferr_return;
	return NodeOutput{ mix, "Result_Color"_s };
}

//----------------------------------------------------------------------------------------
// "Lens Vignetting": every pixel times cos(theta)^Strength, theta the angle of its ray to the camera's axis, which is
// Redshift's camera Vignetting measured exact (four focal lengths, square, landscape and portrait pictures, to 0.001:
// docs/reference/c4d-sdk.md). tan(theta) is the pixel's distance from the centre over half the longer side (Blender's
// Uniform coordinates, pixel centres) times tan(Field of View / 2); cos^n = (1 + tan^2)^(-n / 2).
//----------------------------------------------------------------------------------------
static maxon::Result<NodeOutput> BuildLensVignetting(ImagerBuildContext& context, const ImagerEffect& effect, const ImagerChain::Value* values,
	const NodeOutput& picture)
{
	iferr_scope;
	NodeGraph& graph = context.graph;
	const maxon::Float64 strength = maxon::Max(Number(effect, values, "Strength", 4.0), 0.0);
	const maxon::Float64 view = maxon::ClampValue(Number(effect, values, "Field of View", 0.9273), 0.0175, 3.124);
	const maxon::Int coordinates = graph.Add("CompositorNodeImageCoordinates") iferr_return;
	graph.Link(picture, coordinates, "Image") iferr_return;
	const maxon::Int length = graph.Add("ShaderNodeVectorMath") iferr_return;
	graph.SetProperty(length, "operation", "LENGTH"_s);
	graph.Link({ coordinates, "Uniform"_s }, length, "Vector") iferr_return;
	const NodeOutput tangent = Math(graph, "MULTIPLY", { length, "Value"_s }, maxon::Tan(view * 0.5)) iferr_return;
	const NodeOutput squared = Math(graph, "MULTIPLY", tangent, 0.0, tangent) iferr_return;
	const NodeOutput onePlus = Math(graph, "ADD", squared, 1.0) iferr_return;
	const NodeOutput factor = Math(graph, "POWER", onePlus, -0.5 * strength) iferr_return;
	const maxon::Int mix = MixColours(graph, "MULTIPLY", picture, factor, cinema::Vector(), 1.0) iferr_return;
	return NodeOutput{ mix, "Result_Color"_s };
}

//----------------------------------------------------------------------------------------
// "Lens Glare", and "Lens Bloom" (0.5.0), which is it with the type Bloom and a Quality to choose: Blender's Glare node at its full Strength, and of what it adds Intensity times (a Mix whose factor
// may pass 1: the picture plus Intensity times the glare's difference to it). With "Linear" (0.4.0) the node works on the
// picture times LINEAR_SCALE (its threshold too) and its result is divided by it again: Blender's bloom weights each pixel of
// its first step down by 1 / (1 + its brightness), which then stays within 1 % of 1 up to a brightness of 100 (measured: a disc
// of 20 at a radius of 8 pixels bloomed 2.1 times as much against a spot of 50 at 2 pixels as Octane's does, without it).
// The two factors are there off too (1), so that the switch is a value and never another tree.
//
// Size of a bloom: Blender halves the picture int(log2(shorter side x Size)) times, so its bloom only changes where Size passes a
// power of two of the picture (at 1080 lines nothing changes from 0.48 to 0.94). Two Glare nodes at the halves on either side of
// Size, mixed by where it lies between them, make it even: nothing at 1, 0.5, 0.25 ... is another picture than Blender's.
//
// Size of streaks and of a simple star, for which Blender has no input: how long their rays are, 0.5 as Iterations and Fade give
// them, with Blender's one node (so a layer saved before renders as it did). GetStreakPasses() and GetStarPasses() say how.
//
// Smoothness: Blender's knee reaches Smoothness x Threshold to either side of the threshold, and the light it lets through grows
// with its square, so most of the slider does next to nothing. Above SMOOTHNESS_KEPT, the default, the knee is widened so that
// equal steps of the slider let equal amounts of light through; up to there, and at 1, it is Blender's.
//----------------------------------------------------------------------------------------
static const maxon::Float64 LINEAR_SCALE = 1e-4;
static const maxon::Float64 SMOOTHNESS_KEPT = 0.1;
// Halvings of Size below which a bloom has no reach at any picture size.
static const maxon::Float64 SIZE_HALVINGS = 16.0;

static maxon::Float64 KneeOfSmoothness(maxon::Float64 smoothness)
{
	const maxon::Float64 value = maxon::Clamp01(smoothness);
	const maxon::Float64 kept = SMOOTHNESS_KEPT * SMOOTHNESS_KEPT;
	return value <= SMOOTHNESS_KEPT ? value : maxon::Sqrt(kept + (1.0 - kept) * (value - SMOOTHNESS_KEPT) / (1.0 - SMOOTHNESS_KEPT));
}

// What one Glare node of the two a Size can take is given.
struct GlarePass
{
	maxon::Float64 size = 0.5;
	maxon::Float64 fade = 0.9;
	maxon::Int32 iterations = 3;
	maxon::String quality;
	maxon::Float64 gain = 1.0;	///< times what the node adds
};

// The two nodes and how much of the second one: none at 0, which then is not made.
struct GlarePasses
{
	GlarePass first;
	GlarePass second;
	maxon::Float64 share = 0.0;
};

// The Glare node's own limits (get_number_of_iterations(), get_fade() of node_composite_glare.cc, 5.0 to 5.3).
static const maxon::Int32 GLARE_ITERATIONS_LEAST = 2;
static const maxon::Int32 GLARE_ITERATIONS_MOST = 5;
static const maxon::Float64 GLARE_FADE_LEAST = 0.75;

// A streak's light falls by Fade from pixel to pixel and ends after 4^Iterations pixels (the filter of node_composite_glare.cc,
// measured). A length k times as long is therefore Fade^(1 / k) and one iteration more for k = 4: at Size 1 both, at Size 0 one
// iteration less and Fade^4, no lower than Blender takes; between, k goes by equal ratios for equal steps of Size, and the end of
// the streak by a mix of the two iterations. Blender weakens a streak by its iterations, 1 / (2^i (6 - i)): the gain of the second
// node takes that back, so that Size changes the length and not the brightness beside the light.
static GlarePasses GetStreakPasses(const GlarePass& given, maxon::Float64 size)
{
	GlarePasses passes;
	passes.first = given;
	const maxon::Float64 way = 2.0 * size - 1.0;
	if (way == 0.0)
		return passes;
	maxon::Float64 longest = 4.0;
	if (way < 0.0 && given.fade < 1.0)
		longest = maxon::ClampValue(maxon::Ln(GLARE_FADE_LEAST) / maxon::Ln(given.fade), 1.0, 4.0);
	passes.first.fade = maxon::Pow(given.fade, 1.0 / maxon::Pow(longest, way));
	passes.second = passes.first;
	passes.second.iterations += way > 0.0 ? 1 : -1;
	if (passes.second.iterations < GLARE_ITERATIONS_LEAST || passes.second.iterations > GLARE_ITERATIONS_MOST)
		return passes;
	const auto weakened = [](maxon::Int32 iterations) { return maxon::Pow(2.0, maxon::Float64(iterations)) * maxon::Float64(6 - iterations); };
	passes.second.gain = weakened(passes.second.iterations) / weakened(given.iterations);
	passes.share = maxon::Abs(way);
	return passes;
}

// A simple star's rays hardly follow Fade; they grow with the iterations (measured: to 9, 16, 24 and 33 pixels at 2 to 5), and
// beyond 5 by calculating it on a picture of half the size (to twice that). Size goes along that row of stars from the one
// Iterations gives, up to its end at 1 and down to 2 iterations at 0, mixed between two neighbours.
static const maxon::Float64 STAR_SHARE_RATE = 4.0;

static GlarePasses GetStarPasses(const GlarePass& given, maxon::Float64 size)
{
	GlarePasses passes;
	passes.first = given;
	const maxon::Float64 way = 2.0 * size - 1.0;
	const maxon::Int32 up = GLARE_ITERATIONS_MOST - given.iterations + 1;
	const maxon::Int32 down = given.iterations - GLARE_ITERATIONS_LEAST;
	const auto along = [&given](maxon::Int32 steps)
	{
		GlarePass pass = given;
		pass.iterations = maxon::Min(given.iterations + steps, GLARE_ITERATIONS_MOST);
		if (given.iterations + steps > GLARE_ITERATIONS_MOST)
			pass.quality = "Medium"_s;
		return pass;
	};
	const maxon::Float64 place = way > 0.0 ? way * up : way * down;
	const maxon::Float64 whole = maxon::Floor(place);
	passes.first = along(maxon::Int32(whole));
	// The longer star shows at its full length with a small share already: its share grows by equal ratios.
	passes.share = (maxon::Exp(STAR_SHARE_RATE * (place - whole)) - 1.0) / (maxon::Exp(STAR_SHARE_RATE) - 1.0);
	if (passes.share > 0.0)
		passes.second = along(maxon::Int32(whole) + 1);
	return passes;
}

// Bloom: see "Size of a bloom" above.
static GlarePasses GetBloomPasses(const GlarePass& given, maxon::Float64 size)
{
	GlarePasses passes;
	const maxon::Float64 halvings = size > 0.0 ? maxon::Min(-maxon::Log2(size), SIZE_HALVINGS) : SIZE_HALVINGS;
	const maxon::Float64 whole = maxon::Floor(halvings);
	passes.first = given;
	passes.first.size = maxon::Pow(2.0, -whole);
	passes.second = given;
	passes.second.size = maxon::Pow(2.0, -whole - 1.0);
	passes.share = halvings - whole;
	return passes;
}

static maxon::Result<NodeOutput> BuildLensGlare(ImagerBuildContext& context, const ImagerEffect& effect, const ImagerChain::Value* values,
	const NodeOutput& picture)
{
	iferr_scope;
	NodeGraph& graph = context.graph;
	const maxon::Float64 scale = Number(effect, values, "Linear", 0.0) != 0.0 ? LINEAR_SCALE : 1.0;
	const maxon::Int down = MixColours(graph, "MULTIPLY", picture, NodeOutput(), cinema::Vector(scale), 1.0) iferr_return;
	const maxon::String type = Option(effect, values, "Type", "Bloom"_s);
	auto addGlare = [&](const GlarePass& pass) -> maxon::Result<NodeOutput>
	{
		iferr_scope;
		const maxon::Int glare = graph.Add("CompositorNodeGlare") iferr_return;
		graph.SetInputJson(glare, "Type", JsonQuoted(type));
		// (A setting an effect does not have is at its fallback here: Lens Glare has no Quality and calculates at High, Lens Bloom no Type.)
		graph.SetInputJson(glare, "Quality", JsonQuoted(pass.quality));
		graph.SetInput(glare, "Highlights Threshold", maxon::Max(Number(effect, values, "Threshold", 1.0), 0.0) * scale);
		graph.SetInput(glare, "Highlights Smoothness", KneeOfSmoothness(Number(effect, values, "Smoothness", 0.1)));
		graph.SetInput(glare, "Strength", 1.0);
		graph.SetInput(glare, "Size", pass.size);
		graph.SetInput(glare, "Saturation", maxon::Clamp01(Number(effect, values, "Saturation", 1.0)));
		graph.SetInput(glare, "Tint", context.colors.Input(Colour(effect, values, "Tint", cinema::Vector(1.0))));
		// (Held to the ranges of tags/imager_effects_table.h, the node's own: Redshift's count and a value set by a script come as they are.)
		graph.SetInputJson(glare, "Streaks", maxon::String::IntToString(maxon::Int64(maxon::ClampValue(Number(effect, values, "Streaks", 4.0), 1.0, 16.0))));
		graph.SetInput(glare, "Streaks Angle", Number(effect, values, "Streaks Angle", 0.0));
		graph.SetInputJson(glare, "Iterations", maxon::String::IntToString(maxon::Int64(pass.iterations)));
		graph.SetInput(glare, "Fade", pass.fade);
		graph.SetInput(glare, "Color Modulation", maxon::Clamp01(Number(effect, values, "Color Modulation", 0.25)));
		graph.SetInputJson(glare, "Diagonal Star", Number(effect, values, "Diagonal", 1.0) != 0.0 ? "true"_s : "false"_s);
		graph.Link({ down, "Result_Color"_s }, glare, "Image") iferr_return;
		if (pass.gain == 1.0)
			return NodeOutput{ glare, "Image"_s };
		const maxon::Int gained = MixColours(graph, "MIX", { down, "Result_Color"_s }, { glare, "Image"_s }, cinema::Vector(), pass.gain) iferr_return;
		graph.SetProperty(gained, "clamp_factor", false);
		return NodeOutput{ gained, "Result_Color"_s };
	};

	const maxon::Float64 size = maxon::Clamp01(Number(effect, values, "Size", 0.5));
	GlarePass given;
	given.size = size;
	given.fade = maxon::ClampValue(Number(effect, values, "Fade", 0.9), GLARE_FADE_LEAST, 1.0);
	given.iterations = maxon::Int32(maxon::ClampValue(Number(effect, values, "Iterations", 3.0), maxon::Float64(GLARE_ITERATIONS_LEAST), maxon::Float64(GLARE_ITERATIONS_MOST)));
	given.quality = Option(effect, values, "Quality", "High"_s);
	GlarePasses passes;
	passes.first = given;
	if (type == "Bloom"_s)
		passes = GetBloomPasses(given, size);
	else if (type == "Streaks"_s)
		passes = GetStreakPasses(given, size);
	else if (type == "Simple Star"_s)
		passes = GetStarPasses(given, size);
	NodeOutput glared = addGlare(passes.first) iferr_return;
	if (passes.share > 0.0)
	{
		const NodeOutput second = addGlare(passes.second) iferr_return;
		const maxon::Int between = MixColours(graph, "MIX", glared, second, cinema::Vector(), passes.share) iferr_return;
		glared = NodeOutput{ between, "Result_Color"_s };
	}
	const maxon::Int up = MixColours(graph, "MULTIPLY", glared, NodeOutput(), cinema::Vector(1.0 / scale), 1.0) iferr_return;
	const maxon::Int mix = MixColours(graph, "MIX", picture, { up, "Result_Color"_s }, cinema::Vector(), maxon::Max(Number(effect, values, "Intensity", 1.0), 0.0)) iferr_return;
	graph.SetProperty(mix, "clamp_factor", false);
	return NodeOutput{ mix, "Result_Color"_s };
}

//----------------------------------------------------------------------------------------
// "Lens Chromatic Aberration" (0.4.0): Blender's Lens Distortion (Radial) with the Dispersion d and a Distortion of -d / 4.
// The node distorts its red, green and blue by 4 x Distortion + d, 4 x Distortion, 4 x Distortion - d (each channel a spread
// between its neighbours' distortions), and zooms by 1 / (1 + the largest over 4): so the picture is not zoomed, its middle
// stays, and the channels are magnified towards the edges, red a third of green's way, blue about five thirds of it (measured
// on an edge 112 pixels from the middle at a dispersion of 0.3: 1.31, 4.03 and 7.44 pixels). With "Red Outside" red and blue
// are swapped around the node, so that red parts outward as in OctaneRender's chromatic aberration (measured:
// docs/reference/c4d-sdk.md). The swap is a Mix by 0 or 1, so that the switch is a value and never another tree. Measured:
// docs/reference/blender.md.
//----------------------------------------------------------------------------------------
static maxon::Result<NodeOutput> SwapRedBlue(NodeGraph& graph, const NodeOutput& picture, maxon::Float64 swap)
{
	iferr_scope;
	const maxon::Int separate = graph.Add("CompositorNodeSeparateColor") iferr_return;
	graph.Link(picture, separate, "Image") iferr_return;
	const maxon::Int combine = graph.Add("CompositorNodeCombineColor") iferr_return;
	graph.Link({ separate, "Blue"_s }, combine, "Red") iferr_return;
	graph.Link({ separate, "Green"_s }, combine, "Green") iferr_return;
	graph.Link({ separate, "Red"_s }, combine, "Blue") iferr_return;
	graph.Link({ separate, "Alpha"_s }, combine, "Alpha") iferr_return;
	const maxon::Int mix = MixColours(graph, "MIX", picture, { combine, "Image"_s }, cinema::Vector(), swap) iferr_return;
	return NodeOutput{ mix, "Result_Color"_s };
}

static maxon::Result<NodeOutput> BuildLensChromaticAberration(ImagerBuildContext& context, const ImagerEffect& effect, const ImagerChain::Value* values,
	const NodeOutput& picture)
{
	iferr_scope;
	NodeGraph& graph = context.graph;
	const maxon::Float64 dispersion = maxon::Clamp01(Number(effect, values, "Dispersion", 0.1));
	const maxon::Float64 swap = Number(effect, values, "Red Outside", 1.0) != 0.0 ? 1.0 : 0.0;
	const NodeOutput swapped = SwapRedBlue(graph, picture, swap) iferr_return;
	const maxon::Int lens = graph.Add("CompositorNodeLensdist") iferr_return;
	graph.SetInputJson(lens, "Type", "\"Radial\""_s);
	graph.SetInput(lens, "Distortion", -0.25 * dispersion);
	graph.SetInput(lens, "Dispersion", dispersion);
	graph.SetInputJson(lens, "Jitter", "false"_s);
	graph.SetInputJson(lens, "Fit", "false"_s);
	graph.Link(swapped, lens, "Image") iferr_return;
	return SwapRedBlue(graph, { lens, "Image"_s }, swap);
}

//----------------------------------------------------------------------------------------
// "Color Grading" (0.5.0): the Color tab as a layer. An Exposure node, then the tab's other corrections (BuildCameraColor,
// below): the same nodes, so that the layer and the tab at the same values give the same picture. All of them are made whatever
// the values, so that another value is never another tree; at the defaults the picture is the picture, but for channels
// below 0, which the saturation holds at 0.
//----------------------------------------------------------------------------------------
static maxon::Result<NodeOutput> BuildColorGrading(ImagerBuildContext& context, const ImagerEffect& effect, const ImagerChain::Value* values,
	const NodeOutput& picture)
{
	iferr_scope;
	const maxon::Int exposure = context.graph.Add("CompositorNodeExposure") iferr_return;
	context.graph.SetInput(exposure, "Exposure", Number(effect, values, "Exposure", 0.0));
	context.graph.Link(picture, exposure, "Image") iferr_return;
	CameraColor color;
	color.highlightCompression = Number(effect, values, "Highlight Compression", 0.0);
	color.gamma = Number(effect, values, "Gamma", 1.0);
	color.saturation = Number(effect, values, "Saturation", 1.0);
	color.saturateToWhite = Number(effect, values, "Saturate to White", 0.0);
	return BuildCameraColor(context.graph, color, context.colors, { exposure, "Image"_s });
}

// A Vector Math node of @p operation on @p a, and the vector @p second or, when valid, @p b; @p third for a node that takes three.
static maxon::Result<NodeOutput> VectorMath(NodeGraph& graph, const maxon::Char* operation, const NodeOutput& a, const cinema::Vector& second,
	const NodeOutput& b = NodeOutput(), const cinema::Vector* third = nullptr)
{
	iferr_scope;
	const maxon::Int node = graph.Add("ShaderNodeVectorMath") iferr_return;
	graph.SetProperty(node, "operation", maxon::String(operation));
	graph.Link(a, node, "Vector") iferr_return;
	if (b.IsValid())
	{
		graph.Link(b, node, "Vector_001") iferr_return;
	}
	else
	{
		graph.SetInput(node, "Vector_001", second);
	}
	if (third)
		graph.SetInput(node, "Vector_002", *third);
	return NodeOutput{ node, "Vector"_s };
}

//----------------------------------------------------------------------------------------
// "Grain" (0.5.0): picture + Strength n 0.18^(1 - Response) max(L, 0)^Response, n a noise of mean 0 and spread 1 for each
// pixel, L the picture's luminance: so Strength is the grain's share of middle grey whatever the Response.
//
// n is Blender's White Noise (0 to 1, the red, green and blue independent of each other) of the pixel's place and the seed,
// blurred by Size pixels. The blur takes most of its spread, by a known amount (measured in Blender 5.3.1:
// docs/reference/blender.md, "Grain"): GRAIN_SPREADS up to 3 pixels, GRAIN_SPREAD_FAR / Size beyond. Color mixes the red's noise
// into green and blue; a mix of two independent noises spreads less than either, by sqrt((1 - k)^2 + k^2).
//
// The seed is the setting's plus, while Animated is on, the document's frame. It is a value, so a new frame is no new tree.
//----------------------------------------------------------------------------------------
struct GrainSpread
{
	maxon::Float64 size;
	maxon::Float64 spread;
};
static const GrainSpread GRAIN_SPREADS[] = { { 0.0, 0.288 }, { 0.5, 0.288 }, { 1.0, 0.276 }, { 1.5, 0.185 }, { 2.0, 0.125 }, { 3.0, 0.0815 } };
static const maxon::Float64 GRAIN_SPREAD_FAR = 0.247;
static const maxon::Float64 MIDDLE_GREY = 0.18;
// Whole numbers stay whole in Blender's 32-bit floats, and neighbours apart in the noise, well below this.
static const maxon::Float64 GRAIN_SEEDS = 1000000.0;

static maxon::Float64 GrainSpreadAfterBlur(maxon::Float64 size)
{
	const maxon::Int count = SIZEOF(GRAIN_SPREADS) / SIZEOF(GRAIN_SPREADS[0]);
	for (maxon::Int i = 1; i < count; ++i)
	{
		const GrainSpread& low = GRAIN_SPREADS[i - 1];
		const GrainSpread& high = GRAIN_SPREADS[i];
		if (size <= high.size)
			return low.spread + (high.spread - low.spread) * maxon::Max(size - low.size, 0.0) / (high.size - low.size);
	}
	return GRAIN_SPREAD_FAR / size;
}

static maxon::Result<NodeOutput> BuildGrain(ImagerBuildContext& context, const ImagerEffect& effect, const ImagerChain::Value* values,
	const NodeOutput& picture)
{
	iferr_scope;
	NodeGraph& graph = context.graph;
	const maxon::Float64 strength = maxon::Max(Number(effect, values, "Strength", 0.1), 0.0);
	const maxon::Float64 size = maxon::ClampValue(Number(effect, values, "Size", 1.5), 0.0, 50.0);
	const maxon::Float64 colour = maxon::Clamp01(Number(effect, values, "Color", 0.5));
	const maxon::Float64 response = maxon::Clamp01(Number(effect, values, "Response", 0.5));
	const maxon::Bool animated = Number(effect, values, "Animated", 1.0) != 0.0;
	maxon::Float64 seed = Number(effect, values, "Seed", 0.0) + (animated ? maxon::Float64(context.target.frame) : 0.0);
	seed -= GRAIN_SEEDS * maxon::Floor(seed / GRAIN_SEEDS);

	const maxon::Int coordinates = graph.Add("CompositorNodeImageCoordinates") iferr_return;
	graph.Link(picture, coordinates, "Image") iferr_return;
	const NodeOutput place = VectorMath(graph, "ADD", { coordinates, "Pixel"_s }, cinema::Vector(0.0, 0.0, seed)) iferr_return;
	const maxon::Int noise = graph.Add("ShaderNodeTexWhiteNoise") iferr_return;
	graph.SetProperty(noise, "noise_dimensions", "3D"_s);
	graph.Link(place, noise, "Vector") iferr_return;
	const maxon::Int blur = graph.Add("CompositorNodeBlur") iferr_return;
	graph.SetInputJson(blur, "Type", "\"Gaussian\""_s);
	graph.SetInputJson(blur, "Size", "["_s + JsonNumber(size) + ","_s + JsonNumber(size) + "]"_s);
	graph.Link({ noise, "Color"_s }, blur, "Image") iferr_return;

	// Grey to coloured, then centred on 0 and spread to 1.
	const maxon::Int separate = graph.Add("CompositorNodeSeparateColor") iferr_return;
	graph.Link({ blur, "Image"_s }, separate, "Image") iferr_return;
	const maxon::Int mixed = MixColours(graph, "MIX", { separate, "Red"_s }, { blur, "Image"_s }, cinema::Vector(), colour) iferr_return;
	const maxon::Float64 scale = 1.0 / GrainSpreadAfterBlur(size);
	const maxon::Float64 others = scale / maxon::Sqrt((1.0 - colour) * (1.0 - colour) + colour * colour);
	const cinema::Vector scales(scale, others, others);
	const cinema::Vector offsets = scales * -0.5;
	const NodeOutput grain = VectorMath(graph, "MULTIPLY_ADD", { mixed, "Result_Color"_s }, scales, NodeOutput(), &offsets) iferr_return;

	// How strong it is at the pixel's brightness.
	const maxon::Int channels = graph.Add("CompositorNodeSeparateColor") iferr_return;
	graph.Link(picture, channels, "Image") iferr_return;
	const cinema::Vector working = context.colors.LuminanceWeights();
	const maxon::Float64 weights[3] = { working.x, working.y, working.z };
	const NodeOutput luminance = Luminance(graph, channels, weights) iferr_return;
	const NodeOutput positive = Math(graph, "MAXIMUM", luminance, 0.0) iferr_return;
	const NodeOutput power = Math(graph, "POWER", positive, response) iferr_return;
	const NodeOutput amount = Math(graph, "MULTIPLY", power, strength * maxon::Pow(MIDDLE_GREY, 1.0 - response)) iferr_return;
	const NodeOutput scaled = VectorMath(graph, "MULTIPLY", grain, cinema::Vector(), amount) iferr_return;
	const maxon::Int sum = MixColours(graph, "ADD", picture, scaled, cinema::Vector(), 1.0) iferr_return;
	return NodeOutput{ sum, "Result_Color"_s };
}

//----------------------------------------------------------------------------------------
// "Distortion" (0.5.0): every pixel shows the picture at another place. Measured in Blender 5.3.1 (docs/reference/blender.md,
// "Distortion").
//
//   Noise       d = (noise - 0.5) 4, two channels of Blender's Noise Texture at the picture's uniform coordinates, with
//               Evolution as the third: the Displace node moves the picture by d x Amount x the picture's width in pixels.
//               Another Noise Type takes another of Blender's textures (BuildNoiseOffset).
//   Offset Map  d = (red, green - 0.5) 2 of the file, the same way.
//   UV Map      (red, green) is the place, 0 to 1 across the picture from its lower left corner: the Map UV node. The third
//               number of its input is the alpha: 1.
//
// A file of any size fits: a Map UV node of its own reads it at the picture's normalized coordinates. Flip Vertical turns the
// green round (1 - green). The source and the file make another tree; everything else is a value.
//----------------------------------------------------------------------------------------

// The offset d of a distortion by a noise, by its Noise Type. The textures are registered for the compositor in Blender 5.0 to 5.3.
//
//   Noise    two channels of the Noise Texture's colour (fBM), which stay near the middle: (c - 0.5) 4
//   Voronoi  two channels of the colour a cell has: a cell moves as one piece; (c - 0.5) 2, all of the range being used alike
//   Wave     two Wave Textures, bands across the way they move: across by one, up by the other; (c - 0.5) 2
//   Magic    two channels of the colour: (c - 0.5) 2
//   Gabor    two Gabor Textures far apart in the third dimension, without a direction: (c - 0.5) 4
//
// Blender's waves are 20 times as fine as its noise at the same Scale, its Gabor noise about twice: the shares bring them near it.
static const maxon::Float64 WAVE_SCALE_SHARE = 0.25;
static const maxon::Float64 GABOR_SCALE_SHARE = 0.5;
// How far a noise bends the waves, and the frequency of the Gabor noise (Blender's default).
static const maxon::Float64 WAVE_BEND = 2.0;
static const maxon::Float64 GABOR_FREQUENCY = 2.0;
static const maxon::Float64 GABOR_APART = 57.0;

static maxon::Result<NodeOutput> BuildNoiseOffset(NodeGraph& graph, const ImagerEffect& effect, const ImagerChain::Value* values, const NodeOutput& uniform)
{
	iferr_scope;
	const maxon::String type = Option(effect, values, "Noise Type", "Noise"_s);
	const maxon::Float64 evolution = Number(effect, values, "Evolution", 0.0);
	const maxon::Float64 scale = Number(effect, values, "Scale", 5.0);
	const maxon::Float64 detail = maxon::ClampValue(Number(effect, values, "Detail", 2.0), 0.0, 15.0);
	const maxon::Float64 roughness = maxon::Clamp01(Number(effect, values, "Roughness", 0.5));
	// The texture @p kind at the picture's coordinates, moved by @p depth in the third dimension.
	auto add = [&](const maxon::Char* kind, maxon::Float64 depth, maxon::Float64 share) -> maxon::Result<maxon::Int>
	{
		iferr_scope;
		const NodeOutput place = VectorMath(graph, "ADD", uniform, cinema::Vector(0.0, 0.0, depth)) iferr_return;
		const maxon::Int node = graph.Add(kind) iferr_return;
		graph.Link(place, node, "Vector") iferr_return;
		graph.SetInput(node, "Scale", scale * share);
		return node;
	};
	// Centred at 0 and stretched; the third number, which moves nothing, is 0.
	auto centred = [&](const NodeOutput& value, maxon::Float64 stretch) -> maxon::Result<NodeOutput>
	{
		const cinema::Vector centre(-0.5 * stretch, -0.5 * stretch, 0.0);
		return VectorMath(graph, "MULTIPLY_ADD", value, cinema::Vector(stretch, stretch, 0.0), NodeOutput(), &centre);
	};
	auto both = [&](const NodeOutput& across, const NodeOutput& up) -> maxon::Result<NodeOutput>
	{
		iferr_scope;
		const maxon::Int combined = graph.Add("ShaderNodeCombineXYZ") iferr_return;
		graph.Link(across, combined, "X") iferr_return;
		graph.Link(up, combined, "Y") iferr_return;
		return NodeOutput{ combined, "Vector"_s };
	};

	if (type == "Voronoi"_s)
	{
		const maxon::Int cells = add("ShaderNodeTexVoronoi", evolution, 1.0) iferr_return;
		graph.SetProperty(cells, "voronoi_dimensions", "3D"_s);
		graph.SetProperty(cells, "feature", "F1"_s);
		graph.SetProperty(cells, "distance", "EUCLIDEAN"_s);
		graph.SetInput(cells, "Detail", detail);
		graph.SetInput(cells, "Roughness", roughness);
		graph.SetInput(cells, "Lacunarity", 2.0);
		graph.SetInput(cells, "Randomness", 1.0);
		return centred({ cells, "Color"_s }, 2.0);
	}
	if (type == "Wave"_s)
	{
		NodeOutput waves[2];
		for (maxon::Int32 i = 0; i < 2; ++i)
		{
			const maxon::Int wave = add("ShaderNodeTexWave", 0.0, WAVE_SCALE_SHARE) iferr_return;
			graph.SetProperty(wave, "wave_type", "BANDS"_s);
			graph.SetProperty(wave, "bands_direction", i == 0 ? "Y"_s : "X"_s);
			graph.SetProperty(wave, "wave_profile", "SIN"_s);
			graph.SetInput(wave, "Distortion", WAVE_BEND);
			graph.SetInput(wave, "Detail", detail);
			graph.SetInput(wave, "Detail Scale", 1.0);
			graph.SetInput(wave, "Detail Roughness", roughness);
			graph.SetInput(wave, "Phase Offset", evolution * maxon::PI2);
			waves[i] = NodeOutput{ wave, "Fac"_s };
		}
		const NodeOutput offset = both(waves[0], waves[1]) iferr_return;
		return centred(offset, 2.0);
	}
	if (type == "Magic"_s)
	{
		const maxon::Int magic = add("ShaderNodeTexMagic", evolution, 1.0) iferr_return;
		graph.SetPropertyJson(magic, "turbulence_depth", "2"_s);
		graph.SetInput(magic, "Distortion", 1.0);
		return centred({ magic, "Color"_s }, 2.0);
	}
	if (type == "Gabor"_s)
	{
		NodeOutput ripples[2];
		for (maxon::Int32 i = 0; i < 2; ++i)
		{
			const maxon::Int gabor = add("ShaderNodeTexGabor", evolution + GABOR_APART * i, GABOR_SCALE_SHARE) iferr_return;
			graph.SetProperty(gabor, "gabor_type", "3D"_s);
			graph.SetInput(gabor, "Frequency", GABOR_FREQUENCY);
			graph.SetInput(gabor, "Anisotropy", 0.0);
			ripples[i] = NodeOutput{ gabor, "Value"_s };
		}
		const NodeOutput offset = both(ripples[0], ripples[1]) iferr_return;
		return centred(offset, 4.0);
	}
	const maxon::Int noise = add("ShaderNodeTexNoise", evolution, 1.0) iferr_return;
	graph.SetProperty(noise, "noise_dimensions", "3D"_s);
	graph.SetProperty(noise, "noise_type", "FBM"_s);
	graph.SetProperty(noise, "normalize", true);
	graph.SetInput(noise, "Detail", detail);
	graph.SetInput(noise, "Roughness", roughness);
	graph.SetInput(noise, "Lacunarity", 2.0);
	graph.SetInput(noise, "Distortion", 0.0);
	return centred({ noise, "Color"_s }, 4.0);
}

static maxon::Result<NodeOutput> BuildDistortion(ImagerBuildContext& context, const ImagerEffect& effect, const ImagerChain::Value* values,
	const maxon::String& layerName, const NodeOutput& picture)
{
	iferr_scope;
	NodeGraph& graph = context.graph;
	const maxon::String source = Option(effect, values, "Source", "Noise"_s);
	const ImagerChain::Value* const map = Find(effect, values, "Image");
	if (source != "Noise"_s && (!map || map->path.IsEmpty()))
	{
		context.writer.Warn(!map || map->file.IsEmpty() ? FormatString("Imager: no picture is chosen for the distortion \"@\"; it is left out.", layerName) :
			FormatString("Imager: the picture \"@\" of the distortion \"@\" was not found; it is left out.", map->file, layerName));
		return picture;
	}
	const maxon::String border = JsonQuoted(Option(effect, values, "Border", "Extend"_s));
	auto moved = [&](const maxon::Char* type, const maxon::Char* input, const NodeOutput& image, const NodeOutput& by, const maxon::String& edge) -> maxon::Result<NodeOutput>
	{
		iferr_scope;
		const maxon::Int node = graph.Add(type) iferr_return;
		graph.Link(image, node, "Image") iferr_return;
		graph.Link(by, node, input) iferr_return;
		graph.SetInputJson(node, "Interpolation", "\"Bilinear\""_s);
		graph.SetInputJson(node, "Extension X", edge);
		graph.SetInputJson(node, "Extension Y", edge);
		return NodeOutput{ node, "Image"_s };
	};

	const maxon::Int coordinates = graph.Add("CompositorNodeImageCoordinates") iferr_return;
	graph.Link(picture, coordinates, "Image") iferr_return;
	NodeOutput offset;
	if (source == "Noise"_s)
	{
		offset = BuildNoiseOffset(graph, effect, values, { coordinates, "Uniform"_s }) iferr_return;
	}
	else
	{
		const maxon::Int image = graph.Add("CompositorNodeImage") iferr_return;
		graph.SetImage(image, map->path, map->stamp, "Non-Color");
		const NodeOutput place = VectorMath(graph, "ADD", { coordinates, "Normalized"_s }, cinema::Vector(0.0, 0.0, 1.0)) iferr_return;
		const NodeOutput read = moved("CompositorNodeMapUV", "UV", { image, "Image"_s }, place, "\"Extend\""_s) iferr_return;
		const maxon::Float64 side = Number(effect, values, "Flip Vertical", 0.0) != 0.0 ? -1.0 : 1.0;
		if (source == "UV Map"_s)
		{
			const cinema::Vector start(0.0, side < 0.0 ? 1.0 : 0.0, 1.0);
			const NodeOutput uv = VectorMath(graph, "MULTIPLY_ADD", read, cinema::Vector(1.0, side, 0.0), NodeOutput(), &start) iferr_return;
			return moved("CompositorNodeMapUV", "UV", picture, uv, border);
		}
		const cinema::Vector centre(-1.0, -side, 0.0);
		offset = VectorMath(graph, "MULTIPLY_ADD", read, cinema::Vector(2.0, 2.0 * side, 0.0), NodeOutput(), &centre) iferr_return;
	}
	// The amount in pixels: the same share of the picture at every size, and as far up as across.
	const maxon::Int pixels = graph.Add("CompositorNodeRelativeToPixel") iferr_return;
	graph.SetProperty(pixels, "data_type", "FLOAT"_s);
	graph.SetProperty(pixels, "reference_dimension", "X"_s);
	graph.SetInput(pixels, "Float Value", Number(effect, values, "Amount", 0.02));
	graph.Link(picture, pixels, "Image") iferr_return;
	const NodeOutput distance = VectorMath(graph, "MULTIPLY", offset, cinema::Vector(), { pixels, "Float Value"_s }) iferr_return;
	return moved("CompositorNodeDisplace", "Displacement", picture, distance, border);
}

maxon::Result<NodeOutput> BuildImagerEffect(ImagerBuildContext& context, const ImagerEffect& effect, const ImagerChain::Value* values,
	const maxon::String& layerName, const NodeOutput& picture)
{
	iferr_scope;
	const maxon::String name(effect.name);
	if (name == "Edges"_s)
		return BuildEdges(context, effect, values, layerName, picture);
	if (name == "Tone Mapping"_s)
		return BuildToneMapping(context, effect, values, picture);
	if (name == "White Balance"_s)
		return BuildWhiteBalance(context, effect, values, picture);
	if (name == "Color Grading"_s)
		return BuildColorGrading(context, effect, values, picture);
	if (name == "Distortion"_s)
		return BuildDistortion(context, effect, values, layerName, picture);
	if (name == "Grain"_s)
		return BuildGrain(context, effect, values, picture);
	if (name == "Lens Glare"_s || name == "Lens Bloom"_s)
		return BuildLensGlare(context, effect, values, picture);
	if (name == "Lens Vignetting"_s)
		return BuildLensVignetting(context, effect, values, picture);
	if (name == "Lens Chromatic Aberration"_s)
		return BuildLensChromaticAberration(context, effect, values, picture);
	// A built effect this file does not know is a fault of the table's generator.
	context.writer.Warn(FormatString("Imager: the effect \"@\" (layer \"@\") is not built by this version of the plugin; it is left out.", name, layerName));
	return picture;
}

//----------------------------------------------------------------------------------------
// The Color tab's corrections after the exposure, modelled on the Imager of OctaneRender's camera tag (its controls,
// ranges, defaults and order; Octane publishes no formulas, so each is a sound curve of the described behaviour, a
// look-alike: docs/architecture.md, decision 48). L is the luminance with the weights of the space Blender calculates in.
//   Highlight Compression c: the colour times (1 - c) + c / (1 + L), L at least 0: the shoulder of Redshift's tone
//     mapping measured for "Tone Mapping" (H x + (1 - H) x / (1 + x) with H = 1 - c), by luminance so the hue stays.
//   Gamma g: every channel above 0 to the power 1 / g (Octane's sense: 2.2 brightens a linear picture); Blender's
//     Gamma node raises to its value and leaves channels of 0 and below as they are.
//   Saturation s: every channel L + s (c - L), at least 0 (0 grey, 1 unchanged).
//   Saturate to White w: with m the largest channel, the colour moves towards (m, m, m) by w (1 - 1 / max(m, 1)): a
//     colour within 0 to 1 is untouched, an over-bright one keeps its largest channel and loses its tint the more it
//     passes 1 (at w = 1 every channel is at least m - 1, so a colour twice over-bright shows white after clipping).
//----------------------------------------------------------------------------------------
maxon::Result<NodeOutput> BuildCameraColor(NodeGraph& graph, const CameraColor& color, const DocumentColors& colors, const NodeOutput& picture)
{
	iferr_scope;
	const cinema::Vector working = colors.LuminanceWeights();
	const maxon::Float64 weights[3] = { working.x, working.y, working.z };

	// Highlight compression: the factor (1 - c) + c / (1 + max(L, 0)) on the whole colour.
	const maxon::Float64 compression = maxon::Clamp01(color.highlightCompression);
	const maxon::Int separate = graph.Add("CompositorNodeSeparateColor") iferr_return;
	graph.Link(picture, separate, "Image") iferr_return;
	const NodeOutput luminance = Luminance(graph, separate, weights) iferr_return;
	const NodeOutput positive = Math(graph, "MAXIMUM", luminance, 0.0) iferr_return;
	const NodeOutput onePlus = Math(graph, "ADD", positive, 1.0) iferr_return;
	const maxon::Int share = graph.Add("ShaderNodeMath") iferr_return;
	graph.SetProperty(share, "operation", "DIVIDE"_s);
	graph.SetInput(share, "Value", compression);
	graph.Link(onePlus, share, "Value_001") iferr_return;
	const NodeOutput factor = Math(graph, "ADD", { share, "Value"_s }, 1.0 - compression) iferr_return;
	const maxon::Int compressed = MixColours(graph, "MULTIPLY", picture, factor, cinema::Vector(), 1.0) iferr_return;

	// Gamma.
	const maxon::Int gamma = graph.Add("ShaderNodeGamma") iferr_return;
	graph.Link({ compressed, "Result_Color"_s }, gamma, "Color") iferr_return;
	graph.SetInput(gamma, "Gamma", 1.0 / maxon::ClampValue(color.gamma, 0.1, 32.0));

	// Saturation.
	const NodeOutput saturated = Saturate(graph, { gamma, "Color"_s }, maxon::ClampValue(color.saturation, 0.0, 4.0), weights) iferr_return;

	// Saturate to white: the share w (1 - 1 / max(m, 1)) of the way to (m, m, m).
	const maxon::Int channels = graph.Add("CompositorNodeSeparateColor") iferr_return;
	graph.Link(saturated, channels, "Image") iferr_return;
	const NodeOutput redGreen = Math(graph, "MAXIMUM", { channels, "Red"_s }, 0.0, { channels, "Green"_s }) iferr_return;
	const NodeOutput largest = Math(graph, "MAXIMUM", redGreen, 0.0, { channels, "Blue"_s }) iferr_return;
	const NodeOutput atLeastOne = Math(graph, "MAXIMUM", largest, 1.0) iferr_return;
	const maxon::Int inverse = graph.Add("ShaderNodeMath") iferr_return;
	graph.SetProperty(inverse, "operation", "DIVIDE"_s);
	graph.SetInput(inverse, "Value", 1.0);
	graph.Link(atLeastOne, inverse, "Value_001") iferr_return;
	const maxon::Int over = graph.Add("ShaderNodeMath") iferr_return;
	graph.SetProperty(over, "operation", "SUBTRACT"_s);
	graph.SetInput(over, "Value", 1.0);
	graph.Link({ inverse, "Value"_s }, over, "Value_001") iferr_return;
	const NodeOutput whiteShare = Math(graph, "MULTIPLY", { over, "Value"_s }, maxon::Clamp01(color.saturateToWhite)) iferr_return;
	const maxon::Int white = graph.Add("CompositorNodeCombineColor") iferr_return;
	graph.Link(largest, white, "Red") iferr_return;
	graph.Link(largest, white, "Green") iferr_return;
	graph.Link(largest, white, "Blue") iferr_return;
	graph.Link({ channels, "Alpha"_s }, white, "Alpha") iferr_return;
	const maxon::Int mix = graph.Add("ShaderNodeMix") iferr_return;
	graph.SetProperty(mix, "data_type", "RGBA"_s);
	graph.SetProperty(mix, "blend_type", "MIX"_s);
	graph.Link(whiteShare, mix, "Factor_Float") iferr_return;
	graph.Link(saturated, mix, "A_Color") iferr_return;
	graph.Link({ white, "Image"_s }, mix, "B_Color") iferr_return;
	return NodeOutput{ mix, "Result_Color"_s };
}

//----------------------------------------------------------------------------------------
// The Octane Camera tag's Imager after its exposure (0.4.0; the formulas and their measurements: OctaneImagerColor,
// scene/octane_camera.h). Every step is made whatever its value, so that another value is another number of the same tree.
//----------------------------------------------------------------------------------------

namespace
{

// An input of a Math node: another node's output or a number.
struct Operand
{
	NodeOutput output;
	maxon::Float64 value = 0.0;
	MAXON_IMPLICIT Operand(const NodeOutput& from) : output(from) { }
	MAXON_IMPLICIT Operand(maxon::Float64 number) : value(number) { }
};

const maxon::Char* const MATH_INPUTS[3] = { "Value", "Value_001", "Value_002" };

// A Math node of @p operation on two or three operands.
maxon::Result<NodeOutput> Calculate(NodeGraph& graph, const maxon::Char* operation, std::initializer_list<Operand> operands)
{
	iferr_scope;
	const maxon::Int node = graph.Add("ShaderNodeMath") iferr_return;
	graph.SetProperty(node, "operation", maxon::String(operation));
	maxon::Int index = 0;
	for (const Operand& operand : operands)
	{
		if (operand.output.IsValid())
		{
			graph.Link(operand.output, node, MATH_INPUTS[index]) iferr_return;
		}
		else
		{
			graph.SetInput(node, MATH_INPUTS[index], operand.value);
		}
		++index;
	}
	return NodeOutput{ node, "Value"_s };
}

// Blender's Convert Colorspace node from @p from to @p to (names of Blender's own colour spaces).
maxon::Result<NodeOutput> ConvertSpace(NodeGraph& graph, const NodeOutput& picture, const maxon::Char* from, const maxon::Char* to)
{
	iferr_scope;
	const maxon::Int node = graph.Add("CompositorNodeConvertColorSpace") iferr_return;
	graph.SetProperty(node, "from_color_space", maxon::String(from));
	graph.SetProperty(node, "to_color_space", maxon::String(to));
	graph.Link(picture, node, "Image") iferr_return;
	return NodeOutput{ node, "Image"_s };
}

// Clip to white's lift of the smallest channel, per unit of the largest channel above 1 (fitted, OctaneImagerColor).
const maxon::Float64 CLIP_LIFT = 0.425;
// Guards of the divisions (a grey, a black) and the most white the fit adds (a grey above 1 renders white whatever it is).
const maxon::Float64 TINY = 1e-9;
const maxon::Float64 MOST_WHITE = 10.0;
// Highlight compression's k = 1 - HC_SLOPE h (fitted, OctaneImagerColor).
const maxon::Float64 HC_SLOPE = 0.9;

// A 3 x 3 matrix, rows first.
using Matrix3 = maxon::Float64[3][3];

// Linear Rec.709 to CIE XYZ (D65), and Bradford's cone response from XYZ.
const Matrix3 REC709_TO_XYZ = { { 0.4124, 0.3576, 0.1805 }, { 0.2126, 0.7152, 0.0722 }, { 0.0193, 0.1192, 0.9505 } };
const Matrix3 BRADFORD = { { 0.8951, 0.2664, -0.1614 }, { -0.7502, 1.7135, 0.0367 }, { 0.0389, -0.0685, 1.0296 } };

void Multiply(const Matrix3& a, const Matrix3& b, Matrix3& result)
{
	for (maxon::Int r = 0; r < 3; ++r)
		for (maxon::Int c = 0; c < 3; ++c)
			result[r][c] = a[r][0] * b[0][c] + a[r][1] * b[1][c] + a[r][2] * b[2][c];
}

void Invert(const Matrix3& m, Matrix3& result)
{
	const maxon::Float64 determinant = m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
		m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
	const maxon::Float64 inverse = 1.0 / determinant;
	result[0][0] = (m[1][1] * m[2][2] - m[1][2] * m[2][1]) * inverse;
	result[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) * inverse;
	result[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * inverse;
	result[1][0] = (m[1][2] * m[2][0] - m[1][0] * m[2][2]) * inverse;
	result[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * inverse;
	result[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) * inverse;
	result[2][0] = (m[1][0] * m[2][1] - m[1][1] * m[2][0]) * inverse;
	result[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) * inverse;
	result[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * inverse;
}

// Octane's white point W as a matrix on linear Rec.709 (measured, OctaneImagerColor): Bradford's adaptation of W to white
// (T^-1 diag(T 1 / T W) T, T = Bradford's cone response of Rec.709), times the luminance of W. A grey W gives the identity.
void WhitePointMatrix(const cinema::Vector& white, Matrix3& result)
{
	const maxon::Float64 w[3] = { maxon::Max(white.x, 1e-4), maxon::Max(white.y, 1e-4), maxon::Max(white.z, 1e-4) };
	Matrix3 cone;
	Multiply(BRADFORD, REC709_TO_XYZ, cone);
	Matrix3 back;
	Invert(cone, back);
	maxon::Float64 scale[3];
	for (maxon::Int r = 0; r < 3; ++r)
		scale[r] = (cone[r][0] + cone[r][1] + cone[r][2]) / (cone[r][0] * w[0] + cone[r][1] * w[1] + cone[r][2] * w[2]);
	const maxon::Float64 luminance = LUMINANCE[0] * w[0] + LUMINANCE[1] * w[1] + LUMINANCE[2] * w[2];
	Matrix3 scaled;
	for (maxon::Int r = 0; r < 3; ++r)
		for (maxon::Int c = 0; c < 3; ++c)
			scaled[r][c] = scale[r] * cone[r][c];
	Multiply(back, scaled, result);
	for (maxon::Int r = 0; r < 3; ++r)
		for (maxon::Int c = 0; c < 3; ++c)
			result[r][c] *= luminance;
}

// The Rec.709 luminance of three channels.
maxon::Result<NodeOutput> ChannelLuminance(NodeGraph& graph, const NodeOutput (&channels)[3])
{
	iferr_scope;
	const NodeOutput red = Calculate(graph, "MULTIPLY", { channels[0], LUMINANCE[0] }) iferr_return;
	const NodeOutput green = Calculate(graph, "MULTIPLY_ADD", { channels[1], LUMINANCE[1], red }) iferr_return;
	return Calculate(graph, "MULTIPLY_ADD", { channels[2], LUMINANCE[2], green });
}

} // namespace

maxon::Result<NodeOutput> BuildOctaneImager(NodeGraph& graph, const OctaneImagerColor& color, const DocumentColors& colors, const NodeOutput& picture)
{
	iferr_scope;
	const maxon::Float64 vignetting = maxon::Clamp01(color.vignetting);
	const maxon::Float64 saturation = maxon::ClampValue(color.saturation, 0.0, 4.0);
	const maxon::Float64 highlightCompression = maxon::Clamp01(color.highlightCompression);
	const maxon::Float64 clip = maxon::Clamp01(color.clipToWhite);
	const maxon::Float64 gamma = maxon::ClampValue(color.gamma, 0.1, 32.0);
	const maxon::Char* const space = colors.BlenderSpaceName();
	const maxon::Char* const channelNames[3] = { "Red", "Green", "Blue" };

	// Octane calculates in linear Rec.709 whatever the document says (0.4.0): its luminance and channels are Rec.709's.
	NodeOutput input = picture;
	if (!colors.IsRec709())
	{
		input = ConvertSpace(graph, input, space, "Linear Rec.709") iferr_return;
	}
	const maxon::Int separate = graph.Add("CompositorNodeSeparateColor") iferr_return;
	graph.Link(input, separate, "Image") iferr_return;

	// Vignetting (0.4.0): every pixel times 1 - v |(u, v)| / sqrt 2, u and v from the middle in half the picture's width and
	// height: with Blender's normalized coordinates N (0 to 1 across each side, pixel centres) 1 - v sqrt 2 |N - 0.5|.
	const maxon::Int coordinates = graph.Add("CompositorNodeImageCoordinates") iferr_return;
	graph.Link(input, coordinates, "Image") iferr_return;
	const maxon::Int centred = graph.Add("ShaderNodeVectorMath") iferr_return;
	graph.SetProperty(centred, "operation", "SUBTRACT"_s);
	graph.Link({ coordinates, "Normalized"_s }, centred, "Vector") iferr_return;
	graph.SetInput(centred, "Vector_001", cinema::Vector(0.5, 0.5, 0.0));
	const maxon::Int distance = graph.Add("ShaderNodeVectorMath") iferr_return;
	graph.SetProperty(distance, "operation", "LENGTH"_s);
	graph.Link({ centred, "Vector"_s }, distance, "Vector") iferr_return;
	const NodeOutput darkening = Calculate(graph, "MULTIPLY_ADD", { NodeOutput{ distance, "Value"_s }, -vignetting * maxon::Sqrt(2.0), 1.0 }) iferr_return;
	const NodeOutput vignette = Calculate(graph, "MAXIMUM", { darkening, 0.0 }) iferr_return;
	NodeOutput vignetted[3];
	for (maxon::Int i = 0; i < 3; ++i)
	{
		vignetted[i] = Calculate(graph, "MULTIPLY", { NodeOutput{ separate, maxon::String(channelNames[i]) }, vignette }) iferr_return;
	}

	// White point (0.4.0): a 3 x 3 matrix (WhitePointMatrix; the identity for a grey).
	Matrix3 whiteMatrix;
	WhitePointMatrix(color.whitePoint, whiteMatrix);
	NodeOutput balanced[3];
	for (maxon::Int r = 0; r < 3; ++r)
	{
		const NodeOutput first = Calculate(graph, "MULTIPLY", { vignetted[0], whiteMatrix[r][0] }) iferr_return;
		const NodeOutput second = Calculate(graph, "MULTIPLY_ADD", { vignetted[1], whiteMatrix[r][1], first }) iferr_return;
		balanced[r] = Calculate(graph, "MULTIPLY_ADD", { vignetted[2], whiteMatrix[r][2], second }) iferr_return;
	}

	// Saturation: L + s (c - L), nothing held at 0 yet (clip to white reads what is below 0). It keeps L.
	const NodeOutput balancedLuminance = ChannelLuminance(graph, balanced) iferr_return;
	const NodeOutput grey = Math(graph, "MULTIPLY", balancedLuminance, 1.0 - saturation) iferr_return;
	NodeOutput saturated[3];
	for (maxon::Int i = 0; i < 3; ++i)
	{
		saturated[i] = Calculate(graph, "MULTIPLY_ADD", { balanced[i], saturation, grey }) iferr_return;
	}

	// Highlight compression (0.4.0): every channel 1 - max(0, 1 - k c)^(1 / k), k = 1 - 0.9 h; at h = 0 the channel as it is
	// (a Mix by 0 or 1, so that another value is never another tree: the curve at k = 1 would hold the channel at 1).
	const maxon::Float64 k = 1.0 - HC_SLOPE * highlightCompression;
	const maxon::Float64 compressing = highlightCompression > 0.0 ? 1.0 : 0.0;
	NodeOutput compressed[3];
	for (maxon::Int i = 0; i < 3; ++i)
	{
		const NodeOutput rest = Calculate(graph, "MULTIPLY_ADD", { saturated[i], -k, 1.0 }) iferr_return;
		const NodeOutput restPositive = Calculate(graph, "MAXIMUM", { rest, 0.0 }) iferr_return;
		const NodeOutput power = Calculate(graph, "POWER", { restPositive, 1.0 / k }) iferr_return;
		const NodeOutput curve = Calculate(graph, "SUBTRACT", { 1.0, power }) iferr_return;
		const NodeOutput change = Calculate(graph, "SUBTRACT", { curve, saturated[i] }) iferr_return;
		compressed[i] = Calculate(graph, "MULTIPLY_ADD", { change, compressing, saturated[i] }) iferr_return;
	}
	const NodeOutput luminance = ChannelLuminance(graph, compressed) iferr_return;

	// Clip to white, below: a colour with a channel under 0 moves towards L by w of the way that brings that channel to 0
	// (the factor of c - L becomes 1 + w (q - 1), q = L / (L - n) held to 0..1, where n < 0). It keeps L.
	const NodeOutput lowerTwo = Calculate(graph, "MINIMUM", { compressed[0], compressed[1] }) iferr_return;
	const NodeOutput lowest = Calculate(graph, "MINIMUM", { lowerTwo, compressed[2] }) iferr_return;
	const NodeOutput spread = Calculate(graph, "SUBTRACT", { luminance, lowest }) iferr_return;
	const NodeOutput spreadSafe = Calculate(graph, "MAXIMUM", { spread, TINY }) iferr_return;
	const NodeOutput ratio = Calculate(graph, "DIVIDE", { luminance, spreadSafe }) iferr_return;
	const NodeOutput ratioPositive = Calculate(graph, "MAXIMUM", { ratio, 0.0 }) iferr_return;
	const NodeOutput ratioHeld = Calculate(graph, "MINIMUM", { ratioPositive, 1.0 }) iferr_return;
	const NodeOutput below = Calculate(graph, "LESS_THAN", { lowest, 0.0 }) iferr_return;
	const NodeOutput ratioLess = Calculate(graph, "SUBTRACT", { ratioHeld, 1.0 }) iferr_return;
	const NodeOutput change = Calculate(graph, "MULTIPLY", { below, ratioLess }) iferr_return;
	const NodeOutput lowerFactor = Calculate(graph, "MULTIPLY_ADD", { change, clip, 1.0 }) iferr_return;
	NodeOutput lifted[3];
	for (maxon::Int i = 0; i < 3; ++i)
	{
		const NodeOutput chroma = Calculate(graph, "SUBTRACT", { compressed[i], luminance }) iferr_return;
		lifted[i] = Calculate(graph, "MULTIPLY_ADD", { chroma, lowerFactor, luminance }) iferr_return;
	}

	// Clip to white, above: a colour whose largest channel m passes 1 becomes (1 - w) c + w ((1 - t) c / m + t), t the least of
	// t_L = L (m - 1) / (m - L) (keeps L) and t_n = (n + 0.425 (m - 1) - n / m) / (1 - n / m) (n the smallest channel), at least 0.
	// With m held at 1 or above a colour inside the range gets t = 0 and stays as it is.
	const NodeOutput upperTwo = Calculate(graph, "MAXIMUM", { lifted[0], lifted[1] }) iferr_return;
	const NodeOutput largest = Calculate(graph, "MAXIMUM", { upperTwo, lifted[2] }) iferr_return;
	const NodeOutput largestHeld = Calculate(graph, "MAXIMUM", { largest, 1.0 }) iferr_return;
	const NodeOutput over = Calculate(graph, "SUBTRACT", { largestHeld, 1.0 }) iferr_return;
	const NodeOutput smallTwo = Calculate(graph, "MINIMUM", { lifted[0], lifted[1] }) iferr_return;
	const NodeOutput smallest = Calculate(graph, "MINIMUM", { smallTwo, lifted[2] }) iferr_return;
	const NodeOutput keptNumerator = Calculate(graph, "MULTIPLY", { luminance, over }) iferr_return;
	const NodeOutput keptGap = Calculate(graph, "SUBTRACT", { largestHeld, luminance }) iferr_return;
	const NodeOutput keptGapSafe = Calculate(graph, "MAXIMUM", { keptGap, TINY }) iferr_return;
	const NodeOutput kept = Calculate(graph, "DIVIDE", { keptNumerator, keptGapSafe }) iferr_return;
	const NodeOutput share = Calculate(graph, "DIVIDE", { smallest, largestHeld }) iferr_return;
	const NodeOutput liftedSmallest = Calculate(graph, "MULTIPLY_ADD", { over, CLIP_LIFT, smallest }) iferr_return;
	const NodeOutput liftNumerator = Calculate(graph, "SUBTRACT", { liftedSmallest, share }) iferr_return;
	const NodeOutput liftGap = Calculate(graph, "SUBTRACT", { 1.0, share }) iferr_return;
	const NodeOutput liftGapSafe = Calculate(graph, "MAXIMUM", { liftGap, TINY }) iferr_return;
	const NodeOutput lift = Calculate(graph, "DIVIDE", { liftNumerator, liftGapSafe }) iferr_return;
	const NodeOutput least = Calculate(graph, "MINIMUM", { kept, lift }) iferr_return;
	const NodeOutput leastPositive = Calculate(graph, "MAXIMUM", { least, 0.0 }) iferr_return;
	const NodeOutput white = Calculate(graph, "MINIMUM", { leastPositive, MOST_WHITE }) iferr_return;
	const NodeOutput remaining = Calculate(graph, "SUBTRACT", { 1.0, white }) iferr_return;
	const NodeOutput scale = Calculate(graph, "DIVIDE", { remaining, largestHeld }) iferr_return;
	const maxon::Int combine = graph.Add("CompositorNodeCombineColor") iferr_return;
	for (maxon::Int i = 0; i < 3; ++i)
	{
		const NodeOutput full = Calculate(graph, "MULTIPLY_ADD", { lifted[i], scale, white }) iferr_return;
		const NodeOutput towards = Calculate(graph, "SUBTRACT", { full, lifted[i] }) iferr_return;
		const NodeOutput clipped = Calculate(graph, "MULTIPLY_ADD", { towards, clip, lifted[i] }) iferr_return;
		// What is still below 0 is held at 0 (Octane's saturation alone renders 0 there, measured).
		const NodeOutput positive = Calculate(graph, "MAXIMUM", { clipped, 0.0 }) iferr_return;
		graph.Link(positive, combine, channelNames[i]) iferr_return;
	}
	graph.Link({ separate, "Alpha"_s }, combine, "Alpha") iferr_return;

	// Gamma on the sRGB-encoded value: decode(encode(x)^(1 / g)), through Blender's own "sRGB" colour space (its piecewise curve,
	// continued above 1), then back into the space Blender calculates in.
	const NodeOutput encoded = ConvertSpace(graph, { combine, "Image"_s }, "Linear Rec.709", "sRGB") iferr_return;
	const maxon::Int power = graph.Add("ShaderNodeGamma") iferr_return;
	graph.Link(encoded, power, "Color") iferr_return;
	graph.SetInput(power, "Gamma", 1.0 / gamma);
	return ConvertSpace(graph, { power, "Color"_s }, "sRGB", space);
}

} // namespace cyclesrender
