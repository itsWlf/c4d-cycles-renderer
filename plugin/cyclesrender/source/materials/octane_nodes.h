// SPDX-License-Identifier: Apache-2.0
// OctaneRender's shaders linked into an Octane material's channels, as Blender nodes: the shader walker of the
// Octane translation (octane_material.h). Octane has no node space: its nodes are BaseShader plugins linked from
// the material's channels and from each other, read with GetParameter. One function per shader kind; a kind it does
// not know is named in the console; a Cinema 4D shader in an Octane channel goes to ShaderTranslator. What each kind
// becomes, measured against Octane's render, is in docs/reference/c4d-sdk.md, "Octane".
//
// The kinds live in eight files (the eighth, octane_materialx_nodes.cpp, holds the MaterialX texture nodes, which are generic
// Octane Shaders of a node type): octane_nodes.cpp (the walk, values and arithmetic, the channel nodes, references and
// reroutes), octane_color.cpp (Color Correction, Gradient), octane_placement.cpp (Image Texture, Transform, UVW Transform,
// Projection, Triplanar, Checks, Falloff), octane_noise.cpp (Noise, Turbulence, Marble, Ridged fractal, the Cinema 4D noise, the
// waves), octane_geometry.cpp (Dirt, Curvature, W coordinate, Polygon side), octane_emission.cpp (Blackbody and Texture Emission,
// Round Edges, Displacement) and octane_medium.cpp (the Volume Medium of Octane's volume object, its Volume Gradient, and the media
// inside a surface).

#ifndef CYCLESRENDER_OCTANE_NODES_H__
#define CYCLESRENDER_OCTANE_NODES_H__

#include "c4d.h"
#include "customgui_gradient.h"

#include "node_graph.h"

namespace cyclesrender
{

class MaterialExporter;

//----------------------------------------------------------------------------------------
/// A value inside the walk: Octane computes in linear Rec.709 (measured: a gradient's knots, a hue shift, a gamma and a
/// product all come out as in Rec.709), so every value is kept in it and brought into the render space where a colour
/// channel takes it (OctaneShaders::Translate). A number is a grey (x = y = z); a Blender float socket linked into a
/// vector socket gives the same. A constant is folded where it is plain.
//----------------------------------------------------------------------------------------
struct OctaneValue
{
	NodeOutput out;               ///< the node's output; invalid for a constant
	cinema::Vector value;         ///< the constant (or Blender's fallback beside a link)
	maxon::Bool valid = false;    ///< false: nothing was translated (the pin's own empty value applies)

