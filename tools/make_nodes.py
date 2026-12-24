# SPDX-License-Identifier: Apache-2.0
"""Writes what the plugin builds its Cinema 4D nodes of Blender's shader nodes from.

    python tools\\make_nodes.py [path to blender.exe ...]

It starts every supported Blender (VERSIONS; by default from the installer's usual place, or the
executables named) once to ask it for its nodes (tools\\dump_blender_nodes.py), takes the union,
and writes
    plugin/cyclesrender/source/nodespace/cycles_nodes_table.h                           the table
    plugin/cyclesrender/res/nodes/com.wolfnimations.cyclesrender.nodes.db.json          data and layout
    plugin/cyclesrender/res/nodes/com.wolfnimations.cyclesrender.nodes.db.en-US.json    names
    docs/reference/cycles-nodes.md                                                      the list of nodes by version
Run it again for a new Blender version; do not edit the four by hand.

    python tools\\make_nodes.py --panel-button
writes only the button "Open Node Graph" of the output nodes (PANEL_COMMAND) into the two .json files as they are; it needs no
Blender. A whole run gives the same.

    python tools\\make_nodes.py --image-sequence
does the same for the settings of an image sequence on the Image and the Environment Texture (SEQUENCE_SETTINGS), in the table and the
two .json files.

Versions. Every node, socket, setting and dropdown option carries the first supported version
that has it ("since"); the plugin leaves out what the Blender in use does not have (materials/
cycles_node_material.cpp) and the Node Editor marks a node that Blender lacks. The tool prints
what each version adds, and fails when a version brings a node that NODES_BY_VERSION and
SKIP_NODES do not name (so a new Blender cannot add a node unnoticed), when something a version
had is gone from a later one (the table cannot say "until"), and when VERSIONS differs from the
plugin's SUPPORTED_VERSIONS. What a node looks like (label, defaults, which settings show which
socket, its folder) comes from the newest version that has it; a default that differs between
versions is printed.

The table: every node of a material's node tree is one entry with its Blender type, its label,
its colour tag, its input and output sockets and the properties on the node itself (and the values
Blender keeps elsewhere: an output's value, a Color Ramp's stops, the curves of the curve nodes,
each as settings of the node; see OUTPUT_VALUES, RAMP_MAX_STOPS and CURVES below). The plugin
makes each a node of the "Cycles" node space (nodespace/cycles_nodespace.cpp) and writes a
graph of them back as Blender nodes, one to one (materials/cycles_node_material.cpp).

The two .json files are a description database of Cinema 4D, as its Resource Editor would
write it. It decides what a node looks like: the settings of a Blender node (its dropdowns and
switches) are hidden on the node and shown in the Attribute Manager, a socket shows only for
the settings Blender shows it for, Blender's panels are foldable groups, dropdowns show
Blender's labels, and the node sits in the folder of Blender's Add menu.

Ids of ports in Cinema 4D are derived from Blender's identifiers ("Base Color" -> "in.base_color")
and are stored in scene files: a socket Blender renames in a later version becomes a new port.

A property that names an object of Blender's scene (OBJECT_LINKS: the Texture Coordinate node's
"object") is a link field to an object of the Cinema 4D scene, kind 'o' in the table.
"""

import json
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
OUTPUT = os.path.join(HERE, "..", "plugin", "cyclesrender", "source", "nodespace", "cycles_nodes_table.h")
NODES_DIR = os.path.join(HERE, "..", "plugin", "cyclesrender", "res", "nodes")
NODE_LIST = os.path.join(HERE, "..", "docs", "reference", "cycles-nodes.md")
INSTALL_CPP = os.path.join(HERE, "..", "plugin", "cyclesrender", "source", "session", "blender_install.cpp")
DATABASE = "com.wolfnimations.cyclesrender.nodes"

# The supported Blender versions, oldest first: the same as SUPPORTED_VERSIONS in the plugin's
# session/blender_install.cpp (checked when the tool runs) and SUPPORTED_BLENDER in the bridge.
VERSIONS = ["5.0", "5.1", "5.2", "5.3"]
BLENDER = r"C:\Program Files\Blender Foundation\Blender {}\blender.exe"
DUMP_TIMEOUT = 600      # seconds one Blender may take before it is taken for hung and ended

# The nodes each version brought, each looked at by hand: in the node space, or left out in
# SKIP_NODES with the reason. "*" stands for every node of that version. The tool fails on a node
# of a dumped Blender that the entry of the version that brought it does not name: add the node
# here (and to SKIP_NODES if it cannot work in a material the plugin sends) after reading what it
# does in Blender's manual.
NODES_BY_VERSION = {
    "5.0": "*",     # the table of 0.1.0 (made from Blender 5.2.3) was gone through node by node
    "5.1": ["ShaderNodeRaycast"],
    "5.2": [],
    # Eevee only, all four; Light Evaluation, Light Info and Shadow Raycast work inside the input
    # tree of a Light Accumulation (measured: built from Python they render in Eevee; Cycles
    # renders a Light Accumulation black).
    "5.3": ["ShaderNodeLightAccumulation", "ShaderNodeLightEvaluation", "ShaderNodeLightInfo", "ShaderNodeShadowRaycast",
            "ShaderNodeLightIterInternalInput", "ShaderNodeLightIterInternalOutput"],
}

# Left out, with the reason (docs/reference/cycles-nodes.md lists them).
SKIP_NODES = {
    "ShaderNodeOutputLight": "the output of a light's node tree, not of a material's",
    "ShaderNodeOutputLineStyle": "Freestyle's line styles, which the plugin does not render",
    "ShaderNodeUVAlongStroke": "Freestyle's line styles, which the plugin does not render",
    "ShaderNodeScript": "its sockets are its script's: the node \"OSL Script\" of the plugin's own (tools/make_osl_node.py)",
    "ShaderNodeTexIES": "needs an IES file or text in Blender, which the plugin does not send",
    "ShaderNodeMixRGB": "Blender's old Mix node, kept for old files; Mix (ShaderNodeMix) does the same",
    "ShaderNodeEeveeSpecular": "Eevee's old Specular BSDF, kept by Blender for old files",
    "ShaderNodeOutputAOV": "writes a custom AOV, which needs AOVs in the view layer that the plugin does not make",
    "ShaderNodeLightIterInternalInput": "inserted by Blender itself around the input tree of a Light Accumulation when the "
                                        "material is compiled; not in Blender's Add menu, does nothing alone",
    "ShaderNodeLightIterInternalOutput": "inserted by Blender itself around the input tree of a Light Accumulation when the "
                                         "material is compiled; not in Blender's Add menu, does nothing alone",
}
# Sockets left out of every node, with the reason. "LightIndex" (5.3, on Attribute, Vector
# Transform and the material lighting nodes) is the light being evaluated: Blender fills it in
# itself inside the input tree of a Light Accumulation, and it shows on no node.
SKIP_SOCKETS = {"LightIndex"}
# The buttons under a file setting (nodespace/path_commands.cpp registers the commands by these ids).
PATH_COMMANDS = [("com.wolfnimations.cyclesrender.command.path.relative", "Make Relative"),
                 ("com.wolfnimations.cyclesrender.command.path.absolute", "Make Absolute")]
