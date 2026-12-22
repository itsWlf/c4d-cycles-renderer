// SPDX-License-Identifier: Apache-2.0
// Node materials through Cinema 4D's material exchange (exchange_material.h): the material is
// asked to describe itself as a Standard Surface, and a Principled BSDF is built from that.

#include "c4d.h"
#include "c4d_basematerial.h"
#include "maxon/datadescription_nodes.h"
#include "maxon/derived_nodeattributes.h"
#include "maxon/graph.h"
#include "maxon/material/datadescription_material_standard_surface.h"
#include "maxon/material/materialexport.h"
#include "maxon/material/materialparameter.h"
#include "maxon/nodesgraph.h"

#include "../sdk_compat.h"
#include "exchange_material.h"
#include "material_export.h"

// Defined with the video post (videopost/cycles_videopost.cpp).
extern maxon::Bool g_cyclesRenderLogCalls;

namespace cyclesrender
{

namespace surface = maxon::MATERIAL::PORTBUNDLE::STANDARDSURFACE;

// One entry of the description: its value, and its texture if it has one.
template <typename TYPE> struct Entry
{
	TYPE value;
	NodeOutput texture;
	maxon::Bool written = false;   ///< the material's exporter set it; false: it is the description's own default
};

// The sRGB curve undone (IEC 61966-2-1), also above 1.
static maxon::Float64 UndoSrgbCurve(maxon::Float64 value)
{
	return value <= 0.04045 ? value / 12.92 : maxon::Pow((value + 0.055) / 1.055, 2.4);
}

//----------------------------------------------------------------------------------------
// Whether this Cinema 4D's exchange hands a Standard node material's colours and pictures over with the sRGB curve applied.
// Measured (with the test hook's "exchange", ipr/ipr_testhook.h; 16 materials in an OCIO document, a Basic
// one with Linear Workflow and one without: the document's colour management changes nothing):
//
//                                        2024.5.1                2026.3.4 and 2027.0.0
//   a colour port (0.9, 0.05, 0.05)      (0.9, 0.05, 0.05)       (0.955, 0.248, 0.248): the curve
//   a picture of sRGB 40, 200, 60        0.021, 0.578, 0.045     0.157, 0.784, 0.235: the file's own numbers
//   (a picture of one colour arrives as a constant of those values, not as a picture)
//   a Noise in a roughness, its mean     0.504                   0.728: the curve, on data too
//   a number port (roughness 0.7)        0.7                     0.7
//
// So where the curve is applied, it is on every colour and on every picture, data included, and not on a number typed into a
// port. The description says nothing about it (no instruction, and none of its fields differs), so it is measured once per
// session: a Standard node material with a diffuse colour of 0.5 grey is described, and 0.5 comes back as 0.5 or as 0.735. If that
// fails, the Cinema 4D version decides (2024: no curve; later: the curve). In 2025.3.3 this measurement, run in a render of
// its Commandline, said "the curve" (the default colour 0.604 came back as 0.8); the table above was not made with it.
//----------------------------------------------------------------------------------------
static maxon::Result<maxon::Bool> MeasureExchangeCurve()
{
	iferr_scope;
	// In a document of its own: a material that is in none is described as the description's defaults (measured, 2027).
	cinema::AutoAlloc<cinema::BaseDocument> own;
	cinema::BaseMaterial* material = cinema::BaseMaterial::Alloc(Mmaterial);
	if (!own || !material)
	{
		cinema::BaseMaterial::Free(material);
		return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
	}
	own->InsertMaterial(material);
	const maxon::Id space("net.maxon.nodespace.standard");
	cinema::NodeMaterial* const nodes = static_cast<cinema::NodeMaterial*>(material);
	nodes->CreateDefaultGraph(space) iferr_return;
	const maxon::nodes::NodesGraphModelRef model = nodes->GetGraph(space) iferr_return;
	if (!model)
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, "no Standard node graph"_s);
	maxon::GraphTransaction transaction = model.BeginTransaction() iferr_return;
	maxon::Bool set = false;
	model.GetViewRoot().GetInnerNodes(maxon::NODE_KIND::NODE, false, [&set](const maxon::GraphNode& node) -> maxon::Result<maxon::Bool>
		{
			iferr_scope;
			const maxon::IdAndVersion asset = OptOrDefault(node.GetValue<decltype(maxon::nodes::AssetId)>()) iferr_return;
			if (asset.Get<0>() != maxon::Id("net.maxon.render.node.bsdf"))
				return true;
			const maxon::GraphNode inputs = node.GetInputs() iferr_return;
			const maxon::GraphNode color = inputs.FindChild(maxon::Id("color")) iferr_return;
			if (color.IsValid())
			{
				color.SetPortValue(maxon::ColorA(0.5, 0.5, 0.5, 1.0)) iferr_return;
				set = true;
			}
			return false;
		}) iferr_return;
	transaction.Commit() iferr_return;
	if (!set)
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, "the default graph has no BSDF node with a colour"_s);

	maxon::DataDictionary config;
	maxon::material::MaterialTypesMap types;
	types.Insert(surface::GetId(), maxon::material::MaterialTypeSupport::DIRECT) iferr_return;
	config.Set(maxon::material::EXPORT::CONFIG::MATERIALTYPESWITHSUPPORT, std::move(types)) iferr_return;
	config.Set(maxon::material::EXPORT::CONFIG::NODESPACEID, space) iferr_return;
	config.Set(maxon::material::EXPORT::CONFIG::TEXTUREDIMENSIONS, maxon::IntVector2d(4, 4)) iferr_return;
	config.Set(maxon::material::EXPORT::CONFIG::TEXTURESUPPORT, maxon::material::EXPORT::TextureSupport::TEXTUREBUFFER) iferr_return;
	const maxon::material::MaterialExchangeData data = maxon::material::MaterialExportInterface::Export(*material, config) iferr_return;
	const maxon::material::TypedConstantParameter<maxon::Color> color =
		maxon::material::ParameterStorageInterface::Extract<maxon::Color>(data._parameters, surface::BASE_COLOR) iferr_return;
	const maxon::Float64 grey = color._value.r;
	// 0.5 as set; or, where the port did not take the value (measured in a render's thread of 2025's Commandline), the default
	// graph's own diffuse colour, which is stored as 0.604 (sRGB 0.8) in 2024 to 2027.
	if (maxon::Abs(grey - 0.5) < 0.02 || maxon::Abs(grey - 0.604) < 0.02)
		return false;
	if (maxon::Abs(grey - 0.7354) < 0.02 || maxon::Abs(grey - 0.8) < 0.02)
		return true;
	return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, FormatString("a colour of 0.5 came back as @", grey));
}

