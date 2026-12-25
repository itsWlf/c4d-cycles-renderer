# SPDX-License-Identifier: GPL-3.0-or-later
"""OSL shaders for Script nodes (protocol.md, "OSL scripts"): a node's `script` compiled and given to the node with the
sockets of its parameters, and the question what parameters a script has (`osl_info`).

A script is compiled once and kept by its content (_compiled). A node gets the compiled code itself (`bytecode`), which is
all Cycles reads, so a material sent again with another value compiles nothing. Blender's own way, setting the node's text
or file, compiles on every assignment and writes the compiled file beside the user's; it is not used. What it would have
made is: the sockets here follow the rules of Cycles' add-on (`cycles/osl.py`, shader_param_ensure), and the text is still
attached to the node, for whoever opens a saved .blend.

Cycles runs a Script node only while the scene's Open Shading Language setting is on, for every shader of the scene, and
only on some devices. The bridge switches it on while a Script node stands in the scene, or a trace set asks for it
(trace_sets.py), and off again after the last; the user is told of both (tell).

An OSL camera (cameras.py) and a shader that casts a ray under that setting end Blender together: casting_rays() finds those.
"""

import hashlib
import json
import os
import re
import tempfile

import bpy

from ..errors import RequestError
from . import trace_sets

NODE = "ShaderNodeScript"
# Of the text `osl_info` answers with, which scene files keep: raised when a reader of the present one could not read it.
INTERFACE_VERSION = 1
# The Cycles back ends that run OSL, besides the CPU ("NONE" renders on the CPU). Cycles builds its other shading system on
# every other device and passes over Script nodes without a word (intern/cycles/scene/scene.cpp, `has_osl`).
_BACKENDS = ("OPTIX", "NONE")
# The environment variable that makes device_problem() answer as on a device without OSL, for tests.
NO_OSL_SWITCH = "CYCLESRENDER_TEST_NO_OSL"
# Compiled scripts, by what they were compiled from, or the ScriptProblem one came to: a script with an error is not compiled
# again for every value that changes beside it. The oldest go first.
_KEEP = 64
# In compiled code: a call of trace(), which casts a ray.
_TRACE_CALL = re.compile(r"^\s*trace\s", re.MULTILINE)
# How many names a notice lists.
_NAMES = 3
_compiled = {}
# How many scripts were compiled since Blender started, for tests (`osl_compiled` of a `scene` reply).
compiled_count = 0
# The custom property of a text the bridge made for a script: the script's key.
_TEXT_KEY = "c4d_osl_script"
# The custom property of the empty scene a text is given to a node under (_attach_text).
_QUIET_KEY = "c4d_osl_quiet"

# A line of the compiler: "C:\\...\\file.osl:12: error: ...", the path with its backslashes doubled, or doubled twice.
_SAID = re.compile(r"^(?:ERROR|WARNING):\s*(?:(?P<path>.+?):(?P<line>\d+):\s*)?(?P<kind>error|warning)?:?\s*(?P<text>.*)$")
_INCLUDE = re.compile(r'^[ \t]*#[ \t]*include[ \t]*"([^"]+)"', re.MULTILINE)


class ScriptProblem(Exception):
    """Why a script cannot be used: the rest of a sentence that begins with what the script belongs to."""


class Parameter:
    """One parameter or output of a script, as the protocol describes it and as Blender's node shows it."""

    def __init__(self, param, computed):
        meta = {entry.name: entry.value for entry in param.metadata}
        self.name = param.name
        self.label = str(meta.get("label") or param.name)
        self.output = bool(param.isoutput)
        self.kind, self.socket, self.default = _kind_of(param, meta)
        # The script works the value out itself while nothing is wired in ("point Pos = P"): Cycles then ignores the socket's own.
        self.computed = not self.output and (computed or meta.get("widget") == "null")
        self.meta = meta

    def describe(self):
        """The entry of the interface's `parameters` (protocol.md, "OSL scripts")."""
        entry = {"name": self.name, "label": self.label, "output": self.output, "type": self.kind}
        if self.output:
            return entry
        if self.default is not None:
            entry["default"] = self.default
        if self.computed:
            entry["computed"] = True
        for field, names in (("min", ("min",)), ("max", ("max",)), ("soft_min", ("slidermin", "softmin")), ("soft_max", ("slidermax", "softmax"))):
            for name in names:
                if isinstance(self.meta.get(name), (int, float)):
                    entry.setdefault(field, self.meta[name])
        options = _options(self.meta) if self.kind == "int" else []
        if options:
            entry["options"] = options
        for field, name in (("description", "help"), ("widget", "widget"), ("page", "page")):
            if isinstance(self.meta.get(name), str) and self.meta[name]:
                entry[field] = self.meta[name]
        return entry


