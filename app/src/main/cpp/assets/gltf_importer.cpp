#include "assets/gltf_importer.hpp"

#include <cstring>
#include <map>

#include "assets/texture_loader.hpp"
#include "core/json.hpp"
#include "core/log.hpp"

namespace burhan {
namespace {

constexpr const char* kTag = "glTF";
constexpr uint32_t kGlbMagic = 0x46546C67u;  // "glTF"
constexpr uint32_t kChunkJson = 0x4E4F534Au;
constexpr uint32_t kChunkBin = 0x004E4942u;

uint32_t readU32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

int8_t base64Value(char c) {
    if (c >= 'A' && c <= 'Z') return static_cast<int8_t>(c - 'A');
    if (c >= 'a' && c <= 'z') return static_cast<int8_t>(c - 'a' + 26);
    if (c >= '0' && c <= '9') return static_cast<int8_t>(c - '0' + 52);
    if (c == '+' || c == '-') return 62;
    if (c == '/' || c == '_') return 63;
    return -1;
}

// RFC 4648 decoder used for glTF data URIs. Whitespace and padding are skipped.
std::vector<uint8_t> base64Decode(const std::string& input) {
    std::vector<uint8_t> out;
    out.reserve(input.size() * 3 / 4 + 3);
    uint32_t accumulator = 0;
    int bits = 0;
    for (char c : input) {
        const int8_t value = base64Value(c);
        if (value < 0) {
            continue;
        }
        accumulator = (accumulator << 6) | static_cast<uint32_t>(value);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<uint8_t>((accumulator >> bits) & 0xFFu));
        }
    }
    return out;
}

bool readDataUri(const std::string& uri, std::string* mime, std::vector<uint8_t>* data) {
    const std::string prefix = "data:";
    if (uri.rfind(prefix, 0) != 0) {
        return false;
    }
    const size_t comma = uri.find(',');
    if (comma == std::string::npos) {
        return false;
    }
    const std::string meta = uri.substr(prefix.size(), comma - prefix.size());
    const size_t semicolon = meta.find(';');
    if (mime != nullptr) {
        *mime = semicolon == std::string::npos ? meta : meta.substr(0, semicolon);
    }
    if (data != nullptr) {
        *data = base64Decode(uri.substr(comma + 1));
    }
    return true;
}

struct BufferViewInfo {
    int buffer = -1;
    size_t byteOffset = 0;
    size_t byteLength = 0;
    size_t byteStride = 0;
};

struct AccessorInfo {
    int bufferView = -1;
    size_t byteOffset = 0;
    int componentType = 0;
    size_t count = 0;
    int components = 0;
    bool normalized = false;
};

int componentSize(int componentType) {
    switch (componentType) {
        case 5120: return 1;  // BYTE
        case 5121: return 1;  // UNSIGNED_BYTE
        case 5122: return 2;  // SHORT
        case 5123: return 2;  // UNSIGNED_SHORT
        case 5125: return 4;  // UNSIGNED_INT
        case 5126: return 4;  // FLOAT
        default: return 0;
    }
}

int componentCount(const std::string& type) {
    if (type == "SCALAR") return 1;
    if (type == "VEC2") return 2;
    if (type == "VEC3") return 3;
    if (type == "VEC4") return 4;
    if (type == "MAT2") return 4;
    if (type == "MAT3") return 9;
    if (type == "MAT4") return 16;
    return 0;
}

float readComponent(const uint8_t* base, int componentType, bool normalized) {
    switch (componentType) {
        case 5126: {
            float v = 0.0f;
            std::memcpy(&v, base, sizeof(float));
            return v;
        }
        case 5125: {
            uint32_t v = 0;
            std::memcpy(&v, base, sizeof(uint32_t));
            return static_cast<float>(v);
        }
        case 5123: {
            uint16_t v = 0;
            std::memcpy(&v, base, sizeof(uint16_t));
            return normalized ? static_cast<float>(v) / 65535.0f : static_cast<float>(v);
        }
        case 5121: {
            const uint8_t v = *base;
            return normalized ? static_cast<float>(v) / 255.0f : static_cast<float>(v);
        }
        case 5122: {
            int16_t v = 0;
            std::memcpy(&v, base, sizeof(int16_t));
            return normalized ? static_cast<float>(v) / 32767.0f : static_cast<float>(v);
        }
        case 5120: {
            const int8_t v = static_cast<int8_t>(*base);
            return normalized ? static_cast<float>(v) / 127.0f : static_cast<float>(v);
        }
        default: return 0.0f;
    }
}