# The button at the top of the two output nodes, whose page Cinema 4D shows as the material's own: a command of the plugin
# (nodegraph_panel/open_command.cpp). (type of the node: id of the group, name of the group, the buttons)
PANEL_COMMAND = [("com.wolfnimations.cyclesrender.command.nodegraph.open", "Open Node Graph")]
PANEL_GROUP = ("group.panel", "Node Graph")
PANEL_NODES = ("ShaderNodeOutputMaterial", "ShaderNodeOutputWorld")
# An image sequence, a movie or UDIM tiles (since 0.5.0): the source of the image and the settings of Blender's image user, which are no properties of the node
# and so not in the dump; Blender's names and defaults (measured in 5.3.1, internal/sequences/probe_sequence.py; the same since 2.8 by
# its manual). They stand behind the file's colour space. "image:..." is no property of the node: the exporter reads them all together
# (materials/cycles_node_material.cpp). The button fills them in from the files there are (nodespace/picture_sequence.cpp).
IMAGE_NODES = ("ShaderNodeTexImage", "ShaderNodeTexEnvironment")
_PLAYS = '(prop.image_source=="SEQUENCE" || prop.image_source=="MOVIE")'
SEQUENCE_SETTINGS = [
    # identifier, port, label, kind, options, default, when it shows
    ("image:source", "prop.image_source", "Source", "e", "FILE|Single Image;SEQUENCE|Image Sequence;MOVIE|Movie;TILED|UDIM Tiles", "FILE", None),
    ("image:frames", "prop.image_sequence_frames", "Frames", "i", "", 100, _PLAYS),
    ("image:start", "prop.image_sequence_start", "Start Frame", "i", "", 1, _PLAYS),
    ("image:offset", "prop.image_sequence_offset", "Offset", "i", "", 0, _PLAYS),
    ("image:cyclic", "prop.image_sequence_cyclic", "Cyclic", "b", "", False, _PLAYS),
    ("image:refresh", "prop.image_sequence_refresh", "Auto Refresh", "b", "", False, _PLAYS),
]
SEQUENCE_COMMANDS = [("com.wolfnimations.cyclesrender.command.image.detectframes", "Detect Frames")]
SEQUENCE_GROUP = ("group.sequence", "Image Sequence")
# Properties that are no simple value. An image is replaced by a file and a colour space (below).
# "mode" is a simple value: the Mode of Combine Color and Separate Color (RGB, HSV, HSL) and of
# Light Evaluation (5.3). Script and IES Texture, the only other nodes with a "mode", are left out
# as a whole.
SKIP_PROPERTIES = {"image", "object", "script", "ies", "filepath", "bytecode", "bytecode_hash"}
# The output nodes' "is_active_output" and "target" (since 0.3.0) are settings of the node like any
# other (ports prop.is_active_output and prop.target), which the exporter reads to choose among several outputs
# as Blender does (materials/cycles_node_material.cpp, ChooseOutput); they are not sent as properties, since
# the output nodes are not written. "Active Output" starts off on every output, whatever Blender's default
# (a new World Output is active in Blender): a material saved before has no value stored and reads off, and
# with none marked the first output counts, as before.
PROPERTY_DEFAULTS = {"is_active_output": False}
# A property that names an object of Blender's scene becomes a link field to an object of Cinema 4D's
# (since 0.3.0): a port of type maxon::Uuid shown as a link, as Redshift's own nodes link a scene
# object (docs/reference/c4d-sdk.md, "A node port that links an object of the scene"). The exporter
# writes an `empty` item at the linked object's place and the node names it (materials/
# cycles_node_material.cpp). Of the nodes in the table only Texture Coordinate has such a property
# (Point Density, the other node with an object in Blender's manual, is in no dump of the supported Blenders).
# node type -> [(Blender's property, label)]; the port is "prop.<property>" like every setting's.
OBJECT_LINKS = {"ShaderNodeTexCoord": [("object", "Object")]}
# What the link field accepts, as Cinema 4D's symbols: any object.
OBJECT_ACCEPT = ["Obase"]

# The settings Blender keeps on a material next to its node tree. Cinema 4D lets only its own
# material type carry a node graph, so they cannot be parameters of a material type of ours:
# they are value-only ports of the Material Output node, and travel as the material's `props`.
# (identifier of the Blender material property, label, kind, options, default) - defaults are Blender's.
MATERIAL_SETTINGS = [
    ("displacement_method", "Displacement", "e", "BUMP|Bump Only;DISPLACEMENT|Displacement Only;BOTH|Displacement and Bump", "BUMP"),
    ("cycles.emission_sampling", "Emission Sampling", "e", "NONE|None;AUTO|Auto;FRONT|Front;BACK|Back;FRONT_BACK|Front and Back", "AUTO"),
    ("use_transparent_shadow", "Transparent Shadows", "b", "", True),
    ("cycles.use_bump_map_correction", "Bump Map Correction", "b", "", True),
    ("pass_index", "Pass Index", "i", "", 0),
    ("cycles.volume_sampling", "Volume Sampling", "e", "DISTANCE|Distance;EQUIANGULAR|Equiangular;MULTIPLE_IMPORTANCE|Multiple Importance", "MULTIPLE_IMPORTANCE"),
    ("cycles.volume_interpolation", "Volume Interpolation", "e", "LINEAR|Linear;CUBIC|Cubic", "LINEAR"),
    ("cycles.volume_step_rate", "Volume Step Rate", "f", "", 1.0),
    ("surface_render_method", "Eevee Render Method", "e", "DITHERED|Dithered;BLENDED|Blended", "DITHERED"),
    ("use_transparency_overlap", "Eevee Transparency Overlap", "b", "", True),
    ("use_backface_culling", "Eevee Backface Culling Camera", "b", "", False),
    ("use_backface_culling_shadow", "Eevee Backface Culling Shadow", "b", "", False),
    ("use_backface_culling_lightprobe_volume", "Eevee Backface Culling Light Probe", "b", "", True),
    ("use_raytrace_refraction", "Eevee Raytraced Transmission", "b", "", False),
    ("thickness_mode", "Eevee Thickness", "e", "SPHERE|Sphere;SLAB|Slab", "SPHERE"),
    ("use_thickness_from_shadow", "Eevee Thickness From Shadow", "b", "", False),
    ("max_vertex_displacement", "Eevee Max Displacement (m)", "f", "", 0.0),
    ("volume_intersection_method", "Eevee Volume Intersection", "e", "FAST|Fast;ACCURATE|Accurate", "FAST"),
]

# Nodes that keep their value on an output socket, where Cinema 4D has no control: the value is a
# setting of the node here, and travels as the node's `outputs`.
# node type -> (identifier of the output socket, kind, label, default) - defaults are Blender's.
OUTPUT_VALUES = {
    "ShaderNodeValue": ("Value", "f", "Value", 0.5),
    "ShaderNodeRGB": ("Color", "c", "Color", [0.5, 0.5, 0.5]),
    "ShaderNodeNormal": ("Normal", "v", "Normal", [0.0, 0.0, 1.0]),
}

# The Color Ramp. Cinema 4D's node descriptions have no gradient control, so the stops are plain
# settings: how many there are, and a position, colour and alpha for each. They travel as the
# node's `color_ramp`. At first as in Blender: black at 0, white at 1; further stops are white at 0.5.
# 32 stops, Blender's own limit (MAXCOLORBAND), since 0.4.0 (the plugin's translators emit up to
# 32, and a material converted to Cycles nodes keeps them); 0.1.0 to 0.3.0 had 8. Stops 9 to 32 are
# new ports and options; nothing of the first 8 changed but when they show.
RAMP_MAX_STOPS = 32
RAMP_INTERPOLATIONS = "EASE|Ease;CARDINAL|Cardinal;LINEAR|Linear;B_SPLINE|B-Spline;CONSTANT|Constant"

# The curve nodes. Each curve of a node is a setting with Cinema 4D's spline control (a port of
# type maxon::SplineMapper); the plugin samples the spline and the points travel as the node's
# `mapping` (protocol.md, "Node graphs"). At first as in Blender: a straight line across the area.
# The control knows only the square 0..1 (it rewrites a spline of another range into it on the
# first edit, measured), so a spline always lives in that square, and the square stands for the
# area of Blender's curve: 0..1, or -1..1 for Vector Curves.
# node type -> (Blender's area: min x, min y, max x, max y; [(index in Blender's mapping.curves, port, label)])
# Blender lists the curves of RGB Curves as R, G, B and then C (combined); its tabs show C first.
CURVES = {
    "ShaderNodeFloatCurve": ([0.0, 0.0, 1.0, 1.0], [(0, "prop.curve", "Curve")]),
    "ShaderNodeRGBCurve": ([0.0, 0.0, 1.0, 1.0], [(3, "prop.curve_c", "C"), (0, "prop.curve_r", "R"), (1, "prop.curve_g", "G"),
                                                  (2, "prop.curve_b", "B")]),
    "ShaderNodeVectorCurve": ([-1.0, -1.0, 1.0, 1.0], [(0, "prop.curve_x", "X"), (1, "prop.curve_y", "Y"), (2, "prop.curve_z", "Z")]),
}
# How an Image or Environment Texture's file is read. "Color" (the default) is what the plugin chooses for
# the file and the document's colour settings; "Non-Color" its numbers as they are. The four named spaces
# (since 0.4.0: what the translators send for an Octane texture, a bitmap's own profile, a baked
# file) are Blender's colour spaces, and their LABELS ARE BLENDER'S NAMES: the plugin sends the label
# (materials/cycles_node_material.cpp reads it, materials/cycles_graph_writer.cpp writes it). The first
# two options are as in 0.1.0.
IMAGE_COLORSPACES = "COLOR|Color (sRGB);DATA|Non-Color;SRGB|sRGB;LINEAR_REC709|Linear Rec.709;ACESCG|ACEScg;ACES2065_1|ACES2065-1"

# What the curve does left and right of its first and last point; Blender's default is EXTRAPOLATED.
CURVE_EXTEND = "HORIZONTAL|Horizontal;EXTRAPOLATED|Extrapolated"

