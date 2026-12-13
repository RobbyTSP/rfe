#pragma once
#include <glm/glm.hpp>
#include <cstdint>
#include <string>
#include <vector>

namespace rfe {

// ============================================================================
// RFE Beta 0.8.8: Engine Settings (rfe_settings.ini), Graphics Presets
//                 & Expedition Save/Load Persistence
// ============================================================================
enum class GraphicsPreset : int {
    Low = 0,
    Medium = 1,
    High = 2,
    Ultra = 3,
    UltraMax = 4
};

struct EngineSettings {
    bool fullscreen = false;
    float uiScale = 1.0f; // <= 0.0 means auto-detect from X11 DPI
    GraphicsPreset preset = GraphicsPreset::High;

    bool cloudsEnabled = true;
    float exposureBias = 1.0f;
    float bloomIntensity = 0.34f;
    float sharpness = 0.42f;
    float instancedDrawDist = 2800.0f;

    float masterVolume = 1.0f;
    std::string mountainId = "everest"; // everest, k2, matterhorn, mont_blanc, zugspitze
};

struct ExpeditionSaveData {
    std::string mountainId = "everest";
    glm::vec3 pos{0.0f, 5400.0f, 0.0f};
    double yaw = -90.0;
    double pitch = 5.0;
    int moveMode = 0;

    float oxygen = 100.0f;
    float bodyTempC = 37.0f;
    float stamina = 100.0f;
    int o2Bottles = 4;
    int teaThermos = 4;
    int flareCount = 6;
    float acclimatizationM = 5400.0f;
    float amsSeverity = 0.0f;

    double solarHour = 16.6;
    int weatherType = 0;
    bool headlampOn = false;
    bool radioBeaconOn = false;

    std::vector<glm::vec3> flags;
};

class Config {
public:
    static const char* presetName(GraphicsPreset p);
    static GraphicsPreset parsePreset(const std::string& s);
    static void applyPreset(EngineSettings& settings, GraphicsPreset preset);

    static bool loadSettings(const std::string& iniPath, EngineSettings& outSettings);
    static bool saveSettings(const std::string& iniPath, const EngineSettings& settings);

    static bool loadExpedition(const std::string& savePath, ExpeditionSaveData& outSave);
    static bool saveExpedition(const std::string& savePath, const ExpeditionSaveData& save);
};

} // namespace rfe