class Script:
    """A compiled script."""

    def __init__(self, key, code, bytecode, words):
        self.key = key
        self.code = code            # the source text, or None for a file that is compiled already (.oso)
        self.bytecode = bytecode
        self.hash = hashlib.md5(bytecode.encode("utf-8"), usedforsecurity=False).hexdigest()
        self.words = words          # what the compiler warned of
        self.name, self.kind, self.parameters, self.left_out = _query(bytecode)


# --- compiling ------------------------------------------------------------------------------------

def compile_script(spec):
    """The Script of a node's `script` (protocol.md): compiled, or as it was compiled before. Raises ScriptProblem."""
    source = spec.get("source")
    if source == "TEXT":
        code = spec.get("code") or ""
        if not code.strip():
            raise ScriptProblem("has no script")
        key = "TEXT:" + _digest(code.encode("utf-8"))
        return _remember(key, lambda: _from_text(key, code))
    if source != "FILE":
        raise RequestError("bad_request", f"a script's source is TEXT or FILE, not {source!r}")
    path = spec.get("filepath") or ""
    if not path:
        raise ScriptProblem("names no file")
    if not os.path.isfile(path):
        raise ScriptProblem(f'names the file "{path}", which is not there')
    try:
        with open(path, "rb") as handle:
            content = handle.read()
    except OSError as error:
        raise ScriptProblem(f'names the file "{path}", which cannot be read ({error.strerror})') from error
    text = content.decode("utf-8", "replace")
    extension = os.path.splitext(path)[1].lower()
    if extension == ".oso":
        key = "OSO:" + _digest(content)
        return _remember(key, lambda: Script(key, None, text, []))
    if extension != ".osl":
        raise ScriptProblem(f'names the file "{path}", which is neither an .osl nor an .oso file')
    # What it includes from its own folder is part of the script.
    key = "OSL:" + _digest(os.path.normcase(os.path.abspath(path)).encode("utf-8") + content) + _includes(os.path.dirname(path), text)
    return _remember(key, lambda: Script(key, text, *_compile(path)))


def _digest(content):
    return hashlib.md5(content, usedforsecurity=False).hexdigest()


def _remember(key, make):
    script = _compiled.pop(key, None)
    if script is None:
        try:
            script = make()
        except ScriptProblem as problem:
            script = problem
    _compiled[key] = script
    while len(_compiled) > _KEEP:
        del _compiled[next(iter(_compiled))]
    if isinstance(script, ScriptProblem):
        raise ScriptProblem(str(script))
    return script


def _includes(folder, text, seen=None):
    """A part of a key that changes when a file changes that the script includes by a name in quotes."""
    seen = set() if seen is None else seen
    key = ""
    for name in _INCLUDE.findall(text):
        path = os.path.normcase(os.path.abspath(os.path.join(folder, name)))
        if path in seen or not os.path.isfile(path):
            continue
        seen.add(path)
        try:
            with open(path, "rb") as handle:
                content = handle.read()
        except OSError:
            continue        # the compiler says so
        key += ":" + _digest(content) + _includes(os.path.dirname(path), content.decode("utf-8", "replace"), seen)
    return key


def _from_text(key, code):
    handle, path = tempfile.mkstemp(suffix=".osl", prefix="c4d_")
    try:
        with os.fdopen(handle, "w", encoding="utf-8", newline="\n") as file:
            file.write(code + "\n")
        return Script(key, code, *_compile(path))
    finally:
        os.remove(path)