	maxon::Bool IsConstant() const { return !out.IsValid(); }
	static OctaneValue Of(const cinema::Vector& vector) { OctaneValue made; made.value = vector; made.valid = true; return made; }
	static OctaneValue Of(maxon::Float64 number) { return Of(cinema::Vector(number)); }
	static OctaneValue Of(const NodeOutput& output) { OctaneValue made; made.out = output; made.valid = output.IsValid(); return made; }
};

//----------------------------------------------------------------------------------------
/// What a material's emission channel gives Blender's emission (OctaneShaders::Emission): a colour in the render space times
/// a strength, the strength already per square metre of the surface (Octane's watts over the object's area where its surface
/// brightness is off) and one-sided where Octane's is.
//----------------------------------------------------------------------------------------
struct OctaneEmission
{
	maxon::Bool valid = false;
	cinema::Vector color;          ///< the constant colour, or the fallback beside @p colorOut
	NodeOutput colorOut;           ///< a textured colour, or invalid
	maxon::Float64 strength = 0.0; ///< the constant strength, or the fallback beside @p strengthOut
	maxon::Bool transparent = true; ///< "Transparent emission": the surface's opacity dims the emission (measured with it on)
	NodeOutput strengthOut;        ///< a strength computed in nodes (per object, one-sided), or invalid
};

//----------------------------------------------------------------------------------------
/// What a Volume Medium is read against (OctaneShaders::Medium, 0.4.0): what multiplies each of its coefficients at a place of
/// the volume, as Octane's volume object gives it (a grid of a .vdb file times its scale, the fog volume's texture and edge feather),
/// and where an Octane texture linked into the medium is looked up. An invalid output stands for 1 (a fog volume without a texture).
//----------------------------------------------------------------------------------------
struct OctaneMediumInputs
{
	NodeOutput absorption;          ///< what multiplies the absorption; its value / the ramp's maximum places the absorption ramp
	NodeOutput scattering;          ///< the same for the scattering and its ramp
	NodeOutput emission;            ///< the same for the emission and its ramp
	maxon::Bool emits = true;       ///< false: the emission is left out (a fog volume's: Octane renders none, measured)
	NodeOutput lookup;              ///< UV coordinates for Octane textures in the medium's links; invalid: only constants are read
	maxon::Bool surface = false;    ///< true: the medium fills a surface (0.4.0), whose emission is 7 x power per metre, not x density
};

//----------------------------------------------------------------------------------------
/// What a medium in a surface's Medium link gives Blender (OctaneShaders::SurfaceMedium, 0.4.0): a volume inside the
/// surface (Absorption, Scattering), or the surface's subsurface scattering (Random Walk, and a Scattering medium under a diffuse
/// transmission), or nothing (named).
//----------------------------------------------------------------------------------------
struct OctaneSurfaceMedium
{
	NodeOutput volume;                ///< Volume Coefficients for the Material Output's Volume, or invalid
	maxon::Bool subsurface = false;   ///< true: the surface scatters below itself (the Principled BSDF's subsurface)
	cinema::Vector color;             ///< the subsurface's colour (Base Color) in the render space, or the fallback beside @p colorOut
	NodeOutput colorOut;              ///< the same from a texture, or invalid
	cinema::Vector radius;            ///< the mean free path per channel in metres (Subsurface Radius at a Scale of 1)
	maxon::Float64 anisotropy = 0.0;  ///< Subsurface Anisotropy
};

//----------------------------------------------------------------------------------------
/// What Octane's Displacement node gives Blender's Material Output (OctaneShaders::Displacement, 0.4.0).
//----------------------------------------------------------------------------------------
struct OctaneDisplacement
{
	NodeOutput displacement;          ///< Blender's Displacement (or Vector Displacement) node's output, or invalid
};

/// The colour of Octane's Blackbody Emission per unit of its power and efficiency, in linear Rec.709 (octane_emission.cpp; measured
/// with "Surface brightness" on): the black body's chromaticity at a luminance of 1.4143 + 123.4 / T with @p normalize, times
/// Planck's luminance relative to 6500 K's over 3.863 without. An Octane light's blackbody is the same colour (scene/octane_light.h).
cinema::Vector OctaneBlackbodyColor(maxon::Float64 kelvin, maxon::Bool normalize);

/// How many shaders, Material Layers and materials are read for one worn material, a shared one counted each time it is used. A chain in
/// which each shader reads the one before through two pins doubles with every shader, so the depth alone bounds no work; a material of
/// hundreds of shaders stays far below this.
static const maxon::Int OCTANE_VISITS_MAXIMUM = 20000;

//----------------------------------------------------------------------------------------
/// What the readers of one worn material and of the materials inside it share (OctaneShaders::Visit): the chain of what is being read
/// just now, the outermost first, and how much was read.
//----------------------------------------------------------------------------------------
struct OctaneWork
{
	static const maxon::Int CHAIN_MAXIMUM = 128;            ///< more than the depth limits of the walks together allow

	const cinema::BaseList2D* chain[CHAIN_MAXIMUM] = {};   ///< what is being read, the outermost first
	maxon::Int chainCount = 0;                               ///< how many of @p chain count
	maxon::Int visits = 0;                                   ///< how much was read in all
};

//----------------------------------------------------------------------------------------
/// Translates the shaders of one Octane material, and names, once per material, whatever of it is not translated.
/// Translated kinds (0.4.0): RGB Spectrum, Float, Image Texture (its file, colour space, legacy gamma, power, invert,
/// border modes per direction, type, its Transform and Projection), Mix, Cosine Mix, Multiply, Add, Subtract, Invert, Clamp,
/// Color Correction, Gradient, Comparison, the channel picker, merger, mapper and inverter, Checks, Falloff, Triplanar,
/// Random Color, UVW Transform, RefShader, the reroutes and NodeGraph; the emissions and Round Edges for the material
/// (Emission, RoundEdges); Noise, Turbulence, Marble, Ridged fractal and the Cinema 4D noise (look-alikes), the
/// Sine, Triangle and Saw waves, Dirt and Curvature (look-alikes), W coordinate and Polygon side. Textures lie on the texture tag's
/// projection, offset and tiles (MaterialExporter::GetCurrentMapping), which Octane follows as Cinema 4D does (measured for the offset
/// and the tiles; the tag's projections are untested). Every other Octane kind is named and stands for nothing: the channel's
/// own value counts.
//----------------------------------------------------------------------------------------
class OctaneShaders
{
public:
	OctaneShaders(MaterialExporter& exporter, NodeGraph& graph, const cinema::BaseMaterial* material)
		: _exporter(exporter), _graph(graph), _material(material), _name(material->GetName()),
		  _label(FormatString("Material \"@\"", material->GetName())) { }

