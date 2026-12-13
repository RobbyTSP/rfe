#include "rfe/Config.hpp"
#include "rfe/Logger.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <utility>
#include <vector>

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

std::string cleanValue(const std::string& raw) {
    std::string s = trim(raw);
    char quote = '\0';
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (quote != '\0') {
            if (c == quote) quote = '\0';
        } else {
            if (c == '"' || c == '\'') {
                quote = c;
            } else if (c == '#' || c == ';') {
                s.resize(i);
                break;
            }
        }
    }
    s = trim(s);
    if (s.size() >= 2 && ((s.front() == '"' && s.back() == '"') || (s.front() == '\'' && s.back() == '\''))) {
        s = s.substr(1, s.size() - 2);
    }
    return s;
}

bool parseFiniteFloat(const std::string& s, float& out) {
    if (s.empty()) return false;
    errno = 0;
    char* endptr = nullptr;
    const char* str = s.c_str();
    float v = std::strtof(str, &endptr);
    if (endptr == str || *endptr != '\0' || errno == ERANGE || !std::isfinite(v)) {
        return false;
    }
    out = v;
    return true;
}

bool parseFiniteDouble(const std::string& s, double& out) {
    if (s.empty()) return false;
    errno = 0;
    char* endptr = nullptr;
    const char* str = s.c_str();
    double v = std::strtod(str, &endptr);
    if (endptr == str || *endptr != '\0' || errno == ERANGE || !std::isfinite(v)) {
        return false;
    }
    out = v;
    return true;
}

bool parseInt(const std::string& s, int& out) {
    if (s.empty()) return false;
    errno = 0;
    char* endptr = nullptr;
    const char* str = s.c_str();
    long v = std::strtol(str, &endptr, 10);
    if (endptr == str || *endptr != '\0' || errno == ERANGE || v < INT_MIN || v > INT_MAX) {
        return false;
    }
    out = static_cast<int>(v);
    return true;
}

} // namespace

const char* Config::presetName(GraphicsPreset p) {
    switch (p) {
        case GraphicsPreset::Low:    return "Low";
        case GraphicsPreset::Medium: return "Medium";
        case GraphicsPreset::High:   return "High";
        case GraphicsPreset::Ultra:    return "Ultra";
        case GraphicsPreset::UltraMax: return "UltraMax";
    }
    return "High";
}

GraphicsPreset Config::parsePreset(const std::string& s) {
    std::string l = toLower(trim(s));
    if (l == "low" || l == "0") return GraphicsPreset::Low;
    if (l == "medium" || l == "med" || l == "1") return GraphicsPreset::Medium;
    if (l == "ultra" || l == "3") return GraphicsPreset::Ultra;
    if (l == "ultramax" || l == "ultra_max" || l == "u-max" || l == "4") return GraphicsPreset::UltraMax;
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
        case GraphicsPreset::UltraMax:
            settings.cloudsEnabled = true;
            settings.bloomIntensity = 0.48f;
            settings.sharpness = 0.64f;
            settings.instancedDrawDist = 6500.0f;
            break;
    }
}