def _compile(path):
    """(the compiled code, the compiler's warnings) of an .osl file. Raises ScriptProblem with the compiler's errors."""
    global compiled_count
    try:
        import _cycles
    except ImportError as error:
        raise ScriptProblem("cannot be compiled: this Blender has no Cycles") from error
    if not _cycles.with_osl:
        raise ScriptProblem("cannot be compiled: this Blender was built without Open Shading Language")
    handle, output = tempfile.mkstemp(suffix=".oso", prefix="c4d_")
    os.close(handle)
    compiled_count += 1
    try:
        compiled, said = _listen(lambda: _cycles.osl_compile(path, output))
        errors, warnings = _read_words(said, path)
        if not compiled:
            raise ScriptProblem("does not compile: " + ("; ".join(errors) if errors else "Blender's console shows the compiler's errors"))
        with open(output, encoding="utf-8", errors="replace") as file:
            return file.read(), warnings
    finally:
        os.remove(output)


def _listen(work):
    """(what `work` returns, what was written to the process's output meanwhile). The compiler writes its errors there and
    nowhere else. The text is passed on afterwards."""
    with tempfile.TemporaryFile() as heard:
        saved = {}
        for number in (1, 2):
            try:
                saved[number] = os.dup(number)
            except OSError:
                saved[number] = None        # a program without an output
            os.dup2(heard.fileno(), number)
        try:
            result = work()
        finally:
            for number, before in saved.items():
                if before is None:
                    os.close(number)
                else:
                    os.dup2(before, number)
                    os.close(before)
        heard.seek(0)
        words = heard.read()
    if words and saved[2] is not None:
        os.write(2, words)
    return result, words.decode("utf-8", "replace")


def _read_words(said, path):
    """The compiler's (errors, warnings), each as "line 12: ..." """
    errors, warnings = [], []
    main = os.path.basename(path)
    for line in said.splitlines():
        match = _SAID.match(line.strip())
        if not match:
            continue
        where = ""
        if match["path"]:
            name = re.split(r"[\\/]+", match["path"])[-1]
            # Cycles has the compiler read a header of its own first, which counts as a line of the script.
            where = f"line {int(match['line']) - 1}: " if name == main else f"{name}, line {match['line']}: "
        (warnings if line.startswith("WARNING") or match["kind"] == "warning" else errors).append(where + match["text"].strip().rstrip("."))
    return errors, warnings


# --- what a script says of itself -----------------------------------------------------------------

def _query(bytecode):
    """(name, kind, parameters, [(name, type) of those no node can show]) of compiled code."""
    import oslquery
    handle, path = tempfile.mkstemp(suffix=".oso", prefix="c4d_")
    try:
        with os.fdopen(handle, "w", encoding="utf-8", newline="\n") as file:
            file.write(bytecode)
        query = oslquery.OSLQuery(path)
        if not query or not query.shadername():
            raise ScriptProblem("holds no compiled shader")
        # The query does not say which defaults the script computes; the compiled code marks them.
        computed = {line.split("\t")[2].split(" ")[0] for line in bytecode.splitlines()
                    if line.startswith("param\t") and line.count("\t") > 2 and "%initexpr" in line}
        parameters, left_out = [], []
        for param in query.parameters:
            # A structure's own entry; its fields follow as "name.field", which no node can show either.
            if param.varlenarray or param.isstruct or param.type.arraylen > 0 or "." in param.name or _kind_of(param, {})[0] is None:
                left_out.append((param.name, "structure" if param.isstruct else str(param.type)))
                continue
            parameters.append(Parameter(param, param.name in computed))
        return query.shadername(), query.shadertype(), parameters, left_out
    finally:
        os.remove(path)


def _kind_of(param, meta):
    """(the protocol's name of a parameter's type, Blender's socket type, its default); all None for one no node can show."""
    kinds = param.type
    if param.isclosure:
        return "closure", "NodeSocketShader", None
    value = param.value
    if kinds.vecsemantics == kinds.vecsemantics.COLOR:
        return "color", "NodeSocketColor", [float(v) for v in value]
    for kind in ("POINT", "VECTOR", "NORMAL"):
        if kinds.vecsemantics == getattr(kinds.vecsemantics, kind):
            return kind.lower(), "NodeSocketVector", [float(v) for v in value]
    if kinds.aggregate != kinds.aggregate.SCALAR:
        return None, None, None
    if kinds.basetype == kinds.basetype.INT:
        if meta.get("widget") in ("boolean", "checkBox"):
            return "bool", "NodeSocketBool", bool(value)
        return "int", "NodeSocketInt", int(value)
    if kinds.basetype == kinds.basetype.FLOAT:
        return "float", "NodeSocketFloat", float(value)
    if kinds.basetype == kinds.basetype.STRING:
        return "string", "NodeSocketString", str(value)
    return None, None, None