static maxon::AtomicInt32 g_exchangeCurve;   // 0: not measured yet; 1: no curve; 2: the curve; by the version, the measurement having failed: 3: no curve; 4: the curve

maxon::Bool ExchangeAppliesSrgbCurve(maxon::Bool* measured)
{
	maxon::Int32 state = g_exchangeCurve.Get();
	if (state == 0)
	{
		iferr (const maxon::Bool curve = MeasureExchangeCurve())
		{
			if (g_cyclesRenderLogCalls)
				ApplicationOutput("Cycles Render: the material exchange's colours could not be measured: @", err);
			// Not measured: by the version (sdk_compat.h). 2024.5.1 has none, 2025.3.3, 2026.3.4 and 2027.0.0 have it (the table above).
			state = CYCLESRENDER_EXCHANGE_CURVE_BY_VERSION ? 4 : 3;
		}
		else
		{
			state = curve ? 2 : 1;
		}
		g_exchangeCurve.Set(state);
	}
	if (measured)
		*measured = state <= 2;
	return state == 2 || state == 4;
}

// Reads the entries of one exchange description: each value, and its texture as an Image Texture node added to the graph.
class ExchangeReader
{
public:
	/// @param[in] standard  A Standard node material's description: its colours and pictures are read by what was measured of them.
	///                      False (any other material's): every value as it arrives (not measured).
	/// @param[in] curve     Its colours and pictures carry the sRGB curve (ExchangeAppliesSrgbCurve), which is undone.
	/// @param[in] materialName  For the console's lines.
	ExchangeReader(MaterialExporter& exporter, NodeGraph& graph, const maxon::material::MaterialExchangeData& data, maxon::Bool standard, maxon::Bool curve,
		const maxon::String& materialName)
		: _exporter(exporter), _graph(graph), _data(data), _standard(standard), _curve(standard && curve), _materialName(materialName) { }

	/// The entry @p id of the description; @p fallback when the description has none.
	/// @param[in] colorData  The entry is a colour: a file it names is read as one (false: as data).
	/// @param[in] encoded  The entry's picture carries the curve where the description's pictures do; false for the normal,
	///                     whose picture arrives as it is in every version (measured: 0.169, 0.226, 0.245 in 2024 and 2027 alike).
	template <typename TYPE, typename KEY> maxon::Result<Entry<TYPE>> Read(KEY&& id, const TYPE& fallback, maxon::Bool colorData, maxon::Bool encoded = true)
	{
		iferr_scope;

		Entry<TYPE> entry;
		entry.value = fallback;
		iferr (const maxon::material::TypedConstantParameter<TYPE> parameter = maxon::material::ParameterStorageInterface::Extract<TYPE>(_data._parameters, id))
			return entry;
		entry.value = parameter._value;
		// Measured (2024 and 2027): what the material's exporter sets carries a time stamp; the rest are the description's defaults
		// (a Standard node material sets 10 to 13 of the 42).
		entry.written = parameter._dynamicTimestamp != 0;

		const auto* const texture = _data._textures.Find(parameter._id);
		if (!texture)
			return entry;
		const maxon::Data& textureData = texture->GetValue();
		maxon::String image;
		maxon::Bool isFile = false;
		maxon::Bool isPicture = false;
		ifnoerr (const maxon::material::ImageReference& reference = textureData.Get<maxon::material::ImageReference>())
		{
			isFile = true;
			isPicture = true;
			// (As every file a material names: an image of the Asset Browser is copied out, MaterialExporter::ResolveImageUrl.)
			maxon::String problem;
			const maxon::String path = _exporter.ResolveImageUrl(reference._absolutePath, problem) iferr_return;
			if (problem.IsPopulated())
				_exporter.Warn(FormatString("Material \"@\": @", _materialName, problem));
			if (path.IsPopulated())
			{
				image = _exporter.GetFileImageId(path, colorData) iferr_return;
			}
		}
		if (!isFile)
		{
			ifnoerr (const maxon::material::TextureBuffer& buffer = textureData.Get<maxon::material::TextureBuffer>())
			{
				if (buffer._pixels.GetPointer())
				{
					isPicture = true;
					image = PixelImage(*buffer._pixels, maxon::Int32(buffer._dimensions.x), maxon::Int32(buffer._dimensions.y), encoded) iferr_return;
				}
			}
		}
		if (image.IsPopulated())
		{
			const maxon::Int node = _graph.Add("ShaderNodeTexImage") iferr_return;
			_graph.SetProperty(node, "image", image);
			entry.texture = NodeOutput { node, "Color"_s };
		}
		else if (isPicture)
		{
			_exporter.Warn(FormatString("Material \"@\": a picture of Cinema 4D's description of it could not be read or written; the plain value beside it is used.", _materialName));
		}
		return entry;
	}

