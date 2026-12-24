// SPDX-License-Identifier: Apache-2.0
// Translates Cinema 4D materials into Blender node graphs and writes them as scene items: the texture tag's
// placement (TextureMapping, ProjectTextureTag), the `image` items, and MaterialExporter, which hands out the material
// ids and sends each material to its translator (the classic material in material_export.cpp, the others in the files
// named at the class). An export runs on the thread of whoever asked for it (a render thread for a final frame, the
// main thread for the IPR and the conversions): one MaterialExporter belongs to one export and is not shared.

#ifndef CYCLESRENDER_MATERIAL_EXPORT_H__
#define CYCLESRENDER_MATERIAL_EXPORT_H__

#include "c4d.h"
#include "maxon/hashmap.h"
#include "maxon/uuid.h"

#include "../nodespace/picture_sequence.h"
#include "../scene/document_colors.h"
#include "../scene/scene_writer.h"
#include "cycles_node_material.h"
#include "node_graph.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
/// A fingerprint of the settings of @p shader and of every shader inside it, folded into @p hash: made
/// from the settings as Cinema 4D would save them (links count by the type and name of what they point
/// to, and by its points where that is an object of points), so the same shader in the copy of the document a render works on gives the same fingerprint,
/// and a changed value (a gradient's knot) another one. A bitmap shader counts with the time its file
/// was last changed. Used for baked textures (MaterialExporter::GetBakedImageId) and the Cycles Fog's
/// texture grid (scene/fog_export.h).
//----------------------------------------------------------------------------------------
maxon::UInt64 ShaderFingerprint(cinema::BaseShader* shader, const cinema::BaseDocument* doc, maxon::UInt64 hash);

//----------------------------------------------------------------------------------------
/// What a shader's values depend on besides its settings, folded into @p hash: @p doc's colour settings
/// (they decide how its colours are taken in), and the frame when the shader or one inside it changes
/// over time by itself (SHADERINFO::TIMEDEPENDENT, a movie or image sequence). A shader animated by keys
/// needs no frame: its settings change, and with them ShaderFingerprint().
//----------------------------------------------------------------------------------------
maxon::UInt64 ShaderSurroundings(cinema::BaseShader* shader, const cinema::BaseDocument* doc, maxon::UInt64 hash);

//----------------------------------------------------------------------------------------
/// How a texture tag lays a material's textures on the object.
//----------------------------------------------------------------------------------------
struct TextureMapping
{
	maxon::Int32 projection = 6;       ///< TEXTURETAG_PROJECTION_...; 6 is UVW
	maxon::Float64 offsetX = 0.0;      ///< as on the tag: fractions of the UV square
	maxon::Float64 offsetY = 0.0;
	maxon::Float64 lengthX = 1.0;      ///< 1 / tiles
	maxon::Float64 lengthY = 1.0;
	maxon::Bool tile = true;
	maxon::Int32 side = 0;             ///< TEXTURETAG_SIDE_...; 0 is both sides. Not translated, only named
	maxon::Bool seamless = false;      ///< every other tile mirrored. Not translated, only named
	cinema::Matrix ml;                 ///< the tag's texture axes, in the object's space (projections other than UVW)

	/// The settings of @p tag; for nullptr the plain UVW mapping.
	static TextureMapping Read(const cinema::BaseTag* tag);
	/// True when textures simply follow the UV coordinates.
	maxon::Bool IsPlain() const;
	/// A text that differs when the mapping does in what is translated of it (side and seamless are not).
	maxon::String GetKey() const;
};

//----------------------------------------------------------------------------------------
/// The coordinates a texture tag's projection gives (ProjectTextureTag), before its offset and length.
//----------------------------------------------------------------------------------------
struct ProjectedUv
{
	NodeOutput uv;                ///< Blender's UV convention (V up); invalid for UVW: the mesh's UV map
	maxon::Bool box = false;      ///< cubic: @p uv is a point for Blender's box projection of images (Image Texture "BOX")
	maxon::Bool clip = false;     ///< "Tile" off: nothing outside the one copy (Image Texture extension "CLIP")
	maxon::String untranslated;   ///< what of the tag is not translated, in words for the console, or empty
};

