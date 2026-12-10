# RFE — Rocolly Foxy Engine (Beta 0.8.9 — API Freeze)

A lightweight, **100% native X11 (zero SDL2) / C++20 / Vulkan 1.4 / Slang (`slangc`) / OpenAL Soft 3D** game engine (`f64` world precision) engineered for massive 1:1 scale open-world mountain simulation, HDR PBR rendering, CDLOD terrain, glTF 2.0 assets, ECS + GPU Instancing, BC7/KTX2 async streaming, live Slang shader hot-reload, dynamic `.so` plugins, and native Linux `evdev` gamepads.

## Key Engine Modules (API Level 809)

- **Native X11 + XInput2 Windowing (`rfe::Window`)**: Direct Xlib + `VK_KHR_xlib_surface`, raw `XI_RawMotion` mouse deltas, EWMH Borderless Fullscreen (`F11`), HiDPI `Xft.dpi` scaling, `WM_CLASS`, and `_NET_WM_PING`.
- **Vulkan 1.4 HDR Pipeline (`rfe::VulkanContext`)**: `RGBA16F` offscreen HDR + half-res physical Bloom + 4-frame Temporal Cloud v2 targets, FXAA 3.11 + CAS sharpening (`rfe_aa.slang`), stall-free hardware GPU timestamp profiler (`VkQueryPool`), and hardware `BC7` compressed texture upload.
- **CDLOD Multi-Mountain Terrain (`rfe::Terrain`)**: Dynamic quadtree CDLOD (`<0.53 m` near-field vertex detail), real 1:1 Mapzen Terrarium DEM decoding (Mt. Everest) plus geologically sculpted 1024×1024 Multi-Mountain Loader (**Mt. Everest, K2, Matterhorn, Mont Blanc, Zugspitze**), 3D glacier crevasses, and frozen glacial lakes.
- **Atmosphere, Clouds v2 & J2000 Sky (`rfe::CelestialSystem`, `rfe::WeatherSystem`, `shaders/rfe_*.slang`)**: Bruneton multiple-scattering atmosphere, 4-frame temporal volumetric Perlin-Worley clouds with moving ground shadows, 7 altitude-stratified weather states with hurricane wind gusts, and real astronomical J2000 stars/planets/Milky Way.
- **glTF 2.0 / GLB PBR Model Loader (`rfe::ModelLoader`)**: Dependency-free `.glb`/`.gltf` parser with PBR materials, node transforms, smooth normals, and `.glb` export.
- **ECS & Hardware GPU Instancing (`rfe::Scene`)**: Sparse-set `ComponentPool<T>`, Gribb-Hartmann frustum culling, and double-buffered persistently mapped instance buffers (thousands of props in 1 draw call per mesh).
- **Async Streaming & BC7/KTX2 (`rfe::AssetStreamer`, `rfe::TextureCodec`, `rfe::MaterialTextures`)**: Background worker thread pool + Khronos KTX2 BC7 Mode 6 encoder (4× lower VRAM: ~64 MB vs ~256 MB for 3×4K mipmapped PBR).
- **Live Slang Shader Hot-Reload (`rfe::ShaderHotReloader`)**: Watches game & engine `.slang` modules, compiles asynchronously via `slangc`, atomically swaps SPIR-V pipelines, and preserves working pipelines on syntax errors.
- **Dynamic Modding & Plugin API (`rfe::Plugin`, `rfe::PluginManager`)**: ABI-versioned Linux `dlopen` `.so` plugin loader with live reload (`RFE_EXPORT_PLUGIN`).
- **Native In-Engine Debug-UI (`rfe::DebugUI`, `rfe::HudRenderer`)**: Dependency-free immediate-mode panels, sliders, checkboxes, buttons, HiDPI scaling, and 120-frame CPU+GPU frametime graphs.
- **OpenAL Soft 3D Audio (`rfe::AudioEngine`)**: HRTF binaural spatialization, Doppler, EFX mountain reverb/valley echo, terrain occlusion, and 331.3 m/s acoustic propagation delay.
- **Native Linux `evdev` Gamepad (`rfe::Gamepad`)**: Direct `/dev/input/event*` hot-plug controller input with radial deadzones and kernel `FF_RUMBLE` haptics.
- **Physics & Persistence (`rfe::Physics`, `rfe::Config`)**: Capsule-vs-sphere/OBB collisions, fixed-rope catenary/wind physics, `rfe_settings.ini` presets (`Low/Medium/High/Ultra`), and expedition save/load.

## Prerequisites

- C++20 compiler (`g++` or `clang++`) & CMake ≥ 3.20
- Vulkan SDK (`libvulkan-dev`) & `slangc`
- `libX11`, `libXi` (XInput2), `openal` (`libopenal-dev`), `glm`, `stb`

## Build & Install SDK

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
cmake --install build --prefix /usr/local   # or any custom SDK prefix
```

## Consume via `find_package(RFE)`

```cmake
cmake_minimum_required(VERSION 3.20)
project(MyAlpineGame LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)

find_package(RFE 0.8.9 REQUIRED)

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
