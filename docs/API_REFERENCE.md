# RFE (Rocolly Foxy Engine) — SDK API Reference (v1.1.0-beta)

Public Umbrella Header: `#include <rfe/RFE.hpp>`
CMake Target: `RFE::rfe_engine` (alias `rfe::engine`)
API Level Macro: `RFE_API_LEVEL` (`1100u`), `RFE_VERSION_CHECK(maj, min, pat)`

---

## 1. Windowing & Input (`rfe::Window`, `rfe::Gamepad`)

### `rfe::Window` (`rfe/Window.hpp`)
100% native Linux **X11 + XInput2 (`XI_RawMotion`)** windowing (zero SDL2, zero Wayland).
- `bool init(const std::string& title, uint32_t width, uint32_t height)` — Opens native Xlib window, registers `WM_CLASS`, `_NET_WM_NAME` (UTF-8), `_NET_WM_PING`, queries `Xft.dpi` HiDPI scale, and enables raw mouse deltas.
- `void pollEvents(WindowEvents& out, std::function<void(Key)> onKeyPress = nullptr)` — Pumps X11 events, keyboard, scroll wheel, mouse clicks, resize, focus, and `_NET_WM_PING`.
- `void setTitle(const std::string& title)` — Updates UTF-8 window title.
- `void setFullscreen(bool fs)` / `void toggleFullscreen()` / `bool isFullscreen() const` — EWMH `_NET_WM_STATE_FULLSCREEN` borderless fullscreen (`F11`).
- `void setMouseCaptured(bool cap)` / `bool isMouseCaptured() const`
- `bool isKeyDown(Key k) const` / `bool isMouseButtonDown(int btn) const`
- `float mouseX() const` / `float mouseY() const` / `float dpiScale() const`
- `uint32_t width() const` / `uint32_t height() const` / `bool hasFocus() const`
- `Display* x11Display() const` / `::Window x11Window() const`

### `rfe::Gamepad` (`rfe/Gamepad.hpp`)
Direct Linux kernel `evdev` (`/dev/input/event*`) gamepad input & `FF_RUMBLE` haptics.
- `void init(float deadzone = 0.14f)` / `void shutdown()`
- `void poll(float dt)` — Hot-plugs Xbox/PlayStation/standard gamepads and updates axes/buttons.
- `const GamepadState& state() const` — Normalized sticks (`leftX/Y`, `rightX/Y`), triggers (`leftTrigger`, `rightTrigger`), `connected`, `deviceName`.
- `bool isButtonDown(GamepadButton b) const` / `bool wasButtonPressed(GamepadButton b) const`
- `bool setRumble(float strong01, float weak01, float durationSec)` — Triggers kernel `FF_RUMBLE` vibration.

---

## 2. Vulkan 1.3/1.4 Rendering Context (`rfe::VulkanContext`)

Header: `rfe/VulkanContext.hpp`
- `bool init(Window& window, bool enableValidation = false)` — Initializes Vulkan instance/device, enables **Synchronization2** (`vkCmdPipelineBarrier2`, `vkQueueSubmit2`, `vkCmdWriteTimestamp2`), `shaderDrawParameters`, `VK_LAYER_KHRONOS_validation` + Synchronization Validation (when requested or `RFE_VULKAN_VALIDATION=1`), hardware GPU timestamps (`VkQueryPool`), `RGBA16F` offscreen HDR + half-res Bloom + Temporal Cloud v2 targets.
- `void shutdown()` / `void waitIdle() const` / `void handleResize()`
- **Frame & Render-Pass Lifecycle**:
  - `bool beginFrameCommands(uint32_t& outImageIndex, VkCommandBuffer& outCmd)`
  - `bool beginFrame(uint32_t& outImageIndex, VkCommandBuffer& outCmd)` (acquires image + begins HDR scene pass)
  - `void beginCloudPass(VkCommandBuffer cmd, int pingPongIdx)`
  - `void beginScenePass(VkCommandBuffer cmd)`
  - `void beginBloomPass(VkCommandBuffer cmd, int pingPongIdx)`
  - `void beginPresentPass(VkCommandBuffer cmd, uint32_t imageIndex)`
  - `void endFrame(uint32_t imageIndex)`
- **Hardware GPU Profiler**:
  - `void markPassStart(VkCommandBuffer cmd, GpuPass pass)` / `void markPassEnd(VkCommandBuffer cmd, GpuPass pass)`
  - `const GpuTimings& gpuTimings() const`
