#pragma once
#include <glm/glm.hpp>
#include <array>
#include <vector>
#include <string>

namespace rfe {

struct NamedCelestialBody {
    std::string name;
    glm::vec3 worldDir;
    glm::vec4 color;
    float altDeg;
    bool isPlanet;
};

struct CelestialState {
    glm::vec3 sunDir{0.0f, 1.0f, 0.0f};
    glm::vec3 sunColor{1.3f, 1.3f, 1.2f};
    glm::vec3 moonDir{0.0f, -1.0f, 0.0f};
    glm::vec3 moonColor{0.18f, 0.24f, 0.36f};
    glm::vec3 activeLightDir{0.0f, 1.0f, 0.0f};
    glm::vec3 activeLightColor{1.3f, 1.3f, 1.2f};
    glm::vec3 skyZenith{0.04f, 0.11f, 0.34f};
    glm::vec3 skyHorizon{0.48f, 0.65f, 0.85f};
    glm::mat4 worldToEquatorial{1.0f};
    std::array<glm::vec4, 4> planetDirs{};
    std::array<glm::vec4, 4> planetColors{};
    std::vector<NamedCelestialBody> namedBodies;
    float starVisibility = 0.0f;
    float lstHours = 0.0f;
};

class CelestialSystem {
public:
    // Computes astronomically accurate Sun, Moon, Planets, and Equatorial matrix
    // for observer at (latDeg, lonDeg) at given local solar hour [0..24) and dayOfYear [1..365].
    static CelestialState compute(float localSolarHour, float latDeg = 27.9881f, float lonDeg = 86.9250f, int dayOfYear = 338);
};

} // namespace rfe