/// The nodes for @p mapping's projection in @p graph: flat, cylindrical, spherical, cubic (measured against the
/// Standard renderer, docs/reference/c4d-sdk.md, "Texture tags"); the other projections fall back to the UV map
/// and say so in ProjectedUv::untranslated. Used by classic materials and by Redshift's (redshift_nodes.cpp). @p redshift:
/// Redshift's spherical and cylindrical U, which runs the other way round (measured, 0.3.0: 0 at the tag's +X,
/// growing towards +Z, where Cinema 4D's is 0.5 at +X and grows towards -Z).
maxon::Result<ProjectedUv> ProjectTextureTag(NodeGraph& graph, const TextureMapping& mapping, cinema::BaseDocument* doc, maxon::Bool redshift = false);

/// @p uv (Blender's convention; invalid: the mesh's UV map) moved by @p mapping's offset and length (tiles), as
/// Cinema 4D's u' = (u - offset) / length with V running down. Returns @p uv itself when there is neither.
maxon::Result<NodeOutput> TileTextureTag(NodeGraph& graph, const NodeOutput& uv, const TextureMapping& mapping);

/// The Blender object properties (protocol: `properties` of an `object`, `floats` of an
/// `instancer`) that hold the keys Redshift's random nodes vary by: a number in 0..1 from the
/// object's path of names, and its Redshift Object ID (SceneExporter::Leaf::nameKey). A material
/// reads them with an Attribute node of type INSTANCER. They are sent only for objects whose
/// material reads them (MaterialExporter::ReadsObjectKeys). They are two of the attributes a
/// material can read (MaterialExporter::UseAttribute); the others are per particle and per clone
/// (scene/element_data.h) or the user's own (an object's user data, by its name).
static const maxon::Char* const OBJECT_NAME_KEY = "cr_name_key";
static const maxon::Char* const OBJECT_ID_KEY = "cr_object_id";
/// The object property holding the surface area of the object's own polygons, in square metres, its scale left out: an
/// Octane emission spreads its power over it when its "Surface brightness" is off (measured, 0.4.0: an object's scale
/// changes nothing; octane_emission.cpp). Sent, like the keys, only for objects whose material reads it (UseAttribute).
static const maxon::Char* const OBJECT_SURFACE_AREA = "cr_surface_area";
/// The object properties a Redshift material's displacement reads (0.4.0; redshift_displacement.cpp), sent like the others
/// only for what wears such a material: a factor on the distance (1; the Redshift Object tag's Displacement Scale where its
/// geometry override is on; 0 where that tag's mode is Off or Redshift's render settings switch displacement off), and the
/// most the surface moves, in document units (the tag's Maximum Displacement with "Auto" off; else a number no scene reaches).
static const maxon::Char* const OBJECT_RS_DISPLACEMENT = "cr_rs_displacement";
static const maxon::Char* const OBJECT_RS_DISPLACEMENT_MAX = "cr_rs_displacement_max";
/// The object property holding the instance ID of the Octane Object tag that counts for the object (0 without one;
/// scene/octane_object.h), which Octane's Instance Range and Instance Highlight textures read (0.5.0; octane_nodes.cpp). Sent
/// like the others only for objects whose material reads it; the copies of an instancer get the ID of what they show.
static const maxon::Char* const OBJECT_OCTANE_INSTANCE_ID = "cr_octane_instance_id";
/// Not an attribute but an object setting a material asks for in the same way (UseAttribute): what wears the material is made
/// Blender's shadow catcher (the `visibility` of its `object` or `instancer` item, scene_exporter.cpp), as Octane's Shadow Catcher
/// material asks (0.4.0; octane_layers.cpp). No property of this name is sent.
static const maxon::Char* const OBJECT_SHADOW_CATCHER = "cr_shadow_catcher";

/// An object of the document that a node of a material names (the Texture Coordinate node's "Object",
/// since 0.3.0), and the id of the `empty` item that stands for it in Blender (NamedObjectId() in
/// scene/scene_exporter.h). The scene export writes that item at the object's place.
struct NamedObject
{
	cinema::BaseObject* object = nullptr;   ///< not owned: an object of the exporter's document
	maxon::String id;                       ///< the id of its `empty` item
};

/// One material of a stack on an object, with the mapping of its texture tag.
struct MaterialLayer
{
	cinema::BaseMaterial* material = nullptr;   ///< not owned; never nullptr in a stack handed to MaterialExporter
	TextureMapping mapping;
};

