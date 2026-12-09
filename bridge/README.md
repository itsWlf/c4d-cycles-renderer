# The Blender bridge

The part of Cycles Render that runs inside Blender. The Cinema 4D plugin ([`../plugin`](../plugin)) starts a Blender of its own with this bridge; the bridge rebuilds the scene it is sent, renders it with Cycles or Eevee, and gives the picture back.

The way back (0.4.0): in a person's own Blender, the extension adds *File > Export > Cycles Render Scene (.crs)*, which writes the open scene as a description in the same terms (the protocol's scene items, read from Blender), for the plugin to open in Cinema 4D. It needs no Cinema 4D. Beside it, *File > Export > Cinema 4D (.c4d)* writes the same file and has a Cinema 4D on the same machine, with the Cycles Render plugin, turn it into a `.c4d` file (below, "Exporting a .c4d file").

The bridge knows nothing about Cinema 4D: what the .c4d export knows of it is one documented command line, its exit codes and a result file (protocol.md, "Converting without a window"), never the `.c4d` format. It receives scene items in Blender's own terms (coordinates, node type names, property paths) and copies them into Blender's data. What it understands is defined in [`../protocol/protocol.md`](../protocol/protocol.md).

## Installing it

This folder is a Blender extension. Users install the packaged `cycles_render_bridge-<version>.zip` in Blender 5.0, 5.1, 5.2 or 5.3 with *Edit > Preferences > Get Extensions > Install from Disk…*, and that is all: the Cinema 4D plugin finds the bridge in Blender's extensions folder and starts Blender with it when it renders. Blender runs with factory settings then, so the extension does not need to be enabled for rendering, and nothing of the user's own Blender set-up takes part. Enabled (Blender enables an extension it installs), it adds the export entry; the add-on imports the package only when an export runs, so the plugin's Blender never depends on it.

For development nothing is installed: the plugin is pointed at this folder with the setting `g_cyclesRenderBridge=<repo>\bridge\c4d_bridge\main.py` (see [`../docs/development.md`](../docs/development.md)).

## Exporting a .c4d file

*File > Export > Cinema 4D (.c4d)* is always in the menu. It needs a Cinema 4D on the same machine with the Cycles Render plugin, named in the add-on's Preferences (*Edit > Preferences > Add-ons > Cycles Render Bridge*):

- **Cinema 4D**: the folder Cinema 4D is installed in (its `Commandline.exe` is used), or the path of the program itself. The panel says whether a program is found there; nothing is searched for on the disk. Without it the export's dialog and its error say where to set it, and that *Cycles Render Scene (.crs)* needs no Cinema 4D.
- **Plugin Folder**: empty for a Cinema 4D the plugin is installed in. Set it only for one it is not installed in (developers, tests): it is given to Cinema 4D as `g_additionalModulePath`.

The export writes the Cycles Render Scene, starts Cinema 4D's command line without a window and without the environment variable `OCIO` (Blender 5.1 to 5.3 set it for themselves), shows its progress in the status bar, and can be cancelled with Esc (Cinema 4D is ended). A conversion takes a few seconds (Cinema 4D's start); after 600 seconds Cinema 4D is ended. Then Blender says what was written, with what the scene's export and the plugin left out. Cinema 4D writes a file of a name of its own beside the target, which replaces the target only when the conversion succeeded: a cancel or a failure leaves an existing file as it was. From a script or a background Blender (`bpy.ops.export_scene.cycles_render_c4d(filepath=...)`) the export waits instead of running beside Blender. Options: *Selection Only* and *Copy Files* as for the .crs, and *Keep the Cycles Render Scene*:

- on: the file stays beside the .c4d as `<name>.crs`, with its folder `<name>_files` when it wrote one;
- off (the default): it is written into a temporary folder and removed after the conversion. But the pictures Blender holds only in memory (packed or generated ones, and with *Copy Files* every picture and volume) are files the .c4d names: when the export wrote any, its folder stays beside the .c4d as `<name>_files`, and only the .crs is removed.

The program, its arguments and the exit codes are defined in [`../protocol/protocol.md`](../protocol/protocol.md), "Converting without a window"; `c4d_bridge/export_crs/convert.py` is all of it (plain Python). The environment variable `CYCLES_RENDER_C4D_ARGUMENTS` adds arguments, separated by `|`, before `-cyclesrender-convert`: tests use it to give Cinema 4D a preferences folder of its own (`g_prefsPath=...`).

## What is in it

```
blender_manifest.toml   what Blender needs to install the extension
__init__.py             the add-on Blender sees: it explains itself in the Preferences, has an Uninstall button,
                        adds File > Export > Cycles Render Scene (.crs) and Cinema 4D (.c4d), and holds the
                        Cinema 4D path the second one needs
LICENSE                 GNU General Public License, version 3
c4d_bridge/             the bridge
  main.py               the script Blender is started with; checks the Blender version
  server.py             socket thread, queue, request handlers, both run loops
  protocol.py           frame encoding and decoding (no bpy, so any Python can use it)
  errors.py             RequestError, raised by a handler to answer with an error reply
  scene/                builders for scene items, one module per kind
  render/               render settings and devices
  final/                the final driver: one blocking render per frame, in a background Blender
  viewport/             the viewport driver: the live render for the IPR, in a windowed Blender
  export/               save_blend: the session's scene as a .blend file
  export_crs/           the way back: the open scene read into scene items and written as a .crs file;
                        convert.py has a Cinema 4D turn it into a .c4d file (no bpy)
```

Two modes, chosen by how Blender was started:

- **Background** (`blender -b`): the final driver. The script serves requests in a blocking loop and Blender exits with the bridge's exit code.
- **Windowed**: the viewport driver. The script installs itself on Blender's own loop, hides the window, and renders in a real Rendered viewport whose pixels it copies into shared memory after every redraw.

```
blender -b --factory-startup --python c4d_bridge/main.py -- --handshake <file> --token <text>
blender    --factory-startup --python c4d_bridge/main.py -- --handshake <file> --token <text> [--show-window]
```

## Working on it

- Read [`../docs/reference/blender.md`](../docs/reference/blender.md) first: the Blender behaviour the bridge depends on, with how each fact was established. Several mechanisms use internals that change between Blender versions, which is why the bridge runs on listed versions only (`SUPPORTED_BLENDER` in `c4d_bridge/__init__.py`).
- A new kind of scene item is one builder function in `c4d_bridge/scene/` and an entry in `BUILDERS`. A new operation is a handler in `server.py`. Describe both in the protocol document in the same change.
- All `bpy` work happens on Blender's main thread; the socket thread only moves bytes.
- Dependencies: `bpy`, `numpy` and the standard library, all of which Blender brings.

## Licence

GPL-3.0-or-later ([LICENSE](LICENSE)), as the bridge uses Blender's Python API. Every file carries the SPDX identifier.
