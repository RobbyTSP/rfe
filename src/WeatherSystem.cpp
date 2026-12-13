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
    pendingThunder_ = true;
    strikeSeed_ = std::fmod(strikeSeed_ * 1.6180339f + 0.37f, 100.0f);
    float az = strikeSeed_ * 6.283185f;
    strikeDir_ = glm::normalize(glm::vec3(std::cos(az) * 0.92f, 0.26f, std::sin(az) * 0.92f));
}

WeatherState WeatherSystem::update(float dt, float totalTime, float altitudeM, const glm::vec3& worldPos) {
    float stepDt = (!std::isfinite(dt) || dt <= 0.0f) ? 0.0f : std::min(dt, 0.25f);
    float basePrecip = 0.0f, tWind = 6.0f, tFog = 0.0f, tOvercast = 0.0f;
    float cloudMode = 0.0f;
    const char* wName = "CLEAR";

    switch (targetType_) {
        case WeatherType::Clear:
            wName = "CLEAR"; tWind = 6.0f; cloudMode = 0.0f; break;
        case WeatherType::Rain:
            wName = "RAIN"; basePrecip = 1.0f; tWind = 14.0f; tFog = 0.28f; tOvercast = 0.72f; cloudMode = 1.0f; break;
        case WeatherType::Sleet:
            wName = "SLEET"; basePrecip = 1.10f; tWind = 18.0f; tFog = 0.42f; tOvercast = 0.80f; cloudMode = 1.0f; break;
        case WeatherType::Snowfall:
            wName = "SNOWFALL"; basePrecip = 0.90f; tWind = 10.0f; tFog = 0.35f; tOvercast = 0.65f; cloudMode = 1.0f; break;
        case WeatherType::Snowstorm:
            wName = "SNOWSTORM"; basePrecip = 1.30f; tWind = 28.0f; tFog = 0.65f; tOvercast = 0.88f; cloudMode = 2.0f; break;
        case WeatherType::Blizzard:
            wName = "BLIZZARD"; basePrecip = 1.75f; tWind = 48.0f; tFog = 0.92f; tOvercast = 0.96f; cloudMode = 2.0f; break;
        case WeatherType::Thunderstorm:
            wName = "THUNDERSTORM"; basePrecip = 1.45f; tWind = 32.0f; tFog = 0.55f; tOvercast = 0.94f; cloudMode = 2.0f; break;
        default: break;
    }

    // RFE 0.6.2: Travelling Himalayan mesoscale weather front sweeping along the jetstream across the massif
    float frontWave = std::sin((worldPos.x * 0.88f + worldPos.z * 0.47f) * 0.00018f - totalTime * 0.0045f);
    float frontIntensity = std::clamp(0.5f + 0.5f * frontWave, 0.0f, 1.0f);
    float frontMod = (targetType_ == WeatherType::Clear)
        ? 1.0f
        : (0.72f + 0.48f * frontIntensity); // Front passage surges wind, clouds & precip naturally!

    // RFE 0.6.2: True altitude-stratified Himalayan precipitation bands:
    //   <5000m : Valley Rain
    //   5000-5450m : Sleet (Schneeregen)
    //   5450-6500m : Dry Powder Snow
    //   >6500m : High-Altitude Jetstream Ice Storm
    float altRainFrac = 0.0f;
    float altSnowFrac = 0.0f;
    float sleetMix = 0.0f;
    float iceStorm = std::clamp((altitudeM - 6500.0f) / 1400.0f, 0.0f, 1.0f);
    const char* zoneName = "CLEAR";

    if (basePrecip > 0.01f) {
        if (targetType_ == WeatherType::Rain) {
            // Explicit Rain preset stays mostly rain up to Base Camp, transitioning above 5100m
            altSnowFrac = std::clamp((altitudeM - 5050.0f) / 550.0f, 0.0f, 1.0f);
            altRainFrac = 1.0f - altSnowFrac;
        } else if (targetType_ == WeatherType::Sleet) {
            altRainFrac = std::clamp(1.0f - (altitudeM - 4900.0f) / 700.0f, 0.15f, 0.85f);
            altSnowFrac = std::clamp((altitudeM - 4800.0f) / 600.0f, 0.25f, 1.0f);
        } else {
            // Physical Himalayan freezing level (~5000m -> 5450m)
            altSnowFrac = std::clamp((altitudeM - 4950.0f) / 500.0f, 0.0f, 1.0f);
            altRainFrac = 1.0f - altSnowFrac;
        }
        sleetMix = std::clamp(4.0f * altRainFrac * altSnowFrac, 0.0f, 1.0f);
        if (altitudeM < 5000.0f && altRainFrac > 0.7f) zoneName = "VALLEY RAIN";
        else if (sleetMix > 0.35f) zoneName = "SLEET";
        else if (altitudeM > 6500.0f) zoneName = "ICE STORM";
        else zoneName = "POWDER SNOW";
    } else if (altitudeM > 6500.0f) {
        zoneName = "JETSTREAM";
    }

    float tRain = basePrecip * altRainFrac * frontMod;
    float tSnow = basePrecip * altSnowFrac * frontMod * (1.0f + iceStorm * 0.28f);
    tWind = tWind * frontMod * (1.0f + iceStorm * 0.38f);
    tFog  = std::clamp(tFog * frontMod + iceStorm * (basePrecip > 0.1f ? 0.18f : 0.0f), 0.0f, 0.98f);
    tOvercast = std::clamp(tOvercast * (0.85f + 0.18f * frontIntensity), 0.0f, 0.98f);

    // Realistic meteorological transition (~10-15s gradual buildup instead of instant snap)
    float blend = 1.0f - std::exp(-0.24f * stepDt);
    rain_     += (tRain - rain_) * blend;
    snow_     += (tSnow - snow_) * blend;
    wind_     += (tWind - wind_) * blend;
    fog_      += (tFog - fog_) * blend;
    overcast_ += (tOvercast - overcast_) * blend;

    // Fresh lying snow accumulation (builds up in snow/blizzard, melts slowly in rain/clear)
    if (snow_ > 0.1f) {
        freshSnow_ = std::min(1.0f, freshSnow_ + snow_ * 0.025f * stepDt);
    } else {
        float meltRate = (rain_ > 0.2f) ? 0.020f : 0.004f;
        freshSnow_ = std::max(0.0f, freshSnow_ - meltRate * stepDt);
    }

    if (stepDt > 0.0f && (targetType_ == WeatherType::Thunderstorm || targetType_ == WeatherType::Blizzard)) {
        nextStrikeTimer_ -= stepDt;
        if (nextStrikeTimer_ <= 0.0f) {
            triggerLightning();
            float baseInt = (targetType_ == WeatherType::Thunderstorm) ? 3.2f : 9.0f;
            nextStrikeTimer_ = baseInt + std::fmod(totalTime * 3.71f, 4.5f);
        }
    }
    bool thunder = pendingThunder_;
    pendingThunder_ = false;

    // Double-flicker realistic lightning decay
    if (stepDt > 0.0f) {
        flash_ *= std::exp(-7.5f * stepDt);
        if (flash_ < 0.005f) flash_ = 0.0f;
    }

    // RFE 0.7.9: Multi-harmonic Himalayan Jetstream & Hurricane Gust Simulation
    float gWave1 = 0.5f + 0.5f * std::sin(totalTime * 0.52f + worldPos.x * 0.0014f);
    float gWave2 = 0.5f + 0.5f * std::sin(totalTime * 1.37f - worldPos.z * 0.0021f + 1.4f);
    float gWave3 = 0.5f + 0.5f * std::sin(totalTime * 3.10f + 0.7f);
    float gustEnv = std::pow(gWave1 * 0.55f + gWave2 * 0.30f + gWave3 * 0.15f, 2.2f);
    float altGustBoost = 1.0f + std::clamp((altitudeM - 5600.0f) / 3000.0f, 0.0f, 1.0f) * 0.65f;
    float gustMs = wind_ * gustEnv * (0.48f + 0.25f * frontIntensity) * altGustBoost;
    float totalWindMs = wind_ + gustMs;

    // Slight shifting jetstream azimuth (+X/+Z prevailing west-southwest Himalayan jetstream)
    float windAz = 0.49f + 0.26f * std::sin(totalTime * 0.21f) + 0.12f * std::sin(totalTime * 0.85f);
    float turbUp = (gWave3 - 0.5f) * totalWindMs * 0.08f * gustEnv;
    glm::vec3 windVec(std::cos(windAz) * totalWindMs, turbUp, std::sin(windAz) * totalWindMs);

    WeatherState st;
    st.type = targetType_;
    st.name = wName;
    st.rainIntensity = rain_;
    st.snowIntensity = snow_;
    st.windSpeedMs = totalWindMs;
    st.fogDensity = fog_;
    st.overcast = overcast_;
    st.freshSnow = freshSnow_;
    st.cloudMode = cloudMode;
    st.lightningFlash = flash_;
    st.lightningSeed = strikeSeed_;
    st.lightningDir = strikeDir_;
    st.thunderTriggered = thunder;
    st.frontIntensity = frontIntensity;
    st.sleetMix = sleetMix;
    st.iceStormFactor = iceStorm;
    st.precipZoneName = zoneName;
    st.windGustMs = gustMs;
    st.gustFactor = std::clamp(gustEnv, 0.0f, 1.0f);
    st.windVec = windVec;
    return st;
}

} // namespace rfe