/// One of the document's lights as a shader that reads the lighting itself sees it (the Cel and Lumas shaders,
/// shader_lighting.cpp): Cinema 4D's standard lights that are switched on, in Blender's axes and metres.
struct ShadingLight
{
	maxon::Bool infinite = true;                 ///< a light at infinity: @p direction counts, else @p position
	cinema::Vector direction;                    ///< towards the light (an infinite light's)
	cinema::Vector position;                     ///< the light's place (the others')
	maxon::Float64 brightness = 1.0;             ///< with its photometric intensity
	cinema::Vector color = cinema::Vector(1.0);  ///< in the render space
};

//----------------------------------------------------------------------------------------
/// The material ids one export handed out, by what each material item was made from (the materials of
/// a stack and their mappings): for writing some objects again later without writing a material
/// (MaterialExporter::SetKnownIds; the IPR's update of single objects). The ids count up in
/// the order materials are first asked for, so only the export that made them can name them.
//----------------------------------------------------------------------------------------
struct MaterialIdTable
{
	maxon::HashMap<maxon::String, maxon::String> ids;      ///< what a material item was made from -> its id
	maxon::HashMap<maxon::String, maxon::BaseArray<maxon::String>> reads;   ///< ids of materials that read attributes -> their names (UseAttribute)
	maxon::Bool hasDefault = false;                        ///< the default material was written
};

//----------------------------------------------------------------------------------------
/// An `image` item the exporter wrote, and where its file came from (MaterialExporter::FindImage; since 0.4.0 a
/// conversion writes the file into an Image Texture node, materials/cycles_graph_writer.h).
//----------------------------------------------------------------------------------------
struct ImageInfo
{
	enum class ORIGIN
	{
		FILE,     ///< a file as a material named it (a bitmap shader's, a node's, a Redshift or Octane texture's)
		ASSET,    ///< a file of the Asset Browser, copied into this session's folder; @p source is its URL
		BAKED,    ///< a shader baked into a file of this session's folder (GetBakedImageId)
		PIXELS    ///< pixels written into a file of this session's folder (GetPixelImageId)
	} MAXON_ENUM_LIST_CLASS(ORIGIN);
	maxon::String id;             ///< the item's id
	maxon::String path;           ///< the file Blender opens
	maxon::String colorspace;     ///< Blender's name of the colour space it is read in ("sRGB", "Non-Color", ...)
	ORIGIN origin = ORIGIN::FILE;
	maxon::Url source;            ///< ASSET: the file's URL ("asset:///...")
	maxon::Int32 width = 0;       ///< BAKED and PIXELS: the picture's size; 0 where the file was not opened
	maxon::Int32 height = 0;
	ImageSequence sequence;       ///< FILE: what else than a single picture it is
	maxon::String what;           ///< BAKED: the shader, in words ("the Noise shader \"Dirt\"")
};

//----------------------------------------------------------------------------------------
/// One material as its translator made it, before it is written as an item (MaterialExporter::Translate; 0.4.0): what a
/// render sends, and what a conversion writes as a material of Cycles nodes (materials/cycles_graph_writer.h).
//----------------------------------------------------------------------------------------
struct TranslatedMaterial
{
	NodeGraph graph;                              ///< with its one ShaderNodeOutputMaterial, wired as the item's
	CyclesMaterialSettings settings;              ///< the item's `props`: Blender's settings of the material
	maxon::String name;                           ///< the material's name (a stack's names joined by " + ")
	maxon::BaseArray<maxon::String> reads;        ///< what it asked of the scene (UseAttribute), each once
	maxon::BaseArray<maxon::String> announced;    ///< those of them read with announce
};