# Blender's foldable panels on a node: (title, open at first, identifier of the first input in it).
# A panel runs to the next one; panels come after the loose inputs. Blender does not tell Python
# about them: they are read from source/blender/nodes/shader/nodes/node_shader_*.cc (add_panel).
PANELS = {
    "ShaderNodeBsdfPrincipled": [("Diffuse", False, "Diffuse Roughness"), ("Subsurface", False, "Subsurface Weight"),
                                 ("Specular", False, "Specular IOR Level"), ("Transmission", False, "Transmission Weight"),
                                 ("Coat", False, "Coat Weight"), ("Sheen", False, "Sheen Weight"), ("Emission", False, "Emission Color"),
                                 ("Thin Film", False, "Thin Film Thickness")],
    "ShaderNodeBsdfGlass": [("Thin Film", False, "Thin Film Thickness")],
    "ShaderNodeBsdfMetallic": [("Thin Film", False, "Thin Film Thickness")],
    "ShaderNodeVolumeCoefficients": [("Absorption", True, "Absorption Coefficients"), ("Scatter", True, "Scatter Coefficients"),
                                     ("Emission", True, "Emission Coefficients")],
}

# The folders of the nodes in the Asset Browser: Blender's Add menu below "Cycles Nodes".
CATEGORY_ROOT = "com.wolfnimations.cyclesrender.assetcategory.nodes"
CATEGORY_ROOT_LABEL = "Cycles Nodes"
# The folder "Cycles Nodes" is in: Cinema 4D's "Nodes" (maxon::AssetCategoryNodes of the 2025 to 2027 SDKs; the
# same id in 2024's asset library), the parent of Maxon's own node folders (Material, Utility, Math, ...), which
# the Node Editor's node popup and the Asset Browser show at their top. Without a parent it was filed under
# "Uncategorized" (0.3.0).
CATEGORY_ROOT_PARENT = "category@52d8f01357834200aa0dc28f0e61bbb3"
# For nodes Blender's menu does not list (older nodes kept for old files), by colour tag.
MENU_BY_TAG = {"SHADER": "Shader", "TEXTURE": "Texture", "INPUT": "Input", "OUTPUT": "Output", "COLOR": "Color", "VECTOR": "Utilities/Vector",
               "CONVERTER": "Utilities/Math"}

SOCKET_KINDS = {"NodeSocketShader": "s", "NodeSocketColor": "c", "NodeSocketString": "t", "NodeSocketBool": "b", "NodeSocketInt": "i"}


def socket_kind(name):
    if name in SOCKET_KINDS:
        return SOCKET_KINDS[name]
    if name.startswith("NodeSocketVector") or name == "NodeSocketRotation":
        return "v"
    if name.startswith("NodeSocketFloat"):
        return "f"
    return None


def port_id(prefix, identifier):
    return prefix + re.sub(r"[^a-z0-9]+", "_", identifier.lower()).strip("_")


def category_id(path):
    return CATEGORY_ROOT + "".join("." + re.sub(r"[^a-z0-9]+", "", part.lower()) for part in path.split("/") if part)


def c_string(text):
    return '"' + str(text).replace("\\", "\\\\").replace('"', '\\"') + '"'


def numbers(value, count=4):
    values = list(value) if isinstance(value, list) else [value if isinstance(value, (int, float)) else 0.0]
    values = [float(v) for v in values][:count] + [0.0] * (count - len(values))
    return "{ " + ", ".join(repr(v) for v in values) + " }"


# ------------------------------------------------------------------------------------------------
# Cinema 4D's description database, as the JSON its Resource Editor would write.
D = "net.maxon.description."


def value(kind, content, array=False):
    if array:
        return {"dataType": kind, "isArray": True, "content": content}
    return {"dataType": kind, "content": content}


def dictionary(pairs):
    fast = []
    for key in sorted(pairs):
        fast += [key, pairs[key]]
    return {"referenceDataType": "net.maxon.interface.datadictionary-C",
            "_impl": {"_mode": 1, "_keyType": "net.maxon.datatype.internedid", "_fastData": fast}}


def entry(command, identifier, more=None):
    pairs = {D + "base.command": value("net.maxon.datatype.id", command),
             D + "base.identifier": value("net.maxon.datatype.internedid", identifier)}
    pairs.update(more or {})
    return dictionary(pairs)


def include():
    return dictionary({D + "base.command": value("net.maxon.datatype.id", "include"),
                       D + "base.identifier": value("net.maxon.datatype.internedid", "net.maxon.node.base"),
                       D + "data.base.generateignoreheader": value("bool", True),
                       D + "data.base.include": value("net.maxon.datatype.id", "net.maxon.node.base")})


def definition(info, entries):
    return {"referenceClassType": "net.maxon.class.datadescriptiondefinition",
            "_info": dictionary(info) if info else {"referenceDataType": "net.maxon.interface.datadictionary-C", "_impl": {"_mode": 0}},
            "_description": entries}


def name_string(content):
    return {D + "string.base.translatedstring": value("net.maxon.interface.string-C", content)}


# kind of a port -> (data type, type of the default as stored, widget)
PORT_TYPES = {"f": ("float", "float64", "net.maxon.ui.number"), "i": ("int", "int64", "net.maxon.ui.number"),
              "b": ("bool", "bool", "net.maxon.ui.bool"),
              "c": ("net.maxon.parametrictype.col<3,float>", "net.maxon.parametrictype.col<3,float64>", "net.maxon.ui.color"),
              "s": ("net.maxon.parametrictype.col<3,float>", None, "net.maxon.ui.color"),
              "v": ("net.maxon.parametrictype.vec<3,float>", "net.maxon.parametrictype.vec<3,float64>", "net.maxon.ui.vector"),
              "t": ("net.maxon.interface.string-C", "net.maxon.interface.string-C", "net.maxon.ui.string"),
              "u": ("net.maxon.interface.url-C", None, "net.maxon.ui.url"),
              "e": ("net.maxon.datatype.id", "net.maxon.datatype.id", "net.maxon.ui.enum"),
              "k": ("net.maxon.interface.splinemapper-C", "net.maxon.interface.splinemapper-C", "net.maxon.ui.splinemapper"),
              # A link to an object of the scene (OBJECT_LINKS): no default, the field starts empty.
              "o": ("net.maxon.interface.uuid-C", None, "net.maxon.ui.baselink")}

# A knot of a spline (maxon::SplineMapperKnot) as Cinema 4D writes it: interpolation 0 is Bezier,
# 1 linear, 2 cubic; the flags hold the knot's id in their upper 16 bits.
SPLINE_BEZIER = 0


def spline_knot(x, y, tangent_x, tangent_y, knot_id):
    return {"position": {"x": x, "y": y}, "interpolation": SPLINE_BEZIER, "tangentLeft": {"x": -tangent_x, "y": -tangent_y},
            "tangentRight": {"x": tangent_x, "y": tangent_y}, "flags": knot_id << 16}


def straight_spline(stored):
    """A spline of two Bezier knots in the corners of the square 0..1, the only range Cinema 4D's
    control shows, its tangents along the line: a straight line, which bends as soon as a knot or
    tangent is moved. The same as CreateCyclesCurve() in nodespace/cycles_nodes.cpp."""
    third = 1.0 / 3.0
    return value(stored, {"referenceDataType": stored, "_knots": [spline_knot(0.0, 0.0, third, third, 1), spline_knot(1.0, 1.0, third, third, 2)],
                          "_min": {"x": 0.0, "y": 0.0}, "_max": {"x": 1.0, "y": 1.0}, "_tension": 1.0,
                          "_linkTangent": False, "_linkPosition": False, "_snap": False})


# How a number steps and whether it is a slider (0.3.0; the maintainer: "A lot of the material values
# increment in whole values while sliding them. While In Blender they increment in decimal values."). From what
# Blender's interface does with the socket or property (dump_blender_nodes.py, "ui"), into the keys of the layout
# (core.framework, maxon/datadescription_ui.h; written as Maxon's own nodes write them):
# - a float steps by Blender's step, which RNA keeps in hundredths of a unit (1 is 0.01, 10 is 0.1), on a slider by
#   at most a hundredth of its range; with no step (0) Cinema 4D's own step stays;
# - the range known is the socket class's (a factor 0..1, a percentage 0..100) or a property's: a socket's own
#   range is not readable from Python (dump_blender_nodes.py), so a plain float socket has none;
# - a float and a whole number are a slider wherever they have a usable range (the maintainer: "Instead of only
#   integer sliders I also meant float sliders"): Blender's soft range when it is finite, else its hard range,
#   bounded on both sides and at most SLIDER_SPAN wide (Blender's ±1000 of a Noise's Scale or ±10000 of a Math
#   value is no range a slider can serve); that range is the slider's ("addminmax", the slider's limits, not the
#   value's);
# - a whole number steps by 1;
# - no hard limit is added (the ports had none, and a typed value beyond the slider stays what was typed).
SLIDER_SPAN = 100.0
# The settings the plugin keeps for Blender without a socket or node property of Blender's (a Color Ramp's stops,
# an output's value, the material's own settings): Blender's step and range for the property each stands for
# (ColorRampElement.position and alpha 0..1, Material.pass_index, cycles.volume_step_rate, max_vertex_displacement
# in metres, the Value node's output), in the form of the dump's "ui". Port prefix -> ui.
OWN_NUMBERS = {
    "prop.ramp_position_": {"step": 1, "soft_min": 0.0, "soft_max": 1.0},
    "prop.ramp_alpha_": {"step": 1, "soft_min": 0.0, "soft_max": 1.0},
    "prop.output_value": {"step": 10},
    "prop.material_pass_index": {"step": 1},
    "prop.material_cycles_volume_step_rate": {"step": 10},
    "prop.material_max_vertex_displacement": {"step": 1},
}


