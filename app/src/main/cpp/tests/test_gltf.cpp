#include "rhi/null_device.hpp"
#include "rhi/gl_device.hpp"
#include <cstring>

#include "assets/asset_database.hpp"
#include "assets/texture_loader.hpp"
#include "assets/gltf_importer.hpp"
#include "platform/file_system.hpp"
#include "mock_gl.hpp"
#include "runtime/engine.hpp"
#include "scene/scene.hpp"
#include "scene/serializer.hpp"
#include "test_framework.hpp"

using namespace burhan;

namespace {

void appendU32(std::vector<uint8_t>* out, uint32_t value) {
    out->push_back(static_cast<uint8_t>(value & 0xFF));
    out->push_back(static_cast<uint8_t>((value >> 8) & 0xFF));
    out->push_back(static_cast<uint8_t>((value >> 16) & 0xFF));
    out->push_back(static_cast<uint8_t>((value >> 24) & 0xFF));
}

void appendFloat(std::vector<uint8_t>* out, float value) {
    uint8_t bytes[4];
    std::memcpy(bytes, &value, 4);
    out->insert(out->end(), bytes, bytes + 4);
}

// Builds a minimal but spec-valid GLB: one triangle, one red material.
std::vector<uint8_t> buildTriangleGlb() {
    std::vector<uint8_t> bin;
    appendFloat(&bin, 0.0f);
    appendFloat(&bin, 0.0f);
    appendFloat(&bin, 0.0f);
    appendFloat(&bin, 1.0f);
    appendFloat(&bin, 0.0f);
    appendFloat(&bin, 0.0f);
    appendFloat(&bin, 0.0f);
    appendFloat(&bin, 1.0f);
    appendFloat(&bin, 0.0f);
    // Indices (uint16) at byte offset 36.
    const uint16_t indices[3] = {0, 1, 2};
    bin.insert(bin.end(), reinterpret_cast<const uint8_t*>(indices),
               reinterpret_cast<const uint8_t*>(indices) + sizeof(indices));
    while (bin.size() % 4 != 0) {
        bin.push_back(0);
    }

    const std::string json = R"({
      "asset": {"version": "2.0"},
      "scene": 0,
      "scenes": [{"nodes": [0]}],
      "nodes": [{"mesh": 0, "name": "Triangle"}],
      "meshes": [{"primitives": [{"attributes": {"POSITION": 0}, "indices": 1, "material": 0}]}],
      "materials": [{"name": "Red", "pbrMetallicRoughness": {"baseColorFactor": [1.0, 0.2, 0.1, 1.0],
                                                             "metallicFactor": 0.25,
                                                             "roughnessFactor": 0.4}}],
      "accessors": [
        {"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3"},
        {"bufferView": 1, "componentType": 5123, "count": 3, "type": "SCALAR"}
      ],
      "bufferViews": [
        {"buffer": 0, "byteOffset": 0, "byteLength": 36},
        {"buffer": 0, "byteOffset": 36, "byteLength": 6}
      ],
      "buffers": [{"byteLength": 42}]
    })";

    std::vector<uint8_t> jsonChunk(json.begin(), json.end());
    while (jsonChunk.size() % 4 != 0) {
        jsonChunk.push_back(' ');
    }

    std::vector<uint8_t> glb;
    const uint32_t totalLength =
        12 + 8 + static_cast<uint32_t>(jsonChunk.size()) + 8 + static_cast<uint32_t>(bin.size());
    appendU32(&glb, 0x46546C67u);
    appendU32(&glb, 2);
    appendU32(&glb, totalLength);
    appendU32(&glb, static_cast<uint32_t>(jsonChunk.size()));
    appendU32(&glb, 0x4E4F534Au);
    glb.insert(glb.end(), jsonChunk.begin(), jsonChunk.end());
    appendU32(&glb, static_cast<uint32_t>(bin.size()));
    appendU32(&glb, 0x004E4942u);
    glb.insert(glb.end(), bin.begin(), bin.end());
    return glb;
}