- **Cross-GPU & VRAM Budget (`VK_EXT_memory_budget`)**:
  - `const GpuInfo& gpuInfo() const` — Vendor (`NVIDIA`, `AMD-RADV`, `INTEL-ANV`, `LAVAPIPE`), driver name/version, `supportsBC7`, `supportsSync2`, `supportsLinearBlit`, `maxAnisotropy`.
  - `VramBudget queryVramBudget() const` — Live `usageBytes`, `budgetBytes`, `totalDeviceLocalBytes`, and `recommendedTextureDim` (`4096` / `2048` / `1024`).
  - Env overrides: `RFE_GPU_INDEX=N`, `RFE_PREFER_INTEGRATED=1`, `RFE_VULKAN_VALIDATION=1`.
- **Lossless 4K PNG Swapchain Capture**:
  - `void requestScreenshot(const std::string& pngPath, bool export4K = true)` — Spec-compliant readback before `vkQueuePresentKHR`, sRGB-correct 4K UHD resampling via `stb_image_resize2`, lossless 24-bit PNG via `stb_image_write`.
  - `bool captureSwapchainPng(uint32_t imageIndex, const std::string& pngPath, bool export4K = true) const`
- **Buffers, Textures & Shaders**:
  - `createBuffer`, `destroyBuffer`, `uploadDeviceBuffer`
  - `createTexture2D`, `createTexture2D_Mipmapped`, `createTexture2D_Compressed` (BC7/KTX2), `createTexture2D_R16`, `updateTexture2D`, `destroyTexture2D`
  - `VkShaderModule loadShaderModule(const std::string& spvPath) const`

---

## 3. World, Terrain, Meshes & Assets

### `rfe::Terrain` (`rfe/Terrain.hpp`)
- `bool loadMountain(const VulkanContext& ctx, MountainId id, const std::string& everestDemPng = "")` — Loads Mt. Everest (1:1 Terrarium DEM or procedural fallback), K2, Matterhorn, Mont Blanc, or Zugspitze (`1024×1024` R16 heightmap + CDLOD quadtree + minimap texture).
- `void drawCDLOD(VkCommandBuffer cmd, VkPipelineLayout layout, const glm::mat4& viewProj, const glm::vec3& camPos)`
- `float sampleHeight(float x, float z) const` / `float sampleMeshHeight(float x, float z) const` / `float sampleDemHeight(float x, float z) const`
- `void worldToLatLon(float x, float z, float& latDeg, float& lonDeg) const` / `glm::vec2 worldToNormalizedUV(float x, float z) const`
- `const Texture2D& heightmapTexture() const` / `const Texture2D& minimapTexture() const` / `const std::vector<Landmark>& landmarks() const`

### `rfe::Mesh`, `rfe::ModelLoader` & `rfe::Scene`
- **`rfe::Mesh`** (`rfe/Mesh.hpp`): Indexed `MeshVertex` (`pos`, `normal`, `uv`) buffers with `draw()` and `drawInstanced(cmd, instanceBuffer, instanceCount, firstInstance)` plus 25+ procedural alpine/expedition/wildlife/equipment builders.
- **`rfe::ModelLoader`** (`rfe/ModelLoader.hpp`): Dependency-free glTF 2.0 / `.glb` PBR loader (`ModelLoader::load`) & binary exporter (`ModelLoader::exportGlb`).
- **`rfe::Scene`** (`rfe/Scene.hpp`): Sparse-set ECS (`createEntity`, `destroyEntity`, `transforms()`, `meshRenderers()`, `tags()`), Gribb-Hartmann frustum culling, and double-buffered persistently mapped `GpuInstanceData` GPU instancing (`buildInstanceBatches`).

### `rfe::AssetStreamer`, `rfe::TextureCodec` & `rfe::MaterialTextures`
- **`rfe::AssetStreamer`** (`rfe/AssetStreamer.hpp`): Multi-threaded background worker pool (`submit`) with lock-protected main-thread GPU upload queue (`enqueueMainThread`, `pumpMainThread`).
- **`rfe::TextureCodec`** (`rfe/TextureCodec.hpp`): Fast BC7 Mode 6 block compressor + Khronos `.ktx2` reader/writer (4× lower VRAM vs RGBA8).
- **`rfe::MaterialTextures`** (`rfe/MaterialTextures.hpp`): Instant 256px boot placeholders + async VRAM-budget-aware 4K/2K/1K BC7/KTX2 PBR material streaming (`snow4K`, `rock4K`, `ice4K`).

---

## 4. Environment, AI & Simulation Systems