	/// The shaders of something that is no material (an Octane Environment tag, 0.4.0): @p label starts its lines in the console
	/// ("Environment \"Sky\""), @p name names it where a translated Cinema 4D shader needs a name.
	OctaneShaders(MaterialExporter& exporter, NodeGraph& graph, const maxon::String& label, const maxon::String& name)
		: _exporter(exporter), _graph(graph), _material(nullptr), _name(name), _label(label) { }

	//----------------------------------------------------------------------------------------
	/// The Blender output of @p shader, linked into the channel named @p channel (words for the console); invalid when it
	/// cannot be translated, which has then been named. @p colorData: the channel takes colours (brought into the render space),
	/// else data (heights, roughness: Octane's numbers). @p normalMap: the channel is a normal map, which Octane reads at gamma 1
	/// whatever the image's colour space.
	//----------------------------------------------------------------------------------------
	maxon::Result<NodeOutput> Translate(cinema::BaseShader* shader, maxon::Bool colorData, const maxon::Char* channel, maxon::Bool normalMap = false);

	//----------------------------------------------------------------------------------------
	/// The value of @p shader in linear Rec.709, its textures looked up at @p lookup (UV coordinates the caller computes: an
	/// environment's direction, 0.4.0) instead of the UV map and the texture tag; a constant where it folds into one. Invalid
	/// (named) when it cannot be translated. Colours are brought into the render space by the caller (Color, ToRenderSpace). A Cinema 4D
	/// shader is looked up there too.
	//----------------------------------------------------------------------------------------
	maxon::Result<OctaneValue> EvaluateAt(cinema::BaseShader* shader, const NodeOutput& lookup, const maxon::Char* channel);

	//----------------------------------------------------------------------------------------
	/// A Blackbody or Texture Emission shader in a material's emission channel (octane_emission.cpp), measured against Octane's
	/// render: its colour (the blackbody's from Planck's law, normalized or not; the texture's), its power per square metre with
	/// "Surface brightness" on, spread over the object's own area with it off (OBJECT_SURFACE_AREA), one-sided unless "Double
	/// sided", and its visibility to diffuse and glossy rays. Invalid (named) for another kind.
	//----------------------------------------------------------------------------------------
	maxon::Result<OctaneEmission> Emission(cinema::BaseShader* shader);

	//----------------------------------------------------------------------------------------
	/// A Round Edges shader as Blender's Bevel node (octane_emission.cpp): the shading normal with rounded edges, on @p normal
	/// (invalid: the surface's). Invalid when it rounds nothing (mode off, radius 0) or for another kind (named). Cycles only.
	//----------------------------------------------------------------------------------------
	maxon::Result<NodeOutput> RoundEdges(cinema::BaseShader* shader, const NodeOutput& normal);

	//----------------------------------------------------------------------------------------
	/// A Volume Medium (octane_medium.cpp, 0.4.0) as Blender's Volume Coefficients, measured against Octane's render at a fine
	/// "Volume step %" (where Octane's own result converges): per metre whatever the document's unit, absorption density x (1 -
	/// colour) with "Invert absorption" (else the colour), scattering density x colour, both extinguishing; Henyey-Greenstein's phase of
	/// the medium's phase; emission 6.83 x density x the Texture Emission's power x colour; each times what @p inputs give at the
	/// place, and times its Volume Gradient ramp at that value over the ramp's maximum (the absorption's inverted with the absorption).
	/// The colours and the coefficients are taken in linear Rec.709 and brought into the render space. Invalid (named) for another
	/// medium (Absorption, Scattering, Standard Volume, Random Walk); @p medium nullptr stands for Octane's default Volume Medium, which
	/// Octane renders a volume object without a medium in (named). What is not translated is named: a texture in the density, a
	/// Blackbody Emission, the medium's single-scatter amount, padding and step increase. Its step lengths are not: Octane's result
	/// at its default step is thinner than at a fine one (docs/roadmap.md, "Known faults in translation").
	//----------------------------------------------------------------------------------------
	maxon::Result<NodeOutput> Medium(cinema::BaseShader* medium, const OctaneMediumInputs& inputs);