//----------------------------------------------------------------------------------------
/// Hands out the Blender material id for a Cinema 4D material, writing the `material` item
/// (and the `image` items it needs) the first time a material is asked for. Ask for the id
/// before opening the item that refers to it: items are built by the bridge in the order
/// they are written.
///
/// Which translator a material goes to (MaterialExporter::WriteLayers, GetMaterialId):
/// - A classic material: its channels become a Principled BSDF (ClassicMaterialGraph in
///   material_export.cpp): colour, diffusion (0.4.0), luminance, transparency, reflectance (one specular
///   lobe and a clear coat), alpha, bump, normal and displacement, placed as its texture tag says; the
///   channels Environment, Fog, Glow and Specular Color are named.
///   Textures go through ShaderTranslator (shader_translate.h): nodes where Blender has the
///   same thing, a baked texture otherwise.
/// - A material of Cycles nodes: written node for node (cycles_node_material.h).
/// - A Redshift material: its Standard Material node, option by option (redshift_material.h).
/// - An OctaneRender material: the Octane Material's types and Standard Surface, channel by channel
///   (octane_material.h, 0.4.0); the Mix, Composite and Layered materials, Null and Shadow Catcher from
///   those (octane_layers.h); Octane's other materials named, in a plain grey.
/// - Any other node material: as Cinema 4D describes it to other programs, which is an
///   approximation (exchange_material.h).
/// - A Cycles Preset Material: the recipe of its preset (preset_graph.h).
/// A material none of them can read falls back to its average colour, with a warning.
//----------------------------------------------------------------------------------------
class MaterialExporter
{
	MAXON_DISALLOW_COPY_AND_ASSIGN(MaterialExporter);

public:
	/// @param[in] writer          Receives the items and the warnings; must outlive this.
	/// @param[in] doc             The document the materials are in (for a final frame the render's copy); not owned.
	/// @param[in] bakeResolution  Side, in pixels, of the texture a shader is baked into.
	MaterialExporter(SceneWriter& writer, cinema::BaseDocument* doc, maxon::Int32 bakeResolution = 1024)
		: _writer(writer), _doc(doc), _colors(doc), _bakeResolution(bakeResolution) { }

	/// The id of the Blender material for @p material; for nullptr, of the default material
	/// Cinema 4D gives to objects without a texture tag.
	maxon::Result<maxon::String> GetMaterialId(cinema::BaseMaterial* material);

	//----------------------------------------------------------------------------------------
	/// The same for a stack of materials on one object, bottom first: each layer covers the
	/// ones below except where its alpha channel lets them through. One layer with a mapping
	/// other than plain UVW also comes here. An empty stack gives the default material.
	//----------------------------------------------------------------------------------------
	maxon::Result<maxon::String> GetMaterialId(const maxon::BaseArray<MaterialLayer>& layers);

	//----------------------------------------------------------------------------------------
	/// The same, dissolved (0.5.0): with @p dissolve below 1 the material's surface is mixed with a Transparent BSDF, @p dissolve of
	/// the surface and the rest transparent, at every surface the material shades, as the Octane Object tag's general visibility
	/// renders (scene/octane_object.h); its displacement and volume stay. A material of its own per stack and value; 1 (or more)
	/// is GetMaterialId(layers).
	//----------------------------------------------------------------------------------------
	maxon::Result<maxon::String> GetMaterialId(const maxon::BaseArray<MaterialLayer>& layers, maxon::Float64 dissolve);

	//----------------------------------------------------------------------------------------
	/// The id of the material an object without one renders in when it shows its display colour (0.3.0):
	/// the default material in @p color, a colour parameter as stored (converted here like any, DocumentColors::Input;
	/// measured with the Standard renderer and Redshift 2027.0.0: decoded in a Basic document, as it is with OCIO).
	/// One material per colour; @p dissolve as for GetMaterialId (0.5.0).
	//----------------------------------------------------------------------------------------
	maxon::Result<maxon::String> GetDisplayColorMaterialId(const cinema::Vector& color, maxon::Float64 dissolve = 1.0);

	//----------------------------------------------------------------------------------------
	/// The id of a material that only emits @p radiance (in the space Blender calculates in; an Emission shader of that colour
	/// over its largest channel at the strength of that channel, seen as that radiance and lighting the scene from both sides of the mesh): the screen of a Cycles 4D light
	/// object (0.4.0; scene/cycles4d_lights.h). One material per radiance.
	//----------------------------------------------------------------------------------------
	maxon::Result<maxon::String> GetEmissionMaterialId(const cinema::Vector& radiance);

	//----------------------------------------------------------------------------------------
	/// The id of the material a volume renders in when it wears @p material: a Redshift volume material (0.3.0;
	/// IsRedshiftVolumeMaterial, redshift_material.h) translated into a shader on the Material Output's Volume socket and nothing
	/// on its Surface, or a material of Cycles nodes (0.3.0; IsCyclesNodeMaterial, cycles_node_material.h) with what its graph
	/// wires into the Volume input of the Material Output that counts for the engine, its material settings, and nothing on its
	/// Surface. One item per material, whatever wears it. Empty when @p material is neither, has nothing on its Volume input, or
	/// its volume cannot be translated (said in the console, once per material): the volume then takes its own defaults
	/// (scene/volume_export.h).
	//----------------------------------------------------------------------------------------
	maxon::Result<maxon::String> GetVolumeMaterialId(cinema::BaseMaterial* material);

