// SPDX-License-Identifier: Apache-2.0
// Octane's textures that read where they are (octane_nodes.h): the Image Texture with its placement, the Transform and UVW
// Transform, the Texture Projection's kinds, Triplanar, Checks and Falloff. Measured against Octane's render (0.4.0;
// docs/reference/c4d-sdk.md, "Octane").

#include "c4d.h"

#include "../scene/coords.h"
#include "../scene/octane_ids.h"
#include "../scene/parameters.h"
#include "material_export.h"
#include "octane_nodes.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
// Transforms
//----------------------------------------------------------------------------------------

maxon::Result<NodeOutput> OctaneShaders::ApplyTransform(const NodeOutput& uv, cinema::BaseShader* transform, const Walk& walk, maxon::Float64 centre)
{
	iferr_scope;
	if (!transform)
		return uv;
	if (transform->GetType() != OCTANE_TRANSFORM)
	{
		NotTranslated(FormatString("the \"@\" node in the transform of a texture in @ is not translated; the texture is not moved.",
			transform->GetTypeName(), maxon::String(walk.channel)));
		return uv;
	}
	const maxon::Int32 type = GetIntParameter(transform, TRANSFORM_TYPE, TRANSFORM_TYPE_VALUE);
	const maxon::Bool full = type == TRANSFORM_TYPE_3D_ROTATION || type == TRANSFORM_TYPE_3D_SCALE || type == TRANSFORM_TYPE_3D;
	cinema::Vector rotation(0.0, 0.0, GetFloatParameter(transform, TRANSFORM_RZ, 0.0));
	cinema::Vector scale(GetFloatParameter(transform, TRANSFORM_SX, 1.0), GetFloatParameter(transform, TRANSFORM_SY, 1.0), 1.0);
	cinema::Vector move(GetFloatParameter(transform, TRANSFORM_TX, 0.0), GetFloatParameter(transform, TRANSFORM_TY, 0.0), 0.0);
	const cinema::Vector rotation3(GetFloatParameter(transform, TRANSFORM_RX, 0.0), GetFloatParameter(transform, TRANSFORM_RY, 0.0), rotation.z);
	const cinema::Vector scale3(scale.x, scale.y, GetFloatParameter(transform, TRANSFORM_SZ, 1.0));
	const cinema::Vector move3(move.x, move.y, GetFloatParameter(transform, TRANSFORM_TZ, 0.0));
	if (full)
	{
		// The 3D types take all three axes (untested against Octane beyond R.Z, S.X and S.Y, T.X and T.Y); the rotation order
		// is Blender's XYZ.
		rotation = rotation3;
		scale = scale3;
		move = move3;
		if (GetIntParameter(transform, TRANSFORM_ORDER, 0) != 0)
			NotTranslated(FormatString("the rotation order of a Transform in @ is not translated; XYZ is used.", maxon::String(walk.channel)));
	}
	else if (rotation3.x != 0.0 || rotation3.y != 0.0 || move3.z != 0.0)
	{
		// S.Z is not looked at: "Lock Aspect Ratio", on by default, sets it with S.X and S.Y.
		NotTranslated(FormatString("a 2D Transform in @ has 3D values (R.X, R.Y, T.Z), which a 2D transform does not use; they are left out.",
			maxon::String(walk.channel)));
	}
	if (rotation == cinema::Vector(0.0) && scale == cinema::Vector(1.0) && move == cinema::Vector(0.0))
		return uv;
	if (scale.x == 0.0 || scale.y == 0.0 || scale.z == 0.0)
	{
		NotTranslated(FormatString("a Transform in @ scales to 0; it is not translated.", maxon::String(walk.channel)));
		return uv;
	}
	NodeOutput at = uv;
	if (!at.IsValid())
	{
		const maxon::Int coordinates = _graph.Add("ShaderNodeTexCoord") iferr_return;
		at = NodeOutput { coordinates, "UV"_s };
	}
	// Measured (0.4.0): in Blender's UV convention the picture is looked up at R(-r) (uv - 0.5 - t) / s + 0.5: moved by t,
	// turned by r degrees and scaled by s about the middle of the UV square (r.z 90 turns the picture a quarter turn
	// counter-clockwise, s 0.5 shows it twice across, t 0.25 moves it a quarter to the right). Blender's Mapping node of type
	// Texture computes R^-1 (v - t) / s.
	const maxon::Int shift = _graph.Add("ShaderNodeVectorMath") iferr_return;
	_graph.SetProperty(shift, "operation", "SUBTRACT"_s);
	_graph.Link(at, shift, "Vector") iferr_return;
	_graph.SetInput(shift, "Vector_001", cinema::Vector(centre, centre, 0.0));
	const maxon::Int mapping = _graph.Add("ShaderNodeMapping") iferr_return;
	_graph.SetProperty(mapping, "vector_type", "TEXTURE"_s);
	_graph.Link(NodeOutput { shift, "Vector"_s }, mapping, "Vector") iferr_return;
	_graph.SetInput(mapping, "Location", move);
	_graph.SetInput(mapping, "Rotation", rotation * (maxon::PI / 180.0));
	_graph.SetInput(mapping, "Scale", scale);
	const maxon::Int back = _graph.Add("ShaderNodeVectorMath") iferr_return;
	_graph.SetProperty(back, "operation", "ADD"_s);
	_graph.Link(NodeOutput { mapping, "Vector"_s }, back, "Vector") iferr_return;
	_graph.SetInput(back, "Vector_001", cinema::Vector(centre, centre, 0.0));
	return NodeOutput { back, "Vector"_s };
}