- **`rfe::CelestialSystem`** (`rfe/CelestialSystem.hpp`): Real J2000 solar/lunar/planetary ephemeris, sidereal rotation, star visibility & twilight colors.
- **`rfe::WeatherSystem`** (`rfe/WeatherSystem.hpp`): 7 weather types (`Clear`, `Rain`, `Snowfall`, `Snowstorm`, `Blizzard`, `Thunderstorm`, `Whiteout`), altitude-stratified precipitation zones, wind gusts & lightning bolts.
- **`rfe::Physics`** (`rfe/Physics.hpp`): Capsule-vs-sphere (`SphereObstacle`) & capsule-vs-OBB (`BoxObstacle`) resolution + fixed-rope catenary/wind sag solver (`evaluateRopePoint`).
- **`rfe::ClimberSystem`** (`rfe/ClimberSystem.hpp`): Autonomous multi-team NPC mountaineers & Sherpa guides with headlamps, sagging rope tethers, and storm-shelter retreat.
- **`rfe::RescueHelicopter`** (`rfe/RescueHelicopter.hpp`): Valley-patrolling 3D rescue chopper (`SHERPA-1`) with SOS flare/radio dispatch, searchlight sweep, and Doppler velocity.
- **`rfe::WildlifeSystem`** (`rfe/WildlifeSystem.hpp`): Thermal-soaring Alpine Choughs & Himalayan Bearded Vultures with aerodynamic bank/pitch, flap-glide cycles, storm/night cliff roosting & 3D call events.

---

## 5. Audio, UI, Hot-Reload, Plugins, Config & Benchmarking

- **`rfe::AudioEngine`** (`rfe/AudioEngine.hpp`): OpenAL Soft 3D spatial audio, HRTF, EFX `AL_EFFECT_EAXREVERB` mountain valley echo, low-pass terrain/tent occlusion, 331.3 m/s delayed thunder/avalanche/glacier cracks, Doppler helicopter rotor, and 3D chough/vulture valley calls.
- **`rfe::HudRenderer`** (`rfe/HudRenderer.hpp`) & **`rfe::DebugUI`** (`rfe/DebugUI.hpp`): Crisp LDR HiDPI vector font, rects, minimap rendering, and immediate-mode native panels/sliders/checkboxes/buttons/120-frame CPU+GPU frametime graphs.
- **`rfe::ShaderHotReloader`** (`rfe/ShaderHotReloader.hpp`): Live `.slang` file-watcher + async `slangc` compiler + atomic Vulkan pipeline swap with error fallback.
- **`rfe::PluginManager`** (`rfe/Plugin.hpp`): ABI-versioned (`kPluginApiVersion = 1`) Linux `dlopen` `.so` plugin loader (`RFE_EXPORT_PLUGIN`).
- **`rfe::Config`** (`rfe/Config.hpp`): Persistent `rfe_settings.ini`, Low/Medium/High/Ultra graphics presets, and expedition save/load.
- **`rfe::BenchmarkRecorder`** (`rfe/Benchmark.hpp`): Min/Avg/Max/1%-Low/0.1%-Low FPS + CPU P95/P99 + hardware GPU timestamp report generator.

---

## 6. Reusable Slang Shader Modules (`engine/shaders/`)

Import directly in any `.slang` shader compiled with `rfe_compile_slang_shaders(...)`:
1. `import rfe_atmosphere;` — Bruneton physical multiple-scattering sky (`rfeEvalBrunetonSky`)
2. `import rfe_clouds;` — 32-step Temporal Volumetric Clouds v2 & ground shadows (`rfeRaymarchCloudsV2`, `rfeSampleCloudShadow`)
3. `import rfe_universe;` — J2000 Milky Way, stars, 8 planets & lunar phases (`rfeEvalUniverse`)
4. `import rfe_weather;` — Volumetric rain/snow/blizzard curtains & forked 3D lightning (`rfeRaymarchWeather`, `rfeEvalLightningBolt`)
5. `import rfe_raymarch;` — DEM cone-trace shadows, sky AO & volumetric sun shafts (`rfeConeTraceShadow`, `rfeConeTraceSkyAO`, `rfeRaymarchVolumetricSun`)
6. `import rfe_snow;` — Seamless snow FBM & boot/slide-trench SDFs (`rfeFbm4`, `rfeBootSoleSdf`, `rfeSlideTrenchSdf`)
7. `import rfe_ibl;` — Dynamic Sky IBL & Schlick Fresnel (`rfeSampleSkyIBL`, `rfeFresnelSchlick`)
8. `import rfe_aa;` — Single-pass FXAA 3.11 + Contrast Adaptive Sharpening (`rfeApplyFxaaAndCas`)