def _options(meta):
    """The choices of a whole number with the hint `widget = "mapper", options = "Name:0|Other:1"`: [[name, number], ...]"""
    found = []
    if meta.get("widget") == "mapper":
        for option in str(meta.get("options") or "").split("|"):
            name, colon, number = option.rpartition(":")
            try:
                found.append([name, int(number)] if colon else [option, len(found)])
            except ValueError:
                continue
    return found


def info(header):
    """The `osl_info` request: what the script of the request's `script` says of itself, as one text that the plugin keeps
    in the scene as it is."""
    try:
        script = compile_script(header.get("script") or {})
    except ScriptProblem as problem:
        raise RequestError("bad_request", str(problem)) from problem
    notes = [f"The compiler warns: {words}." for words in script.words]
    # Measured: a pattern written for a renderer whose u and v are the UV map starts anew in every triangle here.
    if re.search(r"^global\tfloat\t[uv]\t", script.bytecode, re.MULTILINE):
        notes.append("It reads u and v, which in Cycles are a place within each triangle, not the UV map: wire a UV Map node into the parameter "
                     "that takes the texture coordinate, or give the script one.")
    # Measured in 5.3, read in the sources of 5.0 to 5.3 (docs/reference/blender.md, "OSL scripts in materials").
    if bpy.app.version >= (5, 2, 0) and re.search(r"^\ttexture\t", script.bytecode, re.MULTILINE):
        notes.append("It reads pictures: from Blender 5.2 on Cycles counts v from the bottom of a picture, so one read with 1 - v, as other "
                     "renderers want it, is upside down.")
    interface = {"version": INTERFACE_VERSION, "name": script.name, "kind": script.kind,
                 "parameters": [parameter.describe() for parameter in script.parameters], "left_out": [list(entry) for entry in script.left_out]}
    return {"name": script.name, "interface": json.dumps(interface, separators=(",", ":")), "inputs": sum(not p.output for p in script.parameters),
            "outputs": sum(p.output for p in script.parameters), "left_out": [name for name, _kind in script.left_out], "warnings": notes}, ()


# --- nodes ----------------------------------------------------------------------------------------

def fill_node(scene, node, spec, owner):
    """Give a Script node the script of its `script`: the compiled code, the text and the sockets. Returns the name to call
    the node by in a warning. A script that cannot be used is a warning, and leaves the node without sockets; so is one whose
    parameters are not those the plugin's node shows (`known`: it was changed since it was read)."""
    if node.bl_idname != NODE or not isinstance(spec, dict):
        raise RequestError("bad_request", f"{owner}/{node.name}: 'script' needs a Script node and an object")
    name = spec.get("name") or f"{owner}/{node.name}"
    try:
        script = compile_script(spec)
    except ScriptProblem as problem:
        scene.warn(f"{name}: its OSL script {problem}. What the node is wired into takes its own value.")
        return name
    node.mode = 'INTERNAL'
    _attach_text(node, script)
    node.bytecode = script.bytecode
    node.bytecode_hash = script.hash
    for parameter in script.parameters:
        sockets = node.outputs if parameter.output else node.inputs
        socket = sockets.new(type=parameter.socket, name=parameter.label, identifier=parameter.name)
        if parameter.default is not None and not parameter.output:
            socket.default_value = [*parameter.default, 1.0] if parameter.kind == "color" else parameter.default
        socket.hide_value = parameter.computed
    known = spec.get("known")
    if known is not None:
        there = {parameter.name: parameter.kind for parameter in script.parameters}
        new = [key for key, kind in there.items() if known.get(key) != kind]
        gone = [key for key in known if key not in there]
        if new or gone:
            changes = [f"{what} {', '.join(names)}" for what, names in (("it now has", new), ("it no longer has", gone)) if names]
            scene.warn(f"{name}: its OSL script was changed since it was read: {'; '.join(changes)}. Read the script again to see its parameters.")
    scene.osl_names[owner, node.name] = name
    for warning in script.words:
        scene.warn(f"{name}: the compiler of its OSL script warns: {warning}.")
    problem = device_problem(bpy.context.scene)
    if problem:
        scene.warn(f"{name}: {problem}. What the node is wired into takes its own value.")
    return name


