# Contributing

Bug reports, questions and changes are welcome.

## Reporting a fault

Open an issue with the versions of Cinema 4D, Blender and the plugin, what you expected and what you saw, and the lines Cinema 4D's console (*Extensions > Console*) shows from Cycles Render. The plugin names there what it does not translate. A small scene that shows the fault helps most. Look first at "Status in short" in [docs/roadmap.md](docs/roadmap.md): the fault may be known.

## Finding your way

1. [README.md](README.md): what the plugin does, how it is installed and built.
2. [docs/architecture.md](docs/architecture.md), "The two programs" and "Source map": how the plugin and the bridge fit together, and what each file is for.
3. [docs/development.md](docs/development.md): building, running a build without installing it, how to add the common things, and the conventions of the C++ and Python code.
4. The reference of the side you touch: [docs/reference/c4d-sdk.md](docs/reference/c4d-sdk.md) or [docs/reference/blender.md](docs/reference/blender.md). They are long: search them. [protocol/protocol.md](protocol/protocol.md) is what the two sides say to each other.

[AGENTS.md](AGENTS.md) has the project's rules in short. They hold for people as well, except those about when an agent may commit.

## Proposing a change

1. For anything larger than a fix, open an issue first and say what you want to do. The maintainer decides what goes in.
2. Work on a branch from `main`, one subject per pull request.
3. Keep the rules that cannot be mended later: no GPL code (Blender's, the bridge's) in `plugin/`; parameter ids are stored in scene files, so none is renumbered or reused; generated files are changed through their tool in `tools/`; whatever cannot be translated is named in the console.
4. Build without warnings, for every Cinema 4D version you have the SDK of, and say which.
5. **Say what you checked by hand.** The test suite is kept locally by the project and is not in the repository, so you are not expected to run it. Write into the pull request which Cinema 4D and Blender you used, what you rendered (final frame, live render window, Cycles, Eevee), and what you did not try.
6. Correct the documents in the same change when they no longer fit.

## Licence

`bridge/` is GPL-3.0-or-later, everything else Apache-2.0, with the exceptions named in [README.md](README.md), "Licence". Every new source file starts with its `SPDX-License-Identifier` line.