	//----------------------------------------------------------------------------------------
	/// What GetMaterialId() writes for @p layers, without writing the material item (0.4.0): the same graph, settings
	/// and name, and what the material asks of the scene. Image items and warnings are written to the writer as for a render.
	/// GetMaterialId() is this and WriteTranslated(). @p layers must hold at least one layer, and no layer without a material.
	//----------------------------------------------------------------------------------------
	maxon::Result<void> Translate(const maxon::BaseArray<MaterialLayer>& layers, TranslatedMaterial& result);
	/// The same for a volume that wears @p material (GetVolumeMaterialId): false, with what is missing said, when it gives
	/// no volume.
	maxon::Result<maxon::Bool> TranslateVolume(cinema::BaseMaterial* material, TranslatedMaterial& result);
	/// Writes @p translated as the `material` item @p id, as GetMaterialId() writes it.
	void WriteTranslated(const TranslatedMaterial& translated, const maxon::String& id);
	/// The image item @p id this exporter wrote, with where its file came from; nullptr for one it did not write.
	const ImageInfo* FindImage(const maxon::String& id) const { return _imageInfo.FindValue(id); }
	/// The colour space GetFileImageId() reads the file @p path in as colours, by Blender's name; nullptr where Blender has
	/// none for it (DocumentColors::ImageColorSpace; GetFileImageId then names it and takes "Linear Rec.709").
	const maxon::Char* GetFileColorSpace(const maxon::String& path) const;

	/// True when the file of a bitmap shader has an alpha channel. "Image Alpha" reads that
	/// channel if there is one, and the picture's brightness if not.
	maxon::Bool ImageHasAlpha(cinema::BaseShader* shader);

	/// True when @p material has an alpha channel that can let a material below show through.
	static maxon::Bool HasAlpha(cinema::BaseMaterial* material);

	//----------------------------------------------------------------------------------------
	/// The id of the `image` item for a bitmap shader, or an empty string when @p shader is
	/// not a bitmap shader with a file name. A movie or an image sequence is sent as its one file, with a warning.
	/// Empty as well for colours that Blender cannot load
	/// as Cinema 4D reads them (DocumentColors::ImageColorSpace gives no colour space): bake
	/// the shader instead (GetBakedImageId), which gives exactly what Cinema 4D calculates with.
	/// @param[in] colorData  True for colours (colour-managed), false for data such as bump heights.
	//----------------------------------------------------------------------------------------
	maxon::Result<maxon::String> GetImageId(cinema::BaseShader* shader, maxon::Bool colorData);

	//----------------------------------------------------------------------------------------
	/// The id of the `image` item holding @p shader rendered by Cinema 4D over the UV square,
	/// as float values in the render colour space. The id follows from what the picture depends
	/// on: the settings of the shader and of the shaders inside it, the time of a bitmap's file,
	/// the material's name, the document's colour settings, the bake resolution, and the frame
	/// only for a shader that changes over time by itself. A file baked for the same id before,
	/// in this session and not deleted since (baked_files.h), is used again: by final renders
	/// and the IPR alike (GetBakeCount() tells how often baking really happened). Empty when
	/// baking failed. What the picture cannot show is named (0.4.0): a Noise in a space other
	/// than UV (2D), a Gradient of a 3D type, and the shaders that read the object or the lights.
	//----------------------------------------------------------------------------------------
	maxon::Result<maxon::String> GetBakedImageId(cinema::BaseShader* shader);

	//----------------------------------------------------------------------------------------
	/// The id of the `image` item for an image file. Colours are loaded in the colour space the
	/// document's colour settings call for (DocumentColors::ImageColorSpace); where Blender has
	/// none for it, the file's values are used as they are, with a warning.
	/// @param[in] colorData      True for colours (colour-managed), false for data.
	/// @param[in] bitmapProfile  BITMAPSHADER_COLORPROFILE of the bitmap shader reading the file, or NOTOK.
	//----------------------------------------------------------------------------------------
	/// @param[in] sequence       What the file is one of (0.5.0), or nullptr for a single picture.
	maxon::Result<maxon::String> GetFileImageId(const maxon::String& path, maxon::Bool colorData, maxon::Int32 bitmapProfile = NOTOK, const ImageSequence* sequence = nullptr);
	/// The same in a colour space a translation chooses itself, by Blender's name ("sRGB", "Linear Rec.709", "ACEScg",
	/// "Non-Color", ...): an Octane Image Texture names its own (octane_nodes.cpp), whatever the document's colour settings.
	maxon::Result<maxon::String> GetFileImageIdAs(const maxon::String& path, const maxon::Char* colorspace) { return GetFileImageIdAs(path, maxon::String(colorspace)); }
	/// @param[in] sequence  As GetFileImageId's. The item then holds the sequence and the document's frame, the only thing in it that changes
	///                      from frame to frame: the materials that name it stay as they are.
	maxon::Result<maxon::String> GetFileImageIdAs(const maxon::String& path, const maxon::String& colorspace, const ImageSequence* sequence = nullptr);