// The surface point in Octane's coordinate space, in Cinema 4D's order of axes (X, Y up, Z): world (0) in metres; object (1)
// across the object's bounding box from 0 to 1, Blender's Generated coordinates (measured on Octane's projections: XYZ to UVW
// lays the picture once across a plane of 90 cm, a box projection once on each side of a cube, a cylindrical one once up the
// height of a cylinder).
static maxon::Result<NodeOutput> SpacePoint(NodeGraph& graph, maxon::Int32 space)
{
	iferr_scope;
	NodeOutput point;
	if (space == 0)
	{
		const maxon::Int geometry = graph.Add("ShaderNodeNewGeometry") iferr_return;
		point = NodeOutput { geometry, "Position"_s };
	}
	else
	{
		const maxon::Int coordinates = graph.Add("ShaderNodeTexCoord") iferr_return;
		point = NodeOutput { coordinates, "Generated"_s };
	}
	const maxon::Int separate = graph.Add("ShaderNodeSeparateXYZ") iferr_return;
	graph.Link(point, separate, "Vector") iferr_return;
	const maxon::Int combine = graph.Add("ShaderNodeCombineXYZ") iferr_return;
	graph.Link(NodeOutput { separate, "X"_s }, combine, "X") iferr_return;
	graph.Link(NodeOutput { separate, "Z"_s }, combine, "Y") iferr_return;
	graph.Link(NodeOutput { separate, "Y"_s }, combine, "Z") iferr_return;
	return NodeOutput { combine, "Vector"_s };
}

// The surface normal in the same space and order of axes.
static maxon::Result<NodeOutput> SpaceNormal(NodeGraph& graph, maxon::Int32 space)
{
	iferr_scope;
	NodeOutput normal;
	if (space == 0)
	{
		const maxon::Int geometry = graph.Add("ShaderNodeNewGeometry") iferr_return;
		normal = NodeOutput { geometry, "Normal"_s };
	}
	else
	{
		const maxon::Int coordinates = graph.Add("ShaderNodeTexCoord") iferr_return;
		normal = NodeOutput { coordinates, "Normal"_s };
	}
	const maxon::Int separate = graph.Add("ShaderNodeSeparateXYZ") iferr_return;
	graph.Link(normal, separate, "Vector") iferr_return;
	const maxon::Int combine = graph.Add("ShaderNodeCombineXYZ") iferr_return;
	graph.Link(NodeOutput { separate, "X"_s }, combine, "X") iferr_return;
	graph.Link(NodeOutput { separate, "Z"_s }, combine, "Y") iferr_return;
	graph.Link(NodeOutput { separate, "Y"_s }, combine, "Z") iferr_return;
	return NodeOutput { combine, "Vector"_s };
}