// Wraps a JSON document and a binary chunk into a GLB container.
std::vector<uint8_t> wrapGlb(const std::string& json, std::vector<uint8_t> bin) {
    while (bin.size() % 4 != 0) {
        bin.push_back(0);
    }
    std::vector<uint8_t> jsonChunk(json.begin(), json.end());
    while (jsonChunk.size() % 4 != 0) {
        jsonChunk.push_back(' ');
    }
    std::vector<uint8_t> glb;
    const uint32_t total =
        12 + 8 + static_cast<uint32_t>(jsonChunk.size()) + 8 + static_cast<uint32_t>(bin.size());
    appendU32(&glb, 0x46546C67u);
    appendU32(&glb, 2);
    appendU32(&glb, total);
    appendU32(&glb, static_cast<uint32_t>(jsonChunk.size()));
    appendU32(&glb, 0x4E4F534Au);
    glb.insert(glb.end(), jsonChunk.begin(), jsonChunk.end());
    appendU32(&glb, static_cast<uint32_t>(bin.size()));
    appendU32(&glb, 0x004E4942u);
    glb.insert(glb.end(), bin.begin(), bin.end());
    return glb;
}

// One triangle in the XY plane spanned from the origin, wrapped in a parent node that carries a
// non-identity transform. This is the shape of a real exported asset: the unit conversion or
// pivot correction sits on a group node, not on the node that owns the mesh.
std::vector<uint8_t> buildGroupedTriangleGlb(float groupScale) {
    std::vector<uint8_t> bin;
    for (float v : {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f}) {
        appendFloat(&bin, v);
    }
    const uint16_t indices[3] = {0, 1, 2};
    bin.insert(bin.end(), reinterpret_cast<const uint8_t*>(indices),
               reinterpret_cast<const uint8_t*>(indices) + sizeof(indices));

    const std::string json = std::string(R"({
      "asset": {"version": "2.0"},
      "scene": 0,
      "scenes": [{"nodes": [0]}],
      "nodes": [
        {"name": "UnitConversion", "scale": [)") + std::to_string(groupScale) + R"(, )" +
                             std::to_string(groupScale) + R"(, )" + std::to_string(groupScale) +
                             R"(], "children": [1]},
        {"name": "Body", "mesh": 0}
      ],
      "meshes": [{"primitives": [{"attributes": {"POSITION": 0}, "indices": 1, "material": 0}]}],
      "materials": [{"name": "Grey", "pbrMetallicRoughness": {"baseColorFactor": [0.6, 0.6, 0.6, 1.0]}}],
      "accessors": [
        {"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3"},
        {"bufferView": 1, "componentType": 5123, "count": 3, "type": "SCALAR"}
      ],
      "bufferViews": [
        {"buffer": 0, "byteOffset": 0, "byteLength": 36},
        {"buffer": 0, "byteOffset": 36, "byteLength": 6}
      ],
      "buffers": [{"byteLength": 42}]
    })";
    return wrapGlb(json, bin);
}