def own_number(port):
    return next((ui for prefix, ui in OWN_NUMBERS.items() if port.startswith(prefix)), None)
UI_STEP = D + "ui.base.addminmax.stepvalue"
UI_SLIDER = D + "ui.net.maxon.ui.number.slider"
UI_LIMIT, UI_MIN, UI_MAX = D + "ui.base.addminmax.limitvalue", D + "ui.base.addminmax.minvalue", D + "ui.base.addminmax.maxvalue"


def number_plan(kind, number):
    """(step, slider range or None) for a number port from Blender's "ui" of it; (None, None) when nothing applies."""
    if kind not in ("f", "i") or not number:
        return None, None
    low = number.get("soft_min") if number.get("soft_min") is not None else number.get("min")
    high = number.get("soft_max") if number.get("soft_max") is not None else number.get("max")
    bounded = low is not None and high is not None and 0 < high - low <= SLIDER_SPAN
    if kind == "i":
        return 1, ((int(low), int(high)) if bounded else None)
    step = (number.get("step") or 0) / 100.0
    slider = (float(low), float(high)) if bounded else None
    if slider:
        # A slider moves by at most a hundredth of its range (a factor by 0.01, where Blender's step says 0.1).
        step = min(step, (high - low) / 100.0) if step > 0 else (high - low) / 100.0
    return (step if step > 0 else None), slider


def number_layout(kind, number):
    step, slider = number_plan(kind, number)
    stored = "int64" if kind == "i" else "float64"
    ui = {}
    if step is not None:
        ui[UI_STEP] = value(stored, step)
    if slider is not None:
        ui[UI_SLIDER] = value("bool", True)
        ui[UI_LIMIT] = value("bool", True)
        ui[UI_MIN] = value(stored, slider[0])
        ui[UI_MAX] = value(stored, slider[1])
    return ui


def default_value(kind, default):
    stored = PORT_TYPES[kind][1]
    if stored is None or default is None:
        return None
    if kind == "k":
        return straight_spline(stored)     # the default of a curve setting is Blender's area, for the table
    first = default[0] if isinstance(default, list) else default
    if kind == "c":
        return value(stored, {"r": float(default[0]), "g": float(default[1]), "b": float(default[2])})
    if kind == "v":
        v = (list(default) if isinstance(default, list) else [default]) + [0.0, 0.0, 0.0]
        return value(stored, {"x": float(v[0]), "y": float(v[1]), "z": float(v[2])})
    if kind == "f":
        return value(stored, float(first))
    if kind == "i":
        return value(stored, int(first))
    if kind == "b":
        return value(stored, bool(first))
    return value(stored, str(default))


def condition(rule, property_ports, one_is_enough=False):
    """{"data_type": ["RGBA", "ROTATION"]} -> (prop.data_type=="RGBA" || prop.data_type=="ROTATION"). Of several
    settings each has to have one of its values, or, with one_is_enough, any one of them."""
    parts = []
    for name, values in (rule or {}).items():
        if name not in property_ports:
            return None
        port, kind = property_ports[name]
        if kind == "b":
            terms = [port if v else "!" + port for v in values]
        else:
            terms = [f'{port}=="{v}"' for v in values]
        parts.append("(" + " || ".join(terms) + ")")
    return (" || " if one_is_enough else " && ").join(parts) if parts else None


def table_rule(rule, enabled, property_ports, one_is_enough=False):
    """The same rule for the plugin's table: "prop.data_type=RGBA|ROTATION&prop.clamp=1", "!" for never, "" for always;
    "prop.sky_type=PREETHAM|HOSEK_WILKIE/prop.sun_disc=0" where one of the settings is enough (IsCyclesSocketShown in
    nodespace/cycles_nodes.cpp reads it)."""
    parts = []
    for name, values in (rule or {}).items():
        if name not in property_ports:
            return ""
        port, kind = property_ports[name]
        parts.append(port + "=" + "|".join(("1" if v else "0") if kind == "b" else str(v) for v in values))
    if not parts:
        return "" if enabled else "!"
    return ("/" if one_is_enough else "&").join(parts)


def field(item, key):
    """A value of an entry(), or None."""
    fast = item["_impl"].get("_fastData", [])
    return fast[fast.index(key) + 1]["content"] if key in fast[::2] else None


def common_count(entries):
    """How many entries at the start belong to every node (the include, the preview's), not to this one."""
    count = 0
    while count < len(entries) and str(field(entries[count], D + "base.identifier")).startswith("net.maxon.node.base"):
        count += 1
    return count


class Description:
    """The three descriptions of one node: data, layout, names."""

    def __init__(self, asset, label, menu, version_dependent=False):
        self.asset = asset
        self.label = label
        self.menu = menu
        self.data = [include()]
        # A preview is the whole material's ball, whatever the node (Cinema 4D cannot compute
        # these nodes): it belongs on the material's thumbnail, and is folded away on the nodes.
        # Except on a node that not every supported Blender has (version_dependent: newer than
        # the oldest version): its preview is a card that says whether the Blender chosen in the
        # Preferences has the node (VersionCard() in nodespace/cycles_nodespace.cpp). Whether a
        # node shows a preview cannot follow the Preferences (measured 2026-11-16: a description
        # is read once, the port description provider is not asked about a node's own
        # attributes, a value set in InstantiateImpl is overridden by the description), so these
        # nodes always show it; the card's picture follows the chosen Blender.
        self.data.append(entry("attribute", "net.maxon.node.base.displaypreview", {
            D + "data.base.datatype": value("net.maxon.datatype.id", "bool"), D + "data.base.defaultvalue": value("bool", version_dependent)}))
        # ... and out of the Node Editor altogether: neither the "Preview" tab of a selected node
        # (it must stay for the card: hiding it hides the picture on the node too, measured) nor
        # the switch that would show it on the node.
        hidden = {D + "ui.base.show": value("net.maxon.interface.cstring-C", "false")}
        self.ui = [include(), entry("attribute", "net.maxon.node.base.displaypreview", hidden)]
        if not version_dependent:
            self.ui.append(entry("group", "net.maxon.node.base.preview", hidden))
            self.ui.append(entry("attribute", "net.maxon.node.base.nodepreviewimage", hidden))
        self.strings = [include()]

    def group(self, identifier, label, is_open, on_node):
        """A foldable section of the Inputs tab (and, with on_node, of the node)."""
        self.data.append(entry("group", identifier))
        self.ui.append(entry("group", identifier, {D + "ui.base.groupid": value("net.maxon.datatype.internedid", "net.maxon.node.base.group.inputs"),
                                                   D + "ui.base.groupdefaultopen": value("bool", is_open),
                                                   D + "ui.base.showgroupinportlist": value("bool", on_node)}))
        self.strings.append(entry("group", identifier, name_string(label)))

    def tab(self, identifier, label):
        """A tab of its own in the Node Editor's Attribute Manager, beside Basic and Inputs: a group
        without a parent group, as net.maxon.node.base declares its Basic, Inputs and Outputs and
        as the Substance node of Cinema 4D 2027 adds its own (read in the installation's
        resource.zip; docs/reference/c4d-sdk.md, "How a node looks"). What it holds counts as
        inputs; it does not show on the node."""
        self.data.append(entry("group", identifier))
        self.ui.append(entry("group", identifier, {D + "ui.base.defaultclassification": value("net.maxon.datatype.id", "input"),
                                                   D + "ui.base.groupdefaultopen": value("bool", True),
                                                   D + "ui.base.showgroupinportlist": value("bool", False)}))
        self.strings.append(entry("group", identifier, name_string(label)))

    def port(self, identifier, label, kind, default, output=False, group=None, hidden=False, constant=False, show=None, options=None,
             preview=False, number=None):
        data_type, _stored, widget = PORT_TYPES[kind]
        data = {D + "data.base.classification": value("net.maxon.datatype.id", "output" if output else "input"),
                D + "data.base.datatype": value("net.maxon.datatype.id", data_type)}
        stored = None if output else default_value(kind, default)
        if stored is not None:
            data[D + "data.base.defaultvalue"] = stored
        if options:
            data[D + "data.base.enum"] = value("(net.maxon.datatype.id,net.maxon.datatype.data)",
                                               [{"_0": name, "_1": value("net.maxon.datatype.id", name)} for name, _label in options], array=True)
        if constant:
            data["net.maxon.node.attribute.constantparameter"] = value("bool", True)
        if hidden:
            data["net.maxon.node.attribute.hideportinnodegraph"] = value("bool", True)
        if preview:
            # The port the node's preview is asked for (the version card): without it Cinema 4D
            # asked only for nodes with inputs and a colour output (measured).
            data["net.maxon.node.attribute.ispreviewport"] = value("bool", True)
        self.data.append(entry("attribute", identifier, data))
        ui = {D + "ui.base.groupid": value("net.maxon.datatype.internedid",
                                           group or ("net.maxon.node.base.group.outputs" if output else "net.maxon.node.base.group.inputs")),
              D + "ui.base.guitypeid": value("net.maxon.datatype.id", widget)}
        if show:
            ui[D + "ui.base.show"] = value("net.maxon.interface.cstring-C", show)
        if kind == "o":
            # What can be dropped into the link field (DESCRIPTION::UI::BASE::BASELINK_ACCEPT).
            ui[D + "ui.base.baselink.accept"] = value("net.maxon.datatype.id", OBJECT_ACCEPT, array=True)
        if not output:
            ui.update(number_layout(kind, number))
        self.ui.append(entry("attribute", identifier, ui))
        self.strings.append(entry("attribute", identifier, name_string(label)))
        for name, option_label in options or []:
            self.strings.append(entry("string", f"{identifier}#enum#{name}", name_string(option_label)))

    def buttons(self, identifier, label, commands, show=None):
        """A row of buttons in the Attribute Manager, each a command of the plugin (registered under
        its id in maxon::CommandClasses, nodespace/path_commands.cpp), as Maxon's own Image node has
        its "Reload Image" and the like: a group of two columns in the layout and a "command" entry
        with the command type "button" per button; nothing in the data."""
        shown = {D + "ui.base.show": value("net.maxon.interface.cstring-C", show)} if show else {}
        self.data.append(entry("group", identifier))
        self.ui.append(entry("group", identifier, {D + "ui.base.groupid": value("net.maxon.datatype.internedid", "net.maxon.node.base.group.inputs"),
                                                   D + "ui.base.groupcolumns": value("int64", len(commands)),
                                                   D + "ui.base.grouptitlebar": value("bool", False), **shown}))
        self.strings.append(entry("group", identifier, name_string(label)))
        for command, text in commands:
            self.ui.append(entry("command", command, {D + "ui.base.commandtype": value("net.maxon.datatype.id", "button"),
                                                      D + "ui.base.groupid": value("net.maxon.datatype.internedid", identifier), **shown}))
            self.strings.append(entry("command", command, name_string(text)))

    def sequence(self):
        """The settings of an image sequence and their button."""
        for _identifier, port, label, kind, items, default, show in SEQUENCE_SETTINGS:
            self.port(port, label, kind, default, hidden=True, constant=True, options=options_of(items), show=show, number=None)
        self.buttons(*SEQUENCE_GROUP, SEQUENCE_COMMANDS, show=_PLAYS)

    def panel_button(self):
        """The button that opens the node graph panel, above everything else on the page: right behind the entries every node has."""
        before = [len(entries) for entries in (self.data, self.ui, self.strings)]
        self.buttons(*PANEL_GROUP, PANEL_COMMAND)
        for entries, count in zip((self.data, self.ui, self.strings), before):
            added = entries[count:]
            del entries[count:]
            at = common_count(entries)
            entries[at:at] = added

    def finish(self):
        self.strings.append(entry("exportedstring", "net.maxon.object.base.name", name_string(self.label)))
        return (definition({D + "data.info.classification": value("net.maxon.datatype.id", "node")}, self.data),
                definition({D + "ui.info.menucategory": value("net.maxon.datatype.id", category_id(self.menu))}, self.ui),
                definition({}, self.strings))