maxon::Result<NodeOutput> OctaneShaders::Projection(cinema::BaseShader* projection, const Walk& walk, maxon::Bool& box)
{
	iferr_scope;
	box = false;
	const maxon::Int32 kind = GetIntParameter(projection, PROJECTION_TYPE, PROJECTION_TYPE_MESH_UV);
	if (kind == PROJECTION_TYPE_MESH_UV)
	{
		if (GetIntParameter(projection, PROJECTION_UV_SET, 1) > 1)
			NotTranslated(FormatString("a texture in @ reads a UV set other than the first, which is not translated; it reads the first.", maxon::String(walk.channel)));
		return NodeOutput();
	}
	if (kind != PROJECTION_TYPE_BOX && kind != PROJECTION_TYPE_SPHERICAL && kind != PROJECTION_TYPE_CYLINDRICAL && kind != PROJECTION_TYPE_XYZ)
	{
		NotTranslated(FormatString("a Projection node in @ (perspective, triplanar, OSL, distorted or another kind than mesh UV, box, spherical, cylindrical "
			"and XYZ to UVW) is not translated; the texture lies on the UV map.", maxon::String(walk.channel)));
		return NodeOutput();
	}
	const maxon::Int32 space = GetIntParameter(projection, PROJECTION_SPACE, 1);
	if (space == 2)
		NotTranslated(FormatString("a Projection node in @ in normal space is not translated; object space is used.", maxon::String(walk.channel)));
	if (GetShaderParameter(projection, PROJECTION_TRANSFORM_LINK, _exporter.GetDocument()) || GetFloatParameter(projection, PROJECTION_SX, 1.0) != 1.0 ||
		GetFloatParameter(projection, PROJECTION_SY, 1.0) != 1.0 || GetFloatParameter(projection, PROJECTION_SZ, 1.0) != 1.0 ||
		GetFloatParameter(projection, PROJECTION_RX, 0.0) != 0.0 || GetFloatParameter(projection, PROJECTION_RY, 0.0) != 0.0 ||
		GetFloatParameter(projection, PROJECTION_RZ, 0.0) != 0.0 || GetFloatParameter(projection, PROJECTION_TX, 0.0) != 0.0 ||
		GetFloatParameter(projection, PROJECTION_TY, 0.0) != 0.0 || GetFloatParameter(projection, PROJECTION_TZ, 0.0) != 0.0)
	{
		NotTranslated(FormatString("the transform of a Projection node in @ is not translated.", maxon::String(walk.channel)));
	}
	const NodeOutput point = SpacePoint(_graph, space == 0 ? 0 : 1) iferr_return;
	const maxon::Int separate = _graph.Add("ShaderNodeSeparateXYZ") iferr_return;
	_graph.Link(point, separate, "Vector") iferr_return;
	const NodeOutput x { separate, "X"_s };
	const NodeOutput y { separate, "Y"_s };
	const NodeOutput z { separate, "Z"_s };
	if (space == 0)
		NotTranslated(FormatString("a Projection node in @ in world space is translated at one picture per metre (untested against Octane).", maxon::String(walk.channel)));
	if (kind == PROJECTION_TYPE_XYZ)
	{
		// The point's X and Y as U and V.
		const maxon::Int combine = _graph.Add("ShaderNodeCombineXYZ") iferr_return;
		_graph.Link(x, combine, "X") iferr_return;
		_graph.Link(y, combine, "Y") iferr_return;
		return NodeOutput { combine, "Vector"_s };
	}
	if (kind == PROJECTION_TYPE_BOX)
	{
		// Blender's box projection of images on the point in Blender's order of axes (each side's orientation untested).
		box = true;
		const maxon::Int combine = _graph.Add("ShaderNodeCombineXYZ") iferr_return;
		_graph.Link(x, combine, "X") iferr_return;
		_graph.Link(z, combine, "Y") iferr_return;
		_graph.Link(y, combine, "Z") iferr_return;
		return NodeOutput { combine, "Vector"_s };
	}
	// Spherical and cylindrical around the Y axis through the middle of the space: U the angle, 0 towards -Z and growing towards
	// -X (measured: a ball's side facing a camera on -Z has the seam in its middle, the picture's right half to the left), V the
	// latitude (spherical) or the height (cylindrical: 0 to 1 up the object, measured on a cylinder).
	const OctaneValue middle = space == 0 ? OctaneValue::Of(0.0) : OctaneValue::Of(0.5);
	const OctaneValue across = ScalarMath("SUBTRACT", OctaneValue::Of(x), middle) iferr_return;
	const OctaneValue deep = ScalarMath("SUBTRACT", middle, OctaneValue::Of(z)) iferr_return;
	const OctaneValue up = ScalarMath("SUBTRACT", OctaneValue::Of(y), middle) iferr_return;
	const maxon::Int angle = _graph.Add("ShaderNodeMath") iferr_return;
	_graph.SetProperty(angle, "operation", "ARCTAN2"_s);
	_graph.Link(across.out, angle, "Value") iferr_return;
	_graph.Link(deep.out, angle, "Value_001") iferr_return;
	const maxon::Int turn = _graph.Add("ShaderNodeMath") iferr_return;
	_graph.SetProperty(turn, "operation", "MULTIPLY_ADD"_s);
	_graph.Link(NodeOutput { angle, "Value"_s }, turn, "Value") iferr_return;
	_graph.SetInput(turn, "Value_001", 1.0 / maxon::PI2);
	_graph.SetInput(turn, "Value_002", 1.0);
	const maxon::Int wrap = _graph.Add("ShaderNodeMath") iferr_return;
	_graph.SetProperty(wrap, "operation", "FRACT"_s);
	_graph.Link(NodeOutput { turn, "Value"_s }, wrap, "Value") iferr_return;
	NodeOutput v;
	if (kind == PROJECTION_TYPE_CYLINDRICAL)
	{
		v = space == 0 ? up.out : y;
	}
	else
	{
		const OctaneValue centred = Combine(across, up, deep) iferr_return;
		const maxon::Int length = _graph.Add("ShaderNodeVectorMath") iferr_return;
		_graph.SetProperty(length, "operation", "LENGTH"_s);
		_graph.Link(centred.out, length, "Vector") iferr_return;
		const maxon::Int ratio = _graph.Add("ShaderNodeMath") iferr_return;
		_graph.SetProperty(ratio, "operation", "DIVIDE"_s);
		_graph.Link(up.out, ratio, "Value") iferr_return;
		_graph.Link(NodeOutput { length, "Value"_s }, ratio, "Value_001") iferr_return;
		const maxon::Int latitude = _graph.Add("ShaderNodeMath") iferr_return;
		_graph.SetProperty(latitude, "operation", "ARCSINE"_s);
		_graph.Link(NodeOutput { ratio, "Value"_s }, latitude, "Value") iferr_return;
		const maxon::Int height = _graph.Add("ShaderNodeMath") iferr_return;
		_graph.SetProperty(height, "operation", "MULTIPLY_ADD"_s);
		_graph.Link(NodeOutput { latitude, "Value"_s }, height, "Value") iferr_return;
		_graph.SetInput(height, "Value_001", 1.0 / maxon::PI);
		_graph.SetInput(height, "Value_002", 0.5);
		v = NodeOutput { height, "Value"_s };
	}
	const maxon::Int combine = _graph.Add("ShaderNodeCombineXYZ") iferr_return;
	_graph.Link(NodeOutput { wrap, "Value"_s }, combine, "X") iferr_return;
	_graph.Link(v, combine, "Y") iferr_return;
	return NodeOutput { combine, "Vector"_s };
}

