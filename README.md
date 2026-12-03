# RFE — Rocolly Foxy Engine (Beta 0.1)

A lightweight, native **C++20 / Vulkan 1.2 / Slang (`slangc`) / SDL2** 3D game engine designed for massive 1:1 scale open-world terrain, procedural audio, and high-performance rendering.

## Features (Beta 0.1)

- **Vulkan 1.2 Core (`rfe::VulkanContext`)**: Swapchain management, D32 depth buffer, 2 frames-in-flight, device-local staging buffer & texture uploads, negative-viewport Y-up projection.
- **Slang Shader Pipeline (`rfe_compile_slang_shaders`)**: CMake helper to compile `.slang` shaders directly to SPIR-V via `slangc`.
- **1:1 Terrarium DEM Terrain (`rfe::Terrain`)**: Decodes Mapzen Terrarium PNGs into 64 frustum-culled Vulkan chunks with bilinear + micro-detail height/normal/slope sampling and a 512×512 hypsometric contour minimap.
- **Zero-Stall HUD (`rfe::HudRenderer`)**: Pre-baked `SDL2_ttf` ASCII glyph atlas rendered via push constants.
- **Procedural Audio (`rfe::AudioEngine`)**: Lock-free 44.1 kHz stereo SDL2 synthesizer.

## Prerequisites

- C++20 compiler (`g++` or `clang++`) & CMake ≥ 3.20
- Vulkan SDK (`libvulkan-dev`) & `slangc`
- `SDL2`, `SDL2_ttf`, `glm`, `stb`

## Build Standalone

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
```

## Use in Your Game

```cmake
add_subdirectory(rfe) # or engine
target_link_libraries(my_game PRIVATE rfe::engine)
rfe_compile_slang_shaders(my_shaders ${CMAKE_BINARY_DIR}/shaders shaders/my_shader.slang)
```

```cpp
#include <rfe/RFE.hpp>
```
