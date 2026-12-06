# Blackthorn

A modular 2D game engine written in C++ 20, featuring a custom renderer, ECS architecture, asset management, networking infrastructure and extensible gameplay systems.

## Dependencies

### Required
- C++23-compatible compiler
- CMake >= 3.21
- OpenGL
- SDL3
- SDL_image
- SDL_ttf

These are expected to be installed on your system and discoverable via `find_package`.

### Included
- glad
- glm
- libsodium
- lua
- nlohmann_json
- ogg
- openal-soft
- toml++
- vorbis
- zstd

## Getting the Source
Clone the repository with submodules:
```bash
git clone --recursive https://github.com/xMathfreak/Blackthorn.git
```
If you already cloned without submodules:
```bash
git submodule update --init --recursive
```

## Building
### Debug Build
```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --config Debug
```
This build:
- Enables debug symbols
- Disables optimizations
- Defines `BLACKTHORN_DEBUG`

### Release Build
```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```
This build:
- Enables optimizations and LTO (when supported)
- Defines `BLACKTHORN_RELEASE`

### Compile Commands (Optional)
To generate `compile_commands.json` for IDEs and tooling:
```bash
cmake -S . -B build -DCMAKE_EXPORT_COMPILE_COMMANDS=1
```
This file will appear in the `/build` directory.
### Run the executable
```bash
./build/bin/Game   # Linux/macOS
build\bin\Game.exe # Windows
```

### Note
- The executable is output to `build/bin/`
- Assets are copied automatically after build
- On Windows, required DLLs are copied to the runtime directory