def write_database(descriptions, folders):
    data, ui, strings = [], [], []
    # A folder's name is found like a node's: as the name in a description under the folder's id.
    for path, label, _parent in folders:
        strings += [category_id(path), definition({}, [entry("exportedstring", "net.maxon.object.base.name", name_string(label))])]
    for description in descriptions:
        d, u, s = description.finish()
        data += [description.asset, d]
        ui += [description.asset, u]
        strings += [description.asset, s]
    os.makedirs(NODES_DIR, exist_ok=True)
    with open(os.path.join(NODES_DIR, DATABASE + ".db.json"), "w", encoding="utf-8", newline="\n") as file:
        json.dump({"identification": "net.maxon.fileid.descriptiondefinition",
                   "content": {"_descriptionsVersion": 6, "_descriptions": data, "_guiDescriptionsVersion": 6, "_guiDescriptions": ui}}, file, separators=(",", ":"))
    with open(os.path.join(NODES_DIR, DATABASE + ".db.en-US.json"), "w", encoding="utf-8", newline="\n") as file:
        json.dump({"identification": "net.maxon.fileid.descriptiondefinition", "content": {"_dbVersion": 6, "_db": strings}}, file, separators=(",", ":"))


def property_row(identifier, port, label, kind, items, default, since):
    """A row of the plugin's table for a setting; a colour or vector default goes as "r g b" text,
    the area of Blender's curve that a curve setting stands for as "min_x min_y max_x max_y"."""
    text = default if isinstance(default, str) else (" ".join(repr(float(v)) for v in default) if isinstance(default, list) else "")
    number = float(default) if isinstance(default, (int, float, bool)) else 0.0
    return f'\t{{ {c_string(identifier)}, {c_string(port)}, {c_string(label)}, \'{kind}\', {c_string(items)}, {c_string(text)}, {number!r}, {since} }},'


def options_of(items):
    """"ID|Label;ID|Label|503" -> [(ID, Label), ...]; a third part is the version code of an option
    that came after its setting (version_code)."""
    return [tuple(item.split("|")[:2]) for item in items.split(";") if item]


# ------------------------------------------------------------------------------------------------
# Versions.

def version_code(version):
    """"5.3" -> 503, as the table and the plugin compare versions (major * 100 + minor)."""
    major, minor = version.split(".")[:2]
    return int(major) * 100 + int(minor)


def plugin_versions():
    """The versions in SUPPORTED_VERSIONS of the plugin's session/blender_install.cpp."""
    text = open(INSTALL_CPP, encoding="utf-8").read()
    block = text[text.index("SUPPORTED_VERSIONS[]"):]
    block = block[:block.index("};")]
    return [f"{major}.{minor}" for major, minor in re.findall(r"\{\s*(\d+),\s*(\d+),", block)]


def dump_all(executables):
    """Asks each Blender for its nodes: {"5.2": dump, ...}, oldest first."""
    dumps = {}
    for blender in executables:
        with tempfile.TemporaryDirectory(prefix="cyclesrender_") as folder:
            out = os.path.join(folder, "nodes.json")
            subprocess.run([blender, "-b", "--factory-startup", "--python", os.path.join(HERE, "dump_blender_nodes.py"), "--", out],
                           check=True, stdout=subprocess.DEVNULL, timeout=DUMP_TIMEOUT)
            if not os.path.exists(out):     # Blender ends with 0 after an error in the script too
                sys.exit(f"{blender} wrote no list of its nodes; its error is above.")
            with open(out, encoding="utf-8") as file:
                data = json.load(file)
        version = ".".join(data["blender"].split(".")[:2])
        if version in dumps:
            sys.exit(f"Two of the executables are Blender {version}.")
        dumps[version] = data
    return dict(sorted(dumps.items(), key=lambda item: version_code(item[0])))


