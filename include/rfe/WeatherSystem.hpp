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
};

class WeatherSystem {
public:
    void setWeather(WeatherType type);
    WeatherType type() const { return targetType_; }
    void cycleNext();
    void triggerLightning();

    WeatherState update(float dt, float totalTime, float altitudeM);

private:
    WeatherType targetType_ = WeatherType::Clear;
    float rain_ = 0.0f;
    float snow_ = 0.0f;
    float wind_ = 6.0f;
    float fog_ = 0.0f;
    float overcast_ = 0.0f;
    float freshSnow_ = 0.0f;
    float flash_ = 0.0f;
    float nextStrikeTimer_ = 4.0f;
    float strikeSeed_ = 1.0f;
    glm::vec3 strikeDir_{0.45f, 0.28f, 0.85f};
};

} // namespace rfe