	/// A colour of the description as the renderers calculate with it: the curve undone where the description carries it, which
	/// gives the colour as its port stores it, and that taken in like any colour parameter (DocumentColors::Input).
	cinema::Vector Color(const maxon::Color& color) const
	{
		if (!_standard)
			return cinema::Vector(color.r, color.g, color.b);
		if (!_curve)
			return _exporter.GetColors().Input(cinema::Vector(color.r, color.g, color.b));
		return _exporter.GetColors().Input(cinema::Vector(UndoSrgbCurve(color.r), UndoSrgbCurve(color.g), UndoSrgbCurve(color.b)));
	}

private:
	// A picture of the description, as the values Blender is to calculate with ("Non-Color"): with the curve undone where the
	// description carries it, on colours and data alike. A colour picture's values are then what the Standard renderer shows,
	// with no conversion into the render space (measured in an ACEScg document of 2024, 2026 and 2027: a card
	// with a file of sRGB 40, 200, 60 in its diffuse colour renders 0.0212, 0.5776, 0.0452 under a white light, the file's
	// numbers decoded and nothing else).
	maxon::Result<maxon::String> PixelImage(const maxon::BaseArray<maxon::Vector4d32>& pixels, maxon::Int32 width, maxon::Int32 height, maxon::Bool encoded)
	{
		iferr_scope;
		if (!_curve || !encoded)
			return _exporter.GetPixelImageId(pixels, width, height);
		maxon::BaseArray<maxon::Vector4d32> linear;
		linear.CopyFrom(pixels) iferr_return;
		for (maxon::Vector4d32& pixel : linear)
		{
			pixel.x = maxon::Float32(UndoSrgbCurve(pixel.x));
			pixel.y = maxon::Float32(UndoSrgbCurve(pixel.y));
			pixel.z = maxon::Float32(UndoSrgbCurve(pixel.z));
		}
		return _exporter.GetPixelImageId(linear, width, height);
	}

	MaterialExporter& _exporter;
	NodeGraph& _graph;
	const maxon::material::MaterialExchangeData& _data;
	maxon::Bool _standard;
	maxon::Bool _curve;
	maxon::String _materialName;
};

// What a Standard node material's graph holds that its exchange description has no place for or describes wrongly (0.4.0;
// measured with the test hook's "exchange", ipr/ipr_testhook.h): a displacement, a diffuse layer's roughness
// and a reflecting layer's anisotropy are not in the description at all; a reflecting layer without a Fresnel on top (a metal)
// is described as a diffuse surface of the layer's colour with metalness 0 and specular 0.
namespace
{
struct StandardGraphFacts
{
	maxon::Bool displacement = false;
	maxon::Bool diffuseRoughness = false;
	maxon::Bool anisotropy = false;
	maxon::Bool blur = false;                 ///< the transparency's blurriness
	maxon::Bool metal = false;                ///< the topmost active layer is a reflecting BSDF without a dielectric Fresnel, at full strength
	maxon::Float64 metalRoughness = 0.0;
	maxon::Bool metalRoughnessWired = false;
};
} // namespace

// Whether anything is wired into the port; false for a port the node has not.
static maxon::Result<maxon::Bool> IsWired(const maxon::GraphNode& port)
{
	iferr_scope;
	maxon::Bool wired = false;
	if (!port.IsValid())
		return false;
	port.GetConnections(maxon::PORT_DIR::INPUT, [&wired](const maxon::GraphConnection&) -> maxon::Result<maxon::Bool>
		{
			wired = true;
			return false;
		}) iferr_return;
	return wired;
}

// The node whose output is wired into the port; invalid when nothing is.
static maxon::Result<maxon::GraphNode> WiredNode(const maxon::GraphNode& port)
{
	iferr_scope;
	maxon::GraphNode output;
	if (!port.IsValid())
		return output;
	port.GetConnections(maxon::PORT_DIR::INPUT, [&output](const maxon::GraphConnection& connection) -> maxon::Result<maxon::Bool>
		{
			output = connection.first;
			return false;
		}) iferr_return;
	if (!output.IsValid())
		return output;
	return output.GetAncestor(maxon::NODE_KIND::NODE);
}

// The number set on a port; @p fallback when the port is missing or holds none.
static maxon::Float64 PortFloat(const maxon::GraphNode& port, maxon::Float64 fallback)
{
	if (!port.IsValid())
		return fallback;
	iferr (const maxon::Opt<const maxon::Float&> value = port.GetEffectivePortValue<maxon::Float>())
		return fallback;
	return value ? maxon::Float64(*value) : fallback;
}