struct Context {
    const Json* json = nullptr;
    std::vector<std::vector<uint8_t>> buffers;
    std::vector<BufferViewInfo> bufferViews;
    std::vector<AccessorInfo> accessors;
    GltfModel* model = nullptr;
    FileSystem* external = nullptr;
    std::string baseDir;

    const uint8_t* accessorPointer(const AccessorInfo& accessor, size_t elementIndex) const {
        if (accessor.bufferView < 0 || accessor.bufferView >= static_cast<int>(bufferViews.size())) {
            return nullptr;
        }
        const BufferViewInfo& view = bufferViews[static_cast<size_t>(accessor.bufferView)];
        if (view.buffer < 0 || view.buffer >= static_cast<int>(buffers.size())) {
            return nullptr;
        }
        const int compSize = componentSize(accessor.componentType);
        const size_t elementSize = static_cast<size_t>(compSize) * static_cast<size_t>(accessor.components);
        const size_t stride = view.byteStride > 0 ? view.byteStride : elementSize;
        const size_t offset = view.byteOffset + accessor.byteOffset + elementIndex * stride;
        const auto& buffer = buffers[static_cast<size_t>(view.buffer)];
        if (offset + elementSize > buffer.size()) {
            return nullptr;
        }
        return buffer.data() + offset;
    }

    bool readFloats(const AccessorInfo& accessor, size_t index, float* out, int count) const {
        const uint8_t* base = accessorPointer(accessor, index);
        if (base == nullptr) {
            return false;
        }
        const int compSize = componentSize(accessor.componentType);
        for (int i = 0; i < count && i < accessor.components; ++i) {
            out[i] = readComponent(base + static_cast<size_t>(i) * static_cast<size_t>(compSize),
                                   accessor.componentType, accessor.normalized);
        }
        return true;
    }

    uint32_t readIndex(const AccessorInfo& accessor, size_t index) const {
        const uint8_t* base = accessorPointer(accessor, index);
        if (base == nullptr) {
            return 0;
        }
        switch (accessor.componentType) {
            case 5121: return *base;
            case 5123: {
                uint16_t v = 0;
                std::memcpy(&v, base, sizeof(uint16_t));
                return v;
            }
            case 5125: {
                uint32_t v = 0;
                std::memcpy(&v, base, sizeof(uint32_t));
                return v;
            }
            default: return 0;
        }
    }
};

int jsonInt(const Json& j, const char* key, int fallback) {
    const auto it = j.find(key);
    if (it == j.end() || !it->is_number()) {
        return fallback;
    }
    return it->get<int>();
}

float jsonFloat(const Json& j, const char* key, float fallback) {
    const auto it = j.find(key);
    if (it == j.end() || !it->is_number()) {
        return fallback;
    }
    return it->get<float>();
}

bool parseBuffers(Context& ctx, const std::vector<uint8_t>& glbBinary) {
    const auto it = ctx.json->find("buffers");
    if (it == ctx.json->end() || !it->is_array()) {
        return true;
    }
    int index = 0;
    for (const auto& buffer : *it) {
        std::vector<uint8_t> data;
        const auto uriIt = buffer.find("uri");
        if (uriIt != buffer.end() && uriIt->is_string()) {
            const std::string uri = uriIt->get<std::string>();
            if (uri.rfind("data:", 0) == 0) {
                std::string mime;
                readDataUri(uri, &mime, &data);
            } else if (ctx.external != nullptr) {
                if (!ctx.external->readBinary(FileSystem::join(ctx.baseDir, uri), &data)) {
                    return false;
                }
            } else {
                return false;
            }
        } else if (index == 0 && !glbBinary.empty()) {
            data = glbBinary;
        }
        ctx.buffers.push_back(std::move(data));
        ++index;
    }
    return true;
}