// Triangle with authored NORMAL and VEC4 TANGENT accessors. glTF tangents carry a handedness
// in .w, and the values here are not the axis the importer would derive on its own.
std::vector<uint8_t> buildTangentTriangleGlb() {
    std::vector<uint8_t> bin;
    // POSITION (3 * VEC3) at offset 0.
    for (float v : {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f}) {
        appendFloat(&bin, v);
    }
    // NORMAL (3 * VEC3) at offset 36: all facing +Z.
    for (int i = 0; i < 3; ++i) {
        appendFloat(&bin, 0.0f);
        appendFloat(&bin, 0.0f);
        appendFloat(&bin, 1.0f);
    }
    // TANGENT (3 * VEC4) at offset 72: +Y with w = -1.
    for (int i = 0; i < 3; ++i) {
        appendFloat(&bin, 0.0f);
        appendFloat(&bin, 1.0f);
        appendFloat(&bin, 0.0f);
        appendFloat(&bin, -1.0f);
    }
    // Indices (3 * UNSIGNED_SHORT) at offset 120.
    const uint16_t indices[3] = {0, 1, 2};
    bin.insert(bin.end(), reinterpret_cast<const uint8_t*>(indices),
               reinterpret_cast<const uint8_t*>(indices) + sizeof(indices));

    const std::string json = R"({
      "asset": {"version": "2.0"},
      "scene": 0,
      "scenes": [{"nodes": [0]}],
      "nodes": [{"mesh": 0, "name": "TangentPlane"}],
      "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1, "TANGENT": 2},
                                  "indices": 3, "material": 0}]}],
      "materials": [{"name": "NormalMapped", "pbrMetallicRoughness": {"metallicFactor": 0.0,
                                                                     "roughnessFactor": 0.5}}],
      "accessors": [
        {"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3"},
        {"bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC3"},
        {"bufferView": 2, "componentType": 5126, "count": 3, "type": "VEC4"},
        {"bufferView": 3, "componentType": 5123, "count": 3, "type": "SCALAR"}
      ],
      "bufferViews": [
        {"buffer": 0, "byteOffset": 0, "byteLength": 36},
        {"buffer": 0, "byteOffset": 36, "byteLength": 36},
        {"buffer": 0, "byteOffset": 72, "byteLength": 48},
        {"buffer": 0, "byteOffset": 120, "byteLength": 6}
      ],
      "buffers": [{"byteLength": 126}]
    })";
    return wrapGlb(json, bin);
}

}  // namespace

TEST(gltf_imports_glb_triangle) {
    const auto glb = buildTriangleGlb();
    auto imported = GltfImporter::importFromMemory(glb, "triangle.glb", nullptr, "");
    EXPECT_TRUE(imported.ok());
    if (!imported.ok()) {
        return;
    }
    const GltfModel& model = imported.value();
    EXPECT_EQ(static_cast<size_t>(1), model.primitives.size());
    EXPECT_EQ(static_cast<size_t>(1), model.materials.size());
    EXPECT_EQ(static_cast<size_t>(1), model.nodes.size());
    EXPECT_EQ(1u, static_cast<unsigned>(model.triangleCount()));
    EXPECT_EQ(static_cast<size_t>(3), model.primitives[0].mesh.vertices.size());
    const glm::vec3& firstVertex = model.primitives[0].mesh.vertices[1].position;
    EXPECT_NEAR(1.0, firstVertex.x, 1e-4);
    // Normals are generated when absent.
    const float normalLength = glm::length(model.primitives[0].mesh.vertices[0].normal);
    EXPECT_NEAR(1.0, normalLength, 1e-3);
    // Material factors are preserved.
    const PbrMaterial& material = model.materials[0].material;
    EXPECT_NEAR(0.25, material.metallic, 1e-4);
    EXPECT_NEAR(0.4, material.roughness, 1e-4);
    EXPECT_NEAR(0.2, material.baseColor.g, 1e-4);
}

TEST(gltf_rejects_garbage_input) {
    std::vector<uint8_t> junk = {'n', 'o', 't', 'g', 'l', 't', 'f'};
    auto imported = GltfImporter::importFromMemory(junk, "junk.glb", nullptr, "");
    EXPECT_FALSE(imported.ok());
}

TEST(asset_database_imports_model_and_instantiates_entities) {
    DiskFileSystem fs(burhan_test::freshDir("/tmp/burhan_gltf_test"));
    fs.createDirectories("models");
    const auto glb = buildTriangleGlb();
    EXPECT_TRUE(fs.writeBinary("models/triangle.glb", glb));

    AssetDatabase assets;
    assets.setFileSystem(&fs);
    Scene scene("Import Test");
    auto result = assets.importFile("models/triangle.glb", &scene, kInvalidEntity);
    EXPECT_TRUE(result.ok());
    if (!result.ok()) {
        return;
    }
    EXPECT_EQ(static_cast<size_t>(1), result->meshes);
    EXPECT_EQ(static_cast<size_t>(1), result->materials);
    EXPECT_TRUE(result->rootAsset != 0);
    // Root entity + one mesh entity.
    EXPECT_TRUE(scene.entityCount() >= 2);

    bool foundRenderer = false;
    for (EntityId id : scene.allEntities()) {
        const Entity* entity = scene.find(id);
        if (entity != nullptr && entity->hasMesh()) {
            foundRenderer = true;
            EXPECT_TRUE(scene.material(entity->mesh->materialAsset) != nullptr);
        }
    }
    EXPECT_TRUE(foundRenderer);
    EXPECT_EQ(static_cast<size_t>(0), assets.findMissing().size());

    // Asset index survives a save/load cycle.
    EXPECT_TRUE(assets.saveIndex("assets.index.json").ok);
    AssetDatabase reloaded;
    reloaded.setFileSystem(&fs);
    EXPECT_TRUE(reloaded.loadIndex("assets.index.json").ok);
    EXPECT_EQ(assets.count(), reloaded.count());
}

