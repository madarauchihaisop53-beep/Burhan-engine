#include <cstring>

#include "assets/asset_database.hpp"
#include "assets/texture_loader.hpp"
#include "assets/gltf_importer.hpp"
#include "platform/file_system.hpp"
#include "scene/scene.hpp"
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