	//----------------------------------------------------------------------------------------
	/// A medium linked into a surface's Medium (octane_medium.cpp, 0.4.0), measured against Octane's render inside glass:
	/// - Absorption and Scattering as Volume Coefficients inside the surface: per metre whatever the document's unit and the medium's
	///   step (measured: neither changes Octane's result inside a surface), absorption density x (1 - colour) with "Invert absorption"
	///   (else the colour), scattering density x colour with Henyey-Greenstein's phase, a Texture Emission 7 x its power x colour per
	///   metre (not times the density); constants only (a texture is named);
	/// - Random Walk as the Principled BSDF's subsurface (a look-alike): its albedo taken as the single-scatter albedo (Blender's
	///   colour found by inverting Cycles' van de Hulst mapping, lowered as Octane's walk ending at its default depth darkens it), its
	///   mean free path min(radius, 1) / density per channel in metres, its bias as a backward anisotropy;
	/// - a Scattering medium under a diffuse transmission (@p diffuseTransmission) or dense (a scattering of 10 per metre or more) as the
	///   subsurface too, from its coefficients, where @p subsurface allows (a surface that can scatter below itself; where it does not, a
	///   Random Walk comes back as OctaneSurfaceMedium::subsurface without values, for the caller to name);
	/// - a Volume Medium as in a volume object without a grid (Medium); any other kind named.
	//----------------------------------------------------------------------------------------
	maxon::Result<OctaneSurfaceMedium> SurfaceMedium(cinema::BaseShader* medium, maxon::Bool diffuseTransmission, maxon::Bool subsurface = true);

	//----------------------------------------------------------------------------------------
	/// A Displacement node linked into a material's Displacement (octane_emission.cpp, 0.4.0) as Blender's Displacement
	/// node, which moves the points the mesh has (and a bump between them), as the classic material's displacement does. Invalid
	/// (named) for another kind or when it moves nothing.
	//----------------------------------------------------------------------------------------
	maxon::Result<OctaneDisplacement> Displacement(cinema::BaseShader* shader);

	/// The Volume and Displacement of the material an object wears (0.4.0): set by the reader of that material (not of
	/// one inside another), read by BuildOctaneSurface for the Material Output.
	void SetVolume(const NodeOutput& volume) { _volume = volume; }
	const NodeOutput& GetVolume() const { return _volume; }
	void SetDisplacement(const NodeOutput& displacement) { _displacement = displacement; }
	const NodeOutput& GetDisplacement() const { return _displacement; }
	/// The material an object wears, whose Volume and Displacement count: this material unless the shaders are those of a part inside
	/// another material (a Mix material's slot, which has shaders of its own for its console lines), which says so through SetWorn.
	const cinema::BaseList2D* GetWorn() const { return _worn; }
	void SetWorn(const cinema::BaseList2D* worn) { _worn = worn; }

	/// Counts this reader's work with @p outer's, the reader of the material this one is inside of: a loop through both is seen, and
	/// OCTANE_VISITS_MAXIMUM is for both together.
	void ShareWork(const OctaneShaders& outer) { _work = outer._work; }

	//----------------------------------------------------------------------------------------
	/// While it lives, @p node (a shader, a Material Layer or a material) is being read: it stands in the chain, in which a second visit
	/// to the same node is a loop. A visit that is a loop or comes after OCTANE_VISITS_MAXIMUM others must read nothing; the caller names
	/// it.
	//----------------------------------------------------------------------------------------
	class Visit
	{
	public:
		Visit(const OctaneShaders& shaders, const cinema::BaseList2D* node);
		~Visit();

		/// True when @p node is being read already: it is linked, through others, into itself.
		maxon::Bool IsLoop() const { return _loop; }
		/// True when the material has used up its visits.
		maxon::Bool IsSpent() const { return _spent; }

	private:
		OctaneWork& _work;
		maxon::Bool _loop = false;
		maxon::Bool _spent = false;
		maxon::Bool _listed = false;   ///< it stands in the chain
	};

	/// Names, once, that OCTANE_VISITS_MAXIMUM is reached.
	void NameSpent();

	/// An Octane colour as Blender calculates with it: Octane takes a stored colour as linear Rec.709 whatever the document's
	/// colour settings (measured), so it is brought into the render space (DocumentColors::FromRec709).
	cinema::Vector Color(const cinema::Vector& stored) const;

	/// Names @p text in the console as "Material "<name>": <text>" (or the label given), once per material.
	void NotTranslated(const maxon::String& text);

	/// True when @p type is one of Octane's shader plugins (OCTANE_SHADERS, scene/octane_ids.h).
	static maxon::Bool IsOctaneShader(maxon::Int32 type);

