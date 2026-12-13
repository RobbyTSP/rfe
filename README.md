# RFE — Rocolly Foxy Engine (v1.2.0-beta — Active Beta Branch)

A lightweight, **100% native X11 (zero SDL2) / C++20 / Vulkan 1.3–1.4 (Synchronization2) / Slang (`slangc`) / OpenAL Soft 3D** game engine (`f64` world precision) engineered for massive 1:1 scale open-world mountain simulation, HDR PBR rendering, CDLOD terrain, glTF 2.0 assets, ECS + GPU Instancing, BC7/KTX2 async streaming, live Slang shader hot-reload, dynamic `.so` plugins, and native Linux `evdev` gamepads.

- **Full API Reference**: [`docs/API_REFERENCE.md`](docs/API_REFERENCE.md)
- **Standalone SDK Examples**: [`examples/hello_triangle`](examples/hello_triangle), [`examples/hello_terrain`](examples/hello_terrain), [`examples/hello_audio3d`](examples/hello_audio3d)
- **Headless GPU Regression & Benchmark Suite**: [`tests/gpu_shader_regression.cpp`](tests/gpu_shader_regression.cpp)
- **CI & Linux AppImage Packaging**: [`.github/workflows/ci.yml`](.github/workflows/ci.yml), [`packaging/build_appimage.sh`](packaging/build_appimage.sh)

## Branching & Versioning Model

- **`release` (and `main`)**: Stable major releases (`1.0.0`, `2.0.0`, ... — tags `v1.0.0`, `v2.0.0`).
- **`beta`**: Active feature development for minor `X.Y` beta cycles (`1.1.0-beta`, `1.2.0-beta`, ... — everything with a non-zero minor version).

## Key Engine Modules (API Level 1200)

- **Native X11 + XInput2 Windowing (`rfe::Window`)**: Direct Xlib + `VK_KHR_xlib_surface`, raw `XI_RawMotion` mouse deltas, EWMH Borderless Fullscreen (`F11`), HiDPI `Xft.dpi` scaling, `WM_CLASS`, and `_NET_WM_PING`.
- **Vulkan 1.3/1.4 Synchronization2 & Zero-Warning Validation (`rfe::VulkanContext`)**: `RGBA16F` offscreen HDR + half-res physical Bloom + 4-frame Temporal Cloud v2, FXAA 3.11 + CAS + Photo-Mode Bokeh DoF, `VK_LAYER_KHRONOS_validation` + Synchronization Validation (verified **0 errors / 0 warnings**), Cross-GPU driver & `VK_EXT_memory_budget` VRAM management (**NVIDIA, AMD RADV, Intel ANV**), GPU hardware timestamps, and lossless 4K PNG swapchain capture.
- **CDLOD Multi-Mountain Terrain (`rfe::Terrain`)**: Dynamic quadtree CDLOD (`<0.53 m` near-field detail), Mapzen Terrarium DEM decoding + procedural Multi-Mountain Loader (**Mt. Everest, K2, Matterhorn, Mont Blanc, Zugspitze**), 3D glacier crevasses, and frozen glacial lakes.
- **Atmosphere, Clouds v2, Weather & J2000 Sky (`shaders/rfe_*.slang`)**: Bruneton multiple-scattering atmosphere, 4-frame temporal volumetric Perlin-Worley clouds with moving ground shadows, 7 altitude-stratified weather states, and astronomical J2000 stars/planets/Milky Way.
- **Living Mountain AI (`rfe::ClimberSystem`, `rfe::RescueHelicopter`, `rfe::WildlifeSystem`)**: Autonomous roped NPC climbers, valley-patrolling Doppler rescue helicopter, and thermal-soaring Alpine Choughs & Himalayan Bearded Vultures with 3D valley calls.
- **glTF 2.0, ECS Instancing, Async BC7/KTX2, Live Shader Hot-Reload & Plugins**: `rfe::ModelLoader`, `rfe::Scene`, `rfe::AssetStreamer`, `rfe::TextureCodec`, `rfe::ShaderHotReloader`, `rfe::PluginManager`, `rfe::DebugUI`, `rfe::Gamepad`, `rfe::Config`, `rfe::BenchmarkRecorder`.

## Prerequisites (Linux)

- C++20 compiler (`g++` or `clang++`) & CMake ≥ 3.20
- Vulkan SDK (`libvulkan-dev`, optional `VK_LAYER_KHRONOS_validation`) & `slangc`
- `libX11`, `libXi` (XInput2), `openal` (`libopenal-dev`), `glm`, `stb`

## Build, Test & Install SDK

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
ctest --test-dir build --output-on-failure      # Runs headless GPU NaN/FMA regression & 3D audio tests
cmake --install build --prefix /usr/local       # Or any custom SDK prefix
```

## Run Standalone SDK Examples

```bash
./build/examples/hello_triangle/hello_triangle  # Native X11 + Vulkan Sync2 + Slang RGB triangle
./build/examples/hello_terrain/hello_terrain    # Procedural Matterhorn CDLOD + HUD overlay
./build/examples/hello_audio3d/hello_audio3d    # Headless OpenAL Soft 3D Reverb/Doppler/Birds demo
```

## Consume via `find_package(RFE)`

```cmake
cmake_minimum_required(VERSION 3.20)
project(MyAlpineGame LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)

find_package(RFE 1.0.0 REQUIRED)

add_executable(my_game src/main.cpp)
target_link_libraries(my_game PRIVATE RFE::rfe_engine)

rfe_compile_slang_shaders(my_shaders ${CMAKE_BINARY_DIR}/shaders
    ${CMAKE_SOURCE_DIR}/shaders/my_shader.slang
)
add_dependencies(my_game my_shaders)
```

```cpp
#include <rfe/RFE.hpp>
```

## Linux AppImage Packaging

```bash
./packaging/build_appimage.sh /path/to/everest_build_dir ./dist
```