def find_socket(sockets, key):
    """The socket of the parameter `key` of a Script node, or None: its script does not have it (any more), or could not be
    used at all, which fill_node() said."""
    return next((socket for socket in sockets if socket.identifier == key), None)


def set_value(scene, node, key, value, name, assign):
    """Give the parameter `key` of a Script node a value, by `assign` (materials.py). One of another type than the script's
    is a warning: the script's own default stays."""
    socket = find_socket(node.inputs, key)
    if socket is None:
        return
    try:
        assign(socket, value)
    except RequestError:
        scene.warn(f'{name}: the parameter "{key}" of its OSL script does not take the value {value!r}; the script\'s own is used.')


def _attach_text(node, script):
    """The script as a text of the file, on the node. Cycles does not read it; a person who opens a saved .blend does."""
    if script.code is None:
        return
    text = next((text for text in bpy.data.texts if text.get(_TEXT_KEY) == script.key), None)
    if text is None:
        text = bpy.data.texts.new(script.name + ".osl")
        text.write(script.code)
        text[_TEXT_KEY] = script.key
    # Setting a node's text compiles it when the scene's engine is Cycles: it is set under a scene of another engine, which
    # stays for the next one (a saved file leaves it out: export/finish.py keeps one scene).
    quiet = next((other for other in bpy.data.scenes if other.get(_QUIET_KEY)), None)
    if quiet is None:
        quiet = bpy.data.scenes.new("c4d_osl_quiet")
        quiet[_QUIET_KEY] = True
        quiet.render.engine = 'BLENDER_EEVEE'
    with bpy.context.temp_override(scene=quiet):
        node.script = text


def device_problem(scene, what="OSL scripts"):
    """Why Cycles cannot run OSL with the scene's device, or None where it can (or the engine is not Cycles, which the
    plugin names itself). `what`: the thing that needs it, for the sentence."""
    if scene.render.engine != 'CYCLES':
        return None
    # For tests on a machine without a graphics card Cycles renders on: every device counts as one without OSL (read at
    # each call, so that a test can switch it within one Blender; docs/development.md, "Development settings").
    if os.environ.get(NO_OSL_SWITCH):
        return f"Cycles runs {what} on the CPU or with OptiX only, and the test switch {NO_OSL_SWITCH} says that this device runs none"
    if scene.cycles.device != 'GPU':
        return None
    try:
        preferences = bpy.context.preferences.addons["cycles"].preferences
        backend = preferences.compute_device_type
        # A device that is listed and that its driver is too old for: Cycles renders on the CPU without saying so (measured).
        if backend in _BACKENDS or not preferences.has_active_device():
            return None
    except (KeyError, AttributeError):
        return None
    return f"Cycles runs {what} on the CPU or with OptiX only, and renders on {backend} here"


def in_use(scene):
    """The Script nodes that hold compiled code, of the trees that had one when they were built (Scene.osl_trees)."""
    found = []
    for owner, tree in list(scene.osl_trees.items()):
        try:
            found += [node for node in tree.nodes if node.bl_idname == NODE and node.bytecode_hash]
        except ReferenceError:
            del scene.osl_trees[owner]      # the material, light or world went with its tree
    return found


def chosen(scene):
    """Whether Open Shading Language is on in the render settings, whatever the scene needs."""
    return bool(scene.osl_before if scene.osl_before is not None else bpy.context.scene.cycles.shading_system)


