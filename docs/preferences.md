# The Preferences page

*Edit > Preferences > Renderer > Cycles Render* in Cinema 4D: which Blender is used, which device and engine render, and how the live render window (IPR) follows the scene.

## Which Blender

On its first start the plugin looks for a supported Blender in its usual place and remembers it: of several, the one the bridge is installed into, else the newest (5.3 first, then 5.2, 5.1, 5.0). If yours is somewhere else, choose `blender.exe` in *Edit > Preferences > Renderer > Cycles Render*. Until a Blender is chosen or found, the console says so at every start, and the IPR window, a final render and the material previews say why nothing renders (none selected, the file is gone, or a version that is not supported) and where to choose one; a click on the IPR window's message opens that page.

## A Blender that starts slowly

**Seconds to Wait for Blender to Start** (60 by default, 15 to 600): how long the plugin waits when it starts a Blender, for a final render, the IPR, a material preview, *Find Devices*, an export or to read a .blend file. A start takes two or three seconds on an idle computer. Raise the number when the console says that Blender did not start in time: on a computer busy with other renders, with Blender on a slow or a network disk, or at the first start after an update, when Blender builds its caches and a virus scanner reads it for the first time. A higher number costs nothing while Blender starts; it only takes longer until you hear of one that never does, and Cinema 4D's window stands still meanwhile where it waits for the answer itself (*Find Devices*, reading a file). It is read at every start, so a change counts at once.

## Which device renders

The Render Settings' **Device** decides: *Automatic* (what new render settings start with since 0.2.0) renders on the GPU when Blender finds one and on the CPU otherwise, *GPU Compute* on the GPU, *CPU Compute* on the CPU. The page's **Cycles Render Devices** say which GPU type (OptiX, CUDA, …) and which devices *Automatic* and *GPU Compute* use; they do nothing while the Render Settings say *CPU Compute*, and the console says so then. Scenes keep the device they were saved with: a scene of 0.1.0 renders on the CPU unless its Render Settings say otherwise. The IPR window's status line names what really renders, as Blender reports it ("Cycles on OptiX: …", "Cycles on CPU, 30 threads (Render Settings)").

## Default engine

**Default Engine** (Cycles or Eevee) is the engine Cycles Render starts with when you choose it as the renderer of render settings that did not have it, and the engine the IPR renders a scene with that has no Cycles Render settings yet. Scenes keep the engine they were saved with, and so does a new scene made from your own template scene.

## Renders to the Picture Viewer

**Live Picture Viewer Render** (on by default): while Blender renders a frame you started with *Render to Picture Viewer*, the Picture Viewer shows the picture as it forms, noisy at first and cleaner every few seconds. The finished frame, and every file saved from it, is the same with the switch on or off. The live picture is Cycles' own: denoising, the Color and Imager tabs, render passes and Cinema 4D's post effects come with the finished frame. Off, the picture stays black until the frame is done.

If you stop such a render, or it fails, the Picture Viewer keeps the last live picture. It is that unfinished picture and nothing more: noisy, without the Color and Imager tabs and Cinema 4D's effects, and its render passes are empty. Cinema 4D saves no file of it. Before the first live picture has come, and with the switch off, the frame is black.

It has no effect on Eevee, which shows nothing before a frame is done, and none on Cinema 4D's command line, Team Render and the Render Queue: those always render without a live picture.

## Texture Import

**Texture Import** holds more words for *Import Texture Folders* (menu *Cycles > Materials*), a field for each map. The command knows the words the large texture sites use ("BaseColor", "diff", "nor_gl", "ORM"). When your files are named otherwise, or in another language, type your words into the field of their map, separated by spaces, commas or semicolons: with `kleur` under *Base Color*, `wood_kleur.png` is a base colour. Capitals do not matter, and a word counts only as a whole word of the name. Yours win over the built-in ones. A single letter counts at the end of a name (`wood_d.png`). An open import window follows a change at once.

## The IPR

The **IPR** group has five switches, all on by default but the third, and one number; they take effect in a running IPR at once:

- **Live Updates During Drags and Playback**: the IPR follows a change while you make it: an object or camera dragged with a tool, a light's value dragged in the Attribute Manager, and each frame while the timeline plays. Off, Blender gets the change once it is finished (the mouse released, playback stopped), which keeps Cinema 4D's interface free while you drag in a heavy scene. Navigating in the IPR's own picture still follows the drag.
- **Optimized Live Updates** (greyed out while the switch above is off): while you drag, only what changes is sent to Blender, and the whole scene is exported once when you let go. A camera you move or navigate is sent alone; so are an object you move, turn or scale with a tool or in the Coordinates tab (with the objects below it), a light's values, and the values you drag in the Attribute Manager of a camera (field of view, focal length, sensor, film offset, focus, clipping, the Cycles Camera tag's), of a primitive or generator (a Cube's size and segments, an Extrude's or Sweep's values and those of the splines below them, a Subdivision Surface's level, a Cloner's count) and of a deformer (a Bend's strength and angle, Twist, Bulge, Taper, an FFD): the meshes of the objects concerned are sent alone, with what shows them (a Cloner, instances). A heavy mesh follows at the pace its export allows (steps in between are left out). A material, a tag's value, the sky, volumes, hair and particles arrive when you let go. Off, the whole scene is exported at every step of a tool's drag, as in the first 0.2.0 test release, and of a drag in the Attribute Manager only lights follow. Playback exports each frame whole either way.
- **Refresh Whole Scene Only on Reload** (off by default): for big scenes. A change that needs the whole scene exported again waits until you press the IPR window's Reload; what can be sent alone still follows at once.
- **CPU Threads Left Free** (by default a quarter of the computer's logical processors, at least 2: 8 of 32, 2 of 8): how many of the computer's logical processors a Cycles render on the CPU in the IPR leaves to Cinema 4D, so that its interface and viewport keep cores of their own. The IPR on the CPU is that much slower; 0 lets it use them all. Final renders are not affected (the Render Settings' threads decide there). Changing it restarts a running render once.
- **Skip Unchanged Meshes**: a mesh that did not change is not exported again after an edit. Off is the slower way of earlier versions, for hunting a fault.
- **Navigate in the IPR Window**: Cinema 4D's navigation keys in the IPR's picture move the camera (see above). Off, every drag pans the picture.
