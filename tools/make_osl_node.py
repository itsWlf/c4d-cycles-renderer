# SPDX-License-Identifier: Apache-2.0
"""Writes the description of the OSL Script node, which make_nodes.py leaves out: a node of the plugin's own.

    python tools\\make_osl_node.py [--check]

It needs no Blender: which sockets the node has depends on its script and is made in code when the node is put into a graph
(nodespace/osl_script_node.cpp), and what the node always has (where the script comes from, the script, the button that
reads it) is written down here. The result is a description database beside the one of make_nodes.py, in the same form:
    plugin/cyclesrender/res/nodes/com.wolfnimations.cyclesrender.osl.db.json          data and layout
    plugin/cyclesrender/res/nodes/com.wolfnimations.cyclesrender.osl.db.en-US.json    names
Run it again after changing it or make_nodes.py's Description; do not edit the two by hand. --check only says whether they
are current.

The ids of the ports are stored in scene files: never change one. The sockets of a script are "in.<parameter>" and
"out.<parameter>", the parameter's name as the script spells it.
"""

import os
import sys
import tempfile

import make_nodes
from make_nodes import D, Description, dictionary, value

DATABASE = "com.wolfnimations.cyclesrender.osl"
NODE = "com.wolfnimations.cyclesrender.node.script"
LABEL = "OSL Script"
MODES = [("INTERNAL", "Text"), ("EXTERNAL", "File")]
READ = ("com.wolfnimations.cyclesrender.command.osl.read", "Read Script")
# A field for code: as Cinema 4D's own fields for scripts, without its colours, which are Python's.
CODE_FIELD = {"multiline": value("bool", True), "monospaced": value("bool", True), "scrollbars": value("bool", True), "statusbar": value("bool", True),
              "highlightline": value("bool", True), "linecount": value("int64", 24)}


def extend(item, more):
    """The entry with more keys."""
    fast = item["_impl"]["_fastData"]
    return dictionary({**dict(zip(fast[::2], fast[1::2])), **more})


def describe():
    node = Description(NODE, LABEL, "")
    node.port("prop.mode", "Source", "e", "INTERNAL", hidden=True, constant=True, options=MODES)
    node.port("prop.filepath", "File (.osl)", "u", None, hidden=True, constant=True, show='prop.mode=="EXTERNAL"')
    node.port("prop.script", "Code", "t", "", hidden=True, constant=True, show='prop.mode=="INTERNAL"')
    node.ui[-1] = extend(node.ui[-1], {D + "ui.net.maxon.ui.string." + key: setting for key, setting in CODE_FIELD.items()})
    node.buttons("group.read", "Read", [READ])
    # What the button read of the script: the node's sockets are made from it. Never shown.
    node.port("prop.interface", "Interface", "t", "", hidden=True, constant=True, show="false")
    return node


def main():
    files = [os.path.join(make_nodes.NODES_DIR, DATABASE + suffix) for suffix in (".db.json", ".db.en-US.json")]
    make_nodes.DATABASE = DATABASE
    if sys.argv[1:] == ["--check"]:
        with tempfile.TemporaryDirectory() as folder:
            make_nodes.NODES_DIR = folder
            make_nodes.write_database([describe()], [])
            old = [path for path in files if not os.path.isfile(path) or open(path, "rb").read().replace(b"\r\n", b"\n") !=
                   open(os.path.join(folder, os.path.basename(path)), "rb").read()]
        for path in old:
            print(f"{os.path.normpath(path)} is not current: run tools\\make_osl_node.py")
        sys.exit(1 if old else 0)
    make_nodes.write_database([describe()], [])
    for path in files:
        print("written:", os.path.normpath(path))


if __name__ == "__main__":
    main()
