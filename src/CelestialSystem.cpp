#include "rfe/CelestialSystem.hpp"
#include <cmath>
#include <algorithm>

namespace rfe {
namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kDeg2Rad = kPi / 180.0;

glm::dvec3 equatorialToWorld(double raHours, double decDeg, double lstHours, double latDeg) {
    double haRad = (lstHours - raHours) * 15.0 * kDeg2Rad;
    double decRad = decDeg * kDeg2Rad;
    double latRad = latDeg * kDeg2Rad;

    double sinAlt = std::sin(decRad) * std::sin(latRad) + std::cos(decRad) * std::cos(latRad) * std::cos(haRad);
    double alt = std::asin(std::clamp(sinAlt, -1.0, 1.0));
    double cosAlt = std::cos(alt);

    double sinAz = -std::cos(decRad) * std::sin(haRad) / std::max(cosAlt, 1e-9);
    double cosAz = (std::sin(decRad) - std::sin(latRad) * sinAlt) / std::max(std::cos(latRad) * cosAlt, 1e-9);

    return glm::normalize(glm::dvec3(
        cosAlt * sinAz,
        sinAlt,
        -cosAlt * cosAz
    ));
}
} // namespace

CelestialState CelestialSystem::compute(double localSolarHour, double latDeg, double lonDeg, int dayOfYear) {
    CelestialState s;

    double hr = std::fmod(localSolarHour, 24.0);
    if (hr < 0.0) hr += 24.0;

    double sunDeclDeg = -23.44 * std::cos(2.0 * kPi * (static_cast<double>(dayOfYear) + 10.0) / 365.0);
    double sunRaHours = std::fmod((static_cast<double>(dayOfYear) - 80.0) * (24.0 / 365.25) + 24.0, 24.0);
    s.lstHours = std::fmod(sunRaHours + (hr - 12.0) + 24.0, 24.0);

    s.sunDir = equatorialToWorld(sunRaHours, sunDeclDeg, s.lstHours, latDeg);

    double moonRaHours = std::fmod(sunRaHours + 11.4, 24.0);
    double moonDeclDeg = 16.5;
    s.moonDir = equatorialToWorld(moonRaHours, moonDeclDeg, s.lstHours, latDeg);

    glm::dvec3 eqX = equatorialToWorld(0.0, 0.0, s.lstHours, latDeg);
    glm::dvec3 eqY = equatorialToWorld(6.0, 0.0, s.lstHours, latDeg);
    glm::dvec3 eqZ = equatorialToWorld(0.0, 90.0, s.lstHours, latDeg);
    s.worldToEquatorial = glm::dmat4(
        eqX.x, eqY.x, eqZ.x, 0.0,
        eqX.y, eqY.y, eqZ.y, 0.0,
        eqX.z, eqY.z, eqZ.z, 0.0,
        0.0,   0.0,   0.0,   1.0
    );

    struct PlanetDef { const char* name; double raH; double decDeg; float magScale; glm::vec3 col; };
    const PlanetDef planets[8] = {
        {"VENUS",    std::fmod(sunRaHours + 2.6, 24.0), -18.5, 1.35f, {1.00f, 0.96f, 0.86f}},
        {"MARS",     6.85,  23.2, 1.15f, {1.00f, 0.52f, 0.34f}},
        {"JUPITER",  4.95,  21.8, 1.30f, {0.98f, 0.90f, 0.76f}},
        {"SATURN",  23.15,  -7.2, 1.05f, {0.95f, 0.86f, 0.65f}},
        {"CERES",    9.42,  21.5, 0.75f, {0.72f, 0.72f, 0.74f}},
        {"PLUTO",   20.38, -22.8, 0.65f, {0.86f, 0.76f, 0.68f}},
        {"ERIS",     1.72,  -1.2, 0.60f, {0.92f, 0.94f, 0.98f}},
        {"MAKEMAKE",13.18,  25.4, 0.62f, {0.88f, 0.62f, 0.48f}}
    };
    for (int i = 0; i < 8; ++i) {
        glm::dvec3 pDir = equatorialToWorld(planets[i].raH, planets[i].decDeg, s.lstHours, latDeg);
        s.planetDirs[i] = glm::vec4(static_cast<float>(pDir.x), static_cast<float>(pDir.y), static_cast<float>(pDir.z), planets[i].magScale);
        s.planetColors[i] = glm::vec4(planets[i].col, 1.0f);
        double altDeg = glm::degrees(std::asin(std::clamp(pDir.y, -1.0, 1.0)));
        s.namedBodies.push_back({planets[i].name, pDir, glm::vec4(planets[i].col, 1.0f), altDeg, true});
    }

    {
        double altDeg = glm::degrees(std::asin(std::clamp(s.moonDir.y, -1.0, 1.0)));
        s.namedBodies.push_back({"MOON", s.moonDir, {0.82f, 0.88f, 1.0f, 1.0f}, altDeg, true});
    }

    struct StarDef { const char* name; double raH; double decDeg; glm::vec3 col; };
    const StarDef stars[] = {
        {"POLARIS",    2.530,  89.264, {1.00f, 0.96f, 0.85f}},
        {"SIRIUS",     6.752, -16.716, {0.78f, 0.90f, 1.00f}},
        {"BETELGEUSE", 5.919,   7.407, {1.00f, 0.65f, 0.42f}},
        {"RIGEL",      5.242,  -8.202, {0.72f, 0.86f, 1.00f}},
        {"VEGA",      18.615,  38.784, {0.82f, 0.92f, 1.00f}},
        {"ALDEBARAN",  4.598,  16.509, {1.00f, 0.74f, 0.48f}},
        {"CAPELLA",    5.278,  45.998, {1.00f, 0.92f, 0.72f}},
        {"PROCYON",    7.655,   5.225, {0.96f, 0.96f, 1.00f}},
        {"ARCTURUS",  14.261,  19.182, {1.00f, 0.76f, 0.46f}},
        {"ALTAIR",    19.846,   8.868, {0.88f, 0.94f, 1.00f}},
        {"ANTARES",   16.490, -26.432, {1.00f, 0.52f, 0.36f}},
        {"SPICA",     13.420, -11.161, {0.76f, 0.88f, 1.00f}}
    };
    for (const auto& st : stars) {
        glm::dvec3 sDir = equatorialToWorld(st.raH, st.decDeg, s.lstHours, latDeg);
        double altDeg = glm::degrees(std::asin(std::clamp(sDir.y, -1.0, 1.0)));
        s.namedBodies.push_back({st.name, sDir, glm::vec4(st.col, 0.9f), altDeg, false});
    }

    float sunElev = static_cast<float>(s.sunDir.y);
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

    glm::vec3 noonSun{1.38f, 1.34f, 1.26f};
    glm::vec3 alpenglowSun{1.55f, 0.64f, 0.34f};
    s.sunColor = glm::mix(alpenglowSun, noonSun, std::clamp(sunElev / 0.35f, 0.0f, 1.0f)) * std::clamp((sunElev + 0.04f) / 0.14f, 0.0f, 1.0f);

    float moonVis = std::clamp((static_cast<float>(s.moonDir.y) + 0.05f) / 0.20f, 0.0f, 1.0f);
    s.moonColor = glm::vec3(0.22f, 0.30f, 0.46f) * moonVis;

    if (sunElev > -0.02f) {
        s.activeLightDir = s.sunDir;
        s.activeLightColor = s.sunColor;
    } else {
        s.activeLightDir = s.moonDir;
        s.activeLightColor = s.moonColor;
    }

    // Stars only emerge once Sun drops below -1 deg (true astronomical/nautical twilight)
    s.starVisibility = std::clamp((-s.sunDir.y - 0.015) / 0.16, 0.0, 1.0);
    return s;
}

} // namespace rfe
