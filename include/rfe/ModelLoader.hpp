#pragma once
#include "rfe/Mesh.hpp"
#include "rfe/VulkanContext.hpp"
#include <glm/glm.hpp>
#include <string>
#include <vector>
#include <cstdint>

namespace rfe {

// RFE 0.8.0: glTF 2.0 PBR Material & Multi-Primitive 3D Model Asset
struct PbrMaterial {
    std::string name;
    glm::vec4 baseColor{1.0f, 1.0f, 1.0f, 1.0f};
    float metallic = 0.0f;
    float roughness = 0.55f;
    glm::vec3 emissive{0.0f, 0.0f, 0.0f};
};

struct RawPrimitive {
    std::vector<MeshVertex> vertices;
    std::vector<uint32_t> indices;
    PbrMaterial material;
};

struct ModelPrimitive {
    Mesh mesh;
    PbrMaterial material;
    glm::mat4 localTransform{1.0f};
};

struct Model {
    std::string sourcePath;
    std::vector<ModelPrimitive> primitives;
    glm::vec3 minBound{0.0f};
    glm::vec3 maxBound{0.0f};
    uint32_t totalVertices = 0;
    uint32_t totalTriangles = 0;

    bool empty() const { return primitives.empty(); }
    void destroy(const VulkanContext& ctx);
};

class ModelLoader {
public:
    // Loads standard glTF 2.0 (.gltf with external/base64 buffers) or binary glTF 2.0 (.glb) into GPU Meshes
    static bool load(const VulkanContext& ctx, const std::string& path, Model& outModel);

    // Exports a list of CPU primitives + PBR materials to a spec-compliant glTF 2.0 binary (.glb) file
    static bool saveGlb(const std::string& path, const std::vector<RawPrimitive>& primitives);
};

} // namespace rfe