class Union:
    """Every node of every dumped version, as the newest version that has it describes it, and
    the first version that has each node, socket, setting and option."""

    def __init__(self, dumps):
        self.dumps = dumps
        self.versions = list(dumps)
        self.since = {}         # ("node", type) / ("in"|"out"|"prop", type, identifier) / ("option", type, prop, item) -> version
        self.newest = {}        # type -> (version, node)
        self.menus = {}
        self.problems = []      # what makes the tool fail
        self.defaults = []      # (type, what, {version: default}) where versions differ
        seen = {}               # key -> versions that have it
        for version, data in dumps.items():
            for node in data["nodes"]:
                kind = node["type"]
                self.newest[kind] = (version, node)
                self.menus[kind] = data["menus"].get(kind)
                keys = [("node", kind)]
                keys += [("in", kind, s["identifier"]) for s in node["inputs"]]
                keys += [("out", kind, s["identifier"]) for s in node["outputs"]]
                for prop in node["properties"]:
                    keys.append(("prop", kind, prop["identifier"]))
                    keys += [("option", kind, prop["identifier"], item[0]) for item in prop.get("items", [])]
                for key in keys:
                    seen.setdefault(key, []).append(version)
        for key, versions in seen.items():
            self.since[key] = versions[0]
            # What a version had and a later one lacks: the table has no "until". A node counts against every
            # version, what is on a node against those that have the node (a node that is gone is named once).
            node_versions = self.versions if key[0] == "node" else seen[("node", key[1])]
            later = [v for v in node_versions if version_code(v) > version_code(versions[0]) and v not in versions]
            if later:
                self.problems.append(f"{' '.join(key)}: in Blender {versions[0]}, gone in {', '.join(later)}; "
                                     f"the table cannot say that something ends with a version")
        # Defaults that differ between versions (the table takes the newest).
        for kind, (_version, _node) in sorted(self.newest.items()):
            for side in ("inputs", "properties"):
                values = {}
                for version, data in dumps.items():
                    for node in data["nodes"]:
                        if node["type"] != kind:
                            continue
                        for entry in node[side]:
                            values.setdefault(entry["identifier"], {})[version] = entry.get("default")
                for identifier, by_version in values.items():
                    if len({json.dumps(v) for v in by_version.values()}) > 1:
                        self.defaults.append((kind, identifier, by_version))

    def nodes(self):
        return [self.newest[kind][1] for kind in sorted(self.newest)]

    def code(self, *key):
        return version_code(self.since[key])

    def check_reviewed(self):
        """Every node is named for the version that brought it (NODES_BY_VERSION) or left out (SKIP_NODES)."""
        for version in self.versions:
            if version not in NODES_BY_VERSION:
                self.problems.append(f"Blender {version} is not in NODES_BY_VERSION: look at the nodes it brings and add it")
        for kind in sorted(self.newest):
            first = self.since[("node", kind)]
            reviewed = NODES_BY_VERSION.get(first)
            if reviewed == "*" and first == self.versions[0]:
                continue
            if reviewed is not None and kind in reviewed:
                continue
            self.problems.append(f"{kind} ({self.newest[kind][1]['label']}) came with Blender {first} and is named neither in "
                                 f"NODES_BY_VERSION[\"{first}\"] nor in SKIP_NODES: read what it does and add it")
        for version, kinds in NODES_BY_VERSION.items():
            if kinds == "*" or version not in self.versions:
                continue
            for kind in kinds:
                if self.since.get(("node", kind)) != version:
                    self.problems.append(f"NODES_BY_VERSION[\"{version}\"] names {kind}, which "
                                         + (f"came with Blender {self.since[('node', kind)]}" if ("node", kind) in self.since else "no Blender has"))

    def report(self):
        """What each version adds, in words."""
        lines = []
        for version, data in self.dumps.items():
            for kind, reason in sorted(data["failed"].items()):
                lines.append(f"Blender {version} does not create {kind} in a material's node tree: {reason}")
            for node in data["nodes"]:
                for socket in node["show_unclear"]:
                    lines.append(f"WARNING: Blender {version}, {node['type']} {socket}: which settings show it together was not found; "
                                 f"the table says every one of {', '.join(node['show'][socket])}")
        for version in self.versions[1:]:
            added = sorted(key for key, first in self.since.items() if first == version)
            nodes = [key[1] for key in added if key[0] == "node"]
            # (The options of a setting that is new itself are not listed again.)
            rest = [key for key in added if key[0] != "node" and key[1] not in nodes
                    and not (key[0] == "option" and self.since.get(("prop", key[1], key[2])) == version)]
            lines.append(f"Blender {version} adds {len(nodes)} node(s) and {len(rest)} socket(s), setting(s) and option(s) to older nodes:")
            for kind in nodes:
                lines.append(f"  node {kind} ({self.newest[kind][1]['label']})" + (" - left out" if kind in SKIP_NODES else ""))
            for key in rest:
                lines.append("  " + {"in": "input", "out": "output", "prop": "setting", "option": "option"}[key[0]] + " " + " ".join(key[1:]))
        for kind, identifier, by_version in self.defaults:
            lines.append(f"Default of {kind} {identifier} differs: " + ", ".join(f"{v} {d}" for v, d in by_version.items())
                         + "; the table uses the newest")
        return lines


def since_text(code):
    return f"{code // 100}.{code % 100}"


def write_node_list(union, skipped):
    """docs/reference/cycles-nodes.md: every node with the version it exists from."""
    blender = ", ".join(data["blender"] for data in union.dumps.values())
    lines = ["<!-- Generated by tools/make_nodes.py. Do not edit: run the script again. -->", "",
             "# Blender's shader nodes by version", "",
             f"Every shader node of the supported Blender versions ({blender}), the version it exists from, and whether "
             "it is in the Cycles node space of Cinema 4D. With an older Blender chosen in the Preferences, a node of a newer "
             "version is left out of what is sent, and so are its wires, with a line in the console; the Node Editor marks "
             "such a node (`docs/reference/c4d-sdk.md`, \"A node the chosen Blender does not have\").", "",
             "| Node | Blender type | From | In the node space |", "|---|---|---|---|"]
    for node in sorted(union.nodes(), key=lambda n: (union.code("node", n["type"]), n["label"])):
        kind = node["type"]
        where = "left out: " + SKIP_NODES[kind] if kind in SKIP_NODES else "yes, in " + (union.menus.get(kind) or MENU_BY_TAG.get(node["color_tag"], "Utilities"))
        lines.append(f"| {node['label']} | `{kind}` | {union.since[('node', kind)]} | {where} |")
    lines += ["", "## Added to nodes of an older version", "",
              "Sockets, settings and dropdown options a later version added to a node that an older version has already. "
              "With an older Blender each is left out of what is sent; the console names it where it matters (wired, or a "
              "value other than its default, which is what the older Blender does).", "",
              "| Node | Added | From |", "|---|---|---|"]
    names = {"in": "input", "out": "output", "prop": "setting", "option": "option"}
    for key, first in sorted(union.since.items(), key=lambda item: (version_code(item[1]), item[0])):
        if key[0] == "node" or first == union.versions[0] or union.since[("node", key[1])] == first or key[1] in SKIP_NODES:
            continue
        if key[0] == "option" and union.since.get(("prop", key[1], key[2])) == first:
            continue        # the options of a setting that is new itself
        if key[2] == "__extend__" or (key[0] == "prop" and key[2] in SKIP_PROPERTIES):
            continue        # not in the node space at all
        what = f"{names[key[0]]} {' of '.join(reversed(key[2:])) if key[0] == 'option' else key[2]}"
        note = " (not in the node space: " + skipped[key] + ")" if key in skipped else ""
        if key == ("prop", "ShaderNodeRaycast", "active_index"):
            note = " (which socket of the node's list of attributes is selected in Blender's sidebar; no effect on the render)"
        lines.append(f"| {union.newest[key[1]][1]['label']} | {what}{note} | {first} |")
    if union.defaults:
        lines += ["", "## Defaults that differ between versions", "",
                  "A new node in Cinema 4D takes the default of the newest version; the plugin sends every value, so a "
                  "material renders the same on every version.", "", "| Node | Socket or setting | Defaults |", "|---|---|---|"]
        for kind, identifier, by_version in union.defaults:
            lines.append(f"| {union.newest[kind][1]['label']} | {identifier} | "
                         + ", ".join(f"{v}: {round(d, 6) if isinstance(d, float) else d}" for v, d in by_version.items()) + " |")
    with open(NODE_LIST, "w", encoding="utf-8", newline="\n") as file:
        file.write("\n".join(lines) + "\n")


# ------------------------------------------------------------------------------------------------
def write_panel_button():
    """Puts the button of PANEL_COMMAND into the two .json files as they are, where a whole run puts it, and changes nothing else:
    it is the plugin's own and asks nothing of a Blender. For a machine without every supported version."""
    identifiers = {PANEL_GROUP[0]} | {command for command, _text in PANEL_COMMAND}
    asset_of = {kind: "com.wolfnimations.cyclesrender.node." + kind[len("ShaderNode"):].lower() for kind in PANEL_NODES}
    button = Description("", "", "")
    for entries in (button.data, button.ui, button.strings):
        del entries[:]
    button.buttons(*PANEL_GROUP, PANEL_COMMAND)
    parts = {".db.json": [("_descriptions", button.data), ("_guiDescriptions", button.ui)], ".db.en-US.json": [("_db", button.strings)]}
    for suffix, lists in parts.items():
        path = os.path.join(NODES_DIR, DATABASE + suffix)
        with open(path, encoding="utf-8") as file:
            stored = json.load(file)
        for key, added in lists:
            table = stored["content"][key]
            for asset in asset_of.values():
                entries = table[table.index(asset) + 1]["_description"]
                entries[:] = [item for item in entries if field(item, D + "base.identifier") not in identifiers]
                at = common_count(entries)
                entries[at:at] = added
        with open(path, "w", encoding="utf-8", newline="\n") as file:
            json.dump(stored, file, separators=(",", ":"))
    print(f"The button \"{PANEL_COMMAND[0][1]}\" is on {len(asset_of)} nodes; nothing else was changed.")


