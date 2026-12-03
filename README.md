# CatEngine-CPP
I originally started work on this with CatEngine, a game engine built with windows in mind. However after my PC died, I swapped to linux, where now I'm working on this version.
This version is meant to be as cross platform as possible, using my own Mono styled library built with C++ in mind.

## Installing

[CatHub](https://github.com/Anythingsoup01/CatHub) installs CatEngine releases (this repository's
tags) and opens your projects with the right one. It can hold several installs of one version,
each with its own build platforms (CatBuild-Linux...). [`Features.yaml`](Features.yaml) lists what
each version has.

Without CatHub:


`install.sh` downloads CatEngine (with its submodules: CatModules, CatPhysics and the physics engines), builds it,
and adds a `cateditor` command and a desktop entry:

    curl -fsSL https://raw.githubusercontent.com/Anythingsoup01/CatEngine-CPP/main/install.sh | bash

The system packages it needs (a C++20 compiler, CMake, GLFW, yaml-cpp, libffi, protobuf, OpenSSL, Vulkan, shaderc, OpenGL, GTK 3, the OpenXR loader):

    ~/.local/share/CatEngine/source/install.sh deps

Later, from the installed copy (`~/.local/share/CatEngine/source/install.sh`):

| Command | What it does |
|---|---|
| `update` | pulls the latest source and rebuilds |
| `reinstall` | rebuilds from scratch |
| `status` | where it is, which version, what's built, whether there are updates |
| `uninstall` | removes the command (`--purge`: the source and build too) |

`--help` lists the options (where it installs, the branch, a debug build).