def casting_rays(scene):
    """What casts rays in the shaders of the file while they run as Open Shading Language, in words, or None: a Raycast node (a
    script's trace() to Cycles) or a script that calls trace(), in the user's own nodes and in linked files. Not the copies trace
    sets make, which take another way (trace_sets.py). Together with an OSL camera one of them ends Blender (5.3.1; in the sources
    of 5.0 to 5.3: preparing the camera's script clears the pointer the ray is written to)."""
    if bpy.context.scene.render.engine != 'CYCLES' or not (chosen(scene) or in_use(scene)):
        return None
    trees = [data.node_tree for store in (bpy.data.materials, bpy.data.lights, bpy.data.worlds) for data in store
             if data.users and data.node_tree is not None and data.session_uid not in scene.trace.wrapped]
    for tree in trees + [group for group in bpy.data.node_groups if group.users and group.bl_idname == "ShaderNodeTree"]:
        for node in tree.nodes:
            if node.mute or not any(socket.is_linked for socket in node.outputs):
                continue
            if node.bl_idname == "ShaderNodeRaycast":
                return "a Raycast node"
            if node.bl_idname == NODE and _TRACE_CALL.search(node.bytecode):
                return "an OSL script that casts rays (trace)"
    return None


def after_request(scene):
    """After a `scene` request: the Open Shading Language setting follows whether a Script node is there, and the texts of
    scripts no node uses go."""
    nodes = in_use(scene)
    follow(scene, bool(nodes) or trace_sets.needs_osl(scene))
    texts = {node.script for node in nodes if node.script is not None}
    unused = [text for text in bpy.data.texts if text.get(_TEXT_KEY) and text not in texts]
    if unused:
        bpy.data.batch_remove(unused)


def tell(scene, warnings):
    """After a request: whether the bridge has Open Shading Language on for the scene, told when that changes: what switched it on
    and what it means. Again in a new scene, and when something of another kind needs it too. The reply's `osl` and `osl_notice` say it as well,
    for a window that shows it (protocol.md, "OSL scripts")."""
    render = bpy.context.scene
    scene.osl_reply = None
    causes = {}
    # (Switched on in the render settings it is the user's own doing, and off where the device or the engine runs none.)
    if scene.osl_before is False and render.render.engine == 'CYCLES' and device_problem(render) is None:
        nodes = in_use(scene)
        if nodes:
            present = {(owner, node.name) for owner, tree in scene.osl_trees.items() for node in tree.nodes}
            causes["nodes"] = "OSL nodes need it: " + short_list(sorted({name for key, name in scene.osl_names.items() if key in present}))
        if trace_sets.needs_osl(scene):
            causes["traces"] = trace_sets.why_osl(scene)
    before, scene.osl_told = scene.osl_told, tuple(causes)
    fresh, scene.osl_fresh = scene.osl_fresh, False
    if causes:
        where = "on the CPU only" if "traces" in causes else "on the CPU or with OptiX only"
        notice = f"Open Shading Language (OSL) is on for the whole scene: {'; '.join(causes.values())}. Every material is shaded through it, which renders slower and works {where}."
        if fresh or set(causes) - set(before):
            warnings.append(notice)
    elif before:
        notice = "Open Shading Language (OSL) is off again: the scene renders without it."
        if not fresh:
            warnings.append(notice)
    else:
        return
    if fresh or notice != scene.osl_notice:
        scene.osl_reply = {"osl": bool(causes), "osl_notice": notice}
    scene.osl_notice = notice


def short_list(names):
    """Some names for a sentence: the first few, and how many more there are."""
    return ", ".join(names[:_NAMES]) + (f" and {len(names) - _NAMES} more" if len(names) > _NAMES else "")


def follow(scene, wanted):
    """Switch Open Shading Language on for the Script nodes, or back to what it was before them."""
    settings = bpy.context.scene.cycles
    if wanted and scene.osl_before is None:
        scene.osl_before = settings.shading_system
        settings.shading_system = True
    elif not wanted and scene.osl_before is not None:
        settings.shading_system = scene.osl_before
        scene.osl_before = None
    else:
        return
    # A property set from Python tells nobody; a live viewport picks it up with the tag.
    bpy.context.scene.update_tag()


def after_settings(scene, header, warnings):
    """After a `settings` request: a value it gave the setting counts once no Script node is left, and a device that runs no
    OSL is named when the request chose one."""
    if scene.osl_before is None:
        return
    settings = bpy.context.scene.cycles
    if any(path == "cycles.shading_system" for path, _value in header.get("values", ())):
        scene.osl_before = settings.shading_system
        settings.shading_system = True
    problem = device_problem(bpy.context.scene) if "device" in header and in_use(scene) else None
    if problem:
        warnings.append(f"The scene has OSL Script nodes: {problem}. What the nodes are wired into takes its own value.")
