#pragma once
#include <glm/glm.hpp>
#include <array>
#include <vector>
#include <string>

namespace rfe {

struct NamedCelestialBody {
    std::string name;
    glm::dvec3 worldDir;
    glm::vec4 color;
    double altDeg;
    bool isPlanet;
};

struct CelestialState {
    glm::dvec3 sunDir{0.0, 1.0, 0.0};
    glm::vec3 sunColor{1.3f, 1.3f, 1.2f};
    glm::dvec3 moonDir{0.0, -1.0, 0.0};
    glm::vec3 moonColor{0.18f, 0.24f, 0.36f};
    glm::dvec3 activeLightDir{0.0, 1.0, 0.0};
    glm::vec3 activeLightColor{1.3f, 1.3f, 1.2f};
    glm::vec3 skyZenith{0.04f, 0.11f, 0.34f};
    glm::vec3 skyHorizon{0.48f, 0.65f, 0.85f};
    glm::dmat4 worldToEquatorial{1.0};
    std::array<glm::vec4, 8> planetDirs{};
    std::array<glm::vec4, 8> planetColors{};
    std::vector<NamedCelestialBody> namedBodies;
    double starVisibility = 0.0;
    double lstHours = 0.0;
};

class CelestialSystem {
public:
    static CelestialState compute(double localSolarHour, double latDeg = 27.9881, double lonDeg = 86.9250, int dayOfYear = 338);
};

} // namespace rfe