void parseBufferViews(Context& ctx) {
    const auto it = ctx.json->find("bufferViews");
    if (it == ctx.json->end() || !it->is_array()) {
        return;
    }
    for (const auto& view : *it) {
        BufferViewInfo info;
        info.buffer = jsonInt(view, "buffer", -1);
        info.byteOffset = static_cast<size_t>(jsonInt(view, "byteOffset", 0));
        info.byteLength = static_cast<size_t>(jsonInt(view, "byteLength", 0));
        info.byteStride = static_cast<size_t>(jsonInt(view, "byteStride", 0));
        ctx.bufferViews.push_back(info);
    }
}

void parseAccessors(Context& ctx) {
    const auto it = ctx.json->find("accessors");
    if (it == ctx.json->end() || !it->is_array()) {
        return;
    }
    for (const auto& accessor : *it) {
        AccessorInfo info;
        info.bufferView = jsonInt(accessor, "bufferView", -1);
        info.byteOffset = static_cast<size_t>(jsonInt(accessor, "byteOffset", 0));
        info.componentType = jsonInt(accessor, "componentType", 0);
        info.count = static_cast<size_t>(jsonInt(accessor, "count", 0));
        info.normalized = accessor.value("normalized", false);
        const auto typeIt = accessor.find("type");
        info.components = typeIt != accessor.end() && typeIt->is_string()
                              ? componentCount(typeIt->get<std::string>())
                              : 0;
        ctx.accessors.push_back(info);
    }
}

void parseImages(Context& ctx) {
    const auto imagesIt = ctx.json->find("images");
    if (imagesIt == ctx.json->end() || !imagesIt->is_array()) {
        return;
    }
    int index = 0;
    for (const auto& image : *imagesIt) {
        GltfImageData data;
        data.name = image.value("name", "image " + std::to_string(index));
        data.mimeType = image.value("mimeType", "");
        std::vector<uint8_t> bytes;
        const auto uriIt = image.find("uri");
        if (uriIt != image.end() && uriIt->is_string()) {
            const std::string uri = uriIt->get<std::string>();
            if (uri.rfind("data:", 0) == 0) {
                readDataUri(uri, &data.mimeType, &bytes);
            } else if (ctx.external != nullptr) {
                ctx.external->readBinary(FileSystem::join(ctx.baseDir, uri), &bytes);
            }
        } else {
            const int viewIndex = jsonInt(image, "bufferView", -1);
            if (viewIndex >= 0 && viewIndex < static_cast<int>(ctx.bufferViews.size())) {
                const BufferViewInfo& view = ctx.bufferViews[static_cast<size_t>(viewIndex)];
                if (view.buffer >= 0 && view.buffer < static_cast<int>(ctx.buffers.size())) {
                    const auto& buffer = ctx.buffers[static_cast<size_t>(view.buffer)];
                    const size_t end = view.byteOffset + view.byteLength;
                    if (end <= buffer.size()) {
                        bytes.assign(buffer.begin() + static_cast<long>(view.byteOffset),
                                     buffer.begin() + static_cast<long>(end));
                    }
                }
            }
        }
        data.encoded = bytes;
        if (!bytes.empty()) {
            auto decoded = TextureLoader::decodeFromMemory(bytes);
            if (decoded) {
                data.image = decoded.value();
                data.decoded = true;
            } else {
                ctx.model->warnings.push_back("image '" + data.name + "': " + decoded.error());
            }
        }
        ctx.model->images.push_back(std::move(data));
        ++index;
    }
}

int textureSourceIndex(const Context& ctx, const Json& textures, int textureIndex) {
    (void)ctx;
    if (!textures.is_array() || textureIndex < 0 || textureIndex >= static_cast<int>(textures.size())) {
        return -1;
    }
    return jsonInt(textures[static_cast<size_t>(textureIndex)], "source", -1);
}