maxon::Result<NodeOutput> OctaneShaders::Placement(cinema::BaseShader* texture, maxon::Int32 transformId, maxon::Int32 projectionId, const Walk& walk,
	maxon::Bool& box, maxon::Bool& clip)
{
	iferr_scope;
	box = false;
	clip = false;
	NodeOutput uv;
	cinema::BaseDocument* const doc = _exporter.GetDocument();
	cinema::BaseShader* const projection = projectionId != NOTOK ? GetShaderParameter(texture, projectionId, doc) : nullptr;
	if (walk.lookup.IsValid())
	{
		// A Triplanar above gives the coordinates; the texture's own projection does not count then.
		uv = walk.lookup;
	}
	else if (projection && projection->GetType() == OCTANE_PROJECTION && GetIntParameter(projection, PROJECTION_TYPE, PROJECTION_TYPE_MESH_UV) != PROJECTION_TYPE_MESH_UV)
	{
		uv = Projection(projection, walk, box) iferr_return;
	}
	else
	{
		if (projection)
		{
			if (projection->GetType() != OCTANE_PROJECTION)
			{
				NotTranslated(FormatString("the \"@\" node in the projection of a texture in @ is not translated; the texture lies on the UV map.",
					projection->GetTypeName(), maxon::String(walk.channel)));
			}
			else
			{
				maxon::Bool unused = false;
				Projection(projection, walk, unused) iferr_return;   // names a second UV set
			}
		}
		// The texture tag (Octane follows its offset and tiles as Cinema 4D does: measured, a tile count of 2 shows 2 x 2 copies,
		// an offset of 0.25 moves the picture as the Transform's T.X of 0.25 does).
		const TextureMapping& mapping = _exporter.GetCurrentMapping();
		if (!mapping.IsPlain())
		{
			const ProjectedUv projected = _exporter.GetCurrentProjection(_graph, _name) iferr_return;
			box = projected.box;
			clip = projected.clip;
			if (box)
			{
				uv = projected.uv;
			}
			else
			{
				uv = TileTextureTag(_graph, projected.uv, mapping) iferr_return;
			}
		}
	}

	// The transforms of UVW Transform nodes above, then the texture's own.
	cinema::BaseShader* const own = transformId != NOTOK ? GetShaderParameter(texture, transformId, doc) : nullptr;
	if (box && (own || walk.uvwCount > 0))
	{
		NotTranslated(FormatString("a Transform of a texture in @ is not translated on a box projection.", maxon::String(walk.channel)));
		return uv;
	}
	for (maxon::Int i = 0; i < walk.uvwCount; ++i)
	{
		uv = ApplyTransform(uv, walk.uvwTransforms[i], walk) iferr_return;
	}
	return ApplyTransform(uv, own, walk);
}

maxon::Result<OctaneValue> OctaneShaders::UvwTransform(cinema::BaseShader* shader, const Walk& walk)
{
	iferr_scope;
	// Its Transform moves the coordinates of the textures below it (those that read the UV map: Image Texture, Checks); other
	// kinds below are not moved.
	cinema::BaseShader* const transform = GetShaderParameter(shader, UVW_TRANSFORM_LINK, _exporter.GetDocument());
	Walk inner = Deeper(walk);
	if (transform)
	{
		if (inner.uvwCount < maxon::Int(sizeof(inner.uvwTransforms) / sizeof(inner.uvwTransforms[0])))
			inner.uvwTransforms[inner.uvwCount++] = transform;
		else
			NotTranslated(FormatString("UVW Transform nodes in @ are nested too deeply; the innermost are left out.", maxon::String(walk.channel)));
	}
	return Evaluate(GetShaderParameter(shader, UVW_TRANSFORM_TEXTURE, _exporter.GetDocument()), inner);
}

//----------------------------------------------------------------------------------------
// The Image Texture
//----------------------------------------------------------------------------------------