	MaterialExporter& GetExporter() const { return _exporter; }
	NodeGraph& GetGraph() const { return _graph; }
	const cinema::BaseMaterial* GetMaterial() const { return _material; }

	// --- small node helpers the surfaces use as well
	/// A colour as a node (Combine Color).
	maxon::Result<NodeOutput> Constant(const cinema::Vector& color);
	/// Blender's Math node: @p a (an output) @p operation @p b (a number).
	maxon::Result<NodeOutput> Math(const maxon::Char* operation, const NodeOutput& a, maxon::Float64 b);
	/// One number of a colour: RGB to BW (Blender's own weights).
	maxon::Result<NodeOutput> Gray(const NodeOutput& color);
	/// A colour of linear Rec.709 computed in nodes, brought into the render space (three dot products; nothing in a Basic document).
	maxon::Result<NodeOutput> ToRenderSpace(const NodeOutput& rec709);
	/// The other way: a colour of the render space (an image Blender converted on loading, a Cinema 4D shader) in linear Rec.709.
	maxon::Result<NodeOutput> ToRec709(const NodeOutput& rendered);
	/// @p a and @p b mixed by @p factor on colours (Mix, RGBA, factor not clamped); @p a and @p b may be outputs or, when
	/// invalid, the constants beside them. @p factorOut, when valid, takes the factor's place: its grey, held to 0..1.
	maxon::Result<NodeOutput> MixColor(maxon::Float64 factor, const NodeOutput& a, const cinema::Vector& aValue, const NodeOutput& b,
		const cinema::Vector& bValue, const NodeOutput& factorOut = NodeOutput());

private:
	//----------------------------------------------------------------------------------------
	/// Where the walk is: the channel it serves, how its images are read, and what a Triplanar or UVW Transform above asks of the
	/// textures below it.
	//----------------------------------------------------------------------------------------
	struct Walk
	{
		maxon::Bool colorData = true;
		const maxon::Char* channel = "";
		maxon::Bool normalMap = false;
		maxon::Int depth = 0;
		NodeOutput lookup;                            ///< UV coordinates a Triplanar gives the textures below it; invalid: their own
		cinema::BaseShader* uvwTransforms[4] = {};    ///< the Transforms of the UVW Transform nodes above, the nearest last
		maxon::Int uvwCount = 0;
	};

	/// The value of @p shader in linear Rec.709 (or numbers); invalid (named) when it cannot be translated.
	maxon::Result<OctaneValue> Evaluate(cinema::BaseShader* shader, const Walk& walk);
	/// What is linked into @p owner's link @p linkId, or @p empty (Octane's value for an empty pin, measured per kind) when
	/// nothing is or it cannot be translated.
	maxon::Result<OctaneValue> Pin(cinema::BaseList2D* owner, maxon::Int32 linkId, const Walk& walk, const cinema::Vector& empty);
	/// A float parameter with a link beside it: the link's value, else the float.
	maxon::Result<OctaneValue> PinNumber(cinema::BaseList2D* owner, maxon::Int32 valueId, maxon::Int32 linkId, const Walk& walk, maxon::Float64 fallback);
	/// The next level of the walk.
	static Walk Deeper(const Walk& walk) { Walk next = walk; ++next.depth; return next; }

