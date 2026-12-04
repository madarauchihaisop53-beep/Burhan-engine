// Asset database: the project's registry of importable files plus the runtime caches
// that turn them into GPU resources.
//
// Responsibilities
//   * classify and validate imported files (GLB/glTF, textures, scripts, audio);
//   * keep stable AssetIds so scenes never store raw file paths;
//   * lazily upload meshes/textures to the GPU and release them on shutdown;
//   * expand a imported glTF model into scene entities with proper hierarchy.
#pragma once

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "assets/gltf_importer.hpp"
#include "core/json.hpp"
#include "core/result.hpp"
#include "core/uuid.hpp"
#include "platform/file_system.hpp"
#include "rendering/gl_api.hpp"
#include "rendering/mesh.hpp"
#include "rendering/bart_mesh.hpp"
#include "rendering/texture.hpp"
#include "scene/scene.hpp"

namespace burhan {

enum class AssetType : int {
    Unknown = 0,
    Model = 1,     // .glb / .gltf
    Mesh = 2,      // a primitive inside a model
    Texture = 3,
    Material = 4,  // a material authored in the editor
    Audio = 5,
    Script = 6,    // Lua
    Scene = 7,
};

const char* assetTypeName(AssetType type);
AssetType assetTypeFromExtension(const std::string& extension);


struct AssetRecord {
    AssetId id = 0;
    AssetType type = AssetType::Unknown;
    std::string relativePath;  // project-relative, '/' separated
    std::string name;
    size_t byteSize = 0;
    bool missing = false;
    Json metadata;
};

class AssetDatabase {
public:
    AssetDatabase() = default;

    void setFileSystem(FileSystem* fs) { fs_ = fs; }
    FileSystem* fileSystem() const { return fs_; }

    // --- registry -------------------------------------------------------------
    AssetRecord* registerAsset(AssetType type, const std::string& relativePath, const std::string& name = {},
                               AssetId* outId = nullptr);
    const AssetRecord* find(AssetId id) const;
    AssetRecord* find(AssetId id);
    AssetId idForPath(const std::string& relativePath) const;
    std::vector<AssetRecord> records() const;
    std::vector<AssetRecord> recordsOfType(AssetType type) const;
    size_t count() const { return records_.size(); }

    // Detects files that were recorded but no longer exist on disk.
    std::vector<std::string> findMissing() const;
    void refreshMissingFlags();

    Json toJson() const;
    Status fromJson(const Json& json);
    Status saveIndex(const std::string& path) const;
    Status loadIndex(const std::string& path);

    // --- import ---------------------------------------------------------------
    // Imports one file from the project FileSystem. For glTF/GLB this parses the
    // model and registers its meshes/materials/textures; pass a scene when the
    // imported model should also be instantiated as entities.
    struct ImportResult {
        AssetId rootAsset = 0;
        std::vector<EntityId> entities;
        std::vector<std::string> warnings;
        size_t meshes = 0;
        size_t materials = 0;
        size_t textures = 0;
    };
    Expected<ImportResult> importFile(const std::string& relativePath, Scene* scene = nullptr,
                                      EntityId parent = kInvalidEntity);

    // Registers a mesh generated at runtime (terrain, procedural primitives).
    AssetId registerGeneratedMesh(const std::string& name, MeshData mesh);
    // Built-in engine primitives are addressed by name ("cube", "sphere", "plane").
    AssetId registerBuiltinMesh(const std::string& name);
    std::string builtinMeshName(AssetId id) const;
    bool isBuiltinMesh(AssetId id) const { return builtinMeshes_.count(id) > 0; }

    // --- glTF models ----------------------------------------------------------
    const GltfModel* model(AssetId modelAsset) const;
    // Creates entities for a previously imported model. Returns the created roots.
    std::vector<EntityId> instantiateModel(Scene& scene, AssetId modelAsset, EntityId parent = kInvalidEntity);
    // Re-parses every model file referenced by the loaded index so saved scenes can still
    // resolve their meshes after a restart. Ids are preserved (registration is by path).
    Status restoreModelData();