maxon::Result<OctaneValue> OctaneShaders::ImageTexture(cinema::BaseShader* shader, const Walk& walk)
{
	iferr_scope;
	const maxon::String channel(walk.channel);

	// The file: a filename parameter, which a script may also have set as text (read both ways; and from the container, where
	// GetParameter answers neither).
	maxon::String name;
	const cinema::GeData data = GetParameterData(shader, IMAGETEX_FILE);
	if (data.GetType() == cinema::DA_FILENAME)
		name = data.GetFilename().GetString();
	else if (data.GetType() == cinema::DA_STRING)
		name = data.GetString();
	if (name.IsEmpty())
	{
		const cinema::BaseContainer* const container = shader->GetDataInstance();
		if (container)
		{
			name = container->GetFilename(IMAGETEX_FILE).GetString();
			if (name.IsEmpty())
				name = container->GetString(IMAGETEX_FILE);
		}
	}
	if (name.IsEmpty())
	{
		NotTranslated(FormatString("an Image Texture in @ names no file; the channel's own value is used.", channel));
		return OctaneValue();
	}
	maxon::String problem;
	const maxon::String path = _exporter.ResolveImagePath(name, problem) iferr_return;
	if (problem.IsPopulated())
		NotTranslated(FormatString("an Image Texture in @: @", channel, problem));
	if (path.IsEmpty())
		return OctaneValue();

	// The colour space (measured against Octane's render, 0.4.0): Octane computes in linear Rec.709 and reads a file as its
	// colour space says, the document's colour settings aside. "sRGB" is decoded (the legacy gamma does not count there),
	// "Linear sRGB" and "Non-color data" are the file's numbers as linear Rec.709, "Linear sRGB + legacy gamma" those numbers
	// raised to the gamma, ACEScg and ACES2065-1 are converted. Blender converts a file of colours into its working space on
	// loading; the walk takes it back into Rec.709 (ToRec709). A normal map is read as numbers whatever its space (Octane's manual).
	const maxon::Int32 space = GetIntParameter(shader, IMAGETEX_COLOR_SPACE, IMAGETEX_SPACE_SRGB);
	// "Linear space invert" off: Octane inverts the file's numbers before decoding them (measured); then the file is read as
	// numbers and decoded here, after the invert.
	const maxon::Bool invert = GetBoolParameter(shader, IMAGETEX_INVERT, false);
	const maxon::Bool invertFirst = invert && !GetBoolParameter(shader, IMAGETEX_LINEAR_INVERT, true) && !walk.normalMap;
	const maxon::Char* colorspace = "sRGB";
	maxon::Bool managed = true;     // Blender converts it into the working space
	maxon::Float64 gamma = 1.0;
	switch (space)
	{
		case IMAGETEX_SPACE_SRGB: colorspace = "sRGB"; break;
		case IMAGETEX_SPACE_NONCOLOR:
		case IMAGETEX_SPACE_LINEAR: colorspace = "Non-Color"; managed = false; break;
		case IMAGETEX_SPACE_LEGACY_GAMMA:
			colorspace = "Non-Color";
			managed = false;
			gamma = GetFloatParameter(shader, IMAGETEX_GAMMA, 1.0);
			break;
		case IMAGETEX_SPACE_ACESCG: colorspace = "ACEScg"; break;
		case IMAGETEX_SPACE_ACES2065: colorspace = "ACES2065-1"; break;
		default:
			NotTranslated(FormatString("an Image Texture in @ is in an OCIO colour space of its own (\"@\"), which is not translated; it is read as sRGB.",
				channel, GetStringParameter(shader, IMAGETEX_OCIO_SPACE)));
			break;
	}
	maxon::Bool decodeHere = false;   // sRGB decoded in nodes, after an invert of the file's numbers
	if (walk.normalMap)
	{
		colorspace = "Non-Color";
		managed = false;
		gamma = 1.0;
	}
	else if (invertFirst && managed)
	{
		if (space == IMAGETEX_SPACE_SRGB)
		{
			colorspace = "Non-Color";
			managed = false;
			decodeHere = true;
		}
		else
		{
			NotTranslated(FormatString("an Image Texture in @ inverts before decoding its colour space (\"Linear space invert\" off), which is translated for "
				"sRGB and linear files only; it is inverted after.", channel));
		}
	}
	const maxon::String image = _exporter.GetFileImageIdAs(path, colorspace) iferr_return;
	if (image.IsEmpty())
		return OctaneValue();

	ImageRead read;
	read.image = image;
	read.managed = managed;
	read.decodeHere = decodeHere;
	read.invert = invert;
	read.invertFirst = invertFirst;
	read.gamma = gamma;
	read.channel = walk.channel;
	read.at = Placement(shader, IMAGETEX_TRANSFORM_LINK, IMAGETEX_PROJECTION_LINK, walk, read.box, read.clip) iferr_return;
	// Border modes: 0 wrap, 1 black and 2 white outside the UV square, 3 clamp, 4 mirror.
	read.borderU = GetIntParameter(shader, IMAGETEX_BORDER_U, 0);
	read.borderV = GetIntParameter(shader, IMAGETEX_BORDER_V, 0);
	read.fill = cinema::Vector((read.borderU == 2 || read.borderV == 2) ? 1.0 : 0.0);
	read.type = GetIntParameter(shader, IMAGETEX_TYPE, 0);
	OctaneValue result = ImageNodes(read) iferr_return;
	// Power multiplies the decoded value (measured: 0.5 halves it); a texture linked into it multiplies by its value.
	const OctaneValue power = PinNumber(shader, IMAGETEX_POWER, IMAGETEX_POWER_LINK, walk, 1.0) iferr_return;
	if (!power.IsConstant() || power.value != cinema::Vector(1.0))
	{
		result = VectorMath("MULTIPLY", result, power) iferr_return;
	}
	return result;
}