void parseMaterials(Context& ctx) {
    const auto materialsIt = ctx.json->find("materials");
    const Json empty = Json::array();
    const auto texturesIt = ctx.json->find("textures");
    const Json& textures = texturesIt != ctx.json->end() ? *texturesIt : empty;
    if (materialsIt == ctx.json->end() || !materialsIt->is_array()) {
        return;
    }
    for (const auto& material : *materialsIt) {
        GltfMaterialData data;
        data.name = material.value("name", "Material");
        data.material.name = data.name;
        const auto pbrIt = material.find("pbrMetallicRoughness");
        if (pbrIt != material.end() && pbrIt->is_object()) {
            const auto baseIt = pbrIt->find("baseColorFactor");
            if (baseIt != pbrIt->end() && baseIt->is_array() && baseIt->size() >= 3) {
                data.material.baseColor = glm::vec3((*baseIt)[0].get<float>(), (*baseIt)[1].get<float>(),
                                                    (*baseIt)[2].get<float>());
            }
            data.material.metallic = jsonFloat(*pbrIt, "metallicFactor", 1.0f);
            data.material.roughness = jsonFloat(*pbrIt, "roughnessFactor", 1.0f);
            const auto baseTexIt = pbrIt->find("baseColorTexture");
            if (baseTexIt != pbrIt->end() && baseTexIt->is_object()) {
                data.baseColorImage = textureSourceIndex(ctx, textures, jsonInt(*baseTexIt, "index", -1));
                data.material.baseColor = glm::vec3(1.0f);
            }
            const auto mrTexIt = pbrIt->find("metallicRoughnessTexture");
            if (mrTexIt != pbrIt->end() && mrTexIt->is_object()) {
                data.metallicRoughnessImage = textureSourceIndex(ctx, textures, jsonInt(*mrTexIt, "index", -1));
            }
        }
        const auto normalIt = material.find("normalTexture");
        if (normalIt != material.end() && normalIt->is_object()) {
            data.normalImage = textureSourceIndex(ctx, textures, jsonInt(*normalIt, "index", -1));
        }
        const auto emissiveTexIt = material.find("emissiveTexture");
        if (emissiveTexIt != material.end() && emissiveTexIt->is_object()) {
            data.emissiveImage = textureSourceIndex(ctx, textures, jsonInt(*emissiveTexIt, "index", -1));
        }
        const auto emissiveIt = material.find("emissiveFactor");
        if (emissiveIt != material.end() && emissiveIt->is_array() && emissiveIt->size() >= 3) {
            data.material.emissive = glm::vec3((*emissiveIt)[0].get<float>(), (*emissiveIt)[1].get<float>(),
                                               (*emissiveIt)[2].get<float>());
            data.material.emissiveStrength = 1.0f;
        }
        data.material.doubleSided = material.value("doubleSided", false);
        const std::string alphaMode = material.value("alphaMode", "OPAQUE");
        data.material.opacity = alphaMode == "BLEND" ? 0.999f : 1.0f;
        data.material.normalize();
        ctx.model->materials.push_back(std::move(data));
    }
}