	// --- the kinds (octane_nodes.cpp)
	maxon::Result<OctaneValue> RgbSpectrum(cinema::BaseShader* shader);
	maxon::Result<OctaneValue> FloatTexture(cinema::BaseShader* shader);
	/// Mix: (1 - t) texture 1 + t texture 2, t per component; Cosine Mix with t through (1 - cos pi t) / 2.
	maxon::Result<OctaneValue> MixTexture(cinema::BaseShader* shader, const Walk& walk, maxon::Bool cosine);
	/// Multiply, Add, Subtract: per component, not clamped.
	maxon::Result<OctaneValue> Arithmetic(cinema::BaseShader* shader, const Walk& walk, maxon::Int32 kind);
	maxon::Result<OctaneValue> InvertTexture(cinema::BaseShader* shader, const Walk& walk);
	maxon::Result<OctaneValue> ClampTexture(cinema::BaseShader* shader, const Walk& walk);
	/// Comparison: A against B by their luminance, then "if true" or "if false".
	maxon::Result<OctaneValue> Comparison(cinema::BaseShader* shader, const Walk& walk);
	maxon::Result<OctaneValue> ChannelPicker(cinema::BaseShader* shader, const Walk& walk);
	maxon::Result<OctaneValue> ChannelMerger(cinema::BaseShader* shader, const Walk& walk);
	maxon::Result<OctaneValue> ChannelMapper(cinema::BaseShader* shader, const Walk& walk);
	maxon::Result<OctaneValue> ChannelInverter(cinema::BaseShader* shader, const Walk& walk);
	/// Random Color: a look-alike, a colour per object (and per copy) from Blender's own random number.
	maxon::Result<OctaneValue> RandomColor(cinema::BaseShader* shader);
	/// The Octane Object tag's instance ID of what wears the material (0.5.0): the object property OBJECT_OCTANE_INSTANCE_ID.
	maxon::Result<OctaneValue> InstanceId();
	/// Instance Range (0.5.0): the instance ID over the maximum, counted round past it; Instance Highlight: its highlight colour where
	/// the ID is the node's, else its regular colour.
	maxon::Result<OctaneValue> InstanceRange(cinema::BaseShader* shader);
	maxon::Result<OctaneValue> InstanceHighlight(cinema::BaseShader* shader, const Walk& walk);
	/// A Cinema 4D shader (or another plugin's) in an Octane channel: ShaderTranslator, on the texture tag's placement.
	maxon::Result<OctaneValue> CinemaShader(cinema::BaseShader* shader, const Walk& walk);

	// --- octane_color.cpp
	/// Color Correction in Octane's order (measured): invert, hue, saturation, brightness, gamma, contrast, gain and exposure,
	/// then mixed with the input by the mask.
	maxon::Result<OctaneValue> ColorCorrection(cinema::BaseShader* shader, const Walk& walk);
	/// Gradient map: its gradient at the luminance of its input (at 0.5 without one), with Octane's interpolations.
	maxon::Result<OctaneValue> GradientTexture(cinema::BaseShader* shader, const Walk& walk);
	/// A Cinema 4D gradient as Octane looks it up at @p t (0 constant, 1 linear, 2 smooth step, 3 Hermite), in linear Rec.709: the Gradient
	/// map's and the Volume Gradient's. Invalid without knots.
	maxon::Result<OctaneValue> GradientRamp(const cinema::Gradient* gradient, maxon::Int32 interpolation, const OctaneValue& t);

	/// Octane's contrast curve on a grey: 0.5 + 0.5 tanh(k (2x - 1)) / tanh(k) (the Color Correction's and the Noise texture's, each
	/// with its own k).
	maxon::Result<OctaneValue> SCurve(const OctaneValue& x, maxon::Float64 k);

	// --- octane_noise.cpp
	/// The UV coordinates a procedural texture reads, as Checks reads them: the texture tag's placement and the texture's Projection,
	/// then the UVW Transforms above and its own Transform (@p transformId, or NOTOK) about the UV origin.
	maxon::Result<NodeOutput> ProceduralUv(cinema::BaseShader* shader, maxon::Int32 transformId, maxon::Int32 projectionId, const Walk& walk);
	/// One octave of the Noise texture's type @p kind (NOISE_TYPE_TURBULENCE, _CIRCULAR, _CHIPS) at @p at, and Octane's normalised sum of
	/// @p octaves of them at twice the frequency each, weighted by @p omega.
	maxon::Result<OctaneValue> Octave(maxon::Int32 kind, const NodeOutput& at);
	maxon::Result<OctaneValue> OctaveSum(maxon::Int32 kind, const NodeOutput& at, maxon::Int octaves, maxon::Float64 omega);
	/// What follows a noise in Octane (measured): the contrast (the Noise texture's S-curve), x^gamma, invert, times the power.
	maxon::Result<OctaneValue> NoiseOutput(const OctaneValue& value, maxon::Float64 contrast, maxon::Float64 gamma, maxon::Bool invert, const OctaneValue& power);
	/// Noise, Turbulence, Marble, Ridged fractal, the Cinema 4D noise: look-alikes on the UV map.
	maxon::Result<OctaneValue> NoiseTexture(cinema::BaseShader* shader, const Walk& walk);
	maxon::Result<OctaneValue> TurbulenceTexture(cinema::BaseShader* shader, const Walk& walk);
	maxon::Result<OctaneValue> MarbleTexture(cinema::BaseShader* shader, const Walk& walk);
	maxon::Result<OctaneValue> RidgedFractal(cinema::BaseShader* shader, const Walk& walk);
	maxon::Result<OctaneValue> CinemaNoise(cinema::BaseShader* shader, const Walk& walk);
	/// The Sine wave of @p type (0 sine, 1 triangle, 2 saw): one period across the UV map along U.
	maxon::Result<OctaneValue> SineWave(cinema::BaseShader* shader, const Walk& walk, maxon::Int32 type);