maxon::Result<OctaneValue> OctaneShaders::ImageNodes(const ImageRead& read)
{
	iferr_scope;
	const maxon::Int texture = _graph.Add("ShaderNodeTexImage") iferr_return;
	_graph.SetProperty(texture, "image", read.image);
	const maxon::Bool box = read.box;
	maxon::Bool clip = read.clip;
	NodeOutput at = read.at;
	const maxon::String channel(read.channel);
	if (box)
		_graph.SetProperty(texture, "projection", "BOX"_s);

	// Border modes (measured with a picture scaled to half its size): wrap repeats, black and white fill outside the UV square,
	// clamp extends the edge, mirror mirrors. Blender's image has one setting for both directions: where U's and V's differ,
	// each direction is folded in the coordinates (wrap: the fraction, mirror: ping-pong) and the image extends its edge. Where a
	// direction fills, or the tag shows one copy ("Tile" off), what is inside is told by the coordinates, not by the alpha Blender gives
	// outside: a file's own alpha would let the fill into the picture. A box projection has no such coordinates and keeps the alpha.
	const maxon::Int32 borderU = read.borderU;
	const maxon::Int32 borderV = read.borderV;
	const maxon::Bool filled = clip || borderU == 1 || borderU == 2;
	NodeOutput inside;      // 1 inside the UV square along the directions that fill outside it
	if (box || (borderU == borderV && !filled))
	{
		if (borderU != borderV)
			NotTranslated(FormatString("an Image Texture in @ has another border mode along V than along U, which is not translated on a box projection; U's is used.", channel));
		switch (borderU)
		{
			case 1:
			case 2: clip = true; break;
			case 3: _graph.SetProperty(texture, "extension", "EXTEND"_s); break;
			case 4: _graph.SetProperty(texture, "extension", "MIRROR"_s); break;
			default: break;
		}
		if (clip)
			_graph.SetProperty(texture, "extension", "CLIP"_s);
	}
	else
	{
		if (!at.IsValid())
		{
			const maxon::Int coordinates = _graph.Add("ShaderNodeTexCoord") iferr_return;
			at = NodeOutput { coordinates, "UV"_s };
		}
		_graph.SetProperty(texture, "extension", "EXTEND"_s);
		const maxon::Int separate = _graph.Add("ShaderNodeSeparateXYZ") iferr_return;
		_graph.Link(at, separate, "Vector") iferr_return;
		const maxon::Int combine = _graph.Add("ShaderNodeCombineXYZ") iferr_return;
		const maxon::Int32 modes[2] = { clip ? 1 : borderU, clip ? 1 : borderV };   // both fill with read.fill
		static const maxon::Char* const AXES[2] = { "X", "Y" };
		for (maxon::Int i = 0; i < 2; ++i)
		{
			NodeOutput c { separate, maxon::String(AXES[i]) };
			if (modes[i] == 0 || modes[i] == 4)
			{
				const maxon::Int fold = _graph.Add("ShaderNodeMath") iferr_return;
				_graph.SetProperty(fold, "operation", modes[i] == 0 ? "FRACT"_s : "PINGPONG"_s);
				_graph.Link(c, fold, "Value") iferr_return;
				_graph.SetInput(fold, "Value_001", 1.0);
				c = NodeOutput { fold, "Value"_s };
			}
			else if (modes[i] == 1 || modes[i] == 2)
			{
				// 1 where 0 <= c <= 1: (c >= 0) (c <= 1), multiplied into what the other direction says.
				const maxon::Int distance = _graph.Add("ShaderNodeMath") iferr_return;
				_graph.SetProperty(distance, "operation", "COMPARE"_s);
				_graph.Link(c, distance, "Value") iferr_return;
				_graph.SetInput(distance, "Value_001", 0.5);
				_graph.SetInput(distance, "Value_002", 0.5);
				if (inside.IsValid())
				{
					const maxon::Int both = _graph.Add("ShaderNodeMath") iferr_return;
					_graph.SetProperty(both, "operation", "MULTIPLY"_s);
					_graph.Link(inside, both, "Value") iferr_return;
					_graph.Link(NodeOutput { distance, "Value"_s }, both, "Value_001") iferr_return;
					inside = NodeOutput { both, "Value"_s };
				}
				else
				{
					inside = NodeOutput { distance, "Value"_s };
				}
			}
			_graph.Link(c, combine, AXES[i]) iferr_return;
		}
		at = NodeOutput { combine, "Vector"_s };
	}
	if (at.IsValid())
	{
		_graph.Link(at, texture, "Vector") iferr_return;
	}

	const maxon::Int32 type = read.type;
	const maxon::Bool managed = read.managed;
	const maxon::Bool decodeHere = read.decodeHere;
	const maxon::Bool invert = read.invert;
	const maxon::Bool invertFirst = read.invertFirst;
	const maxon::Float64 gamma = read.gamma;
	NodeOutput color { texture, type == 2 ? "Alpha"_s : "Color"_s };
	if (managed && type != 2)
	{
		color = ToRec709(color) iferr_return;
	}
	if (clip || inside.IsValid())
	{
		// Outside the picture: the fill colour (on a box projection CLIP gives a transparent black).
		const maxon::Int fill = _graph.Add("ShaderNodeMix") iferr_return;
		_graph.SetProperty(fill, "data_type", "RGBA"_s);
		if (inside.IsValid())
		{
			_graph.Link(inside, fill, "Factor_Float") iferr_return;
		}
		else
		{
			_graph.Link(NodeOutput { texture, "Alpha"_s }, fill, "Factor_Float") iferr_return;
		}
		_graph.SetInput(fill, "A_Color", read.fill);
		_graph.Link(color, fill, "B_Color") iferr_return;
		color = NodeOutput { fill, "Result_Color"_s };
	}
	if (invertFirst && (decodeHere || !managed))
	{
		// The file's numbers inverted, then (sRGB) decoded: ((f + 0.055) / 1.055)^2.4, the sRGB curve without its linear foot
		// (below 0.04045 they differ by less than 0.0003).
		const maxon::Int inverted = _graph.Add("ShaderNodeInvert") iferr_return;
		_graph.SetInput(inverted, "Fac", 1.0);
		_graph.Link(color, inverted, "Color") iferr_return;
		color = NodeOutput { inverted, "Color"_s };
		if (decodeHere)
		{
			const maxon::Int shift = _graph.Add("ShaderNodeVectorMath") iferr_return;
			_graph.SetProperty(shift, "operation", "MULTIPLY_ADD"_s);
			_graph.Link(color, shift, "Vector") iferr_return;
			_graph.SetInput(shift, "Vector_001", cinema::Vector(1.0 / 1.055));
			_graph.SetInput(shift, "Vector_002", cinema::Vector(0.055 / 1.055));
			const maxon::Int curve = _graph.Add("ShaderNodeGamma") iferr_return;
			_graph.Link(NodeOutput { shift, "Vector"_s }, curve, "Color") iferr_return;
			_graph.SetInput(curve, "Gamma", 2.4);
			color = NodeOutput { curve, "Color"_s };
		}
	}
	if (type == 1)
	{
		// "Float": one number of the picture.
		color = Gray(color) iferr_return;
	}
	if (gamma != 1.0 && gamma > 0.0)
	{
		const maxon::Int power = _graph.Add("ShaderNodeGamma") iferr_return;
		_graph.Link(color, power, "Color") iferr_return;
		_graph.SetInput(power, "Gamma", gamma);
		color = NodeOutput { power, "Color"_s };
	}
	if (invert && !(invertFirst && (decodeHere || !managed)))
	{
		// Measured: with "Linear space invert" on (the default) 1 - the decoded value.
		const maxon::Int inverted = _graph.Add("ShaderNodeInvert") iferr_return;
		_graph.SetInput(inverted, "Fac", 1.0);
		_graph.Link(color, inverted, "Color") iferr_return;
		color = NodeOutput { inverted, "Color"_s };
	}
	return OctaneValue::Of(color);
}

