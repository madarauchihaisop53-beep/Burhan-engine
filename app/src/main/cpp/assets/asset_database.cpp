#include "assets/asset_database.hpp"

#include <algorithm>

#include "assets/texture_loader.hpp"
#include "core/log.hpp"

namespace burhan {
namespace {
constexpr const char* kTag = "Assets";

// Sub-assets (mesh 3 of model.glb, texture 2 of image.png) and generated meshes do
// not exist as standalone files, so they must not be reported as missing.
bool isSyntheticPath(const std::string& path) {
    return path.find('#') != std::string::npos || path.find("://") != std::string::npos;
}
}  // namespace

const char* assetTypeName(AssetType type) {
    switch (type) {
        case AssetType::Model: return "model";
        case AssetType::Mesh: return "mesh";
        case AssetType::Texture: return "texture";
        case AssetType::Material: return "material";
        case AssetType::Audio: return "audio";
        case AssetType::Script: return "script";
        case AssetType::Scene: return "scene";
        case AssetType::Unknown: return "unknown";
    }
    return "unknown";
}

AssetType assetTypeFromExtension(const std::string& extension) {
    if (extension == "glb" || extension == "gltf") return AssetType::Model;
    if (extension == "png" || extension == "jpg" || extension == "jpeg" || extension == "bmp" ||
        extension == "tga" || extension == "ktx" || extension == "ktx2") {
        return AssetType::Texture;
    }
    if (extension == "wav" || extension == "ogg" || extension == "mp3") return AssetType::Audio;
    if (extension == "lua") return AssetType::Script;
    if (extension == "bsn" || extension == "scene.json") return AssetType::Scene;
    return AssetType::Unknown;
}

AssetRecord* AssetDatabase::registerAsset(AssetType type, const std::string& relativePath,
                                          const std::string& name, AssetId* outId) {
    for (auto& entry : records_) {
        if (entry.second.relativePath == relativePath) {
            if (outId != nullptr) {
                *outId = entry.first;
            }
            return &entry.second;
        }
    }
    AssetRecord record;
    record.id = Ids::nextAsset();
    record.type = type;
    record.relativePath = relativePath;
    record.name = name.empty() ? FileSystem::fileName(relativePath) : name;
    record.missing = fs_ != nullptr && !isSyntheticPath(relativePath) && !fs_->exists(relativePath);
    if (fs_ != nullptr) {
        std::vector<uint8_t> bytes;
        if (fs_->readBinary(relativePath, &bytes)) {
            record.byteSize = bytes.size();
        }
    }
    const AssetId id = record.id;
    records_.emplace(id, std::move(record));
    if (outId != nullptr) {
        *outId = id;
    }
    return &records_[id];
}

const AssetRecord* AssetDatabase::find(AssetId id) const {
    const auto it = records_.find(id);
    return it == records_.end() ? nullptr : &it->second;
}

AssetRecord* AssetDatabase::find(AssetId id) {
    const auto it = records_.find(id);
    return it == records_.end() ? nullptr : &it->second;
}

AssetId AssetDatabase::idForPath(const std::string& relativePath) const {
    for (const auto& entry : records_) {
        if (entry.second.relativePath == relativePath) {
            return entry.first;
        }
    }
    return 0;
}

std::vector<AssetRecord> AssetDatabase::records() const {
    std::vector<AssetRecord> out;
    out.reserve(records_.size());
    for (const auto& entry : records_) {
        out.push_back(entry.second);
    }
    std::sort(out.begin(), out.end(), [](const AssetRecord& a, const AssetRecord& b) {
        if (a.type != b.type) {
            return static_cast<int>(a.type) < static_cast<int>(b.type);
        }
        return a.relativePath < b.relativePath;
    });
    return out;
}

std::vector<AssetRecord> AssetDatabase::recordsOfType(AssetType type) const {
    std::vector<AssetRecord> out;
    for (const auto& entry : records_) {
        if (entry.second.type == type) {
            out.push_back(entry.second);
        }
    }
    std::sort(out.begin(), out.end(),
              [](const AssetRecord& a, const AssetRecord& b) { return a.relativePath < b.relativePath; });
    return out;
}

std::vector<std::string> AssetDatabase::findMissing() const {
    std::vector<std::string> missing;
    if (fs_ == nullptr) {
        return missing;
    }
    for (const auto& entry : records_) {
        if (isSyntheticPath(entry.second.relativePath)) {
            continue;
        }
        if (!fs_->exists(entry.second.relativePath)) {
            missing.push_back(entry.second.relativePath);
        }
    }
    return missing;
}

void AssetDatabase::refreshMissingFlags() {
    if (fs_ == nullptr) {
        return;
    }
    for (auto& entry : records_) {
        entry.second.missing = !isSyntheticPath(entry.second.relativePath) && !fs_->exists(entry.second.relativePath);
    }
}

Json AssetDatabase::toJson() const {
    Json json;
    json["format"] = "burhan.assets";
    json["version"] = 1;
    Json assets = Json::array();
    for (const auto& record : records()) {
        assets.push_back(Json{{"id", idToHex(record.id)},
                              {"type", assetTypeName(record.type)},
                              {"path", record.relativePath},
                              {"name", record.name},
                              {"size", record.byteSize}});
    }
    json["assets"] = std::move(assets);
    return json;
}

Status AssetDatabase::fromJson(const Json& json) {
    const auto assetsIt = json.find("assets");
    if (assetsIt == json.end() || !assetsIt->is_array()) {
        return Status::failure("asset index has no 'assets' array");
    }
    records_.clear();
    for (const auto& entry : *assetsIt) {
        AssetId id = 0;
        const auto idIt = entry.find("id");
        if (idIt == entry.end() || !idIt->is_string() || !idFromHex(idIt->get<std::string>(), &id)) {
            continue;
        }
        AssetRecord record;
        record.id = id;
        record.relativePath = jsonValue<std::string>(entry, "path", "");
        record.name = jsonValue<std::string>(entry, "name", FileSystem::fileName(record.relativePath));
        record.byteSize = static_cast<size_t>(jsonValue<int>(entry, "size", 0));
        const std::string type = jsonValue<std::string>(entry, "type", "unknown");
        record.type = assetTypeFromExtension(FileSystem::extensionOf(record.relativePath));
        if (!type.empty()) {
            for (int i = 0; i <= static_cast<int>(AssetType::Scene); ++i) {
                if (type == assetTypeName(static_cast<AssetType>(i))) {
                    record.type = static_cast<AssetType>(i);
                    break;
                }
            }
        }
        records_[id] = std::move(record);
    }
    refreshMissingFlags();
    return Status::success();
}

Status AssetDatabase::saveIndex(const std::string& path) const {
    if (fs_ == nullptr) {
        return Status::failure("no filesystem bound");
    }
    if (!fs_->writeText(path, toJson().dump(2))) {
        return Status::failure("failed to write " + path);
    }
    return Status::success();
}

Status AssetDatabase::loadIndex(const std::string& path) {
    if (fs_ == nullptr) {
        return Status::failure("no filesystem bound");
    }
    std::string text;
    if (!fs_->readText(path, &text)) {
        return Status::failure("cannot read " + path);
    }
    const Json json = parseJsonOr(text, Json());
    if (json.is_discarded() || json.is_null()) {
        return Status::failure("malformed asset index");
    }
    return fromJson(json);
}

Expected<AssetDatabase::ImportResult> AssetDatabase::importFile(const std::string& relativePath, Scene* scene,
                                                                EntityId parent) {
    if (fs_ == nullptr) {
        return Expected<ImportResult>::failure("no filesystem bound");
    }
    if (!fs_->exists(relativePath)) {
        return Expected<ImportResult>::failure("asset not found: " + relativePath);
    }
    const std::string extension = FileSystem::extensionOf(relativePath);
    const AssetType type = assetTypeFromExtension(extension);
    if (type == AssetType::Unknown) {
        return Expected<ImportResult>::failure("unsupported asset type: ." + extension);
    }

    ImportResult result;
    AssetId rootId = 0;
    // Import is all-or-nothing. Remember what existed before so a failure can undo every
    // registration this call made: a failed file must never appear in the Assets panel as a
    // broken record that the next restart then loses (the index is only written on success).
    std::vector<AssetId> preexisting;
    preexisting.reserve(records_.size());
    for (const auto& entry : records_) {
        preexisting.push_back(entry.first);
    }
    std::sort(preexisting.begin(), preexisting.end());
    const auto fail = [&](const std::string& message) -> Expected<ImportResult> {
        for (auto it = records_.begin(); it != records_.end();) {
            if (!std::binary_search(preexisting.begin(), preexisting.end(), it->first)) {
                models_.erase(it->first);
                meshData_.erase(it->first);
                imageData_.erase(it->first);
                it = records_.erase(it);
            } else {
                ++it;
            }
        }
        BURHAN_WARN(kTag, "import failed, registrations rolled back: " << message);
        return Expected<ImportResult>::failure(message);
    };
    AssetRecord* record = registerAsset(type, relativePath, {}, &rootId);
    if (record == nullptr) {
        return fail("failed to register asset");
    }
    result.rootAsset = rootId;

    if (type == AssetType::Model) {
        auto imported = GltfImporter::importFromFile(*fs_, relativePath);
        if (!imported) {
            return fail(imported.error());
        }
        GltfModel model = std::move(imported.value());
        result.warnings = model.warnings;
        record->metadata["vertices"] = model.vertexCount();
        record->metadata["triangles"] = model.triangleCount();
        record->metadata["primitives"] = model.primitives.size();
        record->metadata["materials"] = model.materials.size();
        record->metadata["images"] = model.images.size();

        ModelEntry entry;
        entry.sourceAsset = rootId;
        entry.model = std::move(model);

        // Materials first (so primitives can reference them).
        for (auto& materialData : entry.model.materials) {
            PbrMaterial material = materialData.material;
            AssetId materialId = 0;
            registerAsset(AssetType::Material, relativePath + "#material/" + materialData.name, materialData.name,
                          &materialId);
            if (auto* materialRecord = find(materialId)) {
                materialRecord->metadata = material.toJson();
            }
            entry.materialAssets.push_back(materialId);
        }
        // Textures.
        for (auto& image : entry.model.images) {
            AssetId imageId = 0;
            registerAsset(AssetType::Texture, relativePath + "#texture/" + image.name, image.name, &imageId);
            if (image.decoded) {
                imageData_[imageId] = image.image;
            }
            entry.imageAssets.push_back(imageId);
        }
        // Link material texture references to the registered image assets.
        for (size_t i = 0; i < entry.model.materials.size(); ++i) {
            const GltfMaterialData& source = entry.model.materials[i];
            AssetId materialId = entry.materialAssets[i];
            PbrMaterial material = source.material;
            auto imageAsset = [&](int imageIndex) -> AssetId {
                if (imageIndex < 0 || imageIndex >= static_cast<int>(entry.imageAssets.size())) {
                    return 0;
                }
                return entry.imageAssets[static_cast<size_t>(imageIndex)];
            };
            material.baseColorTexture = imageAsset(source.baseColorImage);
            material.normalTexture = imageAsset(source.normalImage);
            material.metallicRoughnessTexture = imageAsset(source.metallicRoughnessImage);
            material.emissiveTexture = imageAsset(source.emissiveImage);
            if (auto* materialRecord = find(materialId)) {
                materialRecord->metadata = material.toJson();
            }
        }
        // Primitive meshes.
        for (size_t i = 0; i < entry.model.primitives.size(); ++i) {
            const GltfPrimitiveData& primitive = entry.model.primitives[i];
            AssetId meshId = 0;
            registerAsset(AssetType::Mesh, relativePath + "#mesh/" + std::to_string(i),
                          FileSystem::fileName(relativePath) + " / mesh " + std::to_string(i), &meshId);
            meshData_[meshId] = primitive.mesh;
            entry.primitiveAssets.push_back(meshId);
        }
        result.meshes = entry.primitiveAssets.size();
        result.materials = entry.materialAssets.size();
        result.textures = entry.imageAssets.size();
        const AssetId modelId = rootId;
        models_[modelId] = std::move(entry);

        if (scene != nullptr) {
            result.entities = instantiateModel(*scene, modelId, parent);
        }
        BURHAN_INFO(kTag, "imported " << relativePath << ": " << result.meshes << " meshes, " << result.materials
                                      << " materials, " << result.textures << " textures");
    } else if (type == AssetType::Texture) {
        std::vector<uint8_t> bytes;
        if (!fs_->readBinary(relativePath, &bytes)) {
            return fail("cannot read " + relativePath);
        }
        auto decoded = TextureLoader::decodeFromMemory(bytes);
        if (!decoded) {
            return fail(decoded.error());
        }
        imageData_[rootId] = decoded.value();
        record->metadata["width"] = decoded->width;
        record->metadata["height"] = decoded->height;
        result.textures = 1;
    } else if (type == AssetType::Script) {
        std::string text;
        if (!fs_->readText(relativePath, &text)) {
            return fail("cannot read " + relativePath);
        }
        record->metadata["lines"] = static_cast<int>(std::count(text.begin(), text.end(), '\n')) + 1;
    }
    return result;
}

AssetId AssetDatabase::registerGeneratedMesh(const std::string& name, MeshData mesh) {
    AssetRecord record;
    record.id = Ids::nextAsset();
    record.type = AssetType::Mesh;
    record.relativePath = "generated://" + name;
    record.name = name;
    record.metadata["generated"] = true;
    record.metadata["vertices"] = mesh.vertices.size();
    record.metadata["triangles"] = mesh.triangleCount();
    const AssetId id = record.id;
    records_.emplace(id, std::move(record));
    meshData_[id] = std::move(mesh);
    return id;
}

AssetId AssetDatabase::registerBuiltinMesh(const std::string& name) {
    for (const auto& entry : builtinMeshes_) {
        if (entry.second == name) {
            return entry.first;
        }
    }
    AssetRecord record;
    // Built-in meshes must keep the same id in every session: scenes saved on one run
    // are loaded on the next. A stable hash of the name guarantees that.
    record.id = stableAssetId("builtin-mesh:" + name);
    record.type = AssetType::Mesh;
    record.relativePath = "builtin://" + name;
    record.name = name;
    record.metadata["builtin"] = true;
    const AssetId id = record.id;
    records_.emplace(id, std::move(record));
    builtinMeshes_[id] = name;
    return id;
}

std::string AssetDatabase::builtinMeshName(AssetId id) const {
    const auto it = builtinMeshes_.find(id);
    return it == builtinMeshes_.end() ? std::string() : it->second;
}

const GltfModel* AssetDatabase::model(AssetId modelAsset) const {
    const auto it = models_.find(modelAsset);
    return it == models_.end() ? nullptr : &it->second.model;
}

std::vector<EntityId> AssetDatabase::instantiateModel(Scene& scene, AssetId modelAsset, EntityId parent) {
    std::vector<EntityId> created;
    const auto it = models_.find(modelAsset);
    if (it == models_.end()) {
        BURHAN_WARN(kTag, "instantiateModel: unknown model asset");
        return created;
    }
    const ModelEntry& entry = it->second;
    const AssetRecord* record = find(modelAsset);
    const std::string rootName = record != nullptr ? record->name : "Model";
    const EntityId root = scene.createEntity(rootName, parent);
    created.push_back(root);

    // Every glTF node becomes an entity, parents before children.
    //
    // The previous implementation skipped nodes without a mesh and placed its "anchor" branch
    // after an unconditional `continue`, so that branch never ran. Models whose scale or pivot
    // lives on a group node (the normal shape of an exported asset: a unit-conversion node above
    // the mesh nodes) imported with those transforms dropped - the model came in at the wrong
    // size and position.
    const std::vector<GltfNodeData>& nodes = entry.model.nodes;
    std::vector<EntityId> nodeEntities(nodes.size(), kInvalidEntity);
    std::vector<size_t> queue;
    for (size_t i = 0; i < nodes.size(); ++i) {
        if (nodes[i].parent < 0) {
            queue.push_back(i);
        }
    }
    for (size_t head = 0; head < queue.size(); ++head) {
        const size_t nodeIndex = queue[head];
        if (nodeIndex >= nodes.size() || nodeEntities[nodeIndex] != kInvalidEntity) {
            continue;
        }
        const GltfNodeData& node = nodes[nodeIndex];
        EntityId nodeParent = root;
        if (node.parent >= 0 && static_cast<size_t>(node.parent) < nodeEntities.size() &&
            nodeEntities[static_cast<size_t>(node.parent)] != kInvalidEntity) {
            nodeParent = nodeEntities[static_cast<size_t>(node.parent)];
        }
        const EntityId entityId = scene.createEntity(node.name, nodeParent);
        if (Entity* entity = scene.find(entityId)) {
            entity->transform.position = node.translation;
            entity->transform.rotation = node.rotation;
            entity->transform.scale = node.scale;
        }
        nodeEntities[nodeIndex] = entityId;
        created.push_back(entityId);
        for (int child : node.children) {
            if (child >= 0 && static_cast<size_t>(child) < nodes.size()) {
                queue.push_back(static_cast<size_t>(child));
            }
        }
    }

    // Attach geometry: the first primitive lives on the node entity, extra primitives become
    // child entities so a multi-part mesh keeps its own material.
    for (size_t nodeIndex = 0; nodeIndex < nodes.size(); ++nodeIndex) {
        const GltfNodeData& node = nodes[nodeIndex];
        if (node.mesh < 0 || nodeEntities[nodeIndex] == kInvalidEntity) {
            continue;
        }
        const size_t meshIndex = static_cast<size_t>(node.mesh);
        if (meshIndex >= entry.model.meshPrimitiveCount.size()) {
            continue;
        }
        const int first = entry.model.meshFirstPrimitive[meshIndex];
        const int count = entry.model.meshPrimitiveCount[meshIndex];
        for (int p = 0; p < count; ++p) {
            const size_t primitiveIndex = static_cast<size_t>(first + p);
            if (primitiveIndex >= entry.primitiveAssets.size()) {
                break;
            }
            EntityId target = nodeEntities[nodeIndex];
            if (p > 0) {
                target = scene.createEntity(node.name + " / mesh " + std::to_string(p), target);
                created.push_back(target);
            }
            Entity* entity = scene.find(target);
            if (entity == nullptr) {
                continue;
            }
            MeshRendererComponent renderer;
            renderer.meshAsset = entry.primitiveAssets[primitiveIndex];
            const int materialIndex = entry.model.primitives[primitiveIndex].material;
            if (materialIndex >= 0 && materialIndex < static_cast<int>(entry.materialAssets.size())) {
                const AssetId materialAsset = entry.materialAssets[static_cast<size_t>(materialIndex)];
                if (const AssetRecord* materialRecord = find(materialAsset)) {
                    // Materials travel with the scene, so copy the authored values in.
                    PbrMaterial material = PbrMaterial::fromJson(materialRecord->metadata);
                    scene.putMaterial(materialAsset, material);
                }
                renderer.materialAsset = materialAsset;
            }
            entity->mesh = renderer;
        }
    }
    if (created.size() == 1) {
        BURHAN_WARN(kTag, "model instantiated with no renderable nodes: " << rootName);
    }
    return created;
}

Status AssetDatabase::restoreModelData() {
    // The asset index stores ids and paths, not geometry. Without this, a saved scene that
    // references an imported model keeps its entities after a restart but the meshes cannot be
    // resolved, so the model silently renders as nothing. Re-importing each model file
    // repopulates the in-memory geometry; registerAsset() is idempotent by path, so the ids the
    // scene was saved with are preserved.
    std::vector<std::string> paths;
    for (const auto& entry : records_) {
        const AssetRecord& record = entry.second;
        if (record.type != AssetType::Model || isSyntheticPath(record.relativePath)) {
            continue;
        }
        if (fs_ != nullptr && fs_->exists(record.relativePath)) {
            paths.push_back(record.relativePath);
        } else {
            // The record survives (so the asset is listed as missing rather than silently
            // dropped) but there is no geometry to restore.
            BURHAN_DEBUG(kTag, "model file gone, keeping record only: " << record.relativePath);
        }
    }
    for (const std::string& path : paths) {
        auto imported = importFile(path, nullptr, kInvalidEntity);
        if (!imported) {
            BURHAN_WARN(kTag, "could not restore model data for " << path << ": " << imported.error());
        }
    }
    return Status::success();
}

const GpuMesh* AssetDatabase::mesh(rhi::Device& device, AssetId id, std::string* error) {
    const auto gpuIt = gpuMeshes_.find(id);
    if (gpuIt != gpuMeshes_.end()) {
        return gpuIt->second.get();
    }
    if (failedMeshUploads_.count(id) > 0) {
        return nullptr;
    }
    const auto dataIt = meshData_.find(id);
    if (dataIt == meshData_.end()) {
        if (error != nullptr) {
            *error = "mesh data not loaded for asset";
        }
        return nullptr;
    }
    auto gpuMesh = std::make_unique<GpuMesh>();
    std::string uploadError;
    if (!gpuMesh->upload(device, dataIt->second, &uploadError)) {
        if (error != nullptr) {
            *error = uploadError;
        }
        failedMeshUploads_[id] = true;
        return nullptr;
    }
    const GpuMesh* raw = gpuMesh.get();
    gpuMeshes_[id] = std::move(gpuMesh);
    return raw;
}

const GpuTexture* AssetDatabase::texture(rhi::Device& device, AssetId id, std::string* error) {
    // No role information means a colour map: preserve the pre-BART behaviour for callers that do
    // not know the material slot (editor previews, tooling).
    return texture(device, id, TextureRole::BaseColor, error);
}

const GpuTexture* AssetDatabase::texture(rhi::Device& device, AssetId id, TextureRole role,
                                         std::string* error) {
    if (id == 0) {
        return nullptr;
    }
    // The same asset can be sampled as colour and as data; those are different GPU resources.
    const uint64_t key = (static_cast<uint64_t>(id) << 8) | static_cast<uint8_t>(role);
    const auto gpuIt = gpuTextures_.find(static_cast<AssetId>(key));
    if (gpuIt != gpuTextures_.end()) {
        return gpuIt->second.get();
    }
    if (failedUploads_.count(static_cast<AssetId>(key)) > 0) {
        return nullptr;
    }
    ImageData image;
    const auto dataIt = imageData_.find(id);
    if (dataIt != imageData_.end()) {
        image = dataIt->second;
    } else {
        const AssetRecord* record = find(id);
        if (record == nullptr || fs_ == nullptr) {
            return nullptr;
        }
        std::vector<uint8_t> bytes;
        if (!fs_->readBinary(record->relativePath, &bytes)) {
            failedUploads_[static_cast<AssetId>(key)] = true;
            return nullptr;
        }
        auto decoded = TextureLoader::decodeFromMemory(bytes);
        if (!decoded) {
            if (error != nullptr) {
                *error = decoded.error();
            }
            failedUploads_[static_cast<AssetId>(key)] = true;
            return nullptr;
        }
        image = decoded.value();
        imageData_[id] = image;
    }
    auto texture = std::make_unique<GpuTexture>();
    TextureSampler sampler;
    // Mipmaps preserve minification quality on all maps; the RHI still creates exactly what the
    // device supports (and the null backend records it).
    sampler.mipmaps = true;
    const bool srgb = textureRoleIsSrgb(role);
    std::string uploadError;
    if (!texture->create2D(device, image, sampler, srgb, &uploadError)) {
        if (error != nullptr) {
            *error = uploadError;
        }
        failedUploads_[static_cast<AssetId>(key)] = true;
        return nullptr;
    }
    const GpuTexture* raw = texture.get();
    gpuTextures_[static_cast<AssetId>(key)] = std::move(texture);
    textureRoles_[key] = role;
    if (srgb) {
        ++srgbTextureCount_;
    } else {
        ++linearTextureCount_;
    }
    ++mipmappedTextureCount_;
    return raw;
}

const GpuMesh* AssetDatabase::meshLod(rhi::Device& device, AssetId id, int lod,
                                      bart::LodStats* stats, std::string* error) {
    if (lod <= 0) {
        return mesh(device, id, error);
    }
    const uint64_t key = (static_cast<uint64_t>(id) << 8) | static_cast<uint8_t>(std::clamp(lod, 1, 255));
    const auto cached = gpuMeshLods_.find(key);
    if (cached != gpuMeshLods_.end()) {
        if (stats != nullptr) {
            const auto found = lodStats_.find(key);
            *stats = found != lodStats_.end() ? found->second : bart::LodStats{};
        }
        return cached->second.get();
    }
    const auto source = meshData_.find(id);
    if (source == meshData_.end()) {
        if (error != nullptr) {
            *error = "mesh data not loaded for asset";
        }
        return nullptr;
    }
    bart::LodStats generatedStats;
    MeshData lodData =
        bart::generateLod(source->second, lod, bart::lodTargetRatio(lod), &generatedStats);
    auto gpuMesh = std::make_unique<GpuMesh>();
    std::string uploadError;
    if (!gpuMesh->upload(device, lodData, &uploadError)) {
        if (error != nullptr) {
            *error = uploadError;
        }
        return nullptr;
    }
    const GpuMesh* raw = gpuMesh.get();
    gpuMeshLods_[key] = std::move(gpuMesh);
    lodStats_[key] = generatedStats;
    if (stats != nullptr) {
        *stats = generatedStats;
    }
    return raw;
}

void AssetDatabase::clearLods() {
    for (auto& entry : gpuMeshLods_) {
        if (entry.second) {
            entry.second->destroy();
        }
    }
    gpuMeshLods_.clear();
    lodStats_.clear();
}

AssetDatabase::MaterialTextures AssetDatabase::materialTextures(rhi::Device& device,
                                                               const PbrMaterial& material,
                                                               std::string* error) {
    MaterialTextures textures;
    textures.baseColor = material.baseColorTexture != 0
                             ? texture(device, material.baseColorTexture, TextureRole::BaseColor, error)
                             : nullptr;
    textures.normal = material.normalTexture != 0
                          ? texture(device, material.normalTexture, TextureRole::Normal, error)
                          : nullptr;
    textures.metallicRoughness =
        material.metallicRoughnessTexture != 0
            ? texture(device, material.metallicRoughnessTexture, TextureRole::MetallicRoughness, error)
            : nullptr;
    textures.emissive = material.emissiveTexture != 0
                            ? texture(device, material.emissiveTexture, TextureRole::Emissive, error)
                            : nullptr;
    return textures;
}

void AssetDatabase::releaseGpuResources(const GlApi& /*gl*/) {
    for (auto& entry : gpuMeshes_) {
        if (entry.second) {
            entry.second->destroy();
        }
    }
    gpuMeshes_.clear();
    clearLods();
    for (auto& entry : gpuTextures_) {
        if (entry.second) {
            entry.second->destroy();
        }
    }
    gpuTextures_.clear();
    failedUploads_.clear();
    failedMeshUploads_.clear();
    textureRoles_.clear();
    srgbTextureCount_ = 0;
    linearTextureCount_ = 0;
    mipmappedTextureCount_ = 0;
}

size_t AssetDatabase::cpuMemoryBytes() const {
    size_t total = 0;
    for (const auto& entry : meshData_) {
        total += entry.second.vertices.size() * sizeof(Vertex) + entry.second.indices.size() * sizeof(uint32_t);
    }
    for (const auto& entry : imageData_) {
        total += entry.second.pixels.size();
    }
    return total;
}

}  // namespace burhan