	//----------------------------------------------------------------------------------------
	/// The file a node's image port names, as a path Blender can open: a path relative to the
	/// document's folder (a Url of URLSCHEME_RELATIVE, as the node's "Make Relative" button
	/// writes it) is joined to that folder; a file of the Asset Browser is copied out of its
	/// repository into this session's folder (baked_files.h); every name is then looked for as
	/// Cinema 4D looks for a bitmap's (next to the document, in "tex", in the search paths).
	/// @param[out] problem  What went wrong, in words for the user, or empty. The path may still
	///                      be usable (it is sent as it is, and the bridge reports a missing file).
	/// @return              The path, or empty when there is none to send.
	//----------------------------------------------------------------------------------------
	maxon::Result<maxon::String> ResolveImageUrl(const maxon::Url& url, maxon::String& problem);
	//----------------------------------------------------------------------------------------
	/// The same for a file given as text, as Redshift's file parameters and a Bitmap shader hold it:
	/// a URL ("asset:///file_...~.png?name=...&db=...", "file:///C:/...") goes through
	/// ResolveImageUrl, so an image of the Asset Browser is copied out and can be opened by Blender;
	/// a plain name or path is looked for as Cinema 4D looks for a bitmap's.
	//----------------------------------------------------------------------------------------
	maxon::Result<maxon::String> ResolveImagePath(const maxon::String& path, maxon::String& problem);
	/// The id of the `image` item for pixels in memory (RGBA, top row first, values as they
	/// are to be used; the alpha is not written). They are written to a file kept like a baked shader's
	/// (baked_files.h). Empty when @p pixels holds fewer than @p width times @p height or the file could not be written.
	maxon::Result<maxon::String> GetPixelImageId(const maxon::BaseArray<maxon::Vector4d32>& pixels, maxon::Int32 width, maxon::Int32 height);
	/// Side, in pixels, of the texture a shader is baked into (the constructor's).
	maxon::Int32 GetBakeResolution() const { return _bakeResolution; }
	/// Send each translated material with its name in Cinema 4D (the names of a stack joined by
	/// " + "), for Cryptomatte's manifest (ExportSettings::itemNames). Off by default.
	void SetItemNames(maxon::Bool on) { _itemNames = on; }
	/// Number of shaders baked by this process so far; for tests.
	static maxon::Int GetBakeCount();

	/// A warning for the console, through the writer.
	void Warn(const maxon::String& message);
	/// The writer the items and warnings go to.
	SceneWriter& GetWriter() { return _writer; }

	//----------------------------------------------------------------------------------------
	/// Said by a translation while the material it belongs to is written: the material reads the
	/// attribute @p name with an Attribute node. GetReads() then lists it for that material's id, and
	/// what wears the material is sent with it where it has such data: per particle and per clone
	/// (the names of scene/element_data.h), the object keys, or user data of that name on the object.
	/// A name told twice counts once.
	/// @param[in] announce  Name in the console an object that wears the material and has no such data (a
	///                      Redshift user data node, whose default Redshift would use there; not an
	///                      Attribute node of a Cycles graph, which may name anything Blender has).
	//----------------------------------------------------------------------------------------
	void UseAttribute(const maxon::String& name, maxon::Bool announce = false);
	/// True for a name some material of this export read with @p announce.
	maxon::Bool IsAnnounced(const maxon::String& name) const { return _announced.Contains(name); }
	/// The same for the two object keys (OBJECT_NAME_KEY, OBJECT_ID_KEY).
	void UseObjectKeys();
	/// The attributes the material of that id reads, or nullptr when it reads none.
	const maxon::BaseArray<maxon::String>* GetReads(const maxon::String& materialId) const;