	// --- octane_geometry.cpp
	/// Dirt and Curvature as Blender's Ambient Occlusion (look-alikes), W coordinate, Polygon side.
	maxon::Result<OctaneValue> DirtTexture(cinema::BaseShader* shader, const Walk& walk);
	maxon::Result<OctaneValue> CurvatureTexture(cinema::BaseShader* shader, const Walk& walk);
	maxon::Result<OctaneValue> WCoordinate();
	maxon::Result<OctaneValue> PolygonSide(cinema::BaseShader* shader);

	// --- octane_medium.cpp
	/// A Volume Gradient (@p ramp) at @p value over its maximum, in linear Rec.709; @p value invalid stands for 1. Invalid (named) for
	/// another shader: the medium has no ramp then.
	maxon::Result<OctaneValue> VolumeRamp(cinema::BaseShader* ramp, const NodeOutput& value);
	/// A colour of the medium: its link (an Octane texture looked up at @p walk's place; a Cinema 4D shader is named) or its value.
	maxon::Result<OctaneValue> MediumColor(cinema::BaseShader* medium, maxon::Int32 valueId, maxon::Int32 linkId, const Walk& walk, const maxon::Char* channel,
		const cinema::Vector& fallback);

	// --- octane_placement.cpp
	maxon::Result<OctaneValue> ImageTexture(cinema::BaseShader* shader, const Walk& walk);
	/// What an image node read (Octane's Image Texture, a MaterialX image), for ImageNodes.
	struct ImageRead
	{
		maxon::String image;                 ///< the image's id (MaterialExporter::GetFileImageIdAs)
		maxon::Bool managed = true;          ///< Blender converts the file into its working space: brought back into Rec.709
		maxon::Bool decodeHere = false;      ///< sRGB decoded in nodes, after an invert of the file's numbers
		maxon::Bool invert = false;          ///< 1 - the value
		maxon::Bool invertFirst = false;     ///< the invert is of the file's numbers, before they are decoded
		maxon::Float64 gamma = 1.0;          ///< the legacy gamma
		maxon::Int32 borderU = 0;            ///< along U: 0 wrap, 1 and 2 @p fill outside the UV square, 3 clamp, 4 mirror
		maxon::Int32 borderV = 0;            ///< along V
		cinema::Vector fill;                 ///< the colour outside the picture (linear Rec.709)
		maxon::Int32 type = 0;               ///< 0 the colour, 1 one number of it, 2 the alpha
		NodeOutput at;                       ///< where it is looked up; invalid: the UV map
		maxon::Bool box = false;             ///< @p at is the point of a box projection
		maxon::Bool clip = false;            ///< the texture tag's "Tile" is off
		const maxon::Char* channel = "";     ///< the channel, for the console
	};
	/// The Image Texture node of @p read with its border modes per direction, the fill outside, the invert and the gamma, in linear
	/// Rec.709 (the second half of ImageTexture, which a MaterialX image shares).
	maxon::Result<OctaneValue> ImageNodes(const ImageRead& read);
	/// Where a texture of the UV map looks up: the Triplanar's coordinates above, or the texture tag's projection, offset and tiles
	/// and then the texture's Projection, its own Transform and those of UVW Transform nodes above. @p box turns true for a box
	/// projection (Blender's box projection of images), @p clip for the tag's "Tile" off. Invalid: the UV map as it is.
	maxon::Result<NodeOutput> Placement(cinema::BaseShader* texture, maxon::Int32 transformId, maxon::Int32 projectionId, const Walk& walk,
		maxon::Bool& box, maxon::Bool& clip);
	/// @p uv moved by a Transform shader as Octane looks a texture up through it: R(-rz) (uv - c - t) / s + c about the centre @p c
	/// (an Image Texture's is the middle of the UV square, 0.5; Checks' the origin, 0; both measured); the 3D types with all three
	/// axes. Invalid @p uv: the UV map.
	maxon::Result<NodeOutput> ApplyTransform(const NodeOutput& uv, cinema::BaseShader* transform, const Walk& walk, maxon::Float64 centre = 0.5);
	/// A Texture Projection other than the UV map: its coordinates (box, spherical, cylindrical, XYZ to UVW); invalid (named) for
	/// the kinds not translated.
	maxon::Result<NodeOutput> Projection(cinema::BaseShader* projection, const Walk& walk, maxon::Bool& box);
	maxon::Result<OctaneValue> UvwTransform(cinema::BaseShader* shader, const Walk& walk);
	maxon::Result<OctaneValue> Triplanar(cinema::BaseShader* shader, const Walk& walk);
	maxon::Result<OctaneValue> Checks(cinema::BaseShader* shader, const Walk& walk);
	maxon::Result<OctaneValue> Falloff(cinema::BaseShader* shader, const Walk& walk);

