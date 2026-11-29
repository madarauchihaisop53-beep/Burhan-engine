// glTF 2.0 / GLB importer.
//
// Implements the parts of the specification a game engine actually needs for static
// meshes: the GLB container, external and data-URI buffers, accessor decoding with
// byteStride, triangle strips/fans, node transforms and the metallic/roughness
// material model with embedded textures. Animations/skins are deliberately reported
// as unsupported instead of being silently dropped.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "core/result.hpp"
#include "platform/file_system.hpp"
#include "rendering/material.hpp"
#include "rendering/mesh.hpp"
#include "rendering/texture.hpp"

namespace burhan {

struct GltfMaterialData {
    std::string name = "glTF Material";
    PbrMaterial material;
    int baseColorImage = -1;
    int normalImage = -1;
    int metallicRoughnessImage = -1;
    int emissiveImage = -1;
};

struct GltfImageData {
    std::string name;
    std::string mimeType;
    ImageData image;  // decoded when the importer could decode it
    std::vector<uint8_t> encoded;  // raw PNG/JPEG bytes as stored in the file
    bool decoded = false;
};

struct GltfNodeData {
    std::string name;
    glm::vec3 translation{0.0f};
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 scale{1.0f};
    int mesh = -1;
    int parent = -1;
    std::vector<int> children;
};

struct GltfPrimitiveData {
    MeshData mesh;
    int material = -1;
};

struct GltfModel {
    std::string name = "Model";
    std::vector<GltfPrimitiveData> primitives;
    std::vector<GltfMaterialData> materials;
    std::vector<GltfImageData> images;
    std::vector<GltfNodeData> nodes;
    // Flattened primitive list -> source mesh range (mesh i owns [first, first+count)).
    std::vector<int> meshFirstPrimitive;
    std::vector<int> meshPrimitiveCount;
    int defaultScene = -1;
    std::vector<std::string> warnings;

    size_t vertexCount() const;
    size_t triangleCount() const;
    AABB bounds() const;
};

class GltfImporter {
public:
    // `externalResolver` is used for .gltf files that reference sibling .bin files.
    static Expected<GltfModel> importFromMemory(const std::vector<uint8_t>& bytes, const std::string& name,
                                                FileSystem* externalResolver, const std::string& baseDir);
    static Expected<GltfModel> importFromFile(FileSystem& fs, const std::string& path);
};

}  // namespace burhan