	//----------------------------------------------------------------------------------------
	/// Said by a translation while a material is written: a node of @p material names the object
	/// @p link (nodespace/object_link.h). Returns the id of the `empty` item that stands for it, which
	/// the node is to name, or an empty string when @p link finds no object of the document (or
	/// @p material is nullptr: the node is then written without one, and the caller says so).
	/// GetNamedObjects() lists each object once, however many nodes and materials name it.
	//----------------------------------------------------------------------------------------
	maxon::Result<maxon::String> UseObject(const cinema::BaseMaterial* material, const maxon::Uuid& link);
	/// The objects nodes named so far (UseObject), each once, in the order first named.
	const maxon::BaseArray<NamedObject>& GetNamedObjects() const { return _namedObjects; }

	//----------------------------------------------------------------------------------------
	/// After the materials were asked for: hands over which id each got (MaterialIdTable).
	//----------------------------------------------------------------------------------------
	maxon::Result<void> TakeIds(MaterialIdTable& table);
	//----------------------------------------------------------------------------------------
	/// From now on nothing is written: GetMaterialId() answers from @p known, the ids of an earlier
	/// export of the same document, and for a material that export did not write it answers an empty id
	/// and HasUnknown() turns true (the caller then gives up what it was writing). @p known must
	/// outlive this.
	//----------------------------------------------------------------------------------------
	void SetKnownIds(const MaterialIdTable* known) { _known = known; }
	/// True once a material was asked for that the export of SetKnownIds() did not write.
	maxon::Bool HasUnknown() const { return _unknown; }

	/// The Blender that will render what is written, as BlenderVersionCode() (503 for 5.3) and as
	/// Blender writes it ("5.2.3 LTS"). A node, socket, setting or option of the Cycles node space
	/// that this Blender lacks is left out (cycles_node_material.cpp). 0, the default, leaves
	/// nothing out.
	void SetBlenderVersion(maxon::Int32 code, const maxon::String& text) { _blenderVersion = code; _blenderVersionText = text; }
	maxon::Int32 GetBlenderVersion() const { return _blenderVersion; }
	const maxon::String& GetBlenderVersionText() const { return _blenderVersionText; }
	/// The engine that will render what is written: of several output nodes of a Cycles graph the one whose
	/// Target fits it counts (cycles_node_material.cpp, ChooseOutput). False, the default, is Cycles.
	void SetEevee(maxon::Bool eevee) { _eevee = eevee; }
	maxon::Bool IsEevee() const { return _eevee; }
	/// Whether a node soloed in a material's graph is written in the material's place (cycles_node_material.cpp, ShowSolo): so
	/// it is for a render. A conversion switches it off: it is about the material.
	void SetSolo(maxon::Bool solo) { _solo = solo; }
	maxon::Bool ShowsSolo() const { return _solo; }
	/// A scene set up for Redshift (IsSetUpForRedshift, scene/environment_export.h): an object without a material, in the
	/// default grey or its display colour, is then plainly diffuse, as Redshift renders it (0.3.0: measured, no
	/// reflection of the dome even at a grazing angle); elsewhere it keeps the soft highlight of Cinema 4D's default
	/// material. False by default.
	void SetRedshiftScene(maxon::Bool redshift) { _redshiftScene = redshift; }
	/// The document the materials are read from (the constructor's).
	cinema::BaseDocument* GetDocument() const { return _doc; }
	/// The document's frame, which is also the frame Blender's scene has where something in it plays.
	maxon::Int32 GetFrame() const { return _doc ? _doc->GetTime().GetFrame(_doc->GetFps()) : 0; }
	/// The frame a picture that plays is shown at: the document's, or for a thumbnail, which has no time, its first.
	maxon::Int32 GetFrameOf(const ImageSequence& sequence) const { return _doc ? GetFrame() : sequence.start; }
	/// The document's lights as a shader that reads the lighting sees them (ShadingLight), read once per export.
	maxon::Result<const maxon::BaseArray<ShadingLight>*> GetShadingLights();
	/// True once a translation of this exporter asked for them (GetShadingLights): a conversion then says that the lights are frozen
	/// in the converted material (0.4.0; convert_material.cpp).
	maxon::Bool HasReadShadingLights() const { return _shadingLightsRead; }
	/// The document's colour settings: every colour parameter goes through Input() on its way out.
	const DocumentColors& GetColors() const { return _colors; }

