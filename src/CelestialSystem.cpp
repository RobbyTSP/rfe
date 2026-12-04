#include "rfe/CelestialSystem.hpp"
#include <cmath>
#include <algorithm>

namespace rfe {
namespace {
constexpr float kPi = 3.14159265358979323846f;
constexpr float kDeg2Rad = kPi / 180.0f;

// Convert J2000 Equatorial (RA in hours, Dec in degrees) to local Horizon world dir
// World coords: +X = East, +Y = Up, +Z = South (-Z = North)
glm::vec3 equatorialToWorld(float raHours, float decDeg, float lstHours, float latDeg) {
    float haRad = (lstHours - raHours) * 15.0f * kDeg2Rad;
    float decRad = decDeg * kDeg2Rad;
    float latRad = latDeg * kDeg2Rad;

    float sinAlt = std::sin(decRad) * std::sin(latRad) + std::cos(decRad) * std::cos(latRad) * std::cos(haRad);
    float alt = std::asin(std::clamp(sinAlt, -1.0f, 1.0f));
    float cosAlt = std::cos(alt);

    // Azimuth from North toward East
    float sinAz = -std::cos(decRad) * std::sin(haRad) / std::max(cosAlt, 1e-5f);
    float cosAz = (std::sin(decRad) - std::sin(latRad) * sinAlt) / std::max(std::cos(latRad) * cosAlt, 1e-5f);

    return glm::normalize(glm::vec3(
        cosAlt * sinAz,   // +X = East
        sinAlt,           // +Y = Up
        -cosAlt * cosAz   // -Z = North, +Z = South
    ));
}
} // namespace

CelestialState CelestialSystem::compute(float localSolarHour, float latDeg, float lonDeg, int dayOfYear) {
    CelestialState s;

    // Wrap hour into [0, 24)
    float hr = std::fmod(localSolarHour, 24.0f);
    if (hr < 0.0f) hr += 24.0f;

    // Solar declination for dayOfYear (Dec 4 = day 338 -> ~ -22.2 deg)
    float sunDeclDeg = -23.44f * std::cos(2.0f * kPi * (static_cast<float>(dayOfYear) + 10.0f) / 365.0f);
    // Approximate Sun RA from dayOfYear (Vernal Equinox ~ day 80 -> RA 0h)
    float sunRaHours = std::fmod((static_cast<float>(dayOfYear) - 80.0f) * (24.0f / 365.25f) + 24.0f, 24.0f);

    // Local Sidereal Time (hours): at solar noon (12h), LST ~= sunRaHours
    s.lstHours = std::fmod(sunRaHours + (hr - 12.0f) + 24.0f, 24.0f);

    // Sun direction
    s.sunDir = equatorialToWorld(sunRaHours, sunDeclDeg, s.lstHours, latDeg);

    // Moon (~12.5h ahead of Sun in RA for a bright waxing/full-ish Himalayan night, Dec +16.5 deg)
    float moonRaHours = std::fmod(sunRaHours + 11.4f, 24.0f);
    float moonDeclDeg = 16.5f;
    s.moonDir = equatorialToWorld(moonRaHours, moonDeclDeg, s.lstHours, latDeg);

    // Build exact world -> J2000 Equatorial orthonormal basis matrix
    // Basis vectors in world space for Equatorial axes:
    // Eq X (RA=0h, Dec=0), Eq Y (RA=6h, Dec=0), Eq Z (North Celestial Pole Dec=+90)
    glm::vec3 eqX = equatorialToWorld(0.0f, 0.0f, s.lstHours, latDeg);
    glm::vec3 eqY = equatorialToWorld(6.0f, 0.0f, s.lstHours, latDeg);
    glm::vec3 eqZ = equatorialToWorld(0.0f, 90.0f, s.lstHours, latDeg);
    // Row-major / column-major: transform worldDir -> (dot(d, eqX), dot(d, eqY), dot(d, eqZ))
    s.worldToEquatorial = glm::mat4(
        eqX.x, eqY.x, eqZ.x, 0.0f,
        eqX.y, eqY.y, eqZ.y, 0.0f,
        eqX.z, eqY.z, eqZ.z, 0.0f,
        0.0f,  0.0f,  0.0f,  1.0f
    );

    // Real Planets (J2000-style ecliptic positions for early December sky)
    struct PlanetDef { const char* name; float raH; float decDeg; float magScale; glm::vec3 col; };
    const PlanetDef planets[4] = {
        {"VENUS",   std::fmod(sunRaHours + 2.6f, 24.0f), -18.5f, 1.35f, {1.00f, 0.96f, 0.86f}},
        {"MARS",    6.85f,  23.2f, 1.15f, {1.00f, 0.52f, 0.34f}},
        {"JUPITER", 4.95f,  21.8f, 1.30f, {0.98f, 0.90f, 0.76f}},
        {"SATURN",  23.15f, -7.2f, 1.00f, {0.95f, 0.86f, 0.65f}}
    };
    for (int i = 0; i < 4; ++i) {
        glm::vec3 pDir = equatorialToWorld(planets[i].raH, planets[i].decDeg, s.lstHours, latDeg);
        s.planetDirs[i] = glm::vec4(pDir, planets[i].magScale);
        s.planetColors[i] = glm::vec4(planets[i].col, 1.0f);
        float altDeg = glm::degrees(std::asin(std::clamp(pDir.y, -1.0f, 1.0f)));
        s.namedBodies.push_back({planets[i].name, pDir, glm::vec4(planets[i].col, 1.0f), altDeg, true});
    }

    // Moon named entry
    {
        float altDeg = glm::degrees(std::asin(std::clamp(s.moonDir.y, -1.0f, 1.0f)));
        s.namedBodies.push_back({"MOON", s.moonDir, {0.82f, 0.88f, 1.0f, 1.0f}, altDeg, true});
    }

    // Real J2000 Bright Stars
    struct StarDef { const char* name; float raH; float decDeg; glm::vec3 col; };
    const StarDef stars[] = {
        {"POLARIS",    2.530f,  89.264f, {1.00f, 0.96f, 0.85f}},
        {"SIRIUS",     6.752f, -16.716f, {0.78f, 0.90f, 1.00f}},
        {"BETELGEUSE", 5.919f,   7.407f, {1.00f, 0.65f, 0.42f}},
        {"RIGEL",      5.242f,  -8.202f, {0.72f, 0.86f, 1.00f}},
        {"VEGA",      18.615f,  38.784f, {0.82f, 0.92f, 1.00f}},
        {"ALDEBARAN",  4.598f,  16.509f, {1.00f, 0.74f, 0.48f}},
        {"CAPELLA",    5.278f,  45.998f, {1.00f, 0.92f, 0.72f}},
        {"PROCYON",    7.655f,   5.225f, {0.96f, 0.96f, 1.00f}},
        {"ARCTURUS",  14.261f,  19.182f, {1.00f, 0.76f, 0.46f}},
        {"ALTAIR",    19.846f,   8.868f, {0.88f, 0.94f, 1.00f}},
        {"ANTARES",   16.490f, -26.432f, {1.00f, 0.52f, 0.36f}},
        {"SPICA",     13.420f, -11.161f, {0.76f, 0.88f, 1.00f}}
    };
    for (const auto& st : stars) {
        glm::vec3 sDir = equatorialToWorld(st.raH, st.decDeg, s.lstHours, latDeg);
        float altDeg = glm::degrees(std::asin(std::clamp(sDir.y, -1.0f, 1.0f)));
        s.namedBodies.push_back({st.name, sDir, glm::vec4(st.col, 0.9f), altDeg, false});
    }

    // Atmospheric sky & lighting curves from Sun elevation
    float sunElev = s.sunDir.y;
    float dayFactor = std::clamp((sunElev + 0.08f) / 0.38f, 0.0f, 1.0f);
    float twilight = std::exp(-std::pow((sunElev - 0.02f) / 0.12f, 2.0f));

    glm::vec3 nightZenith{0.004f, 0.008f, 0.022f};
    glm::vec3 nightHorizon{0.012f, 0.020f, 0.045f};
    glm::vec3 dayZenith{0.04f, 0.11f, 0.34f};
    glm::vec3 dayHorizon{0.48f, 0.65f, 0.85f};
    glm::vec3 twiZenith{0.05f, 0.08f, 0.24f};
    glm::vec3 twiHorizon{0.68f, 0.38f, 0.28f};

    s.skyZenith = glm::mix(nightZenith, dayZenith, dayFactor);
    s.skyZenith = glm::mix(s.skyZenith, twiZenith, twilight * 0.65f);

    s.skyHorizon = glm::mix(nightHorizon, dayHorizon, dayFactor);
    s.skyHorizon = glm::mix(s.skyHorizon, twiHorizon, twilight * 0.80f);

    // Sun color warms dramatically at sunrise/sunset (Alpenglow)
    glm::vec3 noonSun{1.38f, 1.34f, 1.26f};
    glm::vec3 alpenglowSun{1.55f, 0.64f, 0.34f};
    s.sunColor = glm::mix(alpenglowSun, noonSun, std::clamp(sunElev / 0.35f, 0.0f, 1.0f)) * std::clamp((sunElev + 0.04f) / 0.14f, 0.0f, 1.0f);

    // Moonlight at night
    float moonVis = std::clamp((s.moonDir.y + 0.05f) / 0.20f, 0.0f, 1.0f);
    s.moonColor = glm::vec3(0.22f, 0.30f, 0.46f) * moonVis;

    if (sunElev > -0.02f) {
        s.activeLightDir = s.sunDir;
        s.activeLightColor = s.sunColor;
    } else {
        s.activeLightDir = s.moonDir;
        s.activeLightColor = s.moonColor;
    }

    s.starVisibility = std::clamp(1.0f - (sunElev + 0.06f) / 0.22f, 0.0f, 1.0f);
    return s;
}

} // namespace rfe
