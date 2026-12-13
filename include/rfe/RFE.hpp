#pragma once

// ============================================================================
// RFE (Rocolly Foxy Engine) — Public Umbrella Header (Beta 1.2.0)
// ============================================================================
#define RFE_ENGINE_NAME    "Rocolly Foxy Engine"
#define RFE_VERSION_STRING "1.2.0-beta"
#define RFE_API_LEVEL      1200u

#ifndef RFE_VERSION_MAJOR
#define RFE_VERSION_MAJOR 1
#endif
#ifndef RFE_VERSION_MINOR
#define RFE_VERSION_MINOR 2
#endif
#ifndef RFE_VERSION_PATCH
#define RFE_VERSION_PATCH 0
#endif

#define RFE_VERSION_CHECK(maj, min, pat) \
    ((RFE_VERSION_MAJOR > (maj)) || \
     (RFE_VERSION_MAJOR == (maj) && RFE_VERSION_MINOR > (min)) || \
     (RFE_VERSION_MAJOR == (maj) && RFE_VERSION_MINOR == (min) && RFE_VERSION_PATCH >= (pat)))

#include "rfe/Logger.hpp"
#include "rfe/Window.hpp"
#include "rfe/VulkanContext.hpp"
#include "rfe/Terrain.hpp"
#include "rfe/TextureCodec.hpp"
#include "rfe/AssetStreamer.hpp"
#include "rfe/MaterialTextures.hpp"
#include "rfe/Mesh.hpp"
#include "rfe/CelestialSystem.hpp"
#include "rfe/WeatherSystem.hpp"
#include "rfe/AudioEngine.hpp"
#include "rfe/HudRenderer.hpp"
#include "rfe/Physics.hpp"
#include "rfe/ModelLoader.hpp"
#include "rfe/Scene.hpp"
#include "rfe/ShaderHotReloader.hpp"
#include "rfe/Plugin.hpp"
#include "rfe/DebugUI.hpp"
#include "rfe/Gamepad.hpp"
#include "rfe/Config.hpp"
#include "rfe/ClimberSystem.hpp"
#include "rfe/RescueHelicopter.hpp"
#include "rfe/WildlifeSystem.hpp"
#include "rfe/Benchmark.hpp"
#include "rfe/HimalayaAtlas.hpp"

namespace rfe {

inline constexpr const char* engineName() noexcept { return RFE_ENGINE_NAME; }
inline constexpr const char* engineVersionString() noexcept { return RFE_VERSION_STRING; }
inline constexpr uint32_t engineApiLevel() noexcept { return RFE_API_LEVEL; }

} // namespace rfe