TEST(asset_database_detects_missing_files) {
    DiskFileSystem fs(burhan_test::freshDir("/tmp/burhan_missing_test"));
    fs.createDirectories("textures");
    AssetDatabase assets;
    assets.setFileSystem(&fs);
    assets.registerAsset(AssetType::Texture, "textures/ghost.png");
    EXPECT_EQ(static_cast<size_t>(1), assets.findMissing().size());
}

TEST(texture_loader_decodes_checkerboard_roundtrip) {
    // The generated placeholder must be a valid RGBA image the GPU path can upload.
    const ImageData image = TextureLoader::makeCheckerboard(32);
    EXPECT_EQ(32, image.width);
    EXPECT_EQ(32, image.height);
    EXPECT_EQ(static_cast<size_t>(32 * 32 * 4), image.pixels.size());
    EXPECT_TRUE(TextureLoader::isSupportedExtension("PNG"));
    EXPECT_FALSE(TextureLoader::isSupportedExtension("exe"));
}

// ---------------------------------------------------------------------------------------------
// Milestone 2 asset regressions. These use synthetic GLB files generated in the test itself:
// they pin the import/persistence behaviour the engine controls. They do NOT stand in for the
// user's knight asset, which cannot be attached here (see docs/M2_ASSET_AUDIT.md).
// ---------------------------------------------------------------------------------------------

TEST(gltf_group_node_transform_reaches_mesh_children) {
    DiskFileSystem fs(burhan_test::freshDir("/tmp/burhan_gltf_group_scale"));
    fs.createDirectories("imports");
    EXPECT_TRUE(fs.writeBinary("imports/tiny.glb", buildGroupedTriangleGlb(0.01f)));

    AssetDatabase assets;
    assets.setFileSystem(&fs);
    Scene scene("Group Scale");
    auto result = assets.importFile("imports/tiny.glb", &scene, kInvalidEntity);
    EXPECT_TRUE(result.ok());
    if (!result.ok() || result->entities.empty()) {
        return;
    }
    // The parent node carries scale 0.01. Scene bounds are a unit cube around a mesh entity
    // (±0.5) scaled by the world matrix, so the expected extent is 0.005 rather than 1 m or 0.5 m:
    // before the fix the group node was skipped and the extent came out at 0.5.
    const AABB bounds = scene.worldBounds(result->entities.front());
    EXPECT_TRUE(bounds.valid);
    EXPECT_NEAR(0.005, bounds.max.x, 1e-4);
    EXPECT_NEAR(0.005, bounds.max.y, 1e-4);
    EXPECT_TRUE(bounds.max.x < 0.05f);
    // The group node exists in the hierarchy as its own entity, with the authored transform.
    bool foundGroup = false;
    for (EntityId id : scene.allEntities()) {
        const Entity* entity = scene.find(id);
        if (entity != nullptr && entity->name == "UnitConversion") {
            foundGroup = true;
            EXPECT_NEAR(0.01, entity->transform.scale.x, 1e-6);
        }
    }
    EXPECT_TRUE(foundGroup);
}