bool buildPrimitive(Context& ctx, const Json& primitive, int materialIndex, MeshData* out, std::string* error) {
    const auto attributesIt = primitive.find("attributes");
    if (attributesIt == primitive.end() || !attributesIt->is_object()) {
        *error = "primitive without attributes";
        return false;
    }
    const int mode = jsonInt(primitive, "mode", 4);
    if (mode != 4 && mode != 5 && mode != 6) {
        *error = "unsupported primitive mode " + std::to_string(mode);
        return false;
    }
    auto attributeAccessor = [&](const char* name, AccessorInfo* out) {
        const auto it = attributesIt->find(name);
        if (it == attributesIt->end()) {
            return false;
        }
        const int index = it->get<int>();
        if (index < 0 || index >= static_cast<int>(ctx.accessors.size())) {
            return false;
        }
        *out = ctx.accessors[static_cast<size_t>(index)];
        return true;
    };
    (void)materialIndex;

    AccessorInfo positions;
    if (!attributeAccessor("POSITION", &positions)) {
        *error = "primitive without POSITION";
        return false;
    }
    if (positions.componentType != 5126) {
        *error = "quantized vertex positions are not supported yet";
        return false;
    }
    AccessorInfo normals;
    const bool hasNormals = attributeAccessor("NORMAL", &normals);
    AccessorInfo uvs;
    const bool hasUvs = attributeAccessor("TEXCOORD_0", &uvs);
    AccessorInfo tangents;
    const bool hasTangents = attributeAccessor("TANGENT", &tangents);

    MeshData mesh;
    mesh.vertices.resize(positions.count);
    for (size_t i = 0; i < positions.count; ++i) {
        Vertex& vertex = mesh.vertices[i];
        float p[3] = {0.0f, 0.0f, 0.0f};
        if (!ctx.readFloats(positions, i, p, 3)) {
            *error = "POSITION accessor out of range";
            return false;
        }
        vertex.position = glm::vec3(p[0], p[1], p[2]);
        if (hasNormals) {
            float n[3] = {0.0f, 1.0f, 0.0f};
            ctx.readFloats(normals, i, n, 3);
            vertex.normal = glm::normalize(glm::vec3(n[0], n[1], n[2]));
        }
        if (hasUvs) {
            float uv[2] = {0.0f, 0.0f};
            ctx.readFloats(uvs, i, uv, 2);
            vertex.uv = glm::vec2(uv[0], uv[1]);
        }
        if (hasTangents) {
            float t[4] = {1.0f, 0.0f, 0.0f, 1.0f};
            ctx.readFloats(tangents, i, t, 4);
            vertex.tangent = glm::normalize(glm::vec3(t[0], t[1], t[2]));
        }
    }

    std::vector<uint32_t> rawIndices;
    const auto indicesIt = primitive.find("indices");
    if (indicesIt != primitive.end() && indicesIt->is_number()) {
        const int accessorIndex = indicesIt->get<int>();
        if (accessorIndex < 0 || accessorIndex >= static_cast<int>(ctx.accessors.size())) {
            *error = "invalid index accessor";
            return false;
        }
        const AccessorInfo& indices = ctx.accessors[static_cast<size_t>(accessorIndex)];
        rawIndices.resize(indices.count);
        for (size_t i = 0; i < indices.count; ++i) {
            rawIndices[i] = ctx.readIndex(indices, i);
        }
    } else {
        rawIndices.resize(positions.count);
        for (size_t i = 0; i < positions.count; ++i) {
            rawIndices[i] = static_cast<uint32_t>(i);
        }
    }

    if (mode == 4) {
        mesh.indices = std::move(rawIndices);
    } else if (mode == 5) {  // triangle strip
        for (size_t i = 0; i + 2 < rawIndices.size(); ++i) {
            if (i % 2 == 0) {
                mesh.indices.insert(mesh.indices.end(), {rawIndices[i], rawIndices[i + 1], rawIndices[i + 2]});
            } else {
                mesh.indices.insert(mesh.indices.end(), {rawIndices[i + 1], rawIndices[i], rawIndices[i + 2]});
            }
        }
    } else {  // triangle fan
        for (size_t i = 1; i + 1 < rawIndices.size(); ++i) {
            mesh.indices.insert(mesh.indices.end(), {rawIndices[0], rawIndices[i], rawIndices[i + 1]});
        }
    }

    if (!hasNormals) {
        mesh.computeNormals();
    }
    if (!hasTangents) {
        mesh.computeTangents();
    }
    mesh.computeBounds();
    *out = std::move(mesh);
    return true;
}