def write_image_sequence():
    """Puts SEQUENCE_SETTINGS into the table and the two .json files as they are, where a whole run puts them, and changes nothing else."""
    made = Description("", "", "")
    for entries in (made.data, made.ui, made.strings):
        del entries[:]
    made.sequence()
    identifiers = {field(item, D + "base.identifier") for entries in (made.data, made.ui, made.strings) for item in entries}
    before = "prop.projection"      # the setting that follows on both nodes
    parts = {".db.json": [("_descriptions", made.data), ("_guiDescriptions", made.ui)], ".db.en-US.json": [("_db", made.strings)]}
    for suffix, lists in parts.items():
        path = os.path.join(NODES_DIR, DATABASE + suffix)
        with open(path, encoding="utf-8") as file:
            stored = json.load(file)
        for key, added in lists:
            table = stored["content"][key]
            for kind in IMAGE_NODES:
                entries = table[table.index("com.wolfnimations.cyclesrender.node." + kind[len("ShaderNode"):].lower()) + 1]["_description"]
                entries[:] = [item for item in entries if field(item, D + "base.identifier") not in identifiers]
                at = [field(item, D + "base.identifier") for item in entries].index(before)
                entries[at:at] = added
        with open(path, "w", encoding="utf-8", newline="\n") as file:
            json.dump(stored, file, separators=(",", ":"))

    with open(OUTPUT, encoding="utf-8") as file:
        lines = file.read().split("\n")
    since = version_code(VERSIONS[0])
    rows = [property_row(*row[:6], since) for row in SEQUENCE_SETTINGS]
    starts = tuple(f"\t{{ {c_string(row[0])}," for row in SEQUENCE_SETTINGS)
    lines = [line for line in lines if not line.startswith(starts)]
    for kind in IMAGE_NODES:
        name = kind[len("ShaderNode"):].upper() + "_PROPERTIES"
        first = lines.index(f"static const CyclesProperty {name}[] =") + 2
        at = next(i for i in range(first, len(lines)) if lines[i].startswith('\t{ "projection",'))
        lines[at:at] = rows
        count = lines.index("};", first) - first
        entry_at = next(i for i, line in enumerate(lines) if line.startswith(f"\t{{ {c_string(kind)},"))
        lines[entry_at] = re.sub(name + r", \d+", f"{name}, {count}", lines[entry_at])
    with open(OUTPUT, "w", encoding="utf-8", newline="\n") as file:
        file.write("\n".join(lines))
    print(f"The settings of an image sequence are on {len(IMAGE_NODES)} nodes; nothing else was changed.")