TEST(gltf_tangent_accessor_is_imported_verbatim) {
    const auto glb = buildTangentTriangleGlb();
    auto imported = GltfImporter::importFromMemory(glb, "tangent.glb", nullptr, "");
    EXPECT_TRUE(imported.ok());
    if (!imported.ok()) {
        return;
    }
    const MeshData& mesh = imported.value().primitives[0].mesh;
    EXPECT_EQ(static_cast<size_t>(3), mesh.vertices.size());
    // Authored +Y tangent must survive; a silently recomputed tangent would be +X here.
    EXPECT_NEAR(0.0, mesh.vertices[0].tangent.x, 1e-5);
    EXPECT_NEAR(1.0, mesh.vertices[0].tangent.y, 1e-5);
    EXPECT_NEAR(0.0, mesh.vertices[0].tangent.z, 1e-5);
    // Authored normals are honoured too.
    EXPECT_NEAR(1.0, mesh.vertices[0].normal.z, 1e-5);
}

TEST(asset_database_failed_import_leaves_no_record) {
    DiskFileSystem fs(burhan_test::freshDir("/tmp/burhan_gltf_failed_import"));
    fs.createDirectories("imports");
    auto broken = buildTriangleGlb();
    broken.resize(broken.size() / 2);  // truncated: header promises more than is present
    EXPECT_TRUE(fs.writeBinary("imports/broken.glb", broken));

    AssetDatabase assets;
    assets.setFileSystem(&fs);
    Scene scene("Failed Import");
    const size_t before = assets.count();
    auto failed = assets.importFile("imports/broken.glb", &scene, kInvalidEntity);
    EXPECT_FALSE(failed.ok());
    // A failed import must not leave a record behind: previously the root model record stayed in
    // the database, showed up in the asset browser with no geometry, and was lost on restart.
    EXPECT_EQ(before, assets.count());
    EXPECT_EQ(static_cast<size_t>(0), assets.findMissing().size());
    for (const AssetRecord& record : assets.records()) {
        EXPECT_TRUE(record.relativePath != "imports/broken.glb");
    }

    // The same must hold across a save/load round trip.
    EXPECT_TRUE(assets.saveIndex("assets.index.json").ok);
    AssetDatabase reloaded;
    reloaded.setFileSystem(&fs);
    EXPECT_TRUE(reloaded.loadIndex("assets.index.json").ok);
    EXPECT_EQ(before, reloaded.count());
    for (const AssetRecord& record : reloaded.records()) {
        EXPECT_TRUE(record.relativePath != "imports/broken.glb");
    }
}

TEST(asset_database_restores_model_geometry_after_restart) {
    DiskFileSystem fs(burhan_test::freshDir("/tmp/burhan_gltf_restart"));
    fs.createDirectories("imports");
    EXPECT_TRUE(fs.writeBinary("imports/cube.glb", buildTriangleGlb()));

    AssetId modelId = 0;
    AssetId meshId = 0;
    {
        AssetDatabase assets;
        assets.setFileSystem(&fs);
        Scene scene("Restart");
        auto result = assets.importFile("imports/cube.glb", &scene, kInvalidEntity);
        EXPECT_TRUE(result.ok());
        if (!result.ok()) {
            return;
        }
        modelId = result->rootAsset;
        EXPECT_TRUE(assets.model(modelId) != nullptr);
        for (const AssetRecord& record : assets.records()) {
            if (record.type == AssetType::Mesh && record.relativePath.find("imports/cube.glb#mesh/") == 0) {
                meshId = record.id;
            }
        }
        EXPECT_TRUE(meshId != 0);
        EXPECT_TRUE(assets.saveIndex("assets.index.json").ok);
        EXPECT_TRUE(SceneSerializer::save(scene, fs, "scene.burhan.json").ok);
    }

    // Fresh session on the same project directory.
    AssetDatabase restarted;
    restarted.setFileSystem(&fs);
    EXPECT_TRUE(restarted.loadIndex("assets.index.json").ok);
    // The index alone carries ids and paths, so geometry is gone until the files are re-parsed.
    EXPECT_TRUE(restarted.model(modelId) == nullptr);
    EXPECT_TRUE(restarted.restoreModelData().ok);
    EXPECT_TRUE(restarted.model(modelId) != nullptr);

    Scene reopened("Restart");
    EXPECT_TRUE(SceneSerializer::load(&reopened, fs, "scene.burhan.json").ok);
    // Re-instantiation from the restored geometry produces renderable entities again.
    const std::vector<EntityId> entities = restarted.instantiateModel(reopened, modelId);
    EXPECT_TRUE(entities.size() >= 2);
    bool meshResolved = false;
    for (EntityId id : entities) {
        const Entity* entity = reopened.find(id);
        if (entity != nullptr && entity->hasMesh() && entity->mesh->meshAsset == meshId) {
            meshResolved = true;
        }
    }
    EXPECT_TRUE(meshResolved);
}