void parseMeshes(Context& ctx) {
    const auto meshesIt = ctx.json->find("meshes");
    if (meshesIt == ctx.json->end() || !meshesIt->is_array()) {
        return;
    }
    for (const auto& mesh : *meshesIt) {
        const int first = static_cast<int>(ctx.model->primitives.size());
        int count = 0;
        const auto primitivesIt = mesh.find("primitives");
        if (primitivesIt != mesh.end() && primitivesIt->is_array()) {
            for (const auto& primitive : *primitivesIt) {
                MeshData meshData;
                std::string error;
                if (!buildPrimitive(ctx, primitive, jsonInt(primitive, "material", -1), &meshData, &error)) {
                    ctx.model->warnings.push_back("primitive skipped: " + error);
                    continue;
                }
                GltfPrimitiveData data;
                data.mesh = std::move(meshData);
                data.material = jsonInt(primitive, "material", -1);
                ctx.model->primitives.push_back(std::move(data));
                ++count;
            }
        }
        ctx.model->meshFirstPrimitive.push_back(first);
        ctx.model->meshPrimitiveCount.push_back(count);
    }
}

void parseNodes(Context& ctx) {
    const auto nodesIt = ctx.json->find("nodes");
    if (nodesIt == ctx.json->end() || !nodesIt->is_array()) {
        return;
    }
    int index = 0;
    for (const auto& node : *nodesIt) {
        GltfNodeData data;
        data.name = node.value("name", "Node " + std::to_string(index));
        data.mesh = jsonInt(node, "mesh", -1);
        const auto matrixIt = node.find("matrix");
        if (matrixIt != node.end() && matrixIt->is_array() && matrixIt->size() == 16) {
            glm::mat4 matrix(1.0f);
            for (int column = 0; column < 4; ++column) {
                for (int row = 0; row < 4; ++row) {
                    matrix[column][row] = (*matrixIt)[static_cast<size_t>(column * 4 + row)].get<float>();
                }
            }
            glm::vec3 scale(1.0f);
            glm::quat rotation(1.0f, 0.0f, 0.0f, 0.0f);
            glm::vec3 translation(0.0f);
            glm::vec3 skew(0.0f);
            glm::vec4 perspective(0.0f);
            glm::decompose(matrix, scale, rotation, translation, skew, perspective);
            data.translation = translation;
            data.rotation = rotation;
            data.scale = scale;
        } else {
            const auto tIt = node.find("translation");
            if (tIt != node.end() && tIt->is_array() && tIt->size() >= 3) {
                data.translation = glm::vec3((*tIt)[0].get<float>(), (*tIt)[1].get<float>(), (*tIt)[2].get<float>());
            }
            const auto rIt = node.find("rotation");
            if (rIt != node.end() && rIt->is_array() && rIt->size() >= 4) {
                data.rotation = glm::quat((*rIt)[3].get<float>(), (*rIt)[0].get<float>(), (*rIt)[1].get<float>(),
                                          (*rIt)[2].get<float>());
            }
            const auto sIt = node.find("scale");
            if (sIt != node.end() && sIt->is_array() && sIt->size() >= 3) {
                data.scale = glm::vec3((*sIt)[0].get<float>(), (*sIt)[1].get<float>(), (*sIt)[2].get<float>());
            }
        }
        const auto childrenIt = node.find("children");
        if (childrenIt != node.end() && childrenIt->is_array()) {
            for (const auto& child : *childrenIt) {
                if (child.is_number()) {
                    data.children.push_back(child.get<int>());
                }
            }
        }
        ctx.model->nodes.push_back(std::move(data));
        ++index;
    }
    for (size_t i = 0; i < ctx.model->nodes.size(); ++i) {
        for (int child : ctx.model->nodes[i].children) {
            if (child >= 0 && child < static_cast<int>(ctx.model->nodes.size())) {
                ctx.model->nodes[static_cast<size_t>(child)].parent = static_cast<int>(i);
            }
        }
    }
}

}  // namespace

size_t GltfModel::vertexCount() const {
    size_t total = 0;
    for (const auto& primitive : primitives) {
        total += primitive.mesh.vertices.size();
    }
    return total;
}

size_t GltfModel::triangleCount() const {
    size_t total = 0;
    for (const auto& primitive : primitives) {
        total += primitive.mesh.triangleCount();
    }
    return total;
}

