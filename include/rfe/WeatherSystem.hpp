#pragma once
#include <glm/glm.hpp>

namespace rfe {

enum class WeatherType : int {
    Clear = 0,
    Rain = 1,
    Sleet = 2,      // Rain + Snow
    Snowfall = 3,
    Snowstorm = 4,
    Blizzard = 5,
    Thunderstorm = 6,
    Count = 7
};

struct WeatherState {
    WeatherType type = WeatherType::Clear;
    const char* name = "CLEAR";
    float rainIntensity = 0.0f;
    float snowIntensity = 0.0f;
    float windSpeedMs = 6.0f;
    float fogDensity = 0.0f;
    float overcast = 0.0f;
    float freshSnow = 0.0f; // 0..1 accumulated fresh snow on ground
    float cloudMode = 0.0f; // Maps to rfe_clouds weatherMode
    float lightningFlash = 0.0f;
    float lightningSeed = 0.0f;
    glm::vec3 lightningDir{0.4f, 0.35f, 0.85f};
    bool thunderTriggered = false;
    // RFE 0.6.2: Altitude-stratified precipitation, moving fronts & camera lens effects
    float frontIntensity = 0.0f;   // 0..1 travelling storm front density at player's world XZ
    float sleetMix = 0.0f;         // 0..1 freezing-line rain+snow mix (~5000-5450m)
    float iceStormFactor = 0.0f;   // 0..1 high-altitude jetstream ice storm (>6500m)
    const char* precipZoneName = "DRY";
    // RFE 0.7.9: Dynamic Hurricane Wind Gusts & 3D Wind Velocity Vector
    float windGustMs = 0.0f;       // Instantaneous gust surge above base wind (m/s)
    float gustFactor = 0.0f;       // 0..1 normalized gust intensity
    glm::vec3 windVec{5.0f, 0.0f, 2.7f}; // Instantaneous 3D wind vector (m/s)
};

class WeatherSystem {
public:
    void setWeather(WeatherType type);
    WeatherType type() const { return targetType_; }
    void cycleNext();
    void triggerLightning();

    WeatherState update(float dt, float totalTime, float altitudeM, const glm::vec3& worldPos = glm::vec3(0.0f));

private:
    WeatherType targetType_ = WeatherType::Clear;
    float rain_ = 0.0f;
    float snow_ = 0.0f;
    float wind_ = 6.0f;
    float fog_ = 0.0f;
    float overcast_ = 0.0f;
    float freshSnow_ = 0.0f;
    float flash_ = 0.0f;
    bool pendingThunder_ = false;
    float nextStrikeTimer_ = 4.0f;
    float strikeSeed_ = 1.0f;
    glm::vec3 strikeDir_{0.45f, 0.28f, 0.85f};
};

} // namespace rfe