bool Config::loadSettings(const std::string& iniPath, EngineSettings& outSettings) {
    std::ifstream f(iniPath);
    if (!f) return false;

    std::vector<std::pair<std::string, std::string>> entries;
    std::string line;
    while (std::getline(f, line)) {
        std::string t = trim(line);
        if (t.empty() || t[0] == '#' || t[0] == ';' || t[0] == '[') continue;
        size_t eq = t.find('=');
        if (eq == std::string::npos) continue;
        std::string key = toLower(trim(t.substr(0, eq)));
        std::string val = cleanValue(t.substr(eq + 1));
        entries.emplace_back(std::move(key), std::move(val));
    }

    // First pass: apply preset so explicit per-key overrides are never clobbered
    for (const auto& [key, val] : entries) {
        if (key == "preset") {
            applyPreset(outSettings, parsePreset(val));
        }
    }

    // Second pass: apply all other keys with strict finite/numeric validation
    for (const auto& [key, val] : entries) {
        if (key == "preset") continue;
        float fv = 0.0f;
        if (key == "fullscreen") outSettings.fullscreen = parseBool(val, outSettings.fullscreen);
        else if (key == "uiscale") { if (parseFiniteFloat(val, fv)) outSettings.uiScale = std::clamp(fv, 0.0f, 2.5f); }
        else if (key == "cloudsenabled") outSettings.cloudsEnabled = parseBool(val, outSettings.cloudsEnabled);
        else if (key == "exposurebias") { if (parseFiniteFloat(val, fv)) outSettings.exposureBias = std::clamp(fv, 0.5f, 2.0f); }
        else if (key == "bloomintensity") { if (parseFiniteFloat(val, fv)) outSettings.bloomIntensity = std::clamp(fv, 0.0f, 1.0f); }
        else if (key == "sharpness") { if (parseFiniteFloat(val, fv)) outSettings.sharpness = std::clamp(fv, 0.0f, 1.0f); }
        else if (key == "instanceddrawdist") { if (parseFiniteFloat(val, fv)) outSettings.instancedDrawDist = std::clamp(fv, 500.0f, 6000.0f); }
        else if (key == "mastervolume") { if (parseFiniteFloat(val, fv)) outSettings.masterVolume = std::clamp(fv, 0.0f, 1.5f); }
        else if (key == "mountain" && !val.empty()) outSettings.mountainId = toLower(val);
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
        std::string val = cleanValue(t.substr(eq + 1));

        float fv = 0.0f;
        double dv = 0.0;
        int iv = 0;

        if (key == "mountain" && !val.empty()) outSave.mountainId = toLower(val);
        else if (key == "posx") { if (parseFiniteFloat(val, fv)) outSave.pos.x = fv; }
        else if (key == "posy") { if (parseFiniteFloat(val, fv)) outSave.pos.y = fv; }
        else if (key == "posz") { if (parseFiniteFloat(val, fv)) outSave.pos.z = fv; }
        else if (key == "yaw") { if (parseFiniteDouble(val, dv)) outSave.yaw = dv; }
        else if (key == "pitch") { if (parseFiniteDouble(val, dv)) outSave.pitch = dv; }
        else if (key == "movemode") { if (parseInt(val, iv)) outSave.moveMode = iv; }
        else if (key == "oxygen") { if (parseFiniteFloat(val, fv)) outSave.oxygen = std::clamp(fv, 0.0f, 100.0f); }
        else if (key == "bodytempc") { if (parseFiniteFloat(val, fv)) outSave.bodyTempC = std::clamp(fv, 30.0f, 38.0f); }
        else if (key == "stamina") { if (parseFiniteFloat(val, fv)) outSave.stamina = std::clamp(fv, 0.0f, 100.0f); }
        else if (key == "o2bottles") { if (parseInt(val, iv)) outSave.o2Bottles = std::clamp(iv, 0, 20); }
        else if (key == "teathermos") { if (parseInt(val, iv)) outSave.teaThermos = std::clamp(iv, 0, 20); }
        else if (key == "flarecount") { if (parseInt(val, iv)) outSave.flareCount = std::clamp(iv, 0, 20); }
        else if (key == "acclimatizationm") { if (parseFiniteFloat(val, fv)) outSave.acclimatizationM = fv; }
        else if (key == "amsseverity") { if (parseFiniteFloat(val, fv)) outSave.amsSeverity = std::clamp(fv, 0.0f, 1.0f); }
        else if (key == "solarhour") { if (parseFiniteDouble(val, dv)) outSave.solarHour = dv; }
        else if (key == "weathertype") { if (parseInt(val, iv)) outSave.weatherType = std::clamp(iv, 0, 6); }
        else if (key == "headlampon") outSave.headlampOn = parseBool(val, outSave.headlampOn);
        else if (key == "radiobeaconon") outSave.radioBeaconOn = parseBool(val, outSave.radioBeaconOn);
        else if (key.rfind("flag", 0) == 0 && key != "flagcount") {
            size_t c1 = val.find(',');
            size_t c2 = (c1 != std::string::npos) ? val.find(',', c1 + 1) : std::string::npos;
            float fx = 0.0f, fy = 0.0f, fz = 0.0f;
            if (c1 != std::string::npos && c2 != std::string::npos &&
                parseFiniteFloat(trim(val.substr(0, c1)), fx) &&
                parseFiniteFloat(trim(val.substr(c1 + 1, c2 - c1 - 1)), fy) &&
                parseFiniteFloat(trim(val.substr(c2 + 1)), fz)) {
                outSave.flags.emplace_back(fx, fy, fz);
            }
        }
    }

    RFE_LOG("Save", "Loaded expedition from '%s' (mountain=%s, alt=%.1fm, flags=%zu)",
            savePath.c_str(), outSave.mountainId.c_str(), outSave.pos.y, outSave.flags.size());
    return true;
}

} // namespace rfe