AABB GltfModel::bounds() const {
    AABB box;
    for (const auto& primitive : primitives) {
        if (primitive.mesh.bounds.valid) {
            box.grow(primitive.mesh.bounds.min);
            box.grow(primitive.mesh.bounds.max);
        }
    }
    return box;
}

Expected<GltfModel> GltfImporter::importFromMemory(const std::vector<uint8_t>& bytes, const std::string& name,
                                                   FileSystem* externalResolver, const std::string& baseDir) {
    if (bytes.size() < 4) {
        return Expected<GltfModel>::failure("file too small to be glTF or GLB");
    }
    Json json;
    std::vector<uint8_t> glbBinary;

    const uint32_t magic = readU32(bytes.data());
    if (magic == kGlbMagic) {
        if (bytes.size() < 20) {
            return Expected<GltfModel>::failure("truncated GLB header");
        }
        const uint32_t version = readU32(bytes.data() + 4);
        if (version != 2) {
            return Expected<GltfModel>::failure("unsupported GLB version " + std::to_string(version));
        }
        size_t offset = 12;
        bool haveJson = false;
        while (offset + 8 <= bytes.size()) {
            const uint32_t chunkLength = readU32(bytes.data() + offset);
            const uint32_t chunkType = readU32(bytes.data() + offset + 4);
            offset += 8;
            if (offset + chunkLength > bytes.size()) {
                return Expected<GltfModel>::failure("GLB chunk exceeds file size");
            }
            if (chunkType == kChunkJson) {
                const std::string text(reinterpret_cast<const char*>(bytes.data() + offset), chunkLength);
                json = parseJsonOr(text, Json());
                haveJson = true;
            } else if (chunkType == kChunkBin) {
                glbBinary.assign(bytes.begin() + static_cast<long>(offset),
                                 bytes.begin() + static_cast<long>(offset + chunkLength));
            }
            offset += chunkLength;
            // Chunks are 4-byte aligned.
            offset = (offset + 3) & ~static_cast<size_t>(3);
        }
        if (!haveJson || json.is_discarded() || json.is_null()) {
            return Expected<GltfModel>::failure("GLB is missing a valid JSON chunk");
        }
    } else {
        const std::string text(bytes.begin(), bytes.end());
        json = parseJsonOr(text, Json());
        if (json.is_discarded() || json.is_null()) {
            return Expected<GltfModel>::failure("file is neither GLB nor valid glTF JSON");
        }
    }

    GltfModel model;
    model.name = json.value("name", name.empty() ? "Model" : name);
    Context ctx;
    ctx.json = &json;
    ctx.model = &model;
    ctx.external = externalResolver;
    ctx.baseDir = baseDir;

    if (!parseBuffers(ctx, glbBinary)) {
        return Expected<GltfModel>::failure("failed to load glTF buffers (missing external .bin?)");
    }
    parseBufferViews(ctx);
    parseAccessors(ctx);
    parseImages(ctx);
    parseMaterials(ctx);
    parseMeshes(ctx);
    parseNodes(ctx);

    const auto scenesIt = json.find("scenes");
    if (scenesIt != json.end() && scenesIt->is_array()) {
        model.defaultScene = jsonInt(json, "scene", 0);
        if (!scenesIt->empty() && !(*scenesIt)[0].contains("nodes")) {
            model.warnings.push_back("first scene has no root nodes");
        }
    }
    if (model.primitives.empty()) {
        return Expected<GltfModel>::failure("glTF contains no drawable mesh primitives");
    }
    return model;
}

Expected<GltfModel> GltfImporter::importFromFile(FileSystem& fs, const std::string& path) {
    std::vector<uint8_t> bytes;
    if (!fs.readBinary(path, &bytes)) {
        return Expected<GltfModel>::failure("cannot read " + path);
    }
    const std::string baseDir = FileSystem::parentOf(path);
    return importFromMemory(bytes, FileSystem::fileName(path), &fs, baseDir);
}

}  // namespace burhan