// End-to-end restart through the real Engine, i.e. the path the app takes when the project is
// reopened. This is the synthetic-asset reproduction of "the imported asset vanished".
TEST(engine_reopens_imported_model_with_geometry) {
    DiskFileSystem assetFs{BURHAN_ASSET_DIR};
    DiskFileSystem projectFs{burhan_test::freshDir("/tmp/burhan_engine_restart")};
    projectFs.createDirectories(".");
    projectFs.createDirectories("imports");
    EXPECT_TRUE(projectFs.writeBinary("imports/tri.glb", buildTriangleGlb()));

    AssetId modelId = 0;
    AssetId meshId = 0;
    {
        EngineConfig config;
        config.assetFiles = &assetFs;
        config.projectFiles = &projectFs;
        config.shaderDirectory = "shaders";
        Engine engine;
        EXPECT_TRUE(engine.initialize(config).ok);
        auto imported = engine.assets().importFile("imports/tri.glb", &engine.scene(), kInvalidEntity);
        EXPECT_TRUE(imported.ok());
        if (!imported.ok()) {
            engine.shutdown();
            return;
        }
        modelId = imported->rootAsset;
        for (const AssetRecord& record : engine.assets().records()) {
            if (record.type == AssetType::Mesh && record.relativePath.find("imports/tri.glb#mesh/") == 0) {
                meshId = record.id;
            }
        }
        EXPECT_TRUE(engine.saveScene().ok);
        EXPECT_TRUE(engine.saveAssetIndex().ok);
        engine.shutdown();
    }

    // The asset cache keeps raw device pointers for teardown, so the device must outlive the engine
    // (declared first, destroyed last). A null device is the honest choice here: no graphics context
    // is involved, only the RHI contract.
    auto nullDevice = std::make_unique<rhi::NullDevice>();
    Engine reopened;
    EngineConfig config;
    config.assetFiles = &assetFs;
    config.projectFiles = &projectFs;
    config.shaderDirectory = "shaders";
    EXPECT_TRUE(reopened.initialize(config).ok);
    // The model file is re-parsed on load, so the ids the saved scene refers to resolve to real
    // geometry again instead of nullptr.
    EXPECT_TRUE(reopened.assets().model(modelId) != nullptr);
    bool entityReferencesMesh = false;
    for (EntityId id : reopened.scene().allEntities()) {
        const Entity* entity = reopened.scene().find(id);
        if (entity != nullptr && entity->hasMesh() && entity->mesh->meshAsset == meshId) {
            entityReferencesMesh = true;
        }
    }
    EXPECT_TRUE(entityReferencesMesh);

    std::string error;
    const GpuMesh* uploaded = reopened.assets().mesh(*nullDevice, meshId, &error);
    EXPECT_TRUE(uploaded != nullptr);
    EXPECT_TRUE(error.empty());
    if (uploaded != nullptr) {
        EXPECT_TRUE(uploaded->valid());
        EXPECT_TRUE(uploaded->triangleCount() >= 1);
    }
    reopened.shutdown();
}

