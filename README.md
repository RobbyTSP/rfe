# RFE — Rocolly Foxy Engine (Beta 0.5.0)

A lightweight, **100% native X11 (zero SDL2) / C++20 / Vulkan 1.4 / Slang (`slangc`) / OpenAL Soft 3D** 3D game engine (`f64` precision) designed for massive 1:1 scale open-world terrain, 4K mipmapped PBR materials, raymarched weather & storms, 3D Perlin-Worley volumetric clouds, astronomically accurate J2000 universe, Ray-Cone Tracing, procedural 3D meshes, true 3D HRTF spatial audio, and high-performance rendering.

## Features (Beta 0.5.0)

- **3D Spatial OpenAL Soft Audio (`rfe::AudioEngine`)**:
  - Hardware/software **HRTF binaural 3D audio**, Doppler velocity, directional 3D katabatic wind, 3D lightning-aligned thunderclaps, persistent 3D camp tent-flapping emitters, and 3D positional snow footsteps & ice-axe strikes.

- **Native X11 + XInput2 Windowing (`rfe::Window`)**:
  - Direct Xlib windowing + `VK_KHR_xlib_surface` + **XInput2 raw hardware mouse deltas (`XI_RawMotion`)** with zero SDL2 overhead.
- **4K Seamless PBR Materials (`rfe::MaterialTextures`)**:
  - Multi-threaded 4096×4096 seamless snow & rock PBR maps with GPU `vkCmdBlitImage` mipmaps and 16× anisotropic filtering.

- **Raymarched Volumetric Weather (`rfe::WeatherSystem` + `shaders/rfe_weather.slang`)**:
  - 7 dynamic weather states: **Clear, Rain, Rain+Snow (Sleet), Snowfall, Snowstorm, Blizzard, Thunderstorm**.
  - 3D raymarched rain curtains, swirling snow/blizzard vortices, 3D forked lightning bolts, wet rock sheen, and procedural rain/blizzard/thunder audio.

- **True 3D Volumetric Raymarched Clouds (`shaders/rfe_clouds.slang`)**:
  - 3D Cellular Worley + 3D Perlin FBM sculpting with edge erosion, 5-step exponential sun self-shadowing, Beer-Powder & dual-lobe Henyey-Greenstein scattering across Stratus, Cumulus, Cumulonimbus (anvil + lightning), and Cirrus.

- **Astronomical Day-Night Cycle & Universe (`rfe::CelestialSystem` + `shaders/rfe_universe.slang`)**:
  - Real J2000 Equatorial → Horizontal (`Azimuth/Altitude`) coordinate transform for any observer latitude/longitude (e.g. Mt. Everest `27.9881° N, 86.9250° E`).
  - Sidereal starfield, tilted Milky Way galactic plane (62.87°), landmark stars (Polaris fixed at 28° N, Sirius, Betelgeuse, Rigel, Vega), real Planets (Venus, Mars, Jupiter, Saturn), and phased Moon with lunar maria.

- **Physically-Based Volumetric Clouds (`shaders/rfe_clouds.slang`)**:
  - **Stratus** (4,600–5,700 m): Orographic valley cloud sea & layered sheets.
  - **Cumulus** (5,900–7,500 m): Flat-base convective cauliflower puffs with dual-lobe Henyey-Greenstein silver lining.
  - **Cumulonimbus** (5,600–12,800 m): Towering glaciated anvil storm cell with Beer-Powder self-shadowing & internal lightning.
  - **Cirrus** (10,800–13,500 m): High-altitude jetstream ice-crystal wisps catching Alpenglow.
- **Vulkan 1.4 Core (`rfe::VulkanContext`)**: Vulkan 1.4 API negotiation, swapchain management, D32 depth buffer, 2 frames-in-flight, device-local staging buffer, `R16_UNORM` & `RGBA8` texture uploads, negative-viewport Y-up projection.
- **Ray-Cone Tracing & Volumetric Sun (`shaders/rfe_raymarch.slang`)**:
  - `rfeConeTraceShadow`: Real-time Ray-Cone soft mountain shadows with angular penumbra.
  - `rfeConeTraceSkyAO`: 6-cone hemisphere Ray-Cone Ambient Occlusion (RCAO) for valleys and ridges.
  - `rfeRaymarchVolumetricSun`: Volumetric sunbeams (god rays) & Mie atmospheric scattering.
  - `rfeRaymarchSky`: Rayleigh + Mie solar disc & sky scattering.
- **Procedural 3D Meshes (`rfe::Mesh`)**: Indexed device-local meshes with `pos/normal/uv` (`createGeodesicDomeTent`, `createFlagPole`, `createRockBoulder`).
- **1:1 Bicubic Terrarium DEM Terrain (`rfe::Terrain`)**: Decodes Mapzen Terrarium PNGs with Catmull-Rom bicubic interpolation into 64 frustum-culled Vulkan chunks, exports a GPU `R16_UNORM` heightmap for ray-cone tracing, and builds a 512×512 hypsometric contour minimap.
- **Zero-Stall HUD (`rfe::HudRenderer`)**: Pre-baked `stb_truetype` ASCII glyph atlas rendered via push constants.
- **Procedural 3D Audio (`rfe::AudioEngine`)**: 44.1 kHz OpenAL Soft 3D spatial synthesizer with HRTF & Doppler.

## Prerequisites

- C++20 compiler (`g++` or `clang++`) & CMake ≥ 3.20
- Vulkan SDK (`libvulkan-dev`) & `slangc`
- `libX11`, `libXi` (XInput2), `openal` (`libopenal-dev`), `glm`, `stb`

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