    // --- GPU resources --------------------------------------------------------
    const GpuMesh* mesh(rhi::Device& device, AssetId id, std::string* error = nullptr);
    // BART perceptual geometry: a real reduced-triangle mesh. `lod == 0` is the authored mesh;
    // higher levels are generated once and cached. Returns the authored mesh (never a fake) when
    // simplification is not possible, with `stats` describing what actually happened.
    const GpuMesh* meshLod(rhi::Device& device, AssetId id, int lod,
                           bart::LodStats* stats = nullptr, std::string* error = nullptr);
    // Drops generated LODs and their stats (called with the GPU resources on shutdown).
    void clearLods();
    // Legacy/default path: a texture with no role is treated as base colour, preserving the
    // historical behaviour for callers that do not know the material slot.
    const GpuTexture* texture(rhi::Device& device, AssetId id, std::string* error = nullptr);
    // BART asset enhancement: role-aware upload. The same asset can legally be used by different
    // slots (e.g. packed data reused as a mask), so cache entries are keyed by (id, role).
    const GpuTexture* texture(rhi::Device& device, AssetId id, TextureRole role,
                              std::string* error = nullptr);
    // Convenience for the renderer: resolves the four PBR slots with their correct transfer
    // functions. Any role-less fallback keeps the caller's policy explicit.
    struct MaterialTextures {
        const GpuTexture* baseColor = nullptr;
        const GpuTexture* normal = nullptr;
        const GpuTexture* metallicRoughness = nullptr;
        const GpuTexture* emissive = nullptr;
    };
    MaterialTextures materialTextures(rhi::Device& device, const PbrMaterial& material,
                                      std::string* error = nullptr);
    void releaseGpuResources(const GlApi& gl);
    size_t gpuMeshCount() const { return gpuMeshes_.size(); }
    size_t gpuTextureCount() const { return gpuTextures_.size(); }
    // Real BART asset-enhancement counters: which transfer function and mip policy were applied.
    uint64_t srgbTextureCount() const { return srgbTextureCount_; }
    uint64_t linearTextureCount() const { return linearTextureCount_; }
    uint64_t mipmappedTextureCount() const { return mipmappedTextureCount_; }
    size_t cpuMemoryBytes() const;

private:
    struct ModelEntry {
        GltfModel model;
        std::vector<AssetId> primitiveAssets;
        std::vector<AssetId> materialAssets;
        std::vector<AssetId> imageAssets;
        AssetId sourceAsset = 0;
    };

    FileSystem* fs_ = nullptr;
    std::unordered_map<AssetId, AssetRecord> records_;
    std::unordered_map<AssetId, ModelEntry> models_;
    std::unordered_map<AssetId, MeshData> meshData_;
    std::unordered_map<AssetId, std::string> builtinMeshes_;
    std::unordered_map<AssetId, ImageData> imageData_;
    mutable std::unordered_map<AssetId, std::unique_ptr<GpuMesh>> gpuMeshes_;
    mutable std::unordered_map<uint64_t, std::unique_ptr<GpuMesh>> gpuMeshLods_;
    mutable std::unordered_map<uint64_t, bart::LodStats> lodStats_;
    mutable std::unordered_map<uint64_t, std::unique_ptr<GpuTexture>> gpuTextures_;
    mutable std::unordered_map<uint64_t, bool> failedUploads_;
    mutable std::unordered_map<AssetId, bool> failedMeshUploads_;
    mutable std::unordered_map<uint64_t, TextureRole> textureRoles_;
    mutable uint64_t srgbTextureCount_ = 0;
    mutable uint64_t linearTextureCount_ = 0;
    mutable uint64_t mipmappedTextureCount_ = 0;
};

}  // namespace burhan