// The id a port of a BSDF node holds (its type, its Fresnel), as text; empty when it cannot be read.
static maxon::String PortIdText(const maxon::GraphNode& port)
{
	if (!port.IsValid())
		return maxon::String();
	ifnoerr (const maxon::Opt<const maxon::InternedId&> interned = port.GetEffectivePortValue<maxon::InternedId>())
	{
		if (interned)
			return interned->ToString();
	}
	ifnoerr (const maxon::Opt<const maxon::Id&> id = port.GetEffectivePortValue<maxon::Id>())
	{
		if (id)
			return id->ToString();
	}
	return maxon::String();
}

// The asset a node is an instance of ("net.maxon.render.node.bsdf").
static maxon::Result<maxon::Id> AssetOf(const maxon::GraphNode& node)
{
	iferr_scope;
	const maxon::IdAndVersion asset = OptOrDefault(node.GetValue<decltype(maxon::nodes::AssetId)>()) iferr_return;
	return asset.Get<0>();
}

// A BSDF node that reflects (GGX, Beckmann, Phong, Ward, anisotropic) rather than scatters diffusely (Lambert, Oren-Nayar).
static maxon::Bool IsReflectingType(const maxon::String& type)
{
	maxon::Int at = 0;
	for (const maxon::Char* const part : { "ggx", "beckmann", "phong", "ward", "aniso" })
	{
		if (type.Find(maxon::String(part), &at))
			return true;
	}
	return false;
}

// The facts of a material's Standard node graph; all false when it has none. Reads the BSDF nodes that are wired into something
// and the Material node's displacement, blurriness and layers.
static maxon::Result<StandardGraphFacts> ReadStandardGraph(const cinema::BaseMaterial* material)
{
	iferr_scope;
	StandardGraphFacts facts;
	const cinema::NodeMaterial* const nodeMaterial = static_cast<const cinema::NodeMaterial*>(material);
	const maxon::nodes::NodesGraphModelRef model = nodeMaterial->GetGraph(maxon::Id("net.maxon.nodespace.standard")) iferr_return;
	if (!model)
		return facts;
	maxon::BaseArray<maxon::GraphNode> nodes;
	model.GetViewRoot().GetInnerNodes(maxon::NODE_KIND::NODE, false, [&nodes](const maxon::GraphNode& node) -> maxon::Result<maxon::Bool>
		{
			iferr_scope;
			nodes.Append(node) iferr_return;
			return true;
		}) iferr_return;
	for (const maxon::GraphNode& node : nodes)
	{
		const maxon::Id asset = AssetOf(node) iferr_return;
		const maxon::GraphNode inputs = node.GetInputs() iferr_return;
		if (asset == maxon::Id("net.maxon.render.node.bsdf"))
		{
			// Only a BSDF that is wired into something counts.
			maxon::Bool used = false;
			const maxon::GraphNode outputs = node.GetOutputs() iferr_return;
			const maxon::GraphNode result = outputs.FindChild(maxon::Id("result")) iferr_return;
			if (result.IsValid())
			{
				result.GetConnections(maxon::PORT_DIR::OUTPUT, [&used](const maxon::GraphConnection&) -> maxon::Result<maxon::Bool>
					{
						used = true;
						return false;
					}) iferr_return;
			}
			if (!used)
				continue;
			const maxon::GraphNode typePort = inputs.FindChild(maxon::Id("bsdftype")) iferr_return;
			const maxon::Bool reflecting = IsReflectingType(PortIdText(typePort));
			const maxon::GraphNode roughness = inputs.FindChild(maxon::Id("roughness")) iferr_return;
			const maxon::GraphNode anisotropy = inputs.FindChild(maxon::Id("anisotropy")) iferr_return;
			const maxon::Bool roughnessWired = IsWired(roughness) iferr_return;
			const maxon::Bool anisotropyWired = IsWired(anisotropy) iferr_return;
			if (!reflecting && (roughnessWired || PortFloat(roughness, 0.0) != 0.0))
				facts.diffuseRoughness = true;
			if (reflecting && (anisotropyWired || PortFloat(anisotropy, 0.0) != 0.0))
				facts.anisotropy = true;
			continue;
		}
		if (asset != maxon::Id("net.maxon.render.node.material"))
			continue;
		const maxon::GraphNode displacement = inputs.FindChild(maxon::Id("displacement")) iferr_return;
		facts.displacement = IsWired(displacement) iferr_return;
		const maxon::GraphNode blurriness = inputs.FindChild(maxon::Id("blurriness")) iferr_return;
		const maxon::Bool blurWired = IsWired(blurriness) iferr_return;
		facts.blur = blurWired || PortFloat(blurriness, 0.0) != 0.0;
		// The layers, the first on top: the topmost one that is active and has a BSDF.
		const maxon::GraphNode layers = inputs.FindChild(maxon::Id("bsdflayers")) iferr_return;
		maxon::BaseArray<maxon::GraphNode> slots;
		if (layers.IsValid())
		{
			layers.GetChildren([&slots](const maxon::GraphNode& child) -> maxon::Result<maxon::Bool>
				{
					iferr_scope;
					slots.Append(child) iferr_return;
					return true;
				}, maxon::NODE_KIND::INPORT) iferr_return;
		}
		for (const maxon::GraphNode& slot : slots)
		{
			const maxon::GraphNode layerPort = slot.FindChild(maxon::Id("bsdflayer")) iferr_return;
			const maxon::GraphNode bsdf = WiredNode(layerPort) iferr_return;
			if (!bsdf.IsValid())
				continue;
			const maxon::GraphNode activePort = slot.FindChild(maxon::Id("active")) iferr_return;
			maxon::Bool active = true;
			if (activePort.IsValid())
			{
				ifnoerr (const maxon::Opt<const maxon::Bool&> value = activePort.GetEffectivePortValue<maxon::Bool>())
				{
					if (value)
						active = *value;
				}
			}
			if (!active)
				continue;
			const maxon::Id bsdfAsset = AssetOf(bsdf) iferr_return;
			if (bsdfAsset != maxon::Id("net.maxon.render.node.bsdf"))
				break;
			const maxon::GraphNode bsdfInputs = bsdf.GetInputs() iferr_return;
			const maxon::GraphNode typePort = bsdfInputs.FindChild(maxon::Id("bsdftype")) iferr_return;
			const maxon::GraphNode fresnelPort = bsdfInputs.FindChild(maxon::Id("fresneltype")) iferr_return;
			const maxon::GraphNode strengthPort = slot.FindChild(maxon::Id("strength")) iferr_return;
			const maxon::Bool strengthWired = IsWired(strengthPort) iferr_return;
			const maxon::String fresnel = PortIdText(fresnelPort);
			if (IsReflectingType(PortIdText(typePort)) && (fresnel == "none"_s || fresnel == "conductor"_s) && !strengthWired && PortFloat(strengthPort, 1.0) >= 0.99)
			{
				const maxon::GraphNode roughness = bsdfInputs.FindChild(maxon::Id("roughness")) iferr_return;
				facts.metal = true;
				facts.metalRoughness = maxon::Clamp01(PortFloat(roughness, 0.0));
				facts.metalRoughnessWired = IsWired(roughness) iferr_return;
			}
			break;
		}
	}
	return facts;
}

