#include "rfe/Config.hpp"
#include "rfe/Logger.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace rfe {
namespace {

std::string trim(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string toLower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool parseBool(const std::string& v, bool fallback) {
    std::string l = toLower(trim(v));
    if (l == "1" || l == "true" || l == "yes" || l == "on") return true;
    if (l == "0" || l == "false" || l == "no" || l == "off") return false;
    return fallback;
}

} // namespace

const char* Config::presetName(GraphicsPreset p) {
    switch (p) {
        case GraphicsPreset::Low:    return "Low";
        case GraphicsPreset::Medium: return "Medium";
        case GraphicsPreset::High:   return "High";
        case GraphicsPreset::Ultra:  return "Ultra";
    }
    return "High";
}

GraphicsPreset Config::parsePreset(const std::string& s) {
    std::string l = toLower(trim(s));
    if (l == "low" || l == "0") return GraphicsPreset::Low;
    if (l == "medium" || l == "med" || l == "1") return GraphicsPreset::Medium;
    if (l == "ultra" || l == "3") return GraphicsPreset::Ultra;
    return GraphicsPreset::High;
}

void Config::applyPreset(EngineSettings& settings, GraphicsPreset preset) {
    settings.preset = preset;
    switch (preset) {
        case GraphicsPreset::Low:
            settings.cloudsEnabled = false;
            settings.bloomIntensity = 0.14f;
            settings.sharpness = 0.20f;
            settings.instancedDrawDist = 1100.0f;
            break;
        case GraphicsPreset::Medium:
            settings.cloudsEnabled = true;
            settings.bloomIntensity = 0.26f;
            settings.sharpness = 0.32f;
            settings.instancedDrawDist = 1900.0f;
            break;
        case GraphicsPreset::High:
            settings.cloudsEnabled = true;
            settings.bloomIntensity = 0.34f;
            settings.sharpness = 0.42f;
            settings.instancedDrawDist = 2800.0f;
            break;
        case GraphicsPreset::Ultra:
            settings.cloudsEnabled = true;
            settings.bloomIntensity = 0.44f;
            settings.sharpness = 0.56f;
            settings.instancedDrawDist = 3800.0f;
            break;
    }
}

bool Config::loadSettings(const std::string& iniPath, EngineSettings& outSettings) {
    std::ifstream f(iniPath);
    if (!f) return false;

    std::string line;
    while (std::getline(f, line)) {
        std::string t = trim(line);
        if (t.empty() || t[0] == '#' || t[0] == ';' || t[0] == '[') continue;
        size_t eq = t.find('=');
        if (eq == std::string::npos) continue;
        std::string key = toLower(trim(t.substr(0, eq)));
        std::string val = trim(t.substr(eq + 1));

        if (key == "fullscreen") outSettings.fullscreen = parseBool(val, outSettings.fullscreen);
        else if (key == "uiscale") outSettings.uiScale = std::clamp(std::strtof(val.c_str(), nullptr), 0.0f, 2.5f);
        else if (key == "preset") applyPreset(outSettings, parsePreset(val));
        else if (key == "cloudsenabled") outSettings.cloudsEnabled = parseBool(val, outSettings.cloudsEnabled);
        else if (key == "exposurebias") outSettings.exposureBias = std::clamp(std::strtof(val.c_str(), nullptr), 0.5f, 2.0f);
        else if (key == "bloomintensity") outSettings.bloomIntensity = std::clamp(std::strtof(val.c_str(), nullptr), 0.0f, 1.0f);
        else if (key == "sharpness") outSettings.sharpness = std::clamp(std::strtof(val.c_str(), nullptr), 0.0f, 1.0f);
        else if (key == "instanceddrawdist") outSettings.instancedDrawDist = std::clamp(std::strtof(val.c_str(), nullptr), 500.0f, 6000.0f);
        else if (key == "mastervolume") outSettings.masterVolume = std::clamp(std::strtof(val.c_str(), nullptr), 0.0f, 1.5f);
        else if (key == "mountain") outSettings.mountainId = toLower(val);
    }

    RFE_LOG("Config", "Loaded settings from '%s' (preset=%s, mountain=%s, fullscreen=%d)",
            iniPath.c_str(), presetName(outSettings.preset), outSettings.mountainId.c_str(), outSettings.fullscreen ? 1 : 0);
    return true;
}

bool Config::saveSettings(const std::string& iniPath, const EngineSettings& s) {
    std::ofstream f(iniPath, std::ios::trunc);
    if (!f) return false;

    f << "# RFE (Rocolly Foxy Engine) Settings v0.8.8\n"
      << "[Display]\n"
      << "fullscreen = " << (s.fullscreen ? "true" : "false") << "\n"
      << "uiScale = " << s.uiScale << "\n\n"
      << "[Graphics]\n"
      << "preset = " << presetName(s.preset) << "\n"
      << "cloudsEnabled = " << (s.cloudsEnabled ? "true" : "false") << "\n"
      << "exposureBias = " << s.exposureBias << "\n"
      << "bloomIntensity = " << s.bloomIntensity << "\n"
      << "sharpness = " << s.sharpness << "\n"
      << "instancedDrawDist = " << s.instancedDrawDist << "\n\n"
      << "[Audio]\n"
      << "masterVolume = " << s.masterVolume << "\n\n"
      << "[World]\n"
      << "mountain = " << s.mountainId << "\n";

    bool ok = f.good();
    if (ok) {
        RFE_LOG("Config", "Saved settings to '%s' (preset=%s, mountain=%s)",
                iniPath.c_str(), presetName(s.preset), s.mountainId.c_str());
    }
    return ok;
}

bool Config::saveExpedition(const std::string& savePath, const ExpeditionSaveData& d) {
    std::ofstream f(savePath, std::ios::trunc);
    if (!f) return false;

    f << "# RFE Expedition Save File v0.8.8\n"
      << "[Expedition]\n"
      << "mountain = " << d.mountainId << "\n"
      << "posX = " << d.pos.x << "\n"
      << "posY = " << d.pos.y << "\n"
      << "posZ = " << d.pos.z << "\n"
      << "yaw = " << d.yaw << "\n"
      << "pitch = " << d.pitch << "\n"
      << "moveMode = " << d.moveMode << "\n"
      << "oxygen = " << d.oxygen << "\n"
      << "bodyTempC = " << d.bodyTempC << "\n"
      << "stamina = " << d.stamina << "\n"
      << "o2Bottles = " << d.o2Bottles << "\n"
      << "teaThermos = " << d.teaThermos << "\n"
      << "flareCount = " << d.flareCount << "\n"
      << "acclimatizationM = " << d.acclimatizationM << "\n"
      << "amsSeverity = " << d.amsSeverity << "\n"
      << "solarHour = " << d.solarHour << "\n"
      << "weatherType = " << d.weatherType << "\n"
      << "headlampOn = " << (d.headlampOn ? "true" : "false") << "\n"
      << "radioBeaconOn = " << (d.radioBeaconOn ? "true" : "false") << "\n"
      << "flagCount = " << d.flags.size() << "\n";
    for (size_t i = 0; i < d.flags.size(); ++i) {
        f << "flag" << i << " = " << d.flags[i].x << "," << d.flags[i].y << "," << d.flags[i].z << "\n";
    }
    bool ok = f.good();
    if (ok) {
        RFE_LOG("Save", "Saved expedition to '%s' (mountain=%s, alt=%.1fm, flags=%zu)",
                savePath.c_str(), d.mountainId.c_str(), d.pos.y, d.flags.size());
    }
    return ok;
}

bool Config::loadExpedition(const std::string& savePath, ExpeditionSaveData& outSave) {
    std::ifstream f(savePath);
    if (!f) return false;

    outSave = {};
    std::string line;
    while (std::getline(f, line)) {
        std::string t = trim(line);
        if (t.empty() || t[0] == '#' || t[0] == ';' || t[0] == '[') continue;
        size_t eq = t.find('=');
        if (eq == std::string::npos) continue;
        std::string key = toLower(trim(t.substr(0, eq)));
        std::string val = trim(t.substr(eq + 1));

        if (key == "mountain") outSave.mountainId = toLower(val);
        else if (key == "posx") outSave.pos.x = std::strtof(val.c_str(), nullptr);
        else if (key == "posy") outSave.pos.y = std::strtof(val.c_str(), nullptr);
        else if (key == "posz") outSave.pos.z = std::strtof(val.c_str(), nullptr);
        else if (key == "yaw") outSave.yaw = std::strtod(val.c_str(), nullptr);
        else if (key == "pitch") outSave.pitch = std::strtod(val.c_str(), nullptr);
        else if (key == "movemode") outSave.moveMode = std::atoi(val.c_str());
        else if (key == "oxygen") outSave.oxygen = std::clamp(std::strtof(val.c_str(), nullptr), 0.0f, 100.0f);
        else if (key == "bodytempc") outSave.bodyTempC = std::clamp(std::strtof(val.c_str(), nullptr), 30.0f, 38.0f);
        else if (key == "stamina") outSave.stamina = std::clamp(std::strtof(val.c_str(), nullptr), 0.0f, 100.0f);
        else if (key == "o2bottles") outSave.o2Bottles = std::clamp(std::atoi(val.c_str()), 0, 20);
        else if (key == "teathermos") outSave.teaThermos = std::clamp(std::atoi(val.c_str()), 0, 20);
        else if (key == "flarecount") outSave.flareCount = std::clamp(std::atoi(val.c_str()), 0, 20);
        else if (key == "acclimatizationm") outSave.acclimatizationM = std::strtof(val.c_str(), nullptr);
        else if (key == "amsseverity") outSave.amsSeverity = std::clamp(std::strtof(val.c_str(), nullptr), 0.0f, 1.0f);
        else if (key == "solarhour") outSave.solarHour = std::strtod(val.c_str(), nullptr);
        else if (key == "weathertype") outSave.weatherType = std::clamp(std::atoi(val.c_str()), 0, 6);
        else if (key == "headlampon") outSave.headlampOn = parseBool(val, false);
        else if (key == "radiobeaconon") outSave.radioBeaconOn = parseBool(val, false);
        else if (key.rfind("flag", 0) == 0 && key != "flagcount") {
            float fx = 0.0f, fy = 0.0f, fz = 0.0f;
            if (std::sscanf(val.c_str(), "%f,%f,%f", &fx, &fy, &fz) == 3) {
                outSave.flags.emplace_back(fx, fy, fz);
            }
        }
    }

    RFE_LOG("Save", "Loaded expedition from '%s' (mountain=%s, alt=%.1fm, flags=%zu)",
            savePath.c_str(), outSave.mountainId.c_str(), outSave.pos.y, outSave.flags.size());
    return true;
}

} // namespace rfe