	// --- octane_materialx_nodes.cpp
	/// A generic Octane Shader (OCTANE_GENERIC_SHADER) that is a MaterialX texture node, by its node type: 92 of Octane's
	/// 145 kinds as Blender nodes (the arithmetic, constants and images with their colour space, texture coordinates and placement,
	/// ramps and splits, the noises as look-alikes, position and normal, compositing, conditionals, colour corrections, the roughness
	/// helpers), each as MaterialX defines it, which Octane follows (measured). Its inputs are read by pin id (octane_pins.h). The
	/// other 53 kinds, and a generic shader of any other node type, are named and invalid.
	maxon::Result<OctaneValue> MaterialXTexture(cinema::BaseShader* shader, const Walk& walk);
	/// The reader of one MaterialX texture node (octane_materialx_nodes.cpp), which uses the walk and the values in nodes below.
	friend class MaterialXNode;

	// --- values in nodes (constants folded)
	/// A value as a node output (a constant becomes a Combine Color node).
	maxon::Result<NodeOutput> Output(const OctaneValue& value);
	/// Blender's Vector Math node on two or three values: ADD, SUBTRACT, MULTIPLY, DIVIDE, MULTIPLY_ADD, MINIMUM, MAXIMUM, folded.
	maxon::Result<OctaneValue> VectorMath(const maxon::Char* operation, const OctaneValue& a, const OctaneValue& b, const OctaneValue& c = OctaneValue());
	/// (1 - t) a + t b per component (t a colour or a grey), not clamped.
	maxon::Result<OctaneValue> Lerp(const OctaneValue& t, const OctaneValue& a, const OctaneValue& b);
	/// The dot product of a value with constant @p weights, as a grey (Rec.709's luminance with its weights).
	maxon::Result<OctaneValue> Dot(const OctaneValue& a, const cinema::Vector& weights);
	/// One component (0, 1, 2) as a grey, and three greys as a colour.
	maxon::Result<OctaneValue> Component(const OctaneValue& a, maxon::Int index);
	maxon::Result<OctaneValue> Combine(const OctaneValue& x, const OctaneValue& y, const OctaneValue& z);
	/// Blender's Math node on greys, folded where constant (Blender's own operations: POWER, COSINE, LESS_THAN, ...).
	maxon::Result<OctaneValue> ScalarMath(const maxon::Char* operation, const OctaneValue& a, const OctaneValue& b = OctaneValue(), const OctaneValue& c = OctaneValue());
	/// A colour converted by one of the channel nodes' conversions (1 RGB to HSV, 2 HSV to RGB, 3 RGB to HSL, 4 HSL to RGB, 9 RGB to
	/// XYZ, 10 XYZ to RGB); invalid for one not translated (xyY), which @p label then names.
	maxon::Result<OctaneValue> Convert(const OctaneValue& a, maxon::Int32 conversion, const Walk& walk, const maxon::Char* label);
	/// The Rec.709 luminance weights (0.2126, 0.7152, 0.0722), measured: Octane's saturation, gradient input and comparison use them.
	static cinema::Vector Luminance() { return cinema::Vector(0.2126, 0.7152, 0.0722); }

	MaterialExporter& _exporter;
	NodeGraph& _graph;
	const cinema::BaseMaterial* _material;     ///< nullptr for shaders of something that is no material
	maxon::String _name;                       ///< the material's (or the owner's) name
	maxon::String _label;                      ///< what starts the console's lines
	maxon::BaseArray<maxon::String> _said;     ///< what NotTranslated() named already
	NodeOutput _volume;                        ///< the worn material's Volume (SetVolume)
	NodeOutput _displacement;                  ///< the worn material's Displacement (SetDisplacement)
	const cinema::BaseList2D* _worn = _material; ///< the material an object wears (SetWorn)
	OctaneWork _ownWork;                       ///< used unless ShareWork() was called
	OctaneWork* _work = &_ownWork;             ///< the work this reader counts in
};

} // namespace cyclesrender

#endif // CYCLESRENDER_OCTANE_NODES_H__