// Every synthetic sample shipped in app/src/main/assets/samples/m2 must import without warnings
// beyond the expected ones, register its textures, and instantiate. These files are generated by
// scripts/make-synthetic-assets.py and are the assets the A17 device checklist imports by hand.
TEST(samples_m2_import_cleanly) {
    DiskFileSystem assetFs{BURHAN_ASSET_DIR};
    DiskFileSystem projectFs{burhan_test::freshDir("/tmp/burhan_samples_m2")};
    projectFs.createDirectories(".");

    const std::vector<std::string> samples = assetFs.list("samples/m2");
    EXPECT_TRUE(samples.size() >= 7);
    std::vector<std::string> names;
    for (const std::string& path : samples) {
        const std::string name = FileSystem::fileName(path);
        if (name.size() > 4 && name.substr(name.size() - 4) == ".glb") {
            names.push_back(name);
        }
    }
    EXPECT_EQ(static_cast<size_t>(7), names.size());

    for (const std::string& name : names) {
        std::vector<uint8_t> bytes;
        EXPECT_TRUE(assetFs.readBinary("samples/m2/" + name, &bytes));
        EXPECT_TRUE(projectFs.writeBinary("imports/" + name, bytes));

        AssetDatabase assets;
        assets.setFileSystem(&projectFs);
        Scene scene(name);
        auto result = assets.importFile("imports/" + name, &scene, kInvalidEntity);
        EXPECT_TRUE(result.ok());
        if (!result.ok()) {
            continue;
        }
        EXPECT_TRUE(result->meshes >= 1);
        EXPECT_TRUE(result->materials >= 1);
        EXPECT_TRUE(!result->entities.empty());
        EXPECT_EQ(static_cast<size_t>(0), assets.findMissing().size());
        if (name == "mr-textured.glb") {
            // Embedded base colour and metallic-roughness maps.
            EXPECT_EQ(static_cast<size_t>(2), result->textures);
        } else if (name == "normal-mapped.glb") {
            EXPECT_EQ(static_cast<size_t>(1), result->textures);
        } else {
            EXPECT_EQ(static_cast<size_t>(0), result->textures);
        }
        // Every imported material must resolve to a real PBR material with sane ranges.
        for (const AssetRecord& record : assets.records()) {
            if (record.type != AssetType::Material) {
                continue;
            }
            const PbrMaterial material = PbrMaterial::fromJson(record.metadata);
            EXPECT_TRUE(material.metallic >= 0.0f && material.metallic <= 1.0f);
            EXPECT_TRUE(material.roughness >= 0.0f && material.roughness <= 1.0f);
        }
    }

    // The centimetre-scaled sample is the one whose transforms used to be dropped.
    std::vector<uint8_t> tiny;
    EXPECT_TRUE(projectFs.readBinary("imports/group-scaled-cm-cube.glb", &tiny));
    AssetDatabase assets;
    assets.setFileSystem(&projectFs);
    Scene scene("cm");
    auto result = assets.importFile("imports/group-scaled-cm-cube.glb", &scene, kInvalidEntity);
    EXPECT_TRUE(result.ok());
    if (result.ok() && !result->entities.empty()) {
        const AABB bounds = scene.worldBounds(result->entities.front());
        EXPECT_TRUE(bounds.valid);
        EXPECT_NEAR(0.005, bounds.max.x, 1e-3);
    }
}