//----------------------------------------------------------------------------------------
// Triplanar, Checks, Falloff
//----------------------------------------------------------------------------------------

maxon::Result<OctaneValue> OctaneShaders::Triplanar(cinema::BaseShader* shader, const Walk& walk)
{
	iferr_scope;
	// A look-alike: the texture (or one of six) looked up on the plane across each axis at the surface point (in metres, in
	// the node's space), the three weighted by the normal's components raised to a power that the blend angle sets (a narrow
	// angle, a sharp seam). The textures that read the UV map take these coordinates (Image Texture, Checks); others are what
	// they are on each side.
	NotTranslated(FormatString("a Triplanar map in @ is translated as a look-alike (its blend and its scale per metre are not Octane's own, untested).",
		maxon::String(walk.channel)));
	if (GetShaderParameter(shader, TRIPLANAR_TRANSFORM_LINK, _exporter.GetDocument()))
		NotTranslated(FormatString("the transform of a Triplanar map in @ is not translated.", maxon::String(walk.channel)));
	const maxon::Int32 space = GetIntParameter(shader, TRIPLANAR_SPACE, 1) == 0 ? 0 : 1;
	const maxon::Bool single = GetBoolParameter(shader, TRIPLANAR_SINGLE, true);
	const NodeOutput point = SpacePoint(_graph, space) iferr_return;
	const NodeOutput normal = SpaceNormal(_graph, space) iferr_return;
	const maxon::Int separate = _graph.Add("ShaderNodeSeparateXYZ") iferr_return;
	_graph.Link(point, separate, "Vector") iferr_return;
	const maxon::Int separateNormal = _graph.Add("ShaderNodeSeparateXYZ") iferr_return;
	_graph.Link(normal, separateNormal, "Vector") iferr_return;
	static const maxon::Char* const AXES[3] = { "X", "Y", "Z" };
	// The plane across each axis: X looks at (Z, Y), Y at (X, Z), Z at (X, Y).
	static const maxon::Int PLANE[3][2] = { { 2, 1 }, { 0, 2 }, { 0, 1 } };
	const maxon::Float64 angle = maxon::ClampValue(GetFloatParameter(shader, TRIPLANAR_BLEND, 5.0), 1.0, 90.0);
	const maxon::Float64 sharpness = 90.0 / angle;
	OctaneValue sum;
	OctaneValue total;
	for (maxon::Int axis = 0; axis < 3; ++axis)
	{
		const maxon::Int combine = _graph.Add("ShaderNodeCombineXYZ") iferr_return;
		_graph.Link(NodeOutput { separate, maxon::String(AXES[PLANE[axis][0]]) }, combine, "X") iferr_return;
		_graph.Link(NodeOutput { separate, maxon::String(AXES[PLANE[axis][1]]) }, combine, "Y") iferr_return;
		Walk inner = Deeper(walk);
		inner.lookup = NodeOutput { combine, "Vector"_s };
		OctaneValue value;
		if (single)
		{
			value = Pin(shader, TRIPLANAR_POS_X, inner, cinema::Vector(0.0)) iferr_return;
		}
		else
		{
			const OctaneValue positive = Pin(shader, TRIPLANAR_POS_X + maxon::Int32(2 * axis), inner, cinema::Vector(0.0)) iferr_return;
			const OctaneValue negative = Pin(shader, TRIPLANAR_POS_X + maxon::Int32(2 * axis + 1), inner, cinema::Vector(0.0)) iferr_return;
			const OctaneValue side = ScalarMath("GREATER_THAN", OctaneValue::Of(NodeOutput { separateNormal, maxon::String(AXES[axis]) }), OctaneValue::Of(0.0)) iferr_return;
			value = Lerp(side, negative, positive) iferr_return;
		}
		const OctaneValue across = ScalarMath("ABSOLUTE", OctaneValue::Of(NodeOutput { separateNormal, maxon::String(AXES[axis]) })) iferr_return;
		const OctaneValue weight = ScalarMath("POWER", across, OctaneValue::Of(sharpness)) iferr_return;
		const OctaneValue weighted = VectorMath("MULTIPLY", value, weight) iferr_return;
		if (axis == 0)
		{
			sum = weighted;
			total = weight;
		}
		else
		{
			sum = VectorMath("ADD", sum, weighted) iferr_return;
			total = ScalarMath("ADD", total, weight) iferr_return;
		}
	}
	return VectorMath("DIVIDE", sum, total);
}

