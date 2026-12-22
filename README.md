# Cycles Render for Cinema 4D

Render your Cinema 4D scene with Blender's **Cycles** and **Eevee**. The plugin starts an ordinary Blender in the background, sends it the scene, and shows the picture in the Picture Viewer or in a live render window.

![The example scene rendered with Cycles Render](examples/cycles_render_examples.png)

> **Pre-release (version 0.4.0), Windows only.** Final frames and the live render window work. Some features are approximate and a few are missing: see [docs/roadmap.md](docs/roadmap.md).

## What it does

- **A renderer in the Render Settings:** stills and animations with Cycles or Eevee, render passes, motion blur, denoising.
- **A live render window (IPR)** that follows the scene while you work, with Cinema 4D's navigation keys in its picture.
- **Your scene as it is:** meshes, instances and Cloners, deformers, cameras, lights, skies, volumes, hair and particles.
- **Scenes made for Redshift, OctaneRender, X-Particles and Cycles 4D** are read as those renderers render them. None of them needs to be installed.
- **Materials:** Cinema 4D's classic and node materials, Redshift and Octane materials are translated. A "Cycles" node space gives you Blender's shader nodes in the Node Editor, and commands convert materials between the renderers.
- **Objects and tags of its own:** Cycles Light, Environment, Fog, Scatter, Proxy and Splat (Gaussian splats), and tags for cameras, lights and objects with Blender's settings.
- **Blender files both ways:** export the scene as a .blend, or open a scene exported from Blender.

Whatever cannot be translated is named in Cinema 4D's console, never dropped silently. The full list is in [docs/features.md](docs/features.md).

| Live render window | Render Settings | Cycles nodes |
|---|---|---|
| ![The IPR window](docs/images/ipr_window.png) | ![The Render Settings page](docs/images/render_settings.png) | ![Cycles nodes in the Node Editor](docs/images/cycles_nodes.png) |

## Requirements

- Windows 10 or 11, 64-bit.
- Cinema 4D 2024, 2025, 2026 or 2027, at the latest update of its year. (2025 is the least tested.)
- Blender 5.0 to 5.3, installed normally. It is free: <https://www.blender.org/download/>.
- A graphics card that Cycles supports is recommended; the CPU works too.

## Install

A release has two parts. Take both from the same release.

1. **The Blender bridge**, `cycles_render_bridge-<version>.zip`: in Blender, *Edit > Preferences > Get Extensions > Install from Disk…* (the menu at the top right). Then close Blender.
2. **The Cinema 4D plugin**, `CyclesRender-<version>-C4D2024-2027-win64.zip`: unpack it into Cinema 4D's `plugins` folder (*Edit > Preferences > Open Preferences Folder…*), so that it holds `plugins/cyclesrender/`. Restart Cinema 4D.

The plugin finds Blender by itself. If yours is somewhere unusual, choose `blender.exe` in *Edit > Preferences > Renderer > Cycles Render*. That page also sets the render device, the default engine and how the live render window follows the scene: [docs/preferences.md](docs/preferences.md).

**Updating:** uninstall *Cycles Render Bridge* in Blender (*Edit > Preferences > Add-ons*) and install the new .zip. In Cinema 4D, delete the `cyclesrender` folder and unpack the new one; do not unpack over the old one.

## Quick start

1. Open a scene, or `examples/cycles_render_examples.c4d` from this repository.
2. In the Render Settings choose the renderer **Cycles Render**.
3. Render to the Picture Viewer, or open *Cycles > Cycles Render IPR* and press Start.

## How it works

The plugin (C++) reads the Cinema 4D scene and translates it into Blender's terms. A small bridge (Python) inside Blender rebuilds the scene and renders it. The two are separate programs: they talk over a local socket, and live frames come back through shared memory. [docs/architecture.md](docs/architecture.md) has the design.

| Folder | What it holds |
|---|---|
| [`plugin/`](plugin/) | The Cinema 4D plugin (C++) |
| [`bridge/`](bridge/) | The Blender bridge (Python), a Blender extension |
| [`protocol/`](protocol/protocol.md) | The protocol between the two |
| [`tools/`](tools/) | Build, release and generator scripts |
| [`docs/`](docs/) | Architecture, development guide, roadmap, reference notes |
| [`examples/`](examples/) | An example scene |

## Building from source

You need Visual Studio 2022 or 2026 with the C++ workload, CMake and Python 3 on `PATH`, the Cinema 4D C++ SDK of the version you build for, and a Blender.

```powershell
.\tools\build_plugin.ps1 -Sdk <folder of the unpacked Cinema 4D 2027 SDK>
```

[docs/development.md](docs/development.md) has the details: other Cinema 4D versions, Visual Studio 2022, running a build without installing it, and the tests. To propose a change, start with [CONTRIBUTING.md](CONTRIBUTING.md); AI agents start with [AGENTS.md](AGENTS.md).

## Licence

- `bridge/` is **GPL-3.0-or-later** ([bridge/LICENSE](bridge/LICENSE)), because it runs inside Blender.
- Everything else is **Apache-2.0** ([LICENSE](LICENSE)), except the three scripts in `tools/` that run inside Blender, which are GPL-3.0-or-later.

## Acknowledgements

Cycles and Eevee are render engines of [Blender](https://www.blender.org), developed by the Blender Foundation and its community. Cinema 4D and Redshift are products of Maxon, OctaneRender of OTOY, X-Particles and Cycles 4D of INSYDIUM. This project is independent of all of them and is not endorsed by any.

Support Blender: [fund.blender.org](https://fund.blender.org/)