def main():
    if {"-h", "--help"} & set(sys.argv[1:]):
        print(__doc__)
        return
    if sys.argv[1:] == ["--panel-button"]:
        write_panel_button()
        return
    if sys.argv[1:] == ["--image-sequence"]:
        write_image_sequence()
        return
    supported = plugin_versions()
    if supported != VERSIONS:
        sys.exit(f"VERSIONS {VERSIONS} differs from SUPPORTED_VERSIONS {supported} in session/blender_install.cpp: change both")
    executables = sys.argv[1:] or [BLENDER.format(version) for version in VERSIONS]
    missing = [path for path in executables if not os.path.isfile(path)]
    if missing:
        sys.exit("Not found: " + ", ".join(missing) + ". Every supported Blender is needed, or name the executables.")
    dumps = dump_all(executables)
    if list(dumps) != VERSIONS:
        sys.exit(f"Dumped Blender {', '.join(dumps)}; every supported version is needed ({', '.join(VERSIONS)}), "
                 "else the versions a node exists from would be wrong.")
    union = Union(dumps)
    union.check_reviewed()
    for line in union.report():
        print(line)
    if union.problems:
        for problem in union.problems:
            print("PROBLEM:", problem)
        sys.exit(f"{len(union.problems)} problem(s); nothing was written.")
    skipped = {}            # (side, type, identifier) -> why a socket is not in the space

    lines = ["// SPDX-License-Identifier: Apache-2.0",
             "// Generated by tools/make_nodes.py from Blender " + ", ".join(d["blender"] for d in dumps.values())
             + ". Do not edit: run the script again.",
             "// Included by nodespace/cycles_nodes.cpp only. \"since\": the first Blender that has it, major * 100 + minor.", "",
             "#ifndef CYCLES_NODES_TABLE_H__", "#define CYCLES_NODES_TABLE_H__", ""]
    entries = []
    descriptions = []
    menus_used = []
    oldest = version_code(VERSIONS[0])
    for node in union.nodes():
        if node["type"] in SKIP_NODES:
            continue
        name = node["type"][len("ShaderNode"):]
        asset = "com.wolfnimations.cyclesrender.node." + name.lower()
        menu = union.menus.get(node["type"]) or MENU_BY_TAG.get(node["color_tag"], "Utilities")
        node_since = union.code("node", node["type"])
        if menu not in menus_used:
            menus_used.append(menu)
        description = Description(asset, node["label"], menu, node_since > oldest)
        inputs, outputs, properties = [], [], []
        in_ports, out_ports, prop_ports = [], [], []   # what the description needs of each
        prop_numbers = {}                              # port of a setting -> Blender's "ui" of it (number_layout)

        labels = [s["name"] for s in node["inputs"]]
        for socket in node["inputs"]:
            kind = socket_kind(socket["kind"])
            if kind is None or (socket["identifier"] == "Weight" and not socket["enabled"]):
                continue
            if socket["identifier"] in SKIP_SOCKETS:
                skipped[("in", node["type"], socket["identifier"])] = "Blender fills it in itself"
                continue
            label = socket["name"]
            numbered = any(re.search(r"_\d+$", s["identifier"]) for s in node["inputs"] if s["name"] == label)
            switched = any(node["show"].get("in:" + s["identifier"]) for s in node["inputs"] if s["name"] == label)
            if labels.count(label) > 1 and not numbered and not switched:
                # Sockets of one name for several kinds of data that show together.
                # Not for plain repeats (Math: Value, Value, Value), and not where a setting of the
                # node shows one of them at a time (Mix: A as number, vector or colour): those keep
                # Blender's name.
                suffix = socket["identifier"].split("_")[-1] if "_" in socket["identifier"] else {"f": "Float", "v": "Vector", "c": "Color"}.get(kind, "")
                label = f"{label} ({suffix})" if suffix and not suffix.isdigit() else label
            in_ports.append((socket, kind, label))
        out_labels = [s["name"] for s in node["outputs"]]
        for socket in node["outputs"]:
            kind = socket_kind(socket["kind"])
            if kind is None:
                continue
            label = socket["name"]
            switched = any(node["show"].get("out:" + s["identifier"]) for s in node["outputs"] if s["name"] == label)
            if out_labels.count(label) > 1 and "_" in socket["identifier"] and not switched:
                label = f'{label} ({socket["identifier"].split("_")[-1]})'
            out_ports.append((socket, kind, label))
        for prop in node["properties"]:
            if prop["identifier"] in SKIP_PROPERTIES:
                continue
            kind = {"ENUM": "e", "BOOLEAN": "b", "INT": "i", "FLOAT": "f", "STRING": "t"}[prop["kind"]]
            prop_since = union.code("prop", node["type"], prop["identifier"])
            # An option that came after its setting carries its version as a third part.
            items = ";".join(f"{identifier}|{label}" + (f"|{code}" if code > prop_since else "")
                             for identifier, label in prop.get("items", [])
                             for code in [union.code("option", node["type"], prop["identifier"], identifier)])
            default = PROPERTY_DEFAULTS.get(prop["identifier"], prop["default"])
            prop_numbers[port_id("prop.", prop["identifier"])] = prop.get("ui")
            properties.append(property_row(prop["identifier"], port_id("prop.", prop["identifier"]), prop["name"], kind, items, default, prop_since))
            prop_ports.append((prop["identifier"], port_id("prop.", prop["identifier"]), prop["name"], kind, items, default, None))
        if node["type"] == "ShaderNodeOutputMaterial":
            for identifier, label, kind, items, default in MATERIAL_SETTINGS:
                properties.append(property_row("material:" + identifier, port_id("prop.material_", identifier), label, kind, items, default, node_since))
                prop_ports.append(("material:" + identifier, port_id("prop.material_", identifier), label, kind, items, default, "group.material"))
        prop_show = {}      # port of a setting -> when it shows, for settings that are not always there

        def setting(identifier, port, label, kind, items, default, show=None):
            # Values the plugin keeps for Blender (an output's value, ramp stops, curves, frames): as old as the node.
            properties.append(property_row(identifier, port, label, kind, items, default, node_since))
            prop_ports.append((identifier, port, label, kind, items, default, None))
            if show:
                prop_show[port] = show

        if node["type"] in OUTPUT_VALUES:
            identifier, kind, label, default = OUTPUT_VALUES[node["type"]]
            setting("output:" + identifier, port_id("prop.output_", identifier), label, kind, "", default)
        if node["type"] == "ShaderNodeValToRGB":
            setting("ramp:interpolation", "prop.ramp_interpolation", "Interpolation", "e", RAMP_INTERPOLATIONS, "LINEAR")
            setting("ramp:stops", "prop.ramp_stops", "Stops", "e", ";".join(f"s{n}|{n}" for n in range(2, RAMP_MAX_STOPS + 1)), "s2")
            for n in range(1, RAMP_MAX_STOPS + 1):
                show = None if n <= 2 else "(" + " || ".join(f'prop.ramp_stops=="s{k}"' for k in range(n, RAMP_MAX_STOPS + 1)) + ")"
                position = {1: 0.0, 2: 1.0}.get(n, 0.5)
                setting(f"ramp:position_{n}", f"prop.ramp_position_{n}", f"Position {n}", "f", "", position, show)
                setting(f"ramp:color_{n}", f"prop.ramp_color_{n}", f"Color {n}", "c", "", [0.0, 0.0, 0.0] if n == 1 else [1.0, 1.0, 1.0], show)
                setting(f"ramp:alpha_{n}", f"prop.ramp_alpha_{n}", f"Alpha {n}", "f", "", 1.0, show)
        if node["type"] in CURVES:
            area, curves = CURVES[node["type"]]
            for index, port, label in curves:
                setting(f"curve:{index}", port, label, "k", "", area)
            setting("curve:extend", "prop.curve_extend", "Extend", "e", CURVE_EXTEND, "EXTRAPOLATED")
        if node["type"] in IMAGE_NODES:
            # The image: a file, and how its values are meant. The plugin makes the image from the two.
            properties.insert(0, property_row("image", "prop.image_file", "File", "u", "", "", node_since))
            properties.insert(1, property_row("image.colorspace", "prop.image_colorspace", "Color Space", "e", IMAGE_COLORSPACES, "COLOR", node_since))
            prop_ports.insert(0, ("image", "prop.image_file", "File", "u", "", None, None))
            prop_ports.insert(1, ("image.colorspace", "prop.image_colorspace", "Color Space", "e", IMAGE_COLORSPACES, "COLOR", None))
            for index, (identifier, port, label, kind, items, default, show) in enumerate(SEQUENCE_SETTINGS):
                properties.insert(2 + index, property_row(identifier, port, label, kind, items, default, node_since))
                prop_ports.insert(2 + index, (identifier, port, label, kind, items, default, None))
                if show:
                    prop_show[port] = show
            # The first and last number of a dropped image sequence. Cinema 4D's drop of an image file on the
            # Node Editor wants an image node with these two (NODESPACE::IMAGENODEPORTS) and fills
            # them for a sequence. They never show and are not sent: SEQUENCE_SETTINGS are what renders, and
            # the exporter says so where only these two are set.
            setting("image:frame_start", "prop.image_frame_start", "Start Frame", "i", "", 0, "false")
            setting("image:frame_end", "prop.image_frame_end", "End Frame", "i", "", 0, "false")
        # An object of the scene the node names (OBJECT_LINKS), first among the settings, as Blender's
        # node shows it above the others.
        for index, (identifier, label) in enumerate(OBJECT_LINKS.get(node["type"], [])):
            properties.insert(index, property_row(identifier, port_id("prop.", identifier), label, "o", "", "", node_since))
            prop_ports.insert(index, (identifier, port_id("prop.", identifier), label, "o", "", None, None))

        # ---- the description. As on a Blender node: outputs, the node's settings, then the inputs.
        by_property = {identifier: (port, kind) for identifier, port, _label, kind, _items, _default, _group in prop_ports}
        for socket, kind, label in in_ports:
            inputs.append(f'\t{{ {c_string(socket["identifier"])}, {c_string(port_id("in.", socket["identifier"]))}, {c_string(label)}, \'{kind}\', '
                          f'{numbers(socket["default"])}, {c_string(socket["default"] if isinstance(socket["default"], str) else "")}, '
                          f'{c_string(table_rule(node["show"].get("in:" + socket["identifier"]), socket["enabled"], by_property, "in:" + socket["identifier"] in node["show_any"]))}, '
                          f'{union.code("in", node["type"], socket["identifier"])} }},')
        for socket, kind, label in out_ports:
            outputs.append(f'\t{{ {c_string(socket["identifier"])}, {c_string(port_id("out.", socket["identifier"]))}, {c_string(label)}, \'{kind}\', '
                           f'{numbers(0.0)}, "", {c_string(table_rule(node["show"].get("out:" + socket["identifier"]), socket["enabled"], by_property, "out:" + socket["identifier"] in node["show_any"]))}, '
                           f'{union.code("out", node["type"], socket["identifier"])} }},')

        def shown_when(key, socket):
            # A socket Blender never switches on (for no setting of the node) is not shown at all.
            rule = condition(node["show"].get(key), by_property, key in node["show_any"])
            return rule if rule or socket["enabled"] else "false"

        for index, (socket, kind, label) in enumerate(out_ports):
            description.port(port_id("out.", socket["identifier"]), label, kind, None, output=True, hidden=not socket["enabled"],
                             show=shown_when("out:" + socket["identifier"], socket), preview=node_since > oldest and index == 0)
        if node["type"] in PANEL_NODES:
            description.panel_button()
        if any(group for *_rest, group in prop_ports):
            # The material's own settings (Material Output only) in a tab of their own, apart from
            # the node's inputs (the maintainer, 2026-11-24). Before, a foldable
            # section of the Inputs tab; the group and its ports keep their ids.
            description.tab("group.material", "Material Settings")
        for identifier, port, label, kind, items, default, group in prop_ports:
            # A setting: no wire can go in, and it does not show on the node.
            description.port(port, label, kind, default, group=group, hidden=True, constant=True, options=options_of(items),
                             show=prop_show.get(port), number=(prop_numbers.get(port) or own_number(port)) if kind in ("f", "i") else None)
            if kind == "u":
                # Under a file: make its path relative to the document's folder, or absolute again.
                description.buttons("group.path", "Path", PATH_COMMANDS)
            if port == SEQUENCE_SETTINGS[-1][1]:
                description.buttons(*SEQUENCE_GROUP, SEQUENCE_COMMANDS, show=_PLAYS)
        panels = {first: (f"group.{port_id('', title)}", title, is_open) for title, is_open, first in PANELS.get(node["type"], [])}
        group = None
        for socket, kind, label in in_ports:
            if socket["identifier"] in panels:
                group, title, is_open = panels[socket["identifier"]]
                description.group(group, title, is_open, True)
            show = shown_when("in:" + socket["identifier"], socket)
            # A socket Blender does not show for the node's default settings starts hidden on the node.
            description.port(port_id("in.", socket["identifier"]), label, kind, socket["default"], group=group,
                             hidden=not socket["enabled"], show=show, number=socket.get("ui"))
        descriptions.append(description)

        for kind_name, rows, struct in (("INPUTS", inputs, "CyclesSocket"), ("OUTPUTS", outputs, "CyclesSocket"), ("PROPERTIES", properties, "CyclesProperty")):
            if rows:
                lines += [f"static const {struct} {name.upper()}_{kind_name}[] =", "{"] + rows + ["};", ""]

        def block(kind_name, rows):
            return f"{name.upper()}_{kind_name}, {len(rows)}" if rows else "nullptr, 0"
        entries.append(f'\t{{ {c_string(node["type"])}, {c_string(asset)}, {c_string(node["label"])}, '
                       f'{c_string(node["color_tag"])}, {block("INPUTS", inputs)}, {block("OUTPUTS", outputs)}, {block("PROPERTIES", properties)}, '
                       f'{node_since} }},')
    lines += ["static const CyclesNode CYCLES_NODES[] =", "{"] + entries + ["};", ""]

    # The folders: every menu path in use and its parents, parents first.
    folders = [("", CATEGORY_ROOT_LABEL, None)]
    for menu in menus_used:
        parts = menu.split("/")
        for depth in range(1, len(parts) + 1):
            path = "/".join(parts[:depth])
            if not any(path == known for known, _label, _parent in folders):
                folders.append((path, parts[depth - 1], "/".join(parts[:depth - 1])))
    lines += ["// The folders of the nodes in the Asset Browser: id, name, id of the folder it is in.",
              "static const CyclesNodeFolder CYCLES_NODE_FOLDERS[] =", "{"]
    for path, label, parent in folders:
        parent_id = category_id(parent) if parent is not None else CATEGORY_ROOT_PARENT
        lines.append(f'\t{{ {c_string(category_id(path))}, {c_string(label)}, {c_string(parent_id)} }},')
    lines += ["};", "", "#endif // CYCLES_NODES_TABLE_H__", ""]

    os.makedirs(os.path.dirname(OUTPUT), exist_ok=True)
    with open(OUTPUT, "w", encoding="utf-8", newline="\n") as file:
        file.write("\n".join(lines))
    write_database(descriptions, folders)
    write_node_list(union, skipped)
    print(f"{len(entries)} nodes written ({len(union.newest)} in Blender {', '.join(VERSIONS)}, {len(SKIP_NODES)} left out), {len(folders)} folders")


if __name__ == "__main__":
    main()
