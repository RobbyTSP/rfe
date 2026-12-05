#include "rfe/WeatherSystem.hpp"
#include <algorithm>
#include <cmath>

namespace rfe {

void WeatherSystem::setWeather(WeatherType type) {
    targetType_ = type;
    if (type == WeatherType::Thunderstorm) {
        nextStrikeTimer_ = 1.2f;
    }
}

void WeatherSystem::cycleNext() {
    int next = (static_cast<int>(targetType_) + 1) % static_cast<int>(WeatherType::Count);
    setWeather(static_cast<WeatherType>(next));
}

void WeatherSystem::triggerLightning() {
    flash_ = 1.0f;
    strikeSeed_ = std::fmod(strikeSeed_ * 1.6180339f + 0.37f, 100.0f);
    float az = strikeSeed_ * 6.283185f;
    strikeDir_ = glm::normalize(glm::vec3(std::cos(az) * 0.92f, 0.26f, std::sin(az) * 0.92f));
}

WeatherState WeatherSystem::update(float dt, float totalTime, float altitudeM) {
    float tRain = 0.0f, tSnow = 0.0f, tWind = 6.0f, tFog = 0.0f, tOvercast = 0.0f;
    float cloudMode = 0.0f;
    const char* wName = "CLEAR";

    switch (targetType_) {
        case WeatherType::Clear:
            wName = "CLEAR"; tWind = 6.0f; cloudMode = 0.0f; break;
        case WeatherType::Rain:
            wName = "RAIN"; tRain = 1.0f; tWind = 14.0f; tFog = 0.28f; tOvercast = 0.72f; cloudMode = 1.0f; break;
        case WeatherType::Sleet:
            wName = "RAIN+SNOW"; tRain = 0.65f; tSnow = 0.75f; tWind = 18.0f; tFog = 0.42f; tOvercast = 0.80f; cloudMode = 1.0f; break;
        case WeatherType::Snowfall:
            wName = "SNOWFALL"; tSnow = 0.85f; tWind = 10.0f; tFog = 0.35f; tOvercast = 0.65f; cloudMode = 1.0f; break;
        case WeatherType::Snowstorm:
            wName = "SNOWSTORM"; tSnow = 1.25f; tWind = 28.0f; tFog = 0.65f; tOvercast = 0.88f; cloudMode = 2.0f; break;
        case WeatherType::Blizzard:
            wName = "BLIZZARD"; tSnow = 1.75f; tWind = 48.0f; tFog = 0.92f; tOvercast = 0.96f; cloudMode = 2.0f; break;
        case WeatherType::Thunderstorm:
            wName = "THUNDERSTORM"; tRain = 1.35f; tSnow = (altitudeM > 6200.0f ? 0.45f : 0.0f);
            tWind = 32.0f; tFog = 0.55f; tOvercast = 0.94f; cloudMode = 2.0f; break;
        default: break;
    }

    // Realistic meteorological transition (~12-18s gradual buildup instead of instant snap)
    float blend = 1.0f - std::exp(-0.22f * dt);
    rain_     += (tRain - rain_) * blend;
    snow_     += (tSnow - snow_) * blend;
    wind_     += (tWind - wind_) * blend;
    fog_      += (tFog - fog_) * blend;
    overcast_ += (tOvercast - overcast_) * blend;

    // Fresh lying snow accumulation (builds up in snow/blizzard, melts slowly in rain/clear)
    if (snow_ > 0.1f) {
        freshSnow_ = std::min(1.0f, freshSnow_ + snow_ * 0.025f * dt);
    } else {
        float meltRate = (rain_ > 0.2f) ? 0.020f : 0.004f;
        freshSnow_ = std::max(0.0f, freshSnow_ - meltRate * dt);
    }

    bool thunder = false;
    if (targetType_ == WeatherType::Thunderstorm || targetType_ == WeatherType::Blizzard) {
        nextStrikeTimer_ -= dt;
        if (nextStrikeTimer_ <= 0.0f) {
            triggerLightning();
            thunder = true;
            float baseInt = (targetType_ == WeatherType::Thunderstorm) ? 3.2f : 9.0f;
            nextStrikeTimer_ = baseInt + std::fmod(totalTime * 3.71f, 4.5f);
        }
    }

    // Double-flicker realistic lightning decay
    flash_ *= std::exp(-7.5f * dt);
    if (flash_ < 0.005f) flash_ = 0.0f;

    WeatherState st;
    st.type = targetType_;
    st.name = wName;
    st.rainIntensity = rain_;
    st.snowIntensity = snow_;
    st.windSpeedMs = wind_;
    st.fogDensity = fog_;
    st.overcast = overcast_;
    st.freshSnow = freshSnow_;
    st.cloudMode = cloudMode;
    st.lightningFlash = flash_;
    st.lightningSeed = strikeSeed_;
    st.lightningDir = strikeDir_;
    st.thunderTriggered = thunder;
    return st;
}

} // namespace rfe