	//----------------------------------------------------------------------------------------
	/// While a Redshift or Octane material is written (WriteLayers): the mapping of the texture tag it sits on, which its Texture
	/// nodes and the nodes that read UV coordinates follow (0.3.0; Octane's Image Texture and the Cinema 4D shaders in
	/// its channels, 0.4.0); the plain UVW mapping at any other time.
	//----------------------------------------------------------------------------------------
	const TextureMapping& GetCurrentMapping() const { return _currentMapping; }
	/// That mapping's projection in @p graph (ProjectTextureTag), made on the first call while the material is written and
	/// handed out again after; what of it is not translated is named once, for @p materialName.
	maxon::Result<ProjectedUv> GetCurrentProjection(NodeGraph& graph, const maxon::String& materialName);

private:
	/// Translate() and WriteTranslated(): the `material` item @p id for @p layers.
	maxon::Result<void> WriteLayers(const maxon::BaseArray<MaterialLayer>& layers, const maxon::String& id);
	/// Keeps what FindImage() answers for the image item @p id; a file that is this session's copy of an asset
	/// (_assetCopies) is remembered as ORIGIN::ASSET with its URL, whatever @p origin says.
	maxon::Result<void> RememberImage(const maxon::String& id, const maxon::String& path, const maxon::String& colorspace, ImageInfo::ORIGIN origin,
		maxon::Int32 width, maxon::Int32 height, const maxon::String& what);
	/// Writes the `material` item @p id as one Principled BSDF of @p color (as Blender calculates with it), roughness 0.5
	/// and the Specular IOR Level @p specular: the default and the display colour materials.
	maxon::Result<void> WritePlainMaterial(const maxon::String& id, const cinema::Vector& color, maxon::Float64 specular, maxon::Float64 dissolve = 1.0);
	/// @p surface mixed with a Transparent BSDF by @p dissolve (GetMaterialId with a dissolve); @p surface itself at 1.
	static maxon::Result<NodeOutput> Dissolve(NodeGraph& graph, const NodeOutput& surface, maxon::Float64 dissolve);

	SceneWriter& _writer;
	cinema::BaseDocument* _doc;                                ///< not owned
	DocumentColors _colors;                                    ///< GetColors()
	maxon::Int32 _bakeResolution;                              ///< GetBakeResolution()
	maxon::Bool _itemNames = false;                            ///< SetItemNames()
	maxon::Int32 _blenderVersion = 0;                          ///< SetBlenderVersion()
	maxon::String _blenderVersionText;
	maxon::Bool _eevee = false;                                ///< SetEevee()
	maxon::Bool _solo = true;                  ///< ShowsSolo()
	maxon::Bool _redshiftScene = false;                        ///< SetRedshiftScene()
	maxon::HashMap<maxon::String, maxon::String> _materials;   ///< what a material item was made from -> its id
	maxon::HashMap<maxon::String, maxon::String> _images;      ///< what an image item was made from (file and colour space, or the id itself) -> its id
	maxon::HashMap<maxon::String, ImageInfo> _imageInfo;         ///< image id -> FindImage()
	maxon::HashMap<maxon::String, maxon::Url> _assetCopies;      ///< the session's copy of a file -> the URL it was copied from (ResolveImageUrl)
	maxon::HashMap<maxon::String, maxon::Bool> _imageAlpha;      ///< image file -> has an alpha channel
	maxon::String _defaultId;                                    ///< the default material's id once it is written, else empty
	maxon::Float64 _dissolve = 1.0;                              ///< what Translate() dissolves the surface by (GetMaterialId with a dissolve), else 1
	maxon::BaseArray<maxon::String> _currentReads;               ///< UseAttribute() while a material is written
	maxon::BaseArray<maxon::String> _currentAnnounced;           ///< those of them with announce
	maxon::BaseArray<maxon::String> _announced;                  ///< IsAnnounced()
	maxon::HashMap<maxon::String, maxon::BaseArray<maxon::String>> _reads;   ///< ids of materials that read attributes -> their names
	const MaterialIdTable* _known = nullptr;   ///< SetKnownIds()
	maxon::Bool _unknown = false;              ///< HasUnknown()
	maxon::BaseArray<NamedObject> _namedObjects;               ///< UseObject()
	maxon::BaseArray<ShadingLight> _shadingLights;             ///< GetShadingLights()
	maxon::Bool _shadingLightsRead = false;                    ///< HasReadShadingLights()
	TextureMapping _currentMapping;                            ///< GetCurrentMapping()
	ProjectedUv _currentProjection;                            ///< GetCurrentProjection(), once _projected
	maxon::Bool _projected = false;
};

} // namespace cyclesrender

#endif // CYCLESRENDER_MATERIAL_EXPORT_H__