TEST(asset_database_uploads_material_roles_with_correct_transfer_functions) {
    DiskFileSystem assetFs{BURHAN_ASSET_DIR};
    DiskFileSystem projectFs{burhan_test::freshDir("/tmp/burhan_texture_roles")};
    projectFs.createDirectories("imports");
    std::vector<uint8_t> bytes;
    EXPECT_TRUE(assetFs.readBinary("samples/m2/mr-textured.glb", &bytes));
    EXPECT_TRUE(projectFs.writeBinary("imports/mr-textured.glb", bytes));

    AssetDatabase assets;
    assets.setFileSystem(&projectFs);
    Scene scene("roles");
    auto imported = assets.importFile("imports/mr-textured.glb", &scene, kInvalidEntity);
    EXPECT_TRUE(imported.ok());
    if (!imported.ok()) {
        return;
    }

    AssetId baseColorId = 0;
    AssetId dataId = 0;
    for (const AssetRecord& record : assets.records()) {
        if (record.type != AssetType::Material) {
            continue;
        }
        const PbrMaterial material = PbrMaterial::fromJson(record.metadata);
        if (material.baseColorTexture != 0) {
            baseColorId = material.baseColorTexture;
        }
        if (material.metallicRoughnessTexture != 0) {
            dataId = material.metallicRoughnessTexture;
        }
    }
    EXPECT_TRUE(baseColorId != 0);
    EXPECT_TRUE(dataId != 0);
    EXPECT_TRUE(baseColorId != dataId);

    // Null backend: the descriptors are the contract and must differ by role.
    rhi::NullDevice nullDevice;
    const GpuTexture* base = assets.texture(nullDevice, baseColorId, TextureRole::BaseColor, nullptr);
    const GpuTexture* data =
        assets.texture(nullDevice, dataId, TextureRole::MetallicRoughness, nullptr);
    EXPECT_TRUE(base != nullptr);
    EXPECT_TRUE(data != nullptr);
    EXPECT_TRUE(base != data);
    const rhi::TextureDesc* baseDesc = nullDevice.textureDesc(base->handle());
    const rhi::TextureDesc* dataDesc = nullDevice.textureDesc(data->handle());
    EXPECT_TRUE(baseDesc != nullptr);
    EXPECT_TRUE(dataDesc != nullptr);
    EXPECT_TRUE(baseDesc->format == rhi::Format::Rgba8Srgb);
    EXPECT_TRUE(dataDesc->format == rhi::Format::Rgba8Unorm);
    EXPECT_TRUE(baseDesc->mipmaps);
    EXPECT_TRUE(dataDesc->mipmaps);
    // The same asset requested in the other role is a distinct, correctly typed resource.
    const GpuTexture* dataAsColor =
        assets.texture(nullDevice, dataId, TextureRole::BaseColor, nullptr);
    EXPECT_TRUE(dataAsColor != nullptr);
    EXPECT_TRUE(dataAsColor != data);
    EXPECT_TRUE(assets.srgbTextureCount() == 2);
    EXPECT_TRUE(assets.linearTextureCount() == 1);
    EXPECT_TRUE(assets.mipmappedTextureCount() == 3);

    // GL backend: the exact internal formats are what the driver receives.
    GlApi gl;
    burhan_test::installMockGl(&gl);
    rhi::GlDevice glDevice(&gl);
    std::string error;
    EXPECT_TRUE(glDevice.initialize(&error));
    AssetDatabase glAssets;
    glAssets.setFileSystem(&projectFs);
    auto glImported = glAssets.importFile("imports/mr-textured.glb", &scene, kInvalidEntity);
    EXPECT_TRUE(glImported.ok());
    AssetId glBaseId = 0;
    AssetId glDataId = 0;
    for (const AssetRecord& record : glAssets.records()) {
        if (record.type != AssetType::Material) {
            continue;
        }
        const PbrMaterial material = PbrMaterial::fromJson(record.metadata);
        if (material.baseColorTexture != 0) glBaseId = material.baseColorTexture;
        if (material.metallicRoughnessTexture != 0) glDataId = material.metallicRoughnessTexture;
    }
    const GpuTexture* glBase = glAssets.texture(glDevice, glBaseId, TextureRole::BaseColor, &error);
    EXPECT_TRUE(glBase != nullptr);
    EXPECT_EQ(static_cast<int>(gl::kSrgb8Alpha8),
              burhan_test::MockGl::instance().lastTexImageInternalFormat);
    const GpuTexture* glData =
        glAssets.texture(glDevice, glDataId, TextureRole::MetallicRoughness, &error);
    EXPECT_TRUE(glData != nullptr);
    EXPECT_EQ(static_cast<int>(gl::kRgba8), burhan_test::MockGl::instance().lastTexImageInternalFormat);
    EXPECT_TRUE(glAssets.linearTextureCount() == 1);
    EXPECT_TRUE(glAssets.srgbTextureCount() == 1);
}