maxon::Result<OctaneValue> OctaneShaders::Checks(cinema::BaseShader* shader, const Walk& walk)
{
	iferr_scope;
	// Measured on planes (0.4.0): squares one unit wide with their edges
	// where x + 0.5 is whole, white where floor(x + 0.5) + floor(y + 0.5) is even (Blender's UV convention): two squares across
	// the UV square, black at its top left. x, y are the UV coordinates through its Transform about the origin, R(-rz) (uv - t) / s,
	// not about the middle as an Image Texture's (T.X 0.1 puts the edge at 0.6, a scale of 0.5 the edges at 0.25 and 0.75, a scale
	// of 2 none, a turn of 45 degrees the pattern turned about the corner). Blender's Checker Texture at scale 1 gives its first
	// colour where the two floors differ in parity.
	Walk plain = walk;
	plain.uvwCount = 0;
	maxon::Bool box = false;
	maxon::Bool clip = false;
	NodeOutput uv = Placement(shader, NOTOK, CHECKS_PROJECTION_LINK, plain, box, clip) iferr_return;
	if (box)
		NotTranslated(FormatString("Checks in @ on a box projection are not translated; they lie on the UV map.", maxon::String(walk.channel)));
	if (!uv.IsValid() || box)
	{
		const maxon::Int coordinates = _graph.Add("ShaderNodeTexCoord") iferr_return;
		uv = NodeOutput { coordinates, "UV"_s };
	}
	for (maxon::Int i = 0; i < walk.uvwCount; ++i)
	{
		uv = ApplyTransform(uv, walk.uvwTransforms[i], walk, 0.0) iferr_return;
	}
	uv = ApplyTransform(uv, GetShaderParameter(shader, CHECKS_TRANSFORM_LINK, _exporter.GetDocument()), walk, 0.0) iferr_return;
	const maxon::Int place = _graph.Add("ShaderNodeVectorMath") iferr_return;
	_graph.SetProperty(place, "operation", "ADD"_s);
	_graph.Link(uv, place, "Vector") iferr_return;
	_graph.SetInput(place, "Vector_001", cinema::Vector(0.5, 0.5, 0.0));
	const maxon::Int checker = _graph.Add("ShaderNodeTexChecker") iferr_return;
	_graph.Link(NodeOutput { place, "Vector"_s }, checker, "Vector") iferr_return;
	_graph.SetInput(checker, "Scale", 1.0);
	_graph.SetInput(checker, "Color1", cinema::Vector(0.0));
	_graph.SetInput(checker, "Color2", cinema::Vector(1.0));
	return OctaneValue::Of(NodeOutput { checker, "Color"_s });
}

maxon::Result<OctaneValue> OctaneShaders::Falloff(cinema::BaseShader* shader, const Walk& walk)
{
	iferr_scope;
	// Measured on balls under a nearly parallel camera (0.4.0): min + (max - min) (a / 90)^skew,
	// a the angle in degrees between the normal and the eye ray ("normal vs. eye ray"; skew 1: 21 degrees gives 0.233, 49 gives
	// 0.547), or between the normal and the direction over 90 degrees ("vs. vector 90", held at 1 beyond) or over 180 ("vs.
	// vector 180"). The direction is taken in world space (untested in another).
	const maxon::Int32 mode = GetIntParameter(shader, FALLOFF_MODE, 0);
	const maxon::Float64 low = GetFloatParameter(shader, FALLOFF_MIN, 0.0);
	const maxon::Float64 high = GetFloatParameter(shader, FALLOFF_MAX, 1.0);
	const maxon::Float64 skew = GetFloatParameter(shader, FALLOFF_SKEW, 6.0);
	const maxon::Int geometry = _graph.Add("ShaderNodeNewGeometry") iferr_return;
	OctaneValue cosine;
	if (mode == 0)
	{
		const maxon::Int dot = _graph.Add("ShaderNodeVectorMath") iferr_return;
		_graph.SetProperty(dot, "operation", "DOT_PRODUCT"_s);
		_graph.Link(NodeOutput { geometry, "Normal"_s }, dot, "Vector") iferr_return;
		_graph.Link(NodeOutput { geometry, "Incoming"_s }, dot, "Vector_001") iferr_return;
		cosine = ScalarMath("ABSOLUTE", OctaneValue::Of(NodeOutput { dot, "Value"_s })) iferr_return;
	}
	else
	{
		cinema::Vector direction = GetVectorParameter(shader, FALLOFF_DIRECTION, cinema::Vector(0.0, 1.0, 0.0));
		if (direction.GetLength() < 1e-9)
			direction = cinema::Vector(0.0, 1.0, 0.0);
		direction.Normalize();
		const maxon::Int dot = _graph.Add("ShaderNodeVectorMath") iferr_return;
		_graph.SetProperty(dot, "operation", "DOT_PRODUCT"_s);
		_graph.Link(NodeOutput { geometry, "Normal"_s }, dot, "Vector") iferr_return;
		// Cinema 4D's axes x, y, z are Blender's x, z, y.
		_graph.SetInput(dot, "Vector_001", cinema::Vector(direction.x, direction.z, direction.y));
		cosine = OctaneValue::Of(NodeOutput { dot, "Value"_s });
	}
	const OctaneValue clamped = ScalarMath("MINIMUM", cosine, OctaneValue::Of(1.0)) iferr_return;
	const maxon::Int arc = _graph.Add("ShaderNodeMath") iferr_return;
	_graph.SetProperty(arc, "operation", "ARCCOSINE"_s);
	_graph.SetProperty(arc, "use_clamp", false);
	_graph.Link(clamped.out, arc, "Value") iferr_return;
	OctaneValue share = ScalarMath("MULTIPLY", OctaneValue::Of(NodeOutput { arc, "Value"_s }), OctaneValue::Of(mode == 2 ? 1.0 / maxon::PI : 2.0 / maxon::PI)) iferr_return;
	share = ScalarMath("MINIMUM", share, OctaneValue::Of(1.0)) iferr_return;
	const OctaneValue curved = ScalarMath("POWER", share, OctaneValue::Of(maxon::Max(skew, 1e-3))) iferr_return;
	return ScalarMath("MULTIPLY_ADD", curved, OctaneValue::Of(high - low), OctaneValue::Of(low));
}

} // namespace cyclesrender