maxon::Result<maxon::Bool> BuildExchangeSurface(MaterialExporter& exporter, NodeGraph& graph, cinema::BaseMaterial* material, NodeOutput& surfaceOutput)
{
	iferr_scope;

	// The node space the material is described from: one it has a graph in, if it is a node material (that of another
	// renderer: any it has); else the one active in the user interface.
	maxon::Id space = cinema::GetActiveNodeSpaceId();
	const cinema::NodeMaterial* const nodeMaterial = static_cast<const cinema::NodeMaterial*>(material);
	if (!nodeMaterial->HasSpace(space))
	{
		ifnoerr (const auto spaces = material->GetAllNimbusRefs())
		{
			for (const auto& entry : spaces)
			{
				space = entry.GetKey();
				break;
			}
		}
	}
	for (const maxon::Id& candidate : { maxon::Id("com.redshift3d.redshift4c4d.class.nodespace"), maxon::Id("net.maxon.nodespace.standard") })
	{
		if (nodeMaterial->HasSpace(candidate))
		{
			space = candidate;
			break;
		}
	}

	const maxon::Bool standard = space == maxon::Id("net.maxon.nodespace.standard");
	const maxon::Int32 size = exporter.GetBakeResolution();
	maxon::DataDictionary config;
	maxon::material::MaterialTypesMap types;
	types.Insert(surface::GetId(), maxon::material::MaterialTypeSupport::DIRECT) iferr_return;
	config.Set(maxon::material::EXPORT::CONFIG::MATERIALTYPESWITHSUPPORT, std::move(types)) iferr_return;
	config.Set(maxon::material::EXPORT::CONFIG::NODESPACEID, space) iferr_return;
	config.Set(maxon::material::EXPORT::CONFIG::TEXTUREDIMENSIONS, maxon::IntVector2d(size, size)) iferr_return;
	config.Set(maxon::material::EXPORT::CONFIG::TEXTURESUPPORT,
		maxon::material::EXPORT::TextureSupport::TEXTUREBUFFER | maxon::material::EXPORT::TextureSupport::IMAGEREFERENCE) iferr_return;

	iferr (const maxon::material::MaterialExchangeData data = maxon::material::MaterialExportInterface::Export(*material, config))
	{
		exporter.Warn(FormatString("Material \"@\": Cinema 4D could not describe it (@).", material->GetName(), err.GetMessage()));
		return false;
	}
	if (data._materialTypeId != surface::GetId())
		return false;

	maxon::Bool measured = true;
	const maxon::Bool curve = standard && ExchangeAppliesSrgbCurve(&measured);
	if (standard && !measured)
	{
		exporter.Warn(FormatString("How this Cinema 4D's material exchange encodes colours could not be measured; Standard node materials are read as Cinema 4D @ "
			"hands them over (@ the sRGB curve), which may render their colours too bright or too dark.", curve ? "2026"_s : "2024"_s,
			curve ? "with"_s : "without"_s));
	}
	if (standard && g_cyclesRenderLogCalls)
		ApplicationOutput("Cycles Render: the material exchange applies the sRGB curve: @ (@)", curve ? "yes"_s : "no"_s, measured ? "measured"_s : "by the version"_s);
	ExchangeReader reader(exporter, graph, data, standard, curve, maxon::String(material->GetName()));
	const Entry<maxon::Float> base = reader.Read(surface::BASE, maxon::Float(1.0), false) iferr_return;
	const Entry<maxon::Color> baseColor = reader.Read(surface::BASE_COLOR, maxon::Color(0.8), true) iferr_return;
	const Entry<maxon::Float> metalness = reader.Read(surface::METALNESS, maxon::Float(0.0), false) iferr_return;
	const Entry<maxon::Float> specular = reader.Read(surface::SPECULAR, maxon::Float(1.0), false) iferr_return;
	const Entry<maxon::Float> roughness = reader.Read(surface::SPECULAR_ROUGHNESS, maxon::Float(0.2), false) iferr_return;
	const Entry<maxon::Float> ior = reader.Read(surface::SPECULAR_IOR, maxon::Float(1.5), false) iferr_return;
	const Entry<maxon::Float> transmission = reader.Read(surface::TRANSMISSION, maxon::Float(0.0), false) iferr_return;
	const Entry<maxon::Float> coat = reader.Read(surface::COAT, maxon::Float(0.0), false) iferr_return;
	const Entry<maxon::Float> coatRoughness = reader.Read(surface::COAT_ROUGHNESS, maxon::Float(0.1), false) iferr_return;
	const Entry<maxon::Float> coatIor = reader.Read(surface::COAT_IOR, maxon::Float(1.5), false) iferr_return;
	const Entry<maxon::Float> sheen = reader.Read(surface::SHEEN, maxon::Float(0.0), false) iferr_return;
	const Entry<maxon::Float> emission = reader.Read(surface::EMISSION, maxon::Float(0.0), false) iferr_return;
	const Entry<maxon::Color> emissionColor = reader.Read(surface::EMISSION_COLOR, maxon::Color(1.0), true) iferr_return;
	const Entry<maxon::Color> opacity = reader.Read(surface::OPACITY, maxon::Color(1.0), false) iferr_return;
	// Each used only where the material's exporter set it: the normal, and what the Principled BSDF has a
	// socket for; and what it has none for, to name it.
	const Entry<maxon::Vector> normal = reader.Read(surface::SURFACE_NORMAL, maxon::Vector(0.5, 0.5, 1.0), false, false) iferr_return;
	const Entry<maxon::Float> normalWeight = reader.Read(surface::SURFACE_NORMAL_WEIGHT, maxon::Float(0.0), false) iferr_return;
	const Entry<maxon::Color> specularColor = reader.Read(surface::SPECULAR_COLOR, maxon::Color(1.0), true) iferr_return;
	const Entry<maxon::Float> diffuseRoughness = reader.Read(surface::DIFFUSE_ROUGHNESS, maxon::Float(0.0), false) iferr_return;
	const Entry<maxon::Float> anisotropy = reader.Read(surface::SPECULAR_ANISOTROPY, maxon::Float(0.0), false) iferr_return;
	const Entry<maxon::Float> anisotropyRotation = reader.Read(surface::SPECULAR_ROTATION, maxon::Float(0.0), false) iferr_return;
	const Entry<maxon::Color> coatColor = reader.Read(surface::COAT_COLOR, maxon::Color(1.0), true) iferr_return;
	const Entry<maxon::Color> sheenColor = reader.Read(surface::SHEEN_COLOR, maxon::Color(1.0), true) iferr_return;
	const Entry<maxon::Float> sheenRoughness = reader.Read(surface::SHEEN_ROUGHNESS, maxon::Float(0.3), false) iferr_return;
	const Entry<maxon::Float> filmThickness = reader.Read(surface::THIN_FILM_THICKNESS, maxon::Float(0.0), false) iferr_return;
	const Entry<maxon::Float> filmIor = reader.Read(surface::THIN_FILM_IOR, maxon::Float(1.5), false) iferr_return;
	const Entry<maxon::Float> subsurface = reader.Read(surface::SUBSURFACE, maxon::Float(0.0), false) iferr_return;
	const Entry<maxon::Color> transmissionColor = reader.Read(surface::TRANSMISSION_COLOR, maxon::Color(1.0), true) iferr_return;
	const Entry<maxon::Float> transmissionDepth = reader.Read(surface::TRANSMISSION_DEPTH, maxon::Float(0.0), false) iferr_return;
	const Entry<maxon::Color> transmissionScatter = reader.Read(surface::TRANSMISSION_SCATTER, maxon::Color(0.0), true) iferr_return;
	const Entry<maxon::Float> dispersion = reader.Read(surface::TRANSMISSION_DISPERSION, maxon::Float(0.0), false) iferr_return;
	const Entry<maxon::Float> extraRoughness = reader.Read(surface::TRANSMISSION_EXTRA_ROUGHNESS, maxon::Float(0.0), false) iferr_return;
	const Entry<maxon::Vector> coatNormal = reader.Read(surface::COAT_NORMAL, maxon::Vector(0.0), false, false) iferr_return;
	const Entry<maxon::Bool> thinWalled = reader.Read(surface::THIN_WALLED, maxon::Bool(false), false) iferr_return;

	// What the description has and the Principled BSDF (or this reader) has no place for: named when the material uses it.
	{
		maxon::String dropped;
		auto drop = [&dropped](maxon::Bool used, const maxon::Char* name)
		{
			if (used)
				dropped += (dropped.IsEmpty() ? ""_s : ", "_s) + maxon::String(name);
		};
		const maxon::Bool transmits = transmission.texture.IsValid() || transmission.value > 0.0;
		drop(subsurface.written && (subsurface.texture.IsValid() || subsurface.value > 0.0), "subsurface scattering");
		drop(transmits && transmissionColor.written && (transmissionColor.texture.IsValid() || transmissionColor.value != maxon::Color(1.0)), "transmission colour");
		drop(transmits && transmissionDepth.written && transmissionDepth.value > 0.0, "transmission depth");
		drop(transmits && transmissionScatter.written && (transmissionScatter.texture.IsValid() || transmissionScatter.value != maxon::Color(0.0)), "transmission scatter");
		drop(transmits && dispersion.written && dispersion.value > 0.0, "dispersion");
		drop(transmits && extraRoughness.written && extraRoughness.value != 0.0, "the transmission's extra roughness");
		drop(coatNormal.written && coatNormal.texture.IsValid(), "coat normal");
		drop(thinWalled.written && thinWalled.value, "thin walled");
		if (dropped.IsPopulated())
			exporter.Warn(FormatString("Material \"@\": of Cinema 4D's description of it, @ is not translated.", material->GetName(), dropped));
	}

	// What a Standard node material's graph has and the description does not carry, or carries wrongly.
	StandardGraphFacts facts;
	if (standard)
	{
		iferr (facts = ReadStandardGraph(material))
		{
			facts = StandardGraphFacts();
			exporter.Warn(FormatString("Material \"@\": its node graph could not be read (@); a displacement, a metal layer or an anisotropy in it is not seen.",
				material->GetName(), err.GetMessage()));
		}
		maxon::String missing;
		for (const auto& entry : { maxon::Pair<maxon::Bool, const maxon::Char*>(facts.displacement, "the displacement"),
			maxon::Pair<maxon::Bool, const maxon::Char*>(facts.diffuseRoughness, "a diffuse layer's roughness"),
			maxon::Pair<maxon::Bool, const maxon::Char*>(facts.anisotropy, "a reflecting layer's anisotropy"),
			maxon::Pair<maxon::Bool, const maxon::Char*>(facts.blur, "the transparency's blurriness") })
		{
			if (entry.first)
				missing += (missing.IsEmpty() ? ""_s : ", "_s) + maxon::String(entry.second);
		}
		if (missing.IsPopulated())
		{
			exporter.Warn(FormatString("Material \"@\": @ of this Standard node material is not translated (Cinema 4D's description of the material, which is "
				"what is read, does not carry it).", material->GetName(), missing));
		}
	}

	// The inputs below take a value only: a texture Cinema 4D hands over for one of them is left out.
	struct ValueOnly
	{
		const NodeOutput& texture;
		const maxon::Char* name;
	};
	const ValueOnly valuesOnly[] = { { base.texture, "base weight" }, { specular.texture, "specular" }, { ior.texture, "IOR" },
		{ coatIor.texture, "coat IOR" }, { emission.texture, "emission strength" } };
	maxon::String untextured;
	for (const ValueOnly& input : valuesOnly)
	{
		if (input.texture.IsValid())
			untextured += (untextured.IsEmpty() ? ""_s : ", "_s) + maxon::String(input.name);
	}
	if (untextured.IsPopulated())
		exporter.Warn(FormatString("Material \"@\": the texture on @ is not translated; the plain value is used.", material->GetName(), untextured));

	const maxon::Int bsdf = graph.Add("ShaderNodeBsdfPrincipled") iferr_return;
	auto number = [&graph, bsdf](const maxon::Char* socket, const Entry<maxon::Float>& entry, maxon::Float64 scale) -> maxon::Result<void>
	{
		iferr_scope;
		if (entry.texture.IsValid() && scale == 1.0)
		{
			graph.Link(entry.texture, bsdf, socket) iferr_return;
		}
		else
		{
			graph.SetInput(bsdf, socket, maxon::Float64(entry.value) * scale);
		}
		return maxon::OK;
	};

	if (baseColor.texture.IsValid())
	{
		graph.Link(baseColor.texture, bsdf, "Base Color") iferr_return;
		if (base.value != 1.0)
			exporter.Warn(FormatString("Material \"@\": the weight of its base colour is not applied to the picture on it; the picture is used at full strength.", material->GetName()));
	}
	else
	{
		graph.SetInput(bsdf, "Base Color", reader.Color(baseColor.value) * maxon::Float64(base.value));
	}
	// A metal layer on top (a reflecting layer without a dielectric Fresnel at full strength) arrives as a diffuse surface of the
	// layer's colour, with metalness 0 and specular 0 (measured, 2024 and 2027): read from the graph, it is a metal of that colour
	// with the layer's roughness (compared with the Standard renderer).
	const maxon::Bool metal = standard && facts.metal && !metalness.texture.IsValid() && metalness.value == 0.0 && !specular.texture.IsValid() && specular.value == 0.0;
	if (metal)
	{
		graph.SetInput(bsdf, "Metallic", 1.0);
		graph.SetInput(bsdf, "Specular IOR Level", 0.5);
		graph.SetInput(bsdf, "Roughness", facts.metalRoughness);
		if (facts.metalRoughnessWired)
		{
			exporter.Warn(FormatString("Material \"@\": what is wired into the roughness of its metal layer is not translated (Cinema 4D's description of the "
				"material does not carry it); the roughness set on the layer is used.", material->GetName()));
		}
	}
	else
	{
		number("Metallic", metalness, 1.0) iferr_return;
		// Standard Surface's specular weight of 1 is the Principled BSDF's level of 0.5.
		number("Specular IOR Level", specular, 0.5) iferr_return;
		number("Roughness", roughness, 1.0) iferr_return;
	}
	graph.SetInput(bsdf, "IOR", maxon::Max(1.0, maxon::Float64(ior.value)));
	number("Transmission Weight", transmission, 1.0) iferr_return;
	number("Coat Weight", coat, 1.0) iferr_return;
	number("Coat Roughness", coatRoughness, 1.0) iferr_return;
	graph.SetInput(bsdf, "Coat IOR", maxon::Max(1.0, maxon::Float64(coatIor.value)));
	// The sheen only where the material set one: the description's own default is 0.8, though the Standard node space has no
	// sheen at all (measured: its exporter never sets the entry).
	if (sheen.written)
	{
		number("Sheen Weight", sheen, 1.0) iferr_return;
	}
	else
	{
		graph.SetInput(bsdf, "Sheen Weight", 0.0);
	}
	// What the Principled BSDF has a socket for, where the material set it.
	auto color = [&graph, &reader, bsdf](const maxon::Char* socket, const Entry<maxon::Color>& entry) -> maxon::Result<void>
	{
		iferr_scope;
		if (!entry.written)
			return maxon::OK;
		if (entry.texture.IsValid())
		{
			graph.Link(entry.texture, bsdf, socket) iferr_return;
		}
		else
		{
			graph.SetInput(bsdf, socket, reader.Color(entry.value));
		}
		return maxon::OK;
	};
	auto optional = [&number](const maxon::Char* socket, const Entry<maxon::Float>& entry) -> maxon::Result<void>
	{
		if (!entry.written)
			return maxon::OK;
		return number(socket, entry, 1.0);
	};
	color("Specular Tint", specularColor) iferr_return;
	optional("Diffuse Roughness", diffuseRoughness) iferr_return;
	optional("Anisotropic", anisotropy) iferr_return;
	// The description's rotation of 1 is half a turn (datadescription_material_standard_surface.h), Blender's a whole one.
	if (anisotropyRotation.written && anisotropyRotation.texture.IsValid())
	{
		const maxon::Int half = graph.Add("ShaderNodeMath") iferr_return;
		graph.SetProperty(half, "operation", "MULTIPLY"_s);
		graph.Link(anisotropyRotation.texture, half, "Value") iferr_return;
		graph.SetInput(half, "Value_001", 0.5);
		graph.Link(NodeOutput { half, "Value"_s }, bsdf, "Anisotropic Rotation") iferr_return;
	}
	else if (anisotropyRotation.written)
	{
		graph.SetInput(bsdf, "Anisotropic Rotation", 0.5 * maxon::Float64(anisotropyRotation.value));
	}
	color("Coat Tint", coatColor) iferr_return;
	color("Sheen Tint", sheenColor) iferr_return;
	optional("Sheen Roughness", sheenRoughness) iferr_return;
	optional("Thin Film Thickness", filmThickness) iferr_return;
	if (filmIor.written)
		graph.SetInput(bsdf, "Thin Film IOR", maxon::Max(1.0, maxon::Float64(filmIor.value)));
	// The normal: a tangent-space normal map, also for a Bump node (Cinema 4D turns its heights into one).
	if (normal.written && normal.texture.IsValid() && (normalWeight.texture.IsValid() || normalWeight.value != 0.0))
	{
		// Its green runs the other way round than Blender's (measured next to the Standard renderer: ridges lit from above came out
		// lit from below, correlation -0.96, until the green was turned): (r, 1 - g, b).
		const maxon::Int turn = graph.Add("ShaderNodeVectorMath") iferr_return;
		graph.SetProperty(turn, "operation", "MULTIPLY_ADD"_s);
		graph.Link(normal.texture, turn, "Vector") iferr_return;
		graph.SetInput(turn, "Vector_001", cinema::Vector(1.0, -1.0, 1.0));
		graph.SetInput(turn, "Vector_002", cinema::Vector(0.0, 1.0, 0.0));
		const maxon::Int map = graph.Add("ShaderNodeNormalMap") iferr_return;
		graph.SetProperty(map, "space", "TANGENT"_s);
		graph.SetInput(map, "Strength", maxon::Float64(normalWeight.value));
		graph.Link(NodeOutput { turn, "Vector"_s }, map, "Color") iferr_return;
		graph.Link(NodeOutput { map, "Normal"_s }, bsdf, "Normal") iferr_return;
	}

	if (emissionColor.texture.IsValid())
	{
		graph.Link(emissionColor.texture, bsdf, "Emission Color") iferr_return;
	}
	else
	{
		graph.SetInput(bsdf, "Emission Color", reader.Color(emissionColor.value));
	}
	graph.SetInput(bsdf, "Emission Strength", maxon::Float64(emission.value));

	if (opacity.texture.IsValid())
	{
		graph.Link(opacity.texture, bsdf, "Alpha") iferr_return;
	}
	else
	{
		graph.SetInput(bsdf, "Alpha", maxon::Clamp01((opacity.value.r + opacity.value.g + opacity.value.b) / 3.0));
	}

	surfaceOutput = NodeOutput { bsdf, "BSDF"_s };
	return true;
}

} // namespace cyclesrender